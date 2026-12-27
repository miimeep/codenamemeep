// The Settings app (ii/settings.qml): an ApplicationWindow with a title bar,
// a collapsible NavigationRail (expand button, "Config file" FAB, eight page
// buttons with a moving highlight) and a content pane whose Loader fades
// between pages.
//
// Module 11 ports the window and the About page (modules/settings/About.qml,
// identical in the dot-changes arch and gentoo copies and the live ii/
// file); Module 20 the Bar page's Tray section; Module 23 the Interface page
// (settings/form.h widgets). The other pages have their rail entries; their
// bodies come in Module 23b, so selecting one shows the empty content pane.
//
// This file knows nothing about Wayland. The host creates the xdg_toplevel
// only while the window is open and destroys this object with it: nothing of
// the window (pages, decoded logos, buffers) stays allocated while closed.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "foundation/store.h"
#include "foundation/sysinfo.h"
#include "foundation/theme.h"
#include "ui/anim.h"
#include "ui/effects.h"
#include "ui/paint.h"
#include "ui/types.h"

typedef struct _cairo cairo_t;

namespace codenamemeep {

class Translation;

inline constexpr int kSettingsWidth = 1100;  // ApplicationWindow width/height
inline constexpr int kSettingsHeight = 750;
inline constexpr int kSettingsMinWidth = 750;  // minimumWidth/minimumHeight
inline constexpr int kSettingsMinHeight = 500;
inline constexpr const char* kSettingsTitle = "codenamemeep Settings";  // the Hyprland float rule's title

// Pointer buttons (linux/input-event-codes.h values).
inline constexpr uint32_t kSettingsLeftButton = 0x110;
inline constexpr uint32_t kSettingsRightButton = 0x111;

struct SettingsPageInfo {
    const char* name;  // untranslated
    const char* icon;
    double iconRotation;
    const char* key;  // IPC name
};
// settings.qml `pages`, in rail order.
const std::vector<SettingsPageInfo>& settingsPages();
// An IPC page argument (key, untranslated name in any case, or index) -> index.
std::optional<int> settingsPageIndex(const std::string& name);

struct SettingsEnv {
    const Theme& theme;
    const TextMeasurer& measurer;
    const SettingsStore& config;
    const Translation* translation = nullptr;
    const SystemInfo& systemInfo;
    std::filesystem::path iconsDir;    // Quickshell.shellPath("assets/icons")
    std::filesystem::path configFile;  // ~/.config/codenamemeep/config.json
    std::filesystem::path iconCacheDir;  // rasterized SVG logos
    // Quickshell.iconPath(name): the icon theme lookup.
    std::function<std::optional<std::filesystem::path>(const std::string&, int)> iconPath;
    Color linkColor;  // the Qt palette's Link role (kdeglobals [Colors:View] ForegroundLink)
    std::filesystem::path shellDir;       // the rice (scripts/ for switchwall.sh and the random walls)
    std::filesystem::path configHome;     // Directories.config (hypr/hyprlock.conf)
    std::vector<std::string> languages;   // Translation.allAvailableLanguages, sorted
    std::filesystem::path dataDir;        // bundled data (About's miipium.png)
    // The Hyprland side (General's keyboard, Interface's cursor, Displays, Keybinds).
    std::string kbLayouts;   // the main keyboard now: "us,ru"
    std::string kbVariants;  // ",phonetic"
    std::string kbOptions;   // "grp:win_space_toggle"
    std::string xkbBaseLst;  // rules/base.lst, for the layout names
    std::vector<std::string> cursorThemes;
    std::string cursorTheme;  // XCURSOR_THEME now
    int cursorSize = 24;      // XCURSOR_SIZE now
    // The installed Hyprland config loads settings.lua (else install.sh has
    // to run again for these pages to take effect).
    bool hyprSettingsWired = true;
    // About's update buttons: the checkout `git pull` runs in, and the prefix
    // the running daemon is installed in (empty: a build tree).
    std::filesystem::path sourceRoot{};
    std::filesystem::path installPrefix{};
    // Where the running updater reports its progress (update.sh apply).
    std::filesystem::path updateStatus{};
    bool laptop = true;  // power profiles are offered on laptops only
    // Where the user's own icon and cursor themes go (~/.local/share/icons).
    std::filesystem::path userIconDir{};
};

struct SettingsHost {
    std::function<void()> close;                          // root.close() -> Qt.quit()
    std::function<void(const std::string&)> openUrl;     // Qt.openUrlExternally
    std::function<void(const std::string&)> copyText;    // Quickshell.clipboardText
    std::function<void(const std::string&, bool)> setBool;  // Config.options.<key> = value
    std::function<void(const std::string&, const json&)> setValue;  // the same, any value
    std::function<void()> requestPaste;  // read the clipboard, then SettingsWindow::paste()
    std::function<void(const std::vector<std::string>&)> run;  // Quickshell.execDetached
    // A Hyprland socket request ("j/monitors all") and its reply.
    std::function<std::string(const std::string&)> hyprRequest;
    // Runs argv in the background; `done` gets the exit code and stdout. The
    // job ends with the window.
    std::function<void(const std::vector<std::string>&, std::function<void(int, const std::string&)>)> capture;
};

// A ContentPage (StyledFlickable around a centred ColumnLayout, 20 px top
// margin, 100 px bottom padding) and its StyledScrollBar. Subclasses lay out
// and draw the column; coordinates are window coordinates.
class SettingsPage {
public:
    using Clock = std::chrono::steady_clock;

