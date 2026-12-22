// OverviewWidget.qml and OverviewWindow.qml: the workspace grid under the
// search bar. Hyprland's monitors and clients (hyprctl j/monitors, j/clients)
// are parsed here; the window previews are captured by the daemon and handed
// in as small Cairo surfaces.
#pragma once

#include <cairo/cairo.h>

#include <array>
#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "rightbar/panelui.h"

namespace codenamemeep {

class SettingsStore;

struct OverviewMonitor {
    int id = 0;
    std::string name;
    double x = 0;
    double y = 0;
    double width = 0;   // the mode's pixels, as HyprlandMonitor.width
    double height = 0;
    double scale = 1;
    int transform = 0;
    std::array<double, 4> reserved{};  // left, top, right, bottom
    int activeWorkspace = 1;
};

struct OverviewClient {
    std::string address;  // "0x..."
    std::string windowClass;
    std::string title;
    int workspace = 0;
    int monitor = 0;
    double atX = 0;
    double atY = 0;
    double width = 0;
    double height = 0;
    bool floating = false;
    int fullscreen = 0;
    bool xwayland = false;
};

struct OverviewData {
    std::vector<OverviewMonitor> monitors;
    std::vector<OverviewClient> clients;  // HyprlandData.windowList order
};

bool parseOverviewMonitors(const std::string& json, OverviewData& out);
bool parseOverviewClients(const std::string& json, OverviewData& out);

// Config.options.overview
struct OverviewConfig {
    bool enable = true;
    double scale = 0.18;
    int rows = 2;
    int columns = 5;
    bool orderRightLeft = false;
    bool orderBottomUp = false;
    bool centerIcons = true;
    static OverviewConfig read(const SettingsStore& config);
};

class WorkspaceGrid {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr size_t kMaxWindows = 64;

    struct Env {
        std::function<void()> close;                      // GlobalStates.overviewOpen = false
        std::function<void(const std::string&)> dispatch;  // Hyprland.dispatch
        // Quickshell.iconPath(AppSearch.guessIcon(class)) at `px`; cached by the caller.
        std::function<cairo_surface_t*(const std::string& windowClass, int px)> icon;
        // The window's last captured frame, or nullptr.
        std::function<cairo_surface_t*(const std::string& address)> preview;
    };

    struct Placed {
        const OverviewClient* client = nullptr;
        Rect rect;  // in the grid's window space (the workspaces' top-left)
        int z = 1;
        double opacity = 1;
        CornerRadii radii;
        int col = 0;
        int row = 0;
    };

    WorkspaceGrid(PanelUi& ui, OverviewConfig config, Env env);

    // `monitorName`: the screen the overview is on.
    void setData(OverviewData data, const std::string& monitorName);
    const OverviewData& data() const { return data_; }

    // The root Item's implicit size (the background plus elevation margins).
    double width() const;
    double height() const;
    double workspaceWidth() const { return wsW_; }
    double workspaceHeight() const { return wsH_; }

    // The windows shown, at their target places (for the previews).
    std::vector<Placed> placed() const;
    // The workspace the overview shows as active, and its group.
    int activeWorkspace() const;
    int group() const;
    int workspaceAt(int row, int col) const;  // getWsInCell, with the group

    void draw(double x, double y, Clock::time_point now);
    // Pointer input inside the grid (root coordinates); true when handled.
    bool press(double x, double y, uint32_t button);
    bool release(double x, double y, uint32_t button);
    void motion(double x, double y);
    void leave();
    bool animating() const { return dragging_ || ui_.animating(); }
    bool dragging() const { return dragging_; }

private:
    int wsRow(int ws) const;
    int wsColumn(int ws) const;
    Rect workspaceRect(int row, int col) const;
    std::optional<size_t> windowAt(double x, double y) const;  // index into placed()
    int workspaceUnder(double x, double y) const;              // -1: none
    CornerRadii cornerRadii(int row, int col) const;

    PanelUi& ui_;
    OverviewConfig config_;
    Env env_;
    OverviewData data_;
    OverviewMonitor monitor_;
    double wsW_ = 0;
    double wsH_ = 0;
    double rootX_ = 0;  // where draw() put the root
    double rootY_ = 0;

    // Pointer state, in window-space coordinates.
    double px_ = -1;
    double py_ = -1;
    bool inside_ = false;
    std::string hovered_;    // address
    std::string pressed_;    // address, left or middle button down
    uint32_t pressButton_ = 0;
    bool dragging_ = false;  // moved past the drag threshold
    double pressX_ = 0;
    double pressY_ = 0;
    double dragDX_ = 0;
    double dragDY_ = 0;
    int dragFrom_ = -1;
    int dragTarget_ = -1;
    bool workspacePressed_ = false;
};

}  // namespace codenamemeep
