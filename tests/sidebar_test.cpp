// Module 3 verification: left sidebar host geometry against SidebarLeft.qml /
// SidebarLeftContent.qml / SecondaryTab{Bar,Button}.qml, hit testing, key
// handling, and the pin workaround's Hyprland strings.
#include <cmath>
#include <iostream>
#include <string>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "bar/hyprland.h"
#include "foundation/i18n.h"
#include "foundation/theme.h"
#include "sidebar/left.h"

using namespace codenamemeep;

namespace {

int failures = 0;

#define CHECK(expr)                                                      \
    do {                                                                 \
        if (!(expr)) {                                                   \
            std::cerr << "FAIL line " << __LINE__ << ": " #expr << '\n'; \
            ++failures;                                                  \
        }                                                                \
    } while (false)

bool near(double a, double b) {
    return std::abs(a - b) < 0.001;
}

bool sameRect(const Rect& r, double x, double y, double w, double h) {
    return near(r.x, x) && near(r.y, y) && near(r.w, w) && near(r.h, h);
}

// Text is 0.5 px per char per pixel size, Material Symbols one em wide.
TextSize stubMeasure(const std::string& text, const TextStyle& style) {
    const bool symbol = style.family.find("Material Symbols") != std::string::npos;
    const double width = symbol ? style.pixelSize : static_cast<double>(text.size()) * 0.5 * style.pixelSize;
    return {width, style.pixelSize * 1.25};
}

std::vector<SidebarLeftTab> tabs() {
    return {{"bookmark_heart", "Anime"}, {"image", "Converter"}};
}

// 1080 px output under the 40 px bar exclusive zone.
SidebarLeftLayout attached(const SidebarLeftState& state, double height = 1040) {
    return computeSidebarLeftLayout(Theme{}, state, tabs(), 0, height, stubMeasure);
}

void testTabs() {
    const Translation translation;  // no file loaded: tr() returns the source text
    const auto list = sidebarLeftTabs(translation);
    CHECK(list.size() == 2);  // no AI/translator tabs
    CHECK(list[0].icon == "bookmark_heart" && list[0].name == "Anime");
    CHECK(list[1].icon == "image" && list[1].name == "Converter");
}

void testDefaultGeometry() {
    const Theme theme;
    const SidebarLeftLayout l = attached({});
    CHECK(!l.detached);
    // implicitWidth follows `extend` here: sidebarWidth + elevationMargin.
    CHECK(near(l.windowWidth, 470));
    CHECK(near(l.sidebarWidth, 460));
    CHECK(l.exclusiveZone == 0);
    // gapsOut 5 margins; width 460 - 5 - 10; height - 2 * gapsOut.
    CHECK(sameRect(l.background, 5, 5, 445, 1030));
    CHECK(near(l.radius, theme.rounding.screenRounding - 5 + 1));
    CHECK(l.border && l.shadow);
    CHECK(sameRect(l.content, 15, 15, 425, 1010));
    CHECK(sameRect(l.tabBar, 15, 15, 425, 42));
    CHECK(l.tabs.size() == 2);
    // Basic TabBar spacing 1: (425 - 1) / 2 = 212.
    CHECK(sameRect(l.tabs[0].cell, 15, 15, 212, 42));
    CHECK(sameRect(l.tabs[1].cell, 228, 15, 212, 42));
    CHECK(sameRect(l.tabs[0].background, 18, 18, 206, 36));
    // RowLayout centred: icon 22 + 5 + "Anime" 5 * 7.5.
    const double row = 22 + 5 + 37.5;
    CHECK(near(l.tabs[0].icon.x, 18 + 103 - row / 2));
    CHECK(near(l.tabs[0].text.x, l.tabs[0].icon.x + 27));
    CHECK(near(l.tabs[0].iconStyle.pixelSize, theme.pixelSize.huge));
    CHECK(near(l.tabs[0].textStyle.pixelSize, theme.pixelSize.small));
    CHECK(l.tabs[0].iconStyle.variations.find("FILL=1") != std::string::npos);  // checked
    CHECK(l.tabs[1].iconStyle.variations.find("FILL=0") != std::string::npos);
    // Indicator: baseWidth 212.5, padding 8, height 3 on the bar's bottom.
    CHECK(sameRect(l.indicator, 23, 54, 196.5, 3));
    CHECK(sameRect(l.tabBarBorder, 15, 56, 425, 1));
    // SwipeView backdrop below the tab bar with 10 px spacing.
    CHECK(sameRect(l.page, 15, 67, 425, 958));
    CHECK(near(l.pageRadius, theme.rounding.normal));
}

void testStates() {
    SidebarLeftState state;
    state.currentTab = 1;
    SidebarLeftLayout l = attached(state);
    CHECK(sameRect(l.indicator, 15 + 212.5 + 8, 54, 196.5, 3));
    CHECK(l.tabs[1].iconStyle.variations.find("FILL=1") != std::string::npos);

    state.extend = true;  // Ctrl+O: sidebarWidthExtended
    l = attached(state);
    CHECK(near(l.windowWidth, 760));
    CHECK(near(l.background.w, 735));
    CHECK(l.exclusiveZone == 0);

    state.pin = true;  // exclusiveZone: root.pin ? sidebarWidth : 0
    CHECK(attached(state).exclusiveZone == 750);
    state.extend = false;
    CHECK(attached(state).exclusiveZone == 460);

    // Detached FloatingWindow: the background fills the window.
    state.detach = true;
    l = computeSidebarLeftLayout(Theme{}, state, tabs(), 949, 1028, stubMeasure);
    CHECK(l.detached);
    CHECK(sameRect(l.background, 0, 0, 949, 1028));
    CHECK(near(l.radius, 0) && !l.border && !l.shadow);
    CHECK(l.exclusiveZone == 0);
    CHECK(sameRect(l.tabBar, 10, 10, 929, 42));
    CHECK(sameRect(l.page, 10, 62, 929, 956));

    // Degenerate sizes stay non-negative.
    l = attached({}, 5);
    CHECK(l.background.h >= 0 && l.content.h >= 0 && l.page.h >= 0);
}

void testHitTest() {
    SidebarLeftState state;
    const SidebarLeftLayout l = attached(state);
    CHECK(hitTestSidebarLeft(l, state, 2, 500).region == SidebarLeftRegion::Outside);   // gap, masked out
    CHECK(hitTestSidebarLeft(l, state, 460, 500).region == SidebarLeftRegion::Outside); // shadow margin
    SidebarLeftHit hit = hitTestSidebarLeft(l, state, 100, 30);
    CHECK(hit.region == SidebarLeftRegion::TabButton && hit.index == 0);
    hit = hitTestSidebarLeft(l, state, 300, 30);
    CHECK(hit.region == SidebarLeftRegion::TabButton && hit.index == 1);
    CHECK(hitTestSidebarLeft(l, state, 227.5, 30).region == SidebarLeftRegion::TabBar);  // 1 px spacing
    CHECK(hitTestSidebarLeft(l, state, 100, 500).region == SidebarLeftRegion::Page);
    CHECK(hitTestSidebarLeft(l, state, 100, 10).region == SidebarLeftRegion::Background);  // padding
    // The custom-size overlay (z 100) covers everything inside the sidebar.
    state.editingCustomSize = true;
    CHECK(hitTestSidebarLeft(l, state, 100, 30).region == SidebarLeftRegion::Overlay);
    CHECK(hitTestSidebarLeft(l, state, 100, 500).region == SidebarLeftRegion::Overlay);
    CHECK(hitTestSidebarLeft(l, state, 2, 500).region == SidebarLeftRegion::Outside);
}

void testKeys() {
    using A = SidebarLeftKeyAction;
    const KeyModifiers none;
    KeyModifiers ctrl;
    ctrl.ctrl = true;
    KeyModifiers ctrlShift = ctrl;
    ctrlShift.shift = true;

    CHECK(sidebarLeftKeyAction(XKB_KEY_Escape, none, false) == A::Close);
    CHECK(sidebarLeftKeyAction(XKB_KEY_Escape, ctrl, false) == A::Close);  // Key_Escape ignores modifiers
    CHECK(sidebarLeftKeyAction(XKB_KEY_o, ctrl, false) == A::ToggleExtend);
    CHECK(sidebarLeftKeyAction(XKB_KEY_O, ctrl, false) == A::ToggleExtend);
    CHECK(sidebarLeftKeyAction(XKB_KEY_d, ctrl, false) == A::ToggleDetach);
    CHECK(sidebarLeftKeyAction(XKB_KEY_p, ctrl, false) == A::TogglePin);
    CHECK(sidebarLeftKeyAction(XKB_KEY_o, none, false) == A::None);
    CHECK(sidebarLeftKeyAction(XKB_KEY_o, ctrlShift, false) == A::None);  // modifiers === ControlModifier
    CHECK(sidebarLeftKeyAction(XKB_KEY_Page_Down, ctrl, false) == A::NextTab);
    CHECK(sidebarLeftKeyAction(XKB_KEY_Page_Up, ctrl, false) == A::PreviousTab);
    CHECK(sidebarLeftKeyAction(XKB_KEY_Page_Down, none, false) == A::None);
    // Detached window: only Ctrl+D plus the content's tab keys.
    CHECK(sidebarLeftKeyAction(XKB_KEY_Escape, none, true) == A::None);
    CHECK(sidebarLeftKeyAction(XKB_KEY_o, ctrl, true) == A::None);
    CHECK(sidebarLeftKeyAction(XKB_KEY_p, ctrl, true) == A::None);
    CHECK(sidebarLeftKeyAction(XKB_KEY_d, ctrl, true) == A::ToggleDetach);
    CHECK(sidebarLeftKeyAction(XKB_KEY_Page_Down, ctrl, true) == A::NextTab);

    // SwipeView/TabBar index changes do not wrap.
    CHECK(sidebarLeftStepTab(0, 2, 1) == 1);
    CHECK(sidebarLeftStepTab(1, 2, 1) == 1);
    CHECK(sidebarLeftStepTab(0, 2, -1) == 0);
    CHECK(sidebarLeftStepTab(0, 0, 1) == 0);
}

void testPinWorkaround() {
    CHECK(moveCursorDispatch(9999, 9999) == "hl.dsp.cursor.move({x = 9999, y = 9999})");
    int x = 0;
    int y = 0;
    CHECK(parseCursorPosJson("{\n    \"x\": 863,\n    \"y\": 457\n}\n", x, y));
    CHECK(x == 863 && y == 457);
    CHECK(!parseCursorPosJson("unknown request", x, y));
    CHECK(!parseCursorPosJson("{}", x, y));
}

}  // namespace

int main() {
    testTabs();
    testDefaultGeometry();
    testStates();
    testHitTest();
    testKeys();
    testPinWorkaround();
    if (failures == 0) std::cout << "sidebar tests passed\n";
    return failures == 0 ? 0 : 1;
}
