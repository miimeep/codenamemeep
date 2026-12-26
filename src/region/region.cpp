#include "region/region.h"

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cmath>
#include <set>

#include <nlohmann/json.hpp>

#include "foundation/store.h"
#include "overlay/floatingimage.h"
#include "overlay/util.h"
#include "sidebar/converter.h"
#include "ui/paint.h"

namespace codenamemeep {
namespace {

constexpr double kToolbarHeight = 56;  // Toolbar's background
constexpr double kToolbarPadding = 8;
constexpr double kTabHeight = 40;
constexpr double kTabPadding = 10;
constexpr double kTabSpacing = 4;
constexpr double kFab = 48;
constexpr double kRowSpacing = 6;
constexpr double kGuideHeight = 38;
constexpr double kGuideMargins = 8;
constexpr int kDescriptionMs = 1000;
constexpr size_t kMaxRegions = 256;

enum : unsigned {
    kFxTab = 0x80,
    kFxFab,
    kFxTabWheel,
    kFxGuideWidth,
    kFxGuideText,
    kFxTargetOpacity,
    kFxTargetFill,
};

const char* const kTabIcons[] = {"activity_zone", "gesture"};
const char* const kTabNames[] = {"Rect", "Circle"};

double num(const nlohmann::json& j, const char* key, double fallback = 0) {
    const auto it = j.find(key);
    return it != j.end() && it->is_number() ? it->get<double>() : fallback;
}

bool pair(const nlohmann::json& j, const char* key, double& a, double& b) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_array() || it->size() < 2 || !(*it)[0].is_number() || !(*it)[1].is_number()) {
        return false;
    }
    a = (*it)[0].get<double>();
    b = (*it)[1].get<double>();
    return true;
}

std::string str(const nlohmann::json& j, const char* key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

bool contains(const std::string& s, const char* part) {
    return s.find(part) != std::string::npos;
}

// Qt.lighter(c): HSV value x 1.5, the excess taken from the saturation.
Color lighter(const Color& c) {
    const double mx = std::max({c.r, c.g, c.b});
    const double mn = std::min({c.r, c.g, c.b});
    double h = 0;
    const double d = mx - mn;
    if (d > 0) {
        if (mx == c.r) h = std::fmod((c.g - c.b) / d, 6.0);
        else if (mx == c.g) h = (c.b - c.r) / d + 2;
        else h = (c.r - c.g) / d + 4;
        if (h < 0) h += 6;
    }
    double s = mx > 0 ? d / mx : 0;
    double v = mx * 1.5;
    if (v > 1) {
        s = std::max(0.0, s - (v - 1));
        v = 1;
    }
    const double cc = v * s;
    const double x = cc * (1 - std::fabs(std::fmod(h, 2.0) - 1));
    double r = 0, g = 0, b = 0;
    switch (static_cast<int>(h)) {
        case 0: r = cc, g = x; break;
        case 1: r = x, g = cc; break;
        case 2: g = cc, b = x; break;
        case 3: g = x, b = cc; break;
        case 4: r = x, b = cc; break;
        default: r = cc, b = x; break;
    }
    const double m = v - cc;
    return Color{r + m, g + m, b + m, c.a};
}

// A Rectangle's border (drawn inside) and fill.
void borderedRect(cairo_t* cr, const Rect& r, double radius, double border, const Color& stroke, const Color& fill) {
    if (fill.a > 0) fillRounded(cr, r, radius, fill);
    if (border <= 0 || stroke.a <= 0) return;
    cairo_save(cr);
    cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
    roundedRect(cr, r, radius);
    const Rect inner{r.x + border, r.y + border, r.w - 2 * border, r.h - 2 * border};
    if (inner.w > 0 && inner.h > 0) roundedRect(cr, inner, std::max(0.0, radius - border));
    setColor(cr, stroke);
    cairo_fill(cr);
    cairo_restore(cr);
}

Zone zoneAt(FxKey id, const Rect& rect) {
    Zone z;
    z.id = id;
    z.rect = rect;
    return z;
}

double inOutQuad(double t) {
    return t < 0.5 ? 2 * t * t : 1 - std::pow(-2 * t + 2, 2) / 2;
}

}  // namespace

RegionConfig RegionConfig::read(const SettingsStore& config) {
    RegionConfig c;
    c.windows = config.getBool("regionSelector.targetRegions.windows", true);
    c.layers = config.getBool("regionSelector.targetRegions.layers", false);
    c.content = config.getBool("regionSelector.targetRegions.content", true);
    c.showLabel = config.getBool("regionSelector.targetRegions.showLabel", false);
    c.opacity = std::clamp(config.getDouble("regionSelector.targetRegions.opacity", 0.3), 0.0, 1.0);
    c.contentOpacity = config.getDouble("regionSelector.targetRegions.contentRegionOpacity", 0.8) != 0 ? 1 : 0;
    c.selectionPadding = config.getDouble("regionSelector.targetRegions.selectionPadding", 5);
    c.showAimLines = config.getBool("regionSelector.rect.showAimLines", true);
    c.circleStroke = std::max(0.0, config.getDouble("regionSelector.circle.strokeWidth", 6));
    c.circlePadding = config.getDouble("regionSelector.circle.padding", 10);
    c.useSatty = config.getBool("regionSelector.annotation.useSatty", false);
    c.savePath = config.getString("screenSnip.savePath", "");
    c.useCircleSelection = config.getBool("search.imageSearch.useCircleSelection", false);
    c.imageSearchBase =
        config.getString("search.imageSearch.imageSearchEngineBaseUrl", "https://lens.google.com/uploadbyurl?url=");
    return c;
}

