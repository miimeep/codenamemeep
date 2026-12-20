// Drawing for the Anime tab (see anime.h). Everything is redrawn from state;
// preview bitmaps come from PreviewStore at their on-screen pixel size.
#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>

#include "services/previews.h"
#include "sidebar/anime.h"
#include "ui/paint.h"
#include "ui/shapes.h"

namespace codenamemeep {

namespace {

constexpr MaterialShapeKind kLoadingShapes[] = {
    MaterialShapeKind::SoftBurst, MaterialShapeKind::Cookie9Sided, MaterialShapeKind::Pentagon,
    MaterialShapeKind::Pill,      MaterialShapeKind::Sunny,        MaterialShapeKind::Cookie4Sided,
    MaterialShapeKind::Oval,
};

void showLayout(cairo_t* cr, PangoLayout* layout, double x, double y, const Color& color) {
    cairo_save(cr);
    setColor(cr, color);
    cairo_move_to(cr, std::round(x), std::round(y));
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr);
}

// Cubic bezier easing (x1, y1, x2, y2) evaluated at progress t.
double bezierEase(double x1, double y1, double x2, double y2, double t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    double lo = 0;
    double hi = 1;
    double u = t;
    for (int i = 0; i < 40; ++i) {
        u = (lo + hi) / 2;
        const double x = 3 * (1 - u) * (1 - u) * u * x1 + 3 * (1 - u) * u * u * x2 + u * u * u;
        if (x < t) lo = u;
        else hi = u;
    }
    return 3 * (1 - u) * (1 - u) * u * y1 + 3 * (1 - u) * u * u * y2 + u * u * u;
}

double easeInOutQuad(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t < 0.5 ? 2 * t * t : 1 - std::pow(-2 * t + 2, 2) / 2;
}

}  // namespace

void AnimeTab::draw(cairo_t* cr) {
    env_.previews.beginFrame();
    requestPreviews();
    drawList(cr);
    drawDescription(cr);
    drawSuggestions(cr);
    drawInput(cr);
    drawTooltip(cr);
    env_.previews.endFrame();
}

// ------------------------------------------------------------------ list

void AnimeTab::drawList(cairo_t* cr) {
    const Theme& theme = env_.theme;
    if (content_.w <= 0 || content_.h <= 0) return;
    cairo_save(cr);
    cairo_new_path(cr);
    roundedRect(cr, content_, theme.rounding.small);  // animeContent OpacityMask
    cairo_clip(cr);

    for (size_t i = 0; i < cards_.size(); ++i) {
        const double top = content_.y + cardTops_[i] - contentY_;
        if (top > content_.bottom() || top + cards_[i].height < content_.y) continue;
        drawCard(cr, i, top);
    }
    drawMenus(cr);

    // ScrollEdgeFade (z 1).
    const double fade = theme.m3colors.darkmode ? 40 : 20;
    const Color base = color("colLayer1Base");
    const auto gradient = [&](double y0, double y1) {
        cairo_pattern_t* p = cairo_pattern_create_linear(0, y0, 0, y1);
        cairo_pattern_add_color_stop_rgba(p, 0, base.r, base.g, base.b, base.a);
        cairo_pattern_add_color_stop_rgba(p, 1, base.r, base.g, base.b, 0);
        cairo_rectangle(cr, content_.x, std::min(y0, y1), content_.w, fade);
        cairo_set_source(cr, p);
        cairo_fill(cr);
        cairo_pattern_destroy(p);
    };
    if (!atYBeginning()) gradient(content_.y, content_.y + fade);
    if (!atYEnd()) gradient(content_.bottom(), content_.bottom() - fade);

    if (env_.booru.responses().empty()) drawPlaceholder(cr);

    // ScrollToBottomButton (z 3).
    if (!atYEnd() && !cards_.empty()) {
        const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.larger, 0);
        const std::string label = env_.translation.tr("Scroll to Bottom");
        const TextStyle labelStyle = styledText(theme, label, theme.pixelSize.smallie);
        const TextSize icon = measure("arrow_downward", iconStyle);
        const TextSize text = measure(label, labelStyle);
        const double w = icon.width + 4 + text.width + 16;
        const double h = std::max(icon.height, text.height) + 8;
        const Rect button{content_.cx() - w / 2, content_.bottom() - 10 - h, w, h};
        fillRounded(cr, button, theme.rounding.verysmall,
                    color(hovered(HitKind::ScrollToBottom) ? "colSecondaryHover" : "colSecondary"));
        const Color fg = color("colOnSecondary");
        drawText(cr, "arrow_downward", iconStyle, {button.x + 8, button.y, icon.width, button.h}, fg, HAlign::Left,
                 false);
        drawText(cr, label, labelStyle, {button.x + 8 + icon.width + 4, button.y, text.width, button.h}, fg,
                 HAlign::Left, false);
    }

    drawLoadingIndicator(cr);

    // StyledScrollBar: shown while hovered or dragged.
    if ((hover_.kind == HitKind::ScrollBar || drag_ == Drag::ScrollBar) && contentHeight_ > content_.h) {
        const double pad = theme.rounding.normal;
        const double track = content_.h - pad * 2;
        const double size = content_.h / contentHeight_;
        const double position = contentY_ / contentHeight_;
        const Rect thumb{content_.right() - 2 - 4, content_.y + pad + position * track, 4, size * track};
        fillRounded(cr, thumb, 2, withAlpha(color("colOnSurfaceVariant"), 0.5));
    }
    cairo_restore(cr);
}

