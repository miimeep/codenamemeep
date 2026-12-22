#include "waffle/notificationcenter.h"

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <chrono>
#include <cmath>

#include "notifications/text.h"

namespace codenamemeep {

namespace {

constexpr double kVisualMargin = 12;
constexpr double kGap = 12;
constexpr double kEmptyHeight = 230;
constexpr double kDay = 41;
constexpr double kDaySpacing = 6;
constexpr double kDateHeader = 48;
constexpr double kFocusFooter = 47;

std::time_t monthStart(int offset) {
    std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    tm.tm_mday = 1;
    tm.tm_mon += offset;
    tm.tm_hour = 12;
    tm.tm_min = tm.tm_sec = 0;
    tm.tm_isdst = -1;
    return std::mktime(&tm);
}

}  // namespace

std::vector<WaffleCalendarDay> waffleCalendarMonth(int year, int month, int firstDayOfWeek, const std::tm& today) {
    std::tm first{};
    first.tm_year = year - 1900;
    first.tm_mon = month - 1;
    first.tm_mday = 1;
    first.tm_hour = 12;
    first.tm_isdst = -1;
    std::mktime(&first);
    const int lead = (first.tm_wday - firstDayOfWeek + 7) % 7;
    std::vector<WaffleCalendarDay> out;
    out.reserve(42);
    for (int i = 0; i < 42; ++i) {
        std::tm d = first;
        d.tm_mday = 1 - lead + i;
        d.tm_isdst = -1;
        std::mktime(&d);
        WaffleCalendarDay day;
        day.year = d.tm_year + 1900;
        day.month = d.tm_mon + 1;
        day.day = d.tm_mday;
        day.inMonth = day.month == month;
        day.today = d.tm_year == today.tm_year && d.tm_mon == today.tm_mon && d.tm_mday == today.tm_mday;
        out.push_back(day);
    }
    return out;
}

NotificationCenterView::NotificationCenterView(WaffleKit& kit, Env env) : kit_(kit), env_(std::move(env)) {
    slide_.jump(0);
    slide_.animateTo(1, waffleTransitions().open, Clock::now());
}

void NotificationCenterView::beginClose() {
    if (closing_) return;
    closing_ = true;
    slide_.animateTo(0, waffleTransitions().close, Clock::now());
    needsDraw = true;
}

double NotificationCenterView::calendarHeight() const {
    const double grid = 10 + 34 + 12 + kDay + 1 + 6 * kDay + 5 * kDaySpacing + 12;
    return 1 + kDateHeader + (collapsed_ ? 0 : 1 + grid) + 1 + kFocusFooter + 1;
}

PanelLayer NotificationCenterView::layer() const {
    PanelLayer l;
    l.layer = PanelLayer::Layer::Top;
    l.anchor = 1u | 2u | 8u;  // top, bottom, right: the height between the bar and the edge
    l.width = static_cast<int>(kContentWidth + 2 + kVisualMargin * 2);
    l.height = 0;
    l.keyboard = PanelLayer::Keyboard::OnDemand;
    l.inputEverywhere = true;
    l.focusGrab = !closing_;
    return l;
}

void NotificationCenterView::setSize(double width, double height) {
    width_ = width;
    height_ = height;
    needsDraw = true;
}

const NotificationCenterView::Target* NotificationCenterView::targetAt(double x, double y) const {
    for (auto it = targets_.rbegin(); it != targets_.rend(); ++it) {
        if (it->kind != Target::Kind::Group && it->kind != Target::Kind::Notification && it->rect.contains(x, y)) return &*it;
    }
    return nullptr;
}

WButtonState NotificationCenterView::stateOf(const Target& t) const {
    if (!inside_ || targetAt(px_, py_) != &t) return WButtonState::Rest;
    if (pressed_ && downButton_ == BTN_LEFT && t.rect.contains(downX_, downY_)) return WButtonState::Down;
    return WButtonState::Hover;
}

void NotificationCenterView::smallButton(cairo_t* cr, Target target, const std::string& icon, const std::string& text,
                                         bool checked) {
    // SmallBorderedIconButton / SmallBorderedIconAndTextButton.
    const WaffleColors& c = kit_.c();
    targets_.push_back(std::move(target));
    const Target& t = targets_.back();
    const WButtonState st = stateOf(t);
    fillRounded(cr, t.rect, WaffleLooks::radiusMedium, kit_.buttonColor(st, checked, c.bg2));
    if (!checked) strokeRoundedBorder(cr, t.rect, WaffleLooks::radiusMedium, c.bg2Border);
    const Color fg = checked ? c.accentFg : c.fg;
    double x = t.rect.x + (text.empty() ? (t.rect.w - 16) / 2 : 10);
    if (!icon.empty()) {
        kit_.fluent(cr, icon, {x, t.rect.cy() - 8, 16, 16}, fg, checked);
        x += 16 + 6;
    }
    if (!text.empty()) kit_.drawText(cr, text, kit_.text(), {x, t.rect.y, t.rect.right() - x - 8, t.rect.h}, fg);
}

double NotificationCenterView::drawSingle(cairo_t* cr, const Notification& n, const std::string& expandText, int group,
                                          double x, double y, double w, bool measure) {
    const WaffleColors& c = kit_.c();
    const double pad = 12;
    const double innerW = w - 2 * pad;
    const TextStyle summaryStyle = kit_.text(WaffleLooks::fontLarge);
    const TextStyle bodyStyle = kit_.text();
    std::string body;
    for (const BodyBlock& b : parseNotificationBody(processNotificationBody(n.body, n.appName),
                                                    env_.linkColor ? env_.linkColor() : "#60cdff")) {
        if (b.markup.empty()) continue;
        if (!body.empty()) body += "\n";
        body += b.markup;
    }
    const double headerH = 16;
    const double summaryH = std::max(kit_.measure("Ag", summaryStyle).height, 1.0);
    const double bodyH = body.empty() ? 0 : kit_.wrappedHeight(cr, body, bodyStyle, innerW, 6, true);
    const bool actions = !n.actions.empty();
    const double actionsH = actions ? kit_.measure("Ag", kit_.text(WaffleLooks::fontLarge)).height + 32 : 0;
    const double expandH = expandText.empty() ? 0 : 24;
    double h = pad + headerH + 19 + summaryH + 3 + bodyH + (actions ? 19 + actionsH : 0) + (expandH > 0 ? 19 + expandH : 0) + pad;
    if (measure) return h;
    const Rect card{x, y, w, h};
    targets_.push_back({Target::Kind::Notification, n.id, {}, card});
    const bool hovered = inside_ && card.contains(px_, py_) && listRect_.contains(px_, py_);
    fillRounded(cr, card, WaffleLooks::radiusMedium, c.bgPanelBody);
    strokeRoundedBorder(cr, card, WaffleLooks::radiusMedium, c.bgPanelSeparator);
    double cy = y + pad;
    // Header: the time, and the dismiss button while hovered.
    const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::system_clock::now().time_since_epoch()).count();
    kit_.drawText(cr, friendlyNotificationTime(n.time, nowMs), kit_.text(), {x + pad, cy, innerW - 30, headerH}, c.subfg);
    if (hovered) {
        const Rect dismiss{card.right() - pad - 4 - 22, cy - 3, 22, 22};
        targets_.push_back({Target::Kind::Dismiss, n.id, {}, dismiss});
        const WButtonState st = stateOf(targets_.back());
        fillRounded(cr, dismiss, WaffleLooks::radiusMedium, kit_.buttonColor(st, false, Color::transparentize(c.bg2, 1)));
        kit_.fluent(cr, "dismiss", {dismiss.cx() - 7, dismiss.cy() - 7, 14, 14}, c.fg);
    }
    cy += headerH + 19;
    kit_.drawText(cr, n.summary, summaryStyle, {x + pad, cy, innerW, summaryH}, c.fg);
    cy += summaryH + 3;
    if (!body.empty()) kit_.drawWrapped(cr, body, bodyStyle, {x + pad, cy, innerW, bodyH}, 6, c.subfg, false, true);
    cy += bodyH;
    if (actions) {
        cy += 19;
        const double gap = 4;
        const double bw = (innerW - gap * static_cast<double>(n.actions.size() - 1)) / static_cast<double>(n.actions.size());
        for (size_t i = 0; i < n.actions.size(); ++i) {
            const Rect b{x + pad + static_cast<double>(i) * (bw + gap), cy, bw, actionsH};
            targets_.push_back({Target::Kind::Action, n.id, n.actions[i].identifier, b});
            const WButtonState st = stateOf(targets_.back());
            fillRounded(cr, b, WaffleLooks::radiusMedium, kit_.buttonColor(st, false, c.bg2));
            strokeRoundedBorder(cr, b, WaffleLooks::radiusMedium, c.bg2Border);
            kit_.drawText(cr, n.actions[i].text, kit_.text(WaffleLooks::fontLarge), b, c.fg, HAlign::Center);
        }
        cy += actionsH;
    }
    if (expandH > 0) {
        cy += 19;
        const double tw = kit_.measure(expandText, kit_.text()).width + 16;
        const Rect b{x + pad, cy, tw, expandH};
        targets_.push_back({Target::Kind::Expand, group, {}, b});
        const WButtonState st = stateOf(targets_.back());
        fillRounded(cr, b, WaffleLooks::radiusMedium, kit_.buttonColor(st, false, Color::transparentize(c.bg2, 1)));
        kit_.drawText(cr, expandText, kit_.text(), b, c.fg, HAlign::Center);
    }
    return h;
}

