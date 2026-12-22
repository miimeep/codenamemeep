#include "waffle/taskbar.h"

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cmath>


namespace codenamemeep {

namespace {

enum BarFx : unsigned { kFxButton = 1, kFxIndicator, kFxIndicatorColor, kFxScale, kFxMenuItem, kFxPreview, kFxClose };

constexpr double kVisualMargin = 12;  // BarPopup.visualMargin
constexpr double kAmbient = 1;        // ambientShadowWidth
constexpr double kShadowRoom = 10;    // the drop shadow beyond the ambient one
constexpr double kHoverDelay = 400;   // ToolTip.delay
constexpr double kPreviewW = 200;     // previewWidthConstraint
constexpr double kPreviewH = 110;
constexpr double kMenuPadding = 2;

FxKey partKey(WaffleBarView::Part part, int index) {
    return fxKey(kFxButton, static_cast<size_t>(part), static_cast<size_t>(index + 1));
}

}  // namespace

std::string waffleInternetIcon(const NetworkInfo& n) {
    if (n.ethernet) return "ethernet";
    if (n.wifiEnabled && n.wifiStatus == "connected") {
        if (n.strength > 75) return "wifi-1";
        if (n.strength > 50) return "wifi-2";
        if (n.strength > 25) return "wifi-3";
        return "wifi-4";
    }
    if (n.wifiStatus == "connecting") return "wifi-4";
    if (n.wifiStatus == "disconnected" || n.wifiStatus == "disabled") return "wifi-off";
    if (n.wifiEnabled) return "wifi-1";
    return "wifi-warning";
}

std::string waffleVolumeIcon(const AudioInfo& a) {
    if (a.sinkMuted) return "speaker-mute";
    if (a.sinkVolume <= 0) return "speaker-none";
    if (a.sinkVolume < 0.5) return "speaker-1";
    return "speaker";
}

std::string waffleBatteryIcon(const BatteryInfo& b) {
    if (b.charging) return "battery-charge";
    if (b.percentage <= 0.1 && !b.charging) return "battery-warning";  // isCriticalAndNotCharging
    if (b.percentage >= 0.9) return "battery-full";
    return "battery-0";
}

std::string waffleBatteryLevelIcon(const BatteryInfo& b) {
    const int level = static_cast<int>(std::ceil(b.percentage * 10));
    return level > 9 ? "battery-full" : "battery-" + std::to_string(std::max(0, level));
}

WaffleBarView::WaffleBarView(WaffleKit& kit, Env env) : kit_(kit), env_(std::move(env)) {}

WaffleBarView::~WaffleBarView() {
    kit_.release(fx_);
    dropPreviews();
}

void WaffleBarView::dropPreviews() {
    for (auto& [address, surface] : previews_) {
        if (surface) cairo_surface_destroy(surface);
    }
    previews_.clear();
    previewFailed_.clear();
}

void WaffleBarView::setState(WaffleBarState state) {
    // The preview's app follows its id when the list changes.
    std::string previewApp;
    if (popup_.kind == PopupKind::Preview && popup_.app >= 0 && popup_.app < static_cast<int>(state_.apps.size())) {
        previewApp = state_.apps[popup_.app].appId;
    }
    state_ = std::move(state);
    if (popup_.kind == PopupKind::Preview) {
        popup_.app = -1;
        for (size_t i = 0; i < state_.apps.size(); ++i) {
            if (state_.apps[i].appId == previewApp && !state_.apps[i].windows.empty()) popup_.app = static_cast<int>(i);
        }
        if (popup_.app < 0) closePopup(false);
    }
    needsDraw = true;
}

double WaffleBarView::barTop() const {
    return kit_.barAtBottom() ? height_ - kBarHeight : 0;
}

WaffleBarView::Layout WaffleBarView::layoutBar() const {
    Layout l;
    const double h = kBarHeight;
    const bool leftAlign = kit_.leftAlignApps();
    // systemRow, from the right.
    double right = width_;
    {
        // TimeButton: content + horizontalPadding * 2 + rightInset 12.
        const TextStyle style = kit_.text();
        const double tw = std::max(kit_.measure(state_.time, style).width, kit_.measure(state_.date, style).width);
        const double content = tw + (state_.silent ? 7 + 18 : 0);
        const double w = std::ceil(content) + 16 + 12;
        l.time = {right - w, 0, w, h};
        right -= w;
    }
    {
        const int icons = state_.battery.available ? 3 : 2;
        const double w = icons * 20 + (icons - 1) * 4 + 16;
        l.system = {right - w, 0, w, h};
        right -= w;
    }
    if (!state_.trayUnpinned.empty()) {
        l.trayOverflow = {right - 32, 0, 32, h};
        right -= 32;
    }
    for (size_t i = state_.trayPinned.size(); i-- > 0;) {
        right -= 32;
        l.tray.insert(l.tray.begin(), {right, 0, 32, h});
    }
    if (leftAlign) {
        l.widgets = {right - 148, 0, 148, h};
        right -= 148;
    } else {
        l.widgets = {0, 0, 54, h};
    }
    // appsRow
    const double startW = leftAlign ? 54 : 44;
    const double rowW = startW + 44 * 2 + 44 * static_cast<double>(state_.apps.size());
    double x = leftAlign ? 0 : std::round((width_ - rowW) / 2);
    l.start = {x, 0, startW, h};
    x += startW;
    l.search = {x, 0, 44, h};
    x += 44;
    l.taskView = {x, 0, 44, h};
    x += 44;
    for (size_t i = 0; i < state_.apps.size(); ++i) {
        l.tasks.push_back({x, 0, 44, h});
        x += 44;
    }
    return l;
}

Rect WaffleBarView::partRect(Part part, int index) const {
    const Layout l = layoutBar();
    switch (part) {
    case Part::Widgets: return l.widgets;
    case Part::Start: return l.start;
    case Part::Search: return l.search;
    case Part::TaskView: return l.taskView;
    case Part::Task: return index >= 0 && index < static_cast<int>(l.tasks.size()) ? l.tasks[index] : Rect{};
    case Part::TrayItem: return index >= 0 && index < static_cast<int>(l.tray.size()) ? l.tray[index] : Rect{};
    case Part::TrayOverflow: return l.trayOverflow;
    case Part::System: return l.system;
    case Part::Time: return l.time;
    case Part::None: break;
    }
    return {};
}

WaffleBarView::Hit WaffleBarView::hitTest(double x, double y) const {
    const Layout l = layoutBar();
    if (y < 0 || y >= kBarHeight) return {};
    const auto in = [&](const Rect& r) { return r.w > 0 && x >= r.x && x < r.right(); };
    if (in(l.widgets)) return {Part::Widgets, -1};
    if (in(l.start)) return {Part::Start, -1};
    if (in(l.search)) return {Part::Search, -1};
    if (in(l.taskView)) return {Part::TaskView, -1};
    for (size_t i = 0; i < l.tasks.size(); ++i) {
        if (in(l.tasks[i])) return {Part::Task, static_cast<int>(i)};
    }
    for (size_t i = 0; i < l.tray.size(); ++i) {
        if (in(l.tray[i])) return {Part::TrayItem, static_cast<int>(i)};
    }
    if (in(l.trayOverflow)) return {Part::TrayOverflow, -1};
    if (in(l.system)) return {Part::System, -1};
    if (in(l.time)) return {Part::Time, -1};
    return {};
}

TextSize WaffleBarView::popupSize() const {
    switch (popup_.kind) {
    case PopupKind::Menu: {
        const TextStyle style = kit_.text(WaffleLooks::fontLarge);
        const bool icons = std::any_of(popup_.items.begin(), popup_.items.end(), [](const WaffleMenuItem& m) {
            return !m.icon.empty();
        });
        double w = 0, h = 0;
        for (const WaffleMenuItem& item : popup_.items) {
            if (item.separator) {
                h += 5;
                continue;
            }
            const TextSize t = kit_.measure(item.text, style);
            w = std::max(w, t.width + (icons ? 18 + 12 : 0) + 20 + 4);
            h += std::max(t.height, 18.0) + 12 + 4;
        }
        return {std::ceil(w) + kMenuPadding * 2, std::ceil(h) + kMenuPadding * 2};
    }
    case PopupKind::Preview: {
        if (popup_.app < 0 || popup_.app >= static_cast<int>(state_.apps.size())) return {};
        double w = 0;
        for (const TaskbarWindow& win : state_.apps[popup_.app].windows) {
            double pw = kPreviewW;
            if (win.width > 0 && win.height > 0) pw = win.width * std::min(kPreviewW / win.width, kPreviewH / win.height);
            w += std::max(pw, 80.0) + 6 + 10 + (w > 0 ? 5 : 0);
        }
        return {w, 158};
    }
    case PopupKind::Tray: {
        const size_t n = state_.trayUnpinned.size();
        const int cols = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(n)))));
        const int rows = static_cast<int>((n + cols - 1) / cols);
        return {cols * 32.0 + 8, rows * 32.0 + 8};
    }
    case PopupKind::ToolTip: {
        double w = 0, h = 0;
        size_t start = 0;
        const TextStyle style = kit_.text();
        while (start <= popup_.text.size()) {
            const size_t end = popup_.text.find('\n', start);
            const std::string line = popup_.text.substr(start, end == std::string::npos ? std::string::npos : end - start);
            const TextSize t = kit_.measure(line.empty() ? " " : line, style);
            w = std::max(w, t.width);
            h += t.height;
            if (end == std::string::npos) break;
            start = end + 1;
        }
        return {std::ceil(w) + 16, std::ceil(h) + 12};
    }
    case PopupKind::None: break;
    }
    return {};
}

