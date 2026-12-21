#include "overlay/util.h"

#include <pango/pangocairo.h>

#include <algorithm>

namespace codenamemeep {

namespace {

// drawSecondaryTabBar's effect keys, away from the widgets' own.
enum TabBarFx : unsigned { kTabBackgroundFx = 0x100, kTabContentFx, kTabFillFx };

}  // namespace

TextStyle toolTipTextStyle(const Theme& theme) {
    return {theme.fontFamily.main, static_cast<double>(theme.pixelSize.smaller), theme.variableAxes.main};
}

ToolTipGeometry layoutToolTip(double textWidth, double textHeight, const Rect& anchor, const Rect& bounds) {
    const double popupW = textWidth + 40;
    const double popupH = textHeight + 20;
    double px = anchor.x + (anchor.w - popupW) / 2;
    double py = anchor.y - popupH - 3;
    px = std::clamp(px, bounds.x + 6, std::max(bounds.x + 6, bounds.right() - 6 - popupW));
    py = std::clamp(py, bounds.y + 6, std::max(bounds.y + 6, bounds.bottom() - 6 - popupH));
    ToolTipGeometry g;
    g.popup = {px, py, popupW, popupH};
    g.background = {px + 10, py + 5, textWidth + 20, textHeight + 10};
    return g;
}

void drawToolTip(cairo_t* cr, const Theme& theme, const std::string& text, const Rect& anchor, const Rect& bounds) {
    if (text.empty()) return;
    PangoLayout* layout = makeLayout(cr, text, toolTipTextStyle(theme));
    PangoRectangle logical;
    pango_layout_get_pixel_extents(layout, nullptr, &logical);
    const ToolTipGeometry g = layoutToolTip(logical.width, logical.height, anchor, bounds);
    fillRounded(cr, g.background, theme.rounding.verysmall, theme.color("colTooltip"));
    setColor(cr, theme.color("colOnTooltip"));
    cairo_move_to(cr, g.background.x + 10 - logical.x, g.background.y + 5 - logical.y);
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
}

SecondaryTabLayout layoutSecondaryTabBar(const Theme& theme, const TextMeasurer& m, const Rect& bar,
                                         const std::vector<SecondaryTab>& tabs) {
    SecondaryTabLayout l;
    l.bar = bar;
    const double count = static_cast<double>(tabs.size());
    if (tabs.empty()) return l;
    const double width = (bar.w - (count - 1)) / count;  // ListView spacing 1
    const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.huge, 0);
    const double iconH = textHeight(m, iconStyle);
    for (size_t i = 0; i < tabs.size(); ++i) {
        SecondaryTabLayout::Button b;
        b.rect = {bar.x + static_cast<double>(i) * (width + 1), bar.y, width, bar.h};
        b.background = {b.rect.x + 3, b.rect.y + 3, b.rect.w - 6, b.rect.h - 6};
        // contentItem: the padded area (padding 6); RowLayout { spacing: 0 }
        // centred in it: the icon (Layout.rightMargin 5) and the text.
        const Rect content{b.rect.x + 6, b.rect.y + 6, b.rect.w - 12, b.rect.h - 12};
        const TextStyle textStyle = styledText(theme, tabs[i].text, theme.pixelSize.small);
        const bool hasIcon = !tabs[i].icon.empty();
        const double iconW = hasIcon ? std::max(0.0, m.naturalWidth(tabs[i].icon, iconStyle) - 1.0 / 64) : 0;
        const double textW = tabs[i].text.empty() ? 0 : m.naturalWidth(tabs[i].text, textStyle);
        const double textH = textHeight(m, textStyle);
        const double iconCell = hasIcon ? cell(iconW) + 5 : 0;
        const double rowW = iconCell + cell(textW);
        const double rowH = std::max(hasIcon ? iconH : 0.0, textH);
        const auto half = [](double size) {
            const long whole = static_cast<long>(size);
            return (whole % 2) ? (size + 1) / 2 : size / 2;
        };
        const double rx = content.x + std::round(half(content.w) - half(rowW));
        const double ry = content.y + std::round(half(content.h) - half(rowH));
        b.icon = {rx, ry + jsRound((rowH - iconH) / 2), iconW, iconH};
        b.text = {rx + iconCell, ry + jsRound((rowH - textH) / 2), textW, textH};
        l.buttons.push_back(b);
    }
    return l;
}

