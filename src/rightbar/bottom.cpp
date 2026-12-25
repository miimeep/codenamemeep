#include "rightbar/bottom.h"

#include <algorithm>
#include <cmath>
#include <ctime>

#include "bar/layout.h"
#include "overlay/util.h"
#include "sidebar/converter.h"

namespace codenamemeep {

namespace {

constexpr double kItemSize = 56;         // NavigationRailButton.baseSize
constexpr double kHighlightHeight = 32;  // baseHighlightHeight
constexpr double kHeaderButton = 30;     // CalendarHeaderButton
constexpr double kDay = 38;              // CalendarDayButton
constexpr double kSpacing = 5;
constexpr double kSwitchShift = 10;      // TabSwitchAnim's topMargin

struct TabInfo {
    const char* name;
    const char* icon;
};
constexpr TabInfo kTabs[] = {{"Calendar", "calendar_month"}, {"To Do", "done_outline"}, {"Timer", "schedule"}};
constexpr int kTabCount = 3;

// Sub-ids of kRightBottom.
enum : unsigned { kCollapse, kExpand, kRail, kRailColor, kRailIcon, kRailFill, kArea };
// Sub-ids of kRightCalendar.
enum : unsigned { kMonth, kPrev, kNext, kDayButton, kDayColor, kWheel };

bool leapYear(int year) {
    return year % 400 == 0 || (year % 4 == 0 && year % 100 != 0);
}
int monthDays(int month, int year) {
    if ((month <= 7 && month % 2 == 1) || (month >= 8 && month % 2 == 0)) return 31;
    if (month == 2) return leapYear(year) ? 29 : 28;
    return 30;
}
int nextMonthDays(int month, int year) {
    if (month == 1) return leapYear(year) ? 29 : 28;
    if (month == 12) return 31;
    if ((month <= 7 && month % 2 == 1) || (month >= 8 && month % 2 == 0)) return 30;
    return 31;
}
int prevMonthDays(int month, int year) {
    if (month == 3) return leapYear(year) ? 29 : 28;
    if (month == 1) return 31;
    if ((month <= 7 && month % 2 == 1) || (month >= 8 && month % 2 == 0)) return 30;
    return 31;
}

// Whether BottomWidgetGroup's opacity bindings were broken by a first toggle.
// The QML group is loaded once per shell (keepRightSidebarLoaded), so this
// lasts as long as the daemon.
bool sFadeBindingsBroken = false;

double ms(std::chrono::steady_clock::duration d) {
    return std::chrono::duration<double, std::milli>(d).count();
}

}  // namespace

CalendarGrid calendarLayout(int year, int month, int day, int weekday, bool highlight) {
    const int firstWeekday = (weekday + 35 - (day - 1)) % 7;
    const int inMonth = monthDays(month, year);
    const int inNext = nextMonthDays(month, year);
    const int inPrev = prevMonthDays(month, year);
    int monthDiff = firstWeekday == 0 ? 0 : -1;
    int toFill = firstWeekday == 0 ? 1 : inPrev - (firstWeekday - 1);
    int dim = firstWeekday == 0 ? inMonth : inPrev;
    CalendarGrid grid;
    for (int i = 0; i < 6; ++i) {
        for (int j = 0; j < 7; ++j) {
            grid.days[i][j] = {toFill, (toFill == day && monthDiff == 0 && highlight) ? 1 : monthDiff == 0 ? 0 : -1};
            if (++toFill > dim) {
                ++monthDiff;
                dim = monthDiff == 0 ? inMonth : inNext;
                toFill = 1;
            }
        }
    }
    return grid;
}

// calendar/CalendarWidget.qml. Its monthShift starts at 0 each time it loads.
class CalendarTab : public BottomTab {
public:
    CalendarTab(PanelUi& ui) : ui_(ui) {}

    void draw(const Rect& area) override;
    bool animating() const override { return monthWidth_.running(ui_.now); }

    int monthShift = 0;

private:
    void headerButton(FxKey id, const Rect& rect, std::function<void()> action, std::string tooltip = {});

    PanelUi& ui_;
    Tween monthWidth_;  // SmoothedAnimation, 650 px/s
    bool placed_ = false;
};

void CalendarTab::headerButton(FxKey id, const Rect& rect, std::function<void()> action, std::string tooltip) {
    const Theme& theme = ui_.theme;
    Zone zone;
    zone.id = id;
    zone.rect = rect;
    zone.press = std::move(action);  // downAction
    zone.tooltip = std::move(tooltip);
    ui_.button(std::move(zone), {theme.color("colLayer2"), theme.color("colLayer2Hover"), theme.color("colLayer2Active"),
                                 static_cast<double>(theme.rounding.full)});
}

void CalendarTab::draw(const Rect& area) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;

