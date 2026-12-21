#include "services/nightlight.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace codenamemeep {

namespace {

// inBetween(t, from, to): inclusive, wrapping around midnight.
bool inBetween(int t, int from, int to) {
    if (from < to) return t >= from && t <= to;
    return t >= from || t <= to;
}

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

}  // namespace

int nightLightClockPart(const std::string& text, int index) {
    size_t start = 0;
    for (int i = 0; i < index; ++i) {
        const size_t colon = text.find(':', start);
        if (colon == std::string::npos) return 0;  // undefined -> NaN
        start = colon + 1;
    }
    const size_t end = text.find(':', start);
    const std::string part = trim(text.substr(start, end == std::string::npos ? std::string::npos : end - start));
    if (part.empty()) return 0;  // Number("") is 0
    char* stop = nullptr;
    const double value = std::strtod(part.c_str(), &stop);
    if (*stop != '\0' || !std::isfinite(value)) return 0;
    return static_cast<int>(value);
}

void NightLight::setTemperatureActive(bool active) {
    if (temperatureActive_ == active) return;
    temperatureActive_ = active;
    ++generation_;
}

void NightLight::setSchedule(const NightLightSchedule& schedule) {
    const NightLightSchedule old = schedule_;
    schedule_ = schedule;
    // Connections { target: Config.options.light.night; onColorTemperatureChanged }
    if (schedule.colorTemperature != old.colorTemperature && temperatureActive_) {
        spawn_({"hyprctl", "hyprsunset", "temperature", std::to_string(schedule.colorTemperature)});
    }
    if (schedule.automatic != old.automatic) {
        // onAutomaticChanged
        manualActive_.reset();
        firstEvaluation_ = true;
        reEvaluate();
    }
}

void NightLight::setClock(int hour, int minute) {
    if (!clockSet_) {
        // The initial binding: no change handler.
        clockSet_ = true;
        clockHour_ = hour;
        clockMinute_ = minute;
        return;
    }
    if (hour == clockHour_ && minute == clockMinute_) return;
    clockHour_ = hour;
    clockMinute_ = minute;
    reEvaluate();  // onClockMinuteChanged
}

void NightLight::load() {
    ensureState();
}

void NightLight::reEvaluate() {
    const int t = clockHour_ * 60 + clockMinute_;
    const int from = nightLightClockPart(schedule_.from, 0) * 60 + nightLightClockPart(schedule_.from, 1);
    const int to = nightLightClockPart(schedule_.to, 0) * 60 + nightLightClockPart(schedule_.to, 1);
    const int manual = manualActiveHour_ * 60 + manualActiveMinute_;
    // A manual override lasts until the schedule's next edge passes.
    if (manualActive_ && (inBetween(from, manual, t) || inBetween(to, manual, t))) manualActive_.reset();
    const bool shouldBeOn = inBetween(t, from, to);
    if (shouldBeOn != shouldBeOn_) {
        shouldBeOn_ = shouldBeOn;
        ensureState();  // onShouldBeOnChanged
    }
    if (firstEvaluation_) {
        firstEvaluation_ = false;
        ensureState();
    }
}

void NightLight::ensureState() {
    if (manualActive_) return;
    if (!schedule_.automatic) {
        disableTemperature();
        return;
    }
    if (shouldBeOn_) enableTemperature();
    else disableTemperature();
}

void NightLight::startHyprsunset() {
    spawn_({"bash", "-c", "pidof hyprsunset || hyprsunset"});
}

void NightLight::enableTemperature() {
    setTemperatureActive(true);
    startHyprsunset();
    spawn_({"bash", "-c", "hyprctl hyprsunset temperature " + std::to_string(schedule_.colorTemperature)});
}

void NightLight::disableTemperature() {
    setTemperatureActive(false);
    // Kill hyprsunset to clear any temperature filter; enableTemperature()
    // and setGamma() start it again when needed.
    spawn_({"bash", "-c", "killall hyprsunset 2>/dev/null"});
}

void NightLight::setGamma(double gamma) {
    // `property int gamma`: the clamped value, rounded into the int.
    const int value = static_cast<int>(std::lround(std::clamp(gamma, double(kGammaLowerLimit), 100.0)));
    if (value != gamma_) {
        gamma_ = value;
        ++generation_;
    }
    startHyprsunset();
    spawn_({"bash", "-c", "hyprctl hyprsunset gamma " + std::to_string(gamma_)});
    if (onGammaChangeAttempt) onGammaChangeAttempt();
}

void NightLight::fetchedState(const std::string& output) {
    const std::string text = trim(output);
    if (text.empty() || text.rfind("Couldn't", 0) == 0) setTemperatureActive(false);
    else setTemperatureActive(text != "6500");  // 6500 is the default when off
}

void NightLight::toggleTemperature(std::optional<bool> active) {
    if (!manualActive_) {
        manualActive_ = temperatureActive_;
        manualActiveHour_ = clockHour_;
        manualActiveMinute_ = clockMinute_;
    }
    manualActive_ = active ? *active : !*manualActive_;
    if (*manualActive_) enableTemperature();
    else disableTemperature();
}

NightLightSchedule nightLightSchedule(const SettingsStore& config) {
    NightLightSchedule s;
    s.automatic = config.getBool("light.night.automatic", false);
    s.from = config.getString("light.night.from", "19:00");
    s.to = config.getString("light.night.to", "06:30");
    s.colorTemperature = config.getInt("light.night.colorTemperature", 5000);
    return s;
}

}  // namespace codenamemeep
