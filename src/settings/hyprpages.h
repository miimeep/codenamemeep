// codenamemeep's own Settings: the parts the rice's Settings app never had.
//   - Displays (page 7): resolution, refresh rate, scale, rotation and
//     position per monitor, applied together and kept only when confirmed.
//   - Keybinds (page 8): the layout-switch keys, adding and removing your own
//     binds, and every bind Hyprland has.
//   - General's keyboard layouts and variants, Interface's cursor theme and
//     size, and Quick's custom accent colour (one of the wallpaper's own,
//     picked from matugen's candidates).
// The Hyprland values go to the config's "hyprland" key; the daemon turns
// them into ~/.config/hypr/codenamemeep/settings.lua (foundation/hyprsettings).
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "settings/form.h"

namespace codenamemeep {

using SettingsTr = std::function<std::string(const char*)>;

std::unique_ptr<SettingsPage> makeDisplaysPage(const SettingsEnv& env, SettingsHost& host);
std::unique_ptr<SettingsPage> makeKeybindsPage(const SettingsEnv& env, SettingsHost& host);

// General -> Language: the keyboard layouts and variants.
FormItem keyboardLayoutItems(const SettingsEnv& env, const SettingsTr& tr);
// Interface: the cursor section.
// `host`: for the button that opens the themes folder.
FormItem cursorItems(const SettingsEnv& env, const SettingsTr& tr, const SettingsHost* host = nullptr);
// Quick -> Wallpaper & Colors: Auto/Custom accent and the wallpaper's colours.
FormItem accentItems(const SettingsEnv& env, SettingsHost& host, const SettingsTr& tr);

// The wallpaper matugen reads for the accent candidates (a video's thumbnail).
std::string accentSourceImage(const SettingsStore& config);
// matugen --show-source-colors output -> "#rrggbb" values (at most 5).
std::vector<std::string> parseSourceColors(const std::string& output);

}  // namespace codenamemeep
