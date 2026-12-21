#include "services/brightness.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace codenamemeep {

namespace {

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

std::vector<std::string> split(const std::string& s, const std::string& sep) {
    std::vector<std::string> out;
    size_t start = 0;
    for (;;) {
        const size_t at = s.find(sep, start);
        out.push_back(s.substr(start, at == std::string::npos ? std::string::npos : at - start));
        if (at == std::string::npos) break;
        start = at + sep.size();
    }
    return out;
}

std::string shellSingleQuoteEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    return out;
}

// parseInt: leading whitespace, optional sign, digits.
std::optional<int> parseIntJs(const std::string& s) {
    const std::string t = trim(s);
    if (t.empty()) return std::nullopt;
    char* end = nullptr;
    const long v = std::strtol(t.c_str(), &end, 10);
    if (end == t.c_str()) return std::nullopt;
    return static_cast<int>(v);
}

constexpr auto kDdcSetDelay = std::chrono::milliseconds(300);
constexpr auto kContentSwitchDelay = std::chrono::milliseconds(30);
constexpr auto kWorkspaceAnimationDelay = std::chrono::milliseconds(500);

}  // namespace

std::vector<DdcMonitor> parseDdcDetect(const std::string& output) {
    std::vector<DdcMonitor> out;
    for (const std::string& chunk : split(output, "\n\n")) {
        if (chunk.rfind("Display ", 0) != 0) continue;
        std::optional<std::string> name;
        std::optional<std::string> bus;
        for (const std::string& raw : split(chunk, "\n")) {
            const std::string line = trim(raw);
            if (!name && line.rfind("DRM connector:", 0) == 0) {
                // .split("-").slice(1).join("-"): "card0-DP-2" -> "DP-2"
                const size_t dash = line.find('-');
                name = dash == std::string::npos ? std::string() : line.substr(dash + 1);
            }
            if (!bus && line.rfind("I2C bus:", 0) == 0) {
                const size_t at = line.find("/dev/i2c-");
                if (at != std::string::npos) bus = line.substr(at + 9);
            }
        }
        // A missing line throws in the QML handler: the display is skipped.
        if (name && bus) out.push_back({*name, *bus});
    }
    return out;
}

std::optional<std::pair<int, int>> parseBrightnessLine(const std::string& line) {
    const std::vector<std::string> parts = split(line, " ");
    if (parts.size() < 5) return std::nullopt;
    const std::optional<int> current = parseIntJs(parts[3]);
    const std::optional<int> max = parseIntJs(parts[4]);
    if (!current || !max || *max <= 0) return std::nullopt;
    return std::make_pair(*current, *max);
}

double antiFlashbangMultiplier(double lightness) {
    // 6.600135 + 216.360356 * e^(-0.0811129189x), normalized to [0, 1].
    return (6.600135 + 216.360356 * std::pow(M_E, -0.0811129189 * lightness)) / 100.0;
}

Brightness::Brightness(NightLight& nightLight, Spawn spawnDetached, std::string screenshotDir)
    : nightLight_(nightLight), spawnDetached_(std::move(spawnDetached)), screenshotDir_(std::move(screenshotDir)) {}

Brightness::~Brightness() = default;

bool Brightness::startJob(std::unique_ptr<ChildProcess>& slot, const std::vector<std::string>& argv) {
    if (testSpawn) {
        testSpawn(argv);
        slot.reset();
        return true;
    }
    slot = std::make_unique<ChildProcess>();
    if (!slot->start(argv, true)) {
        slot.reset();
        return false;
    }
    return true;
}

void Brightness::setScreens(const std::vector<std::string>& screens) {
    if (screensSet_ && screens == screens_) return;
    screensSet_ = true;
    screens_ = screens;
    // monitors: Quickshell.screens.map(...) builds new objects.
    for (Monitor& m : monitors_) {
        if (m.screenshot) dying_.push_back(std::move(m.screenshot));
    }
    monitors_.clear();
    for (const std::string& s : screens) {
        Monitor m;
        m.screen = s;
        monitors_.push_back(std::move(m));
    }
    if (initProc_) dying_.push_back(std::move(initProc_));
    // onMonitorsChanged: ddcMonitors = []; ddcProc.running = true
    ddcMonitors_.clear();
    if (!ddcProc_) {
        if (!startJob(ddcProc_, {"ddcutil", "detect", "--brief"}) && !testSpawn) ddcDetectFinished("");
    }
}

void Brightness::ddcDetectFinished(const std::string& output) {
    ddcProc_.reset();
    ddcMonitors_ = parseDdcDetect(output);
    initializeMonitor(0);
}

std::vector<std::string> Brightness::initCommand(const Monitor& m) const {
    if (m.isDdc) return {"ddcutil", "-b", m.busNum, "getvcp", "10", "--brief"};
    return {"sh", "-c", "echo \"a b c $(brightnessctl g) $(brightnessctl m)\""};
}

