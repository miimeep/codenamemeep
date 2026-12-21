// Full-screen image decoding for the wallpaper: a file is scaled to cover a
// target (Qt PreserveAspectCrop, centred) row by row while it is decoded, so
// neither the full-size picture nor a second copy of the result is held.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace codenamemeep {

// Where a picture lies on the target, in target pixels. May extend past it
// (cropped) or leave a border (zoom < 1).
struct CoverPlacement {
    double x = 0;
    double y = 0;
    double w = 0;
    double h = 0;
};

// Background.qml: scale = max(W / w, H / h) * parallax.workspaceZoom, and the
// middle of the picture on the middle of the screen (parallax off).
CoverPlacement coverPlacement(int imageW, int imageH, int targetW, int targetH, double zoom);

// Resamples rows of premultiplied BGRA, top to bottom, onto a target: area
// average when shrinking, linear when growing, per axis. Holds only the few
// target rows a source row contributes to.
class CoverScaler {
public:
    // `out` holds targetH rows of `stride` bytes and must start out zeroed.
    CoverScaler(int srcW, int srcH, const CoverPlacement& place, uint8_t* out, int stride, int targetW, int targetH);
    void row(const uint8_t* bgra);
    int nextRow() const { return y_; }
    size_t pendingRows() const { return pending_.size(); }

private:
    struct Span {
        int first = 0;
        std::vector<float> weights;  // empty: outside the picture
    };
    struct Pending {
        int target;
        std::vector<float> sum;
    };
    static std::vector<Span> spans(int src, double offset, double size, int target);

    int srcW_;
    uint8_t* out_;
    int stride_;
    int targetW_;
    int targetH_;
    std::vector<Span> columns_;
    std::vector<Span> rows_;
    std::vector<float> line_;
    std::vector<Pending> pending_;
    int nextTarget_ = 0;
    int y_ = 0;
};

struct CoverResult {
    int imageW = 0;
    int imageH = 0;
    bool opaque = false;
};

// Decodes `path` onto `out` (zeroed, premultiplied BGRA). JPEG, PNG and WebP
// natively; anything else ImageMagick reads (AVIF, BMP, SVG) goes through
// `magick`. Blocking: the daemon runs it in a helper process.
bool decodeImageCover(const std::string& path, uint8_t* out, int stride, int targetW, int targetH, double zoom,
                      CoverResult& result);

}  // namespace codenamemeep
