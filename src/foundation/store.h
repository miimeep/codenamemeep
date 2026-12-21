// Generic JSON-backed settings store shared by Config and Persistent.
// It reproduces the QML FileView + JsonAdapter behaviour: deep-merge defaults,
// dotted keys, setNestedValue's string-to-number/bool coercion, debounced writes.
#pragma once

#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace codenamemeep {

using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

class SettingsStore {
public:
    static constexpr int kDefaultDelayMs = 50;

    bool load(const std::filesystem::path& file,
              const std::filesystem::path& defaultsFile,
              int delayMs = kDefaultDelayMs);
    bool reload();
    // After another program changed the file (FileView.watchChanges): takes the
    // new values and returns true if they differ. A missing or unparsable file
    // leaves the current values alone, so they are never saved over with defaults.
    bool reloadExternal();

    bool loaded() const { return loaded_; }
    const json& root() const { return data_; }
    json& root() { return data_; }
    std::filesystem::path file() const { return file_; }
    int delayMs() const { return delayMs_; }

    const json* find(std::string_view dotted) const;
    json* find(std::string_view dotted);

    std::string getString(std::string_view key, std::string fallback = {}) const;
    bool getBool(std::string_view key, bool fallback = false) const;
    int getInt(std::string_view key, int fallback = 0) const;
    double getDouble(std::string_view key, double fallback = 0.0) const;

    // Mirrors Config.qml setNestedValue(): intermediate objects are created and
    // "true"/"false"/numeric strings are converted before being stored.
    void set(std::string_view key, const json& value);
    void setFromString(std::string_view key, const std::string& value);

    bool dirty() const { return dirty_; }
    void markDirty();
    int waitMs(Clock::time_point now) const;
    bool flushDue(Clock::time_point now);
    bool save();

private:
    static void mergeDefaults(json& target, const json& defaults);
    static json coerce(const std::string& raw);

    std::filesystem::path file_;
    std::filesystem::path defaultsFile_;
    json data_ = json::object();
    int delayMs_ = kDefaultDelayMs;
    bool loaded_ = false;
    bool dirty_ = false;
    Clock::time_point dirtyAt_{};
};

}  // namespace codenamemeep