Rect WaffleBarView::popupContent() const {
    const TextSize size = popupSize();
    if (size.width <= 0) return {};
    double x = std::round(popup_.anchor.cx() - size.width / 2);
    x = std::clamp(x, kVisualMargin, std::max(kVisualMargin, width_ - kVisualMargin - size.width));
    const double gap = kAmbient + kVisualMargin;
    const double y = kit_.barAtBottom() ? barTop() - gap - size.height : kBarHeight + gap;
    return {x, y, size.width, size.height};
}

PanelLayer WaffleBarView::layer() const {
    PanelLayer l;
    l.layer = PanelLayer::Layer::Top;
    const bool bottom = kit_.barAtBottom();
    l.anchor = (bottom ? 2u : 1u) | 4u | 8u;  // bottom/top | left | right
    l.width = 0;
    const TextSize popup = popupSize();
    const double extra = popup_.kind != PopupKind::None && popup.height > 0
                             ? popup.height + kAmbient + kVisualMargin + kShadowRoom
                             : 0;
    l.height = static_cast<int>(std::ceil(kBarHeight + extra));
    l.exclusiveZone = static_cast<int>(kBarHeight);
    l.inputEverywhere = false;
    const double top = bottom ? l.height - kBarHeight : 0;
    l.input.push_back({0, top, std::max(1.0, width_), kBarHeight});
    if (extra > 0 && popup_.kind != PopupKind::ToolTip) {
        // popupContent(), from the surface size this layer asks for.
        double x = std::round(popup_.anchor.cx() - popup.width / 2);
        x = std::clamp(x, kVisualMargin, std::max(kVisualMargin, width_ - kVisualMargin - popup.width));
        const double y = bottom ? top - kAmbient - kVisualMargin - popup.height : kBarHeight + kAmbient + kVisualMargin;
        // The gap to the bar belongs to the popup too (moving onto it keeps it open).
        const double y0 = bottom ? y : kBarHeight;
        const double y1 = bottom ? top : y + popup.height;
        l.input.push_back({x - kAmbient, y0 - kAmbient, popup.width + 2 * kAmbient, y1 - y0 + 2 * kAmbient});
    }
    l.focusGrab = popup_.kind == PopupKind::Menu || popup_.kind == PopupKind::Tray;
    return l;
}

void WaffleBarView::setSize(double width, double height) {
    width_ = width;
    height_ = height;
    needsDraw = true;
}

void WaffleBarView::openPopup(PopupKind kind, const Rect& anchor, Clock::time_point now) {
    if (popup_.kind == PopupKind::Preview && kind != PopupKind::Preview) dropPreviews();
    popup_.kind = kind;
    popup_.anchor = anchor;
    popup_.closing = false;
    popup_.slide.jump(0);
    popup_.slide.animateTo(1, waffleTransitions().open, now);
    popupHover_ = popupDown_ = -1;
    needsDraw = true;
}

