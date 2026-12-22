#include "bar/render.h"
#include "ui/blur.h"
#include "ui/paint.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>

#include <pango/pangocairo.h>

namespace codenamemeep {

namespace {

constexpr double kPi = std::numbers::pi;

enum BarFx : unsigned {
    kFxUtilButton,
    kFxSidebarButton,  // a: 0 left, 1 right
    kFxSidebarText,
    kFxScrollHint,     // a: 0 left, 1 right
    kFxWorkspaceHover,
    kFxWorkspacePress,
    kFxNumbers,        // a: cell
    kFxIconOpacity,    // a: cell
    kFxIconMargin,
    kFxIconScale,
    kFxTrayOverflow,
    kFxTrayChevron,
};

// Ends cairo_push_group(): paints it scaled about (cx, cy).
void paintScaledGroup(cairo_t* cr, double cx, double cy, double scale, double alpha) {
    cairo_pattern_t* group = cairo_pop_group(cr);
    cairo_translate(cr, cx, cy);
    cairo_scale(cr, scale, scale);
    cairo_translate(cr, -cx, -cy);
    cairo_set_source(cr, group);
    cairo_pattern_destroy(group);
    cairo_paint_with_alpha(cr, alpha);
}

// regularWorkspaces' layer.effect: MultiEffect { blur; blurMax: 32; brightness:
// -0.1 * blur }, under scale: 1 - 0.08 * blur.
void paintBlurred(cairo_t* cr, cairo_surface_t* layer, const Rect& box, double blur) {
    constexpr int kBlurMax = 32;
    const int w = cairo_image_surface_get_width(layer);
    const int h = cairo_image_surface_get_height(layer);
    cairo_surface_flush(layer);
    std::vector<float> pixels(static_cast<size_t>(w * h * 4));
    for (int y = 0; y < h; ++y) {
        const unsigned char* row = cairo_image_surface_get_data(layer) + y * cairo_image_surface_get_stride(layer);
        std::copy_n(row, w * 4, &pixels[static_cast<size_t>(y * w * 4)]);
    }
    const int outW = w + kBlurMax * 2;
    pixels = multiEffectBlur(pixels, w, h, 4, outW, h, blur, kBlurMax, kBlurMax);
    cairo_surface_t* blurred = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, outW, h);
    for (int y = 0; y < h; ++y) {
        unsigned char* row = cairo_image_surface_get_data(blurred) + y * cairo_image_surface_get_stride(blurred);
        const float* in = &pixels[static_cast<size_t>(y * outW * 4)];
        for (int x = 0; x < outW; ++x, in += 4, row += 4) {
            const double dim = 0.1 * blur * in[3];
            for (int c = 0; c < 4; ++c) {
                row[c] = static_cast<unsigned char>(std::clamp((c < 3 ? in[c] - dim : in[c]) + 0.5, 0.0, in[3] + 0.5));
            }
        }
    }
    cairo_surface_mark_dirty(blurred);
    const double scale = 1 - 0.08 * blur;
    cairo_translate(cr, box.cx(), box.cy());
    cairo_scale(cr, scale, scale);
    cairo_set_source_surface(cr, blurred, -outW / 2.0, -h / 2.0);
    cairo_paint(cr);
    cairo_surface_destroy(blurred);
}

// ClippedFilledCircularProgress with an inverted icon mask.
void drawClippedCircularProgress(cairo_t* cr, const Rect& r, double value, const Color& primary,
                                 bool lightBleeding, const std::string& icon, const TextStyle& iconStyle) {
    const double lineWidth = 2;  // Appearance.rounding.unsharpen
    const double cx = r.cx();
    const double cy = r.cy();
    const double arcRadius = r.w / 2 - lineWidth / 2 - (lightBleeding ? 0.5 : 0.0);
    cairo_push_group(cr);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r.w / 2, 0, 2 * kPi);
    setColor(cr, withAlpha(primary, 0.5));  // colSecondary = transparentize(colPrimary, 0.5)
    cairo_fill(cr);
    if (std::isfinite(value)) {
        const double start = -kPi / 2;
        const double sweep = std::max(0.0, value) * 2 * kPi;
        cairo_new_path(cr);
        cairo_move_to(cr, cx, cy);
        cairo_line_to(cr, cx + arcRadius * std::cos(start), cy + arcRadius * std::sin(start));
        if (sweep > 0) cairo_arc(cr, cx, cy, arcRadius, start, start + sweep);
        cairo_line_to(cr, cx, cy);
        setColor(cr, primary);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, lineWidth);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_BEVEL);
        cairo_stroke(cr);
    }
    cairo_set_operator(cr, CAIRO_OPERATOR_DEST_OUT);
    drawText(cr, icon, iconStyle, r, Color{0, 0, 0, 1}, HAlign::Center, false);
    cairo_pop_group_to_source(cr);
    cairo_paint(cr);
}

