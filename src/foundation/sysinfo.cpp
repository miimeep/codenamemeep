#include "foundation/sysinfo.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include <pwd.h>
#include <unistd.h>

namespace codenamemeep {

namespace {

std::string trim(std::string_view s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string_view::npos) return {};
    const size_t b = s.find_last_not_of(" \t\r\n");
    return std::string(s.substr(a, b - a + 1));
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// The raw text after "KEY=" on the first line starting with it.
std::optional<std::string_view> rawField(std::string_view text, std::string_view key) {
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.size() > key.size() && line.compare(0, key.size(), key) == 0 && line[key.size()] == '=') {
            return line.substr(key.size() + 1);
        }
        pos = end + 1;
    }
    return std::nullopt;
}

std::string unquote(std::string_view raw) {
    const std::string value = trim(raw);
    if (value.empty()) return {};
    const char quote = value.front();
    if (quote != '"' && quote != '\'') return value;
    std::string out;
    for (size_t i = 1; i < value.size(); ++i) {
        const char c = value[i];
        if (c == quote) return out;  // the closing quote; anything after it is ignored
        if (quote == '"' && c == '\\' && i + 1 < value.size()) {
            const char next = value[i + 1];
            if (next == '"' || next == '\\' || next == '$' || next == '`') {
                out += next;
                ++i;
                continue;
            }
        }
        out += c;
    }
    return out;  // unterminated: everything after the opening quote
}

std::string fieldOr(std::string_view text, std::string_view key, std::string fallback = {}) {
    std::optional<std::string> value = osReleaseField(text, key);
    return value ? *value : fallback;
}

}  // namespace

std::optional<std::string> osReleaseField(std::string_view text, std::string_view key) {
    const std::optional<std::string_view> raw = rawField(text, key);
    if (!raw) return std::nullopt;
    std::string value = unquote(*raw);
    if (value.empty()) return std::nullopt;
    return value;
}

std::string parseOsReleaseId(const std::string& osRelease) {
    // /^ID=["']?([a-zA-Z_]+)["']?$/m: the quotes are optional, the value is letters and underscores.
    const std::optional<std::string> id = osReleaseField(osRelease, "ID");
    if (!id) return "unknown";
    const bool valid = std::all_of(id->begin(), id->end(), [](char c) {
        return std::isalpha(static_cast<unsigned char>(c)) || c == '_';
    });
    return valid ? *id : "unknown";
}

std::string distroIconName(const std::string& osRelease) {
    if (lower(osRelease).find("nyarch") != std::string::npos) return "nyarch-symbolic";

    const std::string id = parseOsReleaseId(osRelease);
    if (id == "artix" || id == "arch") return "arch-symbolic";
    if (id == "endeavouros") return "endeavouros-symbolic";
    if (id == "cachyos") return "cachyos-symbolic";
    if (id == "nixos") return "nixos-symbolic";
    if (id == "fedora") return "fedora-symbolic";
    if (id == "linuxmint" || id == "ubuntu" || id == "zorin" || id == "popos") return "ubuntu-symbolic";
    if (id == "debian" || id == "raspbian" || id == "kali") return "debian-symbolic";
    if (id == "funtoo" || id == "gentoo") return "gentoo-symbolic";
    return "linux-symbolic";
}

SystemInfo parseSystemInfo(const std::string& osRelease) {
    SystemInfo info;
    // PRETTY_NAME, falling back to NAME without its first "Linux" (any case).
    if (std::optional<std::string> pretty = osReleaseField(osRelease, "PRETTY_NAME")) {
        info.distroName = *pretty;
    } else if (std::optional<std::string> name = osReleaseField(osRelease, "NAME")) {
        std::string stripped = *name;
        const std::string lowered = lower(stripped);
        if (const size_t at = lowered.find("linux"); at != std::string::npos) stripped.erase(at, 5);
        info.distroName = trim(stripped);
    }
    info.distroId = parseOsReleaseId(osRelease);
    info.homeUrl = fieldOr(osRelease, "HOME_URL");
    info.documentationUrl = fieldOr(osRelease, "DOCUMENTATION_URL");
    info.supportUrl = fieldOr(osRelease, "SUPPORT_URL");
    info.bugReportUrl = fieldOr(osRelease, "BUG_REPORT_URL");
    info.privacyPolicyUrl = fieldOr(osRelease, "PRIVACY_POLICY_URL");
    info.logo = fieldOr(osRelease, "LOGO");
    info.distroIcon = distroIconName(osRelease);
    if (trim(info.logo).empty()) info.logo = info.distroIcon;
    return info;
}

void setSessionInfo(SystemInfo& info, const char* currentDesktop, const char* waylandDisplay) {
    info.desktopEnvironment = trim(currentDesktop ? currentDesktop : "");
    // "Are there others? 🤔"
    info.windowingSystem = trim(waylandDisplay ? waylandDisplay : "").empty() ? "X11" : "Wayland";
}

SystemInfo loadSystemInfo(const std::string& osReleasePath) {
    std::ifstream in(osReleasePath);
    std::stringstream text;
    text << in.rdbuf();
    SystemInfo info = parseSystemInfo(text.str());
    // whoami: the effective user, without starting a process.
    if (const passwd* pw = getpwuid(geteuid()); pw && pw->pw_name && *pw->pw_name) info.username = pw->pw_name;
    setSessionInfo(info, std::getenv("XDG_CURRENT_DESKTOP"), std::getenv("WAYLAND_DISPLAY"));
    return info;
}

}  // namespace codenamemeep