double intersectionOverUnion(const RegionBox& a, const RegionBox& b) {
    const double ix1 = std::max(a.x, b.x);
    const double iy1 = std::max(a.y, b.y);
    const double ix2 = std::min(a.x + a.w, b.x + b.w);
    const double iy2 = std::min(a.y + a.h, b.y + b.h);
    const double inter = std::max(0.0, ix2 - ix1) * std::max(0.0, iy2 - iy1);
    const double uni = a.w * a.h + b.w * b.h - inter;
    return uni > 0 ? inter / uni : 0;
}

RegionTargets parseRegionTargets(const std::string& monitorsJson, const std::string& clientsJson,
                                 const std::string& layersJson, const std::string& monitorName) {
    RegionTargets out;
    const auto monitors = nlohmann::json::parse(monitorsJson, nullptr, false);
    if (!monitors.is_array()) return out;
    const nlohmann::json* monitor = nullptr;
    for (const auto& m : monitors) {
        if (m.is_object() && str(m, "name") == monitorName) monitor = &m;
    }
    if (!monitor) return out;
    const double ox = num(*monitor, "x");
    const double oy = num(*monitor, "y");
    double active = 0;
    if (const auto it = monitor->find("activeWorkspace"); it != monitor->end() && it->is_object()) {
        active = num(*it, "id");
    }

    // layerRegions: level 2 (top) of this monitor, bars and docks left out.
    const auto layers = nlohmann::json::parse(layersJson, nullptr, false);
    if (layers.is_object()) {
        const auto mon = layers.find(monitorName);
        if (mon != layers.end() && mon->is_object()) {
            const auto levels = mon->find("levels");
            if (levels != mon->end() && levels->is_object()) {
                const auto top = levels->find("2");
                if (top != levels->end() && top->is_array()) {
                    for (const auto& l : *top) {
                        if (!l.is_object() || out.layers.size() >= kMaxRegions) continue;
                        const std::string ns = str(l, "namespace");
                        if (contains(ns, ":bar") || contains(ns, ":verticalBar") || contains(ns, ":dock")) continue;
                        out.layers.push_back({num(l, "x") - ox, num(l, "y") - oy, num(l, "w"), num(l, "h"), ns});
                    }
                }
            }
        }
    }

    // windowRegions: the active workspace's windows, floating ones first,
    // without those under a layer region. As in the QML the windows are
    // compared in global coordinates with the monitor-local layers.
    const auto clients = nlohmann::json::parse(clientsJson, nullptr, false);
    if (!clients.is_array()) return out;
    std::vector<std::pair<bool, RegionBox>> windows;
    for (const auto& c : clients) {
        if (!c.is_object() || windows.size() >= 2 * kMaxRegions) continue;
        const auto ws = c.find("workspace");
        if (ws == c.end() || !ws->is_object() || num(*ws, "id") != active) continue;
        RegionBox box;
        if (!pair(c, "at", box.x, box.y) || !pair(c, "size", box.w, box.h)) continue;
        box.label = str(c, "class");
        const auto floating = c.find("floating");
        windows.emplace_back(floating != c.end() && floating->is_boolean() && floating->get<bool>(), box);
    }
    std::stable_sort(windows.begin(), windows.end(),
                     [](const auto& a, const auto& b) { return a.first && !b.first; });
    for (auto& [floating, box] : windows) {
        (void)floating;
        const bool covered = std::any_of(out.layers.begin(), out.layers.end(),
                                         [&](const RegionBox& l) { return intersectionOverUnion(box, l) > 0; });
        if (covered || out.windows.size() >= kMaxRegions) continue;
        box.x -= ox;
        box.y -= oy;
        out.windows.push_back(std::move(box));
    }
    return out;
}

std::vector<RegionBox> parseImageRegions(const std::string& json) {
    std::vector<RegionBox> out;
    const auto regions = nlohmann::json::parse(json, nullptr, false);
    if (!regions.is_array()) return out;
    for (const auto& r : regions) {
        if (out.size() >= kMaxRegions) break;
        RegionBox box;
        if (r.is_object() && pair(r, "at", box.x, box.y) && pair(r, "size", box.w, box.h)) out.push_back(box);
    }
    return out;
}

std::vector<RegionBox> filterImageRegions(std::vector<RegionBox> regions, const std::vector<RegionBox>& windows,
                                          double threshold) {
    std::erase_if(regions, [&](const RegionBox& r) {
        return std::any_of(windows.begin(), windows.end(),
                           [&](const RegionBox& w) { return intersectionOverUnion(r, w) > threshold; });
    });
    // filterOverlappingImageRegions: of two overlapping regions the smaller stays.
    std::set<size_t> removed;
    for (size_t i = 0; i < regions.size(); ++i) {
        if (removed.count(i)) continue;
        for (size_t j = i + 1; j < regions.size(); ++j) {
            if (removed.count(j)) continue;
            if (intersectionOverUnion(regions[i], regions[j]) > 0) {
                if (regions[i].w * regions[i].h <= regions[j].w * regions[j].h) {
                    removed.insert(j);
                } else {
                    removed.insert(i);
                }
            }
        }
    }
    std::vector<RegionBox> keep;
    for (size_t i = 0; i < regions.size(); ++i) {
        if (!removed.count(i)) keep.push_back(regions[i]);
    }
    return keep;
}

