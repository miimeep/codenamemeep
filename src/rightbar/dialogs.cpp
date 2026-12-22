#include "rightbar/dialogs.h"

#include <algorithm>
#include <cmath>

#include <pango/pangocairo.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "overlay/util.h"
#include "rightbar/toggleservice.h"
#include "sidebar/convwidgets.h"
#include "services/apps.h"

namespace codenamemeep {

namespace {

constexpr double kWidth = 350;     // backgroundWidth
constexpr double kPadding = 23;    // rounding.large
constexpr double kSpacing = 16;
constexpr double kButtonHeight = 36;
constexpr double kSlide = 60;      // backgroundAnimationMovementDistance
constexpr double kRowPadding = 12;
constexpr double kRowHeight = 23;  // the 19 px icon's line
constexpr double kIcon = 19;       // pixelSize.larger
constexpr double kFieldHeight = 56;
constexpr double kFieldInset = 9;  // room for the floating placeholder
constexpr double kSliderHeight = 45;
constexpr double kPopupItem = 40;
constexpr double kProgressMs = 1760;

double dialogHeight(RightDialog kind) {
    return kind == RightDialog::NightLight ? 700 : 600;
}

size_t shortHash(const std::string& s) {
    return std::hash<std::string>{}(s) & 0xffffff;
}

// Icons.getBluetoothDeviceMaterialSymbol
const char* deviceSymbol(const std::string& icon) {
    const auto has = [&](const char* part) { return icon.find(part) != std::string::npos; };
    if (has("headset") || has("headphones")) return "headphones";
    if (has("audio")) return "speaker";
    if (has("phone")) return "smartphone";
    if (has("mouse")) return "mouse";
    if (has("keyboard")) return "keyboard";
    return "bluetooth";
}

const char* wifiSymbol(int strength) {
    return strength > 80   ? "signal_wifi_4_bar"
           : strength > 60 ? "network_wifi_3_bar"
           : strength > 40 ? "network_wifi_2_bar"
           : strength > 20 ? "network_wifi_1_bar"
                           : "signal_wifi_0_bar";
}

}  // namespace

RightDialogs::RightDialogs(PanelUi& ui, RightEnv& env) : ui_(ui), env_(env) {
    password_.requestPaste = [this] {
        if (env_.requestPaste) env_.requestPaste();
    };
    password_.accepted = [this] { connectWithPassword(); };
}

double RightDialogs::sectionHeight() const {
    const Theme& theme = env_.theme;
    return textHeight(ui_.measurer, {theme.fontFamily.title, static_cast<double>(theme.pixelSize.large), theme.variableAxes.title});
}

double RightDialogs::contentHeight() const {
    // Title, separator, a list without a height of its own, separator, buttons.
    if (kind_ == RightDialog::NightLight) return 646;
    return kind_ == RightDialog::Wifi || kind_ == RightDialog::Bluetooth ? 166 : 196;
}

void RightDialogs::open(RightDialog kind) {
    if (kind == RightDialog::None || (show_ && kind == kind_)) return;
    const bool resumes = kind == kind_;  // it was still closing
    kind_ = kind;
    show_ = true;
    move_ = true;
    if (!resumes) {
        height_.jump(contentHeight());
        y_.jump(-kSlide);
        scroll_ = {};
        expanded_.clear();
        popup_ = false;
        dragged_ = -1;
    }
    password_.focus(false);
    if (kind == RightDialog::Wifi) {
        env_.wifi.enable();
        env_.wifi.rescan();
    } else if (kind == RightDialog::Bluetooth) {
        env_.bluez.setEnabled(true);
        env_.bluez.setDiscovering(true);
    } else if (kind == RightDialog::AudioOutput || kind == RightDialog::AudioInput) {
        icons_ = std::make_unique<MixerIcons>(env_.home);
        audioChanged();
    }
    ui_.dirty = true;
}

void RightDialogs::dismiss() {
    if (!show_) return;
    show_ = false;
    popup_ = false;
    password_.focus(false);
    move_ = true;
    if (kind_ == RightDialog::Bluetooth) env_.bluez.setDiscovering(false);
    ui_.dirty = true;
}

void RightDialogs::audioChanged() {
    if (!icons_ || !show_) return;
    setMixer(readMixerData());
}

void RightDialogs::setMixer(MixerData data) {
    mixer_ = std::move(data);
    if (icons_) icons_->prune(mixer_);
    dragged_ = -1;
    ui_.dirty = true;
}

// The field keeps its text until the connect succeeds (the row then stops
// asking and the draw clears it), so a typo can be fixed after the error.
void RightDialogs::connectWithPassword() {
    env_.wifi.connectWithPassword(passwordSsid_, password_.text());
}

bool RightDialogs::key(uint32_t keysym, const std::string& text, KeyModifiers mods) {
    if (!show_) return false;
    ui_.dirty = true;
    if (keysym == XKB_KEY_Escape) {
        if (popup_) popup_ = false;
        else dismiss();
        return true;
    }
    password_.key(keysym, text, mods);
    return true;
}

void RightDialogs::tick(Clock::time_point now) {
    if (ui_.active && password_.focused() && password_.cursorVisible(now) != cursorDrawn_) ui_.dirty = true;
}

int RightDialogs::timeoutMs(Clock::time_point now) const {
    return visible() && ui_.active ? password_.timeoutMs(now) : -1;
}

void RightDialogs::draw(const Rect& card, double radius) {
    if (kind_ == RightDialog::None) return;
    const Theme& theme = env_.theme;
    cairo_t* cr = ui_.cr;
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    const double target = dialogHeight(kind_);
    progressRect_.reset();
    if (move_) {  // the animations start with the frame that shows them
        move_ = false;
        const auto& curves = theme.animationCurves;
        const auto& curve = show_ ? curves.emphasizedDecel : curves.emphasizedAccel;
        height_.animateTo(show_ ? target : 0, fast.duration, curve, ui_.now);
        y_.animateTo(show_ ? 0 : -kSlide, fast.duration, curve, ui_.now);
    }
    const double h = std::round(height_.value(ui_.now));
    const bool moving = height_.running(ui_.now);
    if (!show_ && !moving) {  // it became invisible: the loader lets go of it
        kind_ = RightDialog::None;
        icons_.reset();
        mixer_ = {};
        std::vector<std::string>().swap(expanded_);
        password_.clear();
        progress_ = false;
        ui_.dirty = true;
        return;
    }
    const double opacity = ui_.fx.value(fxKey(kRightDialog, 1), 0, show_ ? 1 : 0, fast);
    const Color scrim = theme.color("colScrim");
    fillRounded(cr, card, radius, withAlpha(scrim, opacity));
    ui_.block(fxKey(kRightDialog, 2), card, [this] { dismiss(); });

    Frame f;
    f.box = {std::round(card.x + (card.w - kWidth) / 2),
             std::round(card.y + card.h / 2 - target / 2 + y_.value(ui_.now)), kWidth, h};
    f.x = f.box.x + kPadding;
    f.w = kWidth - 2 * kPadding;
    f.bottom = f.box.bottom() - kPadding + 8 - kButtonHeight;
    fillRounded(cr, f.box, theme.rounding.large, theme.m3("m3surfaceContainerHigh"));
    ui_.block(fxKey(kRightDialog, 3), f.box, [this] {
        popup_ = false;
        password_.focus(false);
    });
    if (opacity < 1) cairo_push_group(cr);
    bool progress = false;
    switch (kind_) {
        case RightDialog::Wifi:
            progress = env_.wifi.scanning();
            drawWifi(f);
            break;
        case RightDialog::Bluetooth:
            progress = env_.bluez.discovering();
            drawBluetooth(f);
            break;
        case RightDialog::NightLight:
            drawNightLight(f);
            break;
        default:
            drawVolume(f);
            break;
    }
    if (opacity < 1) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, opacity);
    }
    if (!progress) progress_ = false;
    if (moving || opacity < 1) ui_.dirty = true;
    else if (progress) progressRect_ = Rect{f.box.x, f.box.y + 65, f.box.w, 4};
}

