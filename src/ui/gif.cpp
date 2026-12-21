#include "ui/gif.h"

#include <gif_lib.h>

#include <algorithm>
#include <cstring>

namespace codenamemeep {

int gifFrameDelayMs(int hundredths) {
    return hundredths <= 1 ? 100 : hundredths * 10;
}

GifStream::~GifStream() {
    close();
}

void GifStream::close() {
    if (gif_) {
        int error = 0;
        DGifCloseFile(gif_, &error);
        gif_ = nullptr;
    }
    if (canvas_) cairo_surface_destroy(canvas_);
    canvas_ = nullptr;
    width_ = height_ = 0;
    animated_ = false;
    frameIndex_ = 0;
    std::vector<uint32_t>().swap(saved_);
    std::vector<unsigned char>().swap(line_);
}

bool GifStream::openFile() {
    if (gif_) {
        int error = 0;
        DGifCloseFile(gif_, &error);
        gif_ = nullptr;
    }
    int error = 0;
    gif_ = DGifOpenFileName(path_.c_str(), &error);
    if (!gif_) return false;
    nextDelay_ = 0;
    nextDisposal_ = 0;
    nextTransparent_ = -1;
    disposal_ = 0;
    frameW_ = frameH_ = 0;
    return true;
}

bool GifStream::open(const std::string& path) {
    close();
    path_ = path;
    if (!openFile()) return false;
    const long long pixels = static_cast<long long>(gif_->SWidth) * gif_->SHeight;
    if (gif_->SWidth <= 0 || gif_->SHeight <= 0 || pixels > kMaxPixels) {
        close();
        return false;
    }
    width_ = gif_->SWidth;
    height_ = gif_->SHeight;
    canvas_ = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width_, height_);
    if (cairo_surface_status(canvas_) != CAIRO_STATUS_SUCCESS) {
        close();
        return false;
    }
    bool ended = false;
    if (!readFrame(ended)) {
        close();
        return false;
    }
    frameIndex_ = 1;
    // Assumed animated until the first advance() finds the end of the
    // stream right after the first image.
    animated_ = true;
    return true;
}

void GifStream::disposePrevious() {
    if (frameW_ <= 0 || frameH_ <= 0) return;
    cairo_surface_flush(canvas_);
    unsigned char* data = cairo_image_surface_get_data(canvas_);
    const int stride = cairo_image_surface_get_stride(canvas_);
    if (disposal_ == DISPOSE_BACKGROUND) {
        for (int y = frameY_; y < frameY_ + frameH_; ++y) {
            std::memset(data + static_cast<size_t>(y) * stride + static_cast<size_t>(frameX_) * 4, 0,
                        static_cast<size_t>(frameW_) * 4);
        }
    } else if (disposal_ == DISPOSE_PREVIOUS && saved_.size() == static_cast<size_t>(frameW_) * frameH_) {
        for (int y = 0; y < frameH_; ++y) {
            std::memcpy(data + static_cast<size_t>(frameY_ + y) * stride + static_cast<size_t>(frameX_) * 4,
                        saved_.data() + static_cast<size_t>(y) * frameW_, static_cast<size_t>(frameW_) * 4);
        }
    }
    cairo_surface_mark_dirty(canvas_);
}

