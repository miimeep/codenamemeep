#include "selector/selector.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <random>
#include <system_error>

#include <linux/input-event-codes.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "ui/paint.h"

namespace codenamemeep {

namespace fs = std::filesystem;

namespace {

enum : FxKey {
    kBlockId = 0x5700,
    kQuick = 0x5710,      // + index
    kUp = 0x5730,
    kEdit,
    kPicker,
    kRandom,
    kDark,
    kClose,
    kField,
    kGridScroll = 0x5740,  // and + 1 for its bar
    kCrumb = 0x5750,       // + index
    kCell = 0x10000,       // + index
};

Rect inset(const Rect& r, double by) {
    return {r.x + by, r.y + by, r.w - 2 * by, r.h - 2 * by};
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool isPicture(const std::string& name) {
    const std::string n = lower(name);
    for (const char* extension : {".jpg", ".jpeg", ".png", ".webp", ".avif", ".bmp", ".svg"}) {
        if (n.ends_with(extension)) return true;
    }
    return false;
}

std::string percentDecoded(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            out += static_cast<char>(std::stoi(s.substr(i + 1, 2), nullptr, 16));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

}  // namespace

std::vector<WallpaperEntry> listWallpapers(const fs::path& folder, const std::string& query) {
    std::vector<std::string> words;
    for (size_t at = 0; at < query.size();) {
        const size_t end = std::min(query.find(' ', at), query.size());
        if (end > at) words.push_back(lower(query.substr(at, end - at)));
        at = end + 1;
    }
    std::vector<std::pair<fs::file_time_type, WallpaperEntry>> found;
    std::error_code ec;
    for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
         it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (name.empty() || name[0] == '.') continue;
        std::error_code own;
        const bool directory = it->is_directory(own);
        if (!directory) {
            if (!it->is_regular_file(own) || !isPicture(name)) continue;
            const std::string stem = lower(it->path().stem().string());
            size_t from = 0;
            bool all = true;
            for (const std::string& word : words) {
                const size_t at = stem.find(word, from);
                all = all && at != std::string::npos;
                if (all) from = at + word.size();
            }
            if (!all) continue;
        }
        const fs::file_time_type time = it->last_write_time(own);
        found.push_back({own ? fs::file_time_type::min() : time, {it->path(), directory}});
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : a.second.path < b.second.path;
    });
    std::vector<WallpaperEntry> out;
    out.reserve(found.size());
    for (auto& [time, entry] : found) out.push_back(std::move(entry));
    return out;
}

WallpaperSelectorView::WallpaperSelectorView(const Theme& theme, const Translation& translation, Env env,
                                             fs::path folder)
    : ui_(theme, translation), env_(std::move(env)), folder_(std::move(folder)) {
    reload();
}

WallpaperSelectorView::~WallpaperSelectorView() {
    dropThumbnails();
}

void WallpaperSelectorView::dropThumbnails() {
    jobs_.clear();  // kills the helpers
    for (auto& [path, thumb] : thumbs_) {
        if (thumb.surface) cairo_surface_destroy(thumb.surface);
    }
    thumbs_.clear();
    wanted_.clear();
}

PanelLayer WallpaperSelectorView::layer() const {
    PanelLayer l;
    l.layer = PanelLayer::Layer::Overlay;
    l.anchor = 1u;  // top
    l.width = static_cast<int>(std::min(ui_.theme.sizes.wallpaperSelectorWidth, env_.maxWidth));
    l.height = static_cast<int>(std::min(ui_.theme.sizes.wallpaperSelectorHeight, env_.maxHeight - env_.marginTop));
    l.marginTop = env_.marginTop;
    l.exclusiveZone = -1;
    l.keyboard = PanelLayer::Keyboard::OnDemand;
    l.focusGrab = true;
    return l;
}

void WallpaperSelectorView::setSize(double width, double height) {
    width_ = width;
    height_ = height;
    needsDraw = true;
}

void WallpaperSelectorView::reload() {
    entries_ = listWallpapers(folder_, search_.text());
    current_ = 0;
    scroll_.target = 0;
    wanted_.clear();
    needsDraw = true;
}

void WallpaperSelectorView::show(const fs::path& folder) {
    folder_ = folder;
    editingAddress_ = false;
    search_.clear();
    reload();
    if (env_.folderChanged) env_.folderChanged(folder_);
}

void WallpaperSelectorView::setFolder(const fs::path& path) {
    std::string text = path.string();
    while (text.size() > 1 && text.back() == '/') text.pop_back();
    fs::path target = text.empty() ? fs::path("/") : fs::path(text);
    std::error_code ec;
    if (fs::is_regular_file(target, ec)) target = target.parent_path();
    if (!fs::is_directory(target, ec) || target == folder_) {
        editingAddress_ = false;
        needsDraw = true;
        return;
    }
    backStack_.push_back(folder_);
    forwardStack_.clear();
    show(target);
}

void WallpaperSelectorView::back() {
    if (backStack_.empty()) return;
    forwardStack_.push_back(folder_);
    const fs::path to = backStack_.back();
    backStack_.pop_back();
    show(to);
}

void WallpaperSelectorView::forward() {
    if (forwardStack_.empty()) return;
    backStack_.push_back(folder_);
    const fs::path to = forwardStack_.back();
    forwardStack_.pop_back();
    show(to);
}

void WallpaperSelectorView::up() {
    if (folder_.has_relative_path()) setFolder(folder_.parent_path());
}

void WallpaperSelectorView::activate(size_t index) {
    if (index >= entries_.size()) return;
    const WallpaperEntry entry = entries_[index];  // setFolder replaces the list
    if (entry.directory) {
        setFolder(entry.path);
        return;
    }
    env_.apply(entry.path, env_.dark);
    env_.close();
}

void WallpaperSelectorView::random() {
    std::vector<size_t> pictures;
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (!entries_[i].directory) pictures.push_back(i);
    }
    if (pictures.empty()) return;
    std::random_device seed;
    activate(pictures[std::uniform_int_distribution<size_t>(0, pictures.size() - 1)(seed)]);
}