void RightDialogs::drawTitle(const Frame& f, const std::string& title) {
    const Theme& theme = env_.theme;
    const TextStyle style{theme.fontFamily.title, static_cast<double>(theme.pixelSize.title), theme.variableAxes.title};
    drawText(ui_.cr, title, style, {f.x, f.box.y + kPadding - 1, f.w, textHeight(ui_.measurer, style)}, theme.color("colOnSurface"),
             HAlign::Left, true);
}

void RightDialogs::drawSeparator(double x, double y, double w) {
    setColor(ui_.cr, env_.theme.color("colOutline"));
    cairo_rectangle(ui_.cr, x, y, w, 1);
    cairo_fill(ui_.cr);
}

void RightDialogs::drawButtons(const Frame& f, const char* detailsApp) {
    if (detailsApp) {
        const std::string details = ui_.tr("Details");
        const std::string command = appCommandScript(env_.config.getString(detailsApp),
                                                     env_.config.getString("apps.terminal", "kitty -1"));
        ui_.dialogButton(fxKey(kRightDialog, 4), {f.x - 8, f.bottom, ui_.dialogButtonWidth(details), kButtonHeight}, details,
                         [this, command] {
                             env_.spawn({"bash", "-c", command});
                             env_.close();
                         });
    }
    const std::string done = ui_.tr("Done");
    const double w = ui_.dialogButtonWidth(done);
    ui_.dialogButton(fxKey(kRightDialog, 5), {f.x + f.w + 8 - w, f.bottom, w, kButtonHeight}, done, [this] { dismiss(); });
}

void RightDialogs::drawProgressOnly() {
    if (!progressRect_) return;
    const Rect r = *progressRect_;
    setColor(ui_.cr, env_.theme.m3("m3surfaceContainerHigh"));
    cairo_rectangle(ui_.cr, r.x, r.y, r.w, r.h);
    cairo_fill(ui_.cr);
    drawProgress(r.x, r.y, r.w);
}

// QQuickMaterialProgressBar, indeterminate: two bars sliding out of the left
// edge, 520 ms apart.
void RightDialogs::drawProgress(double x, double y, double w) {
    if (!progress_) {
        progress_ = true;
        progressStart_ = ui_.now;
    }
    const Color accent = env_.theme.color("colPrimary");
    cairo_t* cr = ui_.cr;
    setColor(cr, withAlpha(accent, 0.25));
    cairo_rectangle(cr, x, y, w, 4);
    cairo_fill(cr);
    const double ms = std::fmod(std::chrono::duration<double, std::milli>(ui_.now - progressStart_).count(), kProgressMs);
    setColor(cr, accent);
    for (const double t : {std::min(1.0, ms / 1240), std::max(0.0, (ms - 520) / 1240)}) {
        const double value = 1 - std::pow(1 - t, 3);
        const double at = value * w;
        cairo_rectangle(cr, x + at, y, value * (w - at), 4);
        cairo_fill(cr);
    }
}

