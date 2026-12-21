#include "rightbar/right.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "rightbar/toggleservice.h"

namespace codenamemeep {

namespace {

constexpr double kPadding = 10;  // sidebarPadding
constexpr double kHeaderHeight = 48;

}  // namespace

std::string uptimeText(double seconds) {
    const auto total = static_cast<long long>(seconds);
    const long long days = total / 86400;
    const long long hours = total % 86400 / 3600;
    const long long minutes = total % 3600 / 60;
    std::string out;
    if (days > 0) out = std::to_string(days) + "d";
    if (hours > 0) out += (out.empty() ? "" : ", ") + std::to_string(hours) + "h";
    if (minutes > 0 || out.empty()) out += (out.empty() ? "" : ", ") + std::to_string(minutes) + "m";
    return out;
}

RightSidebar::RightSidebar(RightEnv env)
    : env_(std::move(env)), ui_(env_.theme, env_.translation), quick_(ui_, env_, [this](RightDialog d) { dialogs_.open(d); }), dialogs_(ui_, env_) {
    std::ifstream in(env_.iconsDir / (env_.distroIcon + ".svg"));
    distro_.parse({std::istreambuf_iterator<char>(in), {}});
    env_.toggles.refresh(quick_.shownTypes());
}

void RightSidebar::readUptime(Clock::time_point now) {
    std::ifstream in("/proc/uptime");
    double seconds = 0;
    in >> seconds;
    uptime_ = uptimeText(seconds);
    uptimeDue_ = now + std::chrono::milliseconds(static_cast<int>((60 - std::fmod(seconds, 60)) * 1000) + 20);
}

void RightSidebar::setKeyboardFocus(bool focused) {
    ui_.active = focused;
    ui_.dirty = true;
}

std::optional<Rect> RightSidebar::partialRect() const {
    if (ui_.dirty || ui_.animating()) return std::nullopt;
    return dialogs_.progressRect();
}

void RightSidebar::drawPartial(cairo_t* cr, Clock::time_point now) {
    ui_.cr = cr;
    ui_.now = now;
    dialogs_.drawProgressOnly();
    ui_.cr = nullptr;
}

void RightSidebar::paste(const std::string& text) {
    dialogs_.paste(text);
    ui_.dirty = true;
}

void RightSidebar::draw(cairo_t* cr, double width, double height, Clock::time_point now) {
    const Theme& theme = env_.theme;
    if (now >= uptimeDue_) readUptime(now);
    ui_.begin(cr, {0, 0, width, height}, now);
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_restore(cr);

    const double gap = theme.sizes.hyprlandGapsOut;
    const double side = theme.sizes.elevationMargin;
    const Rect card{side, gap, width - side - gap, height - 2 * gap};
    const double radius = theme.rounding.screenRounding - gap + 1;
    drawShadow(cr, card, radius, theme.color("colShadow"), 0.9 * theme.sizes.elevationMargin);
    fillRounded(cr, card, radius, theme.color("colLayer0"));
    strokeRoundedBorder(cr, card, radius, theme.color("colLayer0Border"));

    const double x = card.x + kPadding;
    const double w = card.w - 2 * kPadding;
    double y = card.y + kPadding + 5;
    const Rect header{x, y, w, kHeaderHeight};
    y += kHeaderHeight + kPadding;
    Rect sliders{x, y, w, quick_.slidersHeight()};
    if (sliders.h > 0) y += sliders.h + kPadding;
    const double quickHeight = quick_.height(w);
    const double quickY = y;

    drawHeader(header);
    if (sliders.h > 0) quick_.drawSliders(sliders);
    quick_.draw(x, quickY, w, quickHeight);
    dialogs_.draw(card, radius);
    ui_.end();
}

void RightSidebar::drawHeader(const Rect& row) {
    const Theme& theme = env_.theme;
    cairo_t* cr = ui_.cr;
    const std::string text = ui_.tr("Up %1", uptime_);
    const double textW = std::ceil(ui_.textWidth(text, theme.pixelSize.normal));
    const Rect pill{row.x, row.y, 25 + 8 + textW + 24, row.h};
    fillRounded(cr, pill, pill.h / 2, theme.color("colLayer1"));
    setColor(cr, theme.color("colOnLayer0"));
    distro_.render(cr, pill.x + 12, pill.y + 11, 25, 25);
    const double textH = ui_.textHeight(theme.pixelSize.normal);
    ui_.text(text, theme.pixelSize.normal, {pill.x + 12 + 33, pill.y + std::floor((pill.h - textH) / 2) - 2, textW, textH},
             theme.color("colOnLayer0"), HAlign::Left, false);

    struct Button {
        const char* icon;
        std::string tooltip;
        std::function<void()> click;
    };
    std::vector<Button> buttons;
    if (quick_.android()) {
        buttons.push_back({"edit",
                           ui_.tr("Edit quick toggles") +
                               (quick_.editMode ? ui_.tr("\nLMB to enable/disable\nRMB to toggle size\nScroll to swap position") : ""),
                           [this] {
                               quick_.editMode = !quick_.editMode;
                               if (quick_.editMode) env_.toggles.refresh(quick_.shownTypes());
                           }});
    }
    buttons.push_back({"restart_alt", ui_.tr("Reload Hyprland & Quickshell"), [this] { env_.spawn({"hyprctl", "reload"}); }});
    buttons.push_back({"settings", ui_.tr("Settings"), [this] {
                           env_.close();
                           env_.openSettings();
                       }});
    buttons.push_back({"power_settings_new", ui_.tr("Session"), [this] { env_.openSession(); }});

    const auto count = static_cast<double>(buttons.size());
    std::vector<double> preferred;
    for (size_t i = 0; i < buttons.size(); ++i) {
        const double extra = ui_.fx.value(fxKey(kRightHeader, 2, i), 0, ui_.down(fxKey(kRightHeader, 1, i)) ? 20 : 0,
                                          theme.animation.clickBounce);
        preferred.push_back(std::ceil(40 + extra - 1e-6));
    }
    const auto widths = buttonGroupWidths(preferred, headerClick_, count * 40);
    const double total = count * 40 + (count - 1) * 5 + 8;
    // The group's corners follow its outer buttons.
    const auto corner = [&](size_t i) { return (ui_.down(fxKey(kRightHeader, 1, i)) ? theme.rounding.small : 20.0) + 4; };
    const double left = corner(0);
    const double right = corner(buttons.size() - 1);
    fillRounded(cr, {row.right() - total, row.y, total, row.h}, CornerRadii{left, right, right, left}, theme.color("colLayer1"));
    double at = row.right() - total + 4;
    for (size_t i = 0; i < buttons.size(); ++i) {
        Zone zone;
        zone.tooltip = buttons[i].tooltip;
        zone.press = [this, i] { headerClick_ = static_cast<int>(i); };
        zone.click = buttons[i].click;
        const bool toggled = quick_.android() && i == 0 && quick_.editMode;
        drawQuickToggleButton(ui_, fxKey(kRightHeader, 1, i), {std::round(at), row.y + 4, std::round(widths[i]), 40},
                              buttons[i].icon, toggled, std::move(zone));
        at += widths[i] + 5;
    }
}

void RightSidebar::key(uint32_t keysym, const std::string& text, KeyModifiers mods) {
    if (dialogs_.key(keysym, text, mods)) return;
    if (keysym == XKB_KEY_Escape) env_.close();
}

void RightSidebar::tick(Clock::time_point now) {
    ui_.tick(now);
    dialogs_.tick(now);
    if (now >= uptimeDue_) ui_.dirty = true;
}

int RightSidebar::timeoutMs(Clock::time_point now) const {
    int out = static_cast<int>(std::max<long long>(
        0, std::chrono::duration_cast<std::chrono::milliseconds>(uptimeDue_ - now).count() + 1));
    for (const int part : {ui_.timeoutMs(now), dialogs_.timeoutMs(now)}) {
        if (part >= 0) out = std::min(out, part);
    }
    return out;
}

}  // namespace codenamemeep