void WallpaperSelectorView::move(long delta) {
    if (entries_.empty()) return;
    current_ = static_cast<size_t>(std::clamp(static_cast<long>(current_) + delta, 0L,
                                              static_cast<long>(entries_.size()) - 1));
    reveal_ = true;
    needsDraw = true;
}

void WallpaperSelectorView::paste() {
    polledPaste_ = false;  // a new child has no slots yet
    paste_ = std::make_unique<ChildProcess>();
    if (!paste_->start({"wl-paste", "--no-newline"}, true)) paste_.reset();
}

bool WallpaperSelectorView::key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) {
    needsDraw = true;
    const bool enter = keysym == XKB_KEY_Return || keysym == XKB_KEY_KP_Enter;
    const bool text = !mods.ctrl && !mods.alt && !mods.super && !utf8.empty() &&
                      static_cast<unsigned char>(utf8[0]) >= 0x20 && utf8[0] != 0x7f;
    if (editingAddress_) {
        if (keysym == XKB_KEY_Escape) editingAddress_ = false;
        else if (enter) setFolder(address_.text());
        else if (keysym == XKB_KEY_BackSpace) mods.ctrl ? address_.deleteWordBackward() : address_.backspace();
        else if (keysym == XKB_KEY_Delete) address_.deleteForward();
        else if (keysym == XKB_KEY_Left) address_.moveLeft();
        else if (keysym == XKB_KEY_Right) address_.moveRight();
        else if (keysym == XKB_KEY_Home) address_.moveHome();
        else if (keysym == XKB_KEY_End) address_.moveEnd();
        else if (text) address_.insert(utf8);
        return true;
    }
    if (keysym == XKB_KEY_Escape) {
        env_.close();
    } else if (mods.ctrl && (keysym == XKB_KEY_v || keysym == XKB_KEY_V)) {
        paste();
    } else if (mods.ctrl && (keysym == XKB_KEY_l || keysym == XKB_KEY_L)) {
        address_.setText(folder_.string());
        address_.setCursor(address_.text().size());
        editingAddress_ = true;
    } else if (mods.alt && keysym == XKB_KEY_Up) {
        up();
    } else if (mods.alt && keysym == XKB_KEY_Left) {
        back();
    } else if (mods.alt && keysym == XKB_KEY_Right) {
        forward();
    } else if (keysym == XKB_KEY_Left) {
        move(-1);
    } else if (keysym == XKB_KEY_Right) {
        move(1);
    } else if (keysym == XKB_KEY_Up) {
        move(-kColumns);
    } else if (keysym == XKB_KEY_Down) {
        move(kColumns);
    } else if (enter) {
        activate(current_);
    } else if (keysym == XKB_KEY_BackSpace) {
        if (mods.ctrl ? search_.deleteWordBackward() : search_.backspace()) reload();
    } else if (text && !(utf8 == "/" && search_.empty())) {  // "/" only starts a search
        search_.setCursor(search_.text().size());
        search_.insert(utf8);
        reload();
    }
    return true;
}

