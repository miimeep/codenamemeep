// LauncherSearch.qml (with AppSearch, Cliphist and Emojis): the results for
// a query, in the binding's order. One exists while the overview is open;
// apps, clipboard lines and emojis are read when a query first needs them and
// go with it. qalc and `cliphist list` run as children watched by poll().
#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <poll.h>

#include "bar/process.h"
#include "overview/apps.h"
#include "overview/clipthumbs.h"
#include "services/packages.h"

namespace codenamemeep {

class SettingsStore;

enum class ResultIcon { None, Material, Text, System };

struct LauncherResult {
    std::string id;  // an app's desktop entry id
    std::string type;
    std::string name;
    std::string iconName;
    ResultIcon iconType = ResultIcon::None;
    std::string verb;
    bool monospace = false;
    std::string rawValue;  // the cliphist line
    bool blurImage = false;
    std::vector<LauncherResult> actions;
    std::function<void()> execute;
};

struct LauncherPrefixes {
    std::string action = "/";
    std::string app = ">";
    std::string clipboard = ";";
    std::string emojis = ":";
    std::string math = "=";
    std::string shellCommand = "$";
    std::string webSearch = "?";
    bool showDefaultActionsWithoutPrefix = true;

    std::vector<std::string> all() const { return {action, app, clipboard, emojis, math, shellCommand, webSearch}; }
};

struct LauncherConfig {
    LauncherPrefixes prefix;
    int nonAppResultDelay = 30;
    std::string engineBaseUrl = "https://www.google.com/search?q=";
    std::vector<std::string> excludedSites{"quora.com", "facebook.com"};
    std::string terminal = "kitty -1";
    bool clipboardWorkSafety = false;  // workSafety.enable.clipboard
    std::vector<std::string> networkNameKeywords;
    std::vector<std::string> linkKeywords;

    static LauncherConfig read(const SettingsStore& config);
};

struct LauncherEnv {
    std::function<void(const std::vector<std::string>& argv, const std::string& workingDirectory)> spawn;
    std::function<void(const std::string& url)> openUrl;       // Qt.openUrlExternally
    std::function<void(const std::string& text)> setClipboard;  // Quickshell.clipboardText
    std::function<void(const std::string& text)> addTodo;       // Todo.addTask
    std::function<void(const std::string& lua)> dispatch;       // Hyprland.dispatch
    std::function<std::string()> networkName;                   // Network.networkName
    std::filesystem::path shellDir;      // Quickshell.shellPath("")
    std::filesystem::path userActions;   // Directories.userActions
    std::filesystem::path emojiScript;   // Emojis.emojiScriptPath
    std::filesystem::path packageScript;  // scripts/packages.sh
    std::function<PackageSystem()> packageSystem;
    std::vector<std::filesystem::path> dataDirs;
    std::string locale;
};

// StringUtils.cleanPrefix / cleanOnePrefix (shellSingleQuoteEscape is
// overlay/floatingimage.h's, tolerantUrl services/http.h's).
std::string cleanPrefix(const std::string& s, const std::string& prefix);
std::string cleanOnePrefix(const std::string& s, const std::vector<std::string>& prefixes);
// SearchItem.highlightContent without the markup: which bytes of `content`
// are underlined (each query character matched in order, case folded).
std::vector<bool> highlightedBytes(const std::string& content, const std::string& query);
// "install NAME" searches packages instead of everything else.
inline constexpr const char* kInstallPrefix = "install ";
// Cliphist.entryIsImage
bool cliphistEntryIsImage(const std::string& entry);

class LauncherSearch {
public:
    using Clock = std::chrono::steady_clock;

    LauncherSearch(LauncherConfig config, LauncherEnv env);

    void setQuery(const std::string& query, Clock::time_point now);
    const std::string& query() const { return query_; }
    const std::vector<LauncherResult>& results() const { return results_; }
    // Bumped whenever results() is rebuilt (onResultsChanged).
    unsigned generation() const { return generation_; }
    const LauncherConfig& config() const { return config_; }

    void tick(Clock::time_point now);  // the nonAppResultDelay timer
    int timeoutMs(Clock::time_point now) const;
    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t& index, Clock::time_point now);

    // The thumbnail of a clipboard image (ClipThumbnails::get); nullptr until
    // it has arrived, which thumbnailGeneration() then counts.
    cairo_surface_t* thumbnail(const ClipImage& image, int maxW, int maxH) { return thumbs_.get(image.id, maxW, maxH); }
    unsigned thumbnailGeneration() const { return thumbGeneration_; }

    // Cliphist.copy / deleteEntry / wipe / superpaste.
    void cliphistCopy(const std::string& entry);
    void cliphistDelete(const std::string& entry);
    void cliphistWipe();
    void superpaste(int count, bool images);

    size_t appCount() const { return apps_ ? apps_->size() : 0; }  // tests
    size_t emojiCount() const { return emojis_ ? emojis_->size() : 0; }

private:
    void rebuild(Clock::time_point now);
    std::vector<LauncherResult> appResults(const std::string& search);
    std::vector<LauncherResult> clipboardResults(const std::string& search);
    std::vector<LauncherResult> emojiResults(const std::string& search);
    void loadApps();
    void loadEmojis();
    void refreshClipboard();
    void runMath();
    std::string installTerm() const;  // "" unless the query names a package
    void queuePackages(Clock::time_point now);
    void searchPackages();
    std::vector<LauncherResult> packageResults();

    struct Action {
        std::string name;
        std::function<void(const std::string& args)> execute;
    };
    std::vector<Action> actions();

    LauncherConfig config_;
    LauncherEnv env_;
    std::string query_;
    std::vector<LauncherResult> results_;
    unsigned generation_ = 0;
    std::string mathResult_;
    std::optional<Clock::time_point> mathDue_;
    std::unique_ptr<ChildProcess> math_;
    std::string mathBuffer_;
    // One search runs at a time; what was typed meanwhile is searched next.
    static constexpr int kPackageDebounceMs = 150;
    std::optional<Clock::time_point> packagesDue_;
    std::unique_ptr<ChildProcess> packageSearch_;
    std::optional<PackageSystem> system_;
    std::string searchedTerm_;  // what packageSearch_ was given
    std::string foundTerm_;     // what packages_ answers
    std::vector<Package> packages_;
    int packageExit_ = 0;
    std::optional<std::vector<DesktopApp>> apps_;
    std::vector<std::string> appTargets_;  // `${name} `
    std::optional<std::vector<std::string>> emojis_;
    std::optional<std::vector<std::string>> clips_;
    std::vector<std::string> clipTargets_;
    std::unique_ptr<ChildProcess> clipList_;
    std::unique_ptr<ChildProcess> clipEdit_;  // delete or wipe, then a refresh
    ClipThumbnails thumbs_;
    unsigned thumbGeneration_ = 0;
    mutable unsigned polled_ = 0;
};

}  // namespace codenamemeep