    // The whole widget turns months with the wheel (under the buttons, which
    // let wheel events through).
    Zone wheel;
    wheel.id = fxKey(kRightCalendar, kWheel);
    wheel.rect = area;
    wheel.wheel = [this](double steps, bool) {
        if (steps > 0) ++monthShift;
        else if (steps < 0) --monthShift;
    };
    ui_.add(std::move(wheel));

    // getDateInXMonthsTime(monthShift)
    const std::time_t now = std::time(nullptr);
    std::tm today{};
    localtime_r(&now, &today);
    std::tm viewing = today;
    if (monthShift != 0) {
        const int target = today.tm_mon + monthShift;
        viewing = {};
        viewing.tm_year = today.tm_year + static_cast<int>(std::floor(target / 12.0));
        viewing.tm_mon = ((target % 12) + 12) % 12;
        viewing.tm_mday = 1;
        viewing.tm_hour = 12;
        viewing.tm_isdst = -1;
        std::mktime(&viewing);
    }
    const CalendarGrid grid = calendarLayout(viewing.tm_year + 1900, viewing.tm_mon + 1, viewing.tm_mday,
                                             (viewing.tm_wday + 6) % 7, monthShift == 0);

    // ColumnLayout (spacing 5) centred in the widget.
    const double columnW = 7 * kDay + 6 * kSpacing;
    const double columnH = kHeaderButton + kSpacing + 7 * kDay + 6 * kSpacing;
    const double x = area.x + qtCenterOffset(area.w, columnW);
    const double y = area.y + qtCenterOffset(area.h, columnH);

    // Header: the month (a button back to this month) and the arrows.
    std::time_t viewingTime = std::mktime(&viewing);
    const std::string month = (monthShift != 0 ? "• " : "") + formatDateTime(viewingTime, "MMMM yyyy");
    const double larger = theme.pixelSize.larger;
    const double wanted = std::ceil(ui_.textWidth(month, larger)) + 20;
    if (!placed_) {
        monthWidth_.jump(wanted);
        placed_ = true;
    } else if (monthWidth_.to != wanted) {
        const double from = monthWidth_.value(ui_.now);
        monthWidth_.animateTo(wanted, static_cast<int>(std::lround(std::abs(wanted - from) / 650 * 1000)),
                              Easing::InOutQuad, ui_.now);
    }
    const Rect monthRect{x, y, std::round(monthWidth_.value(ui_.now)), kHeaderButton};
    headerButton(fxKey(kRightCalendar, kMonth), monthRect, [this] { monthShift = 0; },
                 monthShift == 0 ? std::string{} : ui_.tr("Jump to current month"));
    const double textH = ui_.textHeight(larger);
    ui_.pushClip(monthRect);
    ui_.text(month, larger, {monthRect.x, monthRect.y + qtCenterOffset(kHeaderButton, textH) - 1, monthRect.w, textH},
             theme.color("colOnLayer1"), HAlign::Center, false);
    ui_.popClip();
    const Rect next{x + columnW - kHeaderButton, y, kHeaderButton, kHeaderButton};
    const Rect prev{next.x - kSpacing - kHeaderButton, y, kHeaderButton, kHeaderButton};
    headerButton(fxKey(kRightCalendar, kPrev), prev, [this] { --monthShift; });
    headerButton(fxKey(kRightCalendar, kNext), next, [this] { ++monthShift; });
    drawSymbol(cr, "chevron_left", theme, larger, prev, theme.color("colOnLayer1"));
    drawSymbol(cr, "chevron_right", theme, larger, next, theme.color("colOnLayer1"));

