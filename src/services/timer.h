// services/TimerService.qml: the Pomodoro timer and the stopwatch, kept in
// Persistent.states.timer. Nothing ticks: the Pomodoro's next phase is a
// deadline for the loop, and what is shown is worked out from the start time
// when it is drawn.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "foundation/i18n.h"
#include "foundation/store.h"

namespace codenamemeep {

class TimerService {
public:
    struct Env {
        SettingsStore& persistent;
        const SettingsStore& config;
        const Translation& translation;
        std::function<void(const std::vector<std::string>&)> spawn;  // execDetached
        std::function<int64_t()> nowMs;                               // Date.now()
    };

    explicit TimerService(Env env);

    // Pomodoro
    int focusTime() const;
    int breakTime() const;
    int longBreakTime() const;
    int cyclesBeforeLongBreak() const;
    bool pomodoroRunning() const;
    bool pomodoroBreak() const;
    bool pomodoroLongBreak() const;
    int pomodoroCycle() const;
    int pomodoroLapDuration() const;
    // pomodoroSecondsLeft: refreshed while running, kept while paused.
    int pomodoroSecondsLeft();
    void togglePomodoro();
    void resetPomodoro();

    // Stopwatch (10 ms units)
    bool stopwatchRunning() const;
    int stopwatchTime();
    std::vector<int> stopwatchLaps() const;
    void toggleStopwatch();
    void stopwatchReset();
    void stopwatchRecordLap();

    // The loop: when the Pomodoro next changes phase (ms from now), or -1.
    int timeoutMs() const;
    // At or after that deadline: the phase changes and the notification goes out.
    void tick();
    // A change anything showing the timers should draw (the phase, a toggle).
    uint64_t generation() const { return generation_; }

private:
    int64_t nowSeconds() const { return env_.nowMs() / 1000; }
    int64_t now10ms() const { return env_.nowMs() / 10; }
    void refreshPomodoro();
    void refreshStopwatch();

    Env env_;
    int secondsLeft_ = 0;
    int stopwatchTime_ = 0;
    uint64_t generation_ = 0;
};

}  // namespace codenamemeep