double RightDialogs::beginItem(FxKey id, double y, const Frame& f, double height, bool active, bool enabled,
                               std::function<void()> click) {
    const Theme& theme = env_.theme;
    const double h = std::round(ui_.fx.value(id + 1, height, theme.animation.elementMove));
    ui_.pushClip({f.box.x, y, f.box.w, h});
    const Color rest = withAlpha(theme.color("colLayer3"), 0);
    Zone zone;
    zone.id = id;
    zone.rect = {f.box.x, y, f.box.w, h};
    zone.click = click;
    ui_.button(std::move(zone), {rest, active ? rest : theme.color("colLayer3Hover"), theme.color("colLayer3Active"), 0, enabled});
    return h;
}

void RightDialogs::endItem() {
    ui_.popClip();
}

void RightDialogs::drawWifi(const Frame& f) {
    const Theme& theme = env_.theme;
    cairo_t* cr = ui_.cr;
    drawTitle(f, ui_.tr("Connect to Wi-Fi"));
    const Rect list{f.box.x, f.box.y + 68, f.box.w, std::max(0.0, f.bottom - 16 - f.box.y - 68)};
    const auto& networks = env_.wifi.networks();
    const double small = theme.pixelSize.small;
    const double textH = ui_.textHeight(small);
    const Color color = theme.color("colOnSurfaceVariant");
    const FxKey area = fxKey(kRightWifi, 1);

    const std::string& connectError = env_.wifi.connectError();
    const auto errorShown = [&](const WifiNetwork& n) {
        return !connectError.empty() && env_.wifi.connectErrorSsid() == n.ssid;
    };
    const TextStyle errorStyle = styledText(theme, connectError, small);
    // Wrapped, at most three lines.
    const double errorHeight = connectError.empty() ? 0
        : std::min(3 * textH, std::ceil(ui_.measurer.measureWrapped(connectError, errorStyle, f.w).height));
    const auto rowHeight = [&](const WifiNetwork& n) {
        double h = kRowPadding * 2 + kRowHeight;
        if (n.askingPassword) h += 8 + kFieldInset + kFieldHeight + 5 + kButtonHeight;
        if (errorShown(n)) h += 4 + errorHeight;
        if (n.active && !n.isSecure()) h += 8 + kButtonHeight;
        return h;
    };
    double total = 0;
    for (const WifiNetwork& n : networks) total += rowHeight(n);

    ui_.pushClip(list);
    const double offset = ui_.scroll(area, scroll_, list, total);
    double y = list.y - offset;
    bool asking = false;
    for (const WifiNetwork& n : networks) {
        const size_t hash = shortHash(n.ssid);
        const std::string ssid = n.ssid;
        const bool target = env_.wifi.connectTarget() == n.ssid;
        const bool enabled = !(target && !n.active);
        const double h = beginItem(fxKey(kRightWifi, 2, hash) & ~FxKey{1}, y, f, rowHeight(n), n.askingPassword || n.active,
                                   enabled, [this, ssid] { env_.wifi.connect(ssid); });
        const double alpha = enabled ? 1 : 0.4;
        double at = y + kRowPadding;
        const Color shade = withAlpha(color, alpha);
        drawSymbol(cr, wifiSymbol(n.strength), theme, kIcon, {f.x, at, kIcon, kRowHeight}, shade);
        const bool mark = n.isSecure() || n.active;
        const double textX = f.x + kIcon + 10;
        ui_.text(n.ssid, small, {textX, at + std::floor((kRowHeight - textH) / 2) - 1, f.x + f.w - textX - (mark ? kIcon + 10 : 0), textH},
                 shade);
        if (mark) {
            drawSymbol(cr, n.active ? "check" : target ? "settings_ethernet" : "lock", theme, kIcon,
                       {f.x + f.w - kIcon, at, kIcon, kRowHeight}, shade);
        }
        at += kRowHeight + 8;
        if (n.askingPassword) {
            asking = true;
            if (passwordSsid_ != n.ssid) {
                password_.clear();
                password_.focus(false);
                passwordSsid_ = n.ssid;
            }
            drawPasswordField({f.x, at + kFieldInset, f.w, kFieldHeight});
            at += kFieldInset + kFieldHeight + 5;
            const std::string connect = ui_.tr("Connect");
            const std::string cancel = ui_.tr("Cancel");
            const double connectW = ui_.dialogButtonWidth(connect);
            const double cancelW = ui_.dialogButtonWidth(cancel);
            ui_.dialogButton(fxKey(kRightWifi, 3, hash), {f.x + f.w - connectW - 5 - cancelW, at, cancelW, kButtonHeight}, cancel,
                             [this, ssid] {
                                 password_.clear();
                                 password_.focus(false);
                                 env_.wifi.cancelPassword(ssid);
                             });
            ui_.dialogButton(fxKey(kRightWifi, 4, hash), {f.x + f.w - connectW, at, connectW, kButtonHeight}, connect,
                             [this] { connectWithPassword(); });
            if (target) {
                const std::string busy = ui_.tr("Connecting...");
                ui_.text(busy, small, {f.x, at + std::floor((kButtonHeight - textH) / 2), f.w - connectW - cancelW - 15, textH},
                         color);
            }
            at += kButtonHeight + 8;
        }
        if (errorShown(n)) {
            // nmcli's own message, e.g. "Connection activation failed: (7) Secrets were required, but not provided."
            const Color error = theme.color("colError");
            PangoLayout* layout = makeWrappedLayout(cr, connectError, errorStyle, f.w);
            pango_layout_set_height(layout, -3);
            pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
            cairo_save(cr);
            cairo_set_source_rgba(cr, error.r, error.g, error.b, error.a);
            cairo_move_to(cr, f.x, at);
            pango_cairo_show_layout(cr, layout);
            cairo_restore(cr);
            g_object_unref(layout);
            at += 4 + errorHeight;
        }
        if (n.active && !n.isSecure()) {
            const ButtonLook look{theme.color("colLayer4"), theme.color("colLayer4Hover"), theme.color("colLayer4Active")};
            ui_.dialogButton(fxKey(kRightWifi, 5, hash), {f.x, at, f.w, kButtonHeight}, ui_.tr("Open network portal"),
                             [this] {
                                 env_.spawn({"xdg-open", "https://nmcheck.gnome.org/"});
                                 env_.close();
                             },
                             true, &look);
        }
        endItem();
        y += h;
    }
    if (!asking && !passwordSsid_.empty()) {
        password_.clear();
        password_.focus(false);
        passwordSsid_.clear();
    }
    ui_.popClip();
    if (networks.empty() && !env_.wifi.error().empty()) {
        const std::string message = ui_.tr(env_.wifi.error());
        drawText(cr, message, styledText(theme, message, small), {list.x, list.y + 20, list.w, textH}, color,
                 HAlign::Center, false);
    }

    if (env_.wifi.scanning()) drawProgress(f.box.x, f.box.y + 65, f.box.w);
    else drawSeparator(f.box.x, f.box.y + 67, f.box.w);
    drawSeparator(f.box.x, f.bottom - 16, f.box.w);
    drawButtons(f, env_.network.ethernet ? "apps.networkEthernet" : "apps.network");
}

