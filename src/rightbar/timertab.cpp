// pomodoro/PomodoroWidget.qml, PomodoroTimer.qml and Stopwatch.qml, on
// services/TimerService.qml. Only the running clock is drawn again while it
// runs, and only while it can be seen.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "overlay/util.h"
#include "rightbar/bottom.h"
#include "sidebar/converter.h"

namespace codenamemeep {

namespace {

constexpr double kPageGap = 10;
constexpr int kSwipeMs = 250;
constexpr double kCircle = 200;      // CircularProgress.implicitSize
constexpr double kLineWidth = 8;
constexpr double kGapAngle = 360.0 / 18;
constexpr int kDegreeMs = 800;       // CircularProgress.animationDuration (OutCubic)
constexpr double kButtonW = 90;
constexpr double kButtonH = 35;
constexpr double kBigText = 40;

// Sub-ids of kRightTimer.
enum : unsigned { kTab, kToggle, kReset, kSwToggle, kSwSecond, kLaps, kLapsBar, kLap };

std::string twoDigits(long long v) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "%02lld", v);
    return buf;
}

// "MM:SS" of a time in 10 ms units, as Stopwatch.qml writes it.
std::string minutesSeconds(long long t10ms) {
    const double totalSeconds = std::floor(static_cast<double>(t10ms)) / 100;
    return twoDigits(static_cast<long long>(std::floor(totalSeconds / 60))) + ":" +
           twoDigits(static_cast<long long>(std::floor(std::fmod(totalSeconds, 60))));
}

class TimerTab : public BottomTab {
public:
    TimerTab(PanelUi& ui, RightEnv& env) : ui_(ui), env_(env), timer_(*env.timer) {
        swipe_.jump(0);
        degree_.jump(timer_.pomodoroSecondsLeft() / static_cast<double>(std::max(1, timer_.pomodoroLapDuration())) * 360);
        elapsedTop_.jump(timer_.stopwatchLaps().empty() ? 0 : 1);
        lapCount_ = timer_.stopwatchLaps().size();
    }

    void draw(const Rect& area) override;
    bool animating() const override {
        return swipe_.running(ui_.now) || elapsedTop_.running(ui_.now) || lapAdded_.running(ui_.now);
    }
    int timeoutMs(Clock::time_point now) const override;
    std::optional<Rect> liveRect(Clock::time_point now) const override;
    void drawLive() override;
    void tick(Clock::time_point) override {
        // Lap/Reset turns enabled once the time leaves 0; the live row alone
        // would not show that, so the whole tab is drawn again.
        if (tab_ == 1 && shownSecondEnabled_ != (timer_.stopwatchTime() > 0 || !timer_.stopwatchLaps().empty())) {
            ui_.dirty = true;
        }
        if (tab_ == 0 && shownCanReset_ != canReset()) ui_.dirty = true;  // likewise Reset, a second in
    }

private:
    void setTab(int index) {
        index = std::clamp(index, 0, 1);
        if (index == tab_) return;
        tab_ = index;
        swipe_.animateTo(tab_, kSwipeMs, Easing::InOutQuad, ui_.now);
        ui_.dirty = true;
    }
    bool settled() const { return !swipe_.running(ui_.now); }
    bool canReset() const {
        return timer_.pomodoroSecondsLeft() < timer_.pomodoroLapDuration() || timer_.pomodoroCycle() > 0 ||
               timer_.pomodoroBreak();
    }
    void drawPomodoro(const Rect& page);
    void drawCircle(const Rect& circle);
    void drawStopwatch(const Rect& page);
    void drawElapsed(const Rect& row);
    void drawButton(FxKey id, const Rect& r, const std::string& text, const Color& textColor, const ButtonLook& look,
                    std::function<void()> click);

    PanelUi& ui_;
    RightEnv& env_;
    TimerService& timer_;
    int tab_ = 0;
    Tween swipe_;
    TabIndexPair indicator_;
    // CircularProgress: Behavior on degree.
    Tween degree_;
    int shownSeconds_ = -1;
    double drawnDegree_ = 0;
    Rect circle_;
    // Stopwatch: the elapsed row moves to the top once there are laps.
    Tween elapsedTop_;
    Rect elapsedRow_;
    int shownTime_ = -1;
    bool shownSecondEnabled_ = false;
    bool shownCanReset_ = false;
    size_t lapCount_ = 0;
    Tween lapAdded_;  // the newest lap pops in, the others move down
    ScrollState lapsScroll_;
    Rect bottomOfCard_;
};