void WaffleBarView::closePopup(bool animate) {
    if (popup_.kind == PopupKind::None) return;
    if (animate && popup_.kind == PopupKind::Menu) {
        popup_.closing = true;
        popup_.slide.animateTo(0, waffleTransitions().close, Clock::now());
    } else {
        if (popup_.kind == PopupKind::Preview) dropPreviews();
        popup_.kind = PopupKind::None;
        popup_.items.clear();
        popup_.closing = false;
    }
    previewTimer_ = false;
    popupHover_ = popupDown_ = -1;
    needsDraw = true;
}

void WaffleBarView::showPreview(int app, const Rect& anchor) {
    if (app < 0 || app >= static_cast<int>(state_.apps.size()) || state_.apps[app].windows.empty()) return;
    if (popup_.kind == PopupKind::Preview && popup_.app == app) return;
    if (popup_.kind == PopupKind::Preview) dropPreviews();
    popup_.app = app;
    // TaskPreview: no slide when moving between buttons, only when opening.
    const bool wasPreview = popup_.kind == PopupKind::Preview;
    popup_.kind = PopupKind::Preview;
    popup_.anchor = anchor;
    popup_.closing = false;
    if (!wasPreview) {
        popup_.slide.jump(0);
        popup_.slide.animateTo(1, waffleTransitions().enter, Clock::now());
    }
    needsDraw = true;
}

void WaffleBarView::openMenuFor(Part part, int index) {
    std::vector<WaffleMenuItem> items;
    const auto& tr = kit_.tr();
    if (part == Part::Start) {
        const auto app = [this](const std::string& key) {
            return [this, key] {
                if (env_.runConfigApp) env_.runConfigApp(key);
            };
        };
        items.push_back({"", tr.tr("Terminal"), app("terminal"), false, false});
        items.push_back({"", tr.tr("Task Manager"), app("taskManager"), false, false});
        items.push_back({"", tr.tr("Settings"), [this] { if (env_.openSettings) env_.openSettings(); }, false, false});
        items.push_back({"", tr.tr("File Explorer"), [this] { if (env_.openFiles) env_.openFiles(); }, false, false});
        items.push_back({"", tr.tr("Search"), [this] { if (env_.toggleOverview) env_.toggleOverview(); }, false, false});
    } else if (part == Part::Task && index >= 0 && index < static_cast<int>(state_.apps.size())) {
        const TaskbarApp& app = state_.apps[index];
        const WaffleAppInfo info = env_.appInfo ? env_.appInfo(app.appId) : WaffleAppInfo{};
        for (const auto& action : info.actions) {
            items.push_back({action.icon, action.name, action.execute, false, true});
        }
        if (!info.actions.empty()) items.push_back({"", "", {}, true, false});
        std::string title = info.name;
        if (title.empty()) {
            title = app.appId;
            bool up = true;
            for (char& ch : title) {
                if (up) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                up = ch == ' ' || ch == '-' || ch == '.';
            }
        }
        items.push_back({info.icon.empty() ? app.appId : info.icon, title, info.launch, false, true});
        const std::string id = app.appId;
        items.push_back({app.pinned ? "pin-off" : "pin", app.pinned ? tr.tr("Unpin from taskbar") : tr.tr("Pin to taskbar"),
                         [this, id] { if (env_.togglePin) env_.togglePin(id); }, false, false});
        if (!app.windows.empty()) {
            std::vector<std::string> addresses;
            for (const TaskbarWindow& w : app.windows) addresses.push_back(w.address);
            items.push_back({"dismiss", app.windows.size() > 1 ? tr.tr("Close all windows") : tr.tr("Close window"),
                             [this, addresses] {
                                 for (const std::string& a : addresses) {
                                     if (env_.closeWindow) env_.closeWindow(a);
                                 }
                             },
                             false, false});
        }
    } else {
        return;
    }
    popup_.items = std::move(items);
    openPopup(PopupKind::Menu, partRect(part, index), Clock::now());
}

std::string WaffleBarView::toolTipFor(const Hit& hit) const {
    const auto& tr = kit_.tr();
    switch (hit.part) {
    case Part::Start: return tr.tr("Start");
    case Part::Search: return tr.tr("Search");
    case Part::TaskView: return tr.tr("Task View");
    case Part::Widgets: return tr.tr("Widgets");
    case Part::Time: return state_.tooltipDate;
    case Part::Task: {
        if (hit.index < 0 || hit.index >= static_cast<int>(state_.apps.size())) return {};
        const TaskbarApp& app = state_.apps[hit.index];
        if (!app.windows.empty()) return {};
        const WaffleAppInfo info = env_.appInfo ? env_.appInfo(app.appId) : WaffleAppInfo{};
        return info.name.empty() ? app.appId : info.name;
    }
    case Part::TrayItem:
        if (hit.index >= 0 && hit.index < static_cast<int>(state_.trayPinned.size()) && env_.trayTitle) {
            return env_.trayTitle(*state_.trayPinned[hit.index]);
        }
        return {};
    case Part::System: {
        const std::string sink = state_.audio.sinkMuted
                                     ? tr.tr("Muted")
                                     : std::to_string(static_cast<int>(std::lround(state_.audio.sinkVolume * 100))) + "%";
        std::string text = (state_.network.ethernet ? tr.tr("Network") : tr.tr("Wi-Fi")) + "\n" + tr.tr("Internet access");
        text += "\n" + tr.tr("Speakers") + ": " + sink;
        if (state_.battery.available) {
            text += "\n" + tr.tr("Battery: ") +
                    std::to_string(static_cast<int>(std::lround(state_.battery.percentage * 100))) + "%";
        }
        return text;
    }
    default: return {};
    }
}

WButtonState WaffleBarView::stateOf(const Hit& hit) const {
    if (down_.part == hit.part && down_.index == hit.index && down_.part != Part::None && downButton_ == BTN_LEFT) {
        return WButtonState::Down;
    }
    if (hovered_.part == hit.part && hovered_.index == hit.index && hit.part != Part::None) return WButtonState::Hover;
    return WButtonState::Rest;
}

