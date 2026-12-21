// QtQuick.Dialogs FileDialog { fileMode: OpenFiles; nameFilters: [...] } as
// a short-lived child: `kdialog` (the KDE dialog Qt shows with the kde
// platform theme), `zenity` as a fallback. Nothing stays resident between
// openings; `active()` is the QML `fileDialog.visible`.
#pragma once

#include <poll.h>

#include <optional>
#include <string>
#include <vector>

#include "bar/process.h"

namespace codenamemeep {

// "Label (*.a *.b)" -> kdialog's "*.a *.b|Label".
std::string kdialogFilter(const std::string& nameFilter);
// "Label (*.a *.b)" -> zenity's "Label | *.a *.b".
std::string zenityFilter(const std::string& nameFilter);
// Newline-separated dialog output -> non-empty lines.
std::vector<std::string> dialogOutputLines(const std::string& output);

class FileDialogProcess {
public:
    // FileDialog.open(): a no-op while the dialog is already open, or when
    // neither tool is installed. Starts in $HOME.
    void open(const std::string& nameFilter);
    bool active() const { return process_.running(); }

    void appendPollFds(std::vector<pollfd>& fds) const { process_.appendPollFds(fds); }
    // The selected paths when the dialog was accepted (onAccepted), or an
    // empty vector when it was cancelled. nullopt while it is still open or
    // when `index` is not its fd.
    std::optional<std::vector<std::string>> dispatch(const std::vector<pollfd>& fds, size_t& index);

    // Accepted paths for `output`/`exitCode` the way dispatch() reports them.
    static std::vector<std::string> accepted(const std::string& output, int exitCode);

private:
    ChildProcess process_;
};

}  // namespace codenamemeep
