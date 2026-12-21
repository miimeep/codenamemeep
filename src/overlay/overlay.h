// The widget overlay (modules/ii/overlay): Overlay.qml's window state,
// OverlayContent (scrim, Esc, click-away WidgetCanvas), OverlayTaskbar and
// the StyledOverlayWidget frame every widget sits in (title bar, pin /
// clickability / center / close buttons, transparency slider, drag and
// resize with persistence to Persistent.states.overlay.<id>).
//
// This file knows nothing about Wayland: everything is in overlay (screen)
// coordinates and is split into "parts" -- the taskbar and each visible
// widget -- that the host gives their own small buffers (subsurfaces), so a
// pinned widget costs its own area, not a full-screen buffer.
//
// The MangoHud FPS limiter widget (fpsLimiter) is excluded from the port by
// the user's decision; its button is not shown, and its identifier in
// Persistent.states.overlay.open is kept untouched.
#pragma once

#include <cairo.h>

#include <poll.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "foundation/store.h"
#include "foundation/theme.h"
#include "ui/anim.h"
#include "ui/effects.h"
#include "ui/paint.h"
#include "ui/types.h"

namespace codenamemeep {

class Translation;
struct ResourceHistory;

inline constexpr double kOverlayResizeMargin = 8;   // StyledOverlayWidget.resizeMargin
inline constexpr double kOverlayPadding = 6;        // StyledOverlayWidget.padding
inline constexpr double kOverlayDragThreshold = 10;  // QStyleHints::startDragDistance
inline constexpr double kOverlayTaskbarTop = 50;    // OverlayContent: topMargin 50

struct OverlayWidgetInfo {
    const char* identifier;
    const char* symbol;
};
// OverlayContext.availableWidgets without fpsLimiter, in taskbar order.
const std::vector<OverlayWidgetInfo>& overlayAvailableWidgets();
const OverlayWidgetInfo* overlayWidgetInfo(std::string_view identifier);
// StyledOverlayWidget.title: "floatingImage" -> "Floating Image".
std::string overlayWidgetTitle(std::string_view identifier);
// Pointer buttons (linux/input-event-codes.h values).
inline constexpr uint32_t kOverlayLeftButton = 0x110;
inline constexpr uint32_t kOverlayRightButton = 0x111;
inline constexpr uint32_t kOverlayMiddleButton = 0x112;

struct OverlayEnv {
    const Theme& theme;
    const TextMeasurer& measurer;
    SettingsStore& config;
    SettingsStore& persistent;
    const Translation* translation = nullptr;
    std::filesystem::path home;
    std::filesystem::path tempImages;  // Directories.tempImages
    // Tests: replaces starting widget jobs (receives the argv).
    std::function<void(const std::vector<std::string>&)> testSpawn;
    const ResourceHistory* resources = nullptr;  // ResourceUsage
    std::filesystem::path shellDir;               // Quickshell.shellPath("") of the rice
    std::filesystem::path notesPath;              // Directories.notesPath
};

// What a widget may ask of the overlay and the daemon.
struct OverlayHost {
    std::function<void()> closeOverlay;                          // GlobalStates.overlayOpen = false
    std::function<void(const std::vector<std::string>&)> spawn;  // Quickshell.execDetached
    std::function<void(const std::string&)> copyText;            // Quickshell.clipboardText
    std::function<void()> requestPaste;                          // clipboard text -> Overlay::paste()
};

struct ToolTipGeometry;

// A StyledToolTip shown while its parent is hovered.
struct OverlayToolTip {
    std::string text;
    Rect anchor;  // the parent item, overlay coordinates
};

// A title bar button of the frame.
enum class OverlayTitleButton { Center, Clickability, Pin, Close };

// StyledOverlayWidget's geometry in overlay coordinates.
struct OverlayFrame {
    Rect widget;    // the AbstractWidget MouseArea (border + resizeMargin)
    Rect border;    // the bordered, rounded Rectangle
    Rect titleBar;
    Rect icon;      // MaterialSymbol (20 px)
    Rect title;     // StyledText, elided
    bool sliderShown = false;
    Rect sliderIcon;  // "opacity" symbol (18 px)
    Rect slider;      // XS StyledSlider, 90 px
    struct Button {
        OverlayTitleButton kind;
        Rect rect;
        Rect iconBox;
        const char* icon;
        bool toggled;
    };
    std::vector<Button> buttons;
    Rect content;  // contentContainer
};

// A StyledOverlayWidget subclass: the frame is handled by Overlay; the
// subclass provides its traits and content.
class OverlayWidget {
public:
    using Clock = std::chrono::steady_clock;