// RoundCorner: the area between the corner point and a quarter circle.
void drawRoundCorner(cairo_t* cr, const Rect& r, bool left, bool top, const Color& color) {
    const double s = r.w;
    const double sx = left ? r.x : r.x + s;
    const double sy = top ? r.y : r.y + s;
    const double ccx = left ? r.x + s : r.x;
    const double ccy = top ? r.y + s : r.y;
    const double startAngle = left ? (top ? kPi : kPi / 2) : (top ? -kPi / 2 : 0);
    cairo_new_path(cr);
    cairo_move_to(cr, sx, sy);
    cairo_line_to(cr, ccx + s * std::cos(startAngle), ccy + s * std::sin(startAngle));
    cairo_arc(cr, ccx, ccy, s, startAngle, startAngle + kPi / 2);
    cairo_close_path(cr);
    setColor(cr, color);
    cairo_fill(cr);
}

std::string utilSymbol(UtilKind kind, const BarInputs& in, bool darkmode) {
    switch (kind) {
        case UtilKind::ScreenSnip: return "screenshot_region";
        case UtilKind::ScreenRecord: return "videocam";
        case UtilKind::ColorPicker: return "colorize";
        case UtilKind::Keyboard: return "keyboard";
        case UtilKind::Mic: return in.audio.sourceMuted ? "mic_off" : "mic";
        case UtilKind::DarkMode: return darkmode ? "light_mode" : "dark_mode";
        case UtilKind::PerformanceProfile: return "airwave";
    }
    return {};
}

double utilFill(UtilKind kind) {
    return (kind == UtilKind::ScreenSnip || kind == UtilKind::ScreenRecord || kind == UtilKind::ColorPicker) ? 1 : 0;
}

// RippleButton.buttonColor for the bar's two sidebar buttons.
Color sidebarButtonColor(const Theme& theme, bool toggled, bool buttonHovered, bool sideHovered) {
    if (toggled) return theme.color(buttonHovered ? "colSecondaryContainerHover" : "colSecondaryContainer");
    if (buttonHovered || sideHovered) return theme.color("colLayer1Hover");
    return Color::transparentize(theme.color("colLayer1Hover"), 1);
}

}  // namespace

BarRenderer::BarRenderer(std::filesystem::path iconsDir) : iconsDir_(std::move(iconsDir)) {}

TextSize BarRenderer::measure(const std::string& text, const TextStyle& style) const {
    return textMeasurer_.measure(text, style);
}

TextMeasure BarRenderer::measurer() const {
    return textMeasurer_.measurer();
}

const SvgIcon& BarRenderer::icon(const std::string& name) {
    if (name == iconName_) return icon_;
    iconName_ = name;
    const auto load = [&](const std::string& iconName) {
        std::ifstream in(iconsDir_ / (iconName + ".svg"));
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        return !text.empty() && icon_.parse(text);
    };
    if (!load(name)) load("linux-symbolic");  // CustomIcon falls back to an empty image; Tux is friendlier
    return icon_;
}

// CustomIcon { colorize: true }: the SVG's alpha filled with one color.
void BarRenderer::drawIcon(cairo_t* cr, const std::string& name, const Rect& rect, const Color& color) {
    const SvgIcon& svg = icon(name);
    if (svg.empty()) return;
    setColor(cr, color);
    svg.render(cr, rect.x, rect.y, rect.w, rect.h);
}

bool BarAnimations::running(Clock::time_point now) const {
    for (const auto& cell : occupied) {
        for (const Tween& t : cell) {
            if (t.running(now)) return true;
        }
    }
    return active.running(now) || interaction.running(now) || specialBlur.running(now) ||
           specialLength.running(now) || fx.running();
}