// MaterialTextField (outlined), echoMode Password.
void RightDialogs::drawPasswordField(const Rect& r) {
    const Theme& theme = env_.theme;
    cairo_t* cr = ui_.cr;
    const FxKey id = fxKey(kRightWifi, 6);
    const bool focused = password_.focused() && ui_.active;
    const bool filled = focused || !password_.text().empty();
    static const AnimationSpec kFloat{300, 0, {0.33, 1, 0.68, 1, 1, 1}};
    const double t = ui_.fx.value(id + 1, filled ? 1 : 0, kFloat);

    const double small = theme.pixelSize.small;
    const std::string label = ui_.tr("Password");
    constexpr double kFloatScale = 0.8;
    const double labelW = std::ceil(ui_.textWidth(label, small)) * kFloatScale;
    const double pen = focused ? 2 : 1;
    const Color border = focused          ? theme.m3("m3primary")
                         : ui_.hovered(id) ? theme.m3("m3onSurface")
                                           : withAlpha(theme.m3("m3onSurface"), 0.38);
    constexpr double kCorner = 4;
    const double w = r.w - pen;
    const double h = r.h - pen;
    const double centre = 16 + labelW / 2;
    cairo_save(cr);
    cairo_translate(cr, r.x + pen / 2, r.y + pen / 2);
    cairo_new_path(cr);
    if (t > 0) cairo_move_to(cr, centre - t * labelW / 2 - 4 - pen, 0);
    else cairo_move_to(cr, kCorner, 0);
    cairo_arc_negative(cr, kCorner, kCorner, kCorner, -M_PI / 2, -M_PI);
    cairo_arc_negative(cr, kCorner, h - kCorner, kCorner, M_PI, M_PI / 2);
    cairo_arc_negative(cr, w - kCorner, h - kCorner, kCorner, M_PI / 2, 0);
    cairo_arc_negative(cr, w - kCorner, kCorner, kCorner, 0, -M_PI / 2);
    if (t > 0) cairo_line_to(cr, centre + t * labelW / 2 + 4, 0);
    else cairo_close_path(cr);
    setColor(cr, border);
    cairo_set_line_width(cr, pen);
    cairo_stroke(cr);
    cairo_restore(cr);

    // The placeholder, moving between the middle and the outline: drawn flat
    // and scaled, so that no font size is made for each step.
    const double labelH = ui_.textHeight(small);
    const double scale = 1 - (1 - kFloatScale) * t;
    const double y = std::floor(r.cy() - labelH / 2) - 5 * (1 - t);
    const double top = y + (r.y - labelH / 2 - y) * t;
    if (t == 0 || t == 1) {
        ui_.text(label, small * scale, {r.x + 16, top, r.w - 32, labelH}, theme.m3("m3outline"));
    } else {
        cairo_save(cr);
        cairo_push_group(cr);
        ui_.text(label, small, {r.x + 16, y, r.w - 32, labelH}, theme.m3("m3outline"));
        cairo_pattern_t* flat = cairo_pop_group(cr);
        cairo_translate(cr, r.x + 16, top + labelH / 2);
        cairo_scale(cr, scale, scale);
        cairo_translate(cr, -(r.x + 16), -(y + labelH / 2));
        cairo_set_source(cr, flat);
        cairo_paint(cr);
        cairo_pattern_destroy(flat);
        cairo_restore(cr);
    }

    // The password character is a dot.
    constexpr double kDotStep = 9;
    const std::string& value = password_.text();
    size_t count = 0;
    size_t before = 0;
    for (size_t i = 0; i < value.size(); ++i) {
        if ((static_cast<unsigned char>(value[i]) & 0xc0) == 0x80) continue;
        ++count;
        if (i < password_.cursor()) ++before;
    }
    const Rect inner{r.x + 16, r.y + 2, r.w - 32, r.h - 4};
    const double cursorAt = static_cast<double>(before) * kDotStep;
    const double shift = std::max(0.0, cursorAt + 2 - inner.w);
    ui_.pushClip(inner);
    setColor(cr, theme.m3("m3onSurface"));
    for (size_t i = 0; i < count; ++i) {
        cairo_new_sub_path(cr);
        cairo_arc(cr, inner.x - shift + kDotStep * static_cast<double>(i) + 4.5, r.cy() + 1, 3.5, 0, 2 * M_PI);
    }
    cairo_fill(cr);
    cursorDrawn_ = focused && password_.cursorVisible(ui_.now);
    if (cursorDrawn_) {
        setColor(cr, theme.m3("m3primary"));
        cairo_rectangle(cr, inner.x - shift + cursorAt, r.cy() - std::floor(labelH / 2), 2, labelH);
        cairo_fill(cr);
    }
    ui_.popClip();

    Zone zone;
    zone.id = id;
    zone.rect = r;
    zone.press = [this, inner, shift] {
        password_.focus(true);
        const auto dots = static_cast<long>(std::lround((ui_.pressX() - inner.x + shift) / kDotStep));
        const std::string& text = password_.text();
        size_t at = 0;
        for (long i = 0; i < dots && at < text.size(); ++i) {
            ++at;
            while (at < text.size() && (static_cast<unsigned char>(text[at]) & 0xc0) == 0x80) ++at;
        }
        password_.setCursor(at);
    };
    ui_.add(std::move(zone));
}

