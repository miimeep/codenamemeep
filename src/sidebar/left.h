// Module 3 left sidebar host, a port of modules/ii/sidebarLeft/SidebarLeft.qml,
// SidebarLeftContent.qml and common/widgets/SecondaryTab{Bar,Button}.qml.
// Pure geometry and input mapping; the tab pages (Anime, Converter) arrive in
// later modules. No Wayland/Cairo here.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "foundation/i18n.h"
#include "foundation/theme.h"
#include "ui/types.h"

namespace codenamemeep {

struct SidebarLeftTab {
    std::string icon;  // Material Symbols name
    std::string name;  // translated
};

// SidebarLeftContent.tabButtonList (no AI tab in this rice).
std::vector<SidebarLeftTab> sidebarLeftTabs(const Translation& translation);

// State that outlives the window: SidebarLeft.qml `detach`/`pin`, the
// PanelWindow's `extend`, the SwipeView index, and the Converter flags the
// host reacts to.
struct SidebarLeftState {
    bool detach = false;
    bool pin = false;
    bool extend = false;
    int currentTab = 0;
    bool fileDialogActive = false;   // Converter file dialog open: no click-outside close
    bool editingCustomSize = false;  // VideoCompressor size editor: any click commits
};

struct SidebarLeftTabGeometry {
    Rect cell;        // TabButton (MouseArea fills it)
    Rect background;  // buttonBackground, inset 3
    Rect icon;
    Rect text;
    TextStyle iconStyle;
    TextStyle textStyle;
};

struct SidebarLeftLayout {
    bool detached = false;
    // Attached: PanelWindow width. Detached: the toplevel's size.
    double windowWidth = 0;
    double windowHeight = 0;
    double sidebarWidth = 0;
    int exclusiveZone = 0;

    Rect background;  // sidebarLeftBackground; also the input mask
    double radius = 0;
    bool border = false;
    bool shadow = false;

    Rect content;  // ColumnLayout, sidebarPadding margins
    Rect tabBar;
    std::vector<SidebarLeftTabGeometry> tabs;
    Rect indicator;
    Rect tabBarBorder;
    Rect page;  // SwipeView backdrop (colLayer1)
    double pageRadius = 0;
};

// Where the moving parts are; without one, everything is at its target.
struct SidebarLeftMotion {
    double indicatorLow = 0;   // SecondaryTabBar's AnimatedTabIndexPair
    double indicatorHigh = 0;
    double sidebarWidth = 0;   // the background's `Behavior on width`
    double windowWidth = 0;    // attached: wide enough for the whole move
};

// Attached windows ignore `windowWidth`; it is derived from the theme.
SidebarLeftLayout computeSidebarLeftLayout(const Theme& theme, const SidebarLeftState& state,
                                           const std::vector<SidebarLeftTab>& tabs, double windowWidth,
                                           double windowHeight, const TextMeasure& measure,
                                           const SidebarLeftMotion* motion = nullptr);

// PanelWindow implicitWidth. QML always uses the extended width; only the
// background is visible, so the surface follows `extend` to keep the buffer
// small (see PLAN.md, Module 3 memory notes).
double sidebarLeftWindowWidth(const Theme& theme, bool extend);

// SwipeView's ListView: spacing 10, highlightMoveDuration 250 (InOutQuad).
inline constexpr double kSidebarPageSpacing = 10;
inline constexpr int kSidebarPageMoveMs = 250;

enum class SidebarLeftRegion { Outside, Overlay, TabButton, TabBar, Page, Background };

struct SidebarLeftHit {
    SidebarLeftRegion region = SidebarLeftRegion::Outside;
    int index = -1;
};

SidebarLeftHit hitTestSidebarLeft(const SidebarLeftLayout& layout, const SidebarLeftState& state, double x, double y);

enum class SidebarLeftKeyAction { None, Close, ToggleExtend, ToggleDetach, TogglePin, NextTab, PreviousTab };

// Keys.onPressed of SidebarLeftContent (tabs) then the background/detached
// window (Esc, Ctrl+O/D/P). `keysym` is an XKB keysym.
SidebarLeftKeyAction sidebarLeftKeyAction(uint32_t keysym, KeyModifiers mods, bool detached);

// SwipeView increment/decrementCurrentIndex and the tab bar WheelHandler: no wrap.
int sidebarLeftStepTab(int current, int count, int step);

}  // namespace codenamemeep