void WaffleBarView::drawAppButton(cairo_t* cr, FxKey key, const Rect& bg, bool checked, bool multiple, Part part,
                                  int index, const std::function<void(const Rect&)>& icon) {
    const WaffleColors& c = kit_.c();
    const WButtonState st = stateOf({part, index});
    const bool hovered = st != WButtonState::Rest;
    // AcrylicButton.color
    Color color = Color::transparentize(c.bg1, 1);
    if (st == WButtonState::Down) color = c.bg1Active;
    else if (hovered || checked) color = c.bg1Hover;
    const Color border = Color::transparentize(color, (checked || hovered) ? kit_.looks().backgroundTransparency : 0);
    const bool shiny = (hovered && st != WButtonState::Down) || checked;
    if (multiple) {
        kit_.acrylic(cr, key ^ 0x1000, {bg.x, bg.y, bg.w - 5, bg.h}, color, border, shiny);
        cairo_save(cr);
        cairo_rectangle(cr, bg.right() - 3, bg.y, 3, bg.h);
        cairo_clip(cr);
        kit_.acrylic(cr, key, bg, color, border, shiny);
        cairo_restore(cr);
    } else {
        kit_.acrylic(cr, key, bg, color, border, shiny);
    }
    // contentItem.scale: 5/6 while pressed (150 ms in, 200 ms out).
    static const AnimationSpec pressIn{150, 0, {0, 1, 1, 1, 1, 1}};
    static const AnimationSpec pressOut{200, 0, {1, 0, 1, 1, 1, 1}};
    const bool pressed = st == WButtonState::Down && !(part == Part::TaskView && !checked);
    const double scale = kit_.fx().value(fxKey(kFxScale, static_cast<size_t>(part), static_cast<size_t>(index + 1)),
                                         pressed ? 5.0 / 6 : 1, pressed ? pressIn : pressOut);
    const double size = 26 * scale;
    icon({bg.cx() - size / 2, bg.cy() - size / 2, size, size});
}

void WaffleBarView::drawBar(cairo_t* cr, const Layout& l, Clock::time_point now) {
    const WaffleColors& c = kit_.c();
    const double top = barTop();
    cairo_save(cr);
    cairo_translate(cr, 0, top);
    cairo_rectangle(cr, 0, 0, width_, kBarHeight);
    setColor(cr, c.bg0);
    cairo_fill(cr);
    cairo_rectangle(cr, 0, kit_.barAtBottom() ? 0 : kBarHeight - 1, width_, 1);
    setColor(cr, c.bg0Border);
    cairo_fill(cr);

    const bool leftAlign = kit_.leftAlignApps();
    // Widgets
    {
        const Rect& r = l.widgets;
        const Rect bg = leftAlign ? Rect{r.x, 4, r.w - 2, 40} : Rect{r.x + 12, 4, 40, 40};
        drawAppButton(cr, partKey(Part::Widgets, -1), bg, state_.actionCenterOpen, false, Part::Widgets, -1,
                      [&](const Rect& icon) {
                          Rect box = icon;
                          if (leftAlign) box.x = bg.x + 8;
                          kit_.fluentColored(cr, "widgets", box);
                          if (leftAlign) {
                              kit_.drawText(cr, kit_.t("Widgets"), kit_.text(), {box.right() + 6, bg.y, bg.w - 40, bg.h},
                                            c.fg);
                          }
                      });
    }
    // Start, Search, Task View
    {
        const Rect& r = l.start;
        const Rect bg{r.x + (leftAlign ? 12 : 2), 4, 40, 40};
        const bool down = stateOf({Part::Start, -1}) == WButtonState::Down;
        drawAppButton(cr, partKey(Part::Start, -1), bg, state_.startOpen, false, Part::Start, -1, [&](const Rect& icon) {
            kit_.fluentColored(cr, down ? "start-here-pressed" : "start-here", icon);
        });
    }
    drawAppButton(cr, partKey(Part::Search, -1), {l.search.x + 2, 4, 40, 40}, false, false, Part::Search, -1,
                  [&](const Rect& icon) { kit_.fluentColored(cr, "system-search", icon, true); });
    {
        const bool down = stateOf({Part::TaskView, -1}) == WButtonState::Down;
        drawAppButton(cr, partKey(Part::TaskView, -1), {l.taskView.x + 2, 4, 40, 40}, state_.overviewOpen, false,
                      Part::TaskView, -1, [&](const Rect& icon) {
                          kit_.fluentColored(cr, (down && !state_.overviewOpen) ? "task-view-pressed" : "task-view", icon,
                                             true);
                      });
    }
    // Tasks
    for (size_t i = 0; i < l.tasks.size() && i < state_.apps.size(); ++i) {
        const TaskbarApp& app = state_.apps[i];
        const Rect bg{l.tasks[i].x + 2, 4, 40, 40};
        const bool active = std::any_of(app.windows.begin(), app.windows.end(), [](const TaskbarWindow& w) { return w.active; });
        drawAppButton(cr, fxKey(kFxButton, 100, i + 1) ^ std::hash<std::string>{}(app.appId), bg, active,
                      app.windows.size() > 1, Part::Task, static_cast<int>(i),
                      [&](const Rect& icon) { kit_.appIcon(cr, app.appId, icon); });
        // activeIndicator
        const auto& t = waffleTransitions();
        const FxKey k = fxKey(kFxIndicator, i) ^ std::hash<std::string>{}(app.appId);
        const double w = kit_.fx().value(k, active ? 16 : 6, t.enter);
        const double alpha = kit_.fx().value(k ^ 0x55, app.windows.empty() ? 0 : 1, t.opacity);
        const Color col = kit_.fx().color(k ^ 0xaa, active ? c.accent : c.accentUnfocused, t.color);
        if (alpha > 0.001) fillRounded(cr, {bg.cx() - w / 2, bg.bottom() - 1 - 3, w, 3}, 1.5, withAlpha(col, alpha));
    }
    // Tray
    for (size_t i = 0; i < l.tray.size() && i < state_.trayPinned.size(); ++i) {
        const Rect bg{l.tray[i].x, 4, 32, 40};
        const WButtonState st = stateOf({Part::TrayItem, static_cast<int>(i)});
        Color color = Color::transparentize(c.bg1, 1);
        if (st == WButtonState::Down) color = c.bg1Active;
        else if (st == WButtonState::Hover) color = c.bg1Hover;
        kit_.acrylic(cr, partKey(Part::TrayItem, static_cast<int>(i)), bg, color, color, st == WButtonState::Hover);
        if (env_.trayIcon) {
            if (cairo_surface_t* icon = env_.trayIcon(*state_.trayPinned[i], 16 * scale_)) {
                cairo_save(cr);
                cairo_translate(cr, bg.cx() - 8, bg.cy() - 8);
                const double k = 16.0 / std::max(1, cairo_image_surface_get_width(icon));
                cairo_scale(cr, k, k);
                cairo_set_source_surface(cr, icon, 0, 0);
                cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
                cairo_paint(cr);
                cairo_restore(cr);
            }
        }
    }
    if (l.trayOverflow.w > 0) {
        const Rect bg{l.trayOverflow.x, 4, 32, 40};
        const WButtonState st = stateOf({Part::TrayOverflow, -1});
        Color color = Color::transparentize(c.bg1, 1);
        if (st == WButtonState::Down) color = c.bg1Active;
        else if (st == WButtonState::Hover || popup_.kind == PopupKind::Tray) color = c.bg1Hover;
        kit_.acrylic(cr, partKey(Part::TrayOverflow, -1), bg, color, color, st == WButtonState::Hover);
        kit_.fluent(cr, kit_.barAtBottom() ? "chevron-up" : "chevron-down", {bg.cx() - 8, bg.cy() - 8, 16, 16}, c.fg);
    }
    // System
    {
        const Rect bg{l.system.x, 4, l.system.w, 40};
        const WButtonState st = stateOf({Part::System, -1});
        Color color = Color::transparentize(c.bg1, 1);
        if (st == WButtonState::Down) color = c.bg1Active;
        else if (st == WButtonState::Hover || state_.actionCenterOpen) color = c.bg1Hover;
        const bool lit = st == WButtonState::Hover || state_.actionCenterOpen;
        kit_.acrylic(cr, partKey(Part::System, -1), bg,
                     color, Color::transparentize(color, lit ? kit_.looks().backgroundTransparency : 0),
                     (st == WButtonState::Hover) || state_.actionCenterOpen);
        double x = bg.x + 8;
        const auto pair = [&](const std::string& base, const std::string& overlay, bool baseInactive) {
            const Rect box{x, bg.cy() - 10, 20, 20};
            kit_.fluent(cr, base, box, baseInactive ? c.inactiveIcon : c.fg);
            if (!overlay.empty()) kit_.fluent(cr, overlay, box, c.fg);
            x += 24;
        };
        pair("wifi-1", waffleInternetIcon(state_.network), true);
        pair("speaker", waffleVolumeIcon(state_.audio), true);
        if (state_.battery.available) {
            pair(waffleBatteryLevelIcon(state_.battery), waffleBatteryIcon(state_.battery), false);
        }
    }
    // Time
    {
        const Rect& r = l.time;
        const Rect bg{r.x, 4, r.w - 12, 40};
        const WButtonState st = stateOf({Part::Time, -1});
        Color color = Color::transparentize(c.bg1, 1);
        if (st == WButtonState::Down) color = c.bg1Active;
        else if (st == WButtonState::Hover || state_.notificationCenterOpen) color = c.bg1Hover;
        kit_.acrylic(cr, partKey(Part::Time, -1), bg, color, color,
                     st == WButtonState::Hover || state_.notificationCenterOpen);
        const TextStyle style = kit_.text();
        const TextSize ts = kit_.measure(state_.time, style);
        const TextSize ds = kit_.measure(state_.date, style);
        const double tw = std::max(ts.width, ds.width);
        const double content = tw + (state_.silent ? 7 + 18 : 0);
        const double cx = r.x + 12 + (r.w - 34 - content) / 2;
        const double colH = ts.height + ds.height;
        const double cy = bg.cy() - colH / 2;
        kit_.drawTextRight(cr, state_.time, style, {cx, cy, tw, ts.height}, c.fg);
        kit_.drawTextRight(cr, state_.date, style, {cx, cy + ts.height, tw, ds.height}, c.fg);
        if (state_.silent) kit_.fluent(cr, "alert-snooze", {cx + tw + 7, bg.cy() - 9, 18, 18}, c.fg, true);
    }
    cairo_restore(cr);
    (void)now;
}

