#include "overview/workspaces.h"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cmath>
#include <functional>

#include <nlohmann/json.hpp>

#include "foundation/store.h"
#include "ui/paint.h"

namespace codenamemeep {
namespace {

constexpr double kSpacing = 5;     // workspaceSpacing
constexpr double kPadding = 10;    // overviewBackground.padding
constexpr double kDragStart = 10;  // QStyleHints::startDragDistance
constexpr double kIconGapRatio = 0.06;

enum : unsigned {
    kFxWinX = 0x60,
    kFxWinY,
    kFxWinW,
    kFxWinH,
    kFxIndicatorX,
    kFxIndicatorY,
    kFxIndicatorR,
    kFxWinTip,
};

size_t hashOf(const std::string& s) {
    return std::hash<std::string>{}(s);
}

double num(const nlohmann::json& j, const char* key, double fallback = 0) {
    const auto it = j.find(key);
    return it != j.end() && it->is_number() ? it->get<double>() : fallback;
}
std::string str(const nlohmann::json& j, const char* key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}
bool flag(const nlohmann::json& j, const char* key) {
    const auto it = j.find(key);
    if (it == j.end()) return false;
    if (it->is_boolean()) return it->get<bool>();
    if (it->is_number()) return it->get<double>() != 0;
    return false;
}

// Rectangle's border: drawn inside, its inner corners `width` smaller.
void fillBorder(cairo_t* cr, const Rect& r, CornerRadii radii, double width, const Color& color) {
    if (color.a <= 0 || width <= 0) return;
    cairo_save(cr);
    cairo_new_path(cr);
    roundedRect(cr, r, radii);
    const auto inner = [width](double v) { return std::max(0.0, v - width); };
    roundedRect(cr, {r.x + width, r.y + width, r.w - 2 * width, r.h - 2 * width},
                CornerRadii{inner(radii.topLeft), inner(radii.topRight), inner(radii.bottomRight), inner(radii.bottomLeft)});
    cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
    setColor(cr, color);
    cairo_fill(cr);
    cairo_restore(cr);
}

void paintStretched(cairo_t* cr, cairo_surface_t* s, const Rect& r) {
    const double sw = cairo_image_surface_get_width(s);
    const double sh = cairo_image_surface_get_height(s);
    if (sw <= 0 || sh <= 0 || r.w <= 0 || r.h <= 0) return;
    cairo_save(cr);
    cairo_translate(cr, r.x, r.y);
    cairo_scale(cr, r.w / sw, r.h / sh);
    cairo_set_source_surface(cr, s, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_paint(cr);
    cairo_restore(cr);
}

}  // namespace

bool parseOverviewMonitors(const std::string& text, OverviewData& out) {
    const nlohmann::json doc = nlohmann::json::parse(text, nullptr, false);
    if (!doc.is_array()) return false;
    out.monitors.clear();
    for (const auto& m : doc) {
        if (!m.is_object()) continue;
        OverviewMonitor mon;
        mon.id = static_cast<int>(num(m, "id"));
        mon.name = str(m, "name");
        mon.x = num(m, "x");
        mon.y = num(m, "y");
        mon.width = num(m, "width");
        mon.height = num(m, "height");
        mon.scale = num(m, "scale", 1);
        if (mon.scale <= 0) mon.scale = 1;
        mon.transform = static_cast<int>(num(m, "transform"));
        if (const auto r = m.find("reserved"); r != m.end() && r->is_array()) {
            for (size_t i = 0; i < 4 && i < r->size(); ++i) {
                if ((*r)[i].is_number()) mon.reserved[i] = (*r)[i].get<double>();
            }
        }
        if (const auto ws = m.find("activeWorkspace"); ws != m.end() && ws->is_object()) {
            mon.activeWorkspace = static_cast<int>(num(*ws, "id", 1));
        }
        out.monitors.push_back(std::move(mon));
        if (out.monitors.size() >= 16) break;
    }
    return true;
}

bool parseOverviewClients(const std::string& text, OverviewData& out) {
    const nlohmann::json doc = nlohmann::json::parse(text, nullptr, false);
    if (!doc.is_array()) return false;
    out.clients.clear();
    for (const auto& c : doc) {
        if (!c.is_object()) continue;
        if (c.contains("mapped") && !flag(c, "mapped")) continue;  // ToplevelManager lists mapped ones
        OverviewClient w;
        w.address = str(c, "address");
        w.windowClass = str(c, "class");
        w.title = str(c, "title");
        if (w.title.size() > 512) w.title.resize(512);
        if (const auto ws = c.find("workspace"); ws != c.end() && ws->is_object()) {
            w.workspace = static_cast<int>(num(*ws, "id"));
        }
        w.monitor = static_cast<int>(num(c, "monitor"));
        if (const auto at = c.find("at"); at != c.end() && at->is_array() && at->size() >= 2) {
            w.atX = (*at)[0].is_number() ? (*at)[0].get<double>() : 0;
            w.atY = (*at)[1].is_number() ? (*at)[1].get<double>() : 0;
        }
        if (const auto size = c.find("size"); size != c.end() && size->is_array() && size->size() >= 2) {
            w.width = (*size)[0].is_number() ? (*size)[0].get<double>() : 0;
            w.height = (*size)[1].is_number() ? (*size)[1].get<double>() : 0;
        }
        w.floating = flag(c, "floating");
        w.fullscreen = static_cast<int>(num(c, "fullscreen"));
        w.xwayland = flag(c, "xwayland");
        out.clients.push_back(std::move(w));
        if (out.clients.size() >= 512) break;
    }
    return true;
}

OverviewConfig OverviewConfig::read(const SettingsStore& config) {
    OverviewConfig c;
    c.enable = config.getBool("overview.enable", true);
    c.scale = std::clamp(config.getDouble("overview.scale", 0.18), 0.02, 1.0);
    c.rows = std::clamp(static_cast<int>(config.getDouble("overview.rows", 2)), 1, 10);
    c.columns = std::clamp(static_cast<int>(config.getDouble("overview.columns", 5)), 1, 20);
    c.orderRightLeft = config.getBool("overview.orderRightLeft", false);
    c.orderBottomUp = config.getBool("overview.orderBottomUp", false);
    c.centerIcons = config.getBool("overview.centerIcons", true);
    return c;
}

WorkspaceGrid::WorkspaceGrid(PanelUi& ui, OverviewConfig config, Env env)
    : ui_(ui), config_(config), env_(std::move(env)) {}

void WorkspaceGrid::setData(OverviewData data, const std::string& monitorName) {
    data_ = std::move(data);
    monitor_ = OverviewMonitor{};
    for (const OverviewMonitor& m : data_.monitors) {
        if (m.name == monitorName || data_.monitors.size() == 1) monitor_ = m;
    }
    if (monitor_.name.empty() && !data_.monitors.empty()) monitor_ = data_.monitors.front();
    const OverviewMonitor& m = monitor_;
    const bool rotated = m.transform % 2 == 1;
    const double s = config_.scale / (m.scale > 0 ? m.scale : 1);
    wsW_ = ((rotated ? m.height : m.width) - m.reserved[0] - m.reserved[2]) * s;
    wsH_ = ((rotated ? m.width : m.height) - m.reserved[1] - m.reserved[3]) * s;
    wsW_ = std::max(wsW_, 1.0);
    wsH_ = std::max(wsH_, 1.0);
    // A window that went away is no longer hovered or dragged.
    const auto exists = [this](const std::string& address) {
        return std::any_of(data_.clients.begin(), data_.clients.end(),
                           [&](const OverviewClient& c) { return c.address == address; });
    };
    if (!hovered_.empty() && !exists(hovered_)) hovered_.clear();
    if (!pressed_.empty() && !exists(pressed_)) {
        pressed_.clear();
        dragging_ = false;
        dragTarget_ = -1;
        dragFrom_ = -1;
    }
    ui_.dirty = true;
}

double WorkspaceGrid::width() const {
    const double grid = config_.columns * wsW_ + (config_.columns - 1) * kSpacing;
    return grid + 2 * kPadding + 2 * ui_.theme.sizes.elevationMargin;
}

double WorkspaceGrid::height() const {
    const double grid = config_.rows * wsH_ + (config_.rows - 1) * kSpacing;
    return grid + 2 * kPadding + 2 * ui_.theme.sizes.elevationMargin;
}

int WorkspaceGrid::activeWorkspace() const {
    return std::clamp(monitor_.activeWorkspace, 1, 100);  // effectiveActiveWorkspaceId
}

int WorkspaceGrid::group() const {
    return (activeWorkspace() - 1) / (config_.rows * config_.columns);
}

int WorkspaceGrid::wsRow(int ws) const {
    const int normal = ((ws - 1) / config_.columns) % config_.rows;
    return config_.orderBottomUp ? config_.rows - normal - 1 : normal;
}

int WorkspaceGrid::wsColumn(int ws) const {
    const int normal = (ws - 1) % config_.columns;
    return config_.orderRightLeft ? config_.columns - normal - 1 : normal;
}

int WorkspaceGrid::workspaceAt(int ri, int ci) const {
    const int r = config_.orderBottomUp ? config_.rows - ri - 1 : ri;
    const int c = config_.orderRightLeft ? config_.columns - ci - 1 : ci;
    return group() * config_.rows * config_.columns + r * config_.columns + c + 1;
}

Rect WorkspaceGrid::workspaceRect(int row, int col) const {
    return {col * (wsW_ + kSpacing), row * (wsH_ + kSpacing), wsW_, wsH_};
}

CornerRadii WorkspaceGrid::cornerRadii(int row, int col) const {
    const double large = ui_.theme.rounding.large;
    const double small = ui_.theme.rounding.verysmall;
    const bool left = col == 0;
    const bool right = col == config_.columns - 1;
    const bool top = row == 0;
    const bool bottom = row == config_.rows - 1;
    return {left && top ? large : small, right && top ? large : small, right && bottom ? large : small,
            left && bottom ? large : small};
}

std::vector<WorkspaceGrid::Placed> WorkspaceGrid::placed() const {
    std::vector<Placed> out;
    const int shown = config_.rows * config_.columns;
    const int first = group() * shown;
    const OverviewMonitor& widget = monitor_;
    const double large = ui_.theme.rounding.large;
    const double small = ui_.theme.rounding.verysmall;
    const double minRadius = ui_.theme.rounding.small;
    for (const OverviewClient& c : data_.clients) {
        if (!(first < c.workspace && c.workspace <= first + shown)) continue;
        const OverviewMonitor* mon = &widget;
        for (const OverviewMonitor& m : data_.monitors) {
            if (m.id == c.monitor) mon = &m;
        }
        // OverviewWindow.widthRatio / heightRatio
        const double widgetW = widget.transform & 1 ? widget.height : widget.width;
        const double widgetH = widget.transform & 1 ? widget.width : widget.height;
        const double monW = mon->transform & 1 ? mon->height : mon->width;
        const double monH = mon->transform & 1 ? mon->width : mon->height;
        const double widthRatio = monW > 0 ? (widgetW * mon->scale) / (monW * widget.scale) : 1;
        const double heightRatio = monH > 0 ? (widgetH * mon->scale) / (monH * widget.scale) : 1;
        Placed p;
        p.client = &c;
        p.col = wsColumn(c.workspace);
        p.row = wsRow(c.workspace);
        const double xOffset = (wsW_ + kSpacing) * p.col;
        const double yOffset = (wsH_ + kSpacing) * p.row;
        const double w = c.width * config_.scale * widthRatio;
        const double h = c.height * config_.scale * heightRatio;
        p.rect = {std::max((c.atX - mon->x - mon->reserved[0]) * widthRatio * config_.scale, 0.0) + xOffset,
                  std::max((c.atY - mon->y - mon->reserved[1]) * heightRatio * config_.scale, 0.0) + yOffset, w, h};
        // The radii use the positions without the ratio, as the QML does.
        const double xIn = std::max((c.atX - mon->x - mon->reserved[0]) * config_.scale, 0.0);
        const double yIn = std::max((c.atY - mon->y - mon->reserved[1]) * config_.scale, 0.0);
        const double fromLeft = xIn;
        const double fromRight = wsW_ - (xIn + w);
        const double fromTop = yIn;
        const double fromBottom = wsH_ - (yIn + h);
        const bool left = p.col == 0;
        const bool right = p.col == config_.columns - 1;
        const bool top = p.row == 0;
        const bool bottom = p.row == config_.rows - 1;
        p.radii.topLeft = std::max((left && top ? large : small) - std::max(fromLeft, fromTop), minRadius);
        p.radii.topRight = std::max((right && top ? large : small) - std::max(fromRight, fromTop), minRadius);
        p.radii.bottomLeft = std::max((left && bottom ? large : small) - std::max(fromLeft, fromBottom), minRadius);
        p.radii.bottomRight = std::max((right && bottom ? large : small) - std::max(fromRight, fromBottom), minRadius);
        p.z = 1 + (c.floating ? 1 : 0) + c.fullscreen * 2;
        p.opacity = c.monitor == widget.id ? 1 : 0.4;
        out.push_back(p);
        if (out.size() >= kMaxWindows) break;
    }
    // Stable: equal z keeps the list's order.
    std::stable_sort(out.begin(), out.end(), [](const Placed& a, const Placed& b) { return a.z < b.z; });
    return out;
}

std::optional<size_t> WorkspaceGrid::windowAt(double x, double y) const {
    const std::vector<Placed> list = placed();
    for (size_t i = list.size(); i-- > 0;) {
        Rect r = list[i].rect;
        if (list[i].client->address == pressed_ && dragging_) {
            r.x += dragDX_;
            r.y += dragDY_;
        }
        if (r.contains(x, y)) return i;
    }
    return std::nullopt;
}

int WorkspaceGrid::workspaceUnder(double x, double y) const {
    for (int row = 0; row < config_.rows; ++row) {
        for (int col = 0; col < config_.columns; ++col) {
            if (workspaceRect(row, col).contains(x, y)) return workspaceAt(row, col);
        }
    }
    return -1;
}

void WorkspaceGrid::draw(double x, double y, Clock::time_point now) {
    (void)now;
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    rootX_ = x;
    rootY_ = y;
    const double margin = theme.sizes.elevationMargin;
    const Rect bg{x + margin, y + margin, width() - 2 * margin, height() - 2 * margin};
    const double radius = theme.rounding.large + kPadding;
    drawShadow(cr, bg, radius, theme.color("colShadow"), margin * 0.9);
    fillRounded(cr, bg, radius, theme.color("colBackgroundSurfaceContainer"));
    const double ox = bg.x + kPadding;
    const double oy = bg.y + kPadding;

    // Workspaces, with their numbers.
    const Color base = theme.color("colSurfaceContainerLow");
    const Color hover = Color::mix(base, theme.color("colLayer1Hover"), 0.1);
    const double numberPx = 250 * monitor_.scale * config_.scale;
    const TextStyle numberStyle{theme.fontFamily.expressive, numberPx, "wght=600"};
    const double numberH = ui_.measurer.lineHeight(numberStyle);
    for (int row = 0; row < config_.rows; ++row) {
        for (int col = 0; col < config_.columns; ++col) {
            const Rect ws = workspaceRect(row, col);
            const Rect r{ox + ws.x, oy + ws.y, ws.w, ws.h};
            const int value = workspaceAt(row, col);
            const bool dropHover = dragging_ && dragTarget_ == value && dragFrom_ != value;
            const CornerRadii radii = cornerRadii(row, col);
            fillRounded(cr, r, radii, dropHover ? hover : base);
            if (dropHover) fillBorder(cr, r, radii, 2, theme.color("colLayer2Hover"));
            const std::string text = std::to_string(value);
            const double w = ui_.measurer.naturalWidth(text, numberStyle);
            const Rect box{r.x + std::round((r.w - w) / 2), r.y + std::round((r.h - numberH) / 2), std::ceil(w), numberH};
            drawTextOnQtBaseline(cr, ui_.measurer, text, numberStyle, box, withAlpha(theme.color("colOnLayer1"), 0.2));
        }
    }

    // Windows, then the active workspace's border at the windows' z.
    const std::vector<Placed> list = placed();
    const AnimationSpec& enter = theme.animation.elementMoveEnter;
    const auto drawIndicator = [&] {
        const int ws = activeWorkspace();
        const int row = wsRow(ws);
        const int col = wsColumn(ws);
        const Rect target = workspaceRect(row, col);
        const double ix = ui_.fx.value(fxKey(kFxIndicatorX), target.x, theme.animation.elementMoveFast);
        const double iy = ui_.fx.value(fxKey(kFxIndicatorY), target.y, theme.animation.elementMoveFast);
        const CornerRadii t = cornerRadii(row, col);
        const CornerRadii radii{ui_.fx.value(fxKey(kFxIndicatorR, 0), t.topLeft, enter),
                                ui_.fx.value(fxKey(kFxIndicatorR, 1), t.topRight, enter),
                                ui_.fx.value(fxKey(kFxIndicatorR, 2), t.bottomRight, enter),
                                ui_.fx.value(fxKey(kFxIndicatorR, 3), t.bottomLeft, enter)};
        fillBorder(cr, {ox + ix, oy + iy, wsW_, wsH_}, radii, 2, theme.color("colSecondary"));
    };
    bool indicatorDrawn = false;
    std::optional<size_t> dragged;
    for (size_t i = 0; i < list.size(); ++i) {
        const Placed& p = list[i];
        if (p.z > 1 && !indicatorDrawn) {
            drawIndicator();
            indicatorDrawn = true;
        }
        if (p.client->address == pressed_ && dragging_) {
            dragged = i;  // on top of everything
            continue;
        }
        const size_t h = hashOf(p.client->address);
        // Behavior on x/y/width/height: elementMoveEnter.
        Rect r{ui_.fx.value(fxKey(kFxWinX, h), p.rect.x, enter), ui_.fx.value(fxKey(kFxWinY, h), p.rect.y, enter),
               ui_.fx.value(fxKey(kFxWinW, h), p.rect.w, enter), ui_.fx.value(fxKey(kFxWinH, h), p.rect.h, enter)};
        r.x += ox;
        r.y += oy;
        const auto drawWindow = [&](const Rect& rr) {
            if (rr.w < 1 || rr.h < 1) return;
            cairo_push_group(cr);
            cairo_save(cr);
            cairo_new_path(cr);
            roundedRect(cr, rr, p.radii);
            cairo_clip(cr);
            if (env_.preview) {
                if (cairo_surface_t* s = env_.preview(p.client->address)) paintStretched(cr, s, rr);
            }
            const bool isPressed = pressed_ == p.client->address;
            const bool isHovered = hovered_ == p.client->address;
            const Color overlay = isPressed   ? withAlpha(theme.color("colLayer2Active"), 0.5)
                                  : isHovered ? withAlpha(theme.color("colLayer2Hover"), 0.3)
                                              : withAlpha(theme.color("colLayer2"), 0);
            if (overlay.a > 0) {
                cairo_new_path(cr);
                roundedRect(cr, rr, p.radii);
                setColor(cr, overlay);
                cairo_fill(cr);
            }
            fillBorder(cr, rr, p.radii, 1, withAlpha(theme.m3("m3outline"), 0.12));
            // The app icon: centred (centerIcons) or in the top-left corner.
            const double baseSize = std::min(p.rect.w, p.rect.h);
            const double small = theme.pixelSize.smaller;
            const bool compact = small * 4 > p.rect.h || small * 4 > p.rect.w;
            const double iconSize = baseSize * (compact ? 0.6 : (config_.centerIcons ? 0.35 : 0.15));
            if (env_.icon && iconSize >= 1) {
                const int px = static_cast<int>(std::ceil(iconSize * std::max(1.0, monitor_.scale)));
                if (cairo_surface_t* icon = env_.icon(p.client->windowClass, px)) {
                    const Rect ir = config_.centerIcons
                                        ? Rect{rr.x + (rr.w - iconSize) / 2, rr.y + (rr.h - iconSize) / 2, iconSize, iconSize}
                                        : Rect{rr.x + baseSize * kIconGapRatio, rr.y + baseSize * kIconGapRatio, iconSize,
                                               iconSize};
                    paintStretched(cr, icon, ir);
                }
            }
            cairo_restore(cr);
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, p.opacity);
        };
        drawWindow(r);
        if (hovered_ == p.client->address && !dragging_) {
            Zone tip;
            tip.id = fxKey(kFxWinTip, h);
            tip.rect = r;
            tip.tooltip = p.client->title + "\n[" + p.client->windowClass + "] " + (p.client->xwayland ? "[XWayland] " : "");
            ui_.add(std::move(tip));
        }
    }
    if (!indicatorDrawn) drawIndicator();
    if (dragged) {
        const Placed& p = list[*dragged];
        const size_t h = hashOf(p.client->address);
        // The drag sets x and y; their Behaviors still animate.
        Rect r{ui_.fx.value(fxKey(kFxWinX, h), p.rect.x + dragDX_, enter),
               ui_.fx.value(fxKey(kFxWinY, h), p.rect.y + dragDY_, enter), ui_.fx.value(fxKey(kFxWinW, h), p.rect.w, enter),
               ui_.fx.value(fxKey(kFxWinH, h), p.rect.h, enter)};
        r.x += ox;
        r.y += oy;
        cairo_push_group(cr);
        cairo_new_path(cr);
        roundedRect(cr, r, p.radii);
        cairo_clip(cr);
        if (env_.preview) {
            if (cairo_surface_t* s = env_.preview(p.client->address)) paintStretched(cr, s, r);
        }
        cairo_new_path(cr);
        roundedRect(cr, r, p.radii);
        setColor(cr, withAlpha(theme.color("colLayer2Active"), 0.5));
        cairo_fill(cr);
        fillBorder(cr, r, p.radii, 1, withAlpha(theme.m3("m3outline"), 0.12));
        const double baseSize = std::min(p.rect.w, p.rect.h);
        const double small = theme.pixelSize.smaller;
        const bool compact = small * 4 > p.rect.h || small * 4 > p.rect.w;
        const double iconSize = baseSize * (compact ? 0.6 : (config_.centerIcons ? 0.35 : 0.15));
        if (env_.icon && iconSize >= 1) {
            const int px = static_cast<int>(std::ceil(iconSize * std::max(1.0, monitor_.scale)));
            if (cairo_surface_t* icon = env_.icon(p.client->windowClass, px)) {
                const Rect ir = config_.centerIcons
                                    ? Rect{r.x + (r.w - iconSize) / 2, r.y + (r.h - iconSize) / 2, iconSize, iconSize}
                                    : Rect{r.x + baseSize * kIconGapRatio, r.y + baseSize * kIconGapRatio, iconSize, iconSize};
                paintStretched(cr, icon, ir);
            }
        }
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, p.opacity);
    }
}