double NotificationCenterView::drawGroup(cairo_t* cr, const NotificationGroup& g, int index, double x, double y, double w,
                                         bool measure) {
    const WaffleColors& c = kit_.c();
    const bool expanded = expanded_.count(g.appName) > 0;
    const size_t n = g.notifications.size();
    std::vector<const Notification*> shown;
    if (expanded) shown.assign(g.notifications.rbegin(), g.notifications.rend());
    else if (n > 0) shown.push_back(g.notifications.back());
    double h = 11 + 20 + 11;
    const double groupY = y;
    if (!measure) {
        const Rect header{x + 11, y + 11, w - 22, 20};
        const bool hovered = inside_ && Rect{x, y, w, 42}.contains(px_, py_) && listRect_.contains(px_, py_);
        kit_.appIcon(cr, g.appIcon.empty() ? "dialog-information" : g.appIcon, {header.x, header.cy() - 8, 16, 16});
        kit_.drawText(cr, g.appName, kit_.text(), {header.x + 16 + 7, header.y, header.w - 23 - 28, header.h}, c.fg);
        if (hovered) {
            const Rect dismiss{header.right() - 3 - 22, header.cy() - 11, 22, 22};
            targets_.push_back({Target::Kind::GroupDismiss, index, g.appName, dismiss});
            const WButtonState st = stateOf(targets_.back());
            fillRounded(cr, dismiss, WaffleLooks::radiusMedium, kit_.buttonColor(st, false, Color::transparentize(c.bg2, 1)));
            kit_.fluent(cr, "dismiss", {dismiss.cx() - 7, dismiss.cy() - 7, 14, 14}, c.fg);
        }
    }
    y += h;
    for (size_t i = 0; i < shown.size(); ++i) {
        std::string expand;
        if (n > 1) {
            if (!expanded) expand = kit_.t("+%1 notifications");
            else if (i == shown.size() - 1) expand = kit_.t("See fewer");
            const size_t at = expand.find("%1");
            if (at != std::string::npos) expand.replace(at, 2, std::to_string(n - 1));
        }
        const double sh = drawSingle(cr, *shown[i], expand, index, x, y, w, measure);
        y += sh + 4;
        h += sh + 4;
    }
    (void)groupY;
    return h;
}

