// Dock.qml, DockApps.qml, DockAppButton.qml and TaskbarApps.qml: the ii
// family's dock (dock.enable), one per screen, at the bottom edge.
//
// The surface is only as wide as the dock (the QML window spans the screen,
// masked to the dock): a ~600 x 75 buffer instead of a screen-wide one. It
// grows upwards while the window previews are shown, which the QML puts in
// a popup above the dock. Hidden (auto-hide), the content slides down and
// the input region shrinks to the hover strip (dock.hoverRegionHeight), as
// the MouseArea's topMargin does.
//
// Previews: ScreencopyView in the QML is a live view. Here each window is
// captured once when the popup opens (hyprland_toplevel_export, one at a
// time through the host), at its preview size, and dropped with the popup.
#pragma once

#include <cairo/cairo.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bar/hyprland.h"
#include "bar/iconcache.h"
#include "foundation/i18n.h"
#include "foundation/theme.h"
#include "ui/anim.h"
#include "ui/effects.h"
#include "ui/paint.h"
#include "ui/panelview.h"

namespace codenamemeep {

class SettingsStore;

struct TaskbarWindow {
    std::string address;
    std::string title;
    bool active = false;  // Toplevel.activated
    double width = 0;     // the window's size (previews keep its aspect)
    double height = 0;
    bool operator==(const TaskbarWindow&) const = default;
};

struct TaskbarApp {
    std::string appId;  // lower case, as TaskbarApps keys them
    bool pinned = false;
    bool separator = false;  // "SEPARATOR"
    std::vector<TaskbarWindow> windows;
    bool operator==(const TaskbarApp&) const = default;
};

// TaskbarApps.apps: pinned apps (dock.pinnedApps) in order, a separator
// when there are any, then the classes of open windows in window order,
// windows whose class matches one of `ignoredRegexes` (case-insensitive)
// left out. `activeAddress`: the focused window.
std::vector<TaskbarApp> taskbarApps(const std::vector<std::string>& pinned, const std::vector<std::string>& ignoredRegexes,
                                    const std::vector<HyprWindow>& windows, const std::string& activeAddress);

struct DockConfig {
    double height = 60;
    double hoverRegionHeight = 2;
    bool hoverToReveal = true;
    bool monochromeIcons = true;
    static DockConfig read(const SettingsStore& config);
    bool operator==(const DockConfig&) const = default;
};

class DockView : public PanelView {
public:
    struct Env {
        const Theme& theme;
        const TextMeasurer& measurer;
        const Translation& tr;
        IconCache::Loader loadIcon;  // by app id (AppSearch.guessIcon done by the loader)
        std::function<void(const std::string& address)> focusWindow;
        std::function<void(const std::string& address)> closeWindow;
        std::function<void(const std::string& appId)> launch;     // desktopEntry.execute()
        std::function<void(const std::string& appId)> togglePin;  // TaskbarApps.togglePin
        std::function<void()> toggleOverview;
        std::function<void(bool)> setPinned;  // root.pinned
    };

    DockView(Env env, DockConfig config, bool pinned, int scale);
    ~DockView() override;

    void setApps(std::vector<TaskbarApp> apps);
    void setConfig(const DockConfig& config);
    void setPinned(bool pinned);
    // !ToplevelManager.activeToplevel?.activated: nothing focused (an empty
    // workspace), which reveals the dock.
    void setNothingFocused(bool nothing);
    void setScale(int scale) { scale_ = scale; }
    void setScreenWidth(double width) { screenWidth_ = width; }

    // The next preview to capture, if any (empty address: none).
    PreviewRequest wantedPreview() const override;
    // Takes ownership (nullptr: the capture failed).
    void setPreview(const std::string& address, cairo_surface_t* surface) override;

    PanelLayer layer() const override;
    void setSize(double width, double height) override;
    void draw(cairo_t* cr, Clock::time_point now) override;
    int timeoutMs(Clock::time_point now) const override;
    void pointerMotion(double x, double y) override;
    void pointerLeave() override;
    void press(double x, double y, uint32_t button) override;
    void release(double x, double y, uint32_t button) override;

    // Tests.
    bool revealed() const;
    bool previewShown() const { return previewShown_; }
    double dockWidth() const;
    Rect pinButton(Clock::time_point now) const;
    Rect appButton(size_t index, Clock::time_point now) const;
    Rect overviewButton(Clock::time_point now) const;
    const std::vector<TaskbarApp>& apps() const { return apps_; }
    void tick(Clock::time_point now);

private:
    struct Layout {
        double bandTop = 0;  // the dock's 75 px band in the surface
        double offset = 0;   // the reveal slide
        Rect visual;         // dockVisualBackground
        Rect pin;
        std::vector<Rect> apps;  // the button areas (insets applied: the backgrounds)
        std::vector<double> separators;  // x of each 1 px separator
        Rect overview;
        Rect preview;  // popupBackground (empty when hidden)
        std::vector<Rect> previewButtons;
        std::vector<Rect> previewClose;
        std::vector<Rect> previewImages;
    };
    Layout layoutAt(Clock::time_point now) const;
    double bandHeight() const;
    double hiddenOffset() const;
    bool shouldReveal() const;
    void updateReveal(Clock::time_point now);
    void updatePreview(Clock::time_point now);
    int previewIndex() const;  // the app whose windows the popup shows
    Rect previewRect() const;  // the background, relative to the dock band's top-left in surface x
    void dropPreviews();

    Env env_;
    DockConfig config_;
    bool pinned_ = false;
    bool nothingFocused_ = false;
    int scale_ = 1;
    double screenWidth_ = 0;
    std::vector<TaskbarApp> apps_;
    std::vector<int> lastFocused_;  // per app: DockAppButton.lastFocused
    std::unique_ptr<IconCache> icons_;
    Effects fx_;
    Tween offset_;
    bool offsetPlaced_ = false;

    double width_ = 0;
    double height_ = 0;
    bool inside_ = false;
    double px_ = -1, py_ = -1;
    bool down_ = false;
    double downX_ = -1, downY_ = -1;
    uint32_t downButton_ = 0;

    // The previews popup (DockApps.previewPopup).
    int hoveredApp_ = -1;        // lastHoveredButton (stays after leaving)
    bool buttonHovered_ = false;
    bool popupHovered_ = false;
    bool previewShown_ = false;
    Clock::time_point previewDue_{};  // updateTimer (100 ms)
    bool previewTimer_ = false;
    double popupCenterX_ = 0;  // cachedCenterX, from the band's left
    std::map<std::string, cairo_surface_t*> previews_;
    std::map<std::string, bool> previewFailed_;
};

}  // namespace codenamemeep
