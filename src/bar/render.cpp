#include "bar/render.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>

#include <map>
#include <sstream>

#include <hb-ot.h>
#include <pango/pangocairo.h>

namespace codenamemeep {

namespace {

constexpr double kPi = std::numbers::pi;

void setColor(cairo_t* cr, const Color& c) {
    cairo_set_source_rgba(cr, c.r, c.g, c.b, c.a);
}

Rect centeredIn(const Rect& outer, double w, double h) {
    return {outer.x + (outer.w - w) / 2.0, outer.y + (outer.h - h) / 2.0, w, h};
}

Color withAlpha(Color c, double factor) {
    c.a *= factor;
    return c;
}

void roundedRect(cairo_t* cr, const Rect& r, double radius) {
    const double rad = std::clamp(radius, 0.0, std::min(r.w, r.h) / 2.0);
    cairo_new_sub_path(cr);
    if (rad <= 0) {
        cairo_rectangle(cr, r.x, r.y, r.w, r.h);
        return;
    }
    cairo_arc(cr, r.x + r.w - rad, r.y + rad, rad, -kPi / 2, 0);
    cairo_arc(cr, r.x + r.w - rad, r.y + r.h - rad, rad, 0, kPi / 2);
    cairo_arc(cr, r.x + rad, r.y + r.h - rad, rad, kPi / 2, kPi);
    cairo_arc(cr, r.x + rad, r.y + rad, rad, kPi, 1.5 * kPi);
    cairo_close_path(cr);
}

void fillRounded(cairo_t* cr, const Rect& r, double radius, const Color& c) {
    if (r.w <= 0 || r.h <= 0 || c.a <= 0) return;
    cairo_new_path(cr);
    roundedRect(cr, r, radius);
    setColor(cr, c);
    cairo_fill(cr);
}

// The font's default optical size, or a negative value without an opsz axis.
double defaultOpticalSize(PangoContext* context, const std::string& family) {
    static std::map<std::string, double> cache;
    if (const auto it = cache.find(family); it != cache.end()) return it->second;
    double value = -1;
    PangoFontDescription* desc = pango_font_description_new();
    pango_font_description_set_family(desc, family.c_str());
    pango_font_description_set_absolute_size(desc, 16 * PANGO_SCALE);
    if (PangoFont* font = pango_context_load_font(context, desc)) {
        if (hb_font_t* hb = pango_font_get_hb_font(font)) {
            hb_ot_var_axis_info_t info;
            if (hb_ot_var_find_axis_info(hb_font_get_face(hb), HB_OT_TAG_VAR_AXIS_OPTICAL_SIZE, &info)) {
                value = info.default_value;
            }
        }
        g_object_unref(font);
    }
    pango_font_description_free(desc);
    cache[family] = value;
    return value;
}

PangoLayout* makeLayout(cairo_t* cr, const std::string& text, const TextStyle& style) {
    PangoLayout* layout = pango_cairo_create_layout(cr);
    PangoFontDescription* desc = pango_font_description_new();
    pango_font_description_set_family(desc, style.family.c_str());
    pango_font_description_set_absolute_size(desc, style.pixelSize * PANGO_SCALE);
    // Pango derives `opsz` from the point size; Qt renders the font's default
    // instance unless the QML sets the axis (MaterialSymbol does). Pin the
    // default so text widths match the QML bar.
    std::string variations = style.variations;
    if (variations.find("opsz") == std::string::npos) {
        const double opsz = defaultOpticalSize(pango_layout_get_context(layout), style.family);
        if (opsz > 0) {
            std::ostringstream axis;
            axis << (variations.empty() ? "" : ",") << "opsz=" << opsz;
            variations += axis.str();
        }
    }
    if (!variations.empty()) pango_font_description_set_variations(desc, variations.c_str());
    pango_layout_set_font_description(layout, desc);
    pango_font_description_free(desc);
    pango_layout_set_text(layout, text.c_str(), -1);
    return layout;
}

enum class HAlign { Left, Center };

// StyledText: vertically centred in `box`; elided on the right when `elide`.
void drawText(cairo_t* cr, const std::string& text, const TextStyle& style, const Rect& box,
              const Color& color, HAlign align, bool elide) {
    if (text.empty() || box.w <= 0) return;
    PangoLayout* layout = makeLayout(cr, text, style);
    pango_layout_set_alignment(layout, align == HAlign::Center ? PANGO_ALIGN_CENTER : PANGO_ALIGN_LEFT);
    if (elide) {
        pango_layout_set_width(layout, static_cast<int>(box.w * PANGO_SCALE));
        pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    }
    PangoRectangle logical;
    pango_layout_get_pixel_extents(layout, nullptr, &logical);
    double x = box.x;
    if (!elide && align == HAlign::Center) x = box.x + (box.w - logical.width) / 2.0 - logical.x;
    const double y = box.y + (box.h - logical.height) / 2.0 - logical.y;
    cairo_save(cr);
    setColor(cr, color);
    cairo_move_to(cr, std::round(x), std::round(y));
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr);
    g_object_unref(layout);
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

// Approximates StyledRectangularShadow (blur 9, spread 1, offset 0,1).
void drawShadow(cairo_t* cr, const Rect& r, double radius, const Color& shadow, double blur) {
    const int steps = std::max(1, static_cast<int>(std::ceil(blur)));
    for (int i = steps; i >= 1; --i) {
        const double grow = 1 + i;
        const Rect layer{r.x - grow, r.y + 1 - grow, r.w + grow * 2, r.h + grow * 2};
        fillRounded(cr, layer, radius + grow, withAlpha(shadow, 1.0 / (steps + 1)));
    }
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

BarRenderer::BarRenderer(std::filesystem::path iconsDir) : iconsDir_(std::move(iconsDir)) {
    measureSurface_ = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
    measureCr_ = cairo_create(measureSurface_);
}

BarRenderer::~BarRenderer() {
    cairo_destroy(measureCr_);
    cairo_surface_destroy(measureSurface_);
}

TextSize BarRenderer::measure(const std::string& text, const TextStyle& style) const {
    PangoLayout* layout = makeLayout(measureCr_, text, style);
    PangoRectangle logical;
    pango_layout_get_pixel_extents(layout, nullptr, &logical);
    g_object_unref(layout);
    return {static_cast<double>(logical.width), static_cast<double>(logical.height)};
}

TextMeasure BarRenderer::measurer() const {
    return [this](const std::string& text, const TextStyle& style) { return measure(text, style); };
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

void BarRenderer::render(cairo_t* cr, const BarLayout& l, const BarInputs& in, const RenderContext& ctx) {
    const Theme& theme = ctx.theme;
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    if (!l.visible) {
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
            std::string text = in.mediaTitle.empty() ? ctx.translation.tr("No media") : in.mediaTitle;
            if (!in.mediaArtist.empty()) text += " • " + in.mediaArtist;
            drawText(cr, text, styledText(theme, text, theme.pixelSize.small), l.mediaText, colOnLayer1,
                     HAlign::Center, true);
        }
    }

    // ---- Workspaces
    {
        const WorkspaceView& ws = in.workspaces;
        const double bw = l.workspaceButtonWidth;
        const double cy = l.workspaces.cy();
        const bool wsHovered = hovered(l.workspaces) && hovered(l.middleCenterGroup);
        const double specialBlur = (ws.specialActive && !wsHovered) ? 1 : 0;
        const int shown = static_cast<int>(l.workspaceCells.size());

        cairo_save(cr);
        if (specialBlur > 0) {
            // scale: 1 - 0.08 * specialBlur, blurred and dimmed (approximated by opacity).
            cairo_translate(cr, l.workspaces.cx(), cy);
            cairo_scale(cr, 0.92, 0.92);
            cairo_translate(cr, -l.workspaces.cx(), -cy);
            cairo_push_group(cr);
        }

        // Occupied pills: neighbouring occupied cells merge into one pill.
        const Color occupiedColor = Color::transparentize(theme.m3("m3secondaryContainer"), 0.4);
        for (int i = 0; i < shown;) {
            if (i >= static_cast<int>(ws.occupied.size()) || !ws.occupied[static_cast<size_t>(i)]) {
                ++i;
                continue;
            }
            int j = i;
            while (j + 1 < shown && j + 1 < static_cast<int>(ws.occupied.size()) && ws.occupied[static_cast<size_t>(j + 1)]) ++j;
            const Rect pill{l.workspaces.x + i * bw, cy - bw / 2, (j - i + 1) * bw, bw};
            fillRounded(cr, pill, bw / 2, occupiedColor);
            i = j + 1;
        }

        const double activeSize = bw - l.activeWorkspaceMargin * 2;
        const auto indicatorRect = [&](int index) {
            return Rect{l.workspaces.x + index * bw + l.activeWorkspaceMargin, cy - activeSize / 2, activeSize, activeSize};
        };
        const bool activeInRange = ws.activeIndex >= 0 && ws.activeIndex < shown;
        if (activeInRange) fillRounded(cr, indicatorRect(ws.activeIndex), activeSize / 2, theme.color("colPrimary"));

        // Interaction indicator: StateOverlay with drag (0.16, always on),
        // hover (0.08) and press (0.1) layers of colPrimary.
        const int interactionIndex = wsHovered ? workspaceHoverIndex(l, in.pointerX) : ws.activeIndex;
        if (interactionIndex >= 0 && interactionIndex < shown) {
            const Rect r = indicatorRect(interactionIndex);
            const Color primary = theme.color("colPrimary");
            fillRounded(cr, r, activeSize / 2, withAlpha(primary, 0.16));
            if (wsHovered) fillRounded(cr, r, activeSize / 2, withAlpha(primary, 0.08));
            if (wsHovered && in.pointerPressed) fillRounded(cr, r, activeSize / 2, withAlpha(primary, 0.1));
        }

        const bool alwaysShowNumbers = ctx.config.getBool("bar.workspaces.alwaysShowNumbers", false);
        const bool showAppIcons = ctx.config.getBool("bar.workspaces.showAppIcons", true);
        const bool useNerdFont = ctx.config.getBool("bar.workspaces.useNerdFont", false);
        for (int i = 0; i < shown; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const bool occupied = idx < ws.occupied.size() && ws.occupied[idx];
            const bool hasWindow = idx < in.workspaceHasWindow.size() && in.workspaceHasWindow[idx];
            Color content = theme.color(occupied ? "colOnSecondaryContainer" : "colOnLayer1Inactive");
            if (activeInRange && i == ws.activeIndex) content = theme.color("colOnPrimary");  // Colorizer
            const Rect cell = l.workspaceCells[idx];
            bool showingNumbers = false;
            if (in.superHeld) showingNumbers = true;
            else if (in.screenLocked) showingNumbers = false;
            else if (alwaysShowNumbers && (!showAppIcons || !hasWindow)) showingNumbers = true;
            if (showingNumbers) {
                const std::string& label = l.workspaceLabels[idx];
                const double px = theme.pixelSize.small - ((static_cast<double>(label.size()) - 1) * (label != "10") * 2);
                TextStyle style = styledText(theme, label, px);
                if (useNerdFont) style = {theme.fontFamily.iconNerd, px, ""};
                drawText(cr, label, style, {cell.x, cy - bw / 2, bw, bw}, content, HAlign::Center, false);
            } else {
                const double d = bw * 0.18;
                cairo_new_path(cr);
                cairo_arc(cr, cell.cx(), cy, d / 2, 0, 2 * kPi);
                setColor(cr, content);
                cairo_fill(cr);
            }
        }

        if (specialBlur > 0) {
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, 0.45);
        }
        cairo_restore(cr);

        if (specialBlur > 0) {
            const TextStyle style = styledText(theme, ws.specialName, bw * 0.5);
            const double tw = measure(ws.specialName, style).width;
            const Rect pill = centeredIn(l.workspaces, tw + activeSize, activeSize);
            fillRounded(cr, pill, activeSize / 2, theme.color("colPrimary"));
            drawText(cr, ws.specialName, style, pill, theme.color("colOnPrimary"), HAlign::Center, false);
        }
    }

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
            if (hovered(button.rect)) {
                fillRounded(cr, button.rect, theme.rounding.small,
                            theme.color(in.pointerPressed ? "colLayer1Active" : "colLayer1Hover"));
            }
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
        fillRounded(cr, {bar.x, bar.y, bar.w * std::clamp(in.battery.percentage, 0.0, 1.0), bar.h},
                    theme.rounding.unsharpen, highlight);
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

    // ---- Left side: sidebar button + active window
    if (l.leftButtonVisible) {
        fillRounded(cr, l.leftButton, theme.rounding.full,
                    sidebarButtonColor(theme, in.sidebarLeftOpen, hovered(l.leftButton), hovered(l.leftSide)));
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

    // ---- Right side: sidebar button with indicators
    {
        fillRounded(cr, l.rightButton, theme.rounding.full,
                    sidebarButtonColor(theme, in.sidebarRightOpen, hovered(l.rightButton), hovered(l.rightSide)));
        const Color colText = in.sidebarRightOpen ? theme.m3("m3onSecondaryContainer") : theme.color("colOnLayer0");
        for (const Indicator& indicator : l.indicators) {
            drawText(cr, indicator.text, indicator.style, indicator.rect, colText, HAlign::Center, false);
        }
    }

    cairo_restore(cr);
}

}  // namespace codenamemeep
