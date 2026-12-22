// Overview.qml's PanelWindow content: the Column with the SearchWidget and,
// while nothing is searched, the OverviewWidget. One PanelUi; the window owns
// this only while the overview is open.
#pragma once

#include <cairo/cairo.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <poll.h>

#include "bar/process.h"
#include "overview/searchview.h"
#include "overview/workspaces.h"
#include "rightbar/panelui.h"

namespace codenamemeep {

class OverviewView {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr size_t kMaxIcons = 96;
    static constexpr size_t kMaxFaviconJobs = 4;

    struct Env {
        std::function<void()> close;
        std::function<void()> regionSearch;
        std::function<bool()> songRecRunning;
        std::function<void()> toggleSongRec;
        std::function<void()> requestPaste;
        // Quickshell.iconPath: the icon's file (the theme's image-missing when
        // `fallback`), loaded and scaled by the view.
        std::function<std::optional<std::filesystem::path>(const std::string& name, int px, bool fallback)> iconFile;
        std::function<cairo_surface_t*(const std::filesystem::path& file, int px)> loadIcon;
        std::filesystem::path faviconDir;  // Directories.favicons
        std::string userAgent;             // networking.userAgent
        // The workspace grid (nothing when overview.enable is off).
        OverviewConfig grid;
        std::function<void(const std::string&)> dispatch;            // Hyprland.dispatch
        std::function<std::string(const std::string&)> guessIcon;    // AppSearch.guessIcon
        std::function<cairo_surface_t*(const std::string&)> preview;  // a window's captured frame
    };

    OverviewView(const Theme& theme, const Translation& translation, Env env, std::unique_ptr<LauncherSearch> search);
    ~OverviewView();
    OverviewView(const OverviewView&) = delete;
    OverviewView& operator=(const OverviewView&) = delete;

    void setScale(int scale);
    void opened(bool cancelSearch, Clock::time_point now);
    void setSearchingText(const std::string& text, Clock::time_point now);
    SearchView& search() { return *search_; }

    // The layer surface's size: big enough for the column at its largest in
    // the current mode (the grid, or the search results), so nothing resizes
    // while the bar and list animate; it changes when the grid comes or goes.
    double surfaceWidth() const;
    double surfaceHeight() const;
    bool gridShown() const { return grid_ && search_->searchingText().empty(); }
    WorkspaceGrid* grid() { return grid_.get(); }
    void setWorkspaces(OverviewData data, const std::string& monitorName);
    // The Column (the window's mask) at `now`, in surface coordinates.
    Rect column(double surfaceWidth, Clock::time_point now) const;

    void draw(cairo_t* cr, double width, double height, Clock::time_point now);
    bool needsDraw(Clock::time_point now) const;
    void motion(double x, double y);
    void leave();
    void press(double x, double y, uint32_t button);
    void release(double x, double y, uint32_t button);
    void wheel(double steps, bool detents) { ui_.wheel(steps, detents); }
    // false for what the overview's own Keys handler does (Escape: close).
    bool key(uint32_t keysym, const std::string& text, KeyModifiers mods, Clock::time_point now);
    void paste(const std::string& text, Clock::time_point now) { search_->paste(text, now); }
    void setKeyboardFocus(bool focused);

    void tick(Clock::time_point now);
    int timeoutMs(Clock::time_point now) const;
    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t& index, Clock::time_point now);

    size_t cachedIcons() const { return icons_.size(); }  // tests

private:
    static cairo_surface_t* fitted(cairo_surface_t* surface, int px);
    cairo_surface_t* icon(const std::string& name, int px, bool fallback);
    cairo_surface_t* favicon(const std::string& domain, int px);

    PanelUi ui_;
    Env env_;
    std::unique_ptr<SearchView> search_;
    std::unique_ptr<WorkspaceGrid> grid_;
    bool gridPressed_ = false;
    int scale_ = 1;
    bool focused_ = true;
    std::map<std::string, cairo_surface_t*> icons_;  // name@px; nullptr: none
    struct FaviconJob {
        std::string domain;
        std::unique_ptr<ChildProcess> proc;
    };
    std::vector<FaviconJob> faviconJobs_;
    std::set<std::string> faviconsTried_;
    mutable size_t polledJobs_ = 0;
};

}  // namespace codenamemeep