void WaffleBarView::drawPopup(cairo_t* cr, Clock::time_point now) {
    if (popup_.kind == PopupKind::None) return;
    const WaffleColors& c = kit_.c();
    const Rect box = popupContent();
    if (box.w <= 0) return;
    const double progress = popup_.slide.value(now);
    const double hidden = box.h + kAmbient + kVisualMargin;
    const double offset = (1 - progress) * hidden * (kit_.barAtBottom() ? 1 : -1);
    cairo_save(cr);
    // Clipped at the bar's edge: it slides out from behind the bar.
    if (kit_.barAtBottom()) cairo_rectangle(cr, 0, 0, width_, barTop());
    else cairo_rectangle(cr, 0, kBarHeight, width_, height_ - kBarHeight);
    cairo_clip(cr);
    cairo_translate(cr, 0, offset);
    const Rect r = box;
    if (popup_.kind == PopupKind::ToolTip) {
        kit_.shadow(cr, r, WaffleLooks::radiusMedium);
        fillRounded(cr, r, WaffleLooks::radiusMedium, c.bg1Base);
        strokeRoundedBorder(cr, r, WaffleLooks::radiusMedium, c.bg2Border);
        double y = r.y + 6;
        size_t start = 0;
        const TextStyle style = kit_.text();
        while (start <= popup_.text.size()) {
            const size_t end = popup_.text.find('\n', start);
            const std::string line = popup_.text.substr(start, end == std::string::npos ? std::string::npos : end - start);
            const TextSize t = kit_.measure(line.empty() ? " " : line, style);
            kit_.drawText(cr, line, style, {r.x + 8, y, r.w - 16, t.height}, c.fg);
            y += t.height;
            if (end == std::string::npos) break;
            start = end + 1;
        }
        cairo_restore(cr);
        return;
    }
    kit_.shadow(cr, r, WaffleLooks::radiusLarge);
    fillRounded(cr, r, WaffleLooks::radiusLarge, c.bg1Base);
    if (popup_.kind == PopupKind::Menu) {
        const TextStyle style = kit_.text(WaffleLooks::fontLarge);
        const bool icons = std::any_of(popup_.items.begin(), popup_.items.end(), [](const WaffleMenuItem& m) {
            return !m.icon.empty();
        });
        double y = r.y + kMenuPadding;
        for (size_t i = 0; i < popup_.items.size(); ++i) {
            const WaffleMenuItem& item = popup_.items[i];
            if (item.separator) {
                cairo_rectangle(cr, r.x + kMenuPadding, y + 2, r.w - 2 * kMenuPadding, 1);
                setColor(cr, c.bg0Border);
                cairo_fill(cr);
                y += 5;
                continue;
            }
            const TextSize t = kit_.measure(item.text, style);
            const double h = std::max(t.height, 18.0) + 12 + 4;
            const Rect bg{r.x + kMenuPadding + 2, y + 2, r.w - 2 * kMenuPadding - 4, h - 4};
            const WButtonState st = popupDown_ == static_cast<int>(i)    ? WButtonState::Down
                                    : popupHover_ == static_cast<int>(i) ? WButtonState::Hover
                                                                          : WButtonState::Rest;
            const Color col = kit_.fx().color(fxKey(kFxMenuItem, i), kit_.buttonColor(st, false, Color::transparentize(c.bg1, 1)),
                                              waffleTransitions().color);
            fillRounded(cr, bg, WaffleLooks::radiusMedium, col);
            double tx = bg.x + 10;
            if (icons) {
                const Rect ib{tx, bg.cy() - 9, 18, 18};
                if (!item.icon.empty()) {
                    if (item.appIcon) kit_.appIcon(cr, item.icon, ib);
                    else kit_.fluent(cr, item.icon, ib, c.fg);
                }
                tx += 18 + 12;
            }
            kit_.drawText(cr, item.text, style, {tx, bg.y, bg.right() - 10 - tx, bg.h}, c.fg);
            y += h;
        }
    } else if (popup_.kind == PopupKind::Preview && popup_.app >= 0 && popup_.app < static_cast<int>(state_.apps.size())) {
        cairo_save(cr);
        roundedRect(cr, r, WaffleLooks::radiusLarge);
        cairo_clip(cr);
        double x = r.x;
        const auto& windows = state_.apps[popup_.app].windows;
        for (size_t i = 0; i < windows.size(); ++i) {
            const TaskbarWindow& win = windows[i];
            double pw = kPreviewW, ph = kPreviewH;
            if (win.width > 0 && win.height > 0) {
                const double k = std::min(kPreviewW / win.width, kPreviewH / win.height);
                pw = win.width * k;
                ph = win.height * k;
            }
            const double bw = std::max(pw, 80.0) + 6 + 10;
            const Rect b{x, r.y, bw, r.h};
            const bool hov = popupHover_ == static_cast<int>(i);
            const Color bgc = popupDown_ == static_cast<int>(i) ? c.bg2Active : hov ? c.bg2Hover : Color::transparentize(c.bg2, 1);
            fillRounded(cr, b, WaffleLooks::radiusMedium, kit_.fx().color(fxKey(kFxPreview, i), bgc, waffleTransitions().color));
            // Header: icon, title, close.
            kit_.appIcon(cr, state_.apps[popup_.app].appId, {b.x + 5 + 5, b.y + 5 + 7, 16, 16});
            const double closeW = hov ? 30 + 4 : 0;
            kit_.drawText(cr, win.title, kit_.text(WaffleLooks::fontLarge, WaffleLooks::weightThin),
                          {b.x + 5 + 5 + 16 + 8, b.y + 5, b.w - 10 - 29 - closeW, 30}, c.fg1);
            if (hov) {
                const Rect close{b.right() - 5 - 30, b.y + 5, 30, 30};
                const bool overClose = close.contains(px_, py_ - offset);
                if (overClose) fillRounded(cr, close, WaffleLooks::radiusLarge - 5, c.danger);
                kit_.fluent(cr, "dismiss", {close.cx() - 8, close.cy() - 8, 16, 16}, c.fg);
            }
            const Rect img{b.x + 5 + 3 + (std::max(pw, 80.0) - pw) / 2, b.y + 5 + 30 + 5, pw, ph};
            const auto it = previews_.find(win.address);
            if (it != previews_.end() && it->second) {
                cairo_save(cr);
                cairo_translate(cr, img.x, img.y);
                cairo_scale(cr, img.w / cairo_image_surface_get_width(it->second), img.h / cairo_image_surface_get_height(it->second));
                cairo_set_source_surface(cr, it->second, 0, 0);
                cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
                cairo_paint(cr);
                cairo_restore(cr);
            }
            x += bw + 5;
        }
        cairo_restore(cr);
    } else if (popup_.kind == PopupKind::Tray) {
        const size_t n = state_.trayUnpinned.size();
        const int cols = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(n)))));
        for (size_t i = 0; i < n; ++i) {
            const Rect cell{r.x + 4 + static_cast<double>(i % cols) * 32, r.y + 4 + static_cast<double>(i / cols) * 32, 32, 32};
            if (popupHover_ == static_cast<int>(i)) fillRounded(cr, cell, WaffleLooks::radiusMedium, c.bg2Hover);
            if (env_.trayIcon) {
                if (cairo_surface_t* icon = env_.trayIcon(*state_.trayUnpinned[i], 16 * scale_)) {
                    cairo_save(cr);
                    cairo_translate(cr, cell.cx() - 8, cell.cy() - 8);
                    const double k = 16.0 / std::max(1, cairo_image_surface_get_width(icon));
                    cairo_scale(cr, k, k);
                    cairo_set_source_surface(cr, icon, 0, 0);
                    cairo_paint(cr);
                    cairo_restore(cr);
                }
            }
        }
    }
    cairo_restore(cr);
}

