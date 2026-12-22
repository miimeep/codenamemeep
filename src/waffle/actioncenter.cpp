#include "waffle/actioncenter.h"

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cmath>

namespace codenamemeep {

namespace {

constexpr double kVisualMargin = 12;
constexpr double kPaneGap = 12;
constexpr double kMediaHeight = 176;
constexpr double kTogglePadding = 22;
constexpr double kToggleW = 96;
constexpr double kToggleH = 48 + 36;
constexpr double kToggleSpacing = 12;
constexpr int kColumns = 3;
constexpr int kRows = 2;
constexpr double kSliderRow = 40;
constexpr double kFooter = 47;

enum AcFx : unsigned { kFxToggle = 1, kFxButton, kFxSlider, kFxSun };

}  // namespace

WaffleToggleLook waffleToggleLook(const std::string& type, const WaffleToggleState& s) {
    if (type == "antiFlashbang") return {"flash-off", true, false};
    if (type == "bluetooth") {
        return {s.bluetooth.connected ? "bluetooth-connected" : s.bluetooth.enabled ? "bluetooth" : "bluetooth-disabled", true,
                true};
    }
    if (type == "cloudflareWarp") return {"cloudflare", false, false};
    if (type == "colorPicker") return {"eyedropper", false, false};
    if (type == "darkMode") return {"dark-theme", false, false};
    if (type == "easyEffects") return {"device-eq", false, false};
    if (type == "gameMode") return {"games", false, false};
    if (type == "idleInhibitor") return {"drink-coffee", false, false};
    if (type == "mic") return {s.audio.sourceMuted ? "mic-off" : "mic", true, false};
    if (type == "musicRecognition") return {"music-note-2", false, false};
    if (type == "network") {
        // WIcons.internetIcon
        std::string icon = "wifi-warning";
        if (s.network.ethernet) icon = "ethernet";
        else if (s.network.wifiEnabled && s.network.wifiStatus == "connected") {
            icon = s.network.strength > 75 ? "wifi-1" : s.network.strength > 50 ? "wifi-2" : s.network.strength > 25 ? "wifi-3" : "wifi-4";
        } else if (s.network.wifiStatus == "disconnected" || s.network.wifiStatus == "disabled") icon = "wifi-off";
        else if (s.network.wifiEnabled) icon = "wifi-1";
        return {icon, true, true};
    }
    if (type == "nightLight") return {s.nightLight ? "weather-moon" : "weather-moon-off", true, false};
    if (type == "notifications") return {s.silent ? "alert-snooze" : "alert", false, false};
    if (type == "onScreenKeyboard") return {s.osk ? "keyboard-dock" : "keyboard", false, false};
    if (type == "powerProfile") {
        if (s.powerProfile == "power-saver") return {"leaf-two", false, false};
        if (s.powerProfile == "performance") return {"fire", false, false};
        return {"flash-on", false, false};
    }
    if (type == "screenSnip") return {"cut", false, false};
    return {"apps", false, false};
}

ActionCenterView::ActionCenterView(WaffleKit& kit, Env env) : kit_(kit), env_(std::move(env)) {
    slide_.jump(0);
    slide_.animateTo(1, waffleTransitions().open, Clock::now());
}

void ActionCenterView::beginClose() {
    if (closing_) return;
    closing_ = true;
    slide_.animateTo(0, waffleTransitions().close, Clock::now());
    needsDraw = true;
}

int ActionCenterView::pages() const {
    const size_t n = env_.toggleTypes ? env_.toggleTypes().size() : 0;
    return std::max(1, static_cast<int>((n + kColumns * kRows - 1) / (kColumns * kRows)));
}

double ActionCenterView::mediaHeight() const {
    const MprisPlayer* p = env_.player ? env_.player() : nullptr;
    return p ? kMediaHeight + 2 + kPaneGap : 0;
}

double ActionCenterView::mainHeight() const {
    const double toggles = kTogglePadding * 2 + kRows * kToggleH + (kRows - 1) * kToggleSpacing;
    const double sliders = 18 + kSliderRow * 2 + 12 + 14;
    return 1 + toggles + 1 + sliders + 1 + kFooter + 1;
}

double ActionCenterView::contentHeight() const {
    return mediaHeight() + mainHeight();
}

PanelLayer ActionCenterView::layer() const {
    PanelLayer l;
    l.layer = PanelLayer::Layer::Top;
    l.anchor = (kit_.barAtBottom() ? 2u : 1u) | 8u;
    l.width = static_cast<int>(kWidth + kVisualMargin * 2);
    l.height = static_cast<int>(std::ceil(contentHeight() + kVisualMargin * 2));
    l.keyboard = PanelLayer::Keyboard::OnDemand;
    l.inputEverywhere = true;
    l.focusGrab = !closing_;
    return l;
}

void ActionCenterView::setSize(double width, double height) {
    width_ = width;
    height_ = height;
    needsDraw = true;
}

const ActionCenterView::Target* ActionCenterView::targetAt(double x, double y) const {
    for (auto it = targets_.rbegin(); it != targets_.rend(); ++it) {
        if (it->rect.contains(x, y)) return &*it;
    }
    return nullptr;
}

WButtonState ActionCenterView::stateOf(const Target& t) const {
    if (!inside_ || targetAt(px_, py_) != &t) return WButtonState::Rest;
    if (pressed_ && downButton_ == BTN_LEFT && t.rect.contains(downX_, downY_)) return WButtonState::Down;
    return WButtonState::Hover;
}

void ActionCenterView::drawMedia(cairo_t* cr, const Rect& r, const MprisPlayer& player) {
    const WaffleColors& c = kit_.c();
    cairo_rectangle(cr, r.x, r.y, r.w, r.h);
    setColor(cr, c.bgPanelBody);
    cairo_fill(cr);
    const double x = r.x + 23, w = r.w - 46;
    double y = r.y + 16;
    const auto [appName, appIcon] = env_.playerApp ? env_.playerApp(player) : std::pair<std::string, std::string>{};
    if (!appIcon.empty()) kit_.appIcon(cr, appIcon, {x, y, 20, 20});
    else kit_.fluent(cr, "music-note-2", {x, y, 20, 20}, c.fg);
    kit_.drawText(cr, appName.empty() ? kit_.t("Media") : appName, kit_.text(), {x + 28, y, w - 28, 20}, c.fg);
    y += 20 + 25;
    const std::string title = cleanMusicTitle(player.title);
    const TextStyle titleStyle = kit_.text(WaffleLooks::fontLarge, WaffleLooks::weightStrong);
    const double th = kit_.measure("Ag", titleStyle).height;
    kit_.drawText(cr, title.empty() ? kit_.t("Unknown Title") : title, titleStyle, {x, y, w, th}, c.fg);
    const double ah = kit_.measure("Ag", kit_.text()).height;
    kit_.drawText(cr, player.artist.empty() ? kit_.t("Unknown Artist") : player.artist, kit_.text(), {x, y + th, w, ah}, c.fg);
    y += th + ah + 25;
    // ControlButtonsRow: three 40 px buttons, spacing 26, centred.
    const double rowW = 40 * 3 + 26 * 2;
    const double bx = r.cx() - rowW / 2;
    const bool playing = player.isPlaying();
    const struct {
        Target::Kind kind;
        const char* icon;
        bool enabled;
    } buttons[] = {
        {Target::Kind::MediaPrev, "previous", player.canGoPrevious()},
        {Target::Kind::MediaPlay, playing ? "pause" : "play", player.canTogglePlaying()},
        {Target::Kind::MediaNext, "next", player.canGoNext()},
    };
    for (size_t i = 0; i < 3; ++i) {
        const Rect b{bx + static_cast<double>(i) * 66, y, 40, 40};
        targets_.push_back({buttons[i].enabled ? buttons[i].kind : Target::Kind::None, -1, b});
        const WButtonState st = buttons[i].enabled ? stateOf(targets_.back()) : WButtonState::Rest;
        fillRounded(cr, b, WaffleLooks::radiusMedium, kit_.buttonColor(st, false, Color::transparentize(c.bg1, 1)));
        kit_.fluent(cr, buttons[i].icon, {b.cx() - 10, b.cy() - 10, 20, 20}, buttons[i].enabled ? c.fg : c.subfg,
                    true);
    }
}

void ActionCenterView::drawMain(cairo_t* cr, const Rect& r) {
    const WaffleColors& c = kit_.c();
    const auto& t = waffleTransitions();
    // MainPageBodyToggles
    const double togglesH = kTogglePadding * 2 + kRows * kToggleH + (kRows - 1) * kToggleSpacing;
    const Rect body{r.x, r.y, r.w, togglesH};
    cairo_rectangle(cr, body.x, body.y, body.w, body.h);
    setColor(cr, c.bgPanelBody);
    cairo_fill(cr);
    const std::vector<std::string> types = env_.toggleTypes ? env_.toggleTypes() : std::vector<std::string>{};
    const int pageCount = pages();
    page_ = std::clamp(page_, 0, pageCount - 1);
    const WaffleToggleState state = env_.state ? env_.state() : WaffleToggleState{};
    const double gridX = body.x + kTogglePadding;
    const size_t first = static_cast<size_t>(page_) * kColumns * kRows;
    for (size_t i = first; i < types.size() && i < first + kColumns * kRows; ++i) {
        const size_t k = i - first;
        const double tx = gridX + static_cast<double>(k % kColumns) * (kToggleW + kToggleSpacing);
        const double ty = body.y + kTogglePadding + static_cast<double>(k / kColumns) * (kToggleH + kToggleSpacing);
        const QuickToggle model = env_.toggle ? env_.toggle(types[i]) : QuickToggle{};
        const WaffleToggleLook look = waffleToggleLook(types[i], state);
        const bool on = model.toggled;
        const Rect box{tx, ty, kToggleW, 48};
        const double split = look.hasMenu ? std::round(box.w / 2) : box.w;
        const Rect mainR{box.x, box.y, split, box.h};
        const Rect menuR{box.x + split, box.y, box.w - split, box.h};
        targets_.push_back({Target::Kind::ToggleMain, static_cast<int>(i), mainR});
        const WButtonState mainSt = stateOf(targets_.back());
        WButtonState menuSt = WButtonState::Rest;
        if (look.hasMenu) {
            targets_.push_back({Target::Kind::ToggleMenu, static_cast<int>(i), menuR});
            menuSt = stateOf(targets_.back());
        }
        const Color rest = on ? c.accent : c.bg2;
        const auto colorFor = [&](WButtonState st) {
            if (st == WButtonState::Down) return on ? c.accentActive : c.bg2Active;
            if (st == WButtonState::Hover) return on ? c.accentHover : c.bg2Hover;
            return rest;
        };
        const Color border = on ? c.accentHover : c.bg2Border;
        const FxKey key = fxKey(kFxToggle, i);
        // backgroundOpacity 0.8 on each fragment, over the AcrylicRectangle.
        kit_.acrylic(cr, key, box, rest, border, false);
        cairo_save(cr);
        cairo_rectangle(cr, mainR.x, mainR.y, mainR.w, mainR.h);
        cairo_clip(cr);
        fillRounded(cr, box, WaffleLooks::radiusMedium,
                    withAlpha(kit_.fx().color(key ^ 1, colorFor(mainSt), t.color), 0.8 * colorFor(mainSt).a));
        cairo_restore(cr);
        if (look.hasMenu) {
            cairo_save(cr);
            cairo_rectangle(cr, menuR.x, menuR.y, menuR.w, menuR.h);
            cairo_clip(cr);
            fillRounded(cr, box, WaffleLooks::radiusMedium,
                        withAlpha(kit_.fx().color(key ^ 2, colorFor(menuSt), t.color), 0.8 * colorFor(menuSt).a));
            cairo_restore(cr);
            cairo_rectangle(cr, menuR.x, menuR.y, 1, menuR.h);
            setColor(cr, border);
            cairo_fill(cr);
        }
        strokeRoundedBorder(cr, box, WaffleLooks::radiusMedium, border);
        const Color fg = on ? c.accentFg : c.fg1;
        kit_.fluent(cr, look.icon, {mainR.cx() - 9, mainR.cy() - 9, 18, 18}, fg, on);
        if (look.hasMenu) kit_.fluent(cr, "chevron-right", {menuR.cx() - 9, menuR.cy() - 9, 18, 18}, fg);
        std::string name = model.name;
        if (look.nameIsStatus && !model.status.empty()) name = model.status;
        kit_.drawText(cr, name, kit_.text(), {tx, ty + 48, kToggleW, 36}, c.fg, HAlign::Center);
    }
    // The page indicator: a column of dots at the right.
    if (pageCount > 1) {
        const double ix = body.right() - kTogglePadding / 2 - 2;
        const double total = pageCount * 6 + (pageCount - 1) * 6;
        double iy = body.cy() - total / 2;
        for (int p = 0; p < pageCount; ++p) {
            const Rect dot{ix - 3, iy, 6, 6};
            targets_.push_back({Target::Kind::Page, p, {dot.x - 6, dot.y - 3, 18, 12}});
            fillRounded(cr, p == page_ ? Rect{ix - 2, iy - 2, 4, 10} : Rect{ix - 1.5, iy + 1.5, 3, 3}, 2,
                        p == page_ ? c.fg : c.subfg);
            iy += 12;
        }
    }
    double y = body.bottom();
    cairo_rectangle(cr, r.x, y, r.w, 1);
    setColor(cr, c.bg1Border);
    cairo_fill(cr);
    y += 1;
    // MainPageBodySliders
    const double slidersH = 18 + kSliderRow * 2 + 12 + 14;
    cairo_rectangle(cr, r.x, y, r.w, slidersH);
    setColor(cr, c.bgPanelBody);
    cairo_fill(cr);
    const double sx = r.x + 12, sw = r.w - 24;
    {
        const double row = y + 18;
        const double b = env_.brightness ? env_.brightness() : -1;
        const double v = kit_.fx().value(fxKey(kFxSun), std::max(0.0, b), t.resize);
        kit_.fluent(cr, "weather-sunny", {sx + 20 - 10 * (0.8 + v * 0.2), row + 20 - 10 * (0.8 + v * 0.2), 20 * (0.8 + v * 0.2),
                                          20 * (0.8 + v * 0.2)},
                    b < 0 ? c.subfg : c.fg, false, v * 180);
        const Rect track{sx + 40 + 4, row, sw - 88, kSliderRow};
        targets_.push_back({b < 0 ? Target::Kind::None : Target::Kind::BrightnessSlider, -1, track});
        const bool active = dragKind_ == Target::Kind::BrightnessSlider;
        kit_.slider(cr, fxKey(kFxSlider, 1), track, std::max(0.0, b), stateOf(targets_.back()) != WButtonState::Rest || active,
                    active);
    }
    {
        const double row = y + 18 + kSliderRow + 12;
        const AudioInfo audio = env_.audio ? env_.audio() : AudioInfo{};
        const Rect mute{sx, row, 40, 40};
        targets_.push_back({Target::Kind::Mute, -1, mute});
        fillRounded(cr, mute, WaffleLooks::radiusMedium, kit_.buttonColor(stateOf(targets_.back()), false,
                                                                          Color::transparentize(c.bg1, 1)));
        const std::string icon = audio.sinkMuted ? "speaker-mute" : audio.sinkVolume <= 0 ? "speaker-none"
                                 : audio.sinkVolume < 0.5                                   ? "speaker-1"
                                                                                            : "speaker";
        kit_.fluent(cr, icon, {mute.cx() - 10, mute.cy() - 10, 20, 20}, c.fg);
        const Rect track{sx + 40 + 4, row, sw - 88, kSliderRow};
        targets_.push_back({Target::Kind::VolumeSlider, -1, track});
        const bool active = dragKind_ == Target::Kind::VolumeSlider;
        kit_.slider(cr, fxKey(kFxSlider, 2), track, audio.sinkVolume, stateOf(targets_.back()) != WButtonState::Rest || active,
                    active);
        const Rect mixer{sx + sw - 40, row, 40, 40};
        targets_.push_back({Target::Kind::Mixer, -1, mixer});
        fillRounded(cr, mixer, WaffleLooks::radiusMedium, kit_.buttonColor(stateOf(targets_.back()), false,
                                                                           Color::transparentize(c.bg1, 1)));
        kit_.fluent(cr, "options", {mixer.cx() - 14.5, mixer.cy() - 9, 18, 18}, c.fg);
        kit_.fluent(cr, "chevron-right", {mixer.cx() + 2.5, mixer.cy() - 6, 12, 12}, c.fg);
    }
    y += slidersH;
    kit_.separator(cr, r.x, y, r.w);
    y += 1;
    // MainPageFooter
    const Rect footer{r.x, y, r.w, kFooter};
    cairo_rectangle(cr, footer.x, footer.y, footer.w, footer.h);
    setColor(cr, c.bgPanelFooter);
    cairo_fill(cr);
    const BatteryInfo battery = env_.battery ? env_.battery() : BatteryInfo{};
    if (battery.available) {
        const std::string pct = std::to_string(static_cast<int>(std::lround(battery.percentage * 100))) + "%";
        const double tw = kit_.measure(pct, kit_.text()).width;
        const Rect b{footer.x + 12, footer.cy() - 16, 16 + 4 + tw + 16, 32};
        targets_.push_back({Target::Kind::Battery, -1, b});
        fillRounded(cr, b, WaffleLooks::radiusMedium,
                    kit_.buttonColor(stateOf(targets_.back()), false, Color::transparentize(c.bg1, 1)));
        const int level = static_cast<int>(std::ceil(battery.percentage * 10));
        const Rect ib{b.x + 8, b.cy() - 8, 16, 16};
        kit_.fluent(cr, level > 9 ? "battery-full" : "battery-" + std::to_string(std::max(0, level)), ib, c.fg);
        std::string overlay = battery.charging ? "battery-charge" : battery.percentage <= 0.1 ? "battery-warning"
                              : battery.percentage >= 0.9                                     ? "battery-full"
                                                                                              : "battery-0";
        kit_.fluent(cr, overlay, ib, c.fg);
        kit_.drawText(cr, pct, kit_.text(), {ib.right() + 4, b.y, tw + 2, b.h}, c.fg);
    }
    const Rect settings{footer.right() - 12 - 32, footer.cy() - 16, 32, 32};
    targets_.push_back({Target::Kind::Settings, -1, settings});
    fillRounded(cr, settings, WaffleLooks::radiusMedium,
                kit_.buttonColor(stateOf(targets_.back()), false, Color::transparentize(c.bg1, 1)));
    kit_.fluent(cr, "settings", {settings.cx() - 8, settings.cy() - 8, 16, 16}, c.fg);
}

void ActionCenterView::draw(cairo_t* cr, Clock::time_point now) {
    kit_.use(fx_);
    kit_.fx().begin(now);
    targets_.clear();
    const double p = slide_.value(now);
    const bool bottom = kit_.barAtBottom();
    const double h = contentHeight();
    const double hidden = h + kVisualMargin;
    const double top = bottom ? height_ - kVisualMargin - h + (1 - p) * hidden : kVisualMargin - (1 - p) * hidden;
    double y = top;
    if (const MprisPlayer* player = env_.player ? env_.player() : nullptr) {
        const Rect pane{kVisualMargin, y, kWidth, kMediaHeight + 2};
        kit_.paneBegin(cr, pane);
        drawMedia(cr, {pane.x + 1, pane.y + 1, pane.w - 2, pane.h - 2}, *player);
        kit_.paneEnd(cr);
        strokeRoundedBorder(cr, pane, WaffleLooks::radiusLarge, kit_.c().bg2Border);
        y += pane.h + kPaneGap;
    }
    const Rect pane{kVisualMargin, y, kWidth, mainHeight()};
    kit_.paneBegin(cr, pane);
    drawMain(cr, {pane.x + 1, pane.y + 1, pane.w - 2, pane.h - 2});
    kit_.paneEnd(cr);
    strokeRoundedBorder(cr, pane, WaffleLooks::radiusLarge, kit_.c().bg2Border);
    kit_.fx().end();
}

int ActionCenterView::timeoutMs(Clock::time_point now) const {
    return slide_.running(now) || fx_.running() ? 0 : -1;
}

void ActionCenterView::dragSlider(const Target& t, double x) {
    const double v = std::clamp((x - t.rect.x) / std::max(1.0, t.rect.w), 0.0, 1.0);
    if (t.kind == Target::Kind::BrightnessSlider && env_.setBrightness) env_.setBrightness(v);
    if (t.kind == Target::Kind::VolumeSlider && env_.setVolume) env_.setVolume(v);
}

void ActionCenterView::pointerMotion(double x, double y) {
    inside_ = true;
    px_ = x;
    py_ = y;
    if (dragKind_ != Target::Kind::None) dragSlider({dragKind_, -1, dragRect_}, x);
    needsDraw = true;
}

void ActionCenterView::pointerLeave() {
    inside_ = false;
    px_ = py_ = -1;
    pressed_ = false;
    dragKind_ = Target::Kind::None;
    needsDraw = true;
}

void ActionCenterView::press(double x, double y, uint32_t button) {
    pressed_ = true;
    downX_ = x;
    downY_ = y;
    downButton_ = button;
    if (button == BTN_LEFT) {
        if (const Target* t = targetAt(x, y);
            t && (t->kind == Target::Kind::BrightnessSlider || t->kind == Target::Kind::VolumeSlider)) {
            dragKind_ = t->kind;
            dragRect_ = t->rect;
            dragSlider(*t, x);
        }
    }
    needsDraw = true;
}

void ActionCenterView::release(double x, double y, uint32_t button) {
    const bool was = pressed_ && button == downButton_;
    pressed_ = false;
    needsDraw = true;
    if (dragKind_ != Target::Kind::None) {
        dragKind_ = Target::Kind::None;
        return;
    }
    if (!was) return;
    const Target* down = targetAt(downX_, downY_);
    const Target* up = targetAt(x, y);
    if (!up || up != down) {
        // The transparent margin around the panes: it closes.
        if (!up && env_.close) {
            const double h = contentHeight();
            const double top = kit_.barAtBottom() ? height_ - kVisualMargin - h : kVisualMargin;
            if (!Rect{kVisualMargin, top, kWidth, h}.contains(x, y)) env_.close();
        }
        return;
    }
    activate(*up, button);
}

void ActionCenterView::activate(const Target& t, uint32_t button) {
    const bool left = button == BTN_LEFT;
    const std::vector<std::string> types = env_.toggleTypes ? env_.toggleTypes() : std::vector<std::string>{};
    switch (t.kind) {
    case Target::Kind::ToggleMain:
    case Target::Kind::ToggleMenu: {
        if (t.index < 0 || t.index >= static_cast<int>(types.size()) || !env_.toggle) break;
        const QuickToggle model = env_.toggle(types[static_cast<size_t>(t.index)]);
        if (t.kind == Target::Kind::ToggleMenu || button == BTN_RIGHT) {
            if (model.alt) model.alt();
        } else if (left && model.action) {
            model.action();
        }
        break;
    }
    case Target::Kind::Page:
        if (left) page_ = t.index;
        break;
    case Target::Kind::Mute:
        if (left && env_.toggleMute) env_.toggleMute();
        break;
    case Target::Kind::Mixer:
        if (left && env_.openMixer) env_.openMixer();
        break;
    case Target::Kind::Settings:
        if (left && env_.openSettings) env_.openSettings();
        break;
    case Target::Kind::MediaPrev:
        if (left && env_.media) env_.media(-1);
        break;
    case Target::Kind::MediaPlay:
        if (left && env_.media) env_.media(0);
        break;
    case Target::Kind::MediaNext:
        if (left && env_.media) env_.media(1);
        break;
    case Target::Kind::Battery:
    case Target::Kind::BrightnessSlider:
    case Target::Kind::VolumeSlider:
    case Target::Kind::None:
        break;
    }
    needsDraw = true;
}

void ActionCenterView::scroll(double, double dy, double steps) {
    const Target* t = targetAt(px_, py_);
    const int n = steps != 0 ? static_cast<int>(std::lround(steps)) : (dy > 0 ? 1 : dy < 0 ? -1 : 0);
    if (n == 0) return;
    if (t && t->kind == Target::Kind::VolumeSlider && env_.setVolume && env_.audio) {
        env_.setVolume(std::clamp(env_.audio().sinkVolume - n * 0.05, 0.0, 1.0));
    } else if (t && t->kind == Target::Kind::BrightnessSlider && env_.setBrightness && env_.brightness) {
        env_.setBrightness(std::clamp(env_.brightness() - n * 0.05, 0.0, 1.0));
    } else {
        // The toggles' wheel: the next page.
        const double togglesTop = (kit_.barAtBottom() ? height_ - kVisualMargin - contentHeight() : kVisualMargin) + mediaHeight();
        const double togglesH = kTogglePadding * 2 + kRows * kToggleH + (kRows - 1) * kToggleSpacing;
        if (py_ >= togglesTop && py_ < togglesTop + togglesH) page_ = std::clamp(page_ + (n > 0 ? 1 : -1), 0, pages() - 1);
    }
    needsDraw = true;
}

bool ActionCenterView::key(uint32_t keysym, const std::string&, KeyModifiers) {
    if (keysym == XKB_KEY_Escape) {
        if (env_.close) env_.close();
        return true;
    }
    return false;
}

void ActionCenterView::focusLost() {
    if (env_.close) env_.close();
}

}  // namespace codenamemeep