void NotificationCenterView::drawNotifications(cairo_t* cr, const Rect& r) {
    const WaffleColors& c = kit_.c();
    cairo_rectangle(cr, r.x, r.y, r.w, r.h);
    setColor(cr, c.bgPanelFooter);
    cairo_fill(cr);
    Notifications* service = env_.notifications;
    const bool any = service && !service->list().empty();
    // Header row
    const double hx = r.x + 4 + 12, hy = r.y + 4 + 8;
    const double hw = r.w - 8 - 24;
    const double rowH = 28;
    double right = hx + hw;
    if (any) {
        const std::string clear = kit_.t("Clear all");
        const double cw = kit_.measure(clear, kit_.text()).width + 20;
        smallButton(cr, {Target::Kind::ClearAll, 0, {}, {right - cw, hy, cw, rowH}}, "", clear, false);
        right -= cw + 8;
    }
    smallButton(cr, {Target::Kind::Snooze, 0, {}, {right - 32, hy, 32, rowH}}, "alert-snooze", "",
                service && service->silent());
    right -= 32 + 8;
    kit_.drawText(cr, kit_.t("Notifications"), kit_.text(WaffleLooks::fontLarge), {hx, hy, right - hx, rowH}, c.fg);
    // The list
    listRect_ = {r.x + 4, hy + rowH + 12, r.w - 8, r.bottom() - 4 - (hy + rowH + 12)};
    if (!any) {
        kit_.drawText(cr, kit_.t("No new notifications"), kit_.text(), listRect_, c.fg, HAlign::Center);
        return;
    }
    const std::vector<NotificationGroup> groups = service->groups(false);
    // groupsByAppName, the newest group first.
    std::vector<size_t> order(groups.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return groups[a].time > groups[b].time; });
    double total = 0;
    for (size_t k : order) total += drawGroup(cr, groups[k], static_cast<int>(k), listRect_.x, 0, listRect_.w, true);
    scroll_ = std::clamp(scroll_, 0.0, std::max(0.0, total - listRect_.h));
    cairo_save(cr);
    cairo_rectangle(cr, listRect_.x, listRect_.y, listRect_.w, listRect_.h);
    cairo_clip(cr);
    double y = listRect_.y - scroll_;
    const size_t before = targets_.size();
    for (size_t k : order) {
        const double gh = drawGroup(cr, groups[k], static_cast<int>(k), listRect_.x, y, listRect_.w,
                                    y > listRect_.bottom() || y + 2000 < listRect_.y);
        y += gh;
    }
    cairo_restore(cr);
    // Clicks only where the list shows.
    for (size_t i = before; i < targets_.size(); ++i) {
        Rect& t = targets_[i].rect;
        const double top = std::max(t.y, listRect_.y);
        const double bottom = std::min(t.bottom(), listRect_.bottom());
        t = {t.x, top, t.w, std::max(0.0, bottom - top)};
    }
}

