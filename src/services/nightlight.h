// services/Hyprsunset.qml (the dot-changes version): the night light
// schedule (light.night.{automatic,from,to,colorTemperature}), the manual
// toggle and the gamma. hyprctl is unreliable, so turning the filter off
// kills hyprsunset ("auto-off now actually turns off") and turning it on
// starts it again before `hyprctl hyprsunset temperature`.
//
// Wayland- and process-free: commands go through `spawn` (execDetached);
// the daemon feeds the clock minute, config changes and the startup
// `hyprctl hyprsunset temperature` query (fetchState).
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "foundation/store.h"

namespace codenamemeep {

struct NightLightSchedule {
    bool automatic = false;   // light.night.automatic && Config.ready
    std::string from = "19:00";
    std::string to = "06:30";
    int colorTemperature = 5000;
};

class NightLight {
public:
    using Spawn = std::function<void(const std::vector<std::string>&)>;
    static constexpr int kGammaLowerLimit = 25;

    explicit NightLight(Spawn spawn) : spawn_(std::move(spawn)) {}

    // Config values (onAutomaticChanged and the colorTemperature
    // Connections run when they change; from/to apply at the next minute).
    void setSchedule(const NightLightSchedule& schedule);
    // DateTime.clock: reEvaluate on every minute change.
    void setClock(int hour, int minute);
    // shell.qml: Hyprsunset.load() once at startup.
    void load();
    // fetchProc's output (`hyprctl hyprsunset temperature`).
    void fetchedState(const std::string& output);

    void toggleTemperature(std::optional<bool> active = std::nullopt);
    void setGamma(double gamma);
    // gammaChangeAttempt: every setGamma(), also at a limit.
    std::function<void()> onGammaChangeAttempt;

    bool temperatureActive() const { return temperatureActive_; }
    int gamma() const { return gamma_; }
    bool shouldBeOn() const { return shouldBeOn_; }
    std::optional<bool> manualActive() const { return manualActive_; }
    const NightLightSchedule& schedule() const { return schedule_; }

    // The fetchProc command.
    static std::vector<std::string> fetchCommand() { return {"bash", "-c", "hyprctl hyprsunset temperature"}; }

    // Bumped whenever something the UI shows changes (gamma, temperatureActive).
    unsigned generation() const { return generation_; }

private:
    void reEvaluate();
    void ensureState();
    void enableTemperature();
    void disableTemperature();
    void startHyprsunset();
    void setTemperatureActive(bool active);

    Spawn spawn_;
    NightLightSchedule schedule_;
    int gamma_ = 100;
    bool shouldBeOn_ = false;
    bool firstEvaluation_ = true;
    bool temperatureActive_ = false;
    int clockHour_ = 0;
    int clockMinute_ = 0;
    bool clockSet_ = false;
    std::optional<bool> manualActive_;
    int manualActiveHour_ = 0;
    int manualActiveMinute_ = 0;
    unsigned generation_ = 0;
};

// `property int fromHour: Number(from.split(":")[0])`: a missing or
// non-numeric part is NaN, which an int property stores as 0.
int nightLightClockPart(const std::string& text, int index);

// light.night.* of the config.
NightLightSchedule nightLightSchedule(const SettingsStore& config);

}  // namespace codenamemeep
