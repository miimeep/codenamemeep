// Config.options.apps.* commands as the shell runs them. The rice's defaults
// open KDE System Settings modules (`kcmshell6 kcm_networkmanagement`, ...),
// which exist only with Plasma's packages installed; without the module,
// kcmshell opens an error window ("could not find plugin"). This wraps such
// a command so a missing module falls back to a standalone tool.
#pragma once

#include <string>

namespace codenamemeep {

// A `bash -c` script: `command` when it is not a kcmshell call or its module
// is installed, else the module's fallback (nm-connection-editor or nmtui,
// blueman-manager or bluetoothctl, pavucontrol), else a notification.
// `terminal`: Config.options.apps.terminal, for the text-mode fallbacks.
std::string appCommandScript(const std::string& command, const std::string& terminal = "kitty -1");

}  // namespace codenamemeep
