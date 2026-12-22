#include "services/filedialog.h"

#include <cstdlib>
#include <sstream>

namespace codenamemeep {

namespace {

// "Label (*.a *.b)" -> {"Label", "*.a *.b"}.
std::pair<std::string, std::string> splitFilter(const std::string& nameFilter) {
    const size_t open = nameFilter.find('(');
    const size_t close = nameFilter.rfind(')');
    if (open == std::string::npos || close == std::string::npos || close < open) return {nameFilter, "*"};
    std::string label = nameFilter.substr(0, open);
    while (!label.empty() && label.back() == ' ') label.pop_back();
    return {label, nameFilter.substr(open + 1, close - open - 1)};
}

}  // namespace

std::string kdialogFilter(const std::string& nameFilter) {
    const auto [label, patterns] = splitFilter(nameFilter);
    return patterns + "|" + label;
}

std::string zenityFilter(const std::string& nameFilter) {
    const auto [label, patterns] = splitFilter(nameFilter);
    return label + " | " + patterns;
}

std::vector<std::string> dialogOutputLines(const std::string& output) {
    std::vector<std::string> out;
    std::istringstream in(output);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) out.push_back(line);
    }
    return out;
}

void FileDialogProcess::open(const std::string& nameFilter) {
    if (process_.running()) return;  // FileDialog.open() on an open dialog
    const char* home = std::getenv("HOME");
    const std::string start = home ? home : "/";
    if (commandExists("kdialog")) {
        // --title: the Hyprland rules float "Open File" windows (kdialog's own
        // title, "Open", matches nothing).
        process_.start({"kdialog", "--title", "Open File", "--getopenfilename", "--multiple", "--separate-output",
                        start, kdialogFilter(nameFilter)},
                       true);
    } else if (commandExists("zenity")) {
        process_.start({"zenity", "--file-selection", "--title=Open File", "--multiple", "--separator=\n",
                        "--file-filter=" + zenityFilter(nameFilter)},
                       true);
    }
}

std::vector<std::string> FileDialogProcess::accepted(const std::string& output, int exitCode) {
    // onAccepted only: a cancelled dialog (non-zero exit) selects nothing.
    if (exitCode != 0) return {};
    return dialogOutputLines(output);
}

std::optional<std::vector<std::string>> FileDialogProcess::dispatch(const std::vector<pollfd>& fds, size_t& index) {
    if (!process_.dispatch(fds, index)) return std::nullopt;
    const int code = process_.exitCode();
    return accepted(process_.takeOutput(), code);
}

}  // namespace codenamemeep