    struct Traits {
        bool fancyBorders = true;
        bool showCenterButton = false;
        bool showClickabilityButton = true;
        bool showTransparencySlider = false;
        bool resizable = true;
        bool fixedOpacity = false;  // `opacity: 1` overrides the clickthrough opacity
    };

    OverlayWidget(OverlayEnv& env, OverlayHost& host, std::string identifier);
    virtual ~OverlayWidget() = default;
    OverlayWidget(const OverlayWidget&) = delete;
    OverlayWidget& operator=(const OverlayWidget&) = delete;

    const std::string& identifier() const { return identifier_; }
    virtual Traits traits() const { return {}; }
    virtual std::string title() const { return overlayWidgetTitle(identifier_); }
    // minimumWidth/minimumHeight (default: the contentItem's implicit size).
    virtual double minimumWidth() const = 0;
    virtual double minimumHeight() const = 0;
    virtual double contentOpacity() const { return 1; }
    virtual void setContentOpacity(double) {}

    // Draws the contentItem into `frame.content` (global coordinates).
    // `pinnedLook`: actuallyPinned (some backgrounds turn transparent).
    virtual void drawContent(cairo_t* cr, const OverlayFrame& frame, bool overlayOpen) = 0;

    // Content input, in global coordinates (only while the content can
    // receive input). press returns true when it took the press (no drag).
    virtual void contentHover(double, double, bool) {}
    virtual bool contentPress(double, double, uint32_t) { return false; }
    virtual void contentMotion(double, double) {}
    virtual void contentRelease(double, double, uint32_t) {}
    virtual void contentCancel() {}
    virtual bool contentWheel(double, double, double, bool) { return false; }
    virtual bool key(uint32_t, const std::string&, KeyModifiers) { return false; }
    virtual void focusChanged(bool) {}
    // A press elsewhere (another item took the focus).
    virtual void pressedElsewhere() {}
    // The clipboard text a requestPaste() asked for.
    virtual void paste(const std::string&) {}

    virtual void configChanged() {}
    // ResourceUsage ticked (a new sample in env.resources).
    virtual void resourcesSampled() {}
    // The pactl subscribe stream reported a sink, source or stream change.
    virtual void audioChanged() {}
    // Animation/timers; tick returns true when the widget needs a redraw.
    virtual int timeoutMs(Clock::time_point) const { return -1; }
    virtual bool tick(Clock::time_point) { return false; }
    virtual void appendPollFds(std::vector<pollfd>&) const {}
    // Returns true when the widget needs a redraw.
    virtual bool dispatch(const std::vector<pollfd>&, size_t&) { return false; }

    // Persistent.states.overlay.<identifier>
    double persistentNumber(const char* key, double fallback = 0) const;
    bool persistentBool(const char* key, bool fallback = false) const;
    void setPersistent(const char* key, const json& value);
    bool pinned() const { return persistentBool("pinned"); }
    // `clickthrough: persistentStateEntry.clickthrough` unless a widget overrides it.
    virtual bool clickthrough() const { return persistentBool("clickthrough"); }
    // An open Popup of the content (drawn above everything, outside the
    // widget's clip, and taking input where it is), in overlay coordinates.
    virtual std::optional<Rect> popupRect() const { return std::nullopt; }
    virtual void drawPopup(cairo_t*) {}
    // The StyledToolTip of the hovered content item, if any.
    virtual std::optional<OverlayToolTip> contentToolTip() const { return std::nullopt; }