    // The week days (disabled buttons, so at 0.4) and the six weeks.
    static const char* const kWeekDays[] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
    const double small = theme.pixelSize.small;
    const double dayTextH = ui_.textHeight(small);
    double rowY = y + kHeaderButton + kSpacing;
    for (int j = 0; j < 7; ++j) {
        const Rect cell{x + j * (kDay + kSpacing), rowY, kDay, kDay};
        ui_.text(ui_.tr(kWeekDays[j]), small, {cell.x, cell.y + qtCenterOffset(kDay, dayTextH), kDay, dayTextH},
                 withAlpha(theme.color("colOnLayer1"), 0.4), HAlign::Center, false);
    }
    for (int i = 0; i < 6; ++i) {
        rowY += kDay + kSpacing;
        for (int j = 0; j < 7; ++j) {
            const CalendarDay& d = grid.days[i][j];
            const Rect cell{x + j * (kDay + kSpacing), rowY, kDay, kDay};
            const auto index = static_cast<size_t>(i * 7 + j);
            const bool toggled = d.today == 1;
            Zone zone;
            zone.id = fxKey(kRightCalendar, kDayButton, index);
            zone.rect = cell;
            ButtonLook look = toggled
                                  ? ButtonLook{theme.color("colPrimary"), theme.color("colPrimaryHover"),
                                               theme.color("colPrimaryActive"), static_cast<double>(theme.rounding.small)}
                                  : ButtonLook{withAlpha(theme.color("colLayer1Hover"), 0), theme.color("colLayer1Hover"),
                                               theme.color("colLayer1Active"), static_cast<double>(theme.rounding.small)};
            ui_.button(std::move(zone), look);
            const Color color = toggled ? theme.m3("m3onPrimary")
                                : d.today == 0 ? theme.color("colOnLayer1")
                                               : theme.color("colOutlineVariant");
            ui_.text(std::to_string(d.day), small, {cell.x, cell.y + qtCenterOffset(kDay, dayTextH), kDay, dayTextH},
                     ui_.fx.color(fxKey(kRightCalendar, kDayColor, index), color, theme.animation.elementMoveFast),
                     HAlign::Center, false);
        }
    }
}

// ------------------------------------------------------------------ group

BottomGroup::BottomGroup(PanelUi& ui, RightEnv& env, Todo& todo) : ui_(ui), env_(env), todo_(todo) {
    collapsed_ = env_.persistent.getBool("sidebar.bottomGroup.collapsed", false);
    tab_ = std::clamp(env_.persistent.getInt("sidebar.bottomGroup.tab", 0), 0, kTabCount - 1);
    shownTab_ = tab_;
    height_.jump(collapsed_ ? kCollapsedHeight : kExpandedHeight);
    collapsedOpacity_.jump(collapsed_ ? 1 : 0);
    expandedOpacity_.jump(collapsed_ ? 0 : 1);
    highlightTop_.jump(kItemSize * tab_ + (kItemSize - kHighlightHeight) / 2);
    if (!collapsed_) content_ = makeTab(shownTab_);
}

BottomGroup::~BottomGroup() = default;

std::unique_ptr<BottomTab> BottomGroup::makeTab(int index) {
    if (index == 0) return std::make_unique<CalendarTab>(ui_);
    if (index == 1) return makeTodoTab(ui_, env_, todo_);
    return makeTimerTab(ui_, env_);
}

int BottomGroup::monthShift() const {
    const auto* calendar = dynamic_cast<const CalendarTab*>(content_.get());
    return calendar ? calendar->monthShift : 0;
}

double BottomGroup::height() const {
    return height_.value(ui_.now);
}

void BottomGroup::setCollapsed(bool collapsed) {
    if (collapsed == collapsed_) return;
    collapsed_ = collapsed;
    env_.persistent.set("sidebar.bottomGroup.collapsed", collapsed);
    pendingCollapse_ = true;  // the animations start with the next frame
    ui_.dirty = true;
}

void BottomGroup::applyCollapse(Clock::time_point now) {
    pendingCollapse_ = false;
    const AnimationSpec& move = ui_.theme.animation.elementMove;
    height_.animateTo(collapsed_ ? kCollapsedHeight : kExpandedHeight, move, now);
    const int half = animationMs(move.duration) / 2;
    if (!sFadeBindingsBroken) {
        // The first toggle in the shell's life: both opacity bindings still
        // hold, so the rows cross-fade; setCollapsed() then breaks them.
        sFadeBindingsBroken = true;
        collapsedOpacity_.animateTo(collapsed_ ? 1 : 0, half, move.bezier, now);
        expandedOpacity_.animateTo(collapsed_ ? 0 : 1, half, move.bezier, now);
        return;
    }
    // The row going away fades out; the other fades in when the timer fires.
    (collapsed_ ? expandedOpacity_ : collapsedOpacity_).animateTo(0, half, move.bezier, now);
    fadeIn_ = now + std::chrono::milliseconds(half);
}

void BottomGroup::startFade(Clock::time_point now) {
    if (!fadeIn_ || now < *fadeIn_) return;
    const AnimationSpec& move = ui_.theme.animation.elementMove;
    (collapsed_ ? collapsedOpacity_ : expandedOpacity_).animateTo(1, move.duration / 2, move.bezier, *fadeIn_);
    fadeIn_.reset();
}