void AnimeTab::drawCommandButton(cairo_t* cr, const Rect& r, const std::string& text, const Color& bg, bool pressed) {
    const Theme& theme = env_.theme;
    fillRounded(cr, r, pressed ? theme.rounding.verysmall : theme.rounding.small, bg);
    drawText(cr, text, styledText(theme, text, theme.pixelSize.small), r, m3("m3onSurface"), HAlign::Center, false);
}

void AnimeTab::drawCard(cairo_t* cr, size_t index, double top) {
    const Theme& theme = env_.theme;
    const Card& card = cards_[index];
    const Rect rect{content_.x, top, content_.w, card.height};
    fillRounded(cr, rect, theme.rounding.normal, color("colLayer1"));
    const auto at = [&](const Rect& r) { return Rect{rect.x + r.x, rect.y + r.y, r.w, r.h}; };

    // Header.
    const Rect pill = at(card.pill);
    fillRounded(cr, pill, theme.rounding.small, color("colSecondaryContainer"));
    drawText(cr, card.providerName, styledText(theme, card.providerName, theme.pixelSize.large), pill,
             m3("m3onSecondaryContainer"), HAlign::Center, false);
    if (card.hasPage) {
        drawText(cr, card.pageText, styledText(theme, card.pageText, theme.pixelSize.smaller), at(card.pageLabel),
                 color("colOnLayer2"), HAlign::Center, false);
    }

    // Tag strip: a clipped horizontal Flickable.
    if (!card.tags.empty()) {
        const Rect strip = at(card.tagStrip);
        cairo_save(cr);
        cairo_new_path(cr);
        roundedRect(cr, strip, theme.rounding.small);
        cairo_clip(cr);
        const double scroll = index < tagScroll_.size() ? tagScroll_[index] : 0;
        for (size_t t = 0; t < card.tags.size(); ++t) {
            Rect b = card.tags[t].rect;
            b.x += strip.x - scroll;
            b.y += strip.y;
            if (b.right() < strip.x || b.x > strip.right()) continue;
            const bool down = pressedOn(HitKind::TagButton, index, t);
            const Color bg = color(down ? "colLayer2Active" : hovered(HitKind::TagButton, index, t) ? "colLayer2Hover"
                                                                                                     : "colLayer2");
            drawCommandButton(cr, b, card.tags[t].text, bg, down);
        }
        cairo_restore(cr);
    }

    // Message.
    for (const Card::MessageBlock& mb : card.messageBlocks) {
        const Rect m = at(mb.rect);
        const TextStyle style = textStyle(theme.pixelSize.small);
        if (mb.block.listItem) {
            // QTextDocumentLayout's disc: a fifth of the line height, one
            // space advance before the text, on the first line.
            const double lineH = env_.measurer.lineHeight(style);
            const double d = lineH / 5;
            const double cx = m.x - env_.measurer.naturalWidth(" ", style) - d / 2;
            const double cy = m.y + lineH * 0.45;
            setColor(cr, color("colOnLayer1"));
            cairo_new_path(cr);
            cairo_arc(cr, cx, cy, d / 2, 0, 2 * M_PI);
            cairo_fill(cr);
        }
        PangoLayout* layout = makeWrappedLayout(cr, mb.block.markup, style, m.w, true, true);
        showLayout(cr, layout, m.x, m.y, color("colOnLayer1"));
        g_object_unref(layout);
    }

    // Images.
    for (size_t i = 0; i < card.images.size(); ++i) {
        const Rect r = at(card.images[i].rect);
        if (r.bottom() < content_.y || r.y > content_.bottom()) continue;
        drawImage(cr, index, i, r, card.images[i].radius);
    }

    // Next page.
    if (card.hasPage) {
        const Rect b = at(card.nextPage);
        fillRounded(cr, b, theme.rounding.small,
                    color(hovered(HitKind::NextPage, index) ? "colSurfaceContainerHighestHover"
                                                            : "colSurfaceContainerHighest"));
        const TextStyle textStyle = styledText(theme, "Next page", theme.pixelSize.small);
        const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.larger, 0);
        const TextSize text = measure("Next page", textStyle);
        const TextSize icon = measure("chevron_right", iconStyle);
        const double x = b.x + (b.w - text.width - icon.width) / 2;
        drawText(cr, "Next page", textStyle, {x, b.y, text.width, b.h}, m3("m3onSurface"), HAlign::Left, false);
        drawText(cr, "chevron_right", iconStyle, {x + text.width, b.y, icon.width, b.h}, m3("m3onSurface"),
                 HAlign::Left, false);
    }
}