std::vector<std::string> snipCommand(double x, double y, double width, double height, const std::string& path,
                                     SnipAction action, const RegionConfig& config, const std::string& recordScript) {
    const long rx = std::lround(x);
    const long ry = std::lround(y);
    const long rw = std::lround(width);
    const long rh = std::lround(height);
    const std::string escaped = shellSingleQuoteEscape(path);
    const std::string cropBase =
        "magick " + escaped + " -crop " + std::to_string(rw) + "x" + std::to_string(rh) + "+" + std::to_string(rx) +
        "+" + std::to_string(ry) + " +repage";
    const std::string cropToStdout = cropBase + " -";
    const std::string cropInPlace = cropBase + " '" + escaped + "'";
    const std::string cleanup = "rm '" + escaped + "'";
    const std::string slurpRegion =
        std::to_string(rx) + "," + std::to_string(ry) + " " + std::to_string(rw) + "x" + std::to_string(rh);
    const std::string file = "'" + escaped + "'";
    const std::string upload =
        "u=$(curl -s --proto '=https' --max-time 10 -F reqtype=fileupload -F time=1h -F fileToUpload=@" + file +
        " https://litterbox.catbox.moe/resources/internals/api.php); case \"$u\" in https://litter.catbox.moe/*) "
        "printf '%s' \"$u\";; *) curl -s --proto '=https' --max-time 30 -F reqtype=fileupload -F fileToUpload=@" + file +
        " https://catbox.moe/user/api.php;; esac";
    const std::string annotate = std::string(config.useSatty ? "satty" : "swappy") + " -f -";
    switch (action) {
        case SnipAction::Copy:
            if (config.savePath.empty()) return {"bash", "-c", cropToStdout + " | wl-copy && " + cleanup};
            return {"bash", "-c",
                    "mkdir -p '" + shellSingleQuoteEscape(config.savePath) +
                        "' && saveFileName=\"screenshot-$(date '+%Y-%m-%d_%H.%M.%S').png\" && savePath='" +
                        shellSingleQuoteEscape(config.savePath) + "'\"/$saveFileName\" && " + cropToStdout +
                        " | tee >(wl-copy) > \"$savePath\" && " + cleanup};
        case SnipAction::Edit: return {"bash", "-c", cropToStdout + " | " + annotate + " && " + cleanup};
        case SnipAction::Search:
            return {"bash", "-c",
                    cropInPlace + " && url=$(" + upload + ") && [ -n \"$url\" ] && xdg-open \"$1$url\""
                        " || notify-send -a 'Google Lens' 'Image search' 'Upload failed, no image URL returned'; " +
                        cleanup,
                    "bash", config.imageSearchBase};  // $1: config text is never part of the script
        case SnipAction::CharRecognition:
            return {"bash", "-c",
                    cropInPlace + " && tesseract " + file +
                        " stdout -l $(tesseract --list-langs | awk 'NR>1{print $1}' | tr '\\n' '+' | sed "
                        "'s/\\+$/\\n/') | wl-copy && " + cleanup};
        case SnipAction::Record: return {"bash", "-c", "'" + shellSingleQuoteEscape(recordScript) + "' --region '" + slurpRegion + "'"};
        case SnipAction::RecordWithSound:
            return {"bash", "-c", "'" + shellSingleQuoteEscape(recordScript) + "' --region '" + slurpRegion + "' --sound"};
    }
    return {};
}

RegionView::RegionView(PanelUi& ui, RegionConfig config, SnipAction action, SelectionMode mode, double width,
                       double height, double scale, std::string screenshotPath, std::string recordScript, Env env,
                       Clock::time_point openedAt)
    : ui_(ui),
      config_(std::move(config)),
      action_(action),
      mode_(mode),
      width_(width),
      height_(height),
      scale_(scale),
      screenshotPath_(std::move(screenshotPath)),
      recordScript_(std::move(recordScript)),
      env_(std::move(env)),
      openedAt_(openedAt) {
    tabLow_.leadMs = tabHigh_.leadMs = 50;
    tabLow_.trailMs = tabHigh_.trailMs = 200;
}

void RegionView::setTargets(RegionTargets targets) {
    targets_ = std::move(targets);
    ui_.dirty = true;
}

void RegionView::setImageRegions(std::vector<RegionBox> regions) {
    imageRegions_ = filterImageRegions(std::move(regions), targets_.windows);
    updateTargeted(mouseX_, mouseY_);
    ui_.dirty = true;
}

void RegionView::updateTargeted(double x, double y) {
    const auto pick = [&](const std::vector<RegionBox>& list) -> const RegionBox* {
        for (const RegionBox& r : list) {
            if (r.contains(x, y)) return &r;
        }
        return nullptr;
    };
    const RegionBox* hit = pick(imageRegions_);
    if (!hit) hit = pick(targets_.layers);
    if (!hit) hit = pick(targets_.windows);
    if (hit) {
        target_ = *hit;
        targetValid_ = target_.x >= 0 && target_.y >= 0;
    } else {
        target_ = RegionBox{-1, -1, 0, 0, {}};
        targetValid_ = false;
    }
}