void BottomGroup::selectTab(int index) {
    index = std::clamp(index, 0, kTabCount - 1);
    env_.persistent.set("sidebar.bottomGroup.tab", index);
    if (index == tab_) return;
    tab_ = index;
    pendingTab_ = true;
    ui_.dirty = true;
}

bool BottomGroup::animating() const {
    const Clock::time_point now = ui_.now;
    return height_.running(now) || collapsedOpacity_.running(now) || expandedOpacity_.running(now) ||
           highlightTop_.running(now) || switchAt_.has_value() || (content_ && content_->animating());
}

std::optional<Rect> BottomGroup::liveRect(Clock::time_point now) const {
    if (!content_ || collapsed_ || pendingCollapse_ || pendingTab_ || animating() || shownTab_ != tab_) return std::nullopt;
    return content_->liveRect(now);
}

int BottomGroup::timeoutMs(Clock::time_point now) const {
    int out = content_ ? content_->timeoutMs(now) : -1;
    if (fadeIn_) {
        const int due = static_cast<int>(std::max(0.0, std::ceil(ms(*fadeIn_ - now))));
        out = out < 0 ? due : std::min(out, due);
    }
    return out;
}

void BottomGroup::draw(const Rect& box) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    if (pendingCollapse_) applyCollapse(ui_.now);
    if (pendingTab_) {
        pendingTab_ = false;
        highlightTop_.animateTo(kItemSize * tab_ + (kItemSize - kHighlightHeight) / 2, 350,
                                theme.animationCurves.expressiveFastSpatial, ui_.now);
        // Behavior on source: a switch already running carries on.
        if (!switchAt_) switchAt_ = ui_.now;
    }
    startFade(ui_.now);
    fillRounded(cr, box, theme.rounding.normal, theme.color("colLayer1"));
    ui_.pushClip(box);  // clip: true
    const double collapsedOpacity = collapsedOpacity_.value(ui_.now);
    const double expandedOpacity = expandedOpacity_.value(ui_.now);
    if (expandedOpacity > 0) drawExpanded(box, expandedOpacity);
    if (collapsedOpacity > 0) drawCollapsed(box, collapsedOpacity);
    ui_.popClip();
}

void BottomGroup::drawHeaderButton(FxKey id, const Rect& rect, const char* icon, std::function<void()> action) {
    const Theme& theme = ui_.theme;
    Zone zone;
    zone.id = id;
    zone.rect = rect;
    zone.press = std::move(action);
    ui_.button(std::move(zone), {theme.color("colLayer2"), theme.color("colLayer2Hover"), theme.color("colLayer2Active"),
                                 static_cast<double>(theme.rounding.full)});
    drawSymbol(ui_.cr, icon, theme, theme.pixelSize.larger, rect, theme.color("colOnLayer1"));
}

void BottomGroup::drawCollapsed(const Rect& box, double opacity) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    if (opacity < 1) cairo_push_group(cr);
    const Rect button{box.x + 10, box.y + 10, kHeaderButton, kHeaderButton};
    drawHeaderButton(fxKey(kRightBottom, kExpand), button, "keyboard_arrow_up", [this] { setCollapsed(false); });
    std::string text = ui_.tr("%1   •   %2 tasks");
    const auto replace = [&text](const std::string& key, const std::string& value) {
        if (const size_t at = text.find(key); at != std::string::npos) text.replace(at, key.size(), value);
    };
    replace("%1", formatDateTime(std::time(nullptr), "dddd, MMMM dd"));
    replace("%2", std::to_string(todo_.remaining()));
    const double size = theme.pixelSize.large;
    const double textH = ui_.textHeight(size);
    const double x = button.right() + 15;
    ui_.text(text, size, {x, box.y + 10 + qtCenterOffset(kHeaderButton, textH) - 1, box.right() - x, textH},
             theme.color("colOnLayer1"), HAlign::Left, false);
    if (opacity < 1) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, opacity);
    }
}

