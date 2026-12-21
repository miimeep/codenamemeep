#include "foundation/store.h"

#include <charconv>
#include <fstream>
#include <system_error>
#include <vector>

namespace codenamemeep {

namespace fs = std::filesystem;

namespace {

std::string trim(const std::string& s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

std::vector<std::string> splitKey(std::string_view dotted) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= dotted.size()) {
        const size_t dot = dotted.find('.', start);
        parts.emplace_back(dotted.substr(start, dot == std::string_view::npos
                                                    ? std::string_view::npos
                                                    : dot - start));
        if (dot == std::string_view::npos) break;
        start = dot + 1;
    }
    return parts;
}

bool arrayIndex(const std::string& part, size_t& index) {
    long long parsed = 0;
    const auto [end, ec] = std::from_chars(part.data(), part.data() + part.size(), parsed);
    if (ec != std::errc() || end != part.data() + part.size() || parsed < 0) return false;
    index = static_cast<size_t>(parsed);
    return true;
}

json* descend(json* node, const std::string& part, bool create) {
    if (!node) return nullptr;
    if (node->is_array()) {
        size_t index = 0;
        if (!arrayIndex(part, index)) return nullptr;
        if (index >= node->size()) {
            if (!create) return nullptr;
            while (node->size() <= index) node->push_back(json());
        }
        return &(*node)[index];
    }
    if (node->is_null() && create) *node = json::object();
    if (!node->is_object()) return nullptr;
    const auto it = node->find(part);
    if (it != node->end()) return &*it;
    if (!create) return nullptr;
    return &(*node)[part];
}

const json* descend(const json* node, const std::string& part) {
    if (!node) return nullptr;
    if (node->is_array()) {
        size_t index = 0;
        if (!arrayIndex(part, index) || index >= node->size()) return nullptr;
        return &(*node)[index];
    }
    if (!node->is_object()) return nullptr;
    const auto it = node->find(part);
    return it == node->end() ? nullptr : &*it;
}

}  // namespace

void SettingsStore::mergeDefaults(json& target, const json& defaults) {
    if (!target.is_object() || !defaults.is_object()) return;
    for (auto it = defaults.begin(); it != defaults.end(); ++it) {
        const auto existing = target.find(it.key());
        if (existing == target.end()) {
            target[it.key()] = it.value();
        } else if (existing->is_object() && it.value().is_object()) {
            mergeDefaults(*existing, it.value());
        }
    }
}

json SettingsStore::coerce(const std::string& raw) {
    const std::string t = trim(raw);
    if (t == "true") return true;
    if (t == "false") return false;
    if (t.empty()) return 0;  // JS Number("") is 0, so QML would store 0.

    int integer = 0;
    const auto [end, ec] = std::from_chars(t.data(), t.data() + t.size(), integer);
    if (ec == std::errc() && end == t.data() + t.size()) return integer;

    double number = 0.0;
    const auto [endd,ecd] = std::from_chars(t.data(), t.data() + t.size(), number);
    if (ecd == std::errc() && endd == t.data() + t.size()) return number;

    if (t.front() == '{' || t.front() == '[' || t.front() == '"' || t == "null") {
        try {
            return json::parse(t);
        } catch (const json::exception&) {
            return raw;
        }
    }
    return raw;  // QML keeps the original string when JSON.parse is not safe.
}

bool SettingsStore::load(const fs::path& file, const fs::path& defaultsFile, int delayMs) {
    file_ = file;
    defaultsFile_ = defaultsFile;
    delayMs_ = delayMs;

    json defaults = json::object();
    std::ifstream defaultsIn(defaultsFile);
    if (defaultsIn) {
        try {
            defaultsIn >> defaults;
        } catch (const json::exception&) {
            defaults = json::object();
        }
    }

    json user = json::object();
    std::ifstream userIn(file);
    const bool fileMissing = !userIn;
    if (userIn) {
        try {
            userIn >> user;
        } catch (const json::exception&) {
            user = json::object();
        }
    }
    if (!user.is_object()) user = json::object();

    mergeDefaults(user, defaults);
    data_ = std::move(user);
    loaded_ = defaults.is_object() && !defaults.empty();
    dirty_ = fileMissing;
    if (dirty_) markDirty();
    return loaded_;
}

bool SettingsStore::reload() {
    if (file_.empty()) return false;
    return load(file_, defaultsFile_, delayMs_);
}

bool SettingsStore::reloadExternal() {
    const auto read = [](const fs::path& path) {
        std::ifstream in(path);
        return in ? json::parse(in, nullptr, false) : json(json::value_t::discarded);
    };
    json user = read(file_);
    if (!user.is_object()) return false;
    const json defaults = read(defaultsFile_);
    if (defaults.is_object()) mergeDefaults(user, defaults);
    if (user == data_) return false;  // our own write
    data_ = std::move(user);
    dirty_ = false;
    return true;
}

const json* SettingsStore::find(std::string_view dotted) const {
    const json* node = &data_;
    for (const auto& part : splitKey(dotted)) {
        node = descend(node, part);
        if (!node) return nullptr;
    }
    return node;
}

json* SettingsStore::find(std::string_view dotted) {
    const auto parts = splitKey(dotted);
    json* node = &data_;
    for (const auto& part : parts) {
        node = descend(node, part, true);
        if (!node) return nullptr;
    }
    return node;
}

std::string SettingsStore::getString(std::string_view key, std::string fallback) const {
    const json* value = find(key);
    return value && value->is_string() ? value->get<std::string>() : std::move(fallback);
}

bool SettingsStore::getBool(std::string_view key, bool fallback) const {
    const json* value = find(key);
    return value && value->is_boolean() ? value->get<bool>() : fallback;
}

int SettingsStore::getInt(std::string_view key, int fallback) const {
    const json* value = find(key);
    if (!value || !value->is_number()) return fallback;
    return value->get<int>();
}

double SettingsStore::getDouble(std::string_view key, double fallback) const {
    const json* value = find(key);
    if (!value || !value->is_number()) return fallback;
    return value->get<double>();
}

void SettingsStore::set(std::string_view key, const json& value) {
    if (json* slot = find(key)) *slot = value;
    markDirty();
}

void SettingsStore::setFromString(std::string_view key, const std::string& value) {
    set(key, coerce(value));
}

void SettingsStore::markDirty() {
    dirtyAt_ = Clock::now();
    dirty_ = true;
}

int SettingsStore::waitMs(Clock::time_point now) const {
    if (!dirty_) return -1;
    const auto target = dirtyAt_ + std::chrono::milliseconds(delayMs_);
    if (now >= target) return 0;
    return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(target - now).count());
}

bool SettingsStore::flushDue(Clock::time_point now) {
    if (!dirty_ || now < dirtyAt_ + std::chrono::milliseconds(delayMs_)) return false;
    return save();
}

bool SettingsStore::save() {
    if (file_.empty()) return false;
    std::error_code ec;
    fs::create_directories(file_.parent_path(), ec);
    const fs::path tmp = file_.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) return false;
        out << data_.dump(2) << '\n';
        if (!out) return false;
    }
    fs::rename(tmp, file_, ec);
    if (ec) return false;
    dirty_ = false;
    return true;
}

}  // namespace codenamemeep
