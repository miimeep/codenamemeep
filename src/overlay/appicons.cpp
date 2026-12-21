#include "overlay/appicons.h"

#include <glib.h>

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <sstream>
#include <system_error>

#include "bar/process.h"

namespace codenamemeep {

namespace fs = std::filesystem;

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::vector<std::string> splitList(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::string item;
    std::istringstream in(s);
    while (std::getline(in, item, sep)) {
        item = trim(item);
        if (!item.empty()) out.push_back(item);
    }
    return out;
}

int toInt(const std::string& s, int fallback) {
    char* end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 10);
    return end == s.c_str() ? fallback : static_cast<int>(v);
}

// The Icon Theme Specification's DirectorySizeDistance.
int sizeDistance(const auto& d, int size) {
    const int s = d.size * d.scale;
    if (d.type == "Fixed") return std::abs(s - size);
    if (d.type == "Scalable") {
        if (size < d.minSize * d.scale) return d.minSize * d.scale - size;
        if (size > d.maxSize * d.scale) return size - d.maxSize * d.scale;
        return 0;
    }
    if (size < s - d.threshold) return s - d.threshold - size;
    if (size > s + d.threshold) return size - s - d.threshold;
    return 0;
}

}  // namespace

// A minimal .desktop / index.theme reader: group -> key -> value (no locale keys).
std::map<std::string, std::map<std::string, std::string>> readIni(const fs::path& file) {
    std::map<std::string, std::map<std::string, std::string>> out;
    std::ifstream in(file);
    std::string line;
    std::string group;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        if (line.front() == '[' && line.back() == ']') {
            group = line.substr(1, line.size() - 2);
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(line.substr(0, eq));
        if (key.find('[') != std::string::npos) continue;
        out[group][key] = trim(line.substr(eq + 1));
    }
    return out;
}

AppIconResolver::AppIconResolver(std::vector<fs::path> dataDirs, fs::path home, std::string themeName)
    : dataDirs_(std::move(dataDirs)), home_(std::move(home)), theme_(std::move(themeName)) {
    if (theme_.empty()) theme_ = "hicolor";
}

namespace {

// XDG_DATA_HOME, then XDG_DATA_DIRS.
std::vector<fs::path> environmentDataDirs(const fs::path& home) {
    std::vector<fs::path> dirs;
    const char* dataHome = std::getenv("XDG_DATA_HOME");
    dirs.push_back(dataHome && *dataHome ? fs::path(dataHome) : home / ".local" / "share");
    const char* dataDirs = std::getenv("XDG_DATA_DIRS");
    for (const std::string& d : splitList(dataDirs && *dataDirs ? dataDirs : "/usr/local/share:/usr/share", ':')) {
        if (std::find(dirs.begin(), dirs.end(), fs::path(d)) == dirs.end()) dirs.emplace_back(d);
    }
    return dirs;
}

}  // namespace

std::string desktopEntryIcon(const std::string& id, const fs::path& home) {
    if (id.empty() || id.find('/') != std::string::npos) return {};
    std::error_code ec;
    for (const fs::path& dir : environmentDataDirs(home)) {
        const fs::path file = dir / "applications" / (id + ".desktop");
        if (fs::exists(file, ec)) return readIni(file)["Desktop Entry"]["Icon"];
    }
    return {};
}

AppIconResolver AppIconResolver::fromEnvironment(const fs::path& home, const fs::path& configHome) {
    std::vector<fs::path> dirs = environmentDataDirs(home);
    // QT_QPA_PLATFORMTHEME=kde: the icon theme of kdeglobals.
    std::string theme = readIni(configHome / "kdeglobals")["Icons"]["Theme"];
    if (theme.empty()) theme = "breeze";
    return AppIconResolver(std::move(dirs), home, theme);
}

void AppIconResolver::loadEntries() {
    if (entriesLoaded_) return;
    entriesLoaded_ = true;
    std::vector<std::string> seen;
    for (const fs::path& dir : dataDirs_) {
        const fs::path apps = dir / "applications";
        std::error_code ec;
        if (!fs::is_directory(apps, ec)) continue;
        for (auto it = fs::recursive_directory_iterator(apps, ec); it != fs::recursive_directory_iterator();
             it.increment(ec)) {
            if (ec) break;
            const fs::path& p = it->path();
            if (p.extension() != ".desktop") continue;
            // The desktop file id: the relative path with '/' -> '-'.
            std::string id = fs::relative(p, apps, ec).replace_extension().string();
            std::replace(id.begin(), id.end(), '/', '-');
            if (std::find(seen.begin(), seen.end(), id) != seen.end()) continue;  // earlier dirs win
            seen.push_back(id);
            auto ini = readIni(p);
            auto& group = ini["Desktop Entry"];
            if (group["NoDisplay"] == "true" && group["Icon"].empty()) continue;
            entries_.push_back({id, group["Name"], group["Icon"], group["StartupWMClass"]});
        }
    }
}

