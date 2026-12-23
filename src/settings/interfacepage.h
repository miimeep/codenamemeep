// The Settings window's Interface page (modules/settings/InterfaceConfig.qml).
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "settings/form.h"

namespace codenamemeep {

// `env`: adds codenamemeep's cursor section at the top.
std::vector<FormItem> interfaceItems(const std::function<std::string(const char*)>& tr, const SettingsEnv* env = nullptr,
                                     const SettingsHost* host = nullptr);
std::unique_ptr<SettingsPage> makeInterfacePage(const SettingsEnv& env, SettingsHost& host);

}  // namespace codenamemeep