void AnimeTab::drawImage(cairo_t* cr, size_t response, size_t image, const Rect& rect, double radius) {
    const Theme& theme = env_.theme;
    const auto& responses = env_.booru.responses();
    if (response >= responses.size() || image >= responses[response].images.size()) return;
    const BooruImage& data = responses[response].images[image];
    fillRounded(cr, rect, radius, color("colLayer2"));

    // StyledImage: sourceSize = item size * devicePixelRatio, PreserveAspectFit.
    const int pw = static_cast<int>(std::lround(rect.w * scale_));
    const int ph = static_cast<int>(std::lround(rect.h * scale_));
    if (cairo_surface_t* bitmap = env_.previews.bitmap(cards_[response].images[image].fileName, pw, ph)) {
        const double bw = cairo_image_surface_get_width(bitmap) / static_cast<double>(scale_);
        const double bh = cairo_image_surface_get_height(bitmap) / static_cast<double>(scale_);
        cairo_save(cr);
        cairo_new_path(cr);
        roundedRect(cr, rect, radius);
        cairo_clip(cr);
        cairo_translate(cr, rect.x + (rect.w - bw) / 2, rect.y + (rect.h - bh) / 2);
        cairo_scale(cr, 1.0 / scale_, 1.0 / scale_);
        cairo_set_source_surface(cr, bitmap, 0, 0);
        cairo_paint(cr);
        cairo_restore(cr);
    }

    if (animeIsVideo(data.fileExt)) {
        fillRounded(cr, rect, radius, Color::transparentize(color("colLayer0"), 0.3));
        drawText(cr, "play_circle", materialSymbol(theme, 36, 0), rect, Color{1, 1, 1, 1}, HAlign::Center, false);
    }

    // Menu button.
    const double margin = std::max(radius - 15, 8.0);
    const Rect button{rect.right() - margin - 30, rect.y + margin, 30, 30};
    const Color surface = m3("m3surface");
    const Color onSurface = m3("m3onSurface");
    const Color bg = hovered(HitKind::ImageMenuButton, response, image)
                       ? Color::transparentize(Color::mix(surface, onSurface, 0.8), 0.2)
                       : Color::transparentize(surface, 0.3);
    fillRounded(cr, button, 15, bg);
    drawText(cr, "more_vert", materialSymbol(theme, theme.pixelSize.large, 0), button, onSurface, HAlign::Center,
             false);
}