bool WorkspaceGrid::press(double x, double y, uint32_t button) {
    const double margin = ui_.theme.sizes.elevationMargin;
    const double wx = x - rootX_ - margin - kPadding;
    const double wy = y - rootY_ - margin - kPadding;
    const Rect bg{rootX_ + margin, rootY_ + margin, width() - 2 * margin, height() - 2 * margin};
    if (!bg.contains(x, y)) return false;
    if (button != BTN_LEFT && button != BTN_MIDDLE) return true;
    if (const auto i = windowAt(wx, wy)) {
        const std::vector<Placed> list = placed();
        pressed_ = list[*i].client->address;
        pressButton_ = button;
        pressX_ = wx;
        pressY_ = wy;
        dragDX_ = dragDY_ = 0;
        dragging_ = false;
        if (button == BTN_LEFT) {
            dragFrom_ = list[*i].client->workspace;  // root.draggingFromWorkspace
            dragTarget_ = workspaceUnder(wx, wy);    // the DropArea under the hot spot
        }
        ui_.dirty = true;
        return true;
    }
    if (button == BTN_LEFT) {
        const int ws = workspaceUnder(wx, wy);
        if (ws > 0 && dragTarget_ == -1) {
            if (env_.close) env_.close();
            if (env_.dispatch) env_.dispatch("hl.dsp.focus({ workspace = " + std::to_string(ws) + " })");
        }
    }
    return true;
}