void NotificationCenterView::drawCalendar(cairo_t* cr, const Rect& r) {
    const WaffleColors& c = kit_.c();
    const std::time_t now = std::time(nullptr);
    const auto fmt = [this](std::time_t t, const char* pattern) {
        return env_.format ? env_.format(t, pattern) : std::string();
    };
    double y = r.y;
    // DateHeader
    cairo_rectangle(cr, r.x, y, r.w, kDateHeader);
    setColor(cr, c.bgPanelFooter);
    cairo_fill(cr);
    kit_.drawText(cr, fmt(now, "dddd, MMMM dd"), kit_.text(WaffleLooks::fontLarge), {r.x + 16, y + 12, r.w - 32 - 30, 24},
                  c.fg);
    {
        const Rect b{r.right() - 16 - 24, y + 12, 24, 24};
        targets_.push_back({Target::Kind::Collapse, 0, {}, b});
        const WButtonState st = stateOf(targets_.back());
        fillRounded(cr, b, WaffleLooks::radiusMedium, kit_.buttonColor(st, false, Color::transparentize(c.bg2, 1)));
        strokeRoundedBorder(cr, b, WaffleLooks::radiusMedium, c.bg2Border);
        kit_.fluent(cr, collapsed_ ? "chevron-up" : "chevron-down", {b.cx() - 6, b.cy() - 6, 12, 12}, c.fg);
    }
    y += kDateHeader;
    if (!collapsed_) {
        kit_.separator(cr, r.x, y, r.w);
        y += 1;
        const double gridH = 10 + 34 + 12 + kDay + 1 + 6 * kDay + 5 * kDaySpacing + 12;
        cairo_rectangle(cr, r.x, y, r.w, gridH);
        setColor(cr, c.bgPanelBody);
        cairo_fill(cr);
        const std::time_t month = monthStart(monthOffset_);
        double gy = y + 10;
        // Month header with the two arrows.
        kit_.drawText(cr, fmt(month, "MMMM yyyy"), kit_.text(WaffleLooks::fontLarge), {r.x + 8 + 8, gy, r.w - 100, 34}, c.fg);
        for (int k = 0; k < 2; ++k) {
            const Rect b{r.right() - 8 - (2 - k) * 32 - (1 - k) * 8, gy, 32, 34};
            targets_.push_back({k == 0 ? Target::Kind::PrevMonth : Target::Kind::NextMonth, 0, {}, b});
            const WButtonState st = stateOf(targets_.back());
            fillRounded(cr, b, WaffleLooks::radiusMedium, kit_.buttonColor(st, false, Color::transparentize(c.bg2, 1)));
            kit_.fluent(cr, k == 0 ? "caret-up" : "caret-down", {b.cx() - 6, b.cy() - 6, 12, 12}, c.fg, true);
        }
        gy += 34 + 12;
        const double gx = r.x + (r.w - (7 * kDay + 6 * kDaySpacing)) / 2;
        // Day of week
        std::tm tm{};
        localtime_r(&month, &tm);
        const std::time_t sunday = month - static_cast<std::time_t>(tm.tm_wday) * 86400;
        for (int i = 0; i < 7; ++i) {
            const int wday = (env_.firstDayOfWeek + i) % 7;
            std::string name = fmt(sunday + static_cast<std::time_t>(wday) * 86400, "ddd");
            if (env_.force2CharDayOfWeek && name.size() > 2) {
                // Two characters, not two bytes.
                size_t cut = 0;
                for (int n = 0; n < 2 && cut < name.size(); ++n) {
                    ++cut;
                    while (cut < name.size() && (static_cast<unsigned char>(name[cut]) & 0xC0) == 0x80) ++cut;
                }
                name.resize(cut);
            }
            kit_.drawText(cr, name, kit_.text(WaffleLooks::fontLarge), {gx + i * (kDay + kDaySpacing), gy, kDay, kDay}, c.fg,
                          HAlign::Center);
        }
        gy += kDay + 1;
        std::tm today{};
        localtime_r(&now, &today);
        const std::vector<WaffleCalendarDay> days = waffleCalendarMonth(tm.tm_year + 1900, tm.tm_mon + 1, env_.firstDayOfWeek, today);
        for (size_t i = 0; i < days.size(); ++i) {
            const Rect b{gx + static_cast<double>(i % 7) * (kDay + kDaySpacing),
                         gy + static_cast<double>(i / 7) * (kDay + kDaySpacing), kDay, kDay};
            if (days[i].today) fillRounded(cr, b, kDay / 2, c.accent);
            else if (inside_ && b.contains(px_, py_)) fillRounded(cr, b, kDay / 2, c.bg2Hover);
            const Color fg = days[i].today ? c.accentFg : days[i].inMonth ? c.fg : c.subfg;
            kit_.drawText(cr, std::to_string(days[i].day), kit_.text(WaffleLooks::fontLarger), b, fg, HAlign::Center);
        }
        y += gridH;
    }
    kit_.separator(cr, r.x, y, r.w);
    y += 1;
    // FocusFooter
    const Rect footer{r.x, y, r.w, kFocusFooter};
    cairo_rectangle(cr, footer.x, footer.y, footer.w, footer.h);
    setColor(cr, c.bgPanelBody);
    cairo_fill(cr);
    const bool running = env_.focusRunning && env_.focusRunning();
    const double fy = footer.y + 12, fh = footer.h - 24;
    double fx = footer.x + 16;
    if (!running) {
        smallButton(cr, {Target::Kind::FocusMinus, 0, {}, {fx, fy, 24, fh}}, "subtract", "", false);
        fx += 24;
        const int minutes = env_.focusMinutes ? env_.focusMinutes() : 25;
        std::string label = kit_.t("%1 mins");
        const size_t at = label.find("%1");
        const std::string num = std::to_string(minutes);
        const std::string markup = at == std::string::npos
                                       ? label
                                       : label.substr(0, at) + "<span foreground=\"" + c.fg.hex() + "\">" + num + "</span>" +
                                             label.substr(at + 2);
        kit_.drawWrapped(cr, markup, kit_.text(), {fx, fy + (fh - kit_.measure("Ag", kit_.text()).height) / 2, 81, fh}, 1,
                         c.subfg, true, true);
        fx += 81;
        smallButton(cr, {Target::Kind::FocusPlus, 0, {}, {fx, fy, 24, fh}}, "add", "", false);
    } else {
        kit_.drawText(cr, kit_.t("Focusing"), kit_.text(WaffleLooks::fontLarge), {fx, fy, 150, fh}, c.fg);
    }
    const std::string text = running ? kit_.t("End session") : kit_.t("Focus");
    const double bw = kit_.measure(text, kit_.text()).width + 16 + 6 + 20;
    smallButton(cr, {Target::Kind::Focus, 0, {}, {footer.right() - 16 - bw, fy, bw, fh}}, running ? "stop" : "play", text,
                false);
}

