// Background.qml's wallpaper: which picture the config asks for, and the
// helper process that decodes it into the shared buffer the compositor reads.
// The daemon never maps the pixels.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "bar/process.h"
#include "foundation/store.h"
#include "ui/cover.h"

namespace codenamemeep {

struct HyprlandSnapshot;

struct WallpaperSource {
    std::string path;  // empty: draw nothing
    double zoom = 1;   // background.parallax.workspaceZoom
    bool operator==(const WallpaperSource&) const = default;
};

// wallpaperIsVideo: .mp4 .webm .mkv .avi .mov (case-sensitive, as endsWith()).
bool wallpaperIsVideo(const std::string& path);

// The picture to show. A video gives none: the QML's image is transparent
// then, and mpvpaper (started by switchwall.sh) shows below.
// `fallback`: shown when no wallpaper is set or its file is gone (a fresh
// install without the rice); not for videos, which mpvpaper draws.
WallpaperSource wallpaperSource(const SettingsStore& config, const std::string& fallback = {});

// activeWorkspaceWithFullscreen on `monitor`, with hideWhenFullscreen set.
bool wallpaperHidden(const SettingsStore& config, const HyprlandSnapshot& hypr, const std::string& monitor);

// Decodes a picture into a new memfd of width x height ARGB8888 pixels, in a
// helper process, so that decoding neither blocks the loop nor grows the heap.
class WallpaperDecoder {
public:
    ~WallpaperDecoder() { closeMemory(); }
    bool start(const std::string& path, int width, int height, double zoom);
    bool running() const { return child_.running(); }
    void appendPollFds(std::vector<pollfd>& fds) const { child_.appendPollFds(fds); }
    // True once the helper has exited.
    bool dispatch(const std::vector<pollfd>& fds, size_t& index) { return child_.dispatch(fds, index); }

    // After the exit: the memfd (caller closes it), or -1 when the picture
    // could not be read.
    int takeMemory();
    bool opaque() const { return child_.exitCode() == kExitOpaque; }

    static constexpr int kExitTranslucent = 0;
    static constexpr int kExitOpaque = 10;

private:
    void closeMemory();
    ChildProcess child_;
    int memory_ = -1;
};

// `codenamemeep --decode-wallpaper MEMORY WIDTH HEIGHT ZOOM FILE`
inline constexpr const char* kDecodeWallpaperArg = "--decode-wallpaper";
int decodeWallpaperMain(int argc, char** argv);

}  // namespace codenamemeep
