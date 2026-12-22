// Global shortcuts (hyprland-global-shortcuts-v1): the `GlobalShortcut { name: … }`
// handlers of the ii shell for the features codenamemeep has ported, so the
// existing `hl.dsp.global("quickshell:NAME")` binds work unchanged.
//
// Each entry maps the shortcut's pressed/released events to the IPC command
// that already implements the QML handler, so a shortcut and
// `codenamemeep <command>` always behave the same.
//
// Registering an `app_id:id` pair that another client already holds is a
// protocol error that ends the whole Wayland connection. So the daemon first
// asks Hyprland which names are taken (`j/globalshortcuts`) and skips those.
// While a `qs`/`quickshell` process runs, it registers nothing at all: a qs
// instance that registers after us would itself hit that error. The daemon
// then watches those processes with pidfds and registers once they exit.
// Pure parts live here so they can be unit tested.
#pragma once

#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace codenamemeep {

enum class ShortcutAction {
    Command,          // run onPressed / onReleased as IPC commands
    SearchToggle,     // Overview.qml searchToggle (press)
    SearchRelease,    // Overview.qml searchToggleRelease (press arms, release fires)
    SearchInterrupt,  // Overview.qml searchToggleReleaseInterrupt (press disarms)
    SearchClose,      // overviewWorkspacesClose
    ClipboardToggle,  // overviewClipboardToggle
    EmojiToggle,      // overviewEmojiToggle
};

struct ShortcutSpec {
    const char* name;         // GlobalShortcut.name
    const char* description;  // GlobalShortcut.description
    ShortcutAction action;
    const char* onPressed;    // IPC command, or nullptr
    const char* onReleased;   // IPC command, or nullptr
};

inline constexpr const char* kDefaultShortcutAppId = "quickshell";

// The shortcuts codenamemeep handles, in registration order.
const std::vector<ShortcutSpec>& portedShortcuts();
const ShortcutSpec* findShortcut(std::string_view name);

// `hyprctl globalshortcuts -j` / socket `j/globalshortcuts`: the taken
// "app_id:id" names. nullopt when the reply is not a JSON array (no reply,
// error text): the caller must then register nothing, since it cannot know
// which names are free.
std::optional<std::set<std::string>> parseGlobalShortcutsJson(const std::string& text);

struct ShortcutPlan {
    std::vector<const ShortcutSpec*> toRegister;
    std::vector<std::string> taken;  // names skipped because another client holds them
};
ShortcutPlan planShortcuts(const std::string& appId, const std::set<std::string>& takenNames,
                           const std::set<std::string>& alreadyRegistered = {});

// GlobalStates.superReleaseMightTrigger and the Overview.qml handlers.
class SuperTapState {
public:
    void pressed() { mightTrigger_ = true; }
    void interrupt() { mightTrigger_ = false; }
    // onReleased: true when the search should toggle. An interrupted release
    // re-arms instead, exactly as the QML does.
    bool released();
    bool armed() const { return mightTrigger_; }

private:
    bool mightTrigger_ = true;
};

// Live (not zombie) processes whose comm is `qs` or `quickshell`, excluding `selfPid`; at most
// `limit` of them, so the pidfd watch stays bounded.
std::vector<int> findShellPids(const std::filesystem::path& procDir, int selfPid, size_t limit = 8);

// True when some process under procDir is a `wl-paste ... --watch ... cliphist`
// clipboard recorder (codenamemeep's execs.lua or the ii rice's bash -c form).
bool cliphistWatcherRunning(const std::filesystem::path& procDir);

// $CODENAMEMEEP_SHORTCUT_APPID (tests use a private id so they never collide
// with a running qs). Falls back to "quickshell" when unset or not a plain
// identifier.
std::string shortcutAppId(const char* env);

}  // namespace codenamemeep
