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
#include "services/tray.h"
#include "ui/types.h"

namespace codenamemeep {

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
    // Where the held left button went down (-1: not held).
    double pressX = -1;
    double pressY = -1;

    int gamma = 100;  // Hyprsunset.gamma (the brightness ScrollHint's icon)
    bool powerProfiles = false;  // a laptop: the profile button has something to do

    WorkspaceView workspaces;
    std::vector<bool> workspaceHasWindow;  // !!biggestWindow per shown cell
    std::vector<std::string> workspaceClass;  // biggestWindow.class

    ResourceUsage resources;
    BatteryInfo battery;
    NetworkInfo network;
    BluetoothInfo bluetooth;
    AudioInfo audio;
    std::vector<std::string> layoutCodes;
    std::string layoutCode;

    // MprisController.activePlayer. The title as sent by the player.
    bool mediaHasPlayer = false;
    bool mediaPlaying = false;
    double mediaProgress = 0;
    std::string mediaTitle;
    std::string mediaArtist;
    std::string mediaCleanTitle;  // cleanMusicTitle(mediaTitle): the text shown

    // Notifications.silent and .unread (NotificationUnreadCount).
    bool notificationsSilent = false;
    int notificationsUnread = 0;

    // SysTray: TrayService.pinnedItems / unpinnedItems, SystemTray.items.
    std::vector<const TrayItem*> trayPinned;
    std::vector<const TrayItem*> trayUnpinned;
    bool trayAny = false;
    bool trayOverflowOpen = false;

    // WeatherBar (bar.weather.enable): Weather.data's symbol and temperature.
    bool weatherShown = false;
    std::string weatherSymbol = "cloud";
    std::string weatherTemp = "--°";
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

enum class IndicatorKind { VolumeMuted, MicMuted, Keyboard, Notifications, Network, Bluetooth };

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
    // SysTray, left of the right sidebar button (hidden in the shortened
    // centre forms): the overflow RippleButton, the pinned items, the "•".
    bool trayVisible = false;
    Rect tray;
    bool trayOverflowVisible = false;
    Rect trayOverflowButton;      // the Button (fills the bar's height)
    Rect trayOverflowBackground;  // its 24x24 background
    std::vector<Rect> trayItems;  // per pinned item: 20 px wide, the bar's height
    bool traySeparatorVisible = false;
    Rect traySeparator;
    Rect rightButton;
    // WeatherBar in its BarGroup, at the far end of the right side's RTL row
    // (after the filler), 4 px from the middle section.
    bool weatherVisible = false;
    Rect weatherGroup;   // the BarGroup (its background is 4 px shorter at each edge)
    Rect weatherButton;  // the MouseArea
    Rect weatherIcon;
    Rect weatherText;
    std::vector<Indicator> indicators;
    // NotificationUnreadCount's notifPing: the dot, or the count in it.
    Rect notificationPing;
    std::string notificationCount;
};

// `natural`: QtQuick Text's unrounded width (TextMeasurer::naturalWidth),
// where the tray needs it; without it, `measure`'s width.
using NaturalWidth = std::function<double(const std::string& text, const TextStyle& style)>;
BarLayout computeBarLayout(const SettingsStore& config,
                           const Theme& theme,
                           double width,
                           const BarInputs& inputs,
                           const TextMeasure& measure,
                           const NaturalWidth& natural = {});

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
    TrayOverflow,
    TrayItem,  // index: in BarInputs::trayPinned
    KeyboardLayout,  // the layout code among the right button's indicators: the layout menu
    Weather,         // WeatherBar: hover popup, right click refreshes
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