void TimerTab::draw(const Rect& area) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    bottomOfCard_ = area;
    static const std::vector<SecondaryTab> kTabs = {{"search_activity", "Pomodoro"}, {"timer", "Stopwatch"}};
    std::vector<SecondaryTab> labels = kTabs;
    for (auto& t : labels) t.text = ui_.tr(t.text);
    SecondaryTabLayout bar = layoutSecondaryTabBar(theme, ui_.measurer, {area.x, area.y, area.w, kSecondaryTabBarHeight},
                                                   labels);
    for (auto& b : bar.buttons) {  // in a ColumnLayout here, the row sits a pixel higher
        b.icon.y -= 1;
        b.text.y -= 1;
    }
    int hovered = -1;
    int pressed = -1;
    for (size_t i = 0; i < bar.buttons.size(); ++i) {
        const FxKey id = fxKey(kRightTimer, kTab, i);
        if (ui_.hovered(id)) hovered = static_cast<int>(i);
        if (ui_.down(id)) pressed = static_cast<int>(i);
    }
    drawSecondaryTabBar(cr, theme, bar, labels, tab_, hovered, pressed, ui_.fx, indicator_, ui_.pressX(), ui_.pressY());
    for (size_t i = 0; i < bar.buttons.size(); ++i) {
        Zone zone;
        zone.id = fxKey(kRightTimer, kTab, i);
        zone.rect = bar.buttons[i].rect;
        zone.press = [this, i] { setTab(static_cast<int>(i)); };
        zone.wheel = [this](double steps, bool) { setTab(secondaryTabWheel(tab_, 2, steps)); };
        ui_.add(std::move(zone));
    }

    const Rect page{area.x, area.y + kSecondaryTabBarHeight + kPageGap, area.w,
                    std::max(0.0, area.h - kSecondaryTabBarHeight - kPageGap)};
    const double position = swipe_.value(ui_.now);
    circle_ = {};
    elapsedRow_ = {};
    ui_.pushClip(page);
    for (int i = 0; i < 2; ++i) {
        Rect r = page;
        r.x += std::round((i - position) * (page.w + kPageGap));
        if (r.x >= page.right() || r.right() <= page.x) continue;
        if (i == 0) drawPomodoro(r);
        else drawStopwatch(r);
    }
    ui_.popClip();
}

void TimerTab::drawButton(FxKey id, const Rect& r, const std::string& text, const Color& textColor, const ButtonLook& look,
                          std::function<void()> click) {
    Zone zone;
    zone.id = id;
    zone.rect = r;
    zone.click = std::move(click);
    ui_.button(std::move(zone), look);
    Color color = textColor;
    if (!look.enabled) color.a *= 0.4;
    const double textH = ui_.textHeight(ui_.theme.pixelSize.small);
    ui_.text(text, ui_.theme.pixelSize.small, {r.x, r.y + qtCenterOffset(r.h, textH) - 1, r.w, textH}, color,
             HAlign::Center, false);
}

void TimerTab::drawPomodoro(const Rect& page) {
    const Theme& theme = ui_.theme;
    // ColumnLayout: the circle over the buttons.
    const std::vector<double> ys = distributeColumn({kCircle, kButtonH}, page.y, page.h, 0);
    const Rect circle{page.x + std::round((page.w - kCircle) / 2), ys[0], kCircle, kCircle};
    drawCircle(circle);
    if (settled() && tab_ == 0) circle_ = circle;

    const bool running = timer_.pomodoroRunning();
    const int left = timer_.pomodoroSecondsLeft();
    const double rowW = 2 * kButtonW + 10;
    const double x = page.x + std::round((page.w - rowW) / 2);
    const Rect toggle{x, ys[1], kButtonW, kButtonH};
    const Rect reset{x + kButtonW + 10, ys[1], kButtonW, kButtonH};
    const Color bg = theme.color(running ? "colSecondaryContainer" : "colPrimary");
    drawButton(fxKey(kRightTimer, kToggle), toggle,
               ui_.tr(running ? "Pause" : left == timer_.focusTime() ? "Start" : "Resume"),
               theme.color(running ? "colOnSecondaryContainer" : "colOnPrimary"),
               {bg, bg, theme.color("colLayer1Active"), static_cast<double>(theme.rounding.small)}, [this] {
                   timer_.togglePomodoro();
                   ui_.dirty = true;
               });
    const bool canReset = this->canReset();
    shownCanReset_ = canReset;
    drawButton(fxKey(kRightTimer, kReset), reset, ui_.tr("Reset"), theme.color("colOnErrorContainer"),
               {theme.color("colErrorContainer"), theme.color("colErrorContainerHover"),
                theme.color("colErrorContainerActive"), static_cast<double>(theme.rounding.small), canReset},
               [this] {
                   timer_.resetPomodoro();
                   ui_.dirty = true;
               });
}

