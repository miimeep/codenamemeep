// The form-built Settings pages: Quick (0), General (1), Bar (2),
// Background (3), Services (5) and Advanced (6). Interface (4) has its own
// file, Displays (7) and Keybinds (8) are in hyprpages; About (9) is not a form.
#pragma once

#include <memory>

#include "settings/form.h"

namespace codenamemeep {

std::unique_ptr<SettingsPage> makeFormPage(int index, const SettingsEnv& env, SettingsHost& host);

}  // namespace codenamemeep
