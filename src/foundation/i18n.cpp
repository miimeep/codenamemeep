#include "foundation/i18n.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>

namespace codenamemeep {

namespace {

std::string trim(const std::string& s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

json readCatalogue(const std::filesystem::path& file) {
    std::ifstream in(file);
    if (!in) return json::object();
    try {
        json data;
        in >> data;
        return data.is_object() ? data : json::object();
    } catch (const json::exception&) {
        return json::object();
    }
}

std::string systemLocale() {
    for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* value = std::getenv(name);
        if (!value || !*value) continue;
        std::string locale(value);
        const auto dot = locale.find('.');
        if (dot != std::string::npos) locale.resize(dot);
        if (!locale.empty() && locale != "C" && locale != "POSIX") return locale;
    }
    return "en_US";
}

}  // namespace

std::string languageFromConfig(const SettingsStore& config) {
    const std::string ui = config.getString("language.ui", "auto");
    return ui == "auto" ? systemLocale() : ui;
}

bool Translation::load(const std::filesystem::path& primaryDir,
                       const std::filesystem::path& generatedDir,
                       std::string languageCode) {
    languageCode_ = std::move(languageCode);
    translations_ = readCatalogue(primaryDir / (languageCode_ + ".json"));
    generated_ = readCatalogue(generatedDir / (languageCode_ + ".json"));
    return !translations_.empty() || !generated_.empty();
}

std::string Translation::tr(std::string_view text) const {
    if (text.empty()) return {};
    const std::string key(text);
    const auto primary = translations_.find(key);
    const auto generated = generated_.find(key);
    std::string value = key;
    if (primary != translations_.end() && primary->is_string()) {
        value = primary->get<std::string>();
    } else if (generated != generated_.end() && generated->is_string()) {
        value = generated->get<std::string>();
    }

    constexpr std::string_view suffix = "/*keep*/";
    if (value.size() >= suffix.size() &&
        value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0) {
        value = trim(value.substr(0, value.size() - suffix.size()));
    }
    return value;
}

}  // namespace codenamemeep