void drawSecondaryTabBar(cairo_t* cr, const Theme& theme, const SecondaryTabLayout& l,
                         const std::vector<SecondaryTab>& tabs, int current, int hovered, int pressed,
                         Effects& fx, TabIndexPair& indicator, double pressX, double pressY) {
    const Rect& bar = l.bar;
    // Bottom border, then the active indicator (top corners rounded).
    setColor(cr, theme.color("colOutlineVariant"));
    cairo_rectangle(cr, bar.x, bar.bottom() - 1, bar.w, 1);
    cairo_fill(cr);
    if (!tabs.empty() && current >= 0 && current < static_cast<int>(tabs.size())) {
        const double base = bar.w / static_cast<double>(tabs.size());
        indicator.moveTo(current, fx.now());
        const double x = indicator.low(fx.now()) * base + 8;
        const double w = (indicator.high(fx.now()) + 1) * base - 8 - x;
        fillRounded(cr, {bar.x + x, bar.bottom() - 3, w, 3}, CornerRadii{3, 3, 0, 0}, theme.color("colPrimary"));
    }
    const Color onSurface = theme.color("colOnSurface");
    for (size_t i = 0; i < l.buttons.size() && i < tabs.size(); ++i) {
        const auto& b = l.buttons[i];
        const bool checked = static_cast<int>(i) == current;
        // colBackgroundHover: colOnSurface at 5 % unless checked; so is colRipple.
        const AnimationSpec& fast = theme.animation.elementMoveFast;
        const Color clear = withAlpha(onSurface, 0);
        const Color tint = withAlpha(onSurface, 0.05);
        fx.rippleButton(cr, fxKey(kTabBackgroundFx, i), b.background, theme.rounding.normal, clear,
                        hovered == static_cast<int>(i) && !checked ? tint : clear, tint,
                        pressed == static_cast<int>(i), pressX, pressY, theme);
        const Color fg = fx.color(fxKey(kTabContentFx, i), theme.color(checked ? "colPrimary" : "colOnLayer1"), fast);
        if (!tabs[i].icon.empty()) {
            // `Behavior on fill`: the filled glyph fades in over the outline.
            const double fill = std::clamp(fx.value(fxKey(kTabFillFx, i), checked ? 1 : 0, fast), 0.0, 1.0);
            if (fill < 1) {
                drawText(cr, tabs[i].icon, materialSymbol(theme, theme.pixelSize.huge, 0), b.icon, fg, HAlign::Left,
                         false);
            }
            if (fill > 0) {
                drawText(cr, tabs[i].icon, materialSymbol(theme, theme.pixelSize.huge, 1), b.icon,
                         withAlpha(fg, fill), HAlign::Left, false);
            }
        }
        if (!tabs[i].text.empty()) {
            drawText(cr, tabs[i].text, styledText(theme, tabs[i].text, theme.pixelSize.small), b.text, fg,
                     HAlign::Left, false);
        }
    }
}

int secondaryTabAt(const SecondaryTabLayout& l, double x, double y) {
    for (size_t i = 0; i < l.buttons.size(); ++i) {
        if (l.buttons[i].rect.contains(x, y)) return static_cast<int>(i);
    }
    return -1;
}

int secondaryTabWheel(int current, int count, double steps) {
    if (steps < 0) return std::min(current + 1, count - 1);
    if (steps > 0) return std::max(current - 1, 0);
    return current;
}

}  // namespace codenamemeep
