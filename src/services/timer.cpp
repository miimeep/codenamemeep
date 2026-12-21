#include "services/timer.h"

#include <algorithm>

#include <nlohmann/json.hpp>

namespace codenamemeep {

namespace {

// `property int` keeps the low 32 bits of what JavaScript gives it.
int32_t toInt32(int64_t value) {
    return static_cast<int32_t>(static_cast<uint32_t>(static_cast<uint64_t>(value)));
}

std::string replaceArg(std::string text, const std::string& value) {
    if (const size_t at = text.find("%1"); at != std::string::npos) text.replace(at, 2, value);
    return text;
}

}  // namespace

TimerService::TimerService(Env env) : env_(std::move(env)) {
    secondsLeft_ = pomodoroLapDuration();  // "Reasonable init value"
    if (!stopwatchRunning()) stopwatchReset();
    else refreshStopwatch();
    if (pomodoroRunning()) refreshPomodoro();
}

int TimerService::focusTime() const {
    return env_.config.getInt("time.pomodoro.focus", 1500);
}
int TimerService::breakTime() const {
    return env_.config.getInt("time.pomodoro.breakTime", 300);
}
int TimerService::longBreakTime() const {
    return env_.config.getInt("time.pomodoro.longBreak", 900);
}
int TimerService::cyclesBeforeLongBreak() const {
    return env_.config.getInt("time.pomodoro.cyclesBeforeLongBreak", 4);
}
bool TimerService::pomodoroRunning() const {
    return env_.persistent.getBool("timer.pomodoro.running");
}
bool TimerService::pomodoroBreak() const {
    return env_.persistent.getBool("timer.pomodoro.isBreak");
}
int TimerService::pomodoroCycle() const {
    return env_.persistent.getInt("timer.pomodoro.cycle");
}
bool TimerService::pomodoroLongBreak() const {
    return pomodoroBreak() && pomodoroCycle() + 1 == cyclesBeforeLongBreak();
}
int TimerService::pomodoroLapDuration() const {
    return pomodoroLongBreak() ? longBreakTime() : pomodoroBreak() ? breakTime() : focusTime();
}

int TimerService::pomodoroSecondsLeft() {
    if (pomodoroRunning()) refreshPomodoro();
    return secondsLeft_;
}

void TimerService::refreshPomodoro() {
    SettingsStore& p = env_.persistent;
    const int64_t start = p.getInt("timer.pomodoro.start");
    if (nowSeconds() >= start + pomodoroLapDuration()) {
        const bool isBreak = !p.getBool("timer.pomodoro.isBreak");
        p.set("timer.pomodoro.isBreak", isBreak);
        p.set("timer.pomodoro.start", toInt32(nowSeconds()));
        const Translation& t = env_.translation;
        std::string message;
        if (isBreak && pomodoroCycle() + 1 == cyclesBeforeLongBreak()) {
            message = replaceArg(t.tr("🌿 Long break: %1 minutes"), std::to_string(longBreakTime() / 60));
        } else if (isBreak) {
            message = replaceArg(t.tr("☕ Break: %1 minutes"), std::to_string(breakTime() / 60));
        } else {
            message = replaceArg(t.tr("🔴 Focus: %1 minutes"), std::to_string(focusTime() / 60));
        }
        env_.spawn({"notify-send", "Pomodoro", message, "-a", "Shell"});
        if (env_.config.getBool("sounds.pomodoro")) {
            // Audio.playSystemSound("alarm-clock-elapsed"): .oga and .ogg both tried.
            const std::string base = "/usr/share/sounds/" + env_.config.getString("sounds.theme", "freedesktop") +
                                     "/stereo/alarm-clock-elapsed";
            env_.spawn({"ffplay", "-nodisp", "-autoexit", base + ".oga"});
            env_.spawn({"ffplay", "-nodisp", "-autoexit", base + ".ogg"});
        }
        if (!isBreak) p.set("timer.pomodoro.cycle", (pomodoroCycle() + 1) % std::max(1, cyclesBeforeLongBreak()));
        ++generation_;
    }
    secondsLeft_ = static_cast<int>(pomodoroLapDuration() - (nowSeconds() - p.getInt("timer.pomodoro.start")));
}

void TimerService::togglePomodoro() {
    SettingsStore& p = env_.persistent;
    const bool running = !pomodoroRunning();
    p.set("timer.pomodoro.running", running);
    if (running) p.set("timer.pomodoro.start", toInt32(nowSeconds() + secondsLeft_ - pomodoroLapDuration()));
    ++generation_;
}

void TimerService::resetPomodoro() {
    SettingsStore& p = env_.persistent;
    p.set("timer.pomodoro.running", false);
    p.set("timer.pomodoro.isBreak", false);
    p.set("timer.pomodoro.start", toInt32(nowSeconds()));
    p.set("timer.pomodoro.cycle", 0);
    refreshPomodoro();
    ++generation_;
}

int TimerService::timeoutMs() const {
    if (!pomodoroRunning()) return -1;
    const int64_t due = (static_cast<int64_t>(env_.persistent.getInt("timer.pomodoro.start")) + pomodoroLapDuration()) * 1000;
    return static_cast<int>(std::clamp<int64_t>(due - env_.nowMs(), 0, 24LL * 3600 * 1000));
}

void TimerService::tick() {
    if (pomodoroRunning() && timeoutMs() == 0) refreshPomodoro();
}

bool TimerService::stopwatchRunning() const {
    return env_.persistent.getBool("timer.stopwatch.running");
}

void TimerService::refreshStopwatch() {
    // stopwatchStart is an int too: the difference wraps back to the right value.
    stopwatchTime_ = toInt32(now10ms() - env_.persistent.getInt("timer.stopwatch.start"));
}

int TimerService::stopwatchTime() {
    if (stopwatchRunning()) refreshStopwatch();
    return stopwatchTime_;
}

std::vector<int> TimerService::stopwatchLaps() const {
    std::vector<int> laps;
    if (const auto* j = env_.persistent.find("timer.stopwatch.laps"); j && j->is_array()) {
        for (const auto& lap : *j) {
            if (lap.is_number()) laps.push_back(static_cast<int>(lap.get<double>()));
        }
    }
    return laps;
}

void TimerService::toggleStopwatch() {
    SettingsStore& p = env_.persistent;
    if (stopwatchRunning()) {
        refreshStopwatch();  // the Timer's last tick
        p.set("timer.stopwatch.running", false);
    } else {
        if (stopwatchTime_ == 0) p.set("timer.stopwatch.laps", nlohmann::json::array());
        p.set("timer.stopwatch.running", true);
        p.set("timer.stopwatch.start", toInt32(now10ms() - stopwatchTime_));
    }
    ++generation_;
}

void TimerService::stopwatchReset() {
    stopwatchTime_ = 0;
    env_.persistent.set("timer.stopwatch.laps", nlohmann::json::array());
    env_.persistent.set("timer.stopwatch.running", false);
    ++generation_;
}

void TimerService::stopwatchRecordLap() {
    const int time = stopwatchTime();
    nlohmann::json laps = nlohmann::json::array();
    for (const int lap : stopwatchLaps()) laps.push_back(lap);
    laps.push_back(time);
    env_.persistent.set("timer.stopwatch.laps", laps);
    ++generation_;
}

}  // namespace codenamemeep