    explicit SettingsPage(const SettingsEnv& env, SettingsHost& host) : env_(env), host_(host) {}
    virtual ~SettingsPage() = default;
    SettingsPage(const SettingsPage&) = delete;
    SettingsPage& operator=(const SettingsPage&) = delete;

    // The Loader's rect (moves while the page slides in).
    void setViewport(const Rect& viewport);
    const Rect& viewport() const { return viewport_; }
    double contentY() const { return contentY_; }
    double maxContentY();

    void draw(cairo_t* cr, int scale, Clock::time_point now = Clock::now());
    // The last draw left a colour or ripple moving.
    virtual bool animating() const { return fx_.running() || velocity_ != 0; }
    // Returns true when the page needs a redraw.
    bool hover(double x, double y);
    bool press(double x, double y, uint32_t button);
    bool motion(double x, double y);
    bool release(double x, double y, uint32_t button);
    bool wheel(double x, double y, double dy, bool discrete);
    void leave();
    void drawPopups(cairo_t* cr, const Rect& window) {
        popupBounds_ = window;
        drawOverlay(cr);
    }

    // Keyboard input for a focused text field; false when not used.
    virtual bool key(uint32_t, const std::string&, KeyModifiers) { return false; }
    virtual void paste(const std::string&) {}
    virtual bool textFocused() const { return false; }
    // Cursor blinking and held buttons.
    virtual int timeoutMs(Clock::time_point) const { return -1; }
    virtual bool tick(Clock::time_point) { return false; }

    // ContentPage { forceWidth } and its column's implicit width.
    virtual bool forceWidth() const { return false; }
    virtual double baseWidth() const { return 600; }

protected:
    // Lays the column out at (x, y) with `width`; returns its implicit height.
    virtual double layoutColumn(double x, double y, double width) = 0;
    virtual double columnImplicitWidth() { return baseWidth(); }
    virtual void drawColumn(cairo_t* cr, int scale) = 0;
    // Popups (tooltips) above the page, not clipped to it.
    virtual void drawOverlay(cairo_t*) {}
    virtual void columnHover(double, double) {}
    virtual void columnPress(double, double, uint32_t) {}
    virtual void columnRelease(double, double, uint32_t) {}
    // A popup's own scrolling; true when the wheel was taken.
    virtual bool columnWheel(double, double, double, bool) { return false; }

    std::string tr(const char* text) const;
    const Rect& popupBounds() const { return popupBounds_; }  // the window, for tooltips

    const SettingsEnv& env_;
    SettingsHost& host_;
    double hoverX_ = -1;
    double hoverY_ = -1;
    Effects fx_;  // for drawColumn()

private:
    struct Geometry {
        Rect column;
        double contentHeight = 0;
        Rect scrollTrack;  // the ScrollBar item
        Rect handle;
    };
    Geometry geometry();
    void scrollTo(double y);
    void advanceFlick(Clock::time_point now);