const AppIconResolver::Entry* AppIconResolver::byId(const std::string& id) {
    loadEntries();
    for (const Entry& e : entries_) {
        if (e.id == id) return &e;
    }
    const std::string l = lower(id);
    for (const Entry& e : entries_) {
        if (lower(e.id) == l) return &e;
    }
    return nullptr;
}

const AppIconResolver::Entry* AppIconResolver::heuristicLookup(const std::string& name) {
    if (const Entry* e = byId(name)) return e;
    const std::string l = lower(name);
    for (const Entry& e : entries_) {
        if (!e.startupClass.empty() && lower(e.startupClass) == l) return &e;
    }
    for (const Entry& e : entries_) {
        if (lower(e.name) == l) return &e;
    }
    for (const Entry& e : entries_) {
        const std::string id = lower(e.id);
        const size_t dot = id.rfind('.');
        if (dot != std::string::npos && id.substr(dot + 1) == l) return &e;
    }
    return nullptr;
}

const AppIconResolver::Theme* AppIconResolver::loadTheme(const std::string& name) {
    auto found = themes_.find(name);
    if (found != themes_.end()) return found->second ? &*found->second : nullptr;
    Theme theme;
    std::vector<fs::path> bases{home_ / ".icons"};
    for (const fs::path& d : dataDirs_) bases.push_back(d / "icons");
    std::map<std::string, std::map<std::string, std::string>> index;
    for (const fs::path& base : bases) {
        std::error_code ec;
        const fs::path root = base / name;
        if (!fs::is_directory(root, ec)) continue;
        theme.roots.push_back(root);
        if (index.empty() && fs::exists(root / "index.theme", ec)) index = readIni(root / "index.theme");
    }
    if (theme.roots.empty() || index.empty()) {
        themes_[name] = std::nullopt;
        return nullptr;
    }
    auto& main = index["Icon Theme"];
    theme.inherits = splitList(main["Inherits"], ',');
    std::vector<std::string> dirs = splitList(main["Directories"], ',');
    for (const std::string& d : splitList(main["ScaledDirectories"], ',')) dirs.push_back(d);
    for (const std::string& d : dirs) {
        auto& g = index[d];
        ThemeDir td;
        td.path = d;
        td.size = toInt(g["Size"], 0);
        td.scale = toInt(g["Scale"], 1);
        td.type = g["Type"].empty() ? "Threshold" : g["Type"];
        td.minSize = toInt(g["MinSize"], td.size);
        td.maxSize = toInt(g["MaxSize"], td.size);
        td.threshold = toInt(g["Threshold"], 2);
        if (td.size > 0) theme.dirs.push_back(td);
    }
    themes_[name] = std::move(theme);
    return &*themes_[name];
}

std::optional<fs::path> AppIconResolver::lookup(const std::string& name, int size) {
    if (name.empty()) return std::nullopt;
    std::error_code ec;
    if (name[0] == '/') {
        if (fs::exists(name, ec)) return fs::path(name);
        return std::nullopt;
    }
    const std::string key = name + "@" + std::to_string(size);
    auto cached = lookups_.find(key);
    if (cached != lookups_.end()) return cached->second;

    std::optional<fs::path> result;
    std::vector<std::string> queue{theme_};
    std::vector<std::string> visited;
    for (size_t qi = 0; qi < queue.size() && !result; ++qi) {
        const std::string themeName = queue[qi];
        if (std::find(visited.begin(), visited.end(), themeName) != visited.end()) continue;
        visited.push_back(themeName);
        const Theme* theme = loadTheme(themeName);
        if (!theme) continue;
        int best = INT_MAX;
        for (const ThemeDir& d : theme->dirs) {
            for (const fs::path& root : theme->roots) {
                for (const char* ext : {".png", ".svg"}) {
                    const fs::path file = root / d.path / (name + ext);
                    if (!fs::exists(file, ec)) continue;
                    const int distance = sizeDistance(d, size);
                    if (distance < best) {
                        best = distance;
                        result = file;
                    }
                }
            }
        }
        for (const std::string& parent : theme->inherits) queue.push_back(parent);
        if (qi + 1 == queue.size() && themeName != "hicolor") queue.push_back("hicolor");
    }
    if (!result) {
        // LookupFallbackIcon: the icon base directories themselves ($HOME/.icons,
        // $XDG_DATA_DIRS/icons), as Qt's icon loader does; then pixmaps.
        std::vector<fs::path> bases = {home_ / ".icons"};
        for (const fs::path& d : dataDirs_) bases.push_back(d / "icons");
        for (const fs::path& base : bases) {
            for (const char* ext : {".png", ".svg"}) {
                const fs::path file = base / (name + ext);
                if (fs::is_regular_file(file, ec)) {
                    result = file;
                    break;
                }
            }
            if (result) break;
        }
    }
    if (!result) {
        for (const fs::path& d : dataDirs_) {
            for (const char* ext : {".png", ".svg", ".xpm"}) {
                const fs::path file = d / "pixmaps" / (name + ext);
                if (std::string(ext) != ".xpm" && fs::exists(file, ec)) {
                    result = file;
                    break;
                }
            }
            if (result) break;
        }
    }
    if (lookups_.size() > 256) lookups_.clear();
    lookups_[key] = result;
    return result;
}