void RegionView::syncRegionToDrag() {
    regionW_ = std::fabs(dragX_ - startX_);
    regionH_ = std::fabs(dragY_ - startY_);
    regionX_ = std::min(startX_, dragX_);
    regionY_ = std::min(startY_, dragY_);
}

void RegionView::setMode(SelectionMode mode) {
    if (mode_ == mode) return;
    mode_ = mode;
    ui_.dirty = true;
}

void RegionView::motion(double x, double y) {
    if (annotator_) {
        annotator_->motion(x, y);
        ui_.dirty = true;
        return;
    }
    ui_.motion(x, y);
    // A button holding the press has the mouse: the MouseArea (the guide,
    // the aim lines, the targets) does not see it move.
    if (controlPressed_) return;
    mouseX_ = x;
    mouseY_ = y;
    if (post_) return;
    updateTargeted(x, y);
    if (dragging_ && selectionPressed_) {
        dragX_ = x;
        dragY_ = y;
        draggedAway_ = draggedAway_ || x != startX_ || y != startY_;
        syncRegionToDrag();
        points_.emplace_back(x, y);
        if (points_.size() > 20000) points_.erase(points_.begin(), points_.begin() + 10000);
    }
    ui_.dirty = true;
}

void RegionView::leave() {
    if (annotator_) annotator_->leave();
    ui_.leave();
}

void RegionView::press(double x, double y, uint32_t button) {
    if (post_) return;
    if (annotator_) {
        if (button == BTN_LEFT) annotator_->press(x, y);
        else if (button == BTN_RIGHT) finishAnnotation(annotator_->rightClick());
        ui_.dirty = true;
        return;
    }
    mouseX_ = x;
    mouseY_ = y;
    // A button takes the press; anything else (the toolbar's background
    // too) is the selection MouseArea's, as in the QML.
    const Zone* control = ui_.zone(ui_.at(x, y));
    if (control && (control->click || control->press || control->alt)) {
        selectionPressed_ = false;
        controlPressed_ = true;
        ui_.press(x, y, button);
        return;
    }
    if (button != BTN_LEFT && button != BTN_RIGHT) return;
    selectionPressed_ = true;
    startX_ = dragX_ = x;
    startY_ = dragY_ = y;
    syncRegionToDrag();
    dragging_ = true;
    button_ = button;
    ui_.dirty = true;
}

void RegionView::release(double x, double y, uint32_t button) {
    if (post_) return;
    if (annotator_) {
        // The right button's own release, after it opened the tool, lands here too.
        if (button == BTN_LEFT) finishAnnotation(annotator_->release(x, y));
        ui_.dirty = true;
        return;
    }
    if (!selectionPressed_) {
        controlPressed_ = false;
        ui_.release(x, y, button);
        return;
    }
    if (button != button_) return;
    selectionPressed_ = false;
    if (dragX_ == startX_ && dragY_ == startY_) {
        if (targetValid_) {
            const double p = config_.selectionPadding;
            regionX_ = target_.x - p;
            regionY_ = target_.y - p;
            regionW_ = target_.w + 2 * p;
            regionH_ = target_.h + 2 * p;
        }
    } else if (mode_ == SelectionMode::Circle) {
        const double padding = config_.circlePadding + config_.circleStroke / 2;
        std::vector<std::pair<double, double>> pts = points_;
        if (pts.empty()) pts.emplace_back(mouseX_, mouseY_);
        double minX = pts[0].first, maxX = minX, minY = pts[0].second, maxY = minY;
        for (const auto& [px, py] : pts) {
            minX = std::min(minX, px);
            maxX = std::max(maxX, px);
            minY = std::min(minY, py);
            maxY = std::max(maxY, py);
        }
        regionX_ = minX - padding;
        regionY_ = minY - padding;
        regionW_ = maxX - minX + 2 * padding;
        regionH_ = maxY - minY + 2 * padding;
    }
    snip();
}

void RegionView::wheel(double steps, bool detents) {
    if (!post_ && !annotator_) ui_.wheel(steps, detents);
}

bool RegionView::key(uint32_t keysym, const std::string& utf8, const KeyModifiers& mods) {
    if (post_) return false;
    if (annotator_) {
        finishAnnotation(annotator_->key(keysym, utf8, mods));
        ui_.dirty = true;
        return true;
    }
    if (keysym != XKB_KEY_Escape) return false;
    env_.dismiss();
    return true;
}