void RightDialogs::drawBluetooth(const Frame& f) {
    const Theme& theme = env_.theme;
    cairo_t* cr = ui_.cr;
    drawTitle(f, ui_.tr("Bluetooth devices"));
    const Rect list{f.box.x, f.box.y + 68, f.box.w, std::max(0.0, f.bottom - 16 - f.box.y - 68)};
    const auto& devices = env_.bluez.devices();
    const double small = theme.pixelSize.small;
    const double smaller = theme.pixelSize.smaller;
    const double nameH = ui_.textHeight(small);
    const double statusH = ui_.textHeight(smaller);
    const Color color = theme.color("colOnSurfaceVariant");
    const FxKey area = fxKey(kRightBluetooth, 1);
    std::erase_if(expanded_, [&](const std::string& path) {
        return std::none_of(devices.begin(), devices.end(), [&](const BluetoothDevice& d) { return d.path == path; });
    });

    const auto lineHeight = [&](const BluetoothDevice& d) {
        return d.connected || d.paired ? nameH + 2 + statusH : kRowHeight;
    };
    const auto isExpanded = [&](const BluetoothDevice& d) {
        return std::find(expanded_.begin(), expanded_.end(), d.path) != expanded_.end();
    };
    const auto rowHeight = [&](const BluetoothDevice& d) {
        return kRowPadding * 2 + lineHeight(d) + (isExpanded(d) ? 8 + kButtonHeight : 0);
    };
    double total = 0;
    for (const BluetoothDevice& d : devices) total += rowHeight(d);

    ui_.pushClip(list);
    const double offset = ui_.scroll(area, scroll_, list, total);
    double y = list.y - offset;
    for (const BluetoothDevice& d : devices) {
        const size_t hash = shortHash(d.path);
        const std::string path = d.path;
        const bool expanded = isExpanded(d);
        const double line = lineHeight(d);
        const double h = beginItem(fxKey(kRightBluetooth, 2, hash) & ~FxKey{1}, y, f, rowHeight(d), false, true, [this, path] {
            const auto it = std::find(expanded_.begin(), expanded_.end(), path);
            if (it != expanded_.end()) expanded_.erase(it);
            else expanded_.push_back(path);
        });
        double at = y + kRowPadding;
        drawSymbol(cr, deviceSymbol(d.icon), theme, kIcon, {f.x, at + (line > kRowHeight ? 1 : 0), kIcon, line}, color);
        const double textX = f.x + kIcon + 10;
        const double textW = f.w - 2 * (kIcon + 10);
        const std::string name = d.name.empty() ? ui_.tr("Unknown device") : d.name;
        if (d.connected || d.paired) {
            ui_.text(name, small, {textX, at - 1, textW, nameH}, color);
            if (d.paired) {
                std::string status = d.connected ? ui_.tr("Connected") : ui_.tr("Paired");
                if (d.battery) status += " • " + std::to_string(std::lround(*d.battery * 100)) + "%";
                ui_.text(status, smaller, {textX, at + nameH + 2, textW, statusH}, theme.color("colSubtext"));
            }
        } else {
            ui_.text(name, small, {textX, at + std::floor((line - nameH) / 2) - 1, textW, nameH}, color);
        }
        const double turn = ui_.fx.value(fxKey(kRightBluetooth, 3, hash), 0, expanded ? 180 : 0, theme.animation.elementMoveFast);
        drawSymbol(cr, "keyboard_arrow_down", theme, kIcon, {f.x + f.w - kIcon, at, kIcon, line}, theme.color("colOnLayer3"), turn);
        if (expanded) {
            at += line + 8;
            const std::string use = d.connected ? ui_.tr("Disconnect") : ui_.tr("Connect");
            const std::string pair = d.paired ? ui_.tr("Forget") : ui_.tr("Always connect");
            const double useW = ui_.dialogButtonWidth(use);
            const double pairW = ui_.dialogButtonWidth(pair);
            const Color clear = withAlpha(theme.color("colLayer3"), 0);
            const ButtonLook pairLook = d.paired ? ButtonLook{theme.color("colError"), theme.color("colErrorHover"),
                                                              theme.color("colErrorActive")}
                                                 : ButtonLook{clear, clear, theme.color("colLayer3Hover")};
            const ButtonLook useLook{theme.color("colPrimary"), theme.color("colPrimaryHover"), theme.color("colPrimaryActive")};
            const Color pairText = theme.color(d.paired ? "colOnError" : "colPrimary");
            const Color useText = theme.color("colOnPrimary");
            ui_.dialogButton(fxKey(kRightBluetooth, 4, hash), {f.x + f.w - useW - 5 - pairW, at, pairW, kButtonHeight}, pair,
                             [this, path, paired = d.paired] { paired ? env_.bluez.forget(path) : env_.bluez.pair(path); }, true,
                             &pairLook, &pairText);
            ui_.dialogButton(fxKey(kRightBluetooth, 5, hash), {f.x + f.w - useW, at, useW, kButtonHeight}, use,
                             [this, path, on = d.connected] { on ? env_.bluez.disconnect(path) : env_.bluez.connect(path); }, true,
                             &useLook, &useText);
        }
        endItem();
        y += h;
    }
    ui_.scrollBar(area, scroll_, list, total, offset);
    ui_.popClip();

    if (env_.bluez.discovering()) drawProgress(f.box.x, f.box.y + 65, f.box.w);
    else drawSeparator(f.box.x, f.box.y + 67, f.box.w);
    drawSeparator(f.box.x, f.bottom - 16, f.box.w);
    drawButtons(f, "apps.bluetooth");
}

