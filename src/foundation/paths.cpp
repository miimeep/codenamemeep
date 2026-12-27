#include "foundation/paths.h"

#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <system_error>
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
    return configHome / "codenamemeep" / "config.json";
}

fs::path Paths::legacyConfigFile() const {
    return configHome / "illogical-impulse" / "config.json";
}

bool Paths::migrateLegacyConfig() const {
    std::error_code ec;
    const fs::path target = configFile();
    if (fs::exists(target, ec) || !fs::is_regular_file(legacyConfigFile(), ec)) return false;
    fs::create_directories(target.parent_path(), ec);
    return fs::copy_file(legacyConfigFile(), target, ec) && !ec;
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
    return userDir("PICTURES", "Pictures");
}

fs::path Paths::userDir(const std::string& name, const std::string& fallback) const {
    std::ifstream in(configHome / "user-dirs.dirs");
    std::string line;
    const std::string key = "XDG_" + name + "_DIR=";
    while (std::getline(in, line)) {
        if (line.rfind(key, 0) != 0) continue;
        std::string value = line.substr(key.size());
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
        if (value.rfind("$HOME", 0) == 0) value = home.string() + value.substr(5);
        if (!value.empty() && value.front() == '/') return fs::path(value);
    }
    return home / fallback;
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
    return dataHome / "codenamemeep" / "realesrgan";
}

Paths::RealEsrgan Paths::findRealEsrgan() const {
    std::error_code ec;
    const auto executable = [&](const fs::path& p) {
        return fs::is_regular_file(p, ec) && ::access(p.c_str(), X_OK) == 0;
    };
    const auto hasModels = [&](const fs::path& dir) {
        if (!fs::is_directory(dir, ec)) return false;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (entry.path().extension() == ".param") return true;
        }
        return false;
    };
    const fs::path binary = "realesrgan-ncnn-vulkan";
    for (const fs::path& dir : {realesrganDir(), configHome / "quickshell" / "ii" / "scripts" / "realesrgan"}) {
        if (executable(dir / binary) && hasModels(dir / "models")) return {dir / binary, dir / "models"};
    }
    const std::string path = envOr("PATH", "/usr/local/bin:/usr/bin");
    for (size_t start = 0; start <= path.size();) {
        const size_t end = std::min(path.find(':', start), path.size());
        const fs::path dir = path.substr(start, end - start);
        start = end + 1;
        if (dir.empty() || !executable(dir / binary)) continue;
        // Packages put the models beside the binary or in share/.
        const fs::path prefix = dir.parent_path();
        for (const fs::path& models : {dir / "models", prefix / "share" / "realesrgan-ncnn-vulkan" / "models",
                                       prefix / "share" / "realesrgan-ncnn-vulkan",
                                       prefix / "share" / "realesrgan" / "models"}) {
            if (hasModels(models)) return {dir / binary, models};
        }
    }
    return {};
}

fs::path Paths::iconsDir() const {
    const fs::path installed = fs::path(CODENAMEME_DATADIR) / "icons";
    if (!std::string(CODENAMEME_DATADIR).empty() && fs::is_directory(installed)) return installed;
    return fs::path(CODENAMEME_SOURCE_ROOT) / "assets" / "icons";
}

// Directories.tempImages ("/tmp/quickshell/media/images" in the rice). Both live in
// $XDG_RUNTIME_DIR: a fixed /tmp name is readable and pre-creatable by other users.
fs::path Paths::tempImagesDir() const {
    return runtimeDir / "codenamemeep" / "media" / "images";
}

// Directories.screenshotTemp ("/tmp/quickshell/media/screenshot").
fs::path Paths::screenshotTempDir() const {
    return runtimeDir / "codenamemeep" / "media" / "screenshot";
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