// RegionSelection.snip(). As in the QML an empty region still runs its
// command after asking to be dismissed (magick reads 0x0 as "to the edge").
void RegionView::snip() {
    if (regionW_ <= 0 || regionH_ <= 0) env_.dismiss();
    regionX_ = std::max(0.0, std::min(regionX_, width_ - regionW_));
    regionY_ = std::max(0.0, std::min(regionY_, height_ - regionH_));
    regionW_ = std::max(0.0, std::min(regionW_, width_ - regionX_));
    regionH_ = std::max(0.0, std::min(regionH_, height_ - regionY_));
    if (action_ == SnipAction::Copy || action_ == SnipAction::Edit) {
        action_ = button_ == BTN_RIGHT ? SnipAction::Edit : SnipAction::Copy;
    }
    // The right button: draw on it here, unless Satty is asked for.
    if (action_ == SnipAction::Edit && !config_.useSatty && frame_ && regionW_ > 0 && regionH_ > 0) {
        dragging_ = false;
        annotator_.emplace(frame_, width_, height_, Rect{regionX_, regionY_, regionW_, regionH_});
        annotator_->motion(mouseX_, mouseY_);
        if (env_.annotating) env_.annotating();
        ui_.dirty = true;
        return;
    }
    env_.run(snipCommand(regionX_ * scale_, regionY_ * scale_, regionW_ * scale_, regionH_ * scale_, screenshotPath_,
                         action_, config_, recordScript_));
    dragging_ = false;
    if (action_ == SnipAction::Record || action_ == SnipAction::RecordWithSound) {
        post_ = true;
        postAt_ = Clock::now();
        mode_ = SelectionMode::RectCorners;
    } else {
        env_.dismiss();
    }
    ui_.dirty = true;
}

// Copy: as the left button's snip (also kept in screenSnip.savePath when set).
// Save: a file there, or in Pictures/Screenshots, with a notification.
void RegionView::finishAnnotation(Annotator::Result result) {
    if (result == Annotator::Result::None) return;
    if (result != Annotator::Result::Close) {
        const std::string png = screenshotPath_ + "-annotated.png";
        if (!annotator_->writePng(png)) return;  // nothing lost: the tool stays open
        const std::string file = "'" + shellSingleQuoteEscape(png) + "'";
        const std::string cleanup = "; rm -f " + file + " '" + shellSingleQuoteEscape(screenshotPath_) + "'";
        const bool save = result == Annotator::Result::Save;
        std::string command;
        if (save || !config_.savePath.empty()) {
            const std::string dir = config_.savePath.empty()
                                        ? "\"$(xdg-user-dir PICTURES 2>/dev/null || echo \"$HOME/Pictures\")/Screenshots\""
                                        : "'" + shellSingleQuoteEscape(config_.savePath) + "'";
            command = "dir=" + dir + "; out=\"$dir/screenshot-$(date '+%Y-%m-%d_%H.%M.%S').png\"; mkdir -p \"$dir\" && cp "
                      + file + " \"$out\"";
            if (save) command += " && notify-send -a 'codenamemeep' -i \"$out\" 'Screenshot saved' \"$out\"";
            if (!save) command += " && wl-copy --type image/png < " + file;
        } else {
            command = "wl-copy --type image/png < " + file;
        }
        env_.run({"bash", "-c", command + cleanup});
    }
    env_.dismiss();
}

bool RegionView::animating(Clock::time_point) const {
    const auto now = ui_.now;
    return ui_.animating() || tabLow_.running(now) || tabHigh_.running(now) || toolbarSlide_.running(now) ||
           toolbarFade_.running(now);
}

int RegionView::timeoutMs(Clock::time_point now) const {
    const auto hideAt = openedAt_ + std::chrono::milliseconds(kDescriptionMs);
    if (post_ || now >= hideAt) return -1;
    return static_cast<int>(std::chrono::ceil<std::chrono::milliseconds>(hideAt - now).count());
}

double RegionView::postOpacity(Clock::time_point now) const {
    if (!animationsEnabled()) return 0.9;
    const double ms = std::chrono::duration<double, std::milli>(now - postAt_).count();
    const double phase = std::fmod(std::max(0.0, ms), 2400.0);
    const double t = phase < 1200 ? phase / 1200 : (phase - 1200) / 1200;
    const double e = inOutQuad(t);
    return phase < 1200 ? 0.9 + (0.3 - 0.9) * e : 0.3 + (0.9 - 0.3) * e;
}

Rect RegionView::toolbarRect(Clock::time_point) const {
    const double tabs = tabWidth(0) + kTabSpacing + tabWidth(1);
    const double toolbarW = tabs + 2 * kToolbarPadding;
    const double rowW = toolbarW + kRowSpacing + kFab;
    return {qtCenterOffset(width_, rowW), height_ - kToolbarHeight - 8, rowW, kToolbarHeight};
}

double RegionView::tabWidth(int index) const {
    const Theme& theme = ui_.theme;
    const double icon = qtSymbolWidth(ui_.measurer, kTabIcons[index], materialSymbol(theme, 22, 0));
    const std::string name = ui_.tr(kTabNames[index]);
    const double text = std::ceil(ui_.measurer.naturalWidth(name, styledText(theme, name, theme.pixelSize.small)));
    return icon + 6 + text + 2 * kTabPadding;
}