// Workspaces.qml appsGrid: the icon of each workspace's biggest window. While
// Super is held it shrinks into the corner and the number shows.
void BarRenderer::drawWorkspaceIcons(cairo_t* cr, const BarLayout& l, const BarInputs& in, const RenderContext& ctx,
                                     BarAnimations& anim) {
    if (!ctx.icons) return;
    constexpr double kShrunk = 0.55 / 0.69;  // workspaceIconSizeShrinked / workspaceIconSize
    constexpr double kShrunkMargin = -4;
    const AnimationSpec& fast = ctx.theme.animation.elementMoveFast;
    const AnimationSpec& small = ctx.theme.animation.elementMoveSmall;
    const bool enabled = ctx.config.getBool("bar.workspaces.showAppIcons", true);
    const double bw = l.workspaceButtonWidth;
    const double size = workspaceIconSize(bw);
    const int pixels = static_cast<int>(size) * ctx.scale;
    ctx.icons->setTint(ctx.theme.color(ctx.theme.m3colors.darkmode ? "colOnSecondaryContainer" : "colOnPrimary"),
                       ctx.config.getBool("bar.workspaces.monochromeIcons", true) ? 0.8 : 0.5);
    anim.iconClass.resize(l.workspaceCells.size());
    for (size_t i = 0; i < l.workspaceCells.size(); ++i) {
        const bool hasWindow = i < in.workspaceHasWindow.size() && in.workspaceHasWindow[i];
        const bool full = enabled && !in.superHeld;
        const double opacity = std::clamp(
            anim.fx.value(fxKey(kFxIconOpacity, i), 0, enabled && hasWindow ? 1 : 0, fast), 0.0, 1.0);
        const double margin = anim.fx.value(fxKey(kFxIconMargin, i), kShrunkMargin,
                                            full && hasWindow ? bw * (1 - 0.69) / 2 : kShrunkMargin, small);
        const double scale = anim.fx.value(fxKey(kFxIconScale, i), 1, full ? 1 : kShrunk, small);
        if (hasWindow && i < in.workspaceClass.size()) anim.iconClass[i] = in.workspaceClass[i];
        if (opacity <= 0 || scale <= 0) {
            if (!hasWindow) anim.iconClass[i].clear();
            continue;
        }
        cairo_surface_t* icon = ctx.icons->get(anim.iconClass[i], pixels, hasWindow);
        if (!icon) continue;
        const Rect& cell = l.workspaceCells[i];
        const double x = cell.right() - margin - size / 2;
        const double y = cell.bottom() - (cell.h - bw) / 2 - margin - size / 2;
        cairo_save(cr);
        cairo_translate(cr, x, y);
        cairo_scale(cr, scale / ctx.scale, scale / ctx.scale);
        cairo_set_source_surface(cr, icon, -pixels / 2.0, -pixels / 2.0);
        cairo_paint_with_alpha(cr, opacity);
        cairo_restore(cr);
    }
}

