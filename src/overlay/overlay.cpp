#include "overlay/overlay.h"

#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cctype>
#include <cmath>

#include "foundation/i18n.h"
#include "sidebar/converter.h"
#include "sidebar/convwidgets.h"
#include "overlay/util.h"

namespace codenamemeep {

namespace {

constexpr double kTitleButton = 30;
constexpr double kTitleSpacing = 2;
constexpr double kSliderWidth = 90;
constexpr double kTaskbarPadding = 8;
constexpr double kTaskbarButton = 44;  // 32 px content + Button padding 6
constexpr double kTaskbarButtonSpacing = 4;
constexpr double kTaskbarSpacing = 6;

}  // namespace

const std::vector<OverlayWidgetInfo>& overlayAvailableWidgets() {
    static const std::vector<OverlayWidgetInfo> widgets = {
        {"crosshair", "point_scan"},
        {"floatingImage", "imagesmode"},
        {"recorder", "screen_record"},
        {"resources", "browse_activity"},
        {"notes", "note_stack"},
        {"volumeMixer", "volume_up"},
    };
    return widgets;
}

const OverlayWidgetInfo* overlayWidgetInfo(std::string_view identifier) {
    for (const auto& info : overlayAvailableWidgets()) {
        if (identifier == info.identifier) return &info;
    }
    return nullptr;
}

std::string overlayWidgetTitle(std::string_view identifier) {
    // identifier.replace(/([A-Z])/g, " $1").replace(/^./, toUpperCase)
    std::string out;
    for (char c : identifier) {
        if (std::isupper(static_cast<unsigned char>(c))) out += ' ';
        out += c;
    }
    if (!out.empty()) out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}

// ---------------------------------------------------------------- widget

OverlayWidget::OverlayWidget(OverlayEnv& env, OverlayHost& host, std::string identifier)
    : env_(env), host_(host), identifier_(std::move(identifier)) {
    bumpFdGeneration();
}

void OverlayWidget::bumpFdGeneration() {
    static unsigned counter = 0;
    fdGeneration = ++counter;
}

double OverlayWidget::persistentNumber(const char* key, double fallback) const {
    const json* v = env_.persistent.find("overlay." + identifier_ + "." + key);
    return (v && v->is_number()) ? v->get<double>() : fallback;
}

bool OverlayWidget::persistentBool(const char* key, bool fallback) const {
    const json* v = env_.persistent.find("overlay." + identifier_ + "." + key);
    return (v && v->is_boolean()) ? v->get<bool>() : fallback;
}

void OverlayWidget::setPersistent(const char* key, const json& value) {
    const std::string dotted = "overlay." + identifier_ + "." + key;
    // JSON.stringify writes integral numbers without a fraction.
    json stored = value;
    if (value.is_number_float()) {
        const double v = value.get<double>();
        if (std::isfinite(v) && std::floor(v) == v && std::abs(v) < 9007199254740992.0) {
            stored = static_cast<long long>(v);
        }
    }
    const json* current = env_.persistent.find(dotted);
    if (current && *current == stored) return;
    env_.persistent.set(dotted, stored);
}

// ---------------------------------------------------------------- overlay

Overlay::Overlay(OverlayEnv env, OverlayHost host, Factory factory)
    : env_(env), host_(std::move(host)), factory_(std::move(factory)) {
    zoom_.jump(1);
}

Overlay::~Overlay() = default;

std::vector<std::string> Overlay::openList() const {
    std::vector<std::string> list;
    const json* open = env_.persistent.find("overlay.open");
    if (!open || !open->is_array()) return list;
    for (const auto& item : *open) {
        if (item.is_string()) list.push_back(item.get<std::string>());
    }
    return list;
}

void Overlay::setOpenList(const std::vector<std::string>& list) {
    // Rewrites only the array; unknown identifiers (fpsLimiter) stay as they are.
    json array = json::array();
    for (const auto& id : list) array.push_back(id);
    env_.persistent.set("overlay.open", array);
}

bool Overlay::wantsWindow() const {
    if (open_) return true;
    // OverlayContext.hasPinnedWidgets: a widget in the open list that is pinned.
    for (const auto& id : openList()) {
        if (!overlayWidgetInfo(id)) continue;
        const json* pinned = env_.persistent.find("overlay." + id + ".pinned");
        if (pinned && pinned->is_boolean() && pinned->get<bool>()) return true;
    }
    return false;
}

void Overlay::sync() {
    std::vector<std::string> wanted;
    for (const auto& id : openList()) {
        if (!overlayWidgetInfo(id)) continue;
        if (std::find(wanted.begin(), wanted.end(), id) != wanted.end()) continue;
        const json* pinned = env_.persistent.find("overlay." + id + ".pinned");
        const bool isPinned = pinned && pinned->is_boolean() && pinned->get<bool>();
        if (open_ || isPinned) wanted.push_back(id);
    }
    // Compared with the last request, not with widgets_: an identifier the
    // factory cannot build would otherwise rebuild on every call.
    if (wanted == lastWanted_) return;
    lastWanted_ = wanted;
    std::vector<std::unique_ptr<OverlayWidget>> next;
    next.reserve(wanted.size());
    for (const auto& id : wanted) {
        auto it = std::find_if(widgets_.begin(), widgets_.end(),
                               [&id](const auto& w) { return w && w->identifier() == id; });
        if (it != widgets_.end()) {
            next.push_back(std::move(*it));
        } else if (auto w = factory_ ? factory_(id, env_, host_) : nullptr) {
            w->focusChanged(keyboardFocus_);
            next.push_back(std::move(w));
        }
    }
    widgets_ = std::move(next);
    if (!pressWidget_.empty() && !widget(pressWidget_)) {
        pressKind_ = PressKind::None;
        pressWidget_.clear();
        dragActive_ = resizing_ = false;
    }
    if (!topWidget_.empty() && !widget(topWidget_)) topWidget_.clear();
    markAllDirty();
}

void Overlay::setOpen(bool open) {
    if (open_ == open) return;
    open_ = open;
    // Behaviors on opacity. A window made for this opening starts over in
    // windowShown().
    const Clock::time_point now = Clock::now();
    scrim_.animateTo(open ? 1 : 0, env_.theme.animation.elementMoveFast, now);
    taskbar_.animateTo(open ? 1 : 0, env_.theme.animation.elementMoveFast, now);
    // A press in progress ends with the state change.
    for (auto& w : widgets_) {
        if (pressKind_ == PressKind::Content && w->identifier() == pressWidget_) w->contentCancel();
        w->dragX.reset();
        w->dragY.reset();
        w->resizeW.reset();
        w->resizeH.reset();
    }
    pressKind_ = PressKind::None;
    pressWidget_.clear();
    dragActive_ = resizing_ = false;
    topWidget_.clear();
    sliderPosition_ = -1;
    sync();
    markAllDirty();
}

void Overlay::setScreenSize(double width, double height) {
    if (width <= 0 || height <= 0 || (width == screenW_ && height == screenH_)) return;
    screenW_ = width;
    screenH_ = height;
    markAllDirty();
}

void Overlay::setTime(const std::string& text) {
    if (text == time_) return;
    time_ = text;
    taskbarDirty_ = true;
}

void Overlay::setBattery(bool available, double percentage, bool charging, bool low) {
    if (available == batteryAvailable_ && percentage == batteryPercentage_ && charging == batteryCharging_
        && low == batteryLow_) {
        return;
    }
    batteryAvailable_ = available;
    batteryPercentage_ = percentage;
    batteryCharging_ = charging;
    batteryLow_ = low;
    taskbarDirty_ = true;
}

Overlay::KeyboardMode Overlay::keyboardMode() const {
    if (open_) return KeyboardMode::Exclusive;
    return clickableRegions().empty() ? KeyboardMode::None : KeyboardMode::OnDemand;
}

std::vector<Rect> Overlay::clickableRegions() const {
    std::vector<Rect> regions;
    if (open_) return regions;
    for (const auto& w : widgets_) {
        if (!w->pinned() || w->clickthrough()) continue;
        const Rect c = frameFor(*w).content;
        const double x0 = std::floor(c.x);
        const double y0 = std::floor(c.y);
        regions.push_back({x0, y0, std::ceil(c.right()) - x0, std::ceil(c.bottom()) - y0});
    }
    return regions;
}

std::optional<Rect> Overlay::inputRegionFor(const std::string& key) const {
    if (open_) return std::nullopt;
    const OverlayWidget* w = widget(key);
    if (!w || !w->pinned() || w->clickthrough()) return std::nullopt;
    const Rect c = frameFor(*w).content;
    const double x0 = std::floor(c.x);
    const double y0 = std::floor(c.y);
    return Rect{x0, y0, std::ceil(c.right()) - x0, std::ceil(c.bottom()) - y0};
}

Color Overlay::scrimColor(Clock::time_point now) const {
    const double opacity = std::clamp(scrim_.value(now), 0.0, 1.0);
    if (opacity <= 0 || !env_.config.getBool("overlay.darkenScreen", true)) return {0, 0, 0, 0};
    return withAlpha(env_.theme.color("colScrim"), opacity);
}

void Overlay::windowShown(Clock::time_point now) {
    zoom_.jump(env_.config.getBool("overlay.openingZoomAnimation", true) ? 1.08 : 1);
    zoom_.animateTo(1, env_.theme.animation.elementMoveEnter, now);
    scrim_.jump(0);
    if (open_) scrim_.animateTo(1, env_.theme.animation.elementMoveFast, now);
    taskbar_.jump(open_ ? 1 : 0);  // an initial value, no Behavior
}

OverlayWidget* Overlay::widget(std::string_view identifier) const {
    for (const auto& w : widgets_) {
        if (w->identifier() == identifier) return w.get();
    }
    return nullptr;
}

// ---------------------------------------------------------------- layout

Overlay::TaskbarLayout Overlay::taskbarLayout() const {
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    TaskbarLayout l;
    const auto& infos = overlayAvailableWidgets();
    const double count = static_cast<double>(infos.size());
    const double rowW = count * kTaskbarButton + (count - 1) * kTaskbarButtonSpacing;
    const TextStyle timeStyle{theme.fontFamily.numbers, 22, theme.variableAxes.numbers};
    const double timeW = cell(textWidth(time_, timeStyle));
    const double timeH = textHeight(m, timeStyle);
    // RowLayout: Row, Separator, TimeWidget (margins 8/6)[, Separator, BatteryWidget (6/6)].
    double contentW = rowW + kTaskbarSpacing + 1 + kTaskbarSpacing + 8 + timeW + 6;
    l.battery = batteryAvailable_;
    const std::string batteryIcon = batteryCharging_ ? "bolt" : "battery_android_full";
    const TextStyle batteryIconStyle = materialSymbol(theme, 24, 1);
    const TextStyle batteryTextStyle{theme.fontFamily.numbers, 18, theme.variableAxes.numbers};
    const std::string batteryText = std::to_string(static_cast<long long>(jsRound(batteryPercentage_ * 100))) + "%";
    double batteryIconW = 0;
    double batteryTextW = 0;
    double batteryW = 0;
    if (l.battery) {
        batteryIconW = symbolWidth(batteryIcon, batteryIconStyle);
        batteryTextW = textWidth(batteryText, batteryTextStyle);
        batteryW = cell(batteryIconW + 2 + batteryTextW);
        contentW += kTaskbarSpacing + 1 + kTaskbarSpacing + 6 + batteryW + 6;
    }
    const double w = contentW + kTaskbarPadding * 2;
    const double h = kTaskbarButton + kTaskbarPadding * 2;
    l.rect = {(screenW_ - w) / 2, kOverlayTaskbarTop, w, h};
    l.buttonRadius = theme.rounding.large - (h - kTaskbarButton) / 2;
    const double rowY = l.rect.y + kTaskbarPadding;
    double x = l.rect.x + kTaskbarPadding;
    const TextStyle iconStyle = materialSymbol(theme, 24, 0);
    for (const auto& info : infos) {
        const Rect b{x, rowY, kTaskbarButton, kTaskbarButton};
        l.buttons.push_back(b);
        const double iw = symbolWidth(info.symbol, iconStyle);
        const double ih = textHeight(m, iconStyle);
        l.buttonIcons.push_back({b.x + qtCenterOffset(b.w, iw), b.y + qtCenterOffset(b.h, ih), iw, ih});
        x += kTaskbarButton + kTaskbarButtonSpacing;
    }
    x = l.rect.x + kTaskbarPadding + rowW + kTaskbarSpacing;
    l.separator1 = {x, rowY + 10, 1, kTaskbarButton - 20};
    x += 1 + kTaskbarSpacing + 8;
    l.time = {x, rowY + jsRound((kTaskbarButton - timeH) / 2), timeW, timeH};
    x += timeW + 6;
    if (l.battery) {
        x += kTaskbarSpacing;
        l.separator2 = {x, rowY + 10, 1, kTaskbarButton - 20};
        x += 1 + kTaskbarSpacing + 6;
        const double iconH = textHeight(m, batteryIconStyle);
        const double textH = textHeight(m, batteryTextStyle);
        const double rowH = std::max(iconH, textH);
        const double by = rowY + jsRound((kTaskbarButton - rowH) / 2);
        l.batteryIcon = {x, by + jsRound((rowH - iconH) / 2), batteryIconW, iconH};
        l.batteryText = {x + batteryIconW + 2, by + jsRound((rowH - textH) / 2), batteryTextW, textH};
    }
    return l;
}

OverlayFrame Overlay::frameFor(const OverlayWidget& w) const {
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    const OverlayWidget::Traits t = w.traits();
    const OverlayWidgetInfo* info = overlayWidgetInfo(w.identifier());
    const std::string symbol = info ? info->symbol : "widgets";
    OverlayFrame f;

    const double x = w.dragX.value_or(jsRound(w.persistentNumber("x")));
    const double y = w.dragY.value_or(jsRound(w.persistentNumber("y")));
    const double contentW = w.resizeW.value_or(std::max(w.persistentNumber("width"), w.minimumWidth()));
    const double contentH = w.resizeH.value_or(std::max(w.persistentNumber("height"), w.minimumHeight()));

    // Title bar RowLayout (spacing 2): symbol (margins 6/4), title (fill),
    // [opacity Row], [center], [clickability], pin, close.
    const TextStyle iconStyle = materialSymbol(theme, 20, 0);
    const double iconW = symbolWidth(symbol, iconStyle);
    const double iconH = textHeight(m, iconStyle);
    const std::string title = w.title();
    const TextStyle titleStyle = styledText(theme, title, theme.pixelSize.small);
    const double titleW = cell(textWidth(title, titleStyle));
    const double titleH = textHeight(m, titleStyle);
    f.sliderShown = t.showTransparencySlider && open_;
    const TextStyle opacityStyle = materialSymbol(theme, 18, 0);
    const double opacityW = symbolWidth("opacity", opacityStyle);
    const double opacityH = textHeight(m, opacityStyle);
    const double sliderRowW = cell(opacityW + 4 + kSliderWidth);

    struct Spec {
        OverlayTitleButton kind;
        const char* icon;
        bool toggled;
    };
    std::vector<Spec> specs;
    if (t.showCenterButton) specs.push_back({OverlayTitleButton::Center, "recenter", false});
    if (w.pinned() && t.showClickabilityButton) {
        specs.push_back({OverlayTitleButton::Clickability, "mouse", !w.clickthrough()});
    }
    specs.push_back({OverlayTitleButton::Pin, "keep", w.pinned()});
    specs.push_back({OverlayTitleButton::Close, "close", false});

    const double items = 2 + (f.sliderShown ? 1 : 0) + static_cast<double>(specs.size());
    const double fixedW = 6 + cell(iconW) + 4 + (f.sliderShown ? sliderRowW : 0)
                        + kTitleButton * static_cast<double>(specs.size()) + kTitleSpacing * (items - 1);
    const double rowW = fixedW + titleW;
    const double rowH = std::max({iconH, titleH, kTitleButton, f.sliderShown ? kXsSliderHeight : 0.0});
    const double titleBarW = rowW + kOverlayPadding * 2;
    const double titleBarH = rowH + kOverlayPadding * 2;
    const double margin = t.fancyBorders ? kOverlayPadding : 0;

    const double colW = std::max(titleBarW, contentW + margin * 2);
    const double colH = titleBarH + contentH + margin - 1;  // topMargin: -border.width
    f.widget = {x, y, colW + kOverlayResizeMargin * 2, colH + kOverlayResizeMargin * 2};
    f.border = {x + kOverlayResizeMargin, y + kOverlayResizeMargin, colW, colH};
    f.titleBar = {f.border.x, f.border.y, colW, titleBarH};
    const Rect row{f.titleBar.x + kOverlayPadding, f.titleBar.y + kOverlayPadding, colW - kOverlayPadding * 2, rowH};
    const auto vcenter = [&row](double h) { return row.y + jsRound((row.h - h) / 2); };
    const double titleFill = std::max(0.0, row.w - fixedW);

    double cx = row.x + 6;
    f.icon = {cx, vcenter(iconH), iconW, iconH};
    cx += cell(iconW) + 4 + kTitleSpacing;
    f.title = {cx, vcenter(titleH), titleFill, titleH};
    cx += titleFill + kTitleSpacing;
    if (f.sliderShown) {
        f.sliderIcon = {cx, vcenter(opacityH), opacityW, opacityH};
        f.slider = {cx + opacityW + 4, vcenter(kXsSliderHeight), kSliderWidth, kXsSliderHeight};
        cx += sliderRowW + kTitleSpacing;
    }
    const TextStyle buttonIconStyle = materialSymbol(theme, 20, 0);
    for (const Spec& s : specs) {
        OverlayFrame::Button b;
        b.kind = s.kind;
        b.icon = s.icon;
        b.toggled = s.toggled;
        b.rect = {cx, vcenter(kTitleButton), kTitleButton, kTitleButton};
        const double iw = symbolWidth(s.icon, buttonIconStyle);
        const double ih = textHeight(m, buttonIconStyle);
        b.iconBox = {b.rect.x + qtCenterOffset(kTitleButton, iw), b.rect.y + qtCenterOffset(kTitleButton, ih), iw, ih};
        f.buttons.push_back(b);
        cx += kTitleButton + kTitleSpacing;
    }
    f.content = {f.border.x + margin, f.titleBar.bottom() - 1, colW - margin * 2, colH - titleBarH + 1 - margin};
    return f;
}

double Overlay::textWidth(const std::string& text, const TextStyle& style) const {
    constexpr size_t kWidthCacheSize = 64;
    std::string key = style.family;
    key += '\x1f';
    key += std::to_string(style.pixelSize);
    key += '\x1f';
    key += style.variations;
    key += '\x1f';
    key += text;
    for (const auto& [k, v] : widthCache_) {
        if (k == key) return v;
    }
    const double width = env_.measurer.naturalWidth(text, style);
    if (widthCache_.size() >= kWidthCacheSize) widthCache_.erase(widthCache_.begin());
    widthCache_.emplace_back(std::move(key), width);
    return width;
}

double Overlay::symbolWidth(const std::string& icon, const TextStyle& style) const {
    // qtSymbolWidth: one 26.6 unit under the natural width.
    return std::max(0.0, textWidth(icon, style) - 1.0 / 64);
}

void Overlay::layoutAll() {
    for (auto& w : widgets_) {
        w->screenWidth = screenW_;
        w->screenHeight = screenH_;
        w->frame = frameFor(*w);
    }
}

Rect Overlay::partRect(const OverlayWidget& w) const {
    Rect r = w.frame.widget;
    if (pressKind_ == PressKind::Slider && pressWidget_ == w.identifier()) {
        // Room for the slider's tooltip above the title bar.
        r.x -= 40;
        r.y -= 40;
        r.w += 80;
        r.h += 40;
    }
    if (const std::optional<Rect> popup = w.popupRect()) {
        const double left = std::min(r.x, popup->x - 20);
        const double top = std::min(r.y, popup->y - 20);
        const double right = std::max(r.right(), popup->right() + 20);  // room for the shadow
        const double bottom = std::max(r.bottom(), popup->bottom() + 20);
        r = {left, top, right - left, bottom - top};
    }
    if (const std::optional<ToolTipGeometry> tip = toolTipGeometry(w)) {
        const double left = std::min(r.x, tip->popup.x);
        const double top = std::min(r.y, tip->popup.y);
        const double right = std::max(r.right(), tip->popup.right());
        const double bottom = std::max(r.bottom(), tip->popup.bottom());
        r = {left, top, right - left, bottom - top};
    }
    const double x0 = std::floor(r.x);
    const double y0 = std::floor(r.y);
    return {x0, y0, std::ceil(r.right()) - x0, std::ceil(r.bottom()) - y0};
}

std::optional<OverlayToolTip> Overlay::toolTipFor(const OverlayWidget& w) const {
    if (hoverWidget_ != w.identifier()) return std::nullopt;
    if (pressKind_ == PressKind::Slider) return std::nullopt;
    if (open_ && hoverTitleButton_ >= 0 && hoverTitleButton_ < static_cast<int>(w.frame.buttons.size())) {
        const OverlayFrame::Button& b = w.frame.buttons[static_cast<size_t>(hoverTitleButton_)];
        const char* text = "";
        switch (b.kind) {
            case OverlayTitleButton::Center: text = "Center"; break;
            case OverlayTitleButton::Clickability: text = "Clickable when pinned"; break;
            case OverlayTitleButton::Pin: text = "Pin"; break;
            case OverlayTitleButton::Close: text = "Close"; break;
        }
        return OverlayToolTip{text, b.rect};
    }
    if (!contentReceivesInput(w)) return std::nullopt;
    std::optional<OverlayToolTip> tip = w.contentToolTip();
    if (tip && tip->text.empty()) return std::nullopt;
    return tip;
}

std::optional<ToolTipGeometry> Overlay::toolTipGeometry(const OverlayWidget& w) const {
    const std::optional<OverlayToolTip> tip = toolTipFor(w);
    if (!tip) return std::nullopt;
    const TextStyle style = toolTipTextStyle(env_.theme);
    const double width = std::ceil(textWidth(tip->text, style) - 1e-6);
    const double height = std::ceil(env_.measurer.measure(tip->text, style).height - 1e-6);
    return layoutToolTip(width, height, tip->anchor, {0, 0, screenW_, screenH_});
}

Overlay::Part Overlay::widgetPart(const OverlayWidget& w) const {
    Part p;
    p.key = w.identifier();
    p.rect = partRect(w);
    p.opacity = widgetOpacity(w);
    p.dirty = w.redrawRequested || w.contentRedrawRequested;
    p.contentOnly = !w.redrawRequested && w.contentRedrawRequested;
    p.content = w.frame.content;
    return p;
}

std::vector<Overlay::Part> Overlay::parts() {
    layoutAll();
    std::vector<Part> list;
    if (open_ || taskbar_.running(Clock::now())) {
        const Rect t = taskbarLayout().rect;
        const double x0 = std::floor(t.x);
        const double y0 = std::floor(t.y);
        Part taskbar;
        taskbar.key = "taskbar";
        taskbar.rect = {x0, y0, std::ceil(t.right()) - x0, std::ceil(t.bottom()) - y0};
        taskbar.dirty = taskbarDirty_;
        list.push_back(std::move(taskbar));
    }
    const OverlayWidget* top = topWidget_.empty() ? nullptr : widget(topWidget_);
    for (const auto& w : widgets_) {
        if (w.get() == top) continue;
        list.push_back(widgetPart(*w));
    }
    if (top) list.push_back(widgetPart(*top));
    return list;
}

void Overlay::markClean(const std::string& key) {
    if (key == "taskbar") {
        // The next frame callback draws the next step.
        taskbarDirty_ = taskbarFx_.running() || taskbar_.running(taskbarFx_.now());
        return;
    }
    if (OverlayWidget* w = widget(key)) {
        w->redrawRequested = w->animating();
        w->contentRedrawRequested = false;
    }
}

void Overlay::markAllDirty() {
    taskbarDirty_ = true;
    for (auto& w : widgets_) w->redrawRequested = true;
}

double Overlay::widgetOpacity(const OverlayWidget& w) const {
    if (open_ || w.traits().fixedOpacity || !w.clickthrough()) return 1;
    return env_.config.getDouble("overlay.clickthroughOpacity", 0.8);
}

bool Overlay::contentReceivesInput(const OverlayWidget& w) const {
    return open_ || (w.pinned() && !w.clickthrough());
}

// ---------------------------------------------------------------- actions

void Overlay::savePosition(OverlayWidget& w, double x, double y, double width, double height) {
    w.setPersistent("x", jsRound(x));
    w.setPersistent("y", jsRound(y));
    w.setPersistent("width", jsRound(width));
    w.setPersistent("height", jsRound(height));
}

void Overlay::toggleWidget(const std::string& identifier) {
    std::vector<std::string> list = openList();
    if (std::find(list.begin(), list.end(), identifier) != list.end()) {
        list.erase(std::remove(list.begin(), list.end(), identifier), list.end());
    } else {
        list.push_back(identifier);
    }
    setOpenList(list);
    sync();
    markAllDirty();
}

void Overlay::closeWidget(const std::string& identifier) {
    std::vector<std::string> list = openList();
    list.erase(std::remove(list.begin(), list.end(), identifier), list.end());
    setOpenList(list);
    sync();
    markAllDirty();
}

void Overlay::centerWidget(const std::string& identifier) {
    OverlayWidget* w = widget(identifier);
    if (!w) return;
    const OverlayFrame f = frameFor(*w);
    const double targetX = (screenW_ - f.border.w) / 2 - kOverlayResizeMargin;
    const double targetY = (screenH_ - f.content.h) / 2 - f.titleBar.h + 1 - kOverlayResizeMargin;
    savePosition(*w, targetX, targetY, w->resizeW.value_or(std::max(w->persistentNumber("width"), w->minimumWidth())),
                 w->resizeH.value_or(std::max(w->persistentNumber("height"), w->minimumHeight())));
    markAllDirty();
}

void Overlay::togglePinned(const std::string& identifier) {
    if (OverlayWidget* w = widget(identifier)) {
        w->setPersistent("pinned", !w->pinned());
        markAllDirty();
    }
}

void Overlay::toggleClickthrough(const std::string& identifier) {
    if (OverlayWidget* w = widget(identifier)) {
        w->setPersistent("clickthrough", !w->clickthrough());
        markAllDirty();
    }
}

// ---------------------------------------------------------------- input

OverlayWidget* Overlay::widgetAt(double x, double y) const {
    for (auto it = widgets_.rbegin(); it != widgets_.rend(); ++it) {
        if (!contentReceivesInput(**it)) continue;
        if (const std::optional<Rect> popup = (*it)->popupRect(); popup && popup->contains(x, y)) return it->get();
    }
    if (!topWidget_.empty()) {
        if (OverlayWidget* top = widget(topWidget_); top && top->frame.widget.contains(x, y)) return top;
    }
    for (auto it = widgets_.rbegin(); it != widgets_.rend(); ++it) {
        const OverlayWidget& w = **it;
        if (open_) {
            if (w.frame.widget.contains(x, y)) return it->get();
        } else if (contentReceivesInput(w) && w.frame.content.contains(x, y)) {
            return it->get();
        }
    }
    return nullptr;
}

void Overlay::updateHover() {
    int taskbar = -1;
    std::string hoverWidget;
    int titleButton = -1;
    if (pointerInside_) {
        OverlayWidget* w = widgetAt(pointerX_, pointerY_);
        if (w) {
            hoverWidget = w->identifier();
            if (open_) {
                for (size_t i = 0; i < w->frame.buttons.size(); ++i) {
                    if (w->frame.buttons[i].rect.contains(pointerX_, pointerY_)) titleButton = static_cast<int>(i);
                }
            }
        } else if (open_) {
            const TaskbarLayout t = taskbarLayout();
            for (size_t i = 0; i < t.buttons.size(); ++i) {
                if (t.buttons[i].contains(pointerX_, pointerY_)) taskbar = static_cast<int>(i);
            }
        }
    }
    if (taskbar != hoverTaskbarButton_) {
        hoverTaskbarButton_ = taskbar;
        taskbarDirty_ = true;
    }
    if (hoverWidget != hoverWidget_ || titleButton != hoverTitleButton_) {
        if (OverlayWidget* old = widget(hoverWidget_)) {
            old->requestRedraw();
            old->contentHover(pointerX_, pointerY_, false);
        }
        if (OverlayWidget* now = widget(hoverWidget)) now->requestRedraw();
        hoverWidget_ = hoverWidget;
        hoverTitleButton_ = titleButton;
    }
    if (OverlayWidget* w = widget(hoverWidget_)) {
        const std::optional<Rect> popup = w->popupRect();
        const bool inside = (w->frame.content.contains(pointerX_, pointerY_) ||
                             (popup && popup->contains(pointerX_, pointerY_))) &&
                            contentReceivesInput(*w);
        w->contentHover(pointerX_, pointerY_, inside);
    }
}

void Overlay::pointerMotion(double x, double y) {
    layoutAll();
    pointerInside_ = true;
    pointerX_ = x;
    pointerY_ = y;
    OverlayWidget* pressed = pressWidget_.empty() ? nullptr : widget(pressWidget_);
    if (pressed && pressKind_ == PressKind::Slider) {
        const double position = std::clamp(xsSliderPositionAt(pressed->frame.slider, x), 0.0, 1.0);
        sliderPosition_ = position;
        pressed->setContentOpacity(position);  // onMoved: root.contentOpacity = value
        pressed->requestRedraw();
        return;
    }
    if (pressed && pressKind_ == PressKind::Content) {
        pressed->contentMotion(x, y);
        return;
    }
    if (pressed && pressKind_ == PressKind::Widget && open_) {
        const double dx = x - pressX_;
        const double dy = y - pressY_;
        if (!dragActive_ && (std::abs(dx) > kOverlayDragThreshold || std::abs(dy) > kOverlayDragThreshold)) {
            // The DragHandler takes the grab from a title bar button.
            dragActive_ = true;
            pressIndex_ = -1;
            topWidget_ = pressed->identifier();
        }
        if (dragActive_) {
            if (resizing_) {
                const double pw = pressed->persistentNumber("width");
                const double ph = pressed->persistentNumber("height");
                const double px = pressed->persistentNumber("x");
                const double py = pressed->persistentNumber("y");
                const double w = std::max(pw + dx * resizeDirX_, pressed->minimumWidth());
                const double h = std::max(ph + dy * resizeDirY_, pressed->minimumHeight());
                pressed->resizeW = w;
                pressed->resizeH = h;
                const bool negX = resizeDirX_ == -1;
                const bool negY = resizeDirY_ == -1;
                const double wantedX = px + (negX ? dx : 0);
                const double wantedY = py + (negY ? dy : 0);
                pressed->dragX = negX ? std::min(wantedX, px + pw - w) : wantedX;
                pressed->dragY = negY ? std::min(wantedY, py + ph - h) : wantedY;
            } else {
                pressed->dragX = pressWidgetX_ + dx;
                pressed->dragY = pressWidgetY_ + dy;
            }
            pressed->requestRedraw();
        }
        return;
    }
    updateHover();
}

void Overlay::pointerLeave() {
    pointerInside_ = false;
    pointerX_ = pointerY_ = -1;
    if (pressKind_ == PressKind::None) updateHover();
}

void Overlay::press(double x, double y, uint32_t button) {
    const bool idle = pressKind_ == PressKind::None;
    pressImpl(x, y, button);
    if (!idle) return;
    // Whatever took this press took the focus from the content items of the
    // other widgets (and from this one, unless its content took the press).
    for (auto& w : widgets_) {
        if (pressKind_ == PressKind::Content && w->identifier() == pressWidget_) continue;
        w->pressedElsewhere();
    }
}

void Overlay::pressImpl(double x, double y, uint32_t button) {
    layoutAll();
    pointerInside_ = true;
    pointerX_ = x;
    pointerY_ = y;
    if (pressKind_ != PressKind::None) return;  // one press at a time
    pressButton_ = button;
    pressX_ = x;
    pressY_ = y;
    for (auto& w : widgets_) {
        w->pressX = x;
        w->pressY = y;
    }
    pressIndex_ = -1;
    dragActive_ = resizing_ = false;
    OverlayWidget* w = widgetAt(x, y);
    if (w) {
        pressWidget_ = w->identifier();
        const OverlayFrame& f = w->frame;
        if (const std::optional<Rect> popup = w->popupRect(); popup && popup->contains(x, y)) {
            if (w->contentPress(x, y, button)) pressKind_ = PressKind::Content;
            else pressWidget_.clear();
            markAllDirty();
            return;
        }
        if (!open_) {
            // Pinned and clickable: only the contentItem takes input.
            if (w->contentPress(x, y, button)) pressKind_ = PressKind::Content;
            else pressWidget_.clear();
            markAllDirty();
            return;
        }
        pressWidgetX_ = f.widget.x;
        pressWidgetY_ = f.widget.y;
        const double lx = x - f.widget.x;
        const double ly = y - f.widget.y;
        const bool inner = kOverlayResizeMargin < lx && lx < f.widget.w - kOverlayResizeMargin
                        && kOverlayResizeMargin < ly && ly < f.widget.h - kOverlayResizeMargin;
        const auto dirX = [&](double v) {
            return v < kOverlayResizeMargin ? -1 : (v > f.widget.w - kOverlayResizeMargin ? 1 : 0);
        };
        const auto dirY = [&](double v) {
            return v < kOverlayResizeMargin ? -1 : (v > f.widget.h - kOverlayResizeMargin ? 1 : 0);
        };
        if (!inner) {
            // The root MouseArea (left button) starts a resize; the
            // DragHandler (left/right) drags otherwise.
            if (button == kOverlayLeftButton && w->traits().resizable) {
                resizing_ = true;
                resizeDirX_ = dirX(lx);
                resizeDirY_ = dirY(ly);
                if (resizeDirY_ != 0 && resizeDirX_ == 0) resizeDirX_ = lx < f.widget.w / 2 ? -1 : 1;
                else if (resizeDirX_ != 0 && resizeDirY_ == 0) resizeDirY_ = ly < f.widget.h / 2 ? -1 : 1;
            }
            pressKind_ = (button == kOverlayLeftButton || button == kOverlayRightButton) ? PressKind::Widget
                                                                                          : PressKind::None;
            if (pressKind_ == PressKind::None) pressWidget_.clear();
            return;
        }
        if (f.titleBar.contains(x, y)) {
            for (size_t i = 0; i < f.buttons.size(); ++i) {
                if (f.buttons[i].rect.contains(x, y)) pressIndex_ = static_cast<int>(i);
            }
            if (pressIndex_ < 0 && f.sliderShown && button == kOverlayLeftButton && f.slider.contains(x, y)) {
                pressKind_ = PressKind::Slider;
                sliderPosition_ = std::clamp(xsSliderPositionAt(f.slider, x), 0.0, 1.0);
                w->setContentOpacity(sliderPosition_);
                w->requestRedraw();
                return;
            }
        } else if (f.content.contains(x, y) && w->contentPress(x, y, button)) {
            pressKind_ = PressKind::Content;
            markAllDirty();
            return;
        }
        pressKind_ = (button == kOverlayLeftButton || button == kOverlayRightButton || pressIndex_ >= 0)
                         ? PressKind::Widget
                         : PressKind::None;
        if (pressKind_ == PressKind::None) pressWidget_.clear();
        w->requestRedraw();
        return;
    }
    pressWidget_.clear();
    if (!open_) return;
    const TaskbarLayout t = taskbarLayout();
    for (size_t i = 0; i < t.buttons.size(); ++i) {
        if (!t.buttons[i].contains(x, y)) continue;
        pressKind_ = PressKind::TaskbarButton;
        pressIndex_ = static_cast<int>(i);
        taskbarDirty_ = true;
        // altAction runs on the right-button press: OverlayContext.requestCenter.
        if (button == kOverlayRightButton) centerWidget(overlayAvailableWidgets()[i].identifier);
        return;
    }
    // The taskbar Rectangle takes no input: the WidgetCanvas behind it does.
    pressKind_ = button == kOverlayLeftButton ? PressKind::Canvas : PressKind::None;
}

void Overlay::release(double x, double y, uint32_t button) {
    layoutAll();
    if (pressKind_ == PressKind::None || button != pressButton_) return;
    const PressKind kind = pressKind_;
    pressKind_ = PressKind::None;
    OverlayWidget* w = pressWidget_.empty() ? nullptr : widget(pressWidget_);
    const std::string id = pressWidget_;
    pressWidget_.clear();
    switch (kind) {
    case PressKind::Canvas:
        if (button == kOverlayLeftButton) setOpen(false);  // WidgetCanvas.onClicked
        break;
    case PressKind::TaskbarButton: {
        const TaskbarLayout t = taskbarLayout();
        const size_t i = static_cast<size_t>(pressIndex_);
        if (button == kOverlayLeftButton && i < t.buttons.size() && t.buttons[i].contains(x, y)) {
            toggleWidget(overlayAvailableWidgets()[i].identifier);
        }
        taskbarDirty_ = true;
        break;
    }
    case PressKind::Slider:
        sliderPosition_ = -1;
        if (w) w->requestRedraw();
        break;
    case PressKind::Content:
        if (w) w->contentRelease(x, y, button);
        break;
    case PressKind::Widget:
        if (!w) break;
        if (dragActive_) {
            const double wx = w->dragX.value_or(w->frame.widget.x);
            const double wy = w->dragY.value_or(w->frame.widget.y);
            const double cw = w->resizeW.value_or(std::max(w->persistentNumber("width"), w->minimumWidth()));
            const double ch = w->resizeH.value_or(std::max(w->persistentNumber("height"), w->minimumHeight()));
            savePosition(*w, wx, wy, cw, ch);
            w->dragX.reset();
            w->dragY.reset();
            w->resizeW.reset();
            w->resizeH.reset();
        } else if (pressIndex_ >= 0 && button == kOverlayLeftButton
                   && static_cast<size_t>(pressIndex_) < w->frame.buttons.size()
                   && w->frame.buttons[static_cast<size_t>(pressIndex_)].rect.contains(x, y)) {
            switch (w->frame.buttons[static_cast<size_t>(pressIndex_)].kind) {
            case OverlayTitleButton::Center: centerWidget(id); break;
            case OverlayTitleButton::Clickability: toggleClickthrough(id); break;
            case OverlayTitleButton::Pin: togglePinned(id); break;
            case OverlayTitleButton::Close: closeWidget(id); break;
            }
        }
        break;
    case PressKind::TaskbarBackground:
    case PressKind::None:
        break;
    }
    dragActive_ = resizing_ = false;
    pressIndex_ = -1;
    topWidget_.clear();
    markAllDirty();
    layoutAll();
    updateHover();
}

void Overlay::wheel(double x, double y, double dy, bool isWheel) {
    layoutAll();
    OverlayWidget* w = widgetAt(x, y);
    const std::optional<Rect> popup = w ? w->popupRect() : std::nullopt;
    if (!w || !contentReceivesInput(*w) || !(w->frame.content.contains(x, y) || (popup && popup->contains(x, y)))) {
        return;
    }
    if (w->contentWheel(x, y, dy, isWheel)) markAllDirty();
}

bool Overlay::key(uint32_t sym, const std::string& text, KeyModifiers mods) {
    for (auto& w : widgets_) {
        if (w->key(sym, text, mods)) {
            w->requestRedraw();
            return true;
        }
    }
    if (open_ && sym == XKB_KEY_Escape) {
        setOpen(false);  // OverlayContent: Esc closes
        return true;
    }
    return false;
}

void Overlay::setKeyboardFocus(bool focused) {
    if (keyboardFocus_ == focused) return;
    keyboardFocus_ = focused;
    for (auto& w : widgets_) w->focusChanged(focused);
}

// ---------------------------------------------------------------- services

void Overlay::configChanged() {
    for (auto& w : widgets_) w->configChanged();
    markAllDirty();
}

int Overlay::timeoutMs(Clock::time_point now) const {
    int timeout = -1;
    for (const auto& w : widgets_) {
        const int ms = w->timeoutMs(now);
        if (ms >= 0 && (timeout < 0 || ms < timeout)) timeout = ms;
    }
    return timeout;
}

void Overlay::paste(const std::string& text) {
    for (auto& w : widgets_) w->paste(text);
}

void Overlay::resourcesSampled() {
    for (auto& w : widgets_) w->resourcesSampled();
}

void Overlay::audioChanged() {
    for (auto& w : widgets_) w->audioChanged();
}

void Overlay::tick(Clock::time_point now) {
    for (auto& w : widgets_) {
        if (w->tick(now)) w->contentRedrawRequested = true;
    }
}

void Overlay::appendPollFds(std::vector<pollfd>& fds) const {
    fdSlots_.clear();
    for (const auto& w : widgets_) {
        const size_t before = fds.size();
        w->appendPollFds(fds);
        if (fds.size() > before) fdSlots_.push_back({w.get(), w->fdGeneration, fds.size() - before});
    }
}

void Overlay::dispatch(const std::vector<pollfd>& fds, size_t index) {
    // Input handled since appendPollFds() may have freed a widget or
    // restarted its job: those slots are skipped.
    const std::vector<FdSlots> slots = std::move(fdSlots_);
    fdSlots_.clear();
    for (const FdSlots& slot : slots) {
        const auto it = std::find_if(widgets_.begin(), widgets_.end(),
                                     [&slot](const auto& w) { return w.get() == slot.widget; });
        if (it == widgets_.end() || (*it)->fdGeneration != slot.generation || index + slot.count > fds.size()) {
            index += slot.count;
            continue;
        }
        size_t i = index;
        if ((*it)->dispatch(fds, i)) markAllDirty();
        index += slot.count;
    }
}

}  // namespace codenamemeep