void AnimeTab::drawMenus(cairo_t* cr) {
    const Theme& theme = env_.theme;
    for (const auto& [r, i] : openMenus_) {
        const auto menu = menuFor(r, i);
        if (!menu) continue;
        const Rect& m = menu->rect;
        drawShadow(cr, m, theme.rounding.small, color("colShadow"), 9);
        fillRounded(cr, m, theme.rounding.small, m3("m3surfaceContainer"));
        for (size_t k = 0; k < menu->items.size(); ++k) {
            const Rect row{m.x, m.y + theme.rounding.small + static_cast<double>(k) * 36, m.w, 36};
            if (hover_.kind == HitKind::MenuItem && hover_.response == r && hover_.index == i
                && hover_.sub == static_cast<size_t>(menu->actions[k]) && pointerInside_) {
                cairo_save(cr);
                cairo_rectangle(cr, row.x, row.y, row.w, row.h);
                setColor(cr, color("colLayer1Hover"));
                cairo_fill(cr);
                cairo_restore(cr);
            }
            drawText(cr, menu->items[k], styledText(theme, menu->items[k], theme.pixelSize.small),
                     {row.x + 14, row.y, row.w - 28, row.h}, m3("m3onSurface"), HAlign::Left, false);
        }
    }
}

void AnimeTab::drawPlaceholder(cairo_t* cr) {
    const Theme& theme = env_.theme;
    // PagePlaceholder: MaterialShapeWrappedMaterialSymbol (Bun, padding 12,
    // icon 56) over the title, spacing 5, centred.
    const TextStyle iconStyle = materialSymbol(theme, 56, 0);
    const TextSize icon = measure("bookmark_heart", iconStyle);
    const double shapeSize = std::max(icon.width, icon.height) + 12 * 2;
    const std::string title = env_.translation.tr("Anime boorus");
    const TextStyle titleStyle{theme.fontFamily.title, static_cast<double>(theme.pixelSize.larger),
                               theme.variableAxes.title};
    const TextSize titleSize = measure(title, titleStyle);
    const double total = shapeSize + 5 + titleSize.height;
    const double top = content_.y + (content_.h - total) / 2;
    const Rect shape{content_.cx() - shapeSize / 2, top, shapeSize, shapeSize};
    cairo_new_path(cr);
    appendMaterialShape(cr, MaterialShapeKind::Bun, shape);
    setColor(cr, color("colSecondaryContainer"));
    cairo_fill(cr);
    drawText(cr, "bookmark_heart", iconStyle, shape, color("colOnSecondaryContainer"), HAlign::Center, false);
    drawText(cr, title, titleStyle, {content_.x, shape.bottom() + 5, content_.w, titleSize.height}, m3("m3outline"),
             HAlign::Center, false);
}

void AnimeTab::drawLoadingIndicator(cairo_t* cr) {
    const Theme& theme = env_.theme;
    const double norm = drag_ == Drag::List ? std::max(0.0, 1 - std::exp(-overshoot_ / 50)) : 0;
    const double scale = pullLoading_ ? 1 : std::min(1.0, norm * 2);
    if (scale <= 0) return;
    const double pullProgress = drag_ == Drag::List ? std::min(1.0, overshoot_ / 80) : 0;
    const double bottomMargin = 20 + (pullLoading_ ? 0 : std::max(0.0, (norm - 0.5) * 50));
    const double size = 48;
    const Rect box{content_.cx() - size / 2, content_.bottom() - bottomMargin - size, size, size};

    double rotation = loadingActive_ ? 0 : -(pullProgress * 360);
    size_t shapeIndex = 0;
    double zoom = 0;
    if (loadingActive_) {
        const double t = std::chrono::duration<double, std::milli>(Clock::now() - loadingStart_).count();
        rotation += std::fmod(t / 12000.0, 1.0) * 360;  // continuousRotation
        const long leaps = static_cast<long>(t / 800);
        const double since = t - static_cast<double>(leaps) * 800;
        if (leaps > 0) {
            rotation += static_cast<double>(leaps - 1) * 90 + easeInOutQuad(since / 350) * 90;
            shapeIndex = static_cast<size_t>(leaps) % std::size(kLoadingShapes);
            const auto& standard = theme.animationCurves.standard;
            zoom = bezierEase(standard[0], standard[1], standard[2], standard[3], std::min(1.0, since / 750));
        }
    }
    const double base = size * 0.7;
    const double diff = base * 1.2 - base;
    const double shapeSize = base + diff * std::min(zoom, 0.5) * 2 - diff * std::max(zoom - 0.5, 0.0) * 2;

    cairo_save(cr);
    cairo_translate(cr, box.cx(), box.cy());
    cairo_scale(cr, scale, scale);
    cairo_rotate(cr, rotation * M_PI / 180);
    cairo_translate(cr, -box.cx(), -box.cy());
    fillRounded(cr, box, size / 2, color("colPrimaryContainer"));
    cairo_new_path(cr);
    appendMaterialShape(cr, kLoadingShapes[shapeIndex],
                        {box.cx() - shapeSize / 2, box.cy() - shapeSize / 2, shapeSize, shapeSize});
    setColor(cr, color("colOnPrimaryContainer"));
    cairo_fill(cr);
    cairo_restore(cr);
}