void BarRenderer::drawWorkspaces(cairo_t* cr, const BarLayout& l, const BarInputs& in, const RenderContext& ctx,
                                 BarAnimations& anim, BarAnimations::Clock::time_point now) {
    const Theme& theme = ctx.theme;
    const WorkspaceView& ws = in.workspaces;
    const double bw = l.workspaceButtonWidth;
    const double cy = l.workspaces.cy();
    const int shown = static_cast<int>(l.workspaceCells.size());
    const double activeSize = bw - l.activeWorkspaceMargin * 2;
    const AnimationSpec& small = theme.animation.elementMoveSmall;
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    const bool wsHovered = in.pointerInside && l.workspaces.contains(in.pointerX, in.pointerY) &&
                           l.middleCenterGroup.contains(in.pointerX, in.pointerY);

    // ---- Targets
    const bool activeInRange = ws.activeIndex >= 0 && ws.activeIndex < shown;
    if (activeInRange) anim.active.moveTo(ws.activeIndex, now);
    else anim.active.reset();
    const int interactionIndex = wsHovered ? workspaceHoverIndex(l, in.pointerX) : ws.activeIndex;
    const bool interactionInRange = interactionIndex >= 0 && interactionIndex < shown;
    if (interactionInRange) anim.interaction.moveTo(interactionIndex, now);
    else anim.interaction.reset();

    const auto occupiedAt = [&ws, shown](int i) {
        return i >= 0 && i < shown && i < static_cast<int>(ws.occupied.size()) && ws.occupied[static_cast<size_t>(i)];
    };
    if (anim.occupied.size() != static_cast<size_t>(shown)) {
        anim.occupied.assign(static_cast<size_t>(shown), {});
        anim.placed = false;
    }
    const auto follow = [&](Tween& t, double target, const AnimationSpec& spec) {
        if (anim.placed) t.animateTo(target, spec, now);
        else t.jump(target);
    };
    for (int i = 0; i < shown; ++i) {
        // Over-stretched towards occupied neighbours, so runs join up.
        const double here = occupiedAt(i);
        const double before = occupiedAt(i - 1);
        const double after = occupiedAt(i + 1);
        auto& [width, length, offset] = anim.occupied[static_cast<size_t>(i)];
        follow(width, bw * here, small);
        follow(length, bw * (1 + 0.5 * before + 0.5 * after) * here, small);
        follow(offset, (here > 0 ? -0.5 * before : 0.5) * bw, small);
    }
    follow(anim.specialBlur, ws.specialActive && !wsHovered ? 1 : 0, small);
    anim.placed = true;
    // elementMoveSmall overshoots: the scale follows, opacities clamp.
    const double blur = anim.specialBlur.value(now);
    const double blurOpacity = std::clamp(blur, 0.0, 1.0);

    // ---- regularWorkspaces
    cairo_save(cr);
    cairo_t* const window = cr;
    cairo_surface_t* layer = nullptr;
    if (blurOpacity > 0) {
        // Drawn into a picture of its own (layer.enabled) at full size, which
        // is blurred and then scaled.
        layer = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, static_cast<int>(std::ceil(l.workspaces.w)),
                                           static_cast<int>(std::ceil(l.workspaces.h)));
        cr = cairo_create(layer);
        cairo_translate(cr, -l.workspaces.x, -l.workspaces.y);
    }

    // Occupied pills: one path, so overlapping cells do not add up (the QML
    // masks one coloured layer with them).
    bool anyOccupied = false;
    cairo_save(cr);
    cairo_rectangle(cr, l.workspaces.x, cy - bw / 2, shown * bw, bw);
    cairo_clip(cr);
    cairo_new_path(cr);
    for (int i = 0; i < shown; ++i) {
        const auto& [width, length, offset] = anim.occupied[static_cast<size_t>(i)];
        const double thickness = width.value(now);
        const double extent = length.value(now);
        if (thickness <= 0 || extent <= 0) continue;
        roundedRect(cr, {l.workspaces.x + i * bw + offset.value(now), cy - thickness / 2, extent, thickness},
                    std::min(thickness, extent) / 2);
        anyOccupied = true;
    }
    if (anyOccupied) {
        setColor(cr, Color::transparentize(theme.m3("m3secondaryContainer"), 0.4));
        cairo_fill(cr);
    }
    cairo_restore(cr);

    // TrailingIndicator
    const auto indicatorRect = [&](const TabIndexPair& pair) {
        const double low = pair.low(now);
        return Rect{l.workspaces.x + low * bw + l.activeWorkspaceMargin, cy - activeSize / 2,
                    (pair.high(now) - low) * bw + activeSize, activeSize};
    };
    const Color primary = theme.color("colPrimary");
    const Rect activePill = activeInRange ? indicatorRect(anim.active) : Rect{};
    if (activeInRange) fillRounded(cr, activePill, activeSize / 2, primary);

    // Interaction indicator: StateOverlay with drag (0.16, always on), hover
    // (0.08) and press (0.1) layers of colPrimary, each behind a FadeLoader.
    const double hover = anim.fx.value(fxKey(kFxWorkspaceHover), 0, wsHovered ? 1 : 0, fast);
    const double press = anim.fx.value(fxKey(kFxWorkspacePress), 0, wsHovered && in.pointerPressed ? 1 : 0, fast);
    if (interactionInRange) {
        const Rect r = indicatorRect(anim.interaction);
        fillRounded(cr, r, activeSize / 2, withAlpha(primary, 0.16));
        if (hover > 0) fillRounded(cr, r, activeSize / 2, withAlpha(primary, 0.08 * hover));
        if (press > 0) fillRounded(cr, r, activeSize / 2, withAlpha(primary, 0.1 * press));
    }

    // Numbers and dots, crossfading.
    const bool alwaysShowNumbers = ctx.config.getBool("bar.workspaces.alwaysShowNumbers", false);
    const bool showAppIcons = ctx.config.getBool("bar.workspaces.showAppIcons", true);
    const bool useNerdFont = ctx.config.getBool("bar.workspaces.useNerdFont", false);
    const auto drawCell = [&](int i, double numberOpacity, const Color& content) {
        const size_t idx = static_cast<size_t>(i);
        const Rect cell = l.workspaceCells[idx];
        if (numberOpacity > 0) {
            const std::string& label = l.workspaceLabels[idx];
            const double px = theme.pixelSize.small - ((static_cast<double>(label.size()) - 1) * (label != "10") * 2);
            TextStyle style = styledText(theme, label, px);
            if (useNerdFont) style = {theme.fontFamily.iconNerd, px, ""};
            drawText(cr, label, style, {cell.x, cy - bw / 2, bw, bw}, withAlpha(content, numberOpacity),
                     HAlign::Center, false);
        }
        if (numberOpacity < 1) {
            const double d = bw * 0.18;
            cairo_new_path(cr);
            cairo_arc(cr, cell.cx(), cy, d / 2, 0, 2 * kPi);
            setColor(cr, withAlpha(content, 1 - numberOpacity));
            cairo_fill(cr);
        }
    };
    const Color onPrimary = theme.color("colOnPrimary");
    // Colorizer { source: activeIndicator }: colOnPrimary times the luma of the
    // indicator, brightened by 1 - lightness of colOnSecondaryContainer.
    const double gray = 0.299 * primary.r + 0.587 * primary.g + 0.114 * primary.b
                      + 1 - theme.color("colOnSecondaryContainer").hslLightness();
    const Color onActive{clamp01(onPrimary.r * gray), clamp01(onPrimary.g * gray), clamp01(onPrimary.b * gray), onPrimary.a};
    for (int i = 0; i < shown; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const bool hasWindow = idx < in.workspaceHasWindow.size() && in.workspaceHasWindow[idx];
        bool showingNumbers = false;
        if (in.superHeld) showingNumbers = true;
        else if (in.screenLocked) showingNumbers = false;
        else if (alwaysShowNumbers && (!showAppIcons || !hasWindow)) showingNumbers = true;
        const double numbers = std::clamp(
            anim.fx.value(fxKey(kFxNumbers, idx), 0, showingNumbers ? 1 : 0, fast), 0.0, 1.0);
        // Colorizer: colOnPrimary wherever the (moving) active indicator is.
        const double left = l.workspaceCells[idx].x + l.activeWorkspaceMargin;
        const double right = left + activeSize;
        const bool covered = activeInRange && activePill.x <= left + 0.01 && activePill.right() >= right - 0.01;
        const bool touched = activeInRange && activePill.x < right && activePill.right() > left;
        const Color content = theme.color(occupiedAt(i) ? "colOnSecondaryContainer" : "colOnLayer1Inactive");
        // Its mask is a smooth step of the number's alpha: the translucent
        // colour of an empty workspace mostly keeps its own.
        const Color marked = withAlpha(onActive, content.a * content.a * (3 - 2 * content.a));
        if (!covered || content.a < 1) drawCell(i, numbers, content);
        if (covered) {
            drawCell(i, numbers, marked);
        } else if (touched) {
            cairo_save(cr);
            cairo_new_path(cr);
            roundedRect(cr, activePill, activeSize / 2);
            cairo_clip(cr);
            drawCell(i, numbers, marked);
            cairo_restore(cr);
        }
    }

    drawWorkspaceIcons(cr, l, in, ctx, anim);

    if (blurOpacity > 0) {
        cairo_destroy(cr);
        cr = window;
        paintBlurred(cr, layer, l.workspaces, blur);
        cairo_surface_destroy(layer);
    }
    cairo_restore(cr);

    // ---- Special workspace pill (a FadeLoader: scale 0.8 + 0.2 * specialBlur)
    if (blurOpacity > 0) {
        const TextStyle style = styledText(theme, ws.specialName, bw * 0.5);
        const double length = measure(ws.specialName, style).width + activeSize;
        if (anim.specialLength.to <= 0) anim.specialLength.jump(length);
        else anim.specialLength.animateTo(length, theme.animation.elementMoveEnter, now);
        const double scale = 0.8 + 0.2 * blur;
        const Rect pill = centeredIn(l.workspaces, anim.specialLength.value(now), activeSize);
        cairo_save(cr);
        cairo_rectangle(cr, pill.x - bw, pill.y - bw / 2, pill.w + bw * 2, pill.h + bw);
        cairo_clip(cr);
        cairo_push_group(cr);
        fillRounded(cr, pill, activeSize / 2, primary);
        drawText(cr, ws.specialName, style, pill, onPrimary, HAlign::Center, false);
        paintScaledGroup(cr, pill.cx(), pill.cy(), scale, blurOpacity);
        cairo_restore(cr);
    } else if (!anim.specialBlur.running(now)) {
        anim.specialLength.jump(0);  // unloaded
    }
}