void TimerTab::drawCircle(const Rect& circle) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    const int left = timer_.pomodoroSecondsLeft();
    const double target = left / static_cast<double>(std::max(1, timer_.pomodoroLapDuration())) * 360;
    if (degree_.to != target) degree_.animateTo(target, kDegreeMs, Easing::OutCubic, ui_.now);
    shownSeconds_ = left;
    const double degree = degree_.value(ui_.now);
    drawnDegree_ = degree;

    // The track (secondary), then the progress (primary), both with round caps.
    const double cx = circle.cx();
    const double cy = circle.cy();
    const double radius = kCircle / 2 - kLineWidth;
    const auto rad = [](double deg) { return deg * M_PI / 180; };
    const auto arc = [&](double start, double sweep, const Color& color) {
        cairo_new_path(cr);
        if (sweep >= 0) cairo_arc(cr, cx, cy, radius, rad(start), rad(start + sweep));
        else cairo_arc_negative(cr, cx, cy, radius, rad(start), rad(start + sweep));
        setColor(cr, color);
        cairo_set_line_width(cr, kLineWidth);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_stroke(cr);
    };
    cairo_save(cr);
    arc(-90 - kGapAngle, -(360 - degree - 2 * kGapAngle), theme.color("colSecondaryContainer"));
    arc(-90, degree, theme.m3("m3onSecondaryContainer"));
    cairo_restore(cr);

    // The time and the phase, centred.
    const std::string time = twoDigits(left / 60) + ":" + twoDigits(left % 60);
    const std::string phase = ui_.tr(timer_.pomodoroLongBreak() ? "Long break" : timer_.pomodoroBreak() ? "Break" : "Focus");
    const double timeH = ui_.textHeight(kBigText);
    const double phaseH = ui_.textHeight(theme.pixelSize.normal);
    const double top = circle.y + qtCenterOffset(kCircle, timeH + phaseH);
    const double timeW = std::ceil(ui_.textWidth(time, kBigText));
    const double phaseW = std::ceil(ui_.textWidth(phase, theme.pixelSize.normal));
    ui_.text(time, kBigText, {circle.x + qtCenterOffset(kCircle, timeW), top, timeW, timeH}, theme.m3("m3onSurface"),
             HAlign::Left, false);
    ui_.text(phase, theme.pixelSize.normal, {circle.x + qtCenterOffset(kCircle, phaseW), top + timeH - 1, phaseW, phaseH},
             theme.color("colSubtext"), HAlign::Left, false);

    // The cycle, in a small circle at the bottom right.
    const Rect badge{circle.right() - 36, circle.bottom() - 36, 36, 36};
    fillRounded(cr, badge, theme.rounding.full, theme.color("colLayer2"));
    const std::string cycle = std::to_string(timer_.pomodoroCycle() + 1);
    const double cycleW = std::ceil(ui_.textWidth(cycle, theme.pixelSize.small));
    const double cycleH = ui_.textHeight(theme.pixelSize.small);
    ui_.text(cycle, theme.pixelSize.small,
             {badge.x + qtCenterOffset(36, cycleW), badge.y + qtCenterOffset(36, cycleH) - 1, cycleW, cycleH},
             theme.color("colOnLayer2"), HAlign::Center, false);
}