// ------------------------------------------------------------------ column below the list

void AnimeTab::drawDescription(cairo_t* cr) {
    if (description_.h <= 0) return;
    const Theme& theme = env_.theme;
    fillRounded(cr, description_, theme.rounding.verysmall, color("colLayer2"));
    const bool arrows = suggestions_.size() > 1;
    std::vector<std::string> keys;
    if (arrows) keys = {"↑", "↓"};
    keys.push_back("Tab");
    const TextStyle keyStyle{theme.fontFamily.monospace, static_cast<double>(theme.pixelSize.smaller), ""};
    const std::string orText = env_.translation.tr("or");
    const TextStyle orStyle = styledText(theme, orText, theme.pixelSize.smaller);

    // Right-to-left: Tab, "or", ↓, ↑ (spacing 4), then the text fills the rest.
    double x = description_.right() - 10;
    const Color fg = m3("m3onBackground");
    const auto drawKey = [&](const std::string& key) {
        const TextSize t = measure(key, keyStyle);
        const double w = t.width + 12 + 2;
        const double h = t.height + 2 + 2 + 2;
        const Rect outer{x - w, description_.cy() - h / 2, w, h};
        fillRounded(cr, outer, 5, color("colOnLayer0"));
        const Rect face{outer.x + 1, outer.y + 1, outer.w - 2, outer.h - 1 - 3};
        fillRounded(cr, face, 4, m3("m3surfaceContainerLow"));
        drawText(cr, key, keyStyle, face, fg, HAlign::Center, false);
        x -= w + 4;
    };
    drawKey("Tab");
    if (arrows) {
        const TextSize t = measure(orText, orStyle);
        drawText(cr, orText, orStyle, {x - t.width, description_.y, t.width, description_.h}, fg, HAlign::Left, false);
        x -= t.width + 4;
        drawKey("↓");
        drawKey("↑");
    }
    const double textW = std::max(1.0, x + 4 - (description_.x + 10) - 4);
    PangoLayout* layout = makeWrappedLayout(cr, descriptionText_, textStyle(theme.pixelSize.smaller), textW);
    PangoRectangle logical;
    pango_layout_get_pixel_extents(layout, nullptr, &logical);
    showLayout(cr, layout, description_.x + 10, description_.cy() - logical.height / 2.0, color("colOnLayer2"));
    g_object_unref(layout);
}

void AnimeTab::drawSuggestions(cairo_t* cr) {
    const Theme& theme = env_.theme;
    for (size_t i = 0; i < suggestionRects_.size() && i < suggestions_.size(); ++i) {
        const AnimeSuggestion& s = suggestions_[i];
        const Rect& r = suggestionRects_[i];
        const bool down = pressedOn(HitKind::Suggestion, 0, i);
        const Color bg = down ? color("colLayer2Active")
                       : hovered(HitKind::Suggestion, 0, i)
                           ? color("colLayer2Hover")
                           : color(selectedSuggestion_ == static_cast<int>(i) ? "colSecondaryContainerHover"
                                                                              : "colSecondaryContainer");
        fillRounded(cr, r, down ? theme.rounding.verysmall : theme.rounding.small, bg);
        const std::string& label = s.displayName.empty() ? s.name : s.displayName;
        const TextStyle nameStyle = styledText(theme, label, theme.pixelSize.small);
        const TextSize name = measure(label, nameStyle);
        double contentW = name.width;
        TextStyle countStyle;
        TextSize count;
        if (!s.count.empty()) {
            countStyle = styledText(theme, s.count, theme.pixelSize.smaller);
            count = measure(s.count, countStyle);
            contentW += 5 + count.width;
        }
        const double x = r.x + (r.w - contentW) / 2;
        const Color fg = color("colOnSecondaryContainer");
        drawText(cr, label, nameStyle, {x, r.y, name.width, r.h}, fg, HAlign::Left, false);
        if (!s.count.empty()) {
            drawText(cr, s.count, countStyle, {x + name.width + 5, r.y, count.width, r.h}, fg, HAlign::Left, false);
        }
    }
}

