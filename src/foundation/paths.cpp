#include "foundation/paths.h"

#include <cstdlib>
#include <fstream>
#include <string>

namespace codenamemeep {

#ifndef CODENAMEME_SOURCE_ROOT
#define CODENAMEME_SOURCE_ROOT ""
#endif
#ifndef CODENAMEME_DATADIR
#define CODENAMEME_DATADIR ""
#endif

namespace fs = std::filesystem;

fs::path Paths::envOr(const char* name, const fs::path& fallback) {
    const char* value = std::getenv(name);
    return value && *value ? fs::path(value) : fallback;
}

Paths Paths::detect() {
    Paths p;
    p.home = envOr("HOME", fs::path("/tmp"));
    p.configHome = envOr("XDG_CONFIG_HOME", p.home / ".config");
    p.stateHome = envOr("XDG_STATE_HOME", p.home / ".local" / "state");
    p.cacheHome = envOr("XDG_CACHE_HOME", p.home / ".cache");
    p.runtimeDir = envOr("XDG_RUNTIME_DIR", fs::path("/tmp"));
    p.dataHome = envOr("XDG_DATA_HOME", p.home / ".local" / "share");
    return p;
}

fs::path Paths::configFile() const {
    return configHome / "illogical-impulse" / "config.json";
}

// Directories.state: Qt StandardPaths.StateLocation for the "quickshell"
// application, i.e. $XDG_STATE_HOME/quickshell.
fs::path Paths::stateDir() const {
    return stateHome / "quickshell";
}

// Persistent.qml: `${Directories.state}/states.json`
fs::path Paths::stateFile() const {
    return stateDir() / "states.json";
}

// Directories.generatedMaterialThemePath
fs::path Paths::generatedColorsFile() const {
    return stateDir() / "user" / "generated" / "colors.json";
}

fs::path Paths::videosDir() const {
    return envOr("XDG_VIDEOS_DIR", home / "Videos");
}

fs::path Paths::ipcSocket() const {
    return runtimeDir / "codenamemeep.sock";
}

// $XDG_CONFIG_HOME/user-dirs.dirs: XDG_PICTURES_DIR="$HOME/Pictures"
fs::path Paths::picturesDir() const {
    std::ifstream in(configHome / "user-dirs.dirs");
    std::string line;
    const std::string key = "XDG_PICTURES_DIR=";
    while (std::getline(in, line)) {
        if (line.rfind(key, 0) != 0) continue;
        std::string value = line.substr(key.size());
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
        if (value.rfind("$HOME", 0) == 0) value = home.string() + value.substr(5);
        if (!value.empty() && value.front() == '/') return fs::path(value);
    }
    return home / "Pictures";
}

fs::path Paths::coverArtDir() const {
    return cacheHome / "codenamemeep" / "media" / "coverart";
}

fs::path Paths::notificationsFile() const {
    return cacheHome / "quickshell" / "notifications" / "notifications.json";
}

fs::path Paths::notificationImagesDir() const {
    return cacheHome / "codenamemeep" / "notifications";
}

fs::path Paths::booruPreviewsDir() const {
    return cacheHome / "codenamemeep" / "media" / "boorus";
}

fs::path Paths::booruDownloadsDir() const {
    return picturesDir() / "homework";
}

fs::path Paths::booruDownloadsNsfwDir() const {
    return picturesDir() / "homework" / "🌶️";
}

fs::path Paths::dataDir() const {
    const fs::path installed(CODENAMEME_DATADIR);
    if (!installed.empty() && fs::is_directory(installed)) return installed;
    return fs::path(CODENAMEME_SOURCE_ROOT) / "data";
}

fs::path Paths::defaultsDir() const {
    return dataDir();
}

fs::path Paths::translationsDir() const {
    return dataDir() / "translations";
}

fs::path Paths::realesrganDir() const {
    const fs::path override = envOr("CODENAMEMEEP_REALESRGAN_DIR", {});
    if (!override.empty()) return override;
    const fs::path own = dataHome / "codenamemeep" / "realesrgan";
    std::error_code ec;
    if (fs::exists(own / "realesrgan-ncnn-vulkan", ec)) return own;
    const fs::path rice = configHome / "quickshell" / "ii" / "scripts" / "realesrgan";
    if (fs::exists(rice / "realesrgan-ncnn-vulkan", ec)) return rice;
    return own;
}

fs::path Paths::iconsDir() const {
    const fs::path installed = fs::path(CODENAMEME_DATADIR) / "icons";
    if (!std::string(CODENAMEME_DATADIR).empty() && fs::is_directory(installed)) return installed;
    return fs::path(CODENAMEME_SOURCE_ROOT) / "assets" / "icons";
}

// Directories.tempImages ("/tmp/quickshell/media/images" in the rice).
fs::path Paths::tempImagesDir() const {
    return fs::path("/tmp") / "codenamemeep" / "media" / "images";
}

// Directories.screenshotTemp ("/tmp/quickshell/media/screenshot").
fs::path Paths::screenshotTempDir() const {
    return fs::path("/tmp") / "codenamemeep" / "media" / "screenshot";
}

std::string selfExecutable() {
    static const std::string path = [] {
        std::error_code ec;
        const fs::path exe = fs::read_symlink("/proc/self/exe", ec);
        return ec ? std::string("codenamemeep") : exe.string();
    }();
    return path;
}

}  // namespace codenamemeep
