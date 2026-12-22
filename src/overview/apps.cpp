#include "overview/apps.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <system_error>

namespace codenamemeep {
namespace {

namespace fs = std::filesystem;

constexpr size_t kMaxFileBytes = 256 * 1024;
constexpr size_t kMaxApps = 4096;

using Group = std::map<std::string, std::string>;

// The [Desktop Entry] and [Desktop Action *] groups, with localized keys.
std::map<std::string, Group> readDesktopFile(const fs::path& file) {
    std::map<std::string, Group> out;
    std::error_code ec;
    if (fs::file_size(file, ec) > kMaxFileBytes || ec) return out;
    std::ifstream in(file);
    std::string line;
    Group* group = nullptr;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') {
            const size_t end = line.find(']');
            const std::string name = end == std::string::npos ? std::string() : line.substr(1, end - 1);
            group = name == "Desktop Entry" || name.rfind("Desktop Action ", 0) == 0 ? &out[name] : nullptr;
            continue;
        }
        if (!group) continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string value = line.substr(eq + 1);
        while (!key.empty() && key.back() == ' ') key.pop_back();
        while (!value.empty() && value.front() == ' ') value.erase(0, 1);
        group->emplace(std::move(key), std::move(value));  // the first wins
    }
    return out;
}

// The spec's escapes in string values (\s \n \t \r \\).
std::string unescape(const std::string& v) {
    std::string out;
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i] == '\\' && i + 1 < v.size()) {
            const char c = v[++i];
            out += c == 's' ? ' ' : c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
        } else {
            out += v[i];
        }
    }
    return out;
}

std::string localized(const Group& g, const std::string& key, const std::string& locale) {
    if (!locale.empty()) {
        if (auto it = g.find(key + "[" + locale + "]"); it != g.end()) return unescape(it->second);
        const size_t us = locale.find('_');
        if (us != std::string::npos) {
            if (auto it = g.find(key + "[" + locale.substr(0, us) + "]"); it != g.end()) return unescape(it->second);
        }
    }
    auto it = g.find(key);
    return it == g.end() ? std::string() : unescape(it->second);
}

std::vector<std::string> splitList(const std::string& v) {
    std::vector<std::string> out;
    std::string cur;
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i] == '\\' && i + 1 < v.size() && v[i + 1] == ';') {
            cur += ';';
            ++i;
        } else if (v[i] == ';') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += v[i];
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

bool isTrue(const Group& g, const std::string& key) {
    auto it = g.find(key);
    return it != g.end() && it->second == "true";
}

void scan(const fs::path& root, const fs::path& dir, const std::string& locale, std::set<std::string>& seen,
          std::vector<DesktopApp>& out, int depth) {
    if (depth > 6) return;
    std::error_code ec;
    std::vector<fs::path> entries;
    for (const auto& e : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
        entries.push_back(e.path());
    }
    std::sort(entries.begin(), entries.end());
    for (const fs::path& p : entries) {
        if (out.size() >= kMaxApps) return;
        if (fs::is_directory(p, ec)) {
            scan(root, p, locale, seen, out, depth + 1);
            continue;
        }
        if (p.extension() != ".desktop") continue;
        std::string id = fs::relative(p, root, ec).string();
        if (ec) continue;
        id.resize(id.size() - 8);
        std::replace(id.begin(), id.end(), '/', '-');
        if (!seen.insert(id).second) continue;  // a higher-priority dir had it
        const auto groups = readDesktopFile(p);
        auto main = groups.find("Desktop Entry");
        if (main == groups.end()) continue;
        const Group& g = main->second;
        if (isTrue(g, "Hidden") || isTrue(g, "NoDisplay")) continue;
        DesktopApp app;
        app.id = id;
        app.name = localized(g, "Name", locale);
        app.genericName = localized(g, "GenericName", locale);
        app.comment = localized(g, "Comment", locale);
        app.icon = localized(g, "Icon", locale);
        if (auto it = g.find("Path"); it != g.end()) app.workingDirectory = unescape(it->second);
        if (auto it = g.find("Exec"); it != g.end()) app.command = parseDesktopExec(it->second);
        app.keywords = splitList(localized(g, "Keywords", locale));
        if (auto it = g.find("Categories"); it != g.end()) app.categories = splitList(it->second);
        app.runInTerminal = isTrue(g, "Terminal");
        if (auto it = g.find("Actions"); it != g.end()) {
            for (const std::string& actionId : splitList(it->second)) {
                auto ag = groups.find("Desktop Action " + actionId);
                if (ag == groups.end()) continue;
                DesktopAction action;
                action.id = actionId;
                action.name = localized(ag->second, "Name", locale);
                action.icon = localized(ag->second, "Icon", locale);
                if (auto e = ag->second.find("Exec"); e != ag->second.end()) action.command = parseDesktopExec(e->second);
                app.actions.push_back(std::move(action));
            }
        }
        out.push_back(std::move(app));
    }
}

}  // namespace

std::vector<std::string> parseDesktopExec(const std::string& exec) {
    std::vector<std::string> args;
    std::string cur;
    bool inString = false;
    bool escape = false;
    bool percent = false;
    bool have = false;  // an argument was started (an empty "" counts)
    for (char c : exec) {
        if (escape) {
            cur += c;
            escape = false;
        } else if (c == '\\') {
            escape = true;
        } else if (inString) {
            if (c == '"') inString = false;
            else cur += c;
        } else if (percent) {
            if (c == '%') cur += '%';
            percent = false;  // other field codes are dropped
        } else if (c == '%') {
            percent = true;
            have = true;
        } else if (c == '"') {
            inString = true;
            have = true;
        } else if (c == ' ' || c == '\t') {
            if (!cur.empty()) args.push_back(cur);
            cur.clear();
            have = false;
        } else {
            cur += c;
            have = true;
        }
    }
    if (!cur.empty()) args.push_back(cur);
    (void)have;
    return args;
}

std::vector<DesktopApp> loadDesktopApps(const std::vector<fs::path>& dataDirs, const std::string& locale) {
    std::vector<DesktopApp> out;
    std::set<std::string> seen;
    for (const fs::path& dir : dataDirs) {
        const fs::path apps = dir / "applications";
        std::error_code ec;
        if (!fs::is_directory(apps, ec)) continue;
        scan(apps, apps, locale, seen, out, 0);
    }
    return out;
}

std::vector<fs::path> xdgDataDirs(const fs::path& home) {
    std::vector<fs::path> dirs;
    const char* dataHome = std::getenv("XDG_DATA_HOME");
    dirs.push_back(dataHome && *dataHome ? fs::path(dataHome) : home / ".local/share");
    const char* dataDirs = std::getenv("XDG_DATA_DIRS");
    std::string list = dataDirs && *dataDirs ? dataDirs : "/usr/local/share:/usr/share";
    size_t start = 0;
    while (start <= list.size()) {
        const size_t end = list.find(':', start);
        const std::string d = list.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!d.empty() && std::find(dirs.begin(), dirs.end(), fs::path(d)) == dirs.end()) dirs.emplace_back(d);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return dirs;
}

std::string environmentLocale() {
    for (const char* var : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* v = std::getenv(var);
        if (!v || !*v) continue;
        std::string s = v;
        if (const size_t dot = s.find_first_of(".@"); dot != std::string::npos) s.resize(dot);
        if (s == "C" || s == "POSIX") return {};
        return s;
    }
    return {};
}

}  // namespace codenamemeep