void WallpaperSelectorView::pointerMotion(double x, double y) {
    ui_.motion(x, y);
    const FxKey id = ui_.at(x, y);
    if (id >= kCell && id - kCell < entries_.size()) current_ = id - kCell;
    needsDraw = true;
}

void WallpaperSelectorView::pointerLeave() {
    ui_.leave();
    needsDraw = true;
}

void WallpaperSelectorView::press(double x, double y, uint32_t button) {
    if (button == BTN_SIDE || button == BTN_BACK) back();
    else if (button == BTN_EXTRA || button == BTN_FORWARD) forward();
    else ui_.press(x, y, button);
    needsDraw = true;
}

void WallpaperSelectorView::release(double x, double y, uint32_t button) {
    ui_.release(x, y, button);
    needsDraw = true;
}

void WallpaperSelectorView::scroll(double, double dy, double steps) {
    ui_.wheel(steps != 0 ? steps : dy, steps != 0);
    needsDraw = true;
}

int WallpaperSelectorView::timeoutMs(Clock::time_point now) const {
    return ui_.animating() ? 0 : ui_.timeoutMs(now);
}

void WallpaperSelectorView::iconButton(FxKey id, const Rect& r, const char* icon, const std::string& tooltip,
                                       std::function<void()> click, std::function<void()> alt) {
    const Theme& theme = ui_.theme;
    Zone zone;
    zone.id = id;
    zone.rect = r;
    zone.click = std::move(click);
    zone.alt = std::move(alt);
    zone.tooltip = tooltip;
    ui_.button(std::move(zone), {withAlpha(theme.color("colLayer2"), 0), theme.color("colLayer2Hover"),
                                 theme.color("colLayer2Active"), r.h / 2, true});
    drawSymbol(ui_.cr, icon, theme, theme.pixelSize.larger, r, theme.color("colOnLayer2"));
}

