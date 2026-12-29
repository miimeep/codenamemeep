// The Hyprland side of the Settings app: keyboard layouts, the layout-switch
// keys, the cursor, monitors and the user's own keybinds live under the
// shell config's "hyprland" key, and the daemon renders them into
// ~/.config/hypr/codenamemeep/settings.lua, which init.lua loads after
// everything else. Every value is checked before it reaches the file, so
// nothing typed into Settings can break the Lua or run code: what fails the
// check is left out.
//
// Also the readers for what Settings shows: Hyprland's monitor and bind JSON
// and the installed cursor themes.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "foundation/store.h"

namespace codenamemeep {

// The layout-switch choices (xkb grp: options), for Settings and tests.
struct LayoutSwitchOption {
    const char* value;  // "" = none
    const char* label;  // untranslated
};
const std::vector<LayoutSwitchOption>& layoutSwitchOptions();

// A user keybind (config hyprland.binds[]).
struct UserBind {
    std::string keys;         // "SUPER + SHIFT + E"
    std::string action;       // exec, shell, close, float, fullscreen, maximize, pin
    std::string arg;          // the command (exec) or the shell shortcut name (shell)
    std::string description;
};
struct BindActionInfo {
    const char* action;
    const char* label;  // untranslated
    bool needsArg;
};
const std::vector<BindActionInfo>& bindActions();
std::vector<UserBind> userBinds(const SettingsStore& config);
json userBindJson(const UserBind& bind);
// "" when the bind is usable, else why not (untranslated).
std::string checkUserBind(const UserBind& bind);
// "super+shift + e" -> "SUPER + SHIFT + E" (mods upper case, the key as typed).
std::string normalizeBindKeys(const std::string& keys);

// A monitor rule (config hyprland.monitors[]).
struct MonitorRule {
    std::string output;
    std::string mode;      // "1920x1080@143.98", "preferred"
    std::string position;  // "1920x0", "auto"
    double scale = 1;
    int transform = 0;
    bool disabled = false;
    std::string mirror;  // the output this one clones; empty = its own picture
};
std::vector<MonitorRule> monitorRules(const SettingsStore& config);
json monitorRuleJson(const MonitorRule& rule);

// `hyprctl -j monitors all`.
struct MonitorInfo {
    std::string name;
    std::string description;
    int width = 0;
    int height = 0;
    double refreshRate = 0;
    int x = 0;
    int y = 0;
    double scale = 1;
    int transform = 0;
    bool disabled = false;
    bool focused = false;
    std::string mirrorOf;  // the output it clones, by name; empty = none
    std::vector<std::string> modes;  // "1920x1080@143.98" (Hz dropped, duplicates removed)
    std::string currentMode() const;
};
std::vector<MonitorInfo> parseMonitorsJson(const std::string& text);

// Outputs that are on and show their own picture, yet apps were never told of
// (`visible` holds the wl_output names). Hyprland leaves an output like that
// after it started out as a mirror: nothing can draw on it, and everything else
// runs at the refresh rate of the outputs that remain.
std::vector<std::string> hiddenMonitors(const std::vector<MonitorInfo>& monitors, const std::vector<std::string>& visible);
// Off and on again, which brings the wl_output back. Empty for a bad name.
std::string monitorRepairCommand(const std::string& output);

// `hyprctl -j binds`: the keys as text and what the bind says it does.
struct BindInfo {
    std::string keys;  // "SUPER + SHIFT + E"
    std::string description;
    std::string dispatcher;
    std::string arg;
};
std::vector<BindInfo> parseBindList(const std::string& text);
std::string modmaskText(int modmask);

// Cursor themes: folders with a cursors/ subfolder in the icon dirs, sorted.
std::vector<std::string> cursorThemes(const std::vector<std::filesystem::path>& iconDirs);
std::vector<std::filesystem::path> defaultIconDirs(const std::filesystem::path& home,
                                                   const std::filesystem::path& dataHome);

// The kb_options value: `others` without grp: entries, then `layoutSwitch`.
std::string mergeKbOptions(const std::string& others, const std::string& layoutSwitch);

// xkb's layout and variant names (rules/base.lst).
struct XkbNames {
    std::map<std::string, std::string> layouts;   // "us" -> "English (US)"
    std::map<std::string, std::string> variants;  // "ru:phonetic" -> "Russian (phonetic)"
    bool empty() const { return layouts.empty(); }
};
XkbNames parseXkbNames(const std::string& baseLst);
// "" when every layout (and its variant, if any) exists, else what is wrong
// (untranslated, with the name in it).
std::string checkLayouts(const XkbNames& names, const std::string& layouts, const std::string& variants);
// The description of the i-th layout of a pair of lists ("Russian (phonetic)").
std::string layoutLabel(const XkbNames& names, const std::string& layouts, const std::string& variants, size_t index);
std::vector<std::string> splitList(const std::string& text);  // "us,ru" -> {"us", "ru"}; "" -> {}

// settings.lua for the config's "hyprland" values. With `names`, layouts
// xkb does not know are left out (Hyprland would otherwise fall back to "us"
// for every keyboard while a name is half typed).
std::string renderHyprSettings(const SettingsStore& config, const XkbNames* names = nullptr);
// The file's monitor lines, to tell whether a reload has to touch the outputs.
std::string monitorLines(const std::string& settingsLua);

// Small checks, exposed for tests.
bool validLayoutList(const std::string& text);   // "us,ru", ",phonetic"
bool validXkbOptions(const std::string& text);   // "grp:win_space_toggle,caps:escape"
bool validCursorTheme(const std::string& text);
bool validMonitorName(const std::string& text);
bool validMode(const std::string& text);
bool validPosition(const std::string& text);
std::string luaQuote(const std::string& text);

}  // namespace codenamemeep