// ConfigSwitch
void RightDialogs::switchRow(size_t index, double x, double y, double w, const char* icon, const std::string& text,
                             bool checked, const std::string& tooltip, std::function<void(bool)> changed) {
    const Theme& theme = env_.theme;
    const FxKey id = fxKey(kRightNight, index + 1);
    const Color hover = theme.color("colLayer1Hover");
    Zone zone;
    zone.id = id;
    zone.rect = {x, y, w, 40};
    zone.tooltip = tooltip;
    zone.click = [changed = std::move(changed), checked] { changed(!checked); };
    ui_.button(std::move(zone), {withAlpha(hover, 0), hover, theme.color("colLayer1Active"),
                                 static_cast<double>(theme.rounding.small)});
    const Color color = theme.color("colOnSecondaryContainer");
    drawSymbol(ui_.cr, icon, theme, kIcon, {x + 9, y + 8, kIcon, 24}, color);
    const double textH = ui_.textHeight(theme.pixelSize.small);
    // The button's own font has no variable axes, so Qt applies optical sizing
    // (opsz = the pixel size): wider and heavier than StyledText.
    TextStyle style = styledText(theme, text, theme.pixelSize.small);
    style.variations = "opsz=" + std::to_string(static_cast<int>(style.pixelSize));
    drawText(ui_.cr, text, style, {x + 37, y + std::floor((40 - textH) / 2), w - 37 - 57, textH}, color, HAlign::Left, true);
    ui_.toggle(id, {x + w - 8 - 39, y + 8, 39, 24}, checked, ui_.down(id));
}

