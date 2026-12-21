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
#include "overlay/fuzzysort.h"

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

// KIconColors::stylesheet() for the palette of kdeglobals; empty without one.
// Values are #rrggbb or r,g,b.
std::string schemeStyle(std::map<std::string, std::map<std::string, std::string>>& globals) {
    auto& window = globals["Colors:Window"];
    auto& selection = globals["Colors:Selection"];
    if (window["ForegroundNormal"].empty() || selection["BackgroundNormal"].empty()) return {};
    std::string css;
    const auto rule = [&css](const char* name, const std::string& value) {
        const bool plain = !value.empty() && value.find_first_not_of("#0123456789abcdefABCDEF,") == std::string::npos;
        if (plain) css += std::string(".ColorScheme-") + name + "{color:" + (value[0] == '#' ? value : "rgb(" + value + ")") + ";}";
    };
    rule("Text", window["ForegroundNormal"]);
    rule("Background", window["BackgroundNormal"]);
    rule("Highlight", selection["BackgroundNormal"]);
    rule("HighlightedText", selection["ForegroundNormal"]);
    rule("PositiveText", window["ForegroundPositive"]);
    rule("NeutralText", window["ForegroundNeutral"]);
    rule("NegativeText", window["ForegroundNegative"]);
    rule("ActiveText", window["ForegroundActive"]);
    rule("Accent", selection["BackgroundNormal"]);
    return css;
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
    auto globals = readIni(configHome / "kdeglobals");
    std::string theme = globals["Icons"]["Theme"];
    if (theme.empty()) theme = "breeze";
    AppIconResolver resolver(std::move(dirs), home, theme);
    resolver.svgStyle_ = schemeStyle(globals);
    return resolver;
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
            std::string id = p.lexically_relative(apps).replace_extension().string();
            std::replace(id.begin(), id.end(), '/', '-');
            if (std::find(seen.begin(), seen.end(), id) != seen.end()) continue;  // earlier dirs win
            seen.push_back(id);
            auto ini = readIni(p);
            auto& group = ini["Desktop Entry"];
            entries_.push_back({id, group["Name"], group["Icon"], group["StartupWMClass"], group["NoDisplay"] == "true"});
        }
    }
    // Equal fuzzy scores go to the first entry. The order of the QML's list is not
    // documented; descending ids gave its result in all but one tie (libreoffice).
    std::sort(entries_.begin(), entries_.end(), [](const Entry& x, const Entry& y) { return x.id > y.id; });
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
    for (const Entry& e : entries_) {
        if (e.startupClass == name) return &e;
    }
    const std::string l = lower(name);
    for (const Entry& e : entries_) {
        if (!e.startupClass.empty() && lower(e.startupClass) == l) return &e;
    }
    return nullptr;
}

std::optional<std::string> AppIconResolver::fuzzyIcon(const std::string& str, bool byName) {
    loadEntries();
    std::vector<std::string> targets;
    std::vector<const Entry*> shown;  // DesktopEntries.applications
    for (const Entry& e : entries_) {
        if (e.noDisplay) continue;
        targets.push_back((byName ? e.name : e.icon) + " ");
        shown.push_back(&e);
    }
    const int best = fuzzyBest(str, targets);
    if (best < 0 || !iconExists(shown[static_cast<size_t>(best)]->icon)) return std::nullopt;
    return shown[static_cast<size_t>(best)]->icon;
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

std::optional<fs::path> AppIconResolver::lookupThemed(const std::string& name, int size) {
    std::error_code ec;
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
    return result;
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

    // The theme and its parents; then, as Qt does, the name cut at its last dash.
    std::optional<fs::path> result = lookupThemed(name, size);
    for (size_t dash = name.rfind('-'); !result && dash != std::string::npos && dash > 0; dash = name.rfind('-', dash - 1)) {
        result = lookupThemed(name.substr(0, dash), size);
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
    if (auto icon = fuzzyIcon(str, false)) return *icon;
    if (auto icon = fuzzyIcon(str, true)) return *icon;
    if (const Entry* entry = heuristicLookup(str)) return entry->icon;
    return "application-x-executable";
}

std::optional<fs::path> AppIconResolver::streamIcon(const std::string& iconName, const std::string& nodeName, int size) {
    std::string icon = guessIcon(iconName);
    if (iconExists(icon)) return iconPath(icon, size);
    icon = guessIcon(nodeName);
    return iconPath(icon, size);
}

namespace {

// KIconLoader: the stylesheet of a scheme-aware SVG is replaced by the scheme's.
bool recolorSvg(const fs::path& file, const std::string& style, const fs::path& out) {
    std::ifstream in(file);
    std::string svg{std::istreambuf_iterator<char>(in), {}};
    const size_t id = svg.find("current-color-scheme");
    if (id == std::string::npos) return false;
    const size_t start = svg.find('>', id);
    const size_t end = start == std::string::npos ? start : svg.find("</style>", start);
    if (end == std::string::npos) return false;
    svg.replace(start + 1, end - start - 1, style);
    std::ofstream to(out, std::ios::trunc);
    to << svg;
    return static_cast<bool>(to.flush());
}

// Every colour scheme leaves its own set of small files behind.
void trimIconCache(const fs::path& dir) {
    constexpr size_t kMaxFiles = 512;
    std::error_code ec;
    std::vector<std::pair<fs::file_time_type, fs::path>> files;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (entry.path().extension() == ".png") files.emplace_back(entry.last_write_time(ec), entry.path());
    }
    if (files.size() <= kMaxFiles) return;
    std::sort(files.begin(), files.end());
    for (size_t i = 0; i < files.size() - kMaxFiles / 2; ++i) fs::remove(files[i].second, ec);
}

}  // namespace

cairo_surface_t* loadIconSurface(const fs::path& file, int size, const fs::path& cacheDir, const std::string& svgStyle) {
    std::error_code ec;
    fs::path png = file;
    if (file.extension() == ".svg" || file.extension() == ".svgz") {
        const std::string key = svgStyle.empty() ? file.string() : file.string() + "\n" + svgStyle;
        gchar* digest = g_compute_checksum_for_string(G_CHECKSUM_MD5, key.c_str(), -1);
        png = cacheDir / (std::string(digest) + "-" + std::to_string(size) + ".png");
        g_free(digest);
        if (!fs::exists(png, ec)) {
            fs::create_directories(cacheDir, ec);
            trimIconCache(cacheDir);
            const std::string s = std::to_string(size);
            const fs::path recolored = png.string() + ".svg";
            const bool styled = !svgStyle.empty() && file.extension() == ".svg" && recolorSvg(file, svgStyle, recolored);
            runCapture({"rsvg-convert", "-w", s, "-h", s, "-a", "-o", png.string(), styled ? recolored.string() : file.string()});
            fs::remove(recolored, ec);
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

cairo_surface_t* missingIconSurface(int size) {
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t* cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_source_rgb(cr, 0xd9 / 255.0, 0, 0xd8 / 255.0);
    const double half = size / 2.0;
    cairo_rectangle(cr, half, 0, half, half);
    cairo_rectangle(cr, 0, half, half, half);
    cairo_fill(cr);
    cairo_destroy(cr);
    return surface;
}

}  // namespace codenamemeep
