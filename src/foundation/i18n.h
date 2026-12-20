// Translation.qml equivalent: language-ui selection, primary + generated JSON
// catalogues, key fallback and the "/*keep*/" suffix strip.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "foundation/store.h"

namespace codenamemeep {

class Translation {
public:
    bool load(const std::filesystem::path& primaryDir,
              const std::filesystem::path& generatedDir,
              std::string languageCode);
    std::string tr(std::string_view text) const;
    std::string languageCode() const { return languageCode_; }
    size_t size() const { return translations_.size(); }

private:
    json translations_ = json::object();
    json generated_ = json::object();
    std::string languageCode_;
};

std::string languageFromConfig(const SettingsStore& config);

}  // namespace codenamemeep
