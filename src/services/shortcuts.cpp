#include "services/shortcuts.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>

#include <nlohmann/json.hpp>

namespace codenamemeep {

namespace fs = std::filesystem;

const std::vector<ShortcutSpec>& portedShortcuts() {
    using A = ShortcutAction;
    // Descriptions are the QML ones (Bar.qml, SidebarLeft.qml, Overlay.qml,
    // GlobalStates.qml, Overview.qml, Brightness.qml). settingsToggle has no
    // handler in the rice; the dot-changes Super+Escape bind dispatches it, so
    // it opens the Module 11 Settings window here.
    static const std::vector<ShortcutSpec> table = {
        {"barToggle", "Toggles bar on press", A::Command, "bar toggle", nullptr},
        {"barOpen", "Opens bar on press", A::Command, "bar open", nullptr},
        {"barClose", "Closes bar on press", A::Command, "bar close", nullptr},
        {"panelFamilyCycle", "Cycles panel family", A::Command, "panelFamily cycle", nullptr},
        {"sidebarLeftToggle", "Toggles left sidebar on press", A::Command, "sidebarLeft toggle", nullptr},
        {"sidebarLeftOpen", "Opens left sidebar on press", A::Command, "sidebarLeft open", nullptr},
        {"sidebarLeftClose", "Closes left sidebar on press", A::Command, "sidebarLeft close", nullptr},
        {"sidebarLeftToggleDetach", "Detach left sidebar into a window/Attach it back", A::Command,
         "sidebarLeft detach", nullptr},
        {"sidebarRightToggle", "Toggles right sidebar on press", A::Command, "sidebarRight toggle", nullptr},
        {"sidebarRightOpen", "Opens right sidebar on press", A::Command, "sidebarRight open", nullptr},
        {"sidebarRightClose", "Closes right sidebar on press", A::Command, "sidebarRight close", nullptr},
        {"mediaControlsToggle", "Toggles media controls on press", A::Command, "mediaControls toggle", nullptr},
        {"mediaControlsOpen", "Opens media controls on press", A::Command, "mediaControls open", nullptr},
        {"mediaControlsClose", "Closes media controls on press", A::Command, "mediaControls close", nullptr},
        {"osdVolumeTrigger", "Triggers volume OSD on press", A::Command, "osdVolume trigger", nullptr},
        {"osdVolumeHide", "Hides volume OSD on press", A::Command, "osdVolume hide", nullptr},
        {"overlayToggle", "Toggles overlay on press", A::Command, "overlay toggle", nullptr},
        {"oskToggle", "Toggles on screen keyboard on press", A::Command, "osk toggle", nullptr},
        {"cheatsheetToggle", "Toggles cheatsheet on press", A::Command, "cheatsheet toggle", nullptr},
        {"cheatsheetOpen", "Opens cheatsheet on press", A::Command, "cheatsheet open", nullptr},
        {"cheatsheetClose", "Closes cheatsheet on press", A::Command, "cheatsheet close", nullptr},
        {"wallpaperSelectorToggle", "Toggle wallpaper selector", A::Command, "wallpaperSelector toggle", nullptr},
        {"wallpaperSelectorRandom", "Select random wallpaper in current folder", A::Command,
         "wallpaperSelector random", nullptr},
        {"lock", "Locks the screen", A::Command, "lock", nullptr},
        {"sessionToggle", "Toggles session screen on press", A::Command, "session toggle", nullptr},
        {"sessionOpen", "Opens session screen on press", A::Command, "session open", nullptr},
        {"sessionClose", "Closes session screen on press", A::Command, "session close", nullptr},
        {"oskOpen", "Opens on screen keyboard on press", A::Command, "osk open", nullptr},
        {"oskClose", "Closes on screen keyboard on press", A::Command, "osk close", nullptr},
        {"workspaceNumber", "Hold to show workspace numbers, release to show icons", A::Command, "bar superdown",
         "bar superup"},
        {"brightnessIncrease", "Increase brightness", A::Command, "brightness increment", nullptr},
        {"brightnessDecrease", "Decrease brightness", A::Command, "brightness decrement", nullptr},
        {"settingsToggle", "Toggles the settings window", A::Command, "settings toggle", nullptr},
        {"searchToggle", "Toggles search on press", A::SearchToggle, nullptr, nullptr},
        {"overviewWorkspacesClose", "Closes overview on press", A::SearchClose, nullptr, nullptr},
        {"overviewWorkspacesToggle", "Toggles overview on press", A::SearchToggle, nullptr, nullptr},
        {"searchToggleRelease", "Toggles search on release", A::SearchRelease, nullptr, nullptr},
        {"searchToggleReleaseInterrupt",
         "Interrupts possibility of search being toggled on release. "
         "This is necessary because GlobalShortcut.onReleased in quickshell triggers whether or not you press "
         "something else while holding the key. "
         "To make sure this works consistently, use binditn = MODKEYS, catchall in an automatically triggered "
         "submap that includes everything.",
         A::SearchInterrupt, nullptr, nullptr},
        {"overviewClipboardToggle", "Toggle clipboard query on overview widget", A::ClipboardToggle, nullptr, nullptr},
        {"overviewEmojiToggle", "Toggle emoji query on overview widget", A::EmojiToggle, nullptr, nullptr},
        {"regionScreenshot", "Takes a screenshot of the selected region", A::Command, "region screenshot", nullptr},
        {"regionSearch", "Searches the selected region", A::Command, "region search", nullptr},
        {"regionOcr", "Recognizes text in the selected region", A::Command, "region ocr", nullptr},
        {"regionRecord", "Records the selected region", A::Command, "region record", nullptr},
        {"regionRecordWithSound", "Records the selected region with sound", A::Command, "region recordWithSound",
         nullptr},
    };
    return table;
}

const ShortcutSpec* findShortcut(std::string_view name) {
    for (const ShortcutSpec& spec : portedShortcuts()) {
        if (name == spec.name) return &spec;
    }
    return nullptr;
}

std::optional<std::set<std::string>> parseGlobalShortcutsJson(const std::string& text) {
    const nlohmann::json doc = nlohmann::json::parse(text, nullptr, false);
    if (!doc.is_array()) return std::nullopt;
    std::set<std::string> names;
    for (const auto& entry : doc) {
        if (!entry.is_object()) continue;
        const auto it = entry.find("name");
        if (it != entry.end() && it->is_string()) names.insert(it->get<std::string>());
    }
    return names;
}

ShortcutPlan planShortcuts(const std::string& appId, const std::set<std::string>& takenNames,
                           const std::set<std::string>& alreadyRegistered) {
    ShortcutPlan plan;
    for (const ShortcutSpec& spec : portedShortcuts()) {
        if (alreadyRegistered.count(spec.name)) continue;
        const std::string full = appId + ":" + spec.name;
        if (takenNames.count(full)) {
            plan.taken.push_back(full);
        } else {
            plan.toRegister.push_back(&spec);
        }
    }
    return plan;
}

bool SuperTapState::released() {
    if (!mightTrigger_) {
        mightTrigger_ = true;
        return false;
    }
    return true;
}

std::vector<int> findShellPids(const fs::path& procDir, int selfPid, size_t limit) {
    std::vector<int> pids;
    std::error_code ec;
    for (fs::directory_iterator it(procDir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (name.empty() || !std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isdigit(c); })) {
            continue;
        }
        const int pid = std::atoi(name.c_str());
        if (pid == selfPid) continue;
        std::ifstream in(it->path() / "comm");
        std::string comm;
        if (!std::getline(in, comm)) continue;
        if (comm != "qs" && comm != "quickshell") continue;
        // An exited but unreaped qs (zombie) keeps its comm; it will never
        // register anything, so do not wait for it.
        std::ifstream statFile(it->path() / "stat");
        std::string stat;
        if (std::getline(statFile, stat)) {
            const size_t close = stat.rfind(')');
            if (close != std::string::npos && close + 2 < stat.size()
                && (stat[close + 2] == 'Z' || stat[close + 2] == 'X')) {
                continue;
            }
        }
        pids.push_back(pid);
        if (pids.size() >= limit) break;
    }
    std::sort(pids.begin(), pids.end());
    return pids;
}

bool cliphistWatcherRunning(const fs::path& procDir) {
    std::error_code ec;
    for (fs::directory_iterator it(procDir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (name.empty() || !std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isdigit(c); })) {
            continue;
        }
        std::ifstream in(it->path() / "cmdline", std::ios::binary);
        std::string cmd(4096, '\0');
        in.read(cmd.data(), static_cast<std::streamsize>(cmd.size()));
        cmd.resize(static_cast<size_t>(in.gcount()));
        std::replace(cmd.begin(), cmd.end(), '\0', ' ');
        if (cmd.find("wl-paste") != std::string::npos && cmd.find("--watch") != std::string::npos &&
            cmd.find("cliphist") != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::string shortcutAppId(const char* env) {
    if (!env || !*env) return kDefaultShortcutAppId;
    const std::string value = env;
    const bool plain = value.size() <= 64 && std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '.' || c == '_' || c == '-';
    });
    return plain ? value : kDefaultShortcutAppId;
}


}  // namespace codenamemeep