void WaffleBarView::draw(cairo_t* cr, Clock::time_point now) {
    kit_.use(fx_);
    kit_.fx().begin(now);
    // Hover timers.
    if (hovered_.part != Part::None && !hoverTimed_
        && std::chrono::duration<double, std::milli>(now - hoverSince_).count() >= kHoverDelay) {
        hoverTimed_ = true;
        const Rect anchor = partRect(hovered_.part, hovered_.index);
        if (hovered_.part == Part::Task && hovered_.index < static_cast<int>(state_.apps.size())
            && !state_.apps[hovered_.index].windows.empty()) {
            if (popup_.kind == PopupKind::None || popup_.kind == PopupKind::ToolTip || popup_.kind == PopupKind::Preview) {
                showPreview(hovered_.index, anchor);
            }
        } else if (popup_.kind == PopupKind::None) {
            popup_.text = toolTipFor(hovered_);
            if (!popup_.text.empty()) openPopup(PopupKind::ToolTip, anchor, now);
        }
    }
    if (previewTimer_ && std::chrono::duration<double, std::milli>(now - previewLeftAt_).count() >= 250) closePopup(false);
    if (popup_.closing && !popup_.slide.running(now)) closePopup(false);

    drawPopup(cr, now);
    drawBar(cr, layoutBar(), now);
    kit_.fx().end();
}

