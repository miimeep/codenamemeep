// XDG path helpers. Paths mirror modules/common/Directories.qml from the rice:
// config  -> $XDG_CONFIG_HOME/codenamemeep/config.json (copied once from the
//            rice's illogical-impulse/config.json, which is left alone)
// state   -> $XDG_STATE_HOME/user/states.json
// colors  -> $XDG_STATE_HOME/user/generated/colors.json
#pragma once

#include <filesystem>
#include <string>

namespace codenamemeep {

class Paths {
public:
    std::filesystem::path home;
    std::filesystem::path configHome;
    std::filesystem::path stateHome;
    std::filesystem::path cacheHome;
    std::filesystem::path runtimeDir;
    std::filesystem::path dataHome;  // $XDG_DATA_HOME

    static Paths detect();

    std::filesystem::path configFile() const;
    std::filesystem::path legacyConfigFile() const;
    // Copies the rice's config.json to configFile() when only the old one exists.
    bool migrateLegacyConfig() const;
    std::filesystem::path stateDir() const;  // Directories.state
    std::filesystem::path stateFile() const;
    std::filesystem::path generatedColorsFile() const;
    std::filesystem::path videosDir() const;
    std::filesystem::path ipcSocket() const;
    // xdg-user-dirs PICTURES (Directories.pictures).
    std::filesystem::path picturesDir() const;
    // The same for another of user-dirs.dirs' keys; `fallback` is under home.
    std::filesystem::path userDir(const std::string& key, const std::string& fallback) const;
    // Directories.booruPreviews/booruDownloads/booruDownloadsNsfw. Previews
    // use this daemon's own cache dir so a running Quickshell (which wipes its
    // copy on start) never races it.
    std::filesystem::path booruPreviewsDir() const;
    std::filesystem::path booruDownloadsDir() const;
    std::filesystem::path booruDownloadsNsfwDir() const;
    // Directories.coverArt, namespaced for the same reason.
    std::filesystem::path coverArtDir() const;
    // Directories.notificationsPath: the QML's own file, so the history goes on.
    std::filesystem::path notificationsFile() const;
    // Pictures that senders put on the bus.
    std::filesystem::path notificationImagesDir() const;
    // Directories.tempImages, namespaced like the other caches.
    std::filesystem::path tempImagesDir() const;
    // Directories.screenshotTemp, namespaced the same way.
    std::filesystem::path screenshotTempDir() const;

    // Bundled data (config/state defaults and translations).
    std::filesystem::path dataDir() const;
    std::filesystem::path defaultsDir() const;
    std::filesystem::path translationsDir() const;
    std::filesystem::path iconsDir() const;  // assets/icons (CustomIcon's iconFolder)
    // Real-ESRGAN-ncnn-vulkan (binary and models): $CODENAMEMEEP_REALESRGAN_DIR,
    // else $XDG_DATA_HOME/codenamemeep/realesrgan (where install.sh puts it,
    // downloading it or copying the rice's scripts/realesrgan).
    std::filesystem::path realesrganDir() const;
    // The first Real-ESRGAN that has both a binary and a models folder:
    // CODENAMEMEEP_REALESRGAN_DIR, realesrganDir() (install.sh), the ii
    // rice's scripts/realesrgan, then a packaged realesrgan-ncnn-vulkan on
    // PATH with its models under /usr/share (the AUR package's layout).
    // Empty paths when none is complete.
    struct RealEsrgan {
        std::filesystem::path binary;
        std::filesystem::path models;
    };
    RealEsrgan findRealEsrgan() const;

private:
    static std::filesystem::path envOr(const char* name, const std::filesystem::path& fallback);
};

// This program's own path (/proc/self/exe), for commands that call back
// into it (`codenamemeep region screenshot` instead of `qs ipc call ...`).
std::string selfExecutable();

}  // namespace codenamemeep