void RightDialogs::drawNightLight(const Frame& f) {
    const Theme& theme = env_.theme;
    drawTitle(f, ui_.tr("Eye protection"));
    const double headerH = sectionHeight();
    double y = f.box.y + kPadding + 28 + kSpacing;
    // A WindowDialogSectionHeader with its separator; leaves `y` at the column.
    const auto section = [&](const std::string& title) {
        const TextStyle style{theme.fontFamily.title, static_cast<double>(theme.pixelSize.large), theme.variableAxes.title};
        drawText(ui_.cr, title, style, {f.x, y - 1, f.w, headerH}, theme.m3("m3onBackground"), HAlign::Left, false);
        y += headerH + kSpacing;
        drawSeparator(f.x, y - 7, f.w);
    };
    const auto slider = [&](size_t index, double position, const std::vector<double>& stops,
                            const std::function<std::string(double)>& tip, std::function<void(double)> moved) {
        ui_.slider(fxKey(kRightNight, index), {f.x + 4 + 4, y, f.w - 16, kSliderHeight}, position, 18, stops, tip, std::move(moved));
        y += kSliderHeight + kSpacing;
    };
    const auto percent = [](double v) { return std::to_string(std::lround(v * 100)) + "%"; };

    section(ui_.tr("Night Light"));
    switchRow(0, f.x, y, f.w, "check", ui_.tr("Enable now"), env_.nightLight.temperatureActive(), {},
              [this](bool on) { env_.nightLight.toggleTemperature(on); });
    switchRow(1, f.x, y + 40, f.w, "night_sight_auto", ui_.tr("Automatic"),
              env_.config.getBool("light.night.automatic", false), {}, [this](bool on) {
                  env_.config.set("light.night.automatic", on);
                  env_.nightLight.setSchedule(nightLightSchedule(env_.config));
              });
    y += 80;
    const double labelH = ui_.textHeight(theme.pixelSize.small);
    ui_.text(ui_.tr("Intensity"), theme.pixelSize.small, {f.x + 4, y - 1, f.w - 8, labelH}, theme.color("colSubtext"));
    y += labelH - 2;
    constexpr double kWarm = 1200;
    constexpr double kCold = 6500;
    const double temperature = env_.config.getDouble("light.night.colorTemperature", 5000);
    slider(20, std::clamp((temperature - kCold) / (kWarm - kCold), 0.0, 1.0), {(5000 - kCold) / (kWarm - kCold), 1},
           [](double v) { return std::to_string(std::lround(kCold + v * (kWarm - kCold))) + "K"; },
           [this](double v) {
               env_.config.set("light.night.colorTemperature", static_cast<int>(std::lround(kCold + v * (kWarm - kCold))));
               env_.nightLight.setSchedule(nightLightSchedule(env_.config));
           });

    section(ui_.tr("Anti-flashbang (experimental)"));
    switchRow(2, f.x, y, f.w, "filter", ui_.tr("Content adjustment"), env_.toggles.antiFlashbang(),
              ui_.tr("<b>Dims screen content</b> as needed.<br><br>Pros: Immediately responsive<br>Cons: Expensive and can hurt "
                     "color accuracy<br><br><i>Uses a Hyprland screen shader</i>"),
              [this](bool on) { env_.toggles.setAntiFlashbang(on, false); });
    switchRow(3, f.x, y + 40, f.w, "light_mode", ui_.tr("Brightness adjustment"),
              env_.config.getBool("light.antiFlashbang.enable", false),
              ui_.tr("Adapts the <b>display (physical screen) brightness</b><br><br>Pros: Less expensive, retains colors<br>Cons: "
                     "Not immediately responsive<br><br><i>Adjusts display brightness after each Hyprland IPC event</i>"),
              [this](bool on) { env_.config.set("light.antiFlashbang.enable", on); });
    y += 80 + kSpacing;

    section(ui_.tr("Brightness"));
    const Brightness::Monitor* monitor = env_.brightness.monitor(env_.screen);
    slider(21, monitor ? monitor->brightness : 0, {1}, percent, [this](double v) { env_.brightness.set(env_.screen, v); });

    section(ui_.tr("Gamma"));
    constexpr double lower = NightLight::kGammaLowerLimit;
    slider(22, (env_.nightLight.gamma() - lower) / (100 - lower), {1},
           [](double v) { return std::to_string(std::lround(lower + v * (100 - lower))) + "%"; },
           [this](double v) { env_.nightLight.setGamma(lower + v * (100 - lower)); });
    drawButtons(f, nullptr);
}

