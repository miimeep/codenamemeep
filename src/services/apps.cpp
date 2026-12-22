#include "services/apps.h"

#include <regex>

namespace codenamemeep {

namespace {

std::string quote(const std::string& s) {
    std::string out = "'";
    for (char c : s) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

}  // namespace

std::string appCommandScript(const std::string& command, const std::string& terminal) {
    static const std::regex kKcm(R"(^\s*(kcmshell[56])\s+(kcm_[A-Za-z0-9_]+)\b)");
    std::smatch m;
    if (!std::regex_search(command, m, kKcm)) return command;
    const std::string shell = m[1];
    const std::string module = m[2];
    std::string fallback;
    if (module == "kcm_networkmanagement") {
        fallback = "command -v nm-connection-editor >/dev/null && exec nm-connection-editor; "
                   "command -v nmtui >/dev/null && exec " + terminal + " nmtui; ";
    } else if (module == "kcm_bluetooth") {
        fallback = "command -v blueman-manager >/dev/null && exec blueman-manager; "
                   "command -v blueberry >/dev/null && exec blueberry; "
                   "command -v bluetoothctl >/dev/null && exec " + terminal + " bluetoothctl; ";
    } else if (module == "kcm_pulseaudio") {
        fallback = "command -v pavucontrol-qt >/dev/null && exec pavucontrol-qt; "
                   "command -v pavucontrol >/dev/null && exec pavucontrol; ";
    }
    // `kcmshell6 --list` names every installed module first on its line.
    return "if command -v " + shell + " >/dev/null && " + shell + " --list 2>/dev/null | grep -q '^" + module
         + "\\b'; then exec " + command + "; fi; " + fallback
         + "notify-send -a Settings " + quote("Not installed") + " "
         + quote(module + " (KDE System Settings) is not installed; set another command in Settings → Services → Apps.");
}

}  // namespace codenamemeep