    // Overlay-owned frame state.
    std::optional<double> dragX, dragY;          // root.x/y while moved
    std::optional<double> resizeW, resizeH;      // contentContainer implicit size while resizing
    OverlayFrame frame;
    double screenWidth = 1920;  // root.parent (the WidgetCanvas)
    double screenHeight = 1080;
    // Bumped whenever the widget's set of poll fds changes, so fds appended
    // before a change are skipped instead of handed to the wrong process.
    // Unique across widgets (a freed widget's address may be reused).
    unsigned fdGeneration = 0;
    void bumpFdGeneration();
    bool redrawRequested = true;
    void requestRedraw() { redrawRequested = true; }
    // Only the contentItem changed (an animation frame): the frame around
    // it can be kept.
    bool contentRedrawRequested = false;
    // Button colours, ripples and tab indicators, of the frame and the content.
    Effects frameFx;
    Effects contentFx;
    double pressX = -1;  // the last press (ripples start there)
    double pressY = -1;
    // The last draw left something moving (the next frame callback redraws).
    virtual bool animating() const { return frameFx.running() || contentFx.running(); }

protected:
    OverlayEnv& env_;
    OverlayHost& host_;
    std::string identifier_;
};

class Overlay {
public:
    using Clock = std::chrono::steady_clock;
    // Builds the widget for an identifier (nullptr for unknown ones).
    using Factory = std::function<std::unique_ptr<OverlayWidget>(const std::string&, OverlayEnv&, OverlayHost&)>;

    Overlay(OverlayEnv env, OverlayHost host, Factory factory);
    ~Overlay();
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;

    // GlobalStates.overlayOpen
    bool isOpen() const { return open_; }
    void setOpen(bool open);

    // The overlay window's size (the PanelWindow anchored to every edge).
    void setScreenSize(double width, double height);
    double screenWidth() const { return screenW_; }
    double screenHeight() const { return screenH_; }

    // Overlay.qml's Loader: active while open or while a widget is pinned.
    bool wantsWindow() const;
    // Re-reads Persistent.states.overlay (open list, pinned flags) and
    // creates/frees widgets: a widget exists while it is visible
    // (overlay open, or pinned), and is freed with its buffers otherwise.
    void sync();

    // DateTime.time and Battery for the taskbar.
    void setTime(const std::string& text);
    void setBattery(bool available, double percentage, bool charging, bool low);

    // Keyboard focus mode of the window.
    enum class KeyboardMode { None, OnDemand, Exclusive };
    KeyboardMode keyboardMode() const;
    // `mask` while closed: the contentItems of the clickable pinned widgets.
    std::vector<Rect> clickableRegions() const;
    // That region for part `key` (overlay coordinates), if it has one.
    std::optional<Rect> inputRegionFor(const std::string& key) const;
    // colScrim (with darkenScreen) at the opacity it has at `now`.
    Color scrimColor(Clock::time_point now) const;
    // OverlayContent.qml: a new window zooms from 1.08 to 1 around its centre
    // (openingZoomAnimation) while the scrim fades in.
    void windowShown(Clock::time_point now);
    double zoom(Clock::time_point now) const { return zoom_.value(now); }

    // Parts: the taskbar (while open or fading out) and the visible widgets, bottom to top.
    struct Part {
        std::string key;  // "taskbar" or the widget identifier
        Rect rect;        // integral bounds of what the part draws
        double opacity = 1;
        bool dirty = true;
        // Only `content` needs repainting (the rest of the part is as last drawn).
        bool contentOnly = false;
        Rect content;
    };
    std::vector<Part> parts();
    // Draws part `key` onto `cr`, whose origin is the overlay's origin.
    void drawPart(cairo_t* cr, const std::string& key);
    // Repaints only the widget's content area (what lies under it included).
    void drawPartContent(cairo_t* cr, const std::string& key);
    void markClean(const std::string& key);
    void markAllDirty();

    // Pointer input in overlay coordinates.
    void pointerMotion(double x, double y);
    void pointerLeave();
    void press(double x, double y, uint32_t button);
    void release(double x, double y, uint32_t button);
    // `steps`: wheel detents (positive = up); pixel deltas otherwise.
    void wheel(double x, double y, double steps, bool isWheel);
    // Returns true when the key was used.
    bool key(uint32_t sym, const std::string& text, KeyModifiers mods);
    void setKeyboardFocus(bool focused);
    void paste(const std::string& text);

    void configChanged();
    void resourcesSampled();
    void audioChanged();
    int timeoutMs(Clock::time_point now) const;
    void tick(Clock::time_point now);
    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t index);

