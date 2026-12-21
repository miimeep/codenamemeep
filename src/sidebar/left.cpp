#include "sidebar/left.h"

#include <algorithm>
#include <cmath>

#include <xkbcommon/xkbcommon.h>

namespace codenamemeep {

namespace {

constexpr double kSidebarPadding = 10;     // SidebarLeftContent.sidebarPadding
constexpr double kIndicatorPadding = 8;    // SecondaryTabBar.indicatorPadding
constexpr double kIndicatorHeight = 3;     // activeIndicator.height
constexpr double kTabBarSpacing = 1;       // Basic TabBar spacing
constexpr double kTabButtonHeight = 42;    // buttonBackground.implicitHeight (Basic padding 6 < 42)
constexpr double kTabBackgroundInset = 3;  // buttonBackground anchors.margins
constexpr double kTabIconMargin = 5;       // iconLoader Layout.rightMargin

}  // namespace

std::vector<SidebarLeftTab> sidebarLeftTabs(const Translation& translation) {
    return {
        {"bookmark_heart", translation.tr("Anime")},
        {"image", translation.tr("Converter")},
    };
}

double sidebarLeftWindowWidth(const Theme& theme, bool extend) {
    const double width = extend ? theme.sizes.sidebarWidthExtended : theme.sizes.sidebarWidth;
    return width + theme.sizes.elevationMargin;
}

SidebarLeftLayout computeSidebarLeftLayout(const Theme& theme, const SidebarLeftState& state,
                                           const std::vector<SidebarLeftTab>& tabs, double windowWidth,
                                           double windowHeight, const TextMeasure& measure,
                                           const SidebarLeftMotion* motion) {
    SidebarLeftLayout l;
    l.detached = state.detach;
    l.windowHeight = std::max(0.0, windowHeight);
    const double gaps = theme.sizes.hyprlandGapsOut;
    l.sidebarWidth = state.extend ? theme.sizes.sidebarWidthExtended : theme.sizes.sidebarWidth;

    if (l.detached) {
        // FloatingWindow: detachedSidebarBackground fills the window, no radius.
        l.windowWidth = std::max(0.0, windowWidth);
        l.background = {0, 0, l.windowWidth, l.windowHeight};
    } else {
        l.windowWidth = motion ? motion->windowWidth : sidebarLeftWindowWidth(theme, state.extend);
        l.exclusiveZone = state.pin ? static_cast<int>(std::lround(l.sidebarWidth)) : 0;
        l.background = {gaps, gaps, std::max(0.0, (motion ? motion->sidebarWidth : l.sidebarWidth) - gaps
                                              - theme.sizes.elevationMargin),
                        std::max(0.0, l.windowHeight - gaps * 2)};
        l.radius = theme.rounding.screenRounding - gaps + 1;
        l.border = true;
        l.shadow = true;
    }

    // SidebarLeftContent fills the background; ColumnLayout margins/spacing 10.
    const Rect& bg = l.background;
    l.content = {bg.x + kSidebarPadding, bg.y + kSidebarPadding, std::max(0.0, bg.w - kSidebarPadding * 2),
                 std::max(0.0, bg.h - kSidebarPadding * 2)};
    l.tabBar = {l.content.x, l.content.y, l.content.w, std::min(kTabButtonHeight, l.content.h)};

    const size_t count = tabs.size();
    if (count > 0) {
        const double n = static_cast<double>(count);
        const double cellWidth = std::max(0.0, (l.tabBar.w - kTabBarSpacing * (n - 1)) / n);
        for (size_t i = 0; i < count; ++i) {
            SidebarLeftTabGeometry tab;
            tab.cell = {l.tabBar.x + static_cast<double>(i) * (cellWidth + kTabBarSpacing), l.tabBar.y, cellWidth,
                        l.tabBar.h};
            tab.background = {tab.cell.x + kTabBackgroundInset, tab.cell.y + kTabBackgroundInset,
                              std::max(0.0, tab.cell.w - kTabBackgroundInset * 2),
                              std::max(0.0, tab.cell.h - kTabBackgroundInset * 2)};
            const bool checked = static_cast<int>(i) == state.currentTab;
            tab.iconStyle = materialSymbol(theme, theme.pixelSize.huge, checked ? 1 : 0);
            tab.textStyle = styledText(theme, tabs[i].name, theme.pixelSize.small);
            const TextSize iconSize = measure(tabs[i].icon, tab.iconStyle);
            const TextSize textSize = measure(tabs[i].name, tab.textStyle);
            // RowLayout centred on buttonBackground; items vertically centred.
            const double rowWidth = iconSize.width + kTabIconMargin + textSize.width;
            const double x = tab.background.cx() - rowWidth / 2;
            tab.icon = {x, tab.background.y, iconSize.width, tab.background.h};
            tab.text = {x + iconSize.width + kTabIconMargin, tab.background.y, textSize.width, tab.background.h};
            l.tabs.push_back(tab);
        }
        // activeIndicator: baseWidth = tabBar.width / count, without spacing.
        const double base = l.tabBar.w / n;
        const double index = std::clamp(state.currentTab, 0, static_cast<int>(count) - 1);
        const double low = motion ? motion->indicatorLow : index;
        const double high = motion ? motion->indicatorHigh : index;
        const double x = low * base + kIndicatorPadding;
        const double width = ((high + 1) * base - kIndicatorPadding) - x;
        l.indicator = {l.tabBar.x + x, l.tabBar.bottom() - kIndicatorHeight, std::max(0.0, width), kIndicatorHeight};
    }
    l.tabBarBorder = {l.tabBar.x, l.tabBar.bottom() - 1, l.tabBar.w, 1};

    const double pageY = l.tabBar.bottom() + kSidebarPadding;
    l.page = {l.content.x, pageY, l.content.w, std::max(0.0, l.content.bottom() - pageY)};
    l.pageRadius = theme.rounding.normal;
    return l;
}

SidebarLeftHit hitTestSidebarLeft(const SidebarLeftLayout& layout, const SidebarLeftState& state, double x, double y) {
    if (!layout.background.contains(x, y)) return {};
    // The click-to-commit MouseArea (z: 100) fills the content item, which
    // fills the background.
    if (state.editingCustomSize) return {SidebarLeftRegion::Overlay, -1};
    for (size_t i = 0; i < layout.tabs.size(); ++i) {
        if (layout.tabs[i].cell.contains(x, y)) return {SidebarLeftRegion::TabButton, static_cast<int>(i)};
    }
    if (layout.tabBar.contains(x, y)) return {SidebarLeftRegion::TabBar, -1};
    if (layout.page.contains(x, y)) return {SidebarLeftRegion::Page, -1};
    return {SidebarLeftRegion::Background, -1};
}

SidebarLeftKeyAction sidebarLeftKeyAction(uint32_t keysym, KeyModifiers mods, bool detached) {
    const uint32_t key = xkb_keysym_to_upper(keysym);
    if (mods.ctrlOnly()) {
        if (key == XKB_KEY_Page_Down) return SidebarLeftKeyAction::NextTab;
        if (key == XKB_KEY_Page_Up) return SidebarLeftKeyAction::PreviousTab;
    }
    if (detached) {
        // detachedSidebarBackground only handles Ctrl+D.
        if (mods.ctrlOnly() && key == XKB_KEY_D) return SidebarLeftKeyAction::ToggleDetach;
        return SidebarLeftKeyAction::None;
    }
    if (key == XKB_KEY_Escape) return SidebarLeftKeyAction::Close;
    if (mods.ctrlOnly()) {
        if (key == XKB_KEY_O) return SidebarLeftKeyAction::ToggleExtend;
        if (key == XKB_KEY_D) return SidebarLeftKeyAction::ToggleDetach;
        if (key == XKB_KEY_P) return SidebarLeftKeyAction::TogglePin;
    }
    return SidebarLeftKeyAction::None;
}

int sidebarLeftStepTab(int current, int count, int step) {
    if (count <= 0) return 0;
    return std::clamp(current + step, 0, count - 1);
}

}  // namespace codenamemeep
