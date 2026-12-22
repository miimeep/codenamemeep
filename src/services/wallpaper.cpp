#include "services/wallpaper.h"

#include <algorithm>
#include <cstdlib>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "bar/hyprland.h"

namespace codenamemeep {

bool wallpaperIsVideo(const std::string& path) {
    for (const char* extension : {".mp4", ".webm", ".mkv", ".avi", ".mov"}) {
        if (path.ends_with(extension)) return true;
    }
    return false;
}

WallpaperSource wallpaperSource(const SettingsStore& config, const std::string& fallback) {
    WallpaperSource source;
    source.path = config.getString("background.wallpaperPath");
    if (source.path.starts_with("file://")) source.path.erase(0, 7);
    if (wallpaperIsVideo(source.path)) {
        source.path.clear();
    } else if (!fallback.empty() && (source.path.empty() || access(source.path.c_str(), R_OK) != 0)) {
        source.path = fallback;
    }
    const double zoom = config.getDouble("background.parallax.workspaceZoom", 1);
    source.zoom = zoom > 0 ? std::min(zoom, 4.0) : 1;
    return source;
}

bool wallpaperHidden(const SettingsStore& config, const HyprlandSnapshot& hypr, const std::string& monitor) {
    if (!config.getBool("background.hideWhenFullscreen", true)) return false;
    for (const HyprMonitor& m : hypr.monitors) {
        if (m.name != monitor) continue;
        return std::any_of(hypr.windows.begin(), hypr.windows.end(), [&](const HyprWindow& w) {
            return w.fullscreen && w.workspace == m.activeWorkspace;
        });
    }
    return false;
}

bool WallpaperDecoder::start(const std::string& path, int width, int height, double zoom) {
    if (child_.running() || width <= 0 || height <= 0) return false;
    closeMemory();
    memory_ = memfd_create("codenamemeep-wallpaper", MFD_CLOEXEC);
    if (memory_ < 0) return false;
    if (ftruncate(memory_, static_cast<off_t>(width) * height * 4) != 0) {
        closeMemory();
        return false;
    }
    // The helper opens the memfd through /proc, so no descriptor has to
    // survive exec (where any other child could inherit it).
    const std::string memory = "/proc/" + std::to_string(getpid()) + "/fd/" + std::to_string(memory_);
    return child_.start({"/proc/self/exe", kDecodeWallpaperArg, memory, std::to_string(width), std::to_string(height),
                         std::to_string(zoom), path});
}

int WallpaperDecoder::takeMemory() {
    const int code = child_.exitCode();
    if (code != kExitTranslucent && code != kExitOpaque) closeMemory();
    const int fd = memory_;
    memory_ = -1;
    return fd;
}

void WallpaperDecoder::closeMemory() {
    if (memory_ >= 0) close(memory_);
    memory_ = -1;
}

int decodeWallpaperMain(int argc, char** argv) {
    if (argc != 7) return 2;
    const int width = std::atoi(argv[3]);
    const int height = std::atoi(argv[4]);
    const double zoom = std::atof(argv[5]);
    if (width <= 0 || height <= 0) return 2;
    const int fd = open(argv[2], O_RDWR | O_CLOEXEC);
    if (fd < 0) return 1;
    const size_t size = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    void* pixels = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (pixels == MAP_FAILED) return 1;
    CoverResult result;
    const bool ok = decodeImageCover(argv[6], static_cast<uint8_t*>(pixels), width * 4, width, height, zoom, result);
    munmap(pixels, size);
    if (!ok) return 1;
    return result.opaque ? WallpaperDecoder::kExitOpaque : WallpaperDecoder::kExitTranslucent;
}

}  // namespace codenamemeep
