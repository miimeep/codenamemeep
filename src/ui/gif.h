// Streaming GIF playback for AnimatedImage: frames are decoded one at a time
// from the file onto a single source-size canvas (the GIF disposal methods
// applied), so an animation of any length costs one ARGB canvas plus a
// line buffer, never a decoded frame list. At the end of the stream the
// file is reopened and playback loops.
#pragma once

#include <cairo/cairo.h>

#include <cstdint>
#include <string>
#include <vector>

struct GifFileType;

namespace codenamemeep {

// GIF frame delay as played: the 1/100 s value, with 0 and 1 (which
// would spin) raised to 100 ms the way browsers do.
int gifFrameDelayMs(int hundredths);

class GifStream {
public:
    // Largest canvas accepted (width x height), 4096 x 4096.
    static constexpr long long kMaxPixels = 4096LL * 4096LL;

    GifStream() = default;
    ~GifStream();
    GifStream(const GifStream&) = delete;
    GifStream& operator=(const GifStream&) = delete;

    // Opens `path` and decodes its first frame. False when the file is not
    // a readable GIF (or too large).
    bool open(const std::string& path);
    void close();
    bool isOpen() const { return canvas_ != nullptr; }

    int width() const { return width_; }
    int height() const { return height_; }
    // More than one frame was seen (after the first full pass) or is known
    // to follow the first one.
    bool animated() const { return animated_; }
    // The composed current frame (ARGB32, premultiplied).
    cairo_surface_t* canvas() const { return canvas_; }
    // How long the current frame stays up.
    int delayMs() const { return delayMs_; }

    // Composes the next frame (looping at the end). False on a decode error,
    // after which the stream is closed.
    bool advance();

private:
    bool openFile();
    // Reads records up to and including the next image; false at the end
    // of the stream or on error (`ended` tells which).
    bool readFrame(bool& ended);
    void disposePrevious();

    std::string path_;
    GifFileType* gif_ = nullptr;
    cairo_surface_t* canvas_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    bool animated_ = false;
    int frameIndex_ = 0;
    int delayMs_ = 100;

    // Pending graphics control for the next image.
    int nextDelay_ = 0;
    int nextDisposal_ = 0;
    int nextTransparent_ = -1;

    // The current frame's rect and disposal, applied before the next one.
    int disposal_ = 0;
    int frameX_ = 0;
    int frameY_ = 0;
    int frameW_ = 0;
    int frameH_ = 0;
    std::vector<uint32_t> saved_;  // DISPOSE_PREVIOUS backup of the frame rect
    std::vector<unsigned char> line_;
};

}  // namespace codenamemeep
