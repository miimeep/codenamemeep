// The pictures of one media card, made from a cover file by a helper process
// (as the wallpaper's): the thumbnail at its size on screen, the card's
// blurred backdrop, and the average colour. The daemon never holds the
// full-size picture; it gets about 70 KB back.
#pragma once

#include <cairo/cairo.h>
#include <poll.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "bar/process.h"
#include "foundation/color.h"

namespace codenamemeep {

// PlayerControl.qml's background, and the size its blur is kept at (it has no
// detail below that).
inline constexpr int kCardWidth = 420;
inline constexpr int kCardHeight = 140;
inline constexpr int kGlowScale = 4;
inline constexpr int kGlowWidth = kCardWidth / kGlowScale;
inline constexpr int kGlowHeight = kCardHeight / kGlowScale;
inline constexpr double kScrimAlpha = 0.7;  // transparentize(colLayer0, 0.3) over the cover

struct CoverArt {
    int thumbSize = 0;
    std::vector<uint8_t> thumb;  // thumbSize^2 premultiplied BGRA
    // The blur is linear, so the cover and the coloured scrim over it are
    // blurred apart: a new colour needs no new blur.
    std::vector<uint8_t> glow;   // premultiplied BGRA
    std::vector<uint8_t> scrim;  // coverage
    std::optional<Color> average;  // ColorQuantizer { depth: 0; rescaleSize: 1 }
};

// QtQuick's MultiEffect { blurEnabled: true; blurMax: 100; blur: 1 } on
// `pixels` (width x height, `channels` floats each, transparent around it),
// sampled at outW x outH points of the same area.
std::vector<float> multiEffectBlur(const std::vector<float>& pixels, int width, int height, int channels, int outW,
                                   int outH);

class CoverArtDecoder {
public:
    ~CoverArtDecoder() { closeMemory(); }
    bool start(const std::string& path, int thumbSize);
    bool running() const { return child_.running(); }
    void appendPollFds(std::vector<pollfd>& fds) const { child_.appendPollFds(fds); }
    // True once the helper has exited; result() is then valid.
    bool dispatch(const std::vector<pollfd>& fds, size_t& index);
    std::optional<CoverArt>& result() { return result_; }

private:
    void closeMemory();
    ChildProcess child_;
    int memory_ = -1;
    int thumbSize_ = 0;
    std::optional<CoverArt> result_;
};

// `codenamemeep --decode-cover MEMORY THUMB FILE`
inline constexpr const char* kDecodeCoverArg = "--decode-cover";
int decodeCoverMain(int argc, char** argv);

// file:// URL to a path; empty for anything else.
std::string localPathFromUrl(const std::string& url);

}  // namespace codenamemeep