void WorkspaceGrid::motion(double x, double y) {
    const double margin = ui_.theme.sizes.elevationMargin;
    px_ = x - rootX_ - margin - kPadding;
    py_ = y - rootY_ - margin - kPadding;
    inside_ = true;
    if (!pressed_.empty() && pressButton_ == BTN_LEFT) {
        const double dx = px_ - pressX_;
        const double dy = py_ - pressY_;
        if (!dragging_ && std::hypot(dx, dy) >= kDragStart) dragging_ = true;
        if (dragging_) {
            dragDX_ = dx;
            dragDY_ = dy;
            dragTarget_ = workspaceUnder(px_, py_);
        }
        ui_.dirty = true;
        return;
    }
    std::string hover;
    if (const auto i = windowAt(px_, py_)) hover = placed()[*i].client->address;
    if (hover != hovered_) {
        hovered_ = hover;
        ui_.dirty = true;
    }
}

void WorkspaceGrid::leave() {
    inside_ = false;
    if (!hovered_.empty()) ui_.dirty = true;
    hovered_.clear();
}

bool WorkspaceGrid::release(double x, double y, uint32_t button) {
    (void)x;
    (void)y;
    if (pressed_.empty() || button != pressButton_) return false;
    const std::string address = pressed_;
    const bool dragged = dragging_;
    const int target = dragTarget_;
    pressed_.clear();
    dragging_ = false;
    dragFrom_ = -1;
    dragTarget_ = -1;
    ui_.dirty = true;
    const OverviewClient* client = nullptr;
    Rect rect;
    for (const Placed& p : placed()) {
        if (p.client->address == address) {
            client = p.client;
            rect = p.rect;
        }
    }
    if (!client) return true;
    if (button == BTN_MIDDLE) {
        if (env_.dispatch) env_.dispatch("hl.dsp.window.close({window = \"address:" + address + "\"})");
        return true;
    }
    if (!dragged) {
        // onClicked: focus it.
        if (env_.close) env_.close();
        if (env_.dispatch) env_.dispatch("hl.dsp.focus({window = \"address:" + address + "\"})");
        return true;
    }
    if (target != -1 && target != client->workspace) {
        if (env_.dispatch) {
            env_.dispatch("hl.dsp.window.move({ workspace = " + std::to_string(target) +
                          ", follow = false, window = \"address:" + address + "\" })");
        }
    } else if (client->floating) {
        // Its new place, as a share of the workspace, on the screen.
        const double xOffset = (wsW_ + kSpacing) * wsColumn(client->workspace);
        const double yOffset = (wsH_ + kSpacing) * wsRow(client->workspace);
        const double px = (rect.x + dragDX_ - xOffset) / wsW_;
        const double py = (rect.y + dragDY_ - yOffset) / wsH_;
        const double screenW = monitor_.width / (monitor_.scale > 0 ? monitor_.scale : 1);
        const double screenH = monitor_.height / (monitor_.scale > 0 ? monitor_.scale : 1);
        char buf[160];
        std::snprintf(buf, sizeof buf, "hl.dsp.window.move({ x = \"%g\", y = \"%g\", window = \"address:", px * screenW,
                      py * screenH);
        if (env_.dispatch) env_.dispatch(std::string(buf) + address + "\" })");
    }
    // Otherwise it goes back (updateWindowPosition).
    dragDX_ = dragDY_ = 0;
    return true;
}

}  // namespace codenamemeep