void WallpaperSelectorView::drawQuickDirs(const Rect& r) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    fillRounded(cr, r, theme.rounding.normal, theme.color("colLayer1"));
    ui_.text(ui_.tr("Pick a wallpaper"), theme.pixelSize.normal, {r.x + 12, r.y + 10, r.w - 20, 24},
             theme.color("colOnLayer1"));
    double y = r.y + 46;
    for (size_t i = 0; i < env_.quickDirs.size() && y + 38 <= r.bottom(); ++i) {
        const QuickDir& dir = env_.quickDirs[i];
        const Rect row{r.x + 4, y, r.w - 8, 38};
        y += 38;
        if (dir.icon.empty()) {
            ui_.text(dir.name, theme.pixelSize.small, {row.x + 10, row.y, row.w - 20, row.h}, theme.color("colSubtext"));
            continue;
        }
        const bool on = dir.path == folder_;
        Zone zone;
        zone.id = kQuick + i;
        zone.rect = row;
        zone.click = [this, path = dir.path] { setFolder(path); };
        ui_.button(std::move(zone),
                   {on ? theme.color("colSecondaryContainer") : withAlpha(theme.color("colLayer1"), 0),
                    theme.color(on ? "colSecondaryContainerHover" : "colLayer1Hover"),
                    theme.color(on ? "colSecondaryContainerActive" : "colLayer1Active"), row.h / 2, true});
        const Color color = theme.color(on ? "colOnSecondaryContainer" : "colOnLayer1");
        drawSymbol(cr, dir.icon, theme, theme.pixelSize.larger, {row.x + 8, row.y, 24, row.h}, color, 0, on ? 1 : 0);
        ui_.text(dir.name, theme.pixelSize.small, {row.x + 38, row.y, row.w - 44, row.h}, color);
    }
}

void WallpaperSelectorView::drawAddressBar(const Rect& r) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    fillRounded(cr, r, theme.rounding.normal, theme.color("colLayer1"));
    const Color color = theme.color("colOnLayer1");
    const double size = theme.pixelSize.small;
    iconButton(kUp, {r.x + 4, r.y + 4, r.h - 8, r.h - 8}, "arrow_upward", "", [this] { up(); });
    iconButton(kEdit, {r.right() - r.h + 4, r.y + 4, r.h - 8, r.h - 8}, editingAddress_ ? "check" : "edit", "", [this] {
        if (editingAddress_) {
            setFolder(address_.text());
            return;
        }
        address_.setText(folder_.string());
        address_.setCursor(address_.text().size());
        editingAddress_ = true;
    });
    const Rect area{r.x + r.h, r.y, r.w - 2 * r.h, r.h};
    ui_.pushClip(area);
    if (editingAddress_) {
        // The end stays in view; the cursor is a line after its text.
        const double before = ui_.textWidth(address_.text().substr(0, address_.cursor()), size);
        const double shift = std::max(0.0, before - (area.w - 8));
        ui_.text(address_.text(), size, {area.x + 4 - shift, area.y, area.w + shift, area.h}, color, HAlign::Left, false);
        fillRounded(cr, {area.x + 4 - shift + before, area.y + 10, 1.5, area.h - 20}, 0, theme.color("colPrimary"));
    } else {
        std::vector<std::pair<std::string, fs::path>> crumbs{{"/", "/"}};
        fs::path so = "/";
        for (const fs::path& part : folder_.relative_path()) {
            so /= part;
            crumbs.push_back({part.string(), so});
        }
        std::vector<double> widths;
        double total = 0;
        for (const auto& crumb : crumbs) {
            widths.push_back(std::ceil(ui_.textWidth(crumb.first, size)) + 20);
            total += widths.back() + 2;
        }
        double x = area.x - std::max(0.0, total - area.w);
        for (size_t i = 0; i < crumbs.size(); ++i) {
            const Rect b{x, r.y + 6, widths[i], r.h - 12};
            x += widths[i] + 2;
            const bool last = i + 1 == crumbs.size();
            Zone zone;
            zone.id = kCrumb + i;
            zone.rect = b;
            zone.click = [this, path = crumbs[i].second] { setFolder(path); };
            ui_.button(std::move(zone),
                       {last ? theme.color("colSecondaryContainer") : withAlpha(theme.color("colLayer1"), 0),
                        theme.color(last ? "colSecondaryContainerHover" : "colLayer1Hover"),
                        theme.color(last ? "colSecondaryContainerActive" : "colLayer1Active"), b.h / 2, true});
            ui_.text(crumbs[i].first, size, b, last ? theme.color("colOnSecondaryContainer") : color, HAlign::Center);
        }
    }
    ui_.popClip();
}