void RightDialogs::drawVolume(const Frame& f) {
    const Theme& theme = env_.theme;
    cairo_t* cr = ui_.cr;
    const int page = kind_ == RightDialog::AudioOutput ? 0 : 1;
    drawTitle(f, ui_.tr(page == 0 ? "Audio output" : "Audio input"));
    drawSeparator(f.x, f.box.y + 60, f.w);
    drawButtons(f, "apps.volumeMixer");

    const Rect combo{f.x, f.bottom - kSpacing - 6 - 40, f.w, 40};
    const Rect list{f.box.x, f.box.y + 61, f.box.w, std::max(0.0, combo.y - f.box.y - 61)};
    const auto& streams = mixer_.streams[page];
    const FxKey area = fxKey(kRightVolume, 1);
    const double small = theme.pixelSize.small;
    const double textH = ui_.textHeight(small);
    const double rowH = std::max(kMixerIconSize, textH + kSliderHeight - 4);
    const double total = streams.empty() ? 0 : 14 + 12 + static_cast<double>(streams.size()) * (rowH + 4) - 4;
    ui_.pushClip(list);
    const double offset = ui_.scroll(area, scroll_, list, total);
    double y = list.y + 14 - offset;
    if (!ui_.down(fxKey(kRightVolume, 3, static_cast<size_t>(std::max(0, dragged_))))) dragged_ = -1;
    for (size_t i = 0; i < streams.size(); ++i, y += rowH + 4) {
        if (y + rowH < list.y || y > list.bottom()) continue;
        const MixerStream& s = streams[i];
        MixerEntryRects e;
        e.row = {list.x + 20, y, list.w - 40, rowH};
        e.icon = {e.row.x, y + (rowH - kMixerIconSize) / 2, kMixerIconSize, kMixerIconSize};
        const double textX = e.row.x + kMixerIconSize + 6;
        e.text = {textX, y - 1, e.row.right() - textX, textH};
        e.slider = {textX, y + textH - 4, e.text.w, kSliderHeight};
        const bool held = dragged_ == static_cast<int>(i);
        const double value = held ? draggedValue_ : std::clamp(s.volume, 0.0, 1.0);
        Zone mute;
        mute.id = fxKey(kRightVolume, 2, i);
        mute.rect = e.icon;
        mute.tooltip = ui_.tr(s.muted ? "Click to unmute" : "Click to mute");
        mute.click = [this, page, i] {
            if (i >= mixer_.streams[page].size()) return;
            MixerStream& stream = mixer_.streams[page][i];
            stream.muted = !stream.muted;
            env_.spawn({"pactl", page == 0 ? "set-sink-input-mute" : "set-source-output-mute", std::to_string(stream.index),
                        stream.muted ? "1" : "0"});
        };
        ui_.add(std::move(mute));
        ui_.slider(fxKey(kRightVolume, 3, i), e.slider, value, 18, {1},
                   [](double v) { return std::to_string(std::lround(v * 100)) + "%"; }, [this, page, i](double v) {
                       if (i >= mixer_.streams[page].size()) return;
                       if (dragged_ != static_cast<int>(i)) sentPercent_ = -1;
                       dragged_ = static_cast<int>(i);
                       draggedValue_ = v;
                       const int percent = static_cast<int>(std::lround(v * 100));
                       if (percent == sentPercent_) return;  // one pactl per percent
                       sentPercent_ = percent;
                       MixerStream& stream = mixer_.streams[page][i];
                       stream.volume = v;
                       env_.spawn({"pactl", page == 0 ? "set-sink-input-volume" : "set-source-output-volume",
                                   std::to_string(stream.index), std::to_string(std::lround(v * 65536))});
                   });
        drawMixerEntry(cr, theme, ui_.measurer, e, s, icons_ ? icons_->get(s) : nullptr, page, value, held);
    }
    if (streams.empty()) drawMixerPlaceholder(cr, theme, ui_.measurer, list, ui_.tr("No applications"));
    ui_.scrollBar(area, scroll_, list, total, offset);
    ui_.popClip();

    const FxKey comboId = fxKey(kRightVolume, 4);
    const int current = mixer_.currentDevice(page);
    const Color rest = theme.color("colSecondaryContainer");
    const Color bg = ui_.down(comboId) && !popup_ ? theme.color("colSecondaryContainerActive")
                     : ui_.hovered(comboId)       ? theme.color("colSecondaryContainerHover")
                                                  : rest;
    drawComboBox(cr, theme, ui_.measurer, combo,
                 current >= 0 ? &mixer_.devices[page][static_cast<size_t>(current)].friendly : nullptr,
                 ui_.fx.color(comboId, rest, bg, theme.animation.elementMoveFast), popup_);
    Zone zone;
    zone.id = comboId;
    zone.rect = combo;
    zone.click = [this] { popup_ = true; };
    ui_.add(std::move(zone));
    if (popup_) drawPopup(combo);
}

void RightDialogs::drawPopup(const Rect& combo) {
    const Theme& theme = env_.theme;
    cairo_t* cr = ui_.cr;
    const int page = kind_ == RightDialog::AudioOutput ? 0 : 1;
    const auto& devices = mixer_.devices[page];
    const int current = mixer_.currentDevice(page);
    const auto count = static_cast<double>(devices.size());
    const double listH = count * kPopupItem + std::max(0.0, count - 1) * 2;
    const Rect popup{combo.x, combo.bottom() + 4, combo.w, std::min(listH + 16, 300.0)};
    // CloseOnPressOutsideParent
    ui_.block(fxKey(kRightVolume, 5), ui_.window, [this] { popup_ = false; });
    drawShadow(cr, popup, theme.rounding.normal, theme.color("colShadow"), 0.9 * theme.sizes.elevationMargin);
    fillRounded(cr, popup, theme.rounding.normal, theme.m3("m3surfaceContainerHigh"));
    ui_.block(fxKey(kRightVolume, 6), popup);
    ui_.pushClip({popup.x + 8, popup.y + 8, popup.w - 16, popup.h - 16});
    double y = popup.y + 8;
    for (size_t i = 0; i < devices.size(); ++i, y += kPopupItem + 2) {
        const bool chosen = static_cast<int>(i) == current;
        const Rect item{popup.x + 8, y, popup.w - 16, kPopupItem};
        Zone zone;
        zone.id = fxKey(kRightVolume, 7, i);
        zone.rect = item;
        zone.click = [this, page, i] {
            popup_ = false;
            if (i >= mixer_.devices[page].size()) return;
            const std::string name = mixer_.devices[page][i].name;
            env_.spawn({"pactl", page == 0 ? "set-default-sink" : "set-default-source", name});
            mixer_.defaults[page] = name;
        };
        const bool down = ui_.down(zone.id);
        const Color rest = chosen ? theme.color("colSecondaryContainer") : withAlpha(theme.color("colLayer3"), 0);
        const Color bg = !ui_.hovered(zone.id) ? rest
                         : chosen ? theme.color(down ? "colSecondaryContainerActive" : "colSecondaryContainerHover")
                                  : theme.color(down ? "colLayer3Active" : "colLayer3Hover");
        fillRounded(cr, item, theme.rounding.small, ui_.fx.color(zone.id, bg, theme.animation.elementMoveFast));
        ui_.text(devices[i].friendly, theme.pixelSize.small, {item.x + 12, item.y + 11, item.w - 24, 19},
                 theme.color(chosen ? "colOnSecondaryContainer" : "colOnLayer3"));
        ui_.add(std::move(zone));
    }
    ui_.popClip();
}

}  // namespace codenamemeep
