#include "services/packages.h"

#include <cctype>
#include <sstream>

namespace codenamemeep {

namespace {

bool isName(const std::string& s) {
    if (s.empty() || s[0] == '-') return false;
    for (const unsigned char c : s) {
        if (!std::isalnum(c) && std::string("@._+-/").find(static_cast<char>(c)) == std::string::npos) return false;
    }
    return true;
}

}  // namespace

PackageSystem packageSystem(const std::string& osRelease, const std::function<bool(const std::string&)>& has) {
    std::string ids = " ";
    std::istringstream lines(osRelease);
    for (std::string line; std::getline(lines, line);) {
        if (!line.starts_with("ID=") && !line.starts_with("ID_LIKE=")) continue;
        for (const char c : line.substr(line.find('=') + 1)) {
            if (c != '"' && c != '\'') ids += c;
        }
        ids += ' ';
    }
    PackageSystem system;
    if (ids.find(" gentoo ") != std::string::npos) system.family = "gentoo";
    else if (ids.find(" arch ") != std::string::npos) system.family = "arch";
    if (system.family == "arch") {
        if (has("paru")) system.helper = "paru";
        else if (has("yay")) system.helper = "yay";
    }
    if (has("sudo")) system.sudo = "sudo";
    else if (has("doas")) system.sudo = "doas";
    return system;
}

std::vector<Package> parsePackages(const std::string& output) {
    std::vector<Package> out;
    std::istringstream lines(output);
    for (std::string line; std::getline(lines, line);) {
        const size_t first = line.find('\t');
        const size_t second = first == std::string::npos ? first : line.find('\t', first + 1);
        if (second == std::string::npos) continue;
        Package package{line.substr(0, first), line.substr(first + 1, second - first - 1), line.substr(second + 1) == "1"};
        if (isName(package.name) && isName(package.repo)) out.push_back(std::move(package));
    }
    return out;
}

std::vector<std::string> installCommand(const PackageSystem& system, const Package& package) {
    std::vector<std::string> argv;
    if (system.family == "gentoo") {
        if (!system.sudo.empty()) argv.push_back(system.sudo);
        argv.insert(argv.end(), {"emerge", "-av", package.name + "::" + package.repo});
    } else if (system.family == "arch") {
        // A helper asks for the password itself, and only it can build from the AUR.
        if (!system.helper.empty()) {
            argv = {system.helper, "-S", package.repo + "/" + package.name};
        } else if (package.repo != "aur") {
            if (!system.sudo.empty()) argv.push_back(system.sudo);
            argv.insert(argv.end(), {"pacman", "-S", package.repo + "/" + package.name});
        }
    }
    return argv;
}

std::vector<std::string> terminalCommand(const std::string& terminal, const std::vector<std::string>& command) {
    // bash runs the configured terminal line (it may have options); inside it,
    // a second bash gets the command as "$@".
    std::vector<std::string> argv{"bash", "-c", terminal + " -e bash -c \"$0\" bash \"$@\"",
                                  "\"$@\"; echo; read -r -n 1 -s -p 'Press any key to close'"};
    argv.insert(argv.end(), command.begin(), command.end());
    return argv;
}

}  // namespace codenamemeep