void WallpaperSelectorView::drawCell(size_t index, const Rect& cell, const Rect& grid) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    const WallpaperEntry& entry = entries_[index];
    const Rect card = inset(cell, theme.sizes.wallpaperSelectorItemMargins);
    const FxKey id = kCell + index;
    const bool picked = index == current_;
    const bool chosen = entry.path == env_.current;
    Color back = picked   ? theme.color("colPrimary")
                 : chosen ? theme.color("colSecondaryContainer")
                          : withAlpha(theme.color("colPrimaryContainer"), 0);
    back = ui_.fx.color(id, back, theme.animation.elementMoveFast);
    fillRounded(cr, card, theme.rounding.normal, back);
    const Color color = theme.color(picked ? "colOnPrimary" : chosen ? "colOnSecondaryContainer" : "colOnLayer0");

    const Rect inner = inset(card, theme.sizes.wallpaperSelectorItemPadding);
    const double nameH = 18;
    const Rect image{inner.x, inner.y, inner.w, inner.h - nameH - 4};
    if (entry.directory) {
        drawSymbol(cr, "folder", theme, std::floor(image.h * 0.6), image, color, 0, 1);
    } else {
        const int w = static_cast<int>(std::lround(image.w * env_.scale));
        const int h = static_cast<int>(std::lround(image.h * env_.scale));
        if (w != thumbW_ || h != thumbH_) {
            dropThumbnails();
            thumbW_ = w;
            thumbH_ = h;
        }
        const std::string path = entry.path.string();
        const auto it = thumbs_.find(path);
        if (it == thumbs_.end()) {
            wanted_.push_back(path);
            fillRounded(cr, image, theme.rounding.small, withAlpha(theme.color("colLayer2"), 0.6));
        } else {
            it->second.used = frame_;
            if (it->second.surface) {
                cairo_save(cr);
                cairo_new_path(cr);
                roundedRect(cr, image, theme.rounding.small);
                cairo_clip(cr);
                cairo_translate(cr, image.x, image.y);
                cairo_scale(cr, image.w / w, image.h / h);
                cairo_set_source_surface(cr, it->second.surface, 0, 0);
                cairo_paint(cr);
                cairo_restore(cr);
            } else {
                drawSymbol(cr, "broken_image", theme, std::floor(image.h * 0.4), image, color);
            }
        }
    }
    ui_.text(entry.path.filename().string(), theme.pixelSize.smaller,
             {inner.x + 10, inner.bottom() - nameH, inner.w - 20, nameH}, color, HAlign::Center);
    Zone zone;
    zone.id = id;
    zone.rect = card;  // cut to the grid by the clip
    zone.click = [this, index] { activate(index); };
    zone.wheel = [this, grid](double steps, bool detents) {  // the list under the cell
        const double range = std::max(0.0, gridRows() * cellH_ + 60 - grid.h);
        scroll_.target = std::clamp(scroll_.target + (detents ? steps * 100 : steps), 0.0, range);
    };
    ui_.add(std::move(zone));
}

double WallpaperSelectorView::gridRows() const {
    return std::ceil(static_cast<double>(entries_.size()) / kColumns);
}

void WallpaperSelectorView::drawGrid(const Rect& r) {
    const Theme& theme = ui_.theme;
    gridRect_ = r;
    const double cellW = r.w / kColumns;
    cellH_ = std::floor(cellW * 3 / 4);
    wanted_.clear();
    if (entries_.empty()) {
        ui_.text(ui_.tr(search_.empty() ? "No pictures here" : "Nothing matches"), theme.pixelSize.normal, r,
                 theme.color("colSubtext"), HAlign::Center);
        return;
    }
    const double content = gridRows() * cellH_ + 60;  // room under the toolbar
    if (reveal_) {
        reveal_ = false;
        const double top = static_cast<double>(current_ / kColumns) * cellH_;
        scroll_.target = std::clamp(scroll_.target, std::max(0.0, top + cellH_ - r.h), top);
    }
    const double offset = ui_.scroll(kGridScroll, scroll_, r, content);
    ui_.pushClip(r, theme.rounding.normal);
    for (size_t i = 0; i < entries_.size(); ++i) {
        const Rect cell{r.x + static_cast<double>(i % kColumns) * cellW,
                        r.y + static_cast<double>(i / kColumns) * cellH_ - offset, cellW, cellH_};
        if (cell.bottom() <= r.y) continue;
        if (cell.y >= r.bottom()) break;
        drawCell(i, cell, r);
    }
    ui_.popClip();
    ui_.scrollBar(kGridScroll, scroll_, r, content, offset);
}