void RegionView::draw(cairo_surface_t* frame, Clock::time_point now) {
    cairo_t* cr = ui_.cr;
    if (!shownAt_) shownAt_ = now;
    frame_ = frame;
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
    if (annotator_) {
        annotator_->draw(cr, ui_.theme, ui_.translation, ui_.measurer);
        return;
    }
    // ScreencopyView (live: false), only while selecting.
    if (frame && !post_) {
        const int fw = cairo_image_surface_get_width(frame);
        const int fh = cairo_image_surface_get_height(frame);
        if (fw > 0 && fh > 0) {
            cairo_save(cr);
            cairo_scale(cr, width_ / fw, height_ / fh);
            cairo_set_source_surface(cr, frame, 0, 0);
            cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_FAST);
            cairo_paint(cr);
            cairo_restore(cr);
        }
    }
    if (mode_ == SelectionMode::RectCorners) {
        drawRect(now);
    } else {
        drawCircle();
    }
    if (post_) return;
    drawTargets(now);
    drawToolbar(now);
    drawGuide(now);
}

namespace {
Color selectionColor(const Theme& theme) {
    const bool dark = theme.m3colors.darkmode;
    const Color text = dark ? theme.color("colOnLayer0") : theme.color("colLayer0");
    const Color secondary = dark ? theme.color("colSecondary") : theme.color("colOnSecondary");
    return Color::mix(text, secondary, 0.5);
}
}  // namespace

void RegionView::drawRect(Clock::time_point) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    const Color color = selectionColor(theme);
    if (!post_) {
        // The darkening Rectangle's wide border: everything but the region.
        cairo_save(cr);
        cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
        cairo_rectangle(cr, 0, 0, width_, height_);
        cairo_rectangle(cr, regionX_, regionY_, regionW_, regionH_);
        cairo_set_source_rgba(cr, 0, 0, 0, 0.6);
        cairo_fill(cr);
        cairo_restore(cr);
    }
    const double bx = std::round(regionX_) - 1;
    const double by = std::round(regionY_) - 1;
    const double bw = std::round(regionW_) + 2;
    const double bh = std::round(regionH_) + 2;
    if (!post_) {
        // Size label: under the border, its right edge 8 px inside.
        const std::string label =
            std::to_string(std::lround(regionW_)) + " x " + std::to_string(std::lround(regionH_));
        const TextStyle style = styledText(theme, label, theme.pixelSize.small);
        const double w = std::ceil(ui_.measurer.naturalWidth(label, style));
        const double h = ui_.measurer.lineHeight(style);
        drawTextOnQtBaseline(cr, ui_.measurer, label, style, {bx + bw - 8 - w, by + bh + 8, w, h}, color);
        if (config_.showAimLines) {
            const Color aim = withAlpha(color, 0.2);
            cairo_save(cr);
            setColor(cr, aim);
            cairo_rectangle(cr, std::round(mouseX_), 0, 1, height_);
            cairo_fill(cr);
            cairo_rectangle(cr, 0, std::round(mouseY_), width_, 1);
            cairo_fill(cr);
            cairo_restore(cr);
        }
    }
    // DashedBorder: dash 8, gap 4, 1 px, opacity 0.9 (the breathing is the
    // surface's alpha in the recording phase, so it is drawn opaque there).
    cairo_save(cr);
    setColor(cr, withAlpha(color, post_ ? 1.0 : 0.9));
    cairo_set_line_width(cr, 1);
    const double dashes[] = {8, 4};
    cairo_set_dash(cr, dashes, 2, 0);
    cairo_rectangle(cr, bx + 0.5, by + 0.5, bw - 1, bh - 1);
    cairo_stroke(cr);
    cairo_restore(cr);
}

void RegionView::drawCircle() {
    cairo_t* cr = ui_.cr;
    cairo_save(cr);
    cairo_set_source_rgba(cr, 0, 0, 0, 0.6);
    cairo_paint(cr);
    if (points_.size() >= 1) {
        setColor(cr, selectionColor(ui_.theme));
        cairo_set_line_width(cr, config_.circleStroke);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        cairo_move_to(cr, points_[0].first, points_[0].second);
        for (size_t i = 1; i < points_.size(); ++i) cairo_line_to(cr, points_[i].first, points_[i].second);
        cairo_stroke(cr);
    }
    cairo_restore(cr);
}

void RegionView::drawTarget(const RegionBox& box, unsigned kind, size_t index, bool icon, double opacity,
                            const Color& border, const Color& fill, double radius) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    const bool targeted = !draggedAway_ && targetValid_ && target_.sameRect(box);
    const double shown = ui_.fx.value(fxKey(kFxTargetOpacity, kind, index), draggedAway_ ? 0 : opacity,
                                      theme.animation.elementMoveFast);
    const Color f = ui_.fx.color(fxKey(kFxTargetFill, kind, index), targeted ? fill : withAlpha(fill, 0),
                                 theme.animation.elementMoveFast);
    if (shown <= 0) return;
    cairo_push_group(cr);
    const Rect r{box.x, box.y, box.w, box.h};
    borderedRect(cr, r, radius, targeted ? 4 : 2, border, f);
    if (config_.showLabel) {
        const std::string& text = box.label;
        const TextStyle style = styledText(theme, text, theme.pixelSize.small);
        const double tw = std::ceil(ui_.measurer.naturalWidth(text, style));
        const double th = ui_.measurer.lineHeight(style);
        const double iconPx = theme.pixelSize.larger;
        const bool withIcon = icon && env_.icon && env_.guessIcon;
        const double rowW = (withIcon ? iconPx + 4 : 0) + tw;
        const double rowH = std::max(withIcon ? iconPx : 0.0, th);
        const Rect bg{r.x + 10, r.y + 10, rowW + 20, rowH + 10};
        borderedRect(cr, bg, 10, 1, theme.m3("m3outlineVariant"), Color{0x11 / 255.0, 0x11 / 255.0, 0x11 / 255.0, 0.9});
        double x = bg.x + 10;
        if (withIcon) {
            if (cairo_surface_t* s = env_.icon(env_.guessIcon(text), static_cast<int>(iconPx))) {
                const int sw = cairo_image_surface_get_width(s);
                cairo_save(cr);
                cairo_translate(cr, x, bg.y + (bg.h - iconPx) / 2);
                if (sw > 0) cairo_scale(cr, iconPx / sw, iconPx / sw);
                cairo_set_source_surface(cr, s, 0, 0);
                cairo_paint(cr);
                cairo_restore(cr);
            }
            x += iconPx + 4;
        }
        drawTextOnQtBaseline(cr, ui_.measurer, text, style, {x, bg.y + (bg.h - th) / 2, tw, th},
                             Color{1, 1, 1, 0xdd / 255.0});
    }
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, shown);
}

