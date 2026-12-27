// The state behind the quick toggles that no other service has: EasyEffects,
// Cloudflare WARP, Hyprland options (game mode and the
// anti-flashbang shader) and SongRec. Everything is asked from short children
// the poll loop watches, when a toggle that shows it appears; nothing runs in
// between. Outlives the sidebar, as the QML singletons do (a recognition goes
// on when it closes), and is a few hundred bytes.
#pragma once

#include <filesystem>
#include <functional>
#include <list>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <poll.h>

#include "bar/process.h"
#include "foundation/i18n.h"
#include "foundation/store.h"

namespace codenamemeep {

// Children with a callback each.
class JobList {
public:
    using Done = std::function<void(int exitCode, const std::string& output)>;
    // The job's id, or 0 when it did not start.
    int run(const std::vector<std::string>& argv, Done done);
    void cancel(int id);  // its callback is not called
    bool empty() const { return jobs_.empty(); }
    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t index);

private:
    struct Job {
        int id = 0;
        ChildProcess child;
        Done done;
    };
    std::list<Job> jobs_;
    int next_ = 1;
    mutable size_t polled_ = 0;
};

class ToggleService {
public:
    struct Env {
        const Translation& translation;
        const SettingsStore& config;
        std::filesystem::path shellDir;
        std::filesystem::path configHome;
        std::function<void(const std::vector<std::string>&)> spawn;
        std::function<void()> changed;
        // The laptop power profile: "saver", "balanced", "performance", or "" on a desktop.
        std::function<std::string()> powerMode{};
        std::function<void()> togglePower{};
    };
    explicit ToggleService(Env env) : env_(std::move(env)) {}

    // Component.onCompleted of the toggles of these types.
    void refresh(const std::vector<std::string>& types);
    // HyprlandConfig.reloaded(): the options shown are read again.
    void hyprlandReloaded();
    // The sidebar closed: options need no watching.
    void hidden() { options_.clear(); }

    bool easyEffectsAvailable() const { return easyAvailable_; }
    bool easyEffectsActive() const { return easyActive_; }
    void toggleEasyEffects();

    bool warpAvailable() const { return warpAvailable_; }  // classic panel: warp-cli answered
    bool warpActive() const { return warpActive_; }
    void toggleWarp();

    std::string powerProfile() const { return env_.powerMode ? env_.powerMode() : std::string{}; }
    void togglePowerProfile() {
        if (env_.togglePower) env_.togglePower();
    }

    bool gameMode() const { return gameMode_; }
    void toggleGameMode();

    bool antiFlashbang() const { return shader_ == shaderPath(false) || antiFlashbangWeak(); }
    bool antiFlashbangWeak() const { return shader_ == shaderPath(true); }
    void cycleAntiFlashbang();
    void setAntiFlashbang(bool on, bool weak);

    bool songRecRunning() const { return songJob_ != 0; }
    bool songRecMonitor() const { return songMonitor_; }
    void toggleSongRec();
    void toggleSongRecSource();

    JobList& jobs() { return jobs_; }

private:
    using Options = std::vector<std::pair<std::string, std::string>>;

    std::string shaderPath(bool weak) const;
    void configureHyprland(const Options& set, const std::vector<std::string>& reset,
                           const std::vector<std::string>& addLines = {},
                           const std::vector<std::string>& removeLines = {});
    void fetchOption(const std::string& key);
    void notify(const char* title, const char* body);
    void warpRegister();
    void recognized(const std::string& output);

    Env env_;
    JobList jobs_;
    std::vector<std::string> options_;  // watched
    bool easyAvailable_ = false;
    bool easyActive_ = false;
    bool warpAvailable_ = false;
    bool warpActive_ = false;
    bool warpRegistered_ = false;  // tried once, not on every opening
    bool gameMode_ = false;
    std::string shader_;
    int songJob_ = 0;
    int songNotice_ = 0;
    bool songMonitor_ = true;
};

// `hyprctl getoption -j`: the value, as text; empty when there is none.
std::string parseHyprlandOption(const std::string& output);

}  // namespace codenamemeep
