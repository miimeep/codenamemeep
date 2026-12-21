// services/Brightness.qml: one BrightnessMonitor per screen, driven by
// ddcutil (monitors found by `ddcutil detect --brief`) or brightnessctl,
// stepping into Hyprsunset's gamma below 0 % and above while the gamma is
// lowered; plus the anti-flashbang multiplier (light.antiFlashbang.enable
// in dark mode: grim | magick mean lightness after window/workspace events).
//
// Every process is a short-lived child watched by pidfd in the main poll
// loop: the detect and init chain at startup (and when the screens change),
// a `setvcp` / `brightnessctl s` per change (DDC debounced 300 ms), and the
// anti-flashbang probe per event burst. Nothing runs while idle.
#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <poll.h>

#include "bar/process.h"
#include "services/nightlight.h"

namespace codenamemeep {

struct DdcMonitor {
    std::string name;    // the DRM connector without its card prefix ("DP-2")
    std::string busNum;  // "8" for /dev/i2c-8
};

// ddcProc's SplitParser ("\n\n" chunks starting with "Display ").
std::vector<DdcMonitor> parseDdcDetect(const std::string& output);
// initProc's line: "<a> <b> <c> <current> <max>"; nullopt when not numeric.
std::optional<std::pair<int, int>> parseBrightnessLine(const std::string& line);
// brightnessMultiplierForLightness(x)
double antiFlashbangMultiplier(double lightness);

class Brightness {
public:
    using Clock = std::chrono::steady_clock;
    using Spawn = std::function<void(const std::vector<std::string>&)>;

    struct Monitor {
        std::string screen;
        bool isDdc = false;
        std::string busNum;
        int rawMaxBrightness = 100;
        double brightness = 0;
        double brightnessMultiplier = 1;
        bool ready = false;
        double synced = 0;  // the multipliedBrightness last written (or read)
        std::optional<Clock::time_point> setDue;
        std::optional<Clock::time_point> screenshotDue;
        std::unique_ptr<ChildProcess> screenshot;
    };

    // `screenshotDir`: root.screenshotDir (namespaced for this daemon).
    Brightness(NightLight& nightLight, Spawn spawnDetached, std::string screenshotDir);
    ~Brightness();

    // Quickshell.screens by name: a change rebuilds every monitor and
    // detects the DDC displays again.
    void setScreens(const std::vector<std::string>& screens);
    // Config.options.light.antiFlashbang.enable, and Appearance.m3colors.darkmode.
    void setAntiFlashbang(bool enabled, bool darkmode);

    // Brightness.increaseBrightness / decreaseBrightness on Hyprland's
    // focused monitor.
    void increase(const std::string& focusedMonitor);
    void decrease(const std::string& focusedMonitor);
    // Brightness.brightnessChanged: a ready monitor got a new value (not the one read at startup).
    std::function<void()> onBrightnessChanged;
    // Hyprland.onRawEvent (activewindowv2, windowtitlev2, workspacev2).
    void hyprlandEvent(const std::string& name);

    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t index);
    int timeoutMs(Clock::time_point now) const;
    void tick(Clock::time_point now);

    const std::vector<Monitor>& monitors() const { return monitors_; }
    Monitor* monitor(const std::string& screen);
    // BrightnessMonitor.setBrightness(), 0..1.
    void set(const std::string& screen, double value);
    double multipliedBrightness(const Monitor& m) const;
    bool detecting() const { return ddcProc_ != nullptr; }

    // Tests: replaces starting child jobs (the argv); results are then fed
    // through the *Finished methods.
    std::function<void(const std::vector<std::string>&)> testSpawn;
    void ddcDetectFinished(const std::string& output);
    void initFinished(size_t index, const std::string& output);
    void screenshotFinished(size_t index, const std::string& output);

    static std::vector<std::string> syncCommand(const Monitor& m, double value);
    std::vector<std::string> initCommand(const Monitor& m) const;
    std::vector<std::string> screenshotCommand(const Monitor& m) const;

private:
    void initializeMonitor(size_t index);
    void setBrightness(Monitor& m, double value);
    void changed(Monitor& m);
    void syncBrightness(Monitor& m);
    void execSet(const std::vector<std::string>& argv);
    bool startJob(std::unique_ptr<ChildProcess>& slot, const std::vector<std::string>& argv);

    NightLight& nightLight_;
    Spawn spawnDetached_;
    std::string screenshotDir_;
    bool antiFlashbangConfig_ = false;
    bool antiFlashbangActive_ = false;  // config && darkmode
    bool screensSet_ = false;
    std::vector<std::string> screens_;
    std::vector<Monitor> monitors_;
    std::vector<DdcMonitor> ddcMonitors_;
    std::unique_ptr<ChildProcess> ddcProc_;
    std::unique_ptr<ChildProcess> initProc_;
    size_t initIndex_ = 0;
    std::unique_ptr<ChildProcess> setProc_;
    std::vector<std::unique_ptr<ChildProcess>> dying_;  // exec() stops the previous run
};

}  // namespace codenamemeep
