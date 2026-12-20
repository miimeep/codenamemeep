// Module 2 bar geometry, a port of modules/ii/bar/{Bar,BarContent,BarGroup,
// Workspaces,ClockWidget,UtilButtons,BatteryIndicator,Resources,Media,
// LeftSidebarButton,ActiveWindow}.qml. No Wayland/Cairo here: text metrics are
// injected so the geometry is unit testable.
#pragma once

#include <array>
#include <ctime>
#include <functional>
#include <string>
#include <vector>

#include "bar/hyprland.h"
#include "bar/system.h"
#include "foundation/store.h"
#include "foundation/theme.h"

namespace codenamemeep {

struct Rect {
    double x = 0;
    double y = 0;
    double w = 0;
    double h = 0;

    bool contains(double px, double py) const;
    double right() const { return x + w; }
    double bottom() const { return y + h; }
    double cx() const { return x + w / 2; }
    double cy() const { return y + h / 2; }
};

struct TextStyle {
    std::string family;
    double pixelSize = 15;
    std::string variations;  // "wght=450,wdth=100" style; empty for none
};

struct TextSize {
    double width = 0;
    double height = 0;
};

using TextMeasure = std::function<TextSize(const std::string& text, const TextStyle& style)>;

// StyledText: digit-only strings use the numbers family without axes.
TextStyle styledText(const Theme& theme, const std::string& text, double pixelSize);
// MaterialSymbol: FILL/opsz axes and the fill-dependent weight.
TextStyle materialSymbol(const Theme& theme, double iconSize, double fill, int weightOverride = 0);

// Everything the bar shows that is not config/theme.
struct BarInputs {
    // GlobalStates
    bool barOpen = true;
    bool screenLocked = false;
    bool sidebarLeftOpen = false;
    bool sidebarRightOpen = false;
    bool superHeld = false;  // superShow / superPressAndHeld after the delay timer

    // Pointer over this bar window (surface-local coordinates).
    bool pointerInside = false;
    double pointerX = -1;
    double pointerY = -1;
    bool pointerPressed = false;

    WorkspaceView workspaces;
    std::vector<bool> workspaceHasWindow;  // !!biggestWindow per shown cell

    ResourceUsage resources;
    BatteryInfo battery;
    NetworkInfo network;
    BluetoothInfo bluetooth;
    AudioInfo audio;
    std::vector<std::string> layoutCodes;
    std::string layoutCode;

    // MprisController.activePlayer (none until D-Bus lands; see PLAN.md).
    bool mediaHasPlayer = false;
    bool mediaPlaying = false;
    double mediaProgress = 0;
    std::string mediaTitle;
    std::string mediaArtist;
};

enum class UtilKind { ScreenSnip, ScreenRecord, ColorPicker, Keyboard, Mic, DarkMode, PerformanceProfile };

struct UtilButton {
    UtilKind kind;
    Rect rect;
};

struct ResourceSlot {
    bool shown = false;
    std::string icon;
    double percentage = 0;
    bool warning = false;
    Rect rect;      // the whole Resource item
    Rect circle;    // 20x20 ClippedFilledCircularProgress
    Rect text;      // "100"-wide percentage cell
};

enum class IndicatorKind { VolumeMuted, MicMuted, Keyboard, Network, Bluetooth };

struct Indicator {
    IndicatorKind kind;
    std::string text;  // symbol name or layout code
    TextStyle style;
    Rect rect;
};

struct BarLayout {
    bool visible = true;
    double width = 0;
    int windowHeight = 0;
    double barHeight = 40;
    double baseBarHeight = 40;
    double contentTop = 0;

    bool bottom = false;
    int cornerStyle = 0;  // 0 hug, 1 float, 2 plain rectangle
    bool borderless = false;
    bool showBackground = true;
    bool floatShadow = false;
    bool verbose = true;

    // Layer-shell state (Bar.qml PanelWindow).
    int exclusiveZone = 0;
    int marginRight = 0;
    int marginBottom = 0;
    Rect inputRegion;

    Rect content;
    Rect background;
    double backgroundRadius = 0;
    bool backgroundBorder = false;
    bool corners = false;
    Rect leftCorner;
    Rect rightCorner;

    int centerStyle = 0;  // useShortenedForm
    double centerSideModuleWidth = 360;

    Rect leftSide;
    bool leftButtonVisible = true;
    Rect leftButton;
    Rect leftButtonIcon;
    bool activeWindowVisible = true;
    Rect activeWindow;

    Rect middleSection;
    Rect leftCenterGroup;
    Rect middleCenterGroup;
    Rect rightCenterGroup;

    Rect resources;
    std::array<ResourceSlot, 3> resourceSlots;
    bool mediaVisible = true;
    Rect media;
    Rect mediaCircle;
    Rect mediaText;

    double workspaceButtonWidth = 26;
    double activeWorkspaceMargin = 2;
    Rect workspaces;
    std::vector<Rect> workspaceCells;
    std::vector<std::string> workspaceLabels;
    bool showNumbers = false;

    Rect clock;
    bool showDate = true;
    bool utilVisible = false;
    Rect utilButtons;
    std::vector<UtilButton> utilButtonList;
    bool batteryVisible = false;
    Rect battery;
    Rect batteryBar;

    Rect rightSide;
    Rect rightButton;
    std::vector<Indicator> indicators;
};

BarLayout computeBarLayout(const SettingsStore& config,
                           const Theme& theme,
                           double width,
                           const BarInputs& inputs,
                           const TextMeasure& measure);

enum class BarRegion {
    None,
    LeftSide,
    LeftSidebarButton,
    Resources,
    Media,
    Workspaces,
    RightCenterGroup,  // padding/spacing of the clock group: toggles the right sidebar
    Clock,             // ClockWidget's MouseArea swallows presses (popup only)
    UtilButton,
    Battery,           // BatteryIndicator's MouseArea swallows presses (popup only)
    RightSide,
    RightSidebarButton,
};

struct BarHit {
    BarRegion region = BarRegion::None;
    int index = -1;
};

BarHit hitTestBar(const BarLayout& layout, double x, double y);

// Workspaces.qml hoverIndex: floor(mouseX / workspaceButtonWidth).
int workspaceHoverIndex(const BarLayout& layout, double x);

// Qt locale format subset used by services/DateTime.qml.
std::string formatDateTime(std::time_t time, const std::string& pattern);

}  // namespace codenamemeep
