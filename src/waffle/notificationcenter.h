// WaffleNotificationCenter.qml / NotificationCenterContent.qml: the waffle
// family's notification centre (GlobalStates.sidebarRightOpen), revealed
// from the right: the notifications grouped by app, then the calendar pane
// (date header, month grid, the Pomodoro's focus footer).
#pragma once

#include <ctime>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "services/notifications.h"
#include "ui/anim.h"
#include "ui/panelview.h"
#include "waffle/kit.h"

namespace codenamemeep {

// The calendar's weeks: 6 rows of 7 days, from the week holding the 1st.
struct WaffleCalendarDay {
    int year = 0, month = 0, day = 0;  // month 1..12
    bool inMonth = false;
    bool today = false;
};
std::vector<WaffleCalendarDay> waffleCalendarMonth(int year, int month, int firstDayOfWeek, const std::tm& today);

class NotificationCenterView : public PanelView {
public:
    struct Env {
        Notifications* notifications = nullptr;
        std::function<std::string(std::time_t, const std::string& pattern)> format;  // Qt date patterns
        int firstDayOfWeek = 1;  // 0 Sunday
        bool force2CharDayOfWeek = true;
        std::function<bool()> focusRunning;
        std::function<int()> focusMinutes;
        std::function<void(int deltaMinutes)> changeFocus;
        std::function<void()> startFocus, endFocus;
        std::function<void()> close;
        std::function<std::string()> linkColor;
    };

    NotificationCenterView(WaffleKit& kit, Env env);
    ~NotificationCenterView() override { kit_.release(fx_); }

    void beginClose();
    bool done(Clock::time_point now) const { return closing_ && !slide_.running(now); }

    PanelLayer layer() const override;
    void setSize(double width, double height) override;
    void draw(cairo_t* cr, Clock::time_point now) override;
    int timeoutMs(Clock::time_point now) const override;
    void pointerMotion(double x, double y) override;
    void pointerLeave() override;
    void press(double x, double y, uint32_t button) override;
    void release(double x, double y, uint32_t button) override;
    void scroll(double dx, double dy, double steps) override;
    bool key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) override;
    void focusLost() override;

    static constexpr double kContentWidth = 334;
    double calendarHeight() const;

private:
    struct Target {
        enum class Kind { None, Snooze, ClearAll, GroupDismiss, Dismiss, Action, Expand, Collapse, PrevMonth, NextMonth,
                          FocusMinus, FocusPlus, Focus, Group, Notification };
        Kind kind = Kind::None;
        int id = 0;  // notification id, or group index
        std::string text;  // action identifier, app name
        Rect rect;
    };
    void drawNotifications(cairo_t* cr, const Rect& r);
    double drawGroup(cairo_t* cr, const NotificationGroup& g, int index, double x, double y, double w, bool measure);
    double drawSingle(cairo_t* cr, const Notification& n, const std::string& expandText, int group, double x, double y,
                      double w, bool measure);
    void drawCalendar(cairo_t* cr, const Rect& r);
    const Target* targetAt(double x, double y) const;
    WButtonState stateOf(const Target& t) const;
    void smallButton(cairo_t* cr, Target target, const std::string& icon, const std::string& text, bool checked);
    void activate(const Target& t, uint32_t button);

    WaffleKit& kit_;
    Effects fx_;  // this view's animations
    Env env_;
    double width_ = 0, height_ = 0;
    Tween slide_;
    bool closing_ = false;
    bool inside_ = false;
    double px_ = -1, py_ = -1;
    double downX_ = -1, downY_ = -1;
    uint32_t downButton_ = 0;
    bool pressed_ = false;
    std::vector<Target> targets_;
    std::set<std::string> expanded_;  // groups, by app name
    double scroll_ = 0;
    Rect listRect_;
    bool collapsed_ = false;
    int monthOffset_ = 0;  // from the current month
};

}  // namespace codenamemeep
