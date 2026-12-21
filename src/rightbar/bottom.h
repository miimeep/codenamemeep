// BottomWidgetGroup.qml: the card at the bottom of the right sidebar. Collapsed
// it is one row (the date and the tasks left); expanded, a navigation rail of
// Calendar / To Do / Timer and the chosen widget beside it. Its state lives in
// Persistent.states.sidebar.bottomGroup.
#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "rightbar/env.h"
#include "rightbar/panelui.h"
#include "services/todo.h"
#include "ui/anim.h"

namespace codenamemeep {

// calendar_layout.js getCalendarLayout(): 6 weeks of 7 days from Monday.
// `today` is 1 for the highlighted day, 0 in the month, -1 outside it. Keeps
// the script's month lengths (getPrevMonthDays gives July 30 days).
struct CalendarDay {
    int day = 0;
    int today = 0;
};
struct CalendarGrid {
    CalendarDay days[6][7];
};
// `year`, `month` (1-12) and `day` of the date shown; `highlight` marks `day`.
CalendarGrid calendarLayout(int year, int month, int day, int weekdayMonday0, bool highlight);

// The widget that a tab shows (CalendarWidget, TodoWidget, PomodoroWidget).
class BottomTab {
public:
    using Clock = std::chrono::steady_clock;
    virtual ~BottomTab() = default;
    virtual void draw(const Rect& area) = 0;
    virtual bool animating() const { return false; }
    virtual int timeoutMs(Clock::time_point) const { return -1; }
    virtual void tick(Clock::time_point) {}
    // Returns whether the key was used.
    virtual bool key(uint32_t, const std::string&, KeyModifiers) { return false; }
    virtual void paste(const std::string&) {}
    // What changes by itself (a running timer), when it is due to be drawn
    // again; drawLive() then draws only that, over the last frame.
    virtual std::optional<Rect> liveRect(Clock::time_point) const { return std::nullopt; }
    virtual void drawLive() {}
};

std::unique_ptr<BottomTab> makeTodoTab(PanelUi& ui, RightEnv& env, Todo& todo);
std::unique_ptr<BottomTab> makeTimerTab(PanelUi& ui, RightEnv& env);

class BottomGroup {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr double kExpandedHeight = 350;
    static constexpr double kCollapsedHeight = 50;  // the collapsed row with its margins

    BottomGroup(PanelUi& ui, RightEnv& env, Todo& todo);
    ~BottomGroup();

    // implicitHeight, as it animates.
    double height() const;
    void draw(const Rect& box);
    bool animating() const;
    void tick(Clock::time_point now) {
        if (fadeIn_ && now >= *fadeIn_) ui_.dirty = true;
        if (content_) content_->tick(now);
    }
    bool key(uint32_t keysym, const std::string& text, KeyModifiers mods) {
        return content_ && !collapsed_ && content_->key(keysym, text, mods);
    }
    void paste(const std::string& text) {
        if (content_) content_->paste(text);
    }
    // A running timer that is due: its rect, drawn by drawLive() over the last frame.
    std::optional<Rect> liveRect(Clock::time_point now) const;
    void drawLive() {
        if (content_) content_->drawLive();
    }
    int timeoutMs(Clock::time_point now) const;

    bool collapsed() const { return collapsed_; }
    int tab() const { return tab_; }
    void setCollapsed(bool collapsed);
    void selectTab(int index);
    int monthShift() const;  // the calendar's, while it is loaded (tests)

private:
    void drawCollapsed(const Rect& box, double opacity);
    void drawExpanded(const Rect& box, double opacity);
    void drawRail(const Rect& box);
    void drawHeaderButton(FxKey id, const Rect& rect, const char* icon, std::function<void()> action);
    std::unique_ptr<BottomTab> makeTab(int index);
    void startFade(Clock::time_point now);
    void applyCollapse(Clock::time_point now);

    PanelUi& ui_;
    RightEnv& env_;
    Todo& todo_;
    bool collapsed_ = false;
    int tab_ = 0;
    Tween height_;
    Tween collapsedOpacity_;
    Tween expandedOpacity_;
    bool pendingCollapse_ = false;
    bool pendingTab_ = false;
    std::optional<Clock::time_point> fadeIn_;  // collapseCleanFadeTimer
    Tween highlightTop_;
    // TabSwitchAnim: out (fade, up 10 px), the source swaps, then in from below.
    std::optional<Clock::time_point> switchAt_;
    int shownTab_ = 0;
    std::unique_ptr<BottomTab> content_;
    Clock::time_point lastNow_{};
    bool placed_ = false;

    friend class CalendarTab;
};

}  // namespace codenamemeep
