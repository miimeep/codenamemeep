// DesktopEntries.applications as Quickshell builds it, for the launcher: the
// .desktop files under each XDG data dir's applications/ (the data home
// first; an id seen once is not read again), without Hidden ones, and
// without NoDisplay ones. Read when the launcher needs it, not kept.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace codenamemeep {

struct DesktopAction {
    std::string id;
    std::string name;
    std::string icon;
    std::vector<std::string> command;
};

struct DesktopApp {
    std::string id;  // the path under applications/, '/' as '-', no ".desktop"
    std::string name;
    std::string genericName;
    std::string comment;
    std::string icon;
    std::string workingDirectory;  // Path=
    std::vector<std::string> command;
    std::vector<std::string> keywords;
    std::vector<std::string> categories;
    bool runInTerminal = false;
    std::vector<DesktopAction> actions;
};

// DesktopEntry::parseExecString: quoting and escapes; field codes are
// dropped ("%%" stays a '%').
std::vector<std::string> parseDesktopExec(const std::string& exec);

// `locale`: "en_US" style (LC_ALL, LC_MESSAGES or LANG without the
// encoding); Name[en_US], Name[en], then Name.
std::vector<DesktopApp> loadDesktopApps(const std::vector<std::filesystem::path>& dataDirs, const std::string& locale);

// XDG_DATA_HOME then XDG_DATA_DIRS, and the locale from the environment.
std::vector<std::filesystem::path> xdgDataDirs(const std::filesystem::path& home);
std::string environmentLocale();

}  // namespace codenamemeep