void TimerTab::drawStopwatch(const Rect& page) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    const Rect inner{page.x + 16, page.y + 8, page.w - 32, page.h - 8};
    const bool running = timer_.stopwatchRunning();
    const int time = timer_.stopwatchTime();
    const std::vector<int> laps = timer_.stopwatchLaps();

    // The buttons at the bottom.
    const double rowW = 2 * kButtonW + 4;
    const Rect toggle{inner.x + std::round((inner.w - rowW) / 2), inner.bottom() - 6 - kButtonH, kButtonW, kButtonH};
    const Rect second{toggle.right() + 4, toggle.y, kButtonW, kButtonH};
    const double small = theme.rounding.small;
    drawButton(fxKey(kRightTimer, kSwToggle), toggle,
               ui_.tr(running ? "Pause" : time == 0 ? "Start" : "Resume"),
               theme.color(running ? "colOnSecondaryContainer" : "colOnPrimary"),
               running ? ButtonLook{theme.color("colSecondaryContainer"), theme.color("colSecondaryContainerHover"),
                                    theme.color("colSecondaryContainerActive"), small}
                       : ButtonLook{theme.color("colPrimary"), theme.color("colPrimaryHover"),
                                    theme.color("colPrimaryActive"), small},
               [this] {
                   timer_.toggleStopwatch();
                   ui_.dirty = true;
               });
    const bool enabled = time > 0 || !laps.empty();
    shownSecondEnabled_ = enabled;
    drawButton(fxKey(kRightTimer, kSwSecond), second, ui_.tr(running ? "Lap" : "Reset"),
               theme.color(running ? "colOnLayer2" : "colOnErrorContainer"),
               running ? ButtonLook{theme.color("colLayer2"), theme.color("colLayer2Hover"), theme.color("colLayer2Active"),
                                    small, enabled}
                       : ButtonLook{theme.color("colErrorContainer"), theme.color("colErrorContainerHover"),
                                    theme.color("colErrorContainerActive"), small, enabled},
               [this, running] {
                   if (running) timer_.stopwatchRecordLap();
                   else timer_.stopwatchReset();
                   ui_.dirty = true;
               });

    // The elapsed time: centred, or at the top once there are laps.
    if (laps.size() != lapCount_) {
        if (laps.size() > lapCount_) {
            lapAdded_.jump(0);
            lapAdded_.animateTo(1, theme.animation.elementMove, ui_.now);
        }
        lapCount_ = laps.size();
    }
    const double hasLaps = laps.empty() ? 0 : 1;
    if (elapsedTop_.to != hasLaps) elapsedTop_.animateTo(hasLaps, theme.animation.elementMoveFast, ui_.now);
    const double rowH = ui_.textHeight(kBigText);
    const double centred = inner.y + std::round((inner.h - rowH) / 2);
    const double t = elapsedTop_.value(ui_.now);
    const Rect row{toggle.x + 6, centred + (inner.y - centred) * t, inner.right() - toggle.x - 6, rowH};
    drawElapsed(row);
    if (settled() && tab_ == 1 && !elapsedTop_.running(ui_.now)) elapsedRow_ = {row.x, row.y, row.w, row.h};

    // The laps, newest first.
    const Rect list{inner.x, row.bottom() + 16, inner.w, std::max(0.0, toggle.y - 16 - row.bottom() - 16)};
    if (laps.empty() || list.h <= 0) return;
    const double lapTextH = ui_.textHeight(theme.pixelSize.small);
    const double itemH = lapTextH + 12;
    const double content = static_cast<double>(laps.size()) * (itemH + 4) - 4;
    const double offset = ui_.scroll(fxKey(kRightTimer, kLaps), lapsScroll_, list, content);
    const double added = lapAdded_.value(ui_.now);
    ui_.pushClip(list);
    for (size_t i = 0; i < laps.size(); ++i) {
        const size_t original = laps.size() - 1 - i;
        // addDisplaced: the others slide down from where they were.
        double y = list.y - offset + static_cast<double>(i) * (itemH + 4);
        if (i > 0) y -= (itemH + 4) * (1 - added);
        const Rect item{list.x, y, list.w, itemH};
        if (item.bottom() < list.y || item.y > list.bottom()) continue;
        const bool popping = i == 0 && added < 1;
        if (popping) {
            cairo_save(cr);
            cairo_push_group(cr);
        }
        fillRounded(cr, item, theme.rounding.small, theme.color("colLayer2"));
        const std::string number = std::to_string(laps.size() - i) + ".";
        const int lap = laps[original];
        const int last = original > 0 ? laps[original - 1] : 0;
        const int delta = lap - last;
        const std::string total = minutesSeconds(lap) + "." + twoDigits(lap % 100);
        const std::string minutes = twoDigits(static_cast<long long>(std::floor(std::floor(delta) / 100.0 / 60)));
        const std::string plus = "+" + (minutes == "00" ? std::string{} : minutes + ":") +
                                 twoDigits(static_cast<long long>(std::floor(std::fmod(delta / 100.0, 60)))) + "." +
                                 twoDigits(delta % 100);
        const double smallSize = theme.pixelSize.small;
        const double numberW = std::ceil(ui_.textWidth(number, smallSize));
        const double totalW = std::ceil(ui_.textWidth(total, smallSize));
        const double plusW = std::ceil(ui_.textWidth(plus, theme.pixelSize.smaller));
        const double plusH = ui_.textHeight(theme.pixelSize.smaller);
        const double ty = item.y + 6 + qtCenterOffset(itemH - 12, lapTextH) - 1;
        ui_.text(number, smallSize, {item.x + 10, ty, numberW, lapTextH}, theme.color("colSubtext"), HAlign::Left, false);
        ui_.text(total, smallSize, {item.x + 10 + numberW + 5, ty, totalW, lapTextH}, theme.m3("m3onBackground"),
                 HAlign::Left, false);
        ui_.text(plus, theme.pixelSize.smaller, {item.right() - 10 - plusW, item.y + 6 + qtCenterOffset(itemH - 12, plusH),
                                                 plusW, plusH},
                 theme.color("colPrimary"), HAlign::Left, false);
        if (popping) {
            cairo_pattern_t* flat = cairo_pop_group(cr);
            // popin: opacity and scale from 0, about the item's centre.
            cairo_translate(cr, item.cx(), item.cy());
            cairo_scale(cr, std::max(added, 1e-3), std::max(added, 1e-3));
            cairo_translate(cr, -item.cx(), -item.cy());
            cairo_set_source(cr, flat);
            cairo_paint_with_alpha(cr, added);
            cairo_pattern_destroy(flat);
            cairo_restore(cr);
        }
    }
    ui_.popClip();
    ui_.scrollBar(fxKey(kRightTimer, kLapsBar), lapsScroll_, list, content, offset);
}