void Brightness::initializeMonitor(size_t index) {
    if (index >= monitors_.size()) return;
    Monitor& m = monitors_[index];
    m.ready = false;
    // The first DDC display of that name whose bus an earlier monitor has not taken.
    const DdcMonitor* match = nullptr;
    for (const DdcMonitor& d : ddcMonitors_) {
        if (d.name != m.screen) continue;
        bool taken = false;
        for (size_t i = 0; i < index; ++i) taken |= monitors_[i].busNum == d.busNum;
        if (!taken) {
            match = &d;
            break;
        }
    }
    m.isDdc = match != nullptr;
    m.busNum = match ? match->busNum : "";
    initIndex_ = index;
    if (!startJob(initProc_, initCommand(m)) && !testSpawn) initFinished(index, "");
}

void Brightness::initFinished(size_t index, const std::string& output) {
    initProc_.reset();
    if (index >= monitors_.size()) return;
    Monitor& m = monitors_[index];
    // SplitParser: every line; the last valid one wins.
    for (const std::string& line : split(output, "\n")) {
        if (const auto parsed = parseBrightnessLine(line)) {
            m.rawMaxBrightness = parsed->second;
            m.brightness = static_cast<double>(parsed->first) / m.rawMaxBrightness;
            m.ready = true;
        }
    }
    // The value just read is not written back.
    m.synced = multipliedBrightness(m);
    initializeMonitor(index + 1);
}

Brightness::Monitor* Brightness::monitor(const std::string& screen) {
    for (Monitor& m : monitors_) {
        if (m.screen == screen) return &m;
    }
    return nullptr;
}

double Brightness::multipliedBrightness(const Monitor& m) const {
    return std::max(0.0, std::min(1.0, m.brightness * (antiFlashbangConfig_ ? m.brightnessMultiplier : 1.0)));
}

void Brightness::set(const std::string& screen, double value) {
    if (Monitor* m = monitor(screen)) setBrightness(*m, value);
}

void Brightness::setBrightness(Monitor& m, double value) {
    const double previous = m.brightness;
    m.brightness = std::max(0.0, std::min(1.0, value));
    changed(m);
    if (m.ready && m.brightness != previous && onBrightnessChanged) onBrightnessChanged();
}

void Brightness::changed(Monitor& m) {
    const double value = multipliedBrightness(m);
    if (value == m.synced) return;
    if (m.isDdc) {
        // setTimer: DDC monitors are slow; 300 ms after the last change.
        m.setDue = Clock::now() + kDdcSetDelay;
    } else {
        syncBrightness(m);
    }
}

std::vector<std::string> Brightness::syncCommand(const Monitor& m, double value) {
    const double v = std::max(value, 0.0);
    if (m.isDdc) {
        const int raw = std::max(static_cast<int>(std::floor(v * m.rawMaxBrightness)), 1);
        return {"ddcutil", "-b", m.busNum, "setvcp", "10", std::to_string(raw)};
    }
    const int percent = static_cast<int>(std::floor(v * 100));
    const std::string arg = percent == 0 ? "1" : std::to_string(percent) + "%";  // never fully black
    return {"brightnessctl", "--class", "backlight", "s", arg, "--quiet"};
}

void Brightness::syncBrightness(Monitor& m) {
    m.setDue.reset();
    m.synced = multipliedBrightness(m);
    execSet(syncCommand(m, m.synced));
}

void Brightness::execSet(const std::vector<std::string>& argv) {
    // setProc.exec(): one shared process; a new run stops the previous one.
    if (testSpawn) {
        testSpawn(argv);
        return;
    }
    if (setProc_ && setProc_->running()) {
        setProc_->terminate();
        dying_.push_back(std::move(setProc_));
    }
    setProc_ = std::make_unique<ChildProcess>();
    if (!setProc_->start(argv, false)) setProc_.reset();
}

void Brightness::increase(const std::string& focusedMonitor) {
    // While the gamma is lowered, raise it first.
    if (nightLight_.gamma() != 100) {
        nightLight_.setGamma(nightLight_.gamma() + 5);
        return;
    }
    if (Monitor* m = monitor(focusedMonitor)) setBrightness(*m, m->brightness + 0.05);
}

void Brightness::decrease(const std::string& focusedMonitor) {
    Monitor* m = monitor(focusedMonitor);
    if (m && m->brightness > 0) setBrightness(*m, m->brightness - 0.05);
    else nightLight_.setGamma(nightLight_.gamma() - 5);  // at 0 %, lower the gamma
}

void Brightness::setAntiFlashbang(bool enabled, bool darkmode) {
    const bool configChanged = enabled != antiFlashbangConfig_;
    antiFlashbangConfig_ = enabled;
    antiFlashbangActive_ = enabled && darkmode;
    if (configChanged) {
        for (Monitor& m : monitors_) changed(m);  // multipliedBrightness depends on it
    }
}