void NotificationCenterView::draw(cairo_t* cr, Clock::time_point now) {
    kit_.use(fx_);
    kit_.fx().begin(now);
    targets_.clear();
    const double p = slide_.value(now);
    // revealFromSides, from the right.
    const double offset = (1 - p) * (kContentWidth + 2 + kVisualMargin);
    cairo_save(cr);
    cairo_translate(cr, offset, 0);
    const double paneW = kContentWidth + 2;
    const double calH = calendarHeight();
    const Rect cal{kVisualMargin, height_ - kVisualMargin - calH, paneW, calH};
    const bool any = env_.notifications && !env_.notifications->list().empty();
    const double notifH = any ? cal.y - kGap - kVisualMargin : kEmptyHeight + 2;
    const Rect notif{kVisualMargin, cal.y - kGap - notifH, paneW, notifH};
    kit_.paneBegin(cr, notif);
    drawNotifications(cr, {notif.x + 1, notif.y + 1, notif.w - 2, notif.h - 2});
    kit_.paneEnd(cr);
    strokeRoundedBorder(cr, notif, WaffleLooks::radiusLarge, kit_.c().bg2Border);
    kit_.paneBegin(cr, cal);
    drawCalendar(cr, {cal.x + 1, cal.y + 1, cal.w - 2, cal.h - 2});
    kit_.paneEnd(cr);
    strokeRoundedBorder(cr, cal, WaffleLooks::radiusLarge, kit_.c().bg2Border);
    cairo_restore(cr);
    // Hit rects follow the slide.
    for (Target& t : targets_) t.rect.x += offset;
    listRect_.x += offset;
    // Panes take clicks, so a click on one is not "outside".
    targets_.insert(targets_.begin(), {Target::Kind::None, 0, {}, {cal.x + offset, cal.y, cal.w, cal.h}});
    targets_.insert(targets_.begin(), {Target::Kind::None, 0, {}, {notif.x + offset, notif.y, notif.w, notif.h}});
    kit_.fx().end();
}

