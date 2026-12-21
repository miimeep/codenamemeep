// SystemInfo.qml (the dot-changes arch and gentoo copies and the live ii/
// file are identical): the distro's name, id, icon, logo and URLs from
// /etc/os-release, the user name and the desktop session.
//
// The QML reads everything once, one millisecond after startup; so does
// the daemon (loadSystemInfo at startup, a few hundred bytes held).
//
// Parsing is quote-agnostic: a value may be bare, "double-quoted" or
// 'single-quoted' (Gentoo ships single quotes). The QML regexes require
// quotes on PRETTY_NAME, NAME and the URLs, so a bare value there fell back
// to "Unknown" / ""; here a bare value is read too.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace codenamemeep {

struct SystemInfo {
    std::string distroName = "Unknown";
    std::string distroId = "unknown";
    std::string distroIcon = "linux-symbolic";
    std::string username = "user";
    std::string homeUrl;
    std::string documentationUrl;
    std::string supportUrl;
    std::string bugReportUrl;
    std::string privacyPolicyUrl;
    std::string logo;  // LOGO, or distroIcon when absent: a file name in assets/icons
    std::string desktopEnvironment;
    std::string windowingSystem;
};

// The value of `key` in os-release text (first matching line), with its
// surrounding quotes removed and, inside double quotes, the shell escapes
// \" \\ \$ \` resolved. nullopt when the key is missing or empty.
std::optional<std::string> osReleaseField(std::string_view text, std::string_view key);

// /^ID=["']?([a-zA-Z_]+)["']?$/m, or "unknown".
std::string parseOsReleaseId(const std::string& osRelease);
// SystemInfo.distroIcon: the ID switch, and "nyarch-symbolic" when the text
// mentions nyarch anywhere.
std::string distroIconName(const std::string& osRelease);

// Every os-release derived field of SystemInfo.
SystemInfo parseSystemInfo(const std::string& osRelease);
// getDesktopEnvironment: `echo $XDG_CURRENT_DESKTOP,$WAYLAND_DISPLAY`.
void setSessionInfo(SystemInfo& info, const char* currentDesktop, const char* waylandDisplay);

// The whole service: /etc/os-release, the effective user's name (whoami)
// and the session from the environment.
SystemInfo loadSystemInfo(const std::string& osReleasePath = "/etc/os-release");

}  // namespace codenamemeep
