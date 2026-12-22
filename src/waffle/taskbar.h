// WaffleBar.qml / WaffleBarContent.qml: the waffle family's taskbar, one per
// screen (GlobalStates.barOpen), 48 px at the bottom (waffles.bar.bottom) or
// the top. Left: Widgets; centre (or left, waffles.bar.leftAlignApps): Start,
// Search, Task View and the task buttons (TaskbarApps); right: the tray, the
// system button (network, volume, battery) and the clock.
//
// Its popups (BarMenu, TaskPreview, the tray overflow and tooltips) are not
// windows of their own here: the surface grows towards the screen's middle
// while one is shown and the input region covers only the bar and the popup,
// so nothing else is allocated for them and clicks elsewhere reach windows.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "bar/system.h"
#include "dock/dock.h"  // TaskbarApp
#include "ui/anim.h"
#include "ui/panelview.h"
#include "waffle/kit.h"

namespace codenamemeep {

struct TrayItem;

struct WaffleMenuItem {
    std::string icon;  // Fluent name; empty: none
    std::string text;
    std::function<void()> action;
    bool separator = false;
    bool appIcon = false;  // `icon` is an app icon (monochromeIcon: false)
};

// What a task's context menu needs from its desktop entry.
struct WaffleAppInfo {
    std::string name;  // empty: no entry
    std::string icon;
    struct Action {
        std::string name;
        std::string icon;
        std::function<void()> execute;
    };
    std::vector<Action> actions;
    std::function<void()> launch;
};

struct WaffleBarState {
    std::vector<TaskbarApp> apps;  // TaskbarApps.apps without the separator
    std::string time;              // DateTime.time
    std::string date;              // DateTime.date
    std::string tooltipDate;       // "dddd, MMMM d, yyyy"
    bool silent = false;           // Notifications.silent
    NetworkInfo network;
    AudioInfo audio;
    BatteryInfo battery;
    bool startOpen = false;        // GlobalStates.searchOpen
    bool actionCenterOpen = false;  // sidebarLeftOpen
    bool notificationCenterOpen = false;  // sidebarRightOpen
    bool overviewOpen = false;
    std::vector<const TrayItem*> trayPinned;
    std::vector<const TrayItem*> trayUnpinned;
};

// WIcons.qml
std::string waffleInternetIcon(const NetworkInfo& n);
std::string waffleVolumeIcon(const AudioInfo& a);
std::string waffleBatteryIcon(const BatteryInfo& b);       // the overlay
std::string waffleBatteryLevelIcon(const BatteryInfo& b);  // the level

class WaffleBarView : public PanelView {
public:
    struct Env {
        std::function<void()> toggleStart;
        std::function<void()> toggleOverview;
        std::function<void()> toggleActionCenter;
        std::function<void()> toggleNotificationCenter;
        std::function<void(const std::string& address)> focusWindow;
        std::function<void(const std::string& address)> closeWindow;
        std::function<void(const std::string& appId)> togglePin;
        std::function<WaffleAppInfo(const std::string& appId)> appInfo;
        std::function<void(const std::string& appsKey)> runConfigApp;  // bash -c Config.options.apps[key]
        std::function<void()> openSettings;
        std::function<void()> openFiles;
        std::function<void(int steps)> volumeStep;  // + up
        std::function<cairo_surface_t*(const TrayItem& item, int pixels)> trayIcon;  // borrowed
        std::function<void(const TrayItem& item, uint32_t button)> trayClick;
        std::function<std::string(const TrayItem& item)> trayTitle;
    };

    WaffleBarView(WaffleKit& kit, Env env);
    ~WaffleBarView() override;

    void setState(WaffleBarState state);
    const WaffleBarState& state() const { return state_; }
    void setScale(int scale) { scale_ = std::max(1, scale); }

    PanelLayer layer() const override;
    void setSize(double width, double height) override;
    void draw(cairo_t* cr, Clock::time_point now) override;
    int timeoutMs(Clock::time_point now) const override;
    void pointerMotion(double x, double y) override;
    void pointerLeave() override;
    void press(double x, double y, uint32_t button) override;
    void release(double x, double y, uint32_t button) override;
    void scroll(double dx, double dy, double steps) override;
    bool key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) override;
    void focusLost() override;
    PreviewRequest wantedPreview() const override;
    void setPreview(const std::string& address, cairo_surface_t* surface) override;

    // Tests.
    enum class Part { None, Widgets, Start, Search, TaskView, Task, TrayItem, TrayOverflow, System, Time };
    struct Hit {
        Part part = Part::None;
        int index = -1;
    };
    Hit hitTest(double x, double y) const;  // in the bar
    Rect partRect(Part part, int index = -1) const;
    enum class PopupKind { None, Menu, Preview, Tray, ToolTip };
    PopupKind popupKind() const { return popup_.kind; }
    const std::vector<WaffleMenuItem>& menuItems() const { return popup_.items; }
    void openMenuFor(Part part, int index);
    static constexpr double kBarHeight = 48;

private:
    struct Layout {
        Rect widgets, start, search, taskView, system, time;
        std::vector<Rect> tasks;
        std::vector<Rect> tray;
        Rect trayOverflow;
    };
    struct Popup {
        PopupKind kind = PopupKind::None;
        Rect anchor;  // in the bar's coordinates
        std::vector<WaffleMenuItem> items;
        int app = -1;  // Preview
        std::string text;  // ToolTip
        Tween slide;
        bool closing = false;
    };
    Layout layoutBar() const;
    double barTop() const;  // the bar's y in the surface
    Rect popupContent() const;  // the popup's visible box in the surface
    TextSize popupSize() const;
    void closePopup(bool animate);
    void openPopup(PopupKind kind, const Rect& anchor, Clock::time_point now);
    void showPreview(int app, const Rect& anchor);
    void click(const Hit& hit, uint32_t button);
    void drawBar(cairo_t* cr, const Layout& l, Clock::time_point now);
    void drawAppButton(cairo_t* cr, FxKey key, const Rect& r, bool checked, bool multiple, Part part, int index,
                       const std::function<void(const Rect&)>& icon);
    void drawPopup(cairo_t* cr, Clock::time_point now);
    std::string toolTipFor(const Hit& hit) const;
    WButtonState stateOf(const Hit& hit) const;
    void dropPreviews();

    WaffleKit& kit_;
    Effects fx_;  // this view's animations
    Env env_;
    WaffleBarState state_;
    int scale_ = 1;
    double width_ = 0, height_ = 0;
    bool inside_ = false;
    double px_ = -1, py_ = -1;  // in the surface
    Hit hovered_;
    Hit down_;
    uint32_t downButton_ = 0;
    Clock::time_point hoverSince_{};
    bool hoverTimed_ = false;  // shouldShowTooltip
    Popup popup_;
    int popupHover_ = -1;  // the menu item / preview window under the pointer
    int popupDown_ = -1;
    bool overPopup_ = false;
    Clock::time_point previewLeftAt_{};  // TaskPreview's 250 ms close timer
    bool previewTimer_ = false;
    std::map<std::string, cairo_surface_t*> previews_;
    std::map<std::string, bool> previewFailed_;
};

}  // namespace codenamemeep