int NotificationCenterView::timeoutMs(Clock::time_point now) const {
    if (slide_.running(now) || fx_.running()) return 0;
    // The friendly times and today's date: once a minute.
    const auto secs = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    return static_cast<int>((60 - secs % 60) * 1000);
}

void NotificationCenterView::pointerMotion(double x, double y) {
    inside_ = true;
    px_ = x;
    py_ = y;
    needsDraw = true;
}

void NotificationCenterView::pointerLeave() {
    inside_ = false;
    px_ = py_ = -1;
    pressed_ = false;
    needsDraw = true;
}

void NotificationCenterView::press(double x, double y, uint32_t button) {
    pressed_ = true;
    downX_ = x;
    downY_ = y;
    downButton_ = button;
    needsDraw = true;
}

void NotificationCenterView::release(double x, double y, uint32_t button) {
    const bool was = pressed_ && button == downButton_;
    pressed_ = false;
    needsDraw = true;
    if (!was) return;
    const Target* down = targetAt(downX_, downY_);
    const Target* up = targetAt(x, y);
    if (!up) {
        if (env_.close) env_.close();
        return;
    }
    if (up != down) return;
    activate(*up, button);
}

void NotificationCenterView::activate(const Target& t, uint32_t button) {
    if (button != BTN_LEFT) return;
    Notifications* service = env_.notifications;
    switch (t.kind) {
    case Target::Kind::Snooze:
        if (service) service->setSilent(!service->silent());
        break;
    case Target::Kind::ClearAll:
        if (service) service->discardAll();
        break;
    case Target::Kind::GroupDismiss:
        if (service) {
            std::vector<int> ids;
            for (const NotificationGroup& g : service->groups(false)) {
                if (g.appName != t.text) continue;
                for (const Notification* n : g.notifications) ids.push_back(n->id);
            }
            for (int id : ids) service->discard(id);
        }
        expanded_.erase(t.text);
        break;
    case Target::Kind::Dismiss:
        if (service) service->discard(t.id);
        break;
    case Target::Kind::Action:
        if (service) service->invokeAction(t.id, t.text);
        break;
    case Target::Kind::Expand:
        if (service) {
            const std::vector<NotificationGroup> groups = service->groups(false);
            if (t.id >= 0 && t.id < static_cast<int>(groups.size())) {
                const std::string& app = groups[static_cast<size_t>(t.id)].appName;
                if (!expanded_.erase(app)) expanded_.insert(app);
            }
        }
        break;
    case Target::Kind::Collapse:
        collapsed_ = !collapsed_;
        break;
    case Target::Kind::PrevMonth:
        --monthOffset_;
        break;
    case Target::Kind::NextMonth:
        ++monthOffset_;
        break;
    case Target::Kind::FocusMinus:
        if (env_.changeFocus) env_.changeFocus(-5);
        break;
    case Target::Kind::FocusPlus:
        if (env_.changeFocus) env_.changeFocus(5);
        break;
    case Target::Kind::Focus:
        if (env_.focusRunning && env_.focusRunning()) {
            if (env_.endFocus) env_.endFocus();
        } else {
            if (env_.startFocus) env_.startFocus();
            if (env_.close) env_.close();
        }
        break;
    case Target::Kind::Group:
    case Target::Kind::Notification:
    case Target::Kind::None:
        break;
    }
    needsDraw = true;
}

void NotificationCenterView::scroll(double, double dy, double steps) {
    if (listRect_.contains(px_, py_)) {
        scroll_ += steps != 0 ? steps * 60 : dy;
    } else if (!collapsed_ && py_ > height_ - kVisualMargin - calendarHeight()) {
        const int n = steps != 0 ? static_cast<int>(std::lround(steps)) : (dy > 0 ? 1 : dy < 0 ? -1 : 0);
        monthOffset_ += n;
    }
    needsDraw = true;
}

bool NotificationCenterView::key(uint32_t keysym, const std::string&, KeyModifiers) {
    if (keysym == XKB_KEY_Escape) {
        if (env_.close) env_.close();
        return true;
    }
    return false;
}

void NotificationCenterView::focusLost() {
    if (env_.close) env_.close();
}

}  // namespace codenamemeep