void BarRenderer::render(cairo_t* cr, const BarLayout& l, const BarInputs& in, const RenderContext& ctx,
                         BarAnimations& anim, BarAnimations::Clock::time_point now) {
    const Theme& theme = ctx.theme;
    Effects& fx = anim.fx;
    fx.begin(now);
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    if (!l.visible) {
        fx.end();
        cairo_restore(cr);
        return;
    }

    const auto hovered = [&](const Rect& r) { return in.pointerInside && r.contains(in.pointerX, in.pointerY); };
    const Color colLayer0 = theme.color("colLayer0");
    const Color colOnLayer1 = theme.color("colOnLayer1");

    // ---- Background, shadow, round decorators (Bar.qml / BarContent.qml)
    if (l.floatShadow) drawShadow(cr, l.background, l.backgroundRadius, theme.color("colShadow"),
                                  0.9 * theme.sizes.elevationMargin);
    if (l.showBackground) fillRounded(cr, l.background, l.backgroundRadius, colLayer0);
    if (l.backgroundBorder) {
        const Rect b = l.background;
        cairo_new_path(cr);
        roundedRect(cr, {b.x + 0.5, b.y + 0.5, b.w - 1, b.h - 1}, l.backgroundRadius - 0.5);
        setColor(cr, theme.color("colLayer0Border"));
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
    }
    if (l.corners) {
        drawRoundCorner(cr, l.leftCorner, true, !l.bottom, colLayer0);
        drawRoundCorner(cr, l.rightCorner, false, !l.bottom, colLayer0);
    }

    // ---- BarGroup backgrounds
    if (!l.borderless) {
        for (const Rect& g : {l.leftCenterGroup, l.middleCenterGroup, l.rightCenterGroup}) {
            fillRounded(cr, {g.x, g.y + 4, g.w, g.h - 8}, theme.rounding.small, theme.color("colLayer1"));
        }
    }

    // ---- Resources
    for (const ResourceSlot& slot : l.resourceSlots) {
        if (!slot.shown) continue;
        drawClippedCircularProgress(cr, slot.circle, slot.percentage,
                                    theme.color(slot.warning ? "colError" : "colOnSecondaryContainer"),
                                    !slot.warning, slot.icon,
                                    materialSymbol(theme, theme.pixelSize.normal, 1, 600));
        const std::string pct = std::to_string(static_cast<int>(std::lround(slot.percentage * 100)));
        drawText(cr, pct, styledText(theme, pct, theme.pixelSize.small), slot.text, colOnLayer1, HAlign::Center, false);
    }

    // ---- Media
    if (l.mediaVisible) {
        const double progress = in.mediaHasPlayer ? in.mediaProgress : std::nan("");
        drawClippedCircularProgress(cr, l.mediaCircle, progress, theme.color("colOnSecondaryContainer"), true,
                                    in.mediaPlaying ? "pause" : "music_note",
                                    materialSymbol(theme, theme.pixelSize.normal, 1));
        if (l.verbose) {
            std::string text = in.mediaCleanTitle.empty() ? ctx.translation.tr("No media") : in.mediaCleanTitle;
            if (!in.mediaArtist.empty()) text += " • " + in.mediaArtist;
            drawText(cr, text, styledText(theme, text, theme.pixelSize.small), l.mediaText, colOnLayer1,
                     HAlign::Center, true);
        }
    }

    drawWorkspaces(cr, l, in, ctx, anim, now);

    // ---- Clock (RowLayout centred, spacing 4)
    {
        const std::string time = formatDateTime(ctx.now, ctx.config.getString("time.format", "hh:mm"));
        const std::string date = formatDateTime(ctx.now, ctx.config.getString("time.dateFormat", "ddd, dd/MM"));
        const TextStyle timeStyle = styledText(theme, time, theme.pixelSize.large);
        const TextStyle bulletStyle = styledText(theme, "•", theme.pixelSize.small);
        const TextStyle dateStyle = styledText(theme, date, theme.pixelSize.small);
        const double tw = measure(time, timeStyle).width;
        const double bw = l.showDate ? measure("•", bulletStyle).width : 0;
        const double dw = l.showDate ? measure(date, dateStyle).width : 0;
        const double total = tw + (l.showDate ? 4 + bw + 4 + dw : 0);
        double x = l.clock.x + (l.clock.w - total) / 2.0;
        drawText(cr, time, timeStyle, {x, l.clock.y, tw, l.clock.h}, colOnLayer1, HAlign::Left, false);
        if (l.showDate) {
            x += tw + 4;
            drawText(cr, "•", bulletStyle, {x, l.clock.y, bw, l.clock.h}, colOnLayer1, HAlign::Left, false);
            x += bw + 4;
            drawText(cr, date, dateStyle, {x, l.clock.y, dw, l.clock.h}, colOnLayer1, HAlign::Left, false);
        }
    }

    // ---- UtilButtons (CircleUtilButton = RippleButton, radius rounding.small)
    if (l.utilVisible) {
        for (const UtilButton& button : l.utilButtonList) {
            const Color hover = theme.color("colLayer1Hover");
            const Color rest = Color::transparentize(hover, 1);
            fx.rippleButton(cr, fxKey(kFxUtilButton, static_cast<size_t>(button.kind)), button.rect,
                            theme.rounding.small, rest, hovered(button.rect) ? hover : rest,
                            theme.color("colLayer1Active"), button.rect.contains(in.pressX, in.pressY), in.pressX,
                            in.pressY, theme);
            const std::string symbol = utilSymbol(button.kind, in, theme.m3colors.darkmode);
            drawText(cr, symbol, materialSymbol(theme, theme.pixelSize.large, utilFill(button.kind)), button.rect,
                     theme.color("colOnLayer2"), HAlign::Center, false);
        }
    }

    // ---- BatteryIndicator (ClippedProgressBar, text/bolt cut out)
    if (l.batteryVisible) {
        const bool isLow = in.battery.percentage <= ctx.config.getInt("battery.low", 20) / 100.0;
        const Color highlight = (isLow && !in.battery.charging) ? theme.m3("m3error")
                                                                : theme.color("colOnSecondaryContainer");
        const Rect bar = l.batteryBar;
        cairo_push_group(cr);
        fillRounded(cr, bar, bar.h / 2, withAlpha(highlight, 0.5));
        // roundingMask: the fill (unsharpen corners) is clipped to the track's pill shape.
        cairo_save(cr);
        cairo_new_path(cr);
        roundedRect(cr, bar, bar.h / 2);
        cairo_clip(cr);
        fillRounded(cr, {bar.x, bar.y, bar.w * std::clamp(in.battery.percentage, 0.0, 1.0), bar.h},
                    theme.rounding.unsharpen, highlight);
        cairo_restore(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_DEST_OUT);
        const std::string text = std::to_string(static_cast<int>(std::lround(in.battery.percentage * 100)));
        const TextStyle textStyle{theme.fontFamily.main, 13, text.size() > 2 ? "wght=500" : "wght=600"};
        const double textWidth = measure(text, textStyle).width;
        const bool bolt = in.battery.charging && in.battery.percentage < 1;
        const TextStyle boltStyle = materialSymbol(theme, theme.pixelSize.smaller, 1);
        const double boltWidth = bolt ? measure("bolt", boltStyle).width - 4 : 0;
        double x = bar.x + (bar.w - (boltWidth + textWidth)) / 2.0;
        if (bolt) {
            drawText(cr, "bolt", boltStyle, {x - 2, bar.y, boltWidth + 4, bar.h}, Color{0, 0, 0, 1}, HAlign::Center, false);
            x += boltWidth;
        }
        drawText(cr, text, textStyle, {x, bar.y, textWidth, bar.h}, Color{0, 0, 0, 1}, HAlign::Left, false);
        cairo_pop_group_to_source(cr);
        cairo_paint(cr);
    }

    // ---- ScrollHints (Revealers, open while the side's mouse area is hovered;
    // below the side's row). Column of three 14 px symbols, spacing -5.
    const auto scrollHint = [&](const Rect& side, bool left, const std::string& icon) {
        const double w = 14;
        const double shown = std::min(
            w, fx.value(fxKey(kFxScrollHint, left ? 0 : 1), 0, hovered(side) ? w : 0, theme.animation.elementMoveEnter));
        if (shown <= 0) return;
        const TextStyle style = materialSymbol(theme, 14, 0);
        const double symbolH = textMeasurer_.lineHeight(style);  // Qt: 17 at 14 px
        const double h = symbolH * 3 - 10;
        // The column keeps to the Revealer's inner edge and is clipped by it.
        const double clipX = left ? side.x : side.right() - shown;
        const double x = left ? side.x + shown - w : clipX;
        const double y = side.y + side.h / 2 - h / 2;
        const Color c = theme.color("colSubtext");
        const char* names[3] = {"keyboard_arrow_up", icon.c_str(), "keyboard_arrow_down"};
        cairo_save(cr);
        if (shown < w) {
            cairo_rectangle(cr, clipX, side.y, shown, side.h);
            cairo_clip(cr);
        }
        for (int i = 0; i < 3; ++i) {
            drawText(cr, names[i], style, {x, y + i * (symbolH - 5), w, symbolH}, c, HAlign::Left, false);
        }
        cairo_restore(cr);
    };
    scrollHint(l.leftSide, true, in.gamma == 100 ? "light_mode" : "wb_twilight");
    scrollHint(l.rightSide, false, "volume_up");

    // The two sidebar RippleButtons; `toggled` also changes over IPC, so their
    // colour is followed all the time.
    const auto sidebarButton = [&](const Rect& button, const Rect& side, bool toggled, size_t index) {
        fillRounded(cr, button, theme.rounding.full,
                    fx.color(fxKey(kFxSidebarButton, index),
                             sidebarButtonColor(theme, toggled, hovered(button), hovered(side)),
                             theme.animation.elementMoveFast));
        fx.ripple(cr, fxKey(kFxSidebarButton, index), button, theme.rounding.full,
                  theme.color(toggled ? "colSecondaryContainerActive" : "colLayer1Active"),
                  button.contains(in.pressX, in.pressY), in.pressX, in.pressY, theme);
    };

    // ---- Left side: sidebar button + active window
    if (l.leftButtonVisible) {
        sidebarButton(l.leftButton, l.leftSide, in.sidebarLeftOpen, 0);
        drawIcon(cr, ctx.leftIconName, l.leftButtonIcon, theme.color("colOnLayer0"));
    }
    if (l.activeWindowVisible) {
        const WorkspaceView& ws = in.workspaces;
        const std::string app = ws.appFallback ? ctx.translation.tr("Desktop") : ws.appText;
        const std::string title = ws.titleFallback
            ? ctx.translation.tr("Workspace") + " " + std::to_string(ws.activeWorkspace)
            : ws.titleText;
        const TextStyle appStyle = styledText(theme, app, theme.pixelSize.smaller);
        const TextStyle titleStyle = styledText(theme, title, theme.pixelSize.small);
        const double h1 = measure(app.empty() ? " " : app, appStyle).height;
        const double h2 = measure(title.empty() ? " " : title, titleStyle).height;
        const double top = l.activeWindow.cy() - (h1 + h2 - 4) / 2.0;  // ColumnLayout spacing -4
        drawText(cr, app, appStyle, {l.activeWindow.x, top, l.activeWindow.w, h1}, theme.color("colSubtext"),
                 HAlign::Left, true);
        drawText(cr, title, titleStyle, {l.activeWindow.x, top + h1 - 4, l.activeWindow.w, h2},
                 theme.color("colOnLayer0"), HAlign::Left, true);
    }

    // ---- SysTray
    if (l.trayVisible) {
        if (l.trayOverflowVisible) {
            const Rect& bg = l.trayOverflowBackground;
            const bool open = in.trayOverflowOpen;
            const bool over = hovered(l.trayOverflowButton);
            const Color target = open ? theme.color(over ? "colSecondaryContainerHover" : "colSecondaryContainer")
                                      : over ? theme.color("colLayer1Hover")
                                             : Color::transparentize(theme.color("colLayer1Hover"), 1);
            fillRounded(cr, bg, theme.rounding.small,
                        fx.color(fxKey(kFxTrayOverflow), target, theme.animation.elementMoveFast));
            fx.ripple(cr, fxKey(kFxTrayOverflow), bg, theme.rounding.small,
                      theme.color(open ? "colSecondaryContainerActive" : "colLayer1Active"),
                      l.trayOverflowButton.contains(in.pressX, in.pressY), in.pressX, in.pressY, theme);
            // MaterialSymbol centred in the button, `Behavior on rotation`. Drawn
            // flat and turned as a picture (the font cache is never rotated).
            const double angle = fx.value(fxKey(kFxTrayChevron), open ? 180 : 0, theme.animation.elementMoveFast);
            const TextStyle style = materialSymbol(theme, theme.pixelSize.larger, 0);
            const TextSize size = measure("expand_more", style);
            const Rect& b = l.trayOverflowButton;
            // anchors.centerIn puts the item on whole pixels.
            const Rect symbol{b.cx() - size.width / 2, std::floor(b.cy() - size.height / 2), size.width, size.height};
            const Color color = theme.color(open ? "colOnSecondaryContainer" : "colOnLayer2");
            if (angle == 0) {
                drawText(cr, "expand_more", style, symbol, color, HAlign::Center, false);
            } else {
                cairo_push_group(cr);
                drawText(cr, "expand_more", style, symbol, color, HAlign::Center, false);
                cairo_pattern_t* picture = cairo_pop_group(cr);
                // Turned about the Text item's centre: its height is the font's
                // line height, its top on a whole pixel.
                const double itemH = std::ceil(textMeasurer_.lineHeight(style) - 1e-6);
                const double pivotY = std::round(b.cy() - itemH / 2) + itemH / 2;
                cairo_save(cr);
                cairo_translate(cr, symbol.cx(), pivotY);
                cairo_rotate(cr, angle * kPi / 180);
                cairo_translate(cr, -symbol.cx(), -pivotY);
                cairo_set_source(cr, picture);
                cairo_pattern_set_filter(picture, CAIRO_FILTER_GOOD);
                cairo_paint(cr);
                cairo_restore(cr);
                cairo_pattern_destroy(picture);
            }
        }
        if (ctx.trayIcons) {
            for (size_t i = 0; i < l.trayItems.size() && i < in.trayPinned.size(); ++i) {
                drawTrayItem(cr, *ctx.trayIcons, *in.trayPinned[i], l.trayItems[i], ctx.trayTint, ctx.scale);
            }
        }
        if (l.traySeparatorVisible) {
            drawText(cr, "•", styledText(theme, "•", theme.pixelSize.larger), l.traySeparator,
                     theme.color("colSubtext"), HAlign::Left, false);
        }
    }

    // ---- Weather
    if (l.weatherVisible) {
        const Rect& g = l.weatherGroup;
        if (!l.borderless) fillRounded(cr, {g.x, g.y + 4, g.w, g.h - 8}, theme.rounding.small, theme.color("colLayer1"));
        drawText(cr, in.weatherSymbol, materialSymbol(theme, theme.pixelSize.large, 0), l.weatherIcon, colOnLayer1,
                 HAlign::Center, false);
        drawText(cr, in.weatherTemp, styledText(theme, in.weatherTemp, theme.pixelSize.small), l.weatherText,
                 colOnLayer1, HAlign::Left, false);
    }

    // ---- Right side: sidebar button with indicators
    {
        sidebarButton(l.rightButton, l.rightSide, in.sidebarRightOpen, 1);
        const Color colText = fx.color(
            fxKey(kFxSidebarText),
            in.sidebarRightOpen ? theme.m3("m3onSecondaryContainer") : theme.color("colOnLayer0"),
            theme.animation.elementMoveFast);
        for (const Indicator& indicator : l.indicators) {
            drawText(cr, indicator.text, indicator.style, indicator.rect, colText, HAlign::Center, false);
        }
        if (const Rect& ping = l.notificationPing; ping.w > 0) {
            fillRounded(cr, ping, ping.h / 2, theme.color("colOnLayer0"));
            drawText(cr, l.notificationCount, styledText(theme, l.notificationCount, theme.pixelSize.smallest), ping,
                     theme.color("colLayer0"), HAlign::Center, false);
        }
    }

    fx.end();
    cairo_restore(cr);
}

}  // namespace codenamemeep