void AnimeTab::drawInput(cairo_t* cr) {
    const Theme& theme = env_.theme;
    fillRounded(cr, inputBox_, theme.rounding.normal - 4, color("colLayer2"));

    // StyledTextArea: leftPadding 14 (Basic style: padding + 4), others 10.
    const TextStyle style = textStyle(theme.pixelSize.small);
    const double textX = textArea_.x + 14;
    const double textY = textArea_.y + 10;
    const double wrapWidth = textArea_.w - 14 - 10;
    const Color textColor = focused_ ? m3("m3onSurface") : m3("m3onSurfaceVariant");
    PangoLayout* layout = nullptr;
    if (input_.empty()) {
        layout = makeWrappedLayout(cr, placeholder_, style, wrapWidth);
        showLayout(cr, layout, textX, textY, m3("m3outline"));
        g_object_unref(layout);
        layout = makeWrappedLayout(cr, "", style, wrapWidth);
    } else {
        layout = makeWrappedLayout(cr, input_.text(), style, wrapWidth);
        showLayout(cr, layout, textX, textY, textColor);
    }
    if (focused_ && cursorVisible_) {
        PangoRectangle strong;
        pango_layout_get_cursor_pos(layout, static_cast<int>(input_.cursor()), &strong, nullptr);
        const double cx = std::round(textX + strong.x / static_cast<double>(PANGO_SCALE));
        const double cy = std::round(textY + strong.y / static_cast<double>(PANGO_SCALE));
        cairo_save(cr);
        cairo_rectangle(cr, cx, cy, 1, strong.height / static_cast<double>(PANGO_SCALE));
        setColor(cr, textColor);
        cairo_fill(cr);
        cairo_restore(cr);
    }
    g_object_unref(layout);

    // Send button (RippleButton, toggled while enabled; disabled at 0.4 opacity).
    const bool enabled = !input_.empty();
    if (enabled) {
        fillRounded(cr, sendButton_, theme.rounding.small,
                    color(hovered(HitKind::SendButton) ? "colPrimaryHover" : "colPrimary"));
    }
    drawText(cr, "arrow_upward", materialSymbol(theme, 22, 0), sendButton_,
             enabled ? m3("m3onPrimary") : withAlpha(color("colOnLayer2Disabled"), 0.4), HAlign::Center, false);

    // ApiInputBoxIndicator.
    const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.normal, 0);
    const std::string provider = providerName(env_.booru.currentProvider());
    const TextStyle nameStyle = styledText(theme, provider, theme.pixelSize.smaller);
    const TextSize icon = measure("api", iconStyle);
    const TextSize name = measure(provider, nameStyle);
    drawText(cr, "api", iconStyle, {indicator_.x + 4, indicator_.y, icon.width, indicator_.h}, m3("m3onBackground"),
             HAlign::Left, false);
    drawText(cr, provider, nameStyle, {indicator_.x + 4 + icon.width + 5, indicator_.y, name.width, indicator_.h},
             m3("m3onSurface"), HAlign::Left, false);
    drawText(cr, "•", styledText(theme, "•", theme.pixelSize.large), bullet_, color("colOnLayer1"), HAlign::Left,
             false);

    // NSFW toggle.
    const bool zerochan = env_.booru.currentProvider() == "zerochan";
    const bool checked = env_.persistent.getBool("booru.allowNsfw", false) && !zerochan;
    const std::string nsfwLabel = env_.translation.tr("Allow NSFW");
    drawText(cr, nsfwLabel, styledText(theme, nsfwLabel, theme.pixelSize.smaller), nsfwText_,
             zerochan ? m3("m3outline") : color("colOnLayer1"), HAlign::Left, false);
    const double s = 0.6;
    const Rect& track = nsfwSwitch_;
    const Color trackColor = checked ? color("colPrimary") : color("colSurfaceContainerHighest");
    const Color borderColor = checked ? color("colPrimary") : m3("m3outline");
    fillRounded(cr, track, track.h / 2, borderColor);
    const double border = 2 * s;
    fillRounded(cr, {track.x + border, track.y + border, track.w - border * 2, track.h - border * 2},
                track.h / 2 - border, trackColor);
    const double knob = (checked ? 24 : 16) * s;
    const double knobX = track.x + (checked ? 24 : 8) * s;
    fillRounded(cr, {knobX, track.cy() - knob / 2, knob, knob}, knob / 2,
                checked ? m3("m3onPrimary") : m3("m3outline"));

    // /mode and /clear.
    const char* commands[] = {"/mode", "/clear"};
    for (size_t i = 0; i < commandButtons_.size(); ++i) {
        const bool down = pressedOn(HitKind::CommandButton, 0, i);
        const Color bg = color(down ? "colLayer2Active" : hovered(HitKind::CommandButton, 0, i) ? "colLayer2Hover"
                                                                                                 : "colLayer2");
        drawCommandButton(cr, commandButtons_[i], commands[i], bg, down);
    }
}

