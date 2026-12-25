#include "rightbar/toggleservice.h"

#include <algorithm>

namespace codenamemeep {

int JobList::run(const std::vector<std::string>& argv, Done done) {
    Job& job = jobs_.emplace_back();
    if (!job.child.start(argv, true)) {
        jobs_.pop_back();
        return 0;
    }
    job.id = next_++;
    job.done = std::move(done);
    return job.id;
}

void JobList::cancel(int id) {
    for (Job& job : jobs_) {
        if (job.id != id) continue;
        job.done = nullptr;
        job.child.terminate();
    }
}

void JobList::appendPollFds(std::vector<pollfd>& fds) const {
    for (const Job& job : jobs_) job.child.appendPollFds(fds);
    polled_ = jobs_.size();
}

void JobList::dispatch(const std::vector<pollfd>& fds, size_t index) {
    std::list<Job> finished;
    size_t left = std::min(polled_, jobs_.size());
    for (auto it = jobs_.begin(); left > 0; --left) {
        const auto job = it++;
        if (job->child.dispatch(fds, index)) finished.splice(finished.end(), jobs_, job);
    }
    polled_ = 0;
    for (Job& job : finished) {
        if (job.done) job.done(job.child.exitCode(), job.child.takeOutput());
    }
}

std::string parseHyprlandOption(const std::string& output) {
    const json object = json::parse(output, nullptr, false);
    if (!object.is_object()) return {};
    for (const auto& [key, value] : object.items()) {
        if (key == "option" || key == "set") continue;
        return value.is_string() ? value.get<std::string>() : value.dump();
    }
    return {};
}

std::string ToggleService::shaderPath(bool weak) const {
    return (env_.shellDir / "services/hyprlandAntiFlashbangShader" /
            (weak ? "anti-flashbang-weak.glsl" : "anti-flashbang.glsl")).string();
}

void ToggleService::notify(const char* title, const char* body) {
    env_.spawn({"notify-send", env_.translation.tr(title), env_.translation.tr(body), "-a", "Shell"});
}

void ToggleService::refresh(const std::vector<std::string>& types) {
    for (const std::string& type : types) {
        if (type == "easyEffects") {
            jobs_.run({"bash", "-c", "command -v easyeffects || flatpak info com.github.wwmm.easyeffects > /dev/null 2>&1"},
                      [this](int code, const std::string&) {
                          easyAvailable_ = code == 0;
                          env_.changed();
                      });
            jobs_.run({"bash", "-c", "pidof easyeffects || flatpak ps | grep com.github.wwmm.easyeffects > /dev/null 2>&1"},
                      [this](int code, const std::string&) {
                          easyActive_ = code == 0;
                          env_.changed();
                      });
        } else if (type == "cloudflareWarp") {
            if (!commandExists("warp-cli")) continue;
            jobs_.run({"warp-cli", "status"}, [this](int, const std::string& text) {
                if (!text.empty()) warpAvailable_ = true;
                if (text.find("Unable") != std::string::npos) warpRegister();
                else if (text.find("Connected") != std::string::npos) warpActive_ = true;
                else if (text.find("Disconnected") != std::string::npos) warpActive_ = false;
                env_.changed();
            });
        } else if (type == "powerProfile") {
            // One call for both properties: `s "balanced"` and the profiles' list.
            jobs_.run({"busctl", "--system", "get-property", "org.freedesktop.UPower.PowerProfiles",
                       "/org/freedesktop/UPower/PowerProfiles", "org.freedesktop.UPower.PowerProfiles", "ActiveProfile",
                       "Profiles"},
                      [this](int code, const std::string& text) {
                          if (code != 0) return;
                          const std::string first = text.substr(0, text.find('\n'));
                          for (const char* name : {"power-saver", "balanced", "performance"}) {
                              if (first.find(name) != std::string::npos) powerProfile_ = name;
                          }
                          hasPerformance_ = text.find("performance", first.size()) != std::string::npos;
                          env_.changed();
                      });
        } else if (type == "gameMode" || type == "antiFlashbang") {
            const std::string key = type == "gameMode" ? "animations:enabled" : "decoration:screen_shader";
            if (std::find(options_.begin(), options_.end(), key) == options_.end()) options_.push_back(key);
            fetchOption(key);
        }
    }
}

void ToggleService::hyprlandReloaded() {
    for (const std::string& key : options_) fetchOption(key);
}

void ToggleService::fetchOption(const std::string& key) {
    jobs_.run({"hyprctl", "getoption", "-j", key}, [this, key](int, const std::string& text) {
        const std::string value = parseHyprlandOption(text);
        if (key == "animations:enabled") {
            if (value.empty()) return;
            gameMode_ = value == "0" || value == "false";
        } else {
            shader_ = value;
        }
        env_.changed();
    });
}

void ToggleService::configureHyprland(const Options& set, const std::vector<std::string>& reset,
                                      const std::vector<std::string>& addLines,
                                      const std::vector<std::string>& removeLines) {
    // The ii config's shell overrides file when that config is in use, else
    // the one the standalone codenamemeep config loads last.
    std::filesystem::path file = env_.configHome / "hypr/hyprland/shellOverrides/main.lua";
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) file = env_.configHome / "hypr/codenamemeep/shellOverrides.lua";
    std::vector<std::string> argv{(env_.shellDir / "scripts/hyprland/hyprconfigurator.py").string(), "--file",
                                  file.string()};
    for (const auto& [key, value] : set) argv.insert(argv.end(), {"--set", key, value});
    for (const std::string& key : reset) argv.insert(argv.end(), {"--reset", key});
    for (const std::string& line : addLines) argv.insert(argv.end(), {"--add-line", line});
    for (const std::string& line : removeLines) argv.insert(argv.end(), {"--remove-line", line});
    env_.spawn(argv);
}