void WallpaperSelectorView::drawToolbar(const Rect& grid) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    const double button = 40, field = 220, pad = 8;
    const Rect bar{grid.cx() - (4 * button + field + 4 * 4 + 2 * pad) / 2, grid.bottom() - button - 2 * pad - 8,
                   4 * button + field + 4 * 4 + 2 * pad, button + 2 * pad};
    drawShadow(cr, bar, bar.h / 2, theme.color("colShadow"), 10);
    fillRounded(cr, bar, bar.h / 2, theme.color("colLayer2"));
    ui_.block(kBlockId + 1, bar);
    double x = bar.x + pad;
    const auto next = [&](double width) {
        const Rect rect{x, bar.y + pad, width, button};
        x += width + 4;
        return rect;
    };
    iconButton(
        kPicker, next(button), "open_in_new",
        ui_.tr("Use the system file picker instead\nRight-click to make this the default behavior"),
        [this] {
            env_.systemPicker(env_.dark, false);
            env_.close();
        },
        [this] {
            env_.systemPicker(env_.dark, true);
            env_.close();
        });
    iconButton(kRandom, next(button), "ifl", ui_.tr("Pick random from this folder"), [this] { random(); });
    iconButton(kDark, next(button), env_.dark ? "dark_mode" : "light_mode",
               ui_.tr("Click to toggle light/dark mode\n(applied when wallpaper is chosen)"),
               [this] { env_.dark = !env_.dark; });
    const Rect input = next(field);
    fillRounded(cr, input, input.h / 2, theme.color("colLayer1"));
    const Rect text{input.x + 14, input.y, input.w - 28, input.h};
    const double size = theme.pixelSize.small;
    if (search_.empty()) {
        ui_.text(ui_.tr("Search wallpapers"), size, text, theme.color("colSubtext"));
    } else {
        ui_.pushClip(text);
        const double width = ui_.textWidth(search_.text(), size);
        const double shift = std::max(0.0, width - (text.w - 4));
        ui_.text(search_.text(), size, {text.x - shift, text.y, text.w + shift, text.h}, theme.color("colOnLayer1"),
                 HAlign::Left, false);
        fillRounded(cr, {text.x - shift + width + 1, text.y + 11, 1.5, text.h - 22}, 0, theme.color("colPrimary"));
        ui_.popClip();
    }
    iconButton(kClose, next(button), "close", ui_.tr("Cancel wallpaper selection"), [this] { env_.close(); });
}

void WallpaperSelectorView::draw(cairo_t* cr, Clock::time_point now) {
    const Theme& theme = ui_.theme;
    ++frame_;
    ui_.begin(cr, {0, 0, width_, height_}, now);
    const Rect card = inset({0, 0, width_, height_}, theme.sizes.elevationMargin);
    const double radius = theme.rounding.screenRounding - theme.sizes.hyprlandGapsOut + 1;
    drawShadow(cr, card, radius, theme.color("colShadow"), theme.sizes.elevationMargin);
    fillRounded(cr, card, radius, theme.color("colLayer0"));
    strokeRoundedBorder(cr, card, radius, theme.color("colLayer0Border"));
    const Rect side{card.x + 4, card.y + 4, 160, card.h - 8};
    drawQuickDirs(side);
    const Rect bar{side.right() + 4, card.y + 4, card.right() - side.right() - 8, 44};
    drawAddressBar(bar);
    const Rect grid{bar.x, bar.bottom() + 4, bar.w, card.bottom() - bar.bottom() - 8};
    drawGrid(grid);
    drawToolbar(grid);
    ui_.end();
    startThumbnails();
    if (ui_.dirty) needsDraw = true;
}