    Rect viewport_;
    Rect popupBounds_;
    double contentY_ = 0;
    double velocity_ = 0;  // the wheel's flick, px/s (positive scrolls down)
    Clock::time_point flickAt_{};
    bool scrollHovered_ = false;
    bool scrollPressed_ = false;
    double scrollGrabOffset_ = 0;
};

// The window's geometry for the current animation state.
struct SettingsRailButton {
    Rect hit;         // the TabButton (full rail width)
    Rect background;  // itemBackground
    Rect symbol;      // the MaterialSymbol's box
    Rect text;        // itemText
    double visualWidth = 0;
};

struct SettingsLayout {
    bool titlebar = true;
    Rect title;
    Rect close;
    Rect closeSymbol;
    Rect railWrapper;
    Rect expand;
    Rect expandSymbol;
    double expandRotation = 0;  // degrees
    Rect fab;
    Rect fabIcon;
    Rect fabText;    // StyledText inside the Revealer
    Rect fabReveal;  // the Revealer's clip
    double tabTop = 0;
    std::vector<SettingsRailButton> tabs;
    Rect highlight;
    Rect content;  // the content container
    Rect page;     // the Loader (topMargin while sliding in)
    double pageOpacity = 1;
};

class SettingsWindow {
public:
    using Clock = std::chrono::steady_clock;

    SettingsWindow(const SettingsEnv& env, SettingsHost host, int initialPage = 0);
    ~SettingsWindow();
    SettingsWindow(const SettingsWindow&) = delete;
    SettingsWindow& operator=(const SettingsWindow&) = delete;

    void resize(int width, int height);
    int width() const { return width_; }
    int height() const { return height_; }

    int currentPage() const { return currentPage_; }
    int shownPage() const { return shownPage_; }
    void setCurrentPage(int index);
    bool expanded() const;
    void toggleExpanded();  // NavigationRailExpandButton

    SettingsLayout layout(Clock::time_point now) const;
    void draw(cairo_t* cr, int scale, Clock::time_point now);

    // Input in window coordinates. Each returns true when a redraw is needed.
    bool pointerMotion(double x, double y);
    void pointerLeave();
    bool press(double x, double y, uint32_t button);
    bool release(double x, double y, uint32_t button);
    bool wheel(double dy, bool discrete);
    // Keys.onPressed of the content ColumnLayout.
    bool key(uint32_t keysym, const std::string& utf8, KeyModifiers mods);
    void paste(const std::string& text);

    // Animations and the FAB's revert timer.
    int timeoutMs(Clock::time_point now) const;
    bool tick(Clock::time_point now);
    bool animating(Clock::time_point now) const;

    void configChanged();
    std::string summary(Clock::time_point now) const;  // for IPC/tests
    SettingsPage* page() { return page_.get(); }

private:
    enum class Target { None, Close, Expand, Fab, Tab, Page };
    struct Hit {
        Target target = Target::None;
        int index = -1;
    };
    Hit hitAt(double x, double y, Clock::time_point now) const;
    std::string tr(const char* text) const;
    void startSwitch(Clock::time_point now);
    void showPage(int index);
    void syncPage(Clock::time_point now);
    void retargetFab(Clock::time_point now);
    void animateExpanded(Clock::time_point now);
    void animateHighlight(Clock::time_point now);
    double tabTextWidth(int index) const;
    void measureLabels();
    std::string fabText() const;

    const SettingsEnv& env_;
    SettingsHost host_;
    int width_ = kSettingsWidth;
    int height_ = kSettingsHeight;
    int currentPage_ = 0;
    int shownPage_ = 0;
    std::unique_ptr<SettingsPage> page_;
    std::vector<double> tabTextWidths_;
    // `expanded: root.width > 900` until the expand button breaks the binding.
    std::optional<bool> expandedOverride_;

    Tween railWidth_;      // navRailWrapper.implicitWidth (elementMoveFast)
    Tween railProgress_;   // rail buttons' expanded transitions (elementMoveFast)
    Tween expandRotation_; // NavigationRailExpandButton.rotation (elementMoveFast)
    Tween fabReveal_;      // the FAB Revealer's implicitWidth (elementMoveEnter)
    Tween highlightTop_;   // NavigationRailTabArray highlight topMargin (expressiveFastSpatial)

    // switchAnim: fade out (100 ms), swap the page, fade in and slide up (200 ms).
    enum class Switch { Idle, FadeOut, FadeIn };
    Switch switch_ = Switch::Idle;
    Clock::time_point switchStart_{};

    bool fabJustCopied_ = false;
    std::optional<Clock::time_point> fabRevertAt_;

    double pointerX_ = -1;
    double pointerY_ = -1;
    bool pointerInside_ = false;
    Hit pressed_;
    double pressX_ = -1;
    double pressY_ = -1;
    Effects fx_;
    uint32_t pressedButton_ = 0;
};

// The Qt palette Link colour from a kdeglobals file (QT_QPA_PLATFORMTHEME
// kde), or KDE's default when absent.
Color kdeLinkColor(const std::filesystem::path& kdeglobals);

}  // namespace codenamemeep