bool AppIconResolver::iconExists(const std::string& name) {
    if (name.empty()) return false;
    return lookup(name, 48).has_value() && name.find("image-missing") == std::string::npos;
}

std::optional<fs::path> AppIconResolver::iconPath(const std::string& name, int size) {
    if (auto p = lookup(name, size)) return p;
    return lookup("image-missing", size);
}

std::string AppIconResolver::guessIcon(const std::string& str) {
    if (str.empty()) return "image-missing";
    if (const Entry* entry = byId(str)) return entry->icon;
    static const std::map<std::string, std::string> kSubstitutions = {
        {"code-url-handler", "visual-studio-code"}, {"Code", "visual-studio-code"},
        {"gnome-tweaks", "org.gnome.tweaks"},       {"pavucontrol-qt", "pavucontrol"},
        {"wps", "wps-office2019-kprometheus"},      {"wpsoffice", "wps-office2019-kprometheus"},
        {"footclient", "foot"},
    };
    if (auto it = kSubstitutions.find(str); it != kSubstitutions.end()) return it->second;
    if (auto it = kSubstitutions.find(lower(str)); it != kSubstitutions.end()) return it->second;
    // Regex substitutions (String.replace: first match only).
    static const std::vector<std::pair<std::regex, std::string>> kRegex = {
        {std::regex("^steam_app_(\\d+)$"), "steam_icon_$1"},
        {std::regex("Minecraft.*"), "minecraft"},
        {std::regex(".*polkit.*"), "system-lock-screen"},
        {std::regex("gcr.prompter"), "system-lock-screen"},
    };
    for (const auto& [re, replace] : kRegex) {
        const std::string replaced = std::regex_replace(str, re, replace, std::regex_constants::format_first_only);
        if (replaced != str) return replaced;
    }
    if (iconExists(str)) return str;
    const std::string lowercased = lower(str);
    if (iconExists(lowercased)) return lowercased;
    const size_t dot = str.rfind('.');
    const std::string reverseDomain = dot == std::string::npos ? str : str.substr(dot + 1);
    if (iconExists(reverseDomain)) return reverseDomain;
    if (iconExists(lower(reverseDomain))) return lower(reverseDomain);
    std::string kebab = std::regex_replace(lowercased, std::regex("\\s+"), "-");
    if (iconExists(kebab)) return kebab;
    std::string underscore = lowercased;
    std::replace(underscore.begin(), underscore.end(), '_', '-');
    if (iconExists(underscore)) return underscore;
    if (const Entry* entry = heuristicLookup(str)) return entry->icon;
    return "application-x-executable";
}

std::optional<fs::path> AppIconResolver::streamIcon(const std::string& iconName, const std::string& nodeName, int size) {
    std::string icon = guessIcon(iconName);
    if (iconExists(icon)) return iconPath(icon, size);
    icon = guessIcon(nodeName);
    return iconPath(icon, size);
}

cairo_surface_t* loadIconSurface(const fs::path& file, int size, const fs::path& cacheDir) {
    std::error_code ec;
    fs::path png = file;
    if (file.extension() == ".svg" || file.extension() == ".svgz") {
        gchar* digest = g_compute_checksum_for_string(G_CHECKSUM_MD5, file.c_str(), -1);
        png = cacheDir / (std::string(digest) + "-" + std::to_string(size) + ".png");
        g_free(digest);
        if (!fs::exists(png, ec)) {
            fs::create_directories(cacheDir, ec);
            const std::string s = std::to_string(size);
            runCapture({"rsvg-convert", "-w", s, "-h", s, "-a", "-o", png.string(), file.string()});
        }
    }
    if (!fs::exists(png, ec)) return nullptr;
    cairo_surface_t* surface = cairo_image_surface_create_from_png(png.c_str());
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return nullptr;
    }
    return surface;
}

}  // namespace codenamemeep
