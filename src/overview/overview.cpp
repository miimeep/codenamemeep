#include "overview/overview.h"

#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "sidebar/converter.h"

namespace codenamemeep {

OverviewView::OverviewView(const Theme& theme, const Translation& translation, Env env,
                           std::unique_ptr<LauncherSearch> search)
    : ui_(theme, translation), env_(std::move(env)) {
    SearchView::Env s;
    s.close = env_.close;
    s.regionSearch = env_.regionSearch;
    s.songRecRunning = env_.songRecRunning;
    s.toggleSongRec = env_.toggleSongRec;
    s.requestPaste = env_.requestPaste;
    s.icon = [this](const std::string& name, int px, bool fallback) { return icon(name, px, fallback); };
    s.favicon = [this](const std::string& domain, int px) { return favicon(domain, px); };
    search_ = std::make_unique<SearchView>(ui_, std::move(s), std::move(search));
    if (env_.grid.enable) {
        WorkspaceGrid::Env g;
        g.close = env_.close;
        g.dispatch = env_.dispatch;
        g.preview = env_.preview;
        g.icon = [this](const std::string& windowClass, int px) {
            const std::string name = env_.guessIcon ? env_.guessIcon(windowClass) : windowClass;
            return icon(name, px, true);
        };
        grid_ = std::make_unique<WorkspaceGrid>(ui_, env_.grid, std::move(g));
    }
}

void OverviewView::setWorkspaces(OverviewData data, const std::string& monitorName) {
    if (grid_) grid_->setData(std::move(data), monitorName);
}

// The Column: SearchWidget, then (spacing -8) the OverviewWidget while
// nothing is searched; both centred on the widest.
namespace {
constexpr double kColumnSpacing = -8;
}

void OverviewView::motion(double x, double y) {
    if (grid_ && gridShown()) grid_->motion(x, y);
    ui_.motion(x, y);
}

void OverviewView::leave() {
    if (grid_) grid_->leave();
    ui_.leave();
}

void OverviewView::press(double x, double y, uint32_t button) {
    if (grid_ && gridShown() && grid_->press(x, y, button)) {
        gridPressed_ = true;
        return;
    }
    ui_.press(x, y, button);
}

void OverviewView::release(double x, double y, uint32_t button) {
    if (gridPressed_) {
        gridPressed_ = false;
        if (grid_) grid_->release(x, y, button);
        ui_.dirty = true;
        return;
    }
    ui_.release(x, y, button);
}

OverviewView::~OverviewView() {
    for (auto& [key, surface] : icons_) {
        if (surface) cairo_surface_destroy(surface);
    }
}

void OverviewView::setScale(int scale) {
    if (scale == scale_) return;
    scale_ = std::max(1, scale);
    for (auto& [key, surface] : icons_) {
        if (surface) cairo_surface_destroy(surface);
    }
    icons_.clear();
    ui_.dirty = true;
}

void OverviewView::opened(bool cancelSearch, Clock::time_point now) {
    search_->opened(cancelSearch, now);
    ui_.dirty = true;
}

void OverviewView::setSearchingText(const std::string& text, Clock::time_point now) {
    search_->setSearchingText(text, now);
    ui_.dirty = true;
}

// The surface keeps one size, room for both the grid and the search results,
// whichever is shown. Hyprland animates a layer surface's resize and scales
// the old buffer into the moving box meanwhile, so switching sizes when the
// first letter was typed squashed the grid before the results appeared.
// Only the drawing and the input region (column()) follow what is shown.
double OverviewView::surfaceWidth() const {
    // The search bar at its widest.
    const Theme& t = ui_.theme;
    double w = 10 + 39 + 6 + t.sizes.searchWidth + 6 + 40 + 6 + 40 + 4 + 4 + 2 * t.sizes.elevationMargin;
    if (grid_) w = std::max(w, grid_->width());
    return std::ceil(w);
}

double OverviewView::surfaceHeight() const {
    const Theme& t = ui_.theme;
    // SearchView::targetHeight() without and with the results list.
    const double bar = SearchView::kBarHeight + 4 * SearchView::kVerticalPadding + 2 * t.sizes.elevationMargin;
    double h = bar + 1 + SearchView::kListMax;
    if (grid_) h = std::max(h, bar + kColumnSpacing + grid_->height());
    return std::ceil(h);
}

Rect OverviewView::column(double surfaceWidth, Clock::time_point now) const {
    double w = search_->width(now);
    double h = search_->height(now);
    if (gridShown()) {
        w = std::max(w, grid_->width());
        h += kColumnSpacing + grid_->height();
    }
    return {static_cast<double>(qtCenterOffset(surfaceWidth, w)), 0, w, h};
}

void OverviewView::draw(cairo_t* cr, double width, double height, Clock::time_point now) {
    ui_.begin(cr, {0, 0, width, height}, now);
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_restore(cr);
    const Rect col = column(width, now);
    const double searchW = search_->width(now);
    search_->draw(col.x + qtCenterOffset(col.w, searchW), col.y, now);
    // The Column's later child is on top (their margins overlap by 8 px).
    if (gridShown()) {
        grid_->draw(col.x + qtCenterOffset(col.w, grid_->width()), col.y + search_->height(now) + kColumnSpacing, now);
    }
    ui_.end();
}

bool OverviewView::needsDraw(Clock::time_point now) const {
    return ui_.dirty || ui_.animating() || search_->animating(now) || search_->cursorChanged(now) ||
           (grid_ && grid_->animating());
}

bool OverviewView::key(uint32_t keysym, const std::string& text, KeyModifiers mods, Clock::time_point now) {
    if (keysym == XKB_KEY_Escape) return false;  // GlobalStates.overviewOpen = false
    return search_->key(keysym, text, mods, now);
}

void OverviewView::setKeyboardFocus(bool focused) {
    focused_ = focused;
    ui_.active = focused;
    search_->setFocused(focused);
    ui_.dirty = true;
}

void OverviewView::tick(Clock::time_point now) {
    ui_.tick(now);
    search_->tick(now);
}

int OverviewView::timeoutMs(Clock::time_point now) const {
    int t = ui_.timeoutMs(now);
    const int s = search_->timeoutMs(now);
    if (s >= 0 && (t < 0 || s < t)) t = s;
    return t;
}

void OverviewView::appendPollFds(std::vector<pollfd>& fds) const {
    search_->search().appendPollFds(fds);
    polledJobs_ = faviconJobs_.size();
    for (const FaviconJob& job : faviconJobs_) job.proc->appendPollFds(fds);
}

void OverviewView::dispatch(const std::vector<pollfd>& fds, size_t& index, Clock::time_point now) {
    const unsigned thumbnails = search_->search().thumbnailGeneration();
    search_->search().dispatch(fds, index, now);
    if (search_->search().thumbnailGeneration() != thumbnails) ui_.dirty = true;
    const size_t polled = std::exchange(polledJobs_, 0);
    for (size_t i = 0, slot = 0; slot < polled && i < faviconJobs_.size(); ++slot) {
        if (faviconJobs_[i].proc->dispatch(fds, index)) {
            faviconJobs_.erase(faviconJobs_.begin() + static_cast<long>(i));
            ui_.dirty = true;  // the picture is there now
        } else {
            ++i;
        }
    }
}

// Pixmaps can be 1024 px PNGs: only the size drawn is kept.
cairo_surface_t* OverviewView::fitted(cairo_surface_t* surface, int px) {
    if (!surface) return nullptr;
    const int w = cairo_image_surface_get_width(surface);
    const int h = cairo_image_surface_get_height(surface);
    if (w <= px && h <= px) return surface;
    const double k = static_cast<double>(px) / std::max(w, h);
    const int tw = std::max(1, static_cast<int>(std::lround(w * k)));
    const int th = std::max(1, static_cast<int>(std::lround(h * k)));
    cairo_surface_t* small = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, tw, th);
    cairo_t* cr = cairo_create(small);
    cairo_scale(cr, k, k);
    cairo_set_source_surface(cr, surface, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    return small;
}

cairo_surface_t* OverviewView::icon(const std::string& name, int px, bool fallback) {
    const std::string key = name + "@" + std::to_string(px) + (fallback ? "+" : "");
    if (auto it = icons_.find(key); it != icons_.end()) return it->second;
    if (icons_.size() >= kMaxIcons) {
        // Bounded: a long scroll through the apps starts over.
        for (auto& [k, surface] : icons_) {
            if (surface) cairo_surface_destroy(surface);
        }
        icons_.clear();
    }
    cairo_surface_t* surface = nullptr;
    if (env_.iconFile && env_.loadIcon) {
        if (auto file = env_.iconFile(name, px, fallback)) surface = fitted(env_.loadIcon(*file, px), px);
    }
    icons_.emplace(key, surface);
    return surface;
}

cairo_surface_t* OverviewView::favicon(const std::string& domain, int px) {
    if (domain.empty() || env_.faviconDir.empty()) return nullptr;
    // A host name, nothing that reaches outside the folder.
    for (char c : domain) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
                        c == '-' || c == ':' || c == '_';
        if (!ok) return nullptr;
    }
    if (domain.find("..") != std::string::npos) return nullptr;
    const std::filesystem::path file = env_.faviconDir / (domain + ".ico");
    const std::string key = "favicon:" + domain + "@" + std::to_string(px);
    if (auto it = icons_.find(key); it != icons_.end() && it->second) return it->second;
    std::error_code ec;
    if (std::filesystem::is_regular_file(file, ec)) {
        cairo_surface_t* surface = cairo_image_surface_create_from_png(file.c_str());
        if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
            cairo_surface_destroy(surface);
            surface = nullptr;
        }
        surface = fitted(surface, px);
        if (icons_.size() >= kMaxIcons) {
            for (auto& [k, s] : icons_) {
                if (s) cairo_surface_destroy(s);
            }
            icons_.clear();
        }
        icons_[key] = surface;
        return surface;
    }
    // Favicon.qml's download, once a session per domain.
    if (faviconJobs_.size() < kMaxFaviconJobs && faviconsTried_.size() < 256 && faviconsTried_.insert(domain).second) {
        std::filesystem::create_directories(env_.faviconDir, ec);
        auto proc = std::make_unique<ChildProcess>();
        const std::string url = "https://www.google.com/s2/favicons?domain=" + domain + "&sz=32";
        if (proc->start({"curl", "-s", "--proto", "=http,https", "--proto-redir", "=http,https", "--url", url, "-o", file.string(), "-L",
                         "-H", "User-Agent: " + env_.userAgent}, false)) {
            faviconJobs_.push_back({domain, std::move(proc)});
        }
    }
    return nullptr;
}

}  // namespace codenamemeep