void ToggleService::toggleEasyEffects() {
    easyActive_ = !easyActive_;
    if (easyActive_) {
        env_.spawn({"bash", "-c",
                    "easyeffects --hide-window --service-mode || flatpak run com.github.wwmm.easyeffects --hide-window "
                    "--service-mode"});
    } else {
        env_.spawn({"bash", "-c", "pkill easyeffects || flatpak pkill com.github.wwmm.easyeffects"});
    }
    env_.changed();
}

void ToggleService::toggleWarp() {
    warpActive_ = !warpActive_;
    env_.spawn({"warp-cli", warpActive_ ? "connect" : "disconnect"});
    env_.changed();
}

void ToggleService::warpRegister() {
    if (warpRegistered_) return;
    warpRegistered_ = true;
    jobs_.run({"warp-cli", "registration", "new"}, [this](int code, const std::string&) {
        if (code != 0) {
            notify("Cloudflare WARP", "Registration failed. Please inspect manually with the <tt>warp-cli</tt> command");
            return;
        }
        jobs_.run({"warp-cli", "connect"}, [this](int connected, const std::string&) {
            if (connected != 0) {
                notify("Cloudflare WARP", "Connection failed. Please inspect manually with the <tt>warp-cli</tt> command");
            }
        });
    });
}

void ToggleService::cyclePowerProfile() {
    if (hasPerformance_) {
        powerProfile_ = powerProfile_ == "power-saver" ? "balanced" : powerProfile_ == "balanced" ? "performance" : "power-saver";
    } else {
        powerProfile_ = powerProfile_ == "balanced" ? "power-saver" : "balanced";
    }
    env_.spawn({"busctl", "--system", "set-property", "org.freedesktop.UPower.PowerProfiles",
                "/org/freedesktop/UPower/PowerProfiles", "org.freedesktop.UPower.PowerProfiles", "ActiveProfile", "s",
                powerProfile_});
    env_.changed();
}