    // State for IPC/tests.
    const std::vector<std::unique_ptr<OverlayWidget>>& widgets() const { return widgets_; }
    OverlayWidget* widget(std::string_view identifier) const;
    std::vector<std::string> openList() const;
    // WidgetButton.onClicked / altAction, and the frame's functions.
    void toggleWidget(const std::string& identifier);
    void centerWidget(const std::string& identifier);
    void closeWidget(const std::string& identifier);
    void togglePinned(const std::string& identifier);
    void toggleClickthrough(const std::string& identifier);

    // Layout (exposed for tests).
    struct TaskbarLayout {
        Rect rect;
        std::vector<Rect> buttons;  // one per overlayAvailableWidgets()
        std::vector<Rect> buttonIcons;
        Rect separator1;
        Rect time;
        bool battery = false;
        Rect separator2;
        Rect batteryIcon;
        Rect batteryText;
        double buttonRadius = 0;
    };
    TaskbarLayout taskbarLayout() const;
    OverlayFrame frameFor(const OverlayWidget& widget) const;
    std::string timeText() const { return time_; }

private:
    enum class PressKind { None, Canvas, TaskbarButton, TaskbarBackground, Widget, Slider, Content };

    void layoutAll();
    void pressImpl(double x, double y, uint32_t button);
    OverlayWidget* widgetAt(double x, double y) const;
    bool contentReceivesInput(const OverlayWidget& w) const;
    void savePosition(OverlayWidget& w, double x, double y, double width, double height);
    void setOpenList(const std::vector<std::string>& list);
    double widgetOpacity(const OverlayWidget& w) const;
    void drawTaskbar(cairo_t* cr, Clock::time_point now);
    void drawWidget(cairo_t* cr, OverlayWidget& w, bool contentOnly = false);
    void updateHover();
    Rect partRect(const OverlayWidget& w) const;
    std::optional<OverlayToolTip> toolTipFor(const OverlayWidget& w) const;
    std::optional<ToolTipGeometry> toolTipGeometry(const OverlayWidget& w) const;
    Part widgetPart(const OverlayWidget& w) const;
    // Text metrics for layout, cached: the overlay lays out on every
    // pointer motion, and Pango measuring is the expensive part.
    double textWidth(const std::string& text, const TextStyle& style) const;
    double symbolWidth(const std::string& icon, const TextStyle& style) const;

    OverlayEnv env_;
    OverlayHost host_;
    Factory factory_;
    std::vector<std::unique_ptr<OverlayWidget>> widgets_;  // open-list order
    std::vector<std::string> lastWanted_;
    bool open_ = false;
    double screenW_ = 1920;
    double screenH_ = 1080;
    std::string time_;
    bool batteryAvailable_ = false;
    double batteryPercentage_ = 1;
    bool batteryCharging_ = false;
    bool batteryLow_ = false;
    bool taskbarDirty_ = true;
    Effects taskbarFx_;
    Tween scrim_;    // `bg` opacity
    Tween taskbar_;  // OverlayTaskbar opacity
    Tween zoom_;     // OverlayContent.scale
    bool keyboardFocus_ = false;

    // Pointer.
    double pointerX_ = -1;
    double pointerY_ = -1;
    bool pointerInside_ = false;
    int hoverTaskbarButton_ = -1;
    std::string hoverWidget_;
    int hoverTitleButton_ = -1;
    PressKind pressKind_ = PressKind::None;
    uint32_t pressButton_ = 0;
    std::string pressWidget_;
    int pressIndex_ = -1;   // taskbar or title button
    double pressX_ = 0;
    double pressY_ = 0;
    double pressWidgetX_ = 0;
    double pressWidgetY_ = 0;
    bool resizing_ = false;
    int resizeDirX_ = 0;
    int resizeDirY_ = 0;
    bool dragActive_ = false;
    double sliderPosition_ = -1;  // pressed transparency slider position
    std::string topWidget_;       // z: 2 while being dragged

    struct FdSlots {
        const OverlayWidget* widget;
        unsigned generation;
        size_t count;
    };
    mutable std::vector<FdSlots> fdSlots_;
    mutable std::vector<std::pair<std::string, double>> widthCache_;  // bounded (kWidthCacheSize)
};

}  // namespace codenamemeep