int WaffleBarView::timeoutMs(Clock::time_point now) const {
    if (fx_.running() || popup_.slide.running(now)) return 0;
    int timeout = -1;
    const auto consider = [&](double ms) {
        const int t = std::max(0, static_cast<int>(std::ceil(ms)));
        if (timeout < 0 || t < timeout) timeout = t;
    };
    if (hovered_.part != Part::None && !hoverTimed_) {
        consider(kHoverDelay - std::chrono::duration<double, std::milli>(now - hoverSince_).count());
    }
    if (previewTimer_) consider(250 - std::chrono::duration<double, std::milli>(now - previewLeftAt_).count());
    if (popup_.closing) consider(0);
    return timeout;
}

void WaffleBarView::pointerMotion(double x, double y) {
    inside_ = true;
    px_ = x;
    py_ = y;
    const Hit hit = hitTest(x, y - barTop());
    if (hit.part != hovered_.part || hit.index != hovered_.index) {
        hovered_ = hit;
        hoverSince_ = Clock::now();
        hoverTimed_ = false;
        if (popup_.kind == PopupKind::ToolTip) closePopup(false);
        // Moving to another task with windows while a preview is shown: show its windows.
        if (popup_.kind == PopupKind::Preview && hit.part == Part::Task && hit.index < static_cast<int>(state_.apps.size())
            && !state_.apps[hit.index].windows.empty()) {
            showPreview(hit.index, partRect(hit.part, hit.index));
        }
    }
    // The popup under the pointer.
    const Rect box = popupContent();
    overPopup_ = popup_.kind != PopupKind::None && popup_.kind != PopupKind::ToolTip
                 && Rect{box.x - kAmbient, std::min(box.y, barTop()) - kAmbient, box.w + 2 * kAmbient,
                         std::abs(barTop() - box.y) + box.h}.contains(x, y)
                 && hit.part == Part::None;
    popupHover_ = -1;
    if (popup_.kind == PopupKind::Menu && box.contains(x, y)) {
        const TextStyle style = kit_.text(WaffleLooks::fontLarge);
        double iy = box.y + kMenuPadding;
        for (size_t i = 0; i < popup_.items.size(); ++i) {
            const WaffleMenuItem& item = popup_.items[i];
            const double h = item.separator ? 5 : std::max(kit_.measure(item.text, style).height, 18.0) + 16;
            if (!item.separator && y >= iy && y < iy + h) popupHover_ = static_cast<int>(i);
            iy += h;
        }
    } else if (popup_.kind == PopupKind::Preview && box.contains(x, y) && popup_.app >= 0
               && popup_.app < static_cast<int>(state_.apps.size())) {
        double bx = box.x;
        const auto& windows = state_.apps[popup_.app].windows;
        for (size_t i = 0; i < windows.size(); ++i) {
            double pw = kPreviewW;
            if (windows[i].width > 0 && windows[i].height > 0) {
                pw = windows[i].width * std::min(kPreviewW / windows[i].width, kPreviewH / windows[i].height);
            }
            const double bw = std::max(pw, 80.0) + 16;
            if (x >= bx && x < bx + bw) popupHover_ = static_cast<int>(i);
            bx += bw + 5;
        }
    } else if (popup_.kind == PopupKind::Tray && box.contains(x, y)) {
        const size_t n = state_.trayUnpinned.size();
        const int cols = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(n)))));
        const int cx = static_cast<int>((x - box.x - 4) / 32);
        const int cy = static_cast<int>((y - box.y - 4) / 32);
        const int i = cy * cols + cx;
        if (cx >= 0 && cx < cols && i >= 0 && i < static_cast<int>(n)) popupHover_ = i;
    }
    // TaskPreview's close timer: neither the tasks nor the popup hovered.
    if (popup_.kind == PopupKind::Preview) {
        const bool overTasks = hit.part == Part::Task;
        if (!overTasks && !overPopup_) {
            if (!previewTimer_) {
                previewTimer_ = true;
                previewLeftAt_ = Clock::now();
            }
        } else {
            previewTimer_ = false;
        }
    }
    needsDraw = true;
}

void WaffleBarView::pointerLeave() {
    inside_ = false;
    px_ = py_ = -1;
    hovered_ = {};
    down_ = {};
    overPopup_ = false;
    popupHover_ = popupDown_ = -1;
    if (popup_.kind == PopupKind::ToolTip) closePopup(false);
    if (popup_.kind == PopupKind::Preview && !previewTimer_) {
        previewTimer_ = true;
        previewLeftAt_ = Clock::now();
    }
    needsDraw = true;
}

void WaffleBarView::press(double x, double y, uint32_t button) {
    down_ = hitTest(x, y - barTop());
    downButton_ = button;
    popupDown_ = popupHover_;
    hoverTimed_ = true;  // the hover timer stops on press
    if (popup_.kind == PopupKind::ToolTip) closePopup(false);
    needsDraw = true;
}

