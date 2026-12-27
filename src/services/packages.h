// The launcher's "install " search: which package manager this is, what
// scripts/packages.sh printed, and the command that installs a result.
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace codenamemeep {

struct PackageSystem {
    std::string family;  // "arch", "gentoo", or "" (not supported)
    std::string helper;  // Arch's AUR helper: "paru", "yay" or ""
    std::string sudo;    // "sudo", "doas" or ""
};

struct Package {
    std::string name;  // "firefox", or Gentoo's "www-client/firefox"
    std::string repo;  // "extra", "aur", "guru", ...
    bool installed = false;
};

// `osRelease` is /etc/os-release's text; `has` says whether a program exists.
PackageSystem packageSystem(const std::string& osRelease, const std::function<bool(const std::string&)>& has);
// The script's lines. Names that could not be a package's (or would read as an
// option) are dropped: the AUR's list comes from the network.
std::vector<Package> parsePackages(const std::string& output);
// argv that installs exactly that repository's package, asking first.
std::vector<std::string> installCommand(const PackageSystem& system, const Package& package);
// argv opening `terminal` (config apps.terminal) on `command`, kept open after
// it ends. The command's words are passed as arguments, never as shell text.
std::vector<std::string> terminalCommand(const std::string& terminal, const std::vector<std::string>& command);

}  // namespace codenamemeep