std::vector<std::string> Brightness::screenshotCommand(const Monitor& m) const {
    return {"bash", "-c",
            "mkdir -p '" + shellSingleQuoteEscape(screenshotDir_) + "'" + " && grim -o '" +
                shellSingleQuoteEscape(m.screen) + "' -" +
                " | magick png:- -colorspace Gray -format \"%[fx:mean*100]\" info:"};
}

void Brightness::hyprlandEvent(const std::string& name) {
    if (!antiFlashbangActive_) return;
    std::optional<Clock::duration> delay;
    if (name == "activewindowv2" || name == "windowtitlev2") delay = kContentSwitchDelay;
    else if (name == "workspacev2") delay = kWorkspaceAnimationDelay;
    if (!delay) return;
    for (Monitor& m : monitors_) m.screenshotDue = Clock::now() + *delay;  // screenshotTimer.restart()
}

void Brightness::screenshotFinished(size_t index, const std::string& output) {
    if (index >= monitors_.size()) return;
    Monitor& m = monitors_[index];
    m.screenshot.reset();
    spawnDetached_({"rm", screenshotDir_ + "/screenshot-" + m.screen + ".png"});  // cleanup
    char* end = nullptr;
    const std::string text = trim(output);
    const double lightness = std::strtod(text.c_str(), &end);
    if (end == text.c_str()) return;  // parseFloat -> NaN: no usable multiplier
    m.brightnessMultiplier = antiFlashbangMultiplier(lightness);
    changed(m);
}

int Brightness::timeoutMs(Clock::time_point now) const {
    int timeout = -1;
    const auto consider = [&](const std::optional<Clock::time_point>& due) {
        if (!due) return;
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(*due - now).count();
        const int v = static_cast<int>(std::max<long long>(0, ms + 1));
        if (timeout < 0 || v < timeout) timeout = v;
    };
    for (const Monitor& m : monitors_) {
        consider(m.setDue);
        consider(m.screenshotDue);
    }
    return timeout;
}

void Brightness::tick(Clock::time_point now) {
    for (size_t i = 0; i < monitors_.size(); ++i) {
        Monitor& m = monitors_[i];
        if (m.setDue && now >= *m.setDue) syncBrightness(m);
        if (m.screenshotDue && now >= *m.screenshotDue) {
            m.screenshotDue.reset();
            // running = false; running = true
            if (m.screenshot && m.screenshot->running()) {
                m.screenshot->terminate();
                dying_.push_back(std::move(m.screenshot));
            }
            startJob(m.screenshot, screenshotCommand(m));
        }
    }
}

void Brightness::appendPollFds(std::vector<pollfd>& fds) const {
    // Fixed layout: ddc, init, set, one per monitor, then the dying runs.
    const auto add = [&fds](const std::unique_ptr<ChildProcess>& p) {
        if (p) p->appendPollFds(fds);
        else {
            fds.push_back({-1, POLLIN, 0});
            fds.push_back({-1, POLLIN, 0});
        }
    };
    add(ddcProc_);
    add(initProc_);
    add(setProc_);
    for (const Monitor& m : monitors_) add(m.screenshot);
    for (const auto& p : dying_) add(p);
}

void Brightness::dispatch(const std::vector<pollfd>& fds, size_t index) {
    // The processes may have changed since appendPollFds (a screen change
    // during the Wayland dispatch); a pidfd stays readable, so an exit
    // missed here is seen on the next pass.
    // ChildProcess::dispatch only acts on fds that are still its own.
    const auto run = [&](std::unique_ptr<ChildProcess>& p, size_t& i) -> bool {
        if (i + 2 > fds.size()) return false;  // more processes than polled slots
        if (!p) {
            i += 2;
            return false;
        }
        return p->dispatch(fds, i);
    };
    size_t i = index;
    const size_t monitorCount = monitors_.size();
    const size_t dyingCount = dying_.size();
    const bool ddcDone = run(ddcProc_, i);
    const bool initDone = run(initProc_, i);
    if (run(setProc_, i)) setProc_.reset();
    std::vector<size_t> shots;
    for (size_t k = 0; k < monitorCount && k < monitors_.size(); ++k) {
        if (run(monitors_[k].screenshot, i)) shots.push_back(k);
    }
    for (size_t k = 0; k < dyingCount && k < dying_.size(); ++k) {
        if (run(dying_[k], i)) dying_[k].reset();
    }
    dying_.erase(std::remove(dying_.begin(), dying_.end(), nullptr), dying_.end());
    if (ddcDone && ddcProc_) ddcDetectFinished(ddcProc_->takeOutput());
    if (initDone && initProc_) initFinished(initIndex_, initProc_->takeOutput());
    for (size_t k : shots) {
        if (k < monitors_.size() && monitors_[k].screenshot) {
            screenshotFinished(k, monitors_[k].screenshot->takeOutput());
        }
    }
}

}  // namespace codenamemeep