void WallpaperSelectorView::startThumbnails() {
    for (const std::string& path : wanted_) {
        if (jobs_.size() >= kDecoders) return;
        if (thumbs_.contains(path) ||
            std::any_of(jobs_.begin(), jobs_.end(), [&](const Job& j) { return j.path == path; })) {
            continue;
        }
        Job job{path, thumbW_, thumbH_, std::make_unique<WallpaperDecoder>()};
        if (job.decoder->start(path, thumbW_, thumbH_, 1.0)) jobs_.push_back(std::move(job));
        else thumbs_[path] = {nullptr, frame_};
    }
}

void WallpaperSelectorView::appendPollFds(std::vector<pollfd>& fds) const {
    polled_ = jobs_.size();
    for (const Job& job : jobs_) job.decoder->appendPollFds(fds);
    polledPaste_ = paste_ != nullptr;
    if (paste_) paste_->appendPollFds(fds);
}

void WallpaperSelectorView::dispatch(const std::vector<pollfd>& fds, size_t index, Clock::time_point) {
    // Jobs started or dropped since appendPollFds have no slots: none are
    // added after the first polled_, and dropThumbnails() clears them all.
    std::vector<Job> running;
    const size_t polled = std::min(polled_, jobs_.size());
    for (size_t i = 0; i < jobs_.size(); ++i) {
        Job& job = jobs_[i];
        if (i >= polled || !job.decoder->dispatch(fds, index)) {
            running.push_back(std::move(job));
            continue;
        }
        cairo_surface_t* surface = nullptr;
        const int memory = job.decoder->takeMemory();
        if (memory >= 0) {
            const size_t bytes = static_cast<size_t>(job.width) * job.height * 4;
            void* pixels = mmap(nullptr, bytes, PROT_READ, MAP_PRIVATE, memory, 0);
            if (pixels != MAP_FAILED) {
                surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, job.width, job.height);
                if (cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS) {
                    cairo_surface_flush(surface);
                    for (int y = 0; y < job.height; ++y) {
                        std::memcpy(cairo_image_surface_get_data(surface) + y * cairo_image_surface_get_stride(surface),
                                    static_cast<const uint8_t*>(pixels) + static_cast<size_t>(y) * job.width * 4,
                                    static_cast<size_t>(job.width) * 4);
                    }
                    cairo_surface_mark_dirty(surface);
                }
                munmap(pixels, bytes);
            }
            close(memory);
        }
        thumbs_[job.path] = {surface, frame_};
        needsDraw = true;
    }
    jobs_ = std::move(running);
    // What has not been on screen longest goes first.
    while (thumbs_.size() > kMaxThumbnails) {
        const auto oldest = std::min_element(thumbs_.begin(), thumbs_.end(),
                                             [](const auto& a, const auto& b) { return a.second.used < b.second.used; });
        if (oldest->second.surface) cairo_surface_destroy(oldest->second.surface);
        thumbs_.erase(oldest);
    }
    startThumbnails();
    if (polledPaste_ && paste_ && paste_->dispatch(fds, index)) {
        const std::string text = paste_->takeOutput();
        paste_.reset();
        // "Paste to go to": a path or a file:// URL; other text is searched for.
        std::string path = text.substr(0, text.find('\n'));
        if (!path.empty() && path.back() == '\r') path.pop_back();
        if (path.starts_with("file://")) path = percentDecoded(path.substr(7));
        std::error_code ec;
        if (path.starts_with("/") && fs::exists(path, ec)) {
            setFolder(path);
        } else if (!path.empty()) {
            search_.insert(path);
            reload();
        }
        needsDraw = true;
    }
}

}  // namespace codenamemeep