void TimerTab::drawElapsed(const Rect& row) {
    const Theme& theme = ui_.theme;
    const int time = timer_.stopwatchTime();
    shownTime_ = time;
    const std::string main = minutesSeconds(time);
    const std::string hundredths = ":" + twoDigits(time % 100);
    const double h = ui_.textHeight(kBigText);
    const double mainW = std::ceil(ui_.textWidth(main, kBigText));
    ui_.text(main, kBigText, {row.x, row.y, mainW, h}, theme.m3("m3onSurface"), HAlign::Left, false);
    ui_.text(hundredths, kBigText, {row.x + mainW, row.y, std::max(0.0, row.w - mainW), h}, theme.color("colSubtext"),
             HAlign::Left, false);
}

int TimerTab::timeoutMs(Clock::time_point) const {
    if (tab_ == 0 && timer_.pomodoroRunning()) {
        // The next whole second of Date.now().
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
        return static_cast<int>(1000 - ms % 1000);
    }
    // A running stopwatch changes every frame: liveRect() keeps it drawing,
    // paced by the compositor's frame callbacks, with no timer of its own.
    return -1;
}

std::optional<Rect> TimerTab::liveRect(Clock::time_point now) const {
    auto& timer = const_cast<TimerService&>(timer_);
    if (tab_ == 0 && circle_.w > 0 && (timer.pomodoroRunning() || degree_.running(now))) {
        if (timer.pomodoroSecondsLeft() != shownSeconds_) return circle_;
        // The arc's end moves a fraction of a pixel each second: it is drawn
        // again once that adds up to an eighth of one, and where it stops.
        const double moved = std::abs(degree_.value(now) - drawnDegree_) * M_PI / 180 * (kCircle / 2 - kLineWidth);
        if (moved >= 0.125 || (!degree_.running(now) && moved > 0)) return circle_;
    }
    if (tab_ == 1 && elapsedRow_.w > 0 && timer.stopwatchRunning() && timer.stopwatchTime() != shownTime_) {
        return elapsedRow_;
    }
    return std::nullopt;
}

void TimerTab::drawLive() {
    cairo_t* cr = ui_.cr;
    const Rect r = tab_ == 0 ? circle_ : elapsedRow_;
    // What lies under it, built up again: the sidebar's colLayer0 and the
    // bottom card's colLayer1 (both may be translucent).
    cairo_save(cr);
    cairo_rectangle(cr, r.x, r.y, r.w, r.h);
    cairo_clip(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    setColor(cr, ui_.theme.color("colLayer0"));
    cairo_paint(cr);
    setColor(cr, ui_.theme.color("colLayer1"));
    cairo_paint(cr);
    if (tab_ == 0) drawCircle(r);
    else drawElapsed(r);
    cairo_restore(cr);
}

}  // namespace

std::unique_ptr<BottomTab> makeTimerTab(PanelUi& ui, RightEnv& env) {
    return std::make_unique<TimerTab>(ui, env);
}

}  // namespace codenamemeep
