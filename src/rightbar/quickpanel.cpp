#include "foundation/paths.h"
#include "rightbar/quickpanel.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <numeric>

#include "rightbar/toggleservice.h"
#include "sidebar/convwidgets.h"
#include "services/apps.h"

namespace codenamemeep {

namespace {

constexpr double kSpacing = 6;
constexpr double kPadding = 6;
constexpr double kCell = 56;
constexpr double kEditSpacing = 12;
constexpr double kSliderHeight = 39;  // the handle's

enum FxPart : size_t { kWidth, kExtra, kOpacity, kRadius, kColor, kInnerRadius, kInnerColor, kState, kIconFill };

size_t typeIndex(const std::string& type) {
    const auto& types = quickToggleTypes();
    return static_cast<size_t>(std::find(types.begin(), types.end(), type) - types.begin());
}

double rowsHeight(size_t rows) {
    return rows ? static_cast<double>(rows) * kCell + static_cast<double>(rows - 1) * kSpacing : 0;
}

}  // namespace

const std::vector<std::string>& quickToggleTypes() {
    static const std::vector<std::string> types = {
        "network",      "bluetooth",   "idleInhibitor",    "easyEffects", "nightLight", "darkMode",
        "cloudflareWarp", "gameMode",  "screenSnip",       "colorPicker", "onScreenKeyboard", "mic",
        "audio",        "notifications", "powerProfile",   "musicRecognition", "antiFlashbang"};
    return types;
}

std::vector<std::vector<QuickToggleSpec>> quickToggleRows(const std::vector<QuickToggleSpec>& toggles, int columns) {
    std::vector<std::vector<QuickToggleSpec>> rows;
    int total = 0;
    for (const QuickToggleSpec& t : toggles) {
        if (rows.empty() || total + t.size > columns) {
            rows.emplace_back();
            total = 0;
        }
        rows.back().push_back(t);
        total += t.size;
    }
    return rows;
}

void drawQuickToggleButton(PanelUi& ui, FxKey id, const Rect& rect, const std::string& icon, bool toggled, Zone zone,
                           const std::function<void(const Rect&, const Color&)>& drawIcon) {
    const Theme& theme = ui.theme;
    const bool down = ui.down(id);
    const bool hovered = ui.hovered(id);
    const Color rest = toggled ? theme.color("colPrimary") : withAlpha(theme.color("colLayer1Hover"), 0);
    const Color target = down      ? theme.color(toggled ? "colPrimaryActive" : "colLayer1Active")
                         : hovered ? theme.color(toggled ? "colPrimaryHover" : "colLayer1Hover")
                                   : rest;
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    const double radius = down ? theme.rounding.small : zone.alt && toggled ? theme.rounding.normal : 20.0;
    fillRounded(ui.cr, rect, ui.fx.value(fxKey(kRightToggleFx, id >> 24, 100 + kRadius + (id & 0xfff) * 16), radius, fast),
                ui.fx.color(fxKey(kRightToggleFx, id >> 24, 100 + kColor + (id & 0xfff) * 16), target, fast));
    const Color fg = ui.fx.color(fxKey(kRightToggleFx, id >> 24, 100 + kState + (id & 0xfff) * 16),
                                 toggled ? theme.m3("m3onPrimary") : theme.color("colOnLayer1"), fast);
    if (drawIcon) drawIcon(rect, fg);
    else drawSymbol(ui.cr, icon, theme, 22, rect, fg, 0,
                    ui.fx.value(fxKey(kRightToggleFx, id >> 24, 100 + kIconFill + (id & 0xfff) * 16), toggled ? 1 : 0, fast));
    zone.id = id;
    zone.rect = rect;
    ui.add(std::move(zone));
}

QuickPanel::QuickPanel(PanelUi& ui, RightEnv& env, std::function<void(RightDialog)> openDialog)
    : ui_(ui), env_(env), openDialog_(std::move(openDialog)) {
    if (!android()) {
        std::ifstream in(env_.iconsDir / "cloudflare-dns-symbolic.svg");
        warpIcon_.parse({std::istreambuf_iterator<char>(in), {}});
    }
}

bool QuickPanel::android() const {
    return env_.config.getString("sidebar.quickToggles.style", "android") == "android";
}

int QuickPanel::columns() const {
    return std::clamp(env_.config.getInt("sidebar.quickToggles.android.columns", 5), 1, 20);
}

std::vector<QuickToggleSpec> QuickPanel::used() const {
    std::vector<QuickToggleSpec> out;
    const json* list = env_.config.find("sidebar.quickToggles.android.toggles");
    if (!list || !list->is_array()) return out;
    for (size_t i = 0; i < list->size(); ++i) {
        const json& t = (*list)[i];
        if (!t.is_object()) continue;
        QuickToggleSpec spec;
        spec.type = t.value("type", json()).is_string() ? t["type"].get<std::string>() : "";
        const json size = t.value("size", json(1));
        spec.size = std::clamp(size.is_number() ? size.get<int>() : 1, 1, columns());
        spec.index = static_cast<int>(i);
        if (typeIndex(spec.type) >= quickToggleTypes().size()) continue;
        if (spec.type == "powerProfile" && env_.toggles.powerProfile().empty()) continue;  // a desktop
        out.push_back(std::move(spec));
    }
    return out;
}

std::vector<QuickToggleSpec> QuickPanel::unused(const std::vector<QuickToggleSpec>& taken) const {
    std::vector<QuickToggleSpec> out;
    for (const std::string& type : quickToggleTypes()) {
        if (type == "powerProfile" && env_.toggles.powerProfile().empty()) continue;
        if (std::none_of(taken.begin(), taken.end(), [&](const QuickToggleSpec& t) { return t.type == type; })) {
            out.push_back({type, 1, -1});
        }
    }
    return out;
}

std::vector<std::string> QuickPanel::classicTypes() const {
    std::vector<std::string> types{"network"};
    if (toggle("bluetooth").available) types.push_back("bluetooth");
    for (const char* type : {"nightLight", "gameMode", "idleInhibitor"}) types.push_back(type);
    if (env_.toggles.easyEffectsAvailable()) types.push_back("easyEffects");
    if (env_.toggles.warpAvailable()) types.push_back("cloudflareWarp");
    return types;
}

std::vector<std::string> QuickPanel::shownTypes() const {
    if (!android()) return {"nightLight", "gameMode", "easyEffects", "cloudflareWarp"};
    if (editMode) {
        std::vector<std::string> all = quickToggleTypes();
        if (env_.toggles.powerProfile().empty()) std::erase(all, "powerProfile");
        return all;
    }
    std::vector<std::string> types;
    for (const QuickToggleSpec& t : used()) types.push_back(t.type);
    return types;
}

QuickToggle QuickPanel::toggle(const std::string& type) const {
    QuickToggle t;
    const auto& tr = ui_;
    ToggleService& service = env_.toggles;
    const auto dialog = [this](RightDialog d) { return [this, d] { openDialog_(d); }; };
    if (type == "network") {
        const std::string name = env_.wifi.networkName();
        t.name = tr.tr("Internet");
        t.status = name;
        t.tooltip = tr.tr("%1 | Right-click to configure", name);
        t.icon = networkMaterialSymbol(env_.network);
        t.toggled = env_.network.wifiStatus != "disabled";
        t.action = [this] { env_.wifi.enable(!env_.network.wifiEnabled); };
        t.alt = dialog(RightDialog::Wifi);
    } else if (type == "bluetooth") {
        const Bluez& bt = env_.bluez;
        const BluetoothDevice* first = bt.firstActive();
        const size_t count = bt.activeCount();
        const bool enabled = bt.known() ? bt.enabled() : env_.bluetooth.enabled;
        const bool connected = bt.known() ? first != nullptr : env_.bluetooth.connected;
        t.name = tr.tr("Bluetooth");
        t.status = first ? first->name : tr.tr("Not connected");
        t.tooltip = tr.tr("%1 | Right-click to configure",
                          (first ? first->name : t.name) + (count > 1 ? " +" + std::to_string(count - 1) : ""));
        t.icon = connected ? "bluetooth_connected" : enabled ? "bluetooth" : "bluetooth_disabled";
        t.available = bt.known() ? bt.available() : env_.bluetooth.available;
        t.toggled = enabled;
        t.action = [this] { env_.bluez.setEnabled(!env_.bluez.enabled()); };
        t.alt = dialog(RightDialog::Bluetooth);
    } else if (type == "idleInhibitor") {
        t.name = tr.tr("Keep awake");
        t.toggled = env_.idle.inhibit();
        t.icon = "coffee";
        t.tooltip = tr.tr("Keep system awake");
        t.action = env_.toggleIdle;
    } else if (type == "easyEffects") {
        t.name = tr.tr("EasyEffects");
        t.available = service.easyEffectsAvailable();
        t.toggled = service.easyEffectsActive();
        t.icon = "graphic_eq";
        t.tooltip = tr.tr("EasyEffects | Right-click to configure");
        t.action = [&service] { service.toggleEasyEffects(); };
        t.alt = [this] {
            env_.spawn({"bash", "-c", "flatpak run com.github.wwmm.easyeffects || easyeffects"});
            env_.close();
        };
    } else if (type == "nightLight") {
        const bool automatic = env_.config.getBool("light.night.automatic", false);
        t.toggled = env_.nightLight.temperatureActive();
        t.name = tr.tr("Night Light");
        t.status = (automatic ? tr.tr("Auto, ") : "") + tr.tr(t.toggled ? "Active" : "Inactive");
        t.icon = automatic ? "night_sight_auto" : "bedtime";
        t.tooltip = tr.tr("Night Light | Right-click to configure");
        t.action = [this] { env_.nightLight.toggleTemperature(); };
        t.alt = dialog(RightDialog::NightLight);
    } else if (type == "darkMode") {
        t.toggled = env_.theme.m3colors.darkmode;
        t.name = tr.tr("Dark Mode");
        t.status = tr.tr(t.toggled ? "Dark" : "Light");
        t.icon = "contrast";
        t.tooltip = tr.tr("Dark Mode");
        t.action = [this] {
            env_.spawn({(env_.shellDir / "scripts/colors/switchwall.sh").string(), "--mode",
                        env_.theme.m3colors.darkmode ? "light" : "dark", "--noswitch"});
        };
    } else if (type == "cloudflareWarp") {
        t.name = tr.tr("Cloudflare WARP");
        t.toggled = service.warpActive();
        t.icon = "cloud_lock";
        t.tooltip = tr.tr("Cloudflare WARP (1.1.1.1)");
        t.action = [&service] { service.toggleWarp(); };
    } else if (type == "gameMode") {
        t.name = tr.tr("Game mode");
        t.toggled = service.gameMode();
        t.icon = "gamepad";
        t.tooltip = t.name;
        t.action = [&service] { service.toggleGameMode(); };
    } else if (type == "screenSnip" || type == "colorPicker") {
        const bool snip = type == "screenSnip";
        t.name = tr.tr(snip ? "Screen snip" : "Color picker");
        t.hasStatus = false;
        t.icon = snip ? "screenshot_region" : "colorize";
        t.tooltip = t.name;
        t.action = [this, snip] {
            env_.close();
            if (snip) env_.spawnAfterClose({selfExecutable(), "region", "screenshot"});
            else env_.spawnAfterClose({"hyprpicker", "-a"});
        };
    } else if (type == "onScreenKeyboard") {
        t.name = tr.tr("Virtual Keyboard");
        t.toggled = env_.oskOpen;
        t.icon = t.toggled ? "keyboard_hide" : "keyboard";
        t.tooltip = tr.tr("On-screen keyboard");
        t.action = env_.toggleKeyboard;
    } else if (type == "mic") {
        t.toggled = !env_.audio.sourceMuted;
        t.name = tr.tr("Audio input");
        t.status = tr.tr(t.toggled ? "Enabled" : "Muted");
        t.icon = t.toggled ? "mic" : "mic_off";
        t.tooltip = tr.tr("Audio input | Right-click for volume mixer & device selector");
        t.action = [this] { env_.toggleMute(false); };
        t.alt = dialog(RightDialog::AudioInput);
    } else if (type == "audio") {
        t.toggled = !env_.audio.sinkMuted;
        t.name = tr.tr("Audio output");
        t.status = tr.tr(t.toggled ? "Unmuted" : "Muted");
        t.icon = t.toggled ? "volume_up" : "volume_off";
        t.tooltip = tr.tr("Audio output | Right-click for volume mixer & device selector");
        t.action = [this] { env_.toggleMute(true); };
        t.alt = dialog(RightDialog::AudioOutput);
    } else if (type == "notifications") {
        t.toggled = !env_.notifications.silent();
        t.name = tr.tr("Notifications");
        t.status = tr.tr(t.toggled ? "Show" : "Silent");
        t.icon = t.toggled ? "notifications_active" : "notifications_paused";
        t.tooltip = tr.tr("Show notifications");
        t.action = [this] { env_.notifications.setSilent(!env_.notifications.silent()); };
    } else if (type == "powerProfile") {
        const std::string profile = service.powerProfile();
        t.available = !profile.empty();
        t.name = tr.tr("Power Profile");
        t.toggled = profile != "balanced";
        t.icon = profile == "performance" ? "local_fire_department" : profile == "saver" ? "energy_savings_leaf" : "airwave";
        t.status = tr.tr(profile == "performance" ? "Performance" : profile == "saver" ? "Energy Saver" : "Balanced");
        t.tooltip = tr.tr("Click to cycle through power profiles");
        t.action = [&service] { service.togglePowerProfile(); };
    } else if (type == "musicRecognition") {
        const bool monitor = service.songRecMonitor();
        t.toggled = service.songRecRunning();
        t.name = tr.tr("Identify Music");
        t.status = tr.tr(t.toggled ? "Listening..." : monitor ? "System sound" : "Microphone");
        t.icon = t.toggled ? "music_cast" : monitor ? "music_note" : "frame_person_mic";
        t.tooltip = tr.tr("Recognize music | Right-click to toggle source");
        t.action = [&service] { service.toggleSongRec(); };
        t.alt = [&service] { service.toggleSongRecSource(); };
    } else if (type == "antiFlashbang") {
        const bool on = service.antiFlashbang();
        const bool weak = service.antiFlashbangWeak();
        t.toggled = on;
        t.name = tr.tr(!on ? "Anti-flashbang" : weak ? "Anti-flash: Weak" : "Anti-flash: Strong");
        t.tooltip = tr.tr("Anti-flashbang") + ": " + tr.tr(!on ? "Off" : weak ? "Weak" : "Strong");
        t.icon = !on ? "flash_on" : weak ? "sunny_snowing" : "flash_off";
        t.action = [&service] { service.cycleAntiFlashbang(); };
        t.alt = dialog(RightDialog::NightLight);
    }
    return t;
}

double QuickPanel::classicWidth() const {
    const auto n = static_cast<double>(classicTypes().size());
    return n * 40 + 6 * 5 + 10;  // the spacing counts the hidden ones
}

double QuickPanel::height(double) {
    if (!android()) return 50;
    const auto taken = used();
    double target = rowsHeight(quickToggleRows(taken, columns()).size());
    if (editMode) target += 2 * kEditSpacing + 1 + rowsHeight(quickToggleRows(unused(taken), columns()).size());
    return ui_.fx.value(fxKey(kRightPanel), target + 2 * kPadding, env_.theme.animation.elementMove);
}

void QuickPanel::draw(double x, double y, double width, double height) {
    const Theme& theme = env_.theme;
    if (!android()) {
        drawClassic(x + (width - classicWidth()) / 2, y);
        return;
    }
    fillRounded(ui_.cr, {x, y, width, height}, theme.rounding.normal, theme.color("colLayer1"));
    const double cell = (width - 2 * kPadding - kSpacing * columns()) / columns();
    const auto taken = used();
    const auto rows = quickToggleRows(taken, columns());
    std::erase_if(clickIndex_, [&](const auto& entry) { return entry.first >= rows.size(); });
    drawRows(rows, x + kPadding, y + kPadding, cell, 1, true);
    const double shown = std::clamp(
        ui_.fx.value(fxKey(kRightPanel, 1), 0, editMode ? 1 : 0, theme.animation.elementMoveFast), 0.0, 1.0);
    if (shown > 0) {
        const double line = y + kPadding + rowsHeight(rows.size()) + kEditSpacing;
        fillRounded(ui_.cr, {x + kPadding + kCell / 2, line, width - 2 * kPadding - kCell, 1}, 0,
                    withAlpha(theme.color("colOutlineVariant"), shown));
        drawRows(quickToggleRows(unused(taken), columns()), x + kPadding, line + 1 + kEditSpacing, cell, shown, false);
    }
    settled_ = true;
}

void QuickPanel::drawRows(const std::vector<std::vector<QuickToggleSpec>>& rows, double x, double y, double cell,
                          double opacity, bool isUsed) {
    const Theme& theme = env_.theme;
    for (size_t row = 0; row < rows.size(); ++row) {
        std::vector<double> preferred;
        double total = kSpacing;  // ButtonGroup counts one spacing too many
        for (size_t i = 0; i < rows[row].size(); ++i) {
            const QuickToggleSpec& spec = rows[row][i];
            const size_t key = typeIndex(spec.type) * 2 + (isUsed ? 1 : 0);
            const double base = ui_.fx.value(fxKey(kRightToggleFx, key, kWidth), cell * spec.size + kSpacing * (spec.size - 1),
                                             theme.animation.elementMove);
            const bool down = !editMode && ui_.down(fxKey(kRightToggle, key));
            const double extra =
                ui_.fx.value(fxKey(kRightToggleFx, key, kExtra), 0, down ? (i == 0 ? 10 : 20) : 0, theme.animation.clickBounce);
            preferred.push_back(std::ceil(base + extra - 1e-6));  // layouts round sizes up
            total += base;
        }
        const auto click = clickIndex_.find(row);
        const auto widths = buttonGroupWidths(preferred, !isUsed || click == clickIndex_.end() ? -1 : click->second, total);
        double at = x;
        for (size_t i = 0; i < rows[row].size(); ++i) {
            drawAndroid(rows[row][i], {std::round(at), y, std::round(at + widths[i]) - std::round(at), kCell}, row, i, opacity);
            at += widths[i] + kSpacing;
        }
        y += kCell + kSpacing;
    }
}

void QuickPanel::drawAndroid(const QuickToggleSpec& spec, const Rect& rect, size_t row, size_t column, double opacity) {
    const Theme& theme = env_.theme;
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    const QuickToggle t = toggle(spec.type);
    const size_t key = typeIndex(spec.type) * 2 + (spec.index >= 0 ? 1 : 0);
    const FxKey id = fxKey(kRightToggle, key);
    const FxKey iconId = fxKey(kRightToggleIcon, key);
    const auto part = [key](FxPart p) { return fxKey(kRightToggleFx, key, p); };
    const bool expanded = spec.size > 1;
    const bool split = expanded && t.alt;
    const bool enabled = t.available || editMode;
    const bool down = !editMode && enabled && ui_.down(id);
    const bool hovered = enabled && ui_.hovered(id);

    // Added by an edit: it fades in.
    const double own = settled_ ? ui_.fx.value(part(kOpacity), 0, 1, fast) : ui_.fx.value(part(kOpacity), 1, fast);
    opacity *= std::clamp(own, 0.0, 1.0);
    const bool grouped = opacity < 1;
    if (grouped) cairo_push_group(ui_.cr);

    const char* colorName;
    if (t.toggled && !split && enabled) colorName = down ? "colPrimaryActive" : hovered ? "colPrimaryHover" : "colPrimary";
    else colorName = down ? "colLayer1Active" : hovered ? "colLayer1Hover" : "colLayer2";
    if (t.toggled && split) colorName = down ? "colLayer2Active" : hovered ? "colLayer2Hover" : "colLayer2";
    const double radius = down ? theme.rounding.normal : t.toggled ? theme.rounding.large : rect.h / 2;
    fillRounded(ui_.cr, rect, ui_.fx.value(part(kRadius), radius, fast), ui_.fx.color(part(kColor), theme.color(colorName), fast));

    Color text = theme.color("colOnLayer2");
    if (t.toggled && !split && enabled) text = theme.color("colOnPrimary");
    else if (!enabled) text.a *= 0.3;
    const Color icon = expanded ? theme.color(t.toggled ? "colOnPrimary" : "colOnLayer3") : text;
    const double fill = ui_.fx.value(part(kIconFill), t.toggled ? 1 : 0, fast);
    const Rect box{rect.x + kPadding, rect.y + kPadding, rect.h - 2 * kPadding, rect.h - 2 * kPadding};
    if (expanded) {
        if (split) {
            const double inner = ui_.fx.value(part(kInnerRadius), radius - kPadding, theme.animation.elementMove);
            fillRounded(ui_.cr, box, inner,
                        ui_.fx.color(part(kInnerColor), theme.color(t.toggled ? "colPrimary" : "colLayer3"), fast));
            const double state = editMode ? 0 : ui_.down(iconId) && ui_.hovered(iconId) ? 0.12 : ui_.hovered(iconId) ? 0.05 : 0;
            const Color layer = ui_.fx.color(part(kState), withAlpha(icon, 0), withAlpha(icon, state), fast);
            if (layer.a > 0) fillRounded(ui_.cr, box, inner, layer);
        }
        drawSymbol(ui_.cr, t.icon, theme, 22, {box.x, box.y - 1, box.w, box.h}, icon, 0, fill);
        const std::string status = !t.hasStatus ? "" : !t.status.empty() ? t.status : ui_.tr(t.toggled ? "On" : "Off");
        // Their font.weight has no effect: StyledText's variable axes win.
        const TextStyle nameStyle{theme.fontFamily.main, double(theme.pixelSize.smallie), theme.variableAxes.main};
        const TextStyle statusStyle{theme.fontFamily.main, double(theme.pixelSize.smaller), theme.variableAxes.main};
        const double nameH = std::ceil(ui_.measurer.lineHeight(nameStyle));
        const double statusH = status.empty() ? 0 : std::ceil(ui_.measurer.lineHeight(statusStyle));
        const double total = nameH + (status.empty() ? 0 : statusH - 2);
        const double left = box.right() + 4;
        const double top = rect.y + std::floor((rect.h - total) / 2);
        const double w = rect.right() - kPadding - left;
        drawText(ui_.cr, t.name, nameStyle, {left, top, w, nameH}, text, HAlign::Left, true);
        if (!status.empty()) drawText(ui_.cr, status, statusStyle, {left, top + nameH - 2, w, statusH}, text, HAlign::Left, true);
    } else {
        // anchors.centerIn, to whole pixels.
        drawSymbol(ui_.cr, t.icon, theme, 24, {std::ceil(rect.cx() - 12), rect.cy() - 13, 24, 24}, icon, 0, fill);
    }
    if (grouped) {
        cairo_pop_group_to_source(ui_.cr);
        cairo_paint_with_alpha(ui_.cr, opacity);
    }

    if (!enabled) return;
    Zone zone;
    zone.id = id;
    zone.rect = rect;
    zone.tooltip = t.tooltip;
    if (editMode) {
        zone.click = [this, spec] { edit(spec, 0); };
        if (spec.index >= 0) {
            zone.alt = zone.hold = [this, spec] { edit(spec, 2); };
            zone.wheel = [this, spec](double steps, bool) { edit(spec, steps < 0 ? -1 : 1); };
        }
        ui_.add(std::move(zone));
        return;
    }
    if (spec.index < 0) return;  // fading out
    zone.press = [this, row, column] { clickIndex_[row] = static_cast<int>(column); };
    zone.click = split ? t.alt : t.action;
    zone.alt = t.alt;
    zone.hold = t.alt ? t.alt : [] {};
    ui_.add(std::move(zone));
    if (split) {
        Zone inner;
        inner.id = iconId;
        inner.parent = id;
        inner.rect = box;
        inner.click = t.action;
        inner.alt = t.alt;
        ui_.add(std::move(inner));
    }
}

void QuickPanel::edit(const QuickToggleSpec& spec, int change) {
    json* list = env_.config.find("sidebar.quickToggles.android.toggles");
    if (!list || !list->is_array()) return;
    const int count = static_cast<int>(list->size());
    if (change == 0) {
        if (spec.index < 0) list->push_back({{"type", spec.type}, {"size", 1}});
        else if (spec.index < count) list->erase(static_cast<size_t>(spec.index));
    } else {
        if (spec.index < 0 || spec.index >= count) return;
        json& self = (*list)[static_cast<size_t>(spec.index)];
        if (change == 2) {
            self["size"] = 3 - spec.size;
        } else {
            const int other = spec.index + change;
            if (other < 0 || other >= count) return;
            std::swap(self, (*list)[static_cast<size_t>(other)]);
        }
    }
    env_.config.markDirty();
    ui_.dirty = true;
}

void QuickPanel::drawClassic(double x, double y) {
    const Theme& theme = env_.theme;
    const auto types = classicTypes();
    std::vector<double> preferred;
    for (size_t i = 0; i < types.size(); ++i) {
        preferred.push_back(std::ceil(40 + ui_.fx.value(fxKey(kRightToggleFx, i, 90), 0,
                                                        ui_.down(fxKey(kRightToggle, 0, i + 1)) ? 20 : 0,
                                                        theme.animation.clickBounce) - 1e-6));
    }
    const double width = classicWidth();
    const auto widths = buttonGroupWidths(preferred, classicClick_, width - 10 - 5 * (static_cast<double>(types.size()) - 1));
    fillRounded(ui_.cr, {x, y, width, 50}, 25, theme.color("colLayer1"));
    double at = x + 5;
    for (size_t i = 0; i < types.size(); ++i) {
        const std::string& type = types[i];
        QuickToggle t = toggle(type);
        if (type == "easyEffects") t.icon = "instant_mix";
        if (type == "network" || type == "bluetooth") {
            const std::string app = type == "bluetooth"     ? "apps.bluetooth"
                                    : env_.network.ethernet ? "apps.networkEthernet"
                                                            : "apps.network";
            t.alt = [this, app] {
                env_.spawn({"bash", "-c", appCommandScript(env_.config.getString(app),
                                                           env_.config.getString("apps.terminal", "kitty -1"))});
                env_.close();
            };
        } else if (type == "nightLight") {
            t.alt = [this] {
                env_.config.set("light.night.automatic", !env_.config.getBool("light.night.automatic", false));
                env_.nightLight.setSchedule(nightLightSchedule(env_.config));
            };
            t.tooltip = ui_.tr("Night Light | Right-click to toggle Auto mode");
        }
        Zone zone;
        zone.tooltip = t.tooltip;
        zone.press = [this, i] { classicClick_ = static_cast<int>(i); };
        zone.click = t.action;
        zone.alt = t.alt;
        zone.hold = t.alt ? t.alt : [] {};
        std::function<void(const Rect&, const Color&)> icon;
        if (type == "cloudflareWarp") {
            icon = [this](const Rect& r, const Color& c) {
                setColor(ui_.cr, c);
                warpIcon_.render(ui_.cr, r.cx() - 8, r.cy() - 8, 16, 16);
            };
        }
        drawQuickToggleButton(ui_, fxKey(kRightToggle, 0, i + 1), {at, y + 5, widths[i], 40}, t.icon, t.toggled,
                              std::move(zone), icon);
        at += widths[i] + 5;
    }
}

bool QuickPanel::slidersShown() const { return slidersHeight() > 0; }

double QuickPanel::slidersHeight() const {
    if (!env_.config.getBool("sidebar.quickSliders.enable", false)) return 0;
    int count = 0;
    for (const char* key : {"showMic", "showVolume", "showBrightness"}) {
        count += env_.config.getBool(std::string("sidebar.quickSliders.") + key, true) ? 1 : 0;
    }
    return count ? count * kSliderHeight + 8 : 0;
}

void QuickPanel::drawSliders(const Rect& r) {
    const Theme& theme = env_.theme;
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    fillRounded(ui_.cr, r, theme.rounding.normal, theme.color("colLayer1"));
    double y = r.y + 4;
    const auto percent = [](double v) { return std::to_string(std::lround(v * 100)) + "%"; };
    const auto symbol = [&](size_t index, const char* name, double right, bool lit) {
        drawSymbol(ui_.cr, name, theme, 20, {right - 20, y + (kSliderHeight - 20) / 2, 20, 20},
                   ui_.fx.color(fxKey(kRightSlider, index, 1), theme.color(lit ? "colOnPrimary" : "colOnSecondaryContainer"), fast));
    };
    const auto slider = [&](size_t index, const char* icon, double value, const std::vector<double>& stops,
                            const std::vector<double>& dividers, const std::function<std::string(double)>& tip,
                            std::function<void(double)> moved) {
        const Rect box{r.x + 12, y, r.w - 24, kSliderHeight};
        ui_.slider(fxKey(kRightSlider, index), box, value, 30, stops, tip, std::move(moved), dividers);
        const double handle = box.x + 4 + std::clamp(value, 0.0, 1.0) * (box.w - 8);
        const bool full = value >= 0.9;
        const double margin = ui_.fx.value(fxKey(kRightSlider, index, 2), full ? 14 : 8, fast);
        symbol(index, icon, (full ? handle + 1.5 : box.right()) - margin, full);
        return box;
    };
    if (env_.config.getBool("sidebar.quickSliders.showBrightness", true)) {
        const Brightness::Monitor* monitor = env_.brightness.monitor(env_.screen);
        const double level = monitor ? monitor->brightness : 0;
        const int gamma = env_.nightLight.gamma();
        constexpr double lower = NightLight::kGammaLowerLimit;
        const double value = gamma == 100 ? 0.3 + level * 0.7 : (gamma - lower) / (100 - lower) * 0.3;
        const std::vector<double> stops = gamma != 100 && level != 0 ? std::vector<double>{0.3 + level * 0.7} : std::vector<double>{};
        const Rect box = slider(0, "light_mode", value, stops, {0.3},
                                [this, level, gamma, percent](double) {
                                    return gamma == 100 ? percent(level) : ui_.tr("Gamma") + " " + std::to_string(gamma) + "%";
                                },
                                [this](double v) {
                                    if (v >= 0.3) {
                                        env_.brightness.set(env_.screen, (v - 0.3) / 0.7);
                                        if (env_.nightLight.gamma() != 100) env_.nightLight.setGamma(100);
                                    } else {
                                        const auto* m = env_.brightness.monitor(env_.screen);
                                        if (m && m->brightness != 0) env_.brightness.set(env_.screen, 0);
                                        env_.nightLight.setGamma(v / 0.3 * (100 - lower) + lower);
                                    }
                                });
        const double drag = box.w - 8;
        const bool near = 0.3 - value <= 0.1 && 0.3 - value > (3 + 8 - 14) / drag;
        const double right = near ? box.x + 4 + value * drag + 1.5 - 14 : box.right() - (0.7 * drag + 4 + 8);
        symbol(3, "wb_twilight", right, value >= 0.2);
        y += kSliderHeight;
    }
    if (env_.config.getBool("sidebar.quickSliders.showVolume", true)) {
        slider(1, "volume_up", env_.audio.sinkVolume, {}, {}, percent, [this](double v) { env_.setVolume(true, v); });
        y += kSliderHeight;
    }
    if (env_.config.getBool("sidebar.quickSliders.showMic", true)) {
        slider(2, "mic", env_.audio.sourceVolume, {}, {}, percent, [this](double v) { env_.setVolume(false, v); });
    }
}

}  // namespace codenamemeep
