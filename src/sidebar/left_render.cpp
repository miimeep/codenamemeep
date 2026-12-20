#include "sidebar/left_render.h"

#include "ui/paint.h"

namespace codenamemeep {

void renderSidebarLeft(cairo_t* cr, const SidebarLeftLayout& l, const SidebarLeftState& state,
                       const std::vector<SidebarLeftTab>& tabs, const SidebarLeftPointer& pointer, const Theme& theme) {
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_restore(cr);

    // StyledRectangularShadow + sidebarLeftBackground (or the detached window).
    if (l.shadow) drawShadow(cr, l.background, l.radius, theme.color("colShadow"), 0.9 * theme.sizes.elevationMargin);
    fillRounded(cr, l.background, l.radius, theme.color("colLayer0"));
    if (l.border) strokeRoundedBorder(cr, l.background, l.radius, theme.color("colLayer0Border"));

    // SecondaryTabBar: buttons, then the bottom border (z 9998) and indicator (z 9999).
    const Color colOnSurface = theme.color("colOnSurface");
    const Color colPrimary = theme.color("colPrimary");
    const Color colOnLayer1 = theme.color("colOnLayer1");
    for (size_t i = 0; i < l.tabs.size() && i < tabs.size(); ++i) {
        const SidebarLeftTabGeometry& tab = l.tabs[i];
        const bool checked = static_cast<int>(i) == state.currentTab;
        const bool hovered = pointer.inside && !state.editingCustomSize && tab.cell.contains(pointer.x, pointer.y);
        // colBackground is fully transparent; colBackgroundHover is
        // transparentize(colOnSurface, checked ? 1 : 0.95).
        if (hovered && !checked) fillRounded(cr, tab.background, theme.rounding.normal, withAlpha(colOnSurface, 0.05));
        const Color content = checked ? colPrimary : colOnLayer1;
        drawText(cr, tabs[i].icon, tab.iconStyle, tab.icon, content, HAlign::Left, false);
        drawText(cr, tabs[i].name, tab.textStyle, tab.text, content, HAlign::Left, false);
    }
    fillRounded(cr, l.tabBarBorder, 0, theme.color("colOutlineVariant"));
    const double r = l.indicator.h;  // topLeftRadius/topRightRadius: height (clamped like Qt)
    fillRounded(cr, l.indicator, CornerRadii{r, r, 0, 0}, colPrimary);

    // SwipeView backdrop. Tab pages: Anime (Module 5), Converter (Modules 6-8).
    fillRounded(cr, l.page, l.pageRadius, theme.color("colLayer1"));
}

}  // namespace codenamemeep