void WaffleBarView::release(double x, double y, uint32_t button) {
    const Hit hit = hitTest(x, y - barTop());
    const Hit was = down_;
    const int popupWas = popupDown_;
    down_ = {};
    popupDown_ = -1;
    needsDraw = true;
    if (button != downButton_) return;
    // The popup.
    if (popupWas >= 0 && popupWas == popupHover_) {
        if (popup_.kind == PopupKind::Menu && popupWas < static_cast<int>(popup_.items.size())) {
            const auto action = popup_.items[popupWas].action;
            closePopup(true);
            if (button == BTN_LEFT && action) action();
        } else if (popup_.kind == PopupKind::Preview && popup_.app >= 0 && popup_.app < static_cast<int>(state_.apps.size())) {
            const auto& windows = state_.apps[popup_.app].windows;
            if (popupWas < static_cast<int>(windows.size())) {
                const std::string address = windows[popupWas].address;
                // The close button of the hovered preview.
                const Rect box = popupContent();
                double bx = box.x;
                for (int i = 0; i < popupWas; ++i) {
                    double pw = kPreviewW;
                    if (windows[i].width > 0 && windows[i].height > 0) {
                        pw = windows[i].width * std::min(kPreviewW / windows[i].width, kPreviewH / windows[i].height);
                    }
                    bx += std::max(pw, 80.0) + 16 + 5;
                }
                double pw = kPreviewW;
                if (windows[popupWas].width > 0 && windows[popupWas].height > 0) {
                    pw = windows[popupWas].width
                         * std::min(kPreviewW / windows[popupWas].width, kPreviewH / windows[popupWas].height);
                }
                const Rect close{bx + std::max(pw, 80.0) + 16 - 5 - 30, box.y + 5, 30, 30};
                if (button == BTN_LEFT && close.contains(x, y)) {
                    if (env_.closeWindow) env_.closeWindow(address);
                } else if (button == BTN_LEFT) {
                    if (env_.focusWindow) env_.focusWindow(address);
                    closePopup(false);
                } else if (button == BTN_MIDDLE) {
                    if (env_.closeWindow) env_.closeWindow(address);
                }
            }
        } else if (popup_.kind == PopupKind::Tray && popupWas < static_cast<int>(state_.trayUnpinned.size())) {
            if (env_.trayClick) env_.trayClick(*state_.trayUnpinned[popupWas], button);
        }
        return;
    }
    if (hit.part == Part::None || hit.part != was.part || hit.index != was.index) return;
    click(hit, button);
}

void WaffleBarView::click(const Hit& hit, uint32_t button) {
    const bool left = button == BTN_LEFT;
    // A menu open elsewhere closes first (its focus grab would take this click).
    if (popup_.kind == PopupKind::Menu || popup_.kind == PopupKind::Tray) {
        const bool same = popup_.kind == PopupKind::Tray && hit.part == Part::TrayOverflow;
        closePopup(false);
        if (same) return;
    }
    switch (hit.part) {
    case Part::Widgets:
    case Part::System:
        if (left && env_.toggleActionCenter) env_.toggleActionCenter();
        break;
    case Part::Start:
        if (left && env_.toggleStart) env_.toggleStart();
        if (button == BTN_RIGHT) openMenuFor(Part::Start, -1);
        break;
    case Part::Search:
        if (left && env_.toggleStart) env_.toggleStart();
        break;
    case Part::TaskView:
        if (left && env_.toggleOverview) env_.toggleOverview();
        break;
    case Part::Time:
        if (left && env_.toggleNotificationCenter) env_.toggleNotificationCenter();
        break;
    case Part::Task: {
        if (hit.index < 0 || hit.index >= static_cast<int>(state_.apps.size())) break;
        const TaskbarApp& app = state_.apps[hit.index];
        if (left) {
            if (app.windows.size() > 1) {
                showPreview(hit.index, partRect(Part::Task, hit.index));
            } else if (app.windows.size() == 1) {
                if (env_.focusWindow) env_.focusWindow(app.windows[0].address);
            } else if (env_.appInfo) {
                const WaffleAppInfo info = env_.appInfo(app.appId);
                if (info.launch) info.launch();
            }
        } else if (button == BTN_MIDDLE) {
            if (env_.appInfo) {
                const WaffleAppInfo info = env_.appInfo(app.appId);
                if (info.launch) info.launch();
            }
        } else if (button == BTN_RIGHT) {
            if (popup_.kind == PopupKind::Preview) closePopup(false);
            openMenuFor(Part::Task, hit.index);
        }
        break;
    }
    case Part::TrayItem:
        if (hit.index >= 0 && hit.index < static_cast<int>(state_.trayPinned.size()) && env_.trayClick) {
            env_.trayClick(*state_.trayPinned[hit.index], button);
        }
        break;
    case Part::TrayOverflow:
        if (left) openPopup(PopupKind::Tray, partRect(Part::TrayOverflow, -1), Clock::now());
        break;
    case Part::None: break;
    }
}

void WaffleBarView::scroll(double, double dy, double steps) {
    if (hovered_.part != Part::System || !env_.volumeStep) return;
    // The volume icon's FocusedScrollMouseArea.
    const Rect r = partRect(Part::System, -1);
    if (px_ < r.x + 8 + 24 || px_ >= r.x + 8 + 48) return;
    const int n = steps != 0 ? static_cast<int>(std::lround(steps)) : (dy > 0 ? 1 : dy < 0 ? -1 : 0);
    if (n != 0) env_.volumeStep(-n);
}

bool WaffleBarView::key(uint32_t keysym, const std::string&, KeyModifiers) {
    if (keysym == XKB_KEY_Escape && popup_.kind != PopupKind::None) {
        closePopup(true);
        return true;
    }
    return false;
}

void WaffleBarView::focusLost() {
    if (popup_.kind == PopupKind::Menu || popup_.kind == PopupKind::Tray) closePopup(true);
}

PreviewRequest WaffleBarView::wantedPreview() const {
    if (popup_.kind != PopupKind::Preview || popup_.app < 0 || popup_.app >= static_cast<int>(state_.apps.size())) return {};
    for (const TaskbarWindow& w : state_.apps[popup_.app].windows) {
        if (previews_.count(w.address) || previewFailed_.count(w.address)) continue;
        double pw = kPreviewW, ph = kPreviewH;
        if (w.width > 0 && w.height > 0) {
            const double k = std::min(kPreviewW / w.width, kPreviewH / w.height);
            pw = std::max(1.0, w.width * k);
            ph = std::max(1.0, w.height * k);
        }
        return {w.address, static_cast<int>(std::lround(pw * scale_)), static_cast<int>(std::lround(ph * scale_))};
    }
    return {};
}

void WaffleBarView::setPreview(const std::string& address, cairo_surface_t* surface) {
    if (popup_.kind != PopupKind::Preview) {
        if (surface) cairo_surface_destroy(surface);
        return;
    }
    if (!surface) {
        previewFailed_[address] = true;
        return;
    }
    auto& slot = previews_[address];
    if (slot) cairo_surface_destroy(slot);
    slot = surface;
    needsDraw = true;
}

}  // namespace codenamemeep