void BottomGroup::drawRail(const Rect& box) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    // The rail Item: from (10, 10) to the bottom; the tab array centred in it.
    const double railTop = box.y + 10;
    const double railH = kExpandedHeight - 10;
    const double tabsH = kItemSize * kTabCount;
    const double top = railTop + qtCenterOffset(railH, tabsH);
    const double left = box.x + 10 + 5;
    fillRounded(cr, {left, top + highlightTop_.value(ui_.now), kItemSize, kHighlightHeight}, theme.rounding.full,
                theme.color("colSecondaryContainer"));
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    for (int i = 0; i < kTabCount; ++i) {
        const auto index = static_cast<size_t>(i);
        const Rect hit{left, top + kItemSize * i, kItemSize, kItemSize};
        const Rect iconBox{hit.x, hit.y + (kItemSize - kHighlightHeight) / 2, kItemSize, kHighlightHeight};
        const FxKey id = fxKey(kRightBottom, kRail, index);
        const bool toggled = i == tab_;
        const bool hovered = ui_.hovered(id);
        const bool down = ui_.down(id);
        const Color hover = theme.color("colLayer1Hover");
        const Color rest = toggled ? withAlpha(theme.color("colSecondaryContainer"), 0) : withAlpha(hover, 0);
        const Color bg = toggled ? rest : down ? theme.color("colLayer1Active") : hovered ? hover : rest;
        fillRounded(cr, iconBox, theme.rounding.full, ui_.fx.color(fxKey(kRightBottom, kRailColor, index), bg, fast));
        const Color iconColor = ui_.fx.color(fxKey(kRightBottom, kRailIcon, index),
                                             toggled ? theme.m3("m3onSecondaryContainer") : theme.color("colOnLayer1"), fast);
        const double fill = std::clamp(ui_.fx.value(fxKey(kRightBottom, kRailFill, index), toggled ? 1 : 0, fast), 0.0, 1.0);
        const int weight = (toggled || hovered) ? 600 : 400;
        const TextStyle outline = materialSymbol(theme, 24, 0, weight);
        const double symbolW = qtSymbolWidth(ui_.measurer, kTabs[i].icon, outline);
        const double symbolH = textHeight(ui_.measurer, outline);
        const Rect symbol{iconBox.x + qtCenterOffset(kItemSize, symbolW), iconBox.y + qtCenterOffset(kHighlightHeight, symbolH),
                          symbolW, symbolH};
        if (fill < 1) drawText(cr, kTabs[i].icon, outline, symbol, iconColor, HAlign::Left, false);
        if (fill > 0) {
            drawText(cr, kTabs[i].icon, materialSymbol(theme, 24, 1, weight), symbol, withAlpha(iconColor, fill),
                     HAlign::Left, false);
        }
        const std::string name = ui_.tr(kTabs[i].name);
        const TextStyle style = styledText(theme, name, 14);
        const double tw = ui_.measurer.naturalWidth(name, style);
        const double th = textHeight(ui_.measurer, style);
        drawText(cr, name, style, {jsRound(iconBox.cx() - tw / 2), iconBox.bottom() + 2, tw, th}, theme.color("colOnLayer1"),
                 HAlign::Left, false);
        Zone zone;
        zone.id = id;
        zone.rect = hit;
        zone.press = [this, i] { selectTab(i); };
        ui_.add(std::move(zone));
    }
}

void BottomGroup::drawExpanded(const Rect& box, double opacity) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    if (opacity < 1) cairo_push_group(cr);
    drawRail(box);
    drawHeaderButton(fxKey(kRightBottom, kCollapse), {box.x + 10, box.y + 10, kHeaderButton, kHeaderButton},
                     "keyboard_arrow_down", [this] { setCollapsed(true); });

    // The Loader: TabSwitchAnim moves it and fades it, swapping in between.
    const double contentX = box.x + 10 + kItemSize + 20;
    double shift = 0;
    double alpha = 1;
    if (switchAt_) {
        const AnimationSpec& fast = theme.animation.elementMoveFast;
        const double t = ms(ui_.now - *switchAt_);
        const double d = static_cast<double>(animationMs(fast.duration));
        if (t < d) {
            const double q = splineEase(fast.bezier, t / d);
            shift = -kSwitchShift * q;
            alpha = 1 - q;
        } else {
            if (shownTab_ != tab_ || !content_) {
                shownTab_ = tab_;
                content_ = makeTab(shownTab_);
            }
            const double u = d > 0 ? std::min(1.0, (t - d) / d) : 1.0;
            const double q = splineEase(theme.animation.elementMoveEnter.bezier, u);
            shift = kSwitchShift * (1 - q);
            alpha = q;
            if (t >= 2 * d) {
                switchAt_.reset();
                // A tab chosen while this ran: Behavior on source starts again.
                if (shownTab_ != tab_) switchAt_ = ui_.now;
            }
        }
    } else if (!content_) {
        shownTab_ = tab_;
        content_ = makeTab(shownTab_);
    }
    const Rect area{contentX, box.y + shift, box.right() - contentX, kExpandedHeight};
    if (content_ && alpha > 0) {
        if (alpha < 1) cairo_push_group(cr);
        content_->draw(area);
        if (alpha < 1) {
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, alpha);
        }
    }
    if (opacity < 1) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, opacity);
    }
}

}  // namespace codenamemeep