void ToggleService::toggleGameMode() {
    static const Options kGame = {{"animations:enabled", "0"},  {"decoration:shadow:enabled", "0"},
                                  {"decoration:blur:enabled", "0"}, {"general:gaps_in", "0"},
                                  {"general:gaps_out", "0"},    {"general:border_size", "1"},
                                  {"decoration:rounding", "0"}, {"general:allow_tearing", "1"},
                                  {"general:gaps_workspaces", "0"}};
    // What is not an option: no Super+Q, so a slip cannot close the game, and
    // no gaps on the special workspace, whose rule overrides general:gaps_out.
    static const std::vector<std::string> kLines = {
        "hl.unbind(\"SUPER + Q\")",
        "hl.workspace_rule({ workspace = \"special:special\", gaps_out = 0 })",
    };
    gameMode_ = !gameMode_;
    if (gameMode_) {
        configureHyprland(kGame, {}, kLines);
    } else {
        std::vector<std::string> keys;
        for (const auto& [key, value] : kGame) keys.push_back(key);
        configureHyprland({}, keys, {}, kLines);
    }
    env_.changed();
}

void ToggleService::setAntiFlashbang(bool on, bool weak) {
    // Damage tracking 1 (monitor only) prevents weird flashes.
    if (on) configureHyprland({{"decoration:screen_shader", shaderPath(weak)}, {"debug:damage_tracking", "1"}}, {});
    else configureHyprland({}, {"decoration:screen_shader", "debug:damage_tracking"});
}

void ToggleService::cycleAntiFlashbang() {
    setAntiFlashbang(!antiFlashbang() || antiFlashbangWeak(), !antiFlashbang());
}

void ToggleService::toggleSongRec() {
    if (songNotice_) jobs_.cancel(songNotice_);
    songNotice_ = 0;
    if (songJob_) {
        jobs_.cancel(songJob_);
        songJob_ = 0;
    } else {
        songJob_ = jobs_.run({(env_.shellDir / "scripts/musicRecognition/recognize-music.sh").string(), "-i",
                              std::to_string(env_.config.getInt("musicRecognition.interval", 4)), "-t",
                              std::to_string(env_.config.getInt("musicRecognition.timeout", 16)), "-s",
                              songMonitor_ ? "monitor" : "input"},
                             [this](int code, const std::string& text) {
                                 songJob_ = 0;
                                 recognized(text);
                                 if (code == 1) notify("Couldn't recognize music", "Make sure you have songrec installed");
                                 env_.changed();
                             });
    }
    env_.changed();
}

void ToggleService::toggleSongRecSource() {
    songMonitor_ = !songMonitor_;
    env_.changed();
}

void ToggleService::recognized(const std::string& output) {
    const json reply = json::parse(output, nullptr, false);
    const auto track = reply.is_object() ? reply.find("track") : reply.end();
    if (!reply.is_object() || track == reply.end() || !track->is_object()) {
        notify("Couldn't recognize music", "Perhaps what you're listening to is too niche");
        return;
    }
    const auto text = [&](const char* key) {
        const auto it = track->find(key);
        return it != track->end() && it->is_string() ? it->get<std::string>() : std::string{};
    };
    const std::string name = text("title") + " - " + text("subtitle");
    const std::string url = text("url");
    songNotice_ = jobs_.run({"notify-send", env_.translation.tr("Music Recognized"), name, "-A", "Shazam", "-A", "YouTube",
                             "-a", "Shell"},
                            [this, name, url](int, const std::string& action) {
                                songNotice_ = 0;
                                if (action.empty()) return;
                                if (action[0] != '0') {
                                    env_.spawn({"xdg-open", "https://www.youtube.com/results?search_query=" + name});
                                } else if (url.rfind("http", 0) == 0) {
                                    env_.spawn({"xdg-open", url});
                                }
                            });
}

}  // namespace codenamemeep