void RegionView::drawTargets(Clock::time_point) {
    const Theme& theme = ui_.theme;
    const bool dark = theme.m3colors.darkmode;
    const Color secondary = dark ? theme.color("colSecondary") : theme.color("colOnSecondary");
    const Color tertiary = dark ? theme.color("colTertiary") : lighter(theme.color("colPrimary"));
    const bool circle = mode_ == SelectionMode::Circle;
    const double windowRadius = theme.rounding.windowRounding;
    if (config_.windows && !circle) {
        for (size_t i = 0; i < targets_.windows.size(); ++i) {
            drawTarget(targets_.windows[i], 0, i, true, config_.opacity, secondary, withAlpha(secondary, 0.15),
                       windowRadius);
        }
    }
    if (config_.layers && !circle) {
        for (size_t i = 0; i < targets_.layers.size(); ++i) {
            drawTarget(targets_.layers[i], 1, i, false, config_.opacity, secondary, withAlpha(secondary, 0.15),
                       windowRadius);
        }
    }
    if (config_.content) {
        for (size_t i = 0; i < imageRegions_.size(); ++i) {
            RegionBox box = imageRegions_[i];
            box.label = ui_.tr("Content region");
            drawTarget(box, 2, i, false, config_.contentOpacity, tertiary, withAlpha(tertiary, 0.15), 4);
        }
    }
}

void RegionView::drawToolbar(Clock::time_point now) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    const Rect row = toolbarRect(now);
    // Slides up from below the screen and fades in when the window shows.
    if (!toolbarStarted_) {
        toolbarStarted_ = true;
        toolbarSlide_.jump(-kToolbarHeight);
        toolbarSlide_.animateTo(8, theme.animation.elementMove, now);
        toolbarFade_.jump(0);
        toolbarFade_.animateTo(1, theme.animation.elementMoveFast, now);
    }
    const double bottomMargin = toolbarSlide_.value(now);
    const double opacity = toolbarFade_.value(now);
    const double y = height_ - kToolbarHeight - bottomMargin;
    const double toolbarW = row.w - kRowSpacing - kFab;
    const Rect bar{row.x, y, toolbarW, kToolbarHeight};
    const Rect fab{row.x + toolbarW + kRowSpacing, y + (kToolbarHeight - kFab) / 2, kFab, kFab};

    cairo_push_group(cr);
    const double blur = 0.9 * theme.sizes.elevationMargin;
    drawShadow(cr, bar, kToolbarHeight / 2, theme.color("colShadow"), blur);
    fillRounded(cr, bar, kToolbarHeight / 2, theme.m3("m3surfaceContainer"));

    // ToolbarTabBar: an indicator stretching between the tabs under them.
    const int current = mode_ == SelectionMode::RectCorners ? 0 : 1;
    const double tabX = bar.x + kToolbarPadding;
    const double tabY = bar.y + (kToolbarHeight - kTabHeight) / 2;
    const double w0 = tabWidth(0);
    const double w1 = tabWidth(1);
    const double left = current == 0 ? 0 : w0 + kTabSpacing;
    tabLow_.moveTo(left, now);
    tabHigh_.moveTo(left + (current == 0 ? w0 : w1), now);
    const double ix = tabLow_.low(now);
    const Rect indicator{tabX + ix, tabY, tabHigh_.high(now) - ix, kTabHeight};
    fillRounded(cr, indicator, kTabHeight / 2, theme.color("colSecondaryContainer"));
    // The tab bar's wheel area (acceptedButtons: Qt.NoButton) under the tabs.
    Zone wheel = zoneAt(fxKey(kFxTabWheel), {tabX, tabY, w0 + kTabSpacing + w1, kTabHeight});
    wheel.wheel = [this, current](double steps, bool) {
        setMode(secondaryTabWheel(current, 2, steps) == 0 ? SelectionMode::RectCorners : SelectionMode::Circle);
    };
    ui_.add(std::move(wheel));
    const Color onSurface = theme.color("colOnSurface");
    const Color text = theme.m3("m3onBackground");
    for (int i = 0; i < 2; ++i) {
        const Rect b{tabX + (i == 0 ? 0 : w0 + kTabSpacing), tabY, i == 0 ? w0 : w1, kTabHeight};
        Zone zone = zoneAt(fxKey(kFxTab, static_cast<size_t>(i)), b);
        zone.click = [this, i] { setMode(i == 0 ? SelectionMode::RectCorners : SelectionMode::Circle); };
        ui_.button(std::move(zone), ButtonLook{withAlpha(theme.color("colSurfaceContainer"), 0),
                                               withAlpha(onSurface, i == current ? 0 : 0.05),
                                               withAlpha(onSurface, 0.05), kTabHeight / 2});
        // contentItem: a Row centred in the button, its children centred in it.
        const TextStyle symbol = materialSymbol(theme, 22, 0);
        const double sw = qtSymbolWidth(ui_.measurer, kTabIcons[i], symbol);
        const std::string name = ui_.tr(kTabNames[i]);
        const TextStyle style = styledText(theme, name, theme.pixelSize.small);
        const double sh = ui_.measurer.lineHeight(symbol);
        const double th = ui_.measurer.lineHeight(style);
        const double rowH = std::max(sh, th);
        const double rowY = b.y + qtCenterOffset(b.h, rowH);
        const double rowX = b.x + qtCenterOffset(b.w, b.w - 2 * kTabPadding);
        drawSymbol(cr, kTabIcons[i], theme, 22, {rowX, rowY + qtCenterOffset(rowH, sh), sw, sh}, text);
        drawTextOnQtBaseline(cr, ui_.measurer, name, style, {rowX + sw + 6, rowY + qtCenterOffset(rowH, th), b.w, th},
                             text);
    }

    // ToolbarPairedFab "close".
    const double fabRadius = kFab / 14 * 4;
    drawShadow(cr, fab, fabRadius, theme.color("colShadow"), blur);
    Zone close = zoneAt(fxKey(kFxFab), fab);
    close.click = [this] { env_.dismiss(); };
    close.tooltip = ui_.tr("Close");
    ui_.button(std::move(close), ButtonLook{theme.color("colTertiaryContainer"),
                                            theme.color("colTertiaryContainerHover"),
                                            theme.color("colTertiaryContainerActive"), fabRadius});
    drawSymbol(cr, "close", theme, 26, fab, theme.color("colOnTertiaryContainer"));
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, opacity);
}