// ------------------------------------------------------------------ tooltip

std::string AnimeTab::tooltipText() const {
    if (!pointerInside_ || drag_ != Drag::None) return {};
    if (hover_.kind == HitKind::Indicator) {
        const BooruProvider* provider = findBooruProvider(env_.booru.currentProvider());
        std::string text = env_.translation.tr("Current API endpoint: %1\nSet it with %2mode PROVIDER");
        const size_t a = text.find("%1");
        if (a != std::string::npos) text.replace(a, 2, provider ? provider->url : std::string{});
        const size_t b = text.find("%2");
        if (b != std::string::npos) text.replace(b, 2, "/");
        return text;
    }
    if (hover_.kind == HitKind::Image || hover_.kind == HitKind::ImageMenuButton) {
        const auto& responses = env_.booru.responses();
        if (hover_.response < responses.size() && hover_.index < responses[hover_.response].images.size()) {
            return animeWordWrap(responses[hover_.response].images[hover_.index].tags, 50);
        }
    }
    return {};
}

Rect AnimeTab::tooltipAnchor() const {
    if (hover_.kind == HitKind::Indicator) return indicator_;
    return imageRect(hover_.response, hover_.index);
}

void AnimeTab::drawTooltip(cairo_t* cr) {
    const std::string text = tooltipText();
    if (text.empty()) return;
    const Theme& theme = env_.theme;
    const TextStyle style = textStyle(theme.pixelSize.smaller);
    PangoLayout* layout = makeLayout(cr, text, style);
    PangoRectangle logical;
    pango_layout_get_pixel_extents(layout, nullptr, &logical);
    const double tw = logical.width;
    const double th = logical.height;
    // ToolTip popup (padding 10/5 around StyledToolTipContent, which pads
    // the text by 10/5 again), centred above the parent, kept 6 px inside the window.
    const Rect anchor = tooltipAnchor();
    const double popupW = tw + 40;
    const double popupH = th + 20;
    double px = anchor.x + (anchor.w - popupW) / 2;
    double py = anchor.y - popupH - 3;
    px = std::clamp(px, window_.x + 6, std::max(window_.x + 6, window_.right() - 6 - popupW));
    py = std::clamp(py, window_.y + 6, std::max(window_.y + 6, window_.bottom() - 6 - popupH));
    const Rect bg{px + 10, py + 5, tw + 20, th + 10};
    fillRounded(cr, bg, theme.rounding.verysmall, color("colTooltip"));
    showLayout(cr, layout, bg.x + 10 - logical.x, bg.y + 5 - logical.y, color("colOnTooltip"));
    g_object_unref(layout);
}

}  // namespace codenamemeep
