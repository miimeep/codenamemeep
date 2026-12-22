#include "rightbar/right.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "rightbar/toggleservice.h"
#include "ui/shapes.h"

namespace codenamemeep {

namespace {

constexpr double kPadding = 10;  // sidebarPadding
constexpr double kHeaderHeight = 48;
constexpr double kStatusHeight = 36;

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
    : env_(std::move(env)), ui_(env_.theme, env_.translation), quick_(ui_, env_, [this](RightDialog d) { dialogs_.open(d); }), dialogs_(ui_, env_), todo_(env_.todoFile) {
    todo_.load();
    bottom_ = std::make_unique<BottomGroup>(ui_, env_, todo_);
    std::ifstream in(env_.iconsDir / (env_.distroIcon + ".svg"));
    distro_.parse({std::istreambuf_iterator<char>(in), {}});
    env_.toggles.refresh(quick_.shownTypes());
    if (env_.notificationEnv) {
        NotificationPopup::Env list = env_.notificationEnv();
        list.list = true;
        list_ = std::make_unique<NotificationPopup>(std::move(list));
        list_->update();
    }
}

void RightSidebar::notificationsChanged() {
    if (list_) list_->update();
    ui_.dirty = true;
}

void RightSidebar::setScale(int scale) {
    if (list_) list_->setScale(scale);
}

void RightSidebar::appendPollFds(std::vector<pollfd>& fds) {
    if (list_) list_->appendPollFds(fds);
}

void RightSidebar::dispatch(const std::vector<pollfd>& fds, size_t first) {
    if (list_) list_->dispatch(fds, first);
}

bool RightSidebar::overList(double x, double y) const {
    return list_ && ui_.at(x, y) == fxKey(kRightNotifications, 1);
}

void RightSidebar::pointerMotion(double x, double y) {
    ui_.motion(x, y);
    if (!list_) return;
    const bool over = overList(x, y);
    if (over || listPressed_) {
        list_->pointerMotion(x - listRect_.x, y - listRect_.y);
    } else if (listHovered_) {
        list_->pointerLeave();
    }
    listHovered_ = over;
}

void RightSidebar::pointerLeave() {
    ui_.leave();
    if (list_ && (listHovered_ || listPressed_)) list_->pointerLeave();
    listHovered_ = listPressed_ = false;
}

void RightSidebar::press(double x, double y, uint32_t button) {
    if (list_ && overList(x, y)) {
        listPressed_ = true;
        list_->press(x - listRect_.x, y - listRect_.y, button);
    }
    ui_.press(x, y, button);
}

void RightSidebar::release(double x, double y, uint32_t button) {
    if (list_ && listPressed_) {
        listPressed_ = false;
        list_->release(x - listRect_.x, y - listRect_.y, button);
        if (!overList(x, y)) list_->pointerLeave();
    }
    ui_.release(x, y, button);
}

void RightSidebar::wheel(double steps, bool detents) {
    if (list_ && overList(ui_.pointerX(), ui_.pointerY())) {
        list_->wheel(0, steps, detents);
        return;
    }
    ui_.wheel(steps, detents);
}

void RightSidebar::readUptime(Clock::time_point now) {
    std::ifstream in(env_.uptimeFile);
    double seconds = 0;
    in >> seconds;
    uptime_ = uptimeText(seconds);
    uptimeDue_ = now + std::chrono::milliseconds(static_cast<int>((60 - std::fmod(seconds, 60)) * 1000) + 20);
}

void RightSidebar::setKeyboardFocus(bool focused) {
    ui_.active = focused;
    ui_.dirty = true;
}

std::optional<Rect> RightSidebar::partialRect(Clock::time_point now) const {
    if (ui_.dirty || ui_.animating() || bottom_->animating() || (list_ && list_->needsDraw())) return std::nullopt;
    if (dialogs_.visible()) return dialogs_.progressRect();
    return bottom_->liveRect(now);
}

void RightSidebar::drawPartial(cairo_t* cr, Clock::time_point now) {
    ui_.cr = cr;
    ui_.now = now;
    if (dialogs_.visible()) dialogs_.drawProgressOnly();
    else bottom_->drawLive();
    ui_.cr = nullptr;
}

void RightSidebar::paste(const std::string& text) {
    if (dialogs_.shown()) dialogs_.paste(text);
    else bottom_->paste(text);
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
    y += quickHeight + kPadding;
    const double bottomH = bottom_->height();
    const double bottomY = card.bottom() - kPadding - bottomH;
    drawCentre({x, y, w, std::max(0.0, bottomY - kPadding - y)});
    bottom_->draw({x, bottomY, w, bottomH});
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

// CenterWidgetGroup: NotificationList with its status row.
void RightSidebar::drawCentre(const Rect& box) {
    const Theme& theme = env_.theme;
    cairo_t* cr = ui_.cr;
    fillRounded(cr, box, theme.rounding.normal, theme.color("colLayer1"));
    const Rect inner{box.x + 5, box.y + 5, box.w - 10, box.h - 10};
    const Rect status{inner.x, inner.bottom() - kStatusHeight, inner.w, kStatusHeight};
    listRect_ = {inner.x, inner.y, inner.w, std::max(0.0, status.y - 5 - inner.y)};
    const bool empty = env_.notifications.list().empty();

    if (list_) {
        list_->setSize(listRect_.w, listRect_.h);
        // Clipped and masked by a rounded rectangle (OpacityMask).
        cairo_save(cr);
        cairo_translate(cr, listRect_.x, listRect_.y);
        cairo_surface_t* tips = cairo_recording_surface_create(CAIRO_CONTENT_COLOR_ALPHA, nullptr);
        cairo_t* overlay = cairo_create(tips);
        list_->setOverlay(overlay, {-listRect_.x, -listRect_.y, ui_.window.w, ui_.window.h});
        cairo_push_group(cr);
        list_->draw(cr, ui_.now);
        cairo_pop_group_to_source(cr);
        cairo_new_path(cr);
        roundedRect(cr, {0, 0, listRect_.w, listRect_.h}, theme.rounding.normal);
        cairo_fill(cr);
        list_->setOverlay(nullptr, {-listRect_.x, -listRect_.y, ui_.window.w, ui_.window.h});
        cairo_destroy(overlay);
        cairo_set_source_surface(cr, tips, 0, 0);
        cairo_paint(cr);
        cairo_surface_destroy(tips);
        cairo_restore(cr);
        Zone zone;
        zone.id = fxKey(kRightNotifications, 1);
        zone.rect = listRect_;
        ui_.add(std::move(zone));
    }

    // PagePlaceholder: fades in, sliding down 30 px and turning the shape.
    const double shown = ui_.fx.value(fxKey(kRightNotifications, 2), empty ? 1 : 0, theme.animation.elementMoveEnter);
    if (shown > 0) {
        const Rect area{inner.x, inner.y - 30 * (1 - shown), inner.w, inner.h};
        const double iconSize = 56;
        const TextStyle symbol = materialSymbol(theme, iconSize, 0);
        const double symbolH = ui_.measurer.lineHeight(symbol);
        const double shapeSize = std::max(iconSize, symbolH) + 24;
        const std::string text = ui_.tr("Nothing");
        const double textH = ui_.textHeight(theme.pixelSize.small);
        const double columnH = shapeSize + 5 + textH;
        const double top = std::round(area.y + (area.h - columnH) / 2);
        const Rect shape{std::round(area.x + (area.w - shapeSize) / 2), top, shapeSize, shapeSize};
        if (shown < 1) cairo_push_group(cr);
        cairo_save(cr);
        appendMaterialShape(cr, MaterialShapeKind::Ghostish, shape, -30 * (1 - shown));
        setColor(cr, theme.color("colSecondaryContainer"));
        cairo_fill(cr);
        cairo_restore(cr);
        // The symbol turns with the shape: drawn flat, then rotated.
        const auto glyph = [&](cairo_t* on) {
            drawSymbol(on, "notifications_active", theme, iconSize, shape, theme.color("colOnSecondaryContainer"));
        };
        if (shown < 1) {
            cairo_push_group(cr);
            glyph(cr);
            cairo_pattern_t* flat = cairo_pop_group(cr);
            cairo_save(cr);
            cairo_translate(cr, shape.cx(), shape.cy());
            cairo_rotate(cr, -30 * (1 - shown) * M_PI / 180);
            cairo_translate(cr, -shape.cx(), -shape.cy());
            cairo_set_source(cr, flat);
            cairo_paint(cr);
            cairo_restore(cr);
            cairo_pattern_destroy(flat);
        } else {
            glyph(cr);
        }
        ui_.text(text, theme.pixelSize.small, {area.x, shape.bottom() + 5 - 1, area.w, textH}, theme.m3("m3outline"),
                 HAlign::Center, false);
        if (shown < 1) {
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, shown);
        }
    }

    // The status row (ButtonGroup of NotificationStatusButtons).
    const bool silent = env_.notifications.silent();
    const double side0 = 22 + 46;
    const std::string count = ui_.tr("%1 notifications", std::to_string(env_.notifications.list().size()));
    const auto width = [&](int i, double base) {
        return std::round(ui_.fx.value(fxKey(kRightNotifications, 3, static_cast<size_t>(i)), base,
                                       ui_.down(fxKey(kRightNotifications, 4, static_cast<size_t>(i))) ? base + 6 : base,
                                       theme.animation.clickBounce));
    };
    const double leftW = width(0, side0);
    const double rightW = width(2, side0);
    const Rect buttons[3] = {{status.x, status.y, leftW, kStatusHeight},
                             {status.x + leftW + 5, status.y, status.w - leftW - rightW - 10, kStatusHeight},
                             {status.right() - rightW, status.y, rightW, kStatusHeight}};
    for (int i = 0; i < 3; ++i) {
        const FxKey id = fxKey(kRightNotifications, 4, static_cast<size_t>(i));
        const bool toggled = i == 0 && silent;
        const bool enabled = i != 1;
        const bool down = enabled && ui_.down(id);
        const bool hover = enabled && ui_.hovered(id);
        const Color bg = !enabled ? theme.color("colLayer2")
                         : toggled ? theme.color(down ? "colPrimaryActive" : hover ? "colPrimaryHover" : "colPrimary")
                                   : theme.color(down ? "colLayer2Active" : hover ? "colLayer2Hover" : "colLayer2");
        const double radius = ui_.fx.value(fxKey(kRightNotifications, 5, static_cast<size_t>(i)), down ? theme.rounding.small : 18,
                                           theme.animation.elementMoveFast);
        fillRounded(cr, buttons[i], radius, bg);
        const Color fg = toggled ? theme.m3("m3onPrimary") : theme.color("colOnLayer1");
        if (i == 1) {
            const double textH = ui_.textHeight(theme.pixelSize.small);
            ui_.text(count, theme.pixelSize.small, {buttons[i].x, buttons[i].y + std::floor((kStatusHeight - textH) / 2) - 1, buttons[i].w, textH},
                     fg, HAlign::Center, false);
            continue;
        }
        const double icon = theme.pixelSize.huge;
        drawSymbol(cr, i == 0 ? "notifications_paused" : "delete_sweep", theme, icon,
                   {buttons[i].x + (buttons[i].w - icon) / 2, buttons[i].y - 1, icon, kStatusHeight}, fg);
        Zone zone;
        zone.id = id;
        zone.rect = buttons[i];
        zone.press = [this, i] { statusClick_ = i; };
        if (i == 0) zone.click = [this, silent] { env_.notifications.setSilent(!silent); };
        else zone.click = [this] { env_.notifications.discardAll(); };
        ui_.add(std::move(zone));
    }
}

void RightSidebar::key(uint32_t keysym, const std::string& text, KeyModifiers mods) {
    if (dialogs_.key(keysym, text, mods)) return;
    if (bottom_->key(keysym, text, mods)) return;
    if (keysym == XKB_KEY_Escape) env_.close();
}

void RightSidebar::tick(Clock::time_point now) {
    ui_.tick(now);
    dialogs_.tick(now);
    bottom_->tick(now);
    if (list_) list_->tick(now);
    if (now >= uptimeDue_) ui_.dirty = true;
}

int RightSidebar::timeoutMs(Clock::time_point now) const {
    int out = static_cast<int>(std::max<long long>(
        0, std::chrono::duration_cast<std::chrono::milliseconds>(uptimeDue_ - now).count() + 1));
    for (const int part : {ui_.timeoutMs(now), dialogs_.timeoutMs(now), bottom_->timeoutMs(now),
                           list_ ? list_->timeoutMs(now) : -1}) {
        if (part >= 0) out = std::min(out, part);
    }
    return out;
}

}  // namespace codenamemeep