void RegionView::drawGuide(Clock::time_point now) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    const double gx = dragging_ ? regionX_ + regionW_ : mouseX_;
    const double gy = dragging_ ? regionY_ + regionH_ : mouseY_;
    const bool description = now < openedAt_ + std::chrono::milliseconds(kDescriptionMs);
    const char* symbolName = "content_cut";
    std::string text;
    switch (action_) {
        case SnipAction::Copy:
        case SnipAction::Edit: text = ui_.tr("Copy region (LMB) or annotate (RMB)"); break;
        case SnipAction::Search:
            symbolName = "image_search";
            text = ui_.tr("Search with Google Lens");
            break;
        case SnipAction::CharRecognition:
            symbolName = "document_scanner";
            text = ui_.tr("Recognize text");
            break;
        case SnipAction::Record:
        case SnipAction::RecordWithSound:
            symbolName = "videocam";
            text = ui_.tr("Record region");
            break;
    }
    const TextStyle symbol = materialSymbol(theme, 22, 0);
    const double sw = qtSymbolWidth(ui_.measurer, symbolName, symbol);
    const TextStyle style = styledText(theme, text, theme.pixelSize.small);
    const double tw = std::ceil(ui_.measurer.naturalWidth(text, style));
    const double rowW = sw + 12 + tw;
    const double w = ui_.fx.value(fxKey(kFxGuideWidth), description ? rowW + 16 : kGuideHeight,
                                  theme.animation.elementMove);
    const double textOpacity =
        ui_.fx.value(fxKey(kFxGuideText), description ? 1.0 : 0.0, theme.animation.elementMoveFast);
    const Rect content{gx + kGuideMargins, gy + kGuideMargins, w, kGuideHeight};
    const double big = kGuideHeight - 6;
    fillRounded(cr, content, CornerRadii{6, big, big, big}, theme.color("colPrimary"));
    cairo_save(cr);
    cairo_rectangle(cr, content.x, content.y, content.w, content.h);
    cairo_clip(cr);
    const Color on = theme.color("colOnPrimary");
    const double sh = ui_.measurer.lineHeight(symbol);
    const double th = ui_.measurer.lineHeight(style);
    const double rowH = std::max(sh, th);
    const double rowY = content.y + qtCenterOffset(content.h, rowH);
    drawSymbol(cr, symbolName, theme, 22, {content.x + 8, rowY + qtCenterOffset(rowH, sh), sw, sh}, on);
    if (textOpacity > 0) {
        // The StyledText is anchored to its FadeLoader's right edge with a
        // 6 px margin, and the Loader is only as wide as the text: it sits
        // 6 px left of its slot in the Row.
        drawTextOnQtBaseline(cr, ui_.measurer, text, style,
                             {content.x + 8 + sw + 12 - 6, rowY + qtCenterOffset(rowH, th), tw, th},
                             withAlpha(on, textOpacity));
    }
    cairo_restore(cr);
}

}  // namespace codenamemeep
