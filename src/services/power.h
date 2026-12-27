// The three power profiles, on laptops only: Energy Saver (power-saver, the
// integrated GPU), Balanced (balanced, the system's own GPU choice: integrated,
// discrete for programs that ask) and Performance (performance, the discrete
// GPU). This finds the machine and says what each means; the daemon applies it.
//
// New programs follow at once (environment). The compositor picks its GPU when
// it starts, so AQ_DRM_DEVICES in settings.lua waits for the next login.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace codenamemeep {

enum class PowerMode { Saver, Balanced, Performance };
const char* powerModeName(PowerMode mode);  // "saver", "balanced", "performance" (config power.profile)
std::optional<PowerMode> parsePowerMode(const std::string& name);

struct Gpu {
    std::string card;    // "card1": numbers move between boots, so never written out
    std::string vendor;  // "0x8086"
    std::string device;
    std::string driver;  // "i915", "nvidia", "nouveau", "amdgpu", ...
    bool panel = false;  // drives the built-in screen
    bool bootVga = false;
};

struct Machine {
    bool laptop = false;
    std::vector<Gpu> gpus;
    // Both null unless there are two GPUs to choose between.
    const Gpu* integrated() const;
    const Gpu* discrete() const;
};

// A system battery, or a portable DMI chassis type. `sys` is /sys.
bool isLaptop(const std::filesystem::path& sys);
Machine detectMachine(const std::filesystem::path& sys = "/sys");

// What programs started under `mode` get; empty without two GPUs. Balanced
// forces nothing: these values only undo another mode's, where that is needed.
// `usrShare` holds glvnd's EGL vendor files.
std::vector<std::pair<std::string, std::string>> gpuEnvironment(const Machine& machine, PowerMode mode,
                                                                const std::filesystem::path& usrShare = "/usr/share");
// The part of settings.lua for `mode`: a "-- power: MODE" line, then for two
// GPUs the environment and the compositor's AQ_DRM_DEVICES. Balanced leaves a
// fresh login untouched.
std::string powerSettingsLua(const Machine& machine, PowerMode mode,
                             const std::filesystem::path& usrShare = "/usr/share");
// The mode a settings.lua was written for ("" when none).
std::string powerModeIn(const std::string& settingsLua);
// The discrete GPU's runtime power management file when it is held awake
// ("on"), else empty. Writing it takes root, so it is only reported.
std::filesystem::path gpuKeptAwake(const Machine& machine, const std::filesystem::path& sys = "/sys");

}  // namespace codenamemeep
