// AppSearch.guessIcon / iconExists and Quickshell.iconPath: desktop entries
// (byId, heuristicLookup, the Fuzzy.go searches), the rice's substitutions,
// the simple guesses, and a freedesktop icon theme lookup (the Qt theme from
// kdeglobals, its Inherits, hicolor, names cut at a dash, pixmaps).
#pragma once

#include <cairo.h>

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace codenamemeep {

class AppIconResolver {
public:
    // `dataDirs`: XDG_DATA_HOME then XDG_DATA_DIRS; `themeName`: the icon
    // theme (empty: read from kdeglobals, else hicolor).
    AppIconResolver(std::vector<std::filesystem::path> dataDirs, std::filesystem::path home,
                    std::string themeName = {});
    static AppIconResolver fromEnvironment(const std::filesystem::path& home, const std::filesystem::path& configHome);

    std::string guessIcon(const std::string& str);
    bool iconExists(const std::string& name);
    // Quickshell.iconPath(name, fallback): the file of the best match for
    // `size` px, or the fallback icon's file.
    std::optional<std::filesystem::path> iconPath(const std::string& name, int size);

    // VolumeMixerEntry's StyledImage source for a node.
    std::optional<std::filesystem::path> streamIcon(const std::string& iconName, const std::string& nodeName,
                                                    int size);

    // DesktopEntries.heuristicLookup(name)?.id: the desktop entry of a window
    // class (empty if none).
    std::string desktopId(const std::string& name) {
        const Entry* e = heuristicLookup(name);
        return e ? e->id : std::string();
    }

    const std::string& themeName() const { return theme_; }
    // The colours scheme-aware SVG icons take from kdeglobals, for loadIconSurface.
    const std::string& svgStyle() const { return svgStyle_; }

private:
    struct Entry {
        std::string id;
        std::string name;
        std::string icon;
        std::string startupClass;
        bool noDisplay = false;
    };
    struct ThemeDir {
        std::filesystem::path path;
        int size = 0;
        int scale = 1;
        int minSize = 0;
        int maxSize = 0;
        int threshold = 2;
        std::string type = "Threshold";
    };
    struct Theme {
        std::vector<std::filesystem::path> roots;
        std::vector<ThemeDir> dirs;
        std::vector<std::string> inherits;
    };

    void loadEntries();
    const Theme* loadTheme(const std::string& name);
    std::optional<std::filesystem::path> lookupThemed(const std::string& name, int size);
    std::optional<std::filesystem::path> lookup(const std::string& name, int size);
    const Entry* byId(const std::string& id);
    const Entry* heuristicLookup(const std::string& name);
    // guessIcon's searches in the desktop entries, by icon or by name.
    std::optional<std::string> fuzzyIcon(const std::string& str, bool byName);

    std::vector<std::filesystem::path> dataDirs_;
    std::filesystem::path home_;
    std::string theme_;
    std::string svgStyle_;
    bool entriesLoaded_ = false;
    std::vector<Entry> entries_;
    std::map<std::string, std::optional<Theme>> themes_;
    std::map<std::string, std::optional<std::filesystem::path>> lookups_;  // name@size, bounded by use
};

// Loads an icon file at `size` device pixels: PNG directly, SVG through a
// short-lived `rsvg-convert` into `cacheDir` (synchronous, once per icon
// and size). Returns nullptr when it cannot be decoded. Caller destroys.
// A minimal .desktop / index.theme / kdeglobals reader: group -> key -> value
// (no locale keys).
std::map<std::string, std::map<std::string, std::string>> readIni(const std::filesystem::path& file);

// DesktopEntries.byId(id).icon, from the entry's own file (nothing is indexed).
std::string desktopEntryIcon(const std::string& id, const std::filesystem::path& home);

cairo_surface_t* loadIconSurface(const std::filesystem::path& file, int size, const std::filesystem::path& cacheDir,
                                 const std::string& svgStyle = {});
// Quickshell's placeholder for an icon that is not there.
cairo_surface_t* missingIconSurface(int size);

}  // namespace codenamemeep