bool GifStream::readFrame(bool& ended) {
    ended = false;
    if (!gif_) return false;
    GifRecordType type = UNDEFINED_RECORD_TYPE;
    while (true) {
        if (DGifGetRecordType(gif_, &type) == GIF_ERROR) return false;
        if (type == TERMINATE_RECORD_TYPE) {
            ended = true;
            return false;
        }
        if (type == EXTENSION_RECORD_TYPE) {
            int code = 0;
            GifByteType* ext = nullptr;
            if (DGifGetExtension(gif_, &code, &ext) == GIF_ERROR) return false;
            if (code == GRAPHICS_EXT_FUNC_CODE && ext && ext[0] >= 4) {
                GraphicsControlBlock gcb;
                if (DGifExtensionToGCB(ext[0], ext + 1, &gcb) == GIF_OK) {
                    nextDelay_ = gcb.DelayTime;
                    nextDisposal_ = gcb.DisposalMode;
                    nextTransparent_ = gcb.TransparentColor;
                }
            }
            while (ext) {
                if (DGifGetExtensionNext(gif_, &ext) == GIF_ERROR) return false;
            }
            continue;
        }
        if (type != IMAGE_DESC_RECORD_TYPE) continue;
        if (DGifGetImageDesc(gif_) == GIF_ERROR) return false;
        const GifImageDesc& desc = gif_->Image;
        const ColorMapObject* map = desc.ColorMap ? desc.ColorMap : gif_->SColorMap;
        const int w = desc.Width;
        const int h = desc.Height;
        if (w <= 0 || h <= 0 || static_cast<long long>(w) * h > kMaxPixels) return false;

        disposePrevious();
        // This frame's visible rect on the canvas.
        const int x0 = std::clamp(desc.Left, 0, width_);
        const int y0 = std::clamp(desc.Top, 0, height_);
        const int x1 = std::clamp(desc.Left + w, 0, width_);
        const int y1 = std::clamp(desc.Top + h, 0, height_);
        frameX_ = x0;
        frameY_ = y0;
        frameW_ = x1 - x0;
        frameH_ = y1 - y0;
        disposal_ = nextDisposal_;
        cairo_surface_flush(canvas_);
        unsigned char* data = cairo_image_surface_get_data(canvas_);
        const int stride = cairo_image_surface_get_stride(canvas_);
        if (disposal_ == DISPOSE_PREVIOUS && frameW_ > 0 && frameH_ > 0) {
            saved_.resize(static_cast<size_t>(frameW_) * frameH_);
            for (int y = 0; y < frameH_; ++y) {
                std::memcpy(saved_.data() + static_cast<size_t>(y) * frameW_,
                            data + static_cast<size_t>(frameY_ + y) * stride + static_cast<size_t>(frameX_) * 4,
                            static_cast<size_t>(frameW_) * 4);
            }
        } else {
            std::vector<uint32_t>().swap(saved_);
        }

        line_.resize(static_cast<size_t>(w));
        static const int kOffsets[] = {0, 4, 2, 1};
        static const int kSteps[] = {8, 8, 4, 2};
        const int passes = desc.Interlace ? 4 : 1;
        for (int pass = 0; pass < passes; ++pass) {
            const int start = desc.Interlace ? kOffsets[pass] : 0;
            const int step = desc.Interlace ? kSteps[pass] : 1;
            for (int row = start; row < h; row += step) {
                if (DGifGetLine(gif_, line_.data(), w) == GIF_ERROR) return false;
                const int cy = desc.Top + row;
                if (cy < y0 || cy >= y1 || !map) continue;
                auto* out = reinterpret_cast<uint32_t*>(data + static_cast<size_t>(cy) * stride);
                for (int col = 0; col < w; ++col) {
                    const int cx = desc.Left + col;
                    if (cx < x0 || cx >= x1) continue;
                    const int index = line_[static_cast<size_t>(col)];
                    if (index == nextTransparent_ || index >= map->ColorCount) continue;
                    const GifColorType& c = map->Colors[index];
                    out[cx] = 0xFF000000u | (static_cast<uint32_t>(c.Red) << 16) |
                              (static_cast<uint32_t>(c.Green) << 8) | c.Blue;
                }
            }
        }
        cairo_surface_mark_dirty(canvas_);
        delayMs_ = gifFrameDelayMs(nextDelay_);
        nextDelay_ = 0;
        nextDisposal_ = 0;
        nextTransparent_ = -1;
        return true;
    }
}

bool GifStream::advance() {
    if (!canvas_) return false;
    if (!animated_) return true;
    bool ended = false;
    if (readFrame(ended)) {
        ++frameIndex_;
        return true;
    }
    if (!ended) {
        close();
        return false;
    }
    if (frameIndex_ <= 1) {
        // A single image: nothing to play; the file is not needed any more.
        animated_ = false;
        int error = 0;
        DGifCloseFile(gif_, &error);
        gif_ = nullptr;
        return true;
    }
    // Loop: start over from a cleared canvas.
    if (!openFile()) {
        close();
        return false;
    }
    cairo_surface_flush(canvas_);
    std::memset(cairo_image_surface_get_data(canvas_), 0,
                static_cast<size_t>(cairo_image_surface_get_stride(canvas_)) * height_);
    cairo_surface_mark_dirty(canvas_);
    frameIndex_ = 0;
    if (!readFrame(ended)) {
        close();
        return false;
    }
    frameIndex_ = 1;
    return true;
}

}  // namespace codenamemeep
