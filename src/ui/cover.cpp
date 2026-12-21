#include "ui/cover.h"

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <jpeglib.h>
#include <png.h>
#include <webp/decode.h>

namespace codenamemeep {
namespace {

constexpr int kMaxDimension = 32768;

struct FileCloser {
    void operator()(FILE* f) const { std::fclose(f); }
};
using File = std::unique_ptr<FILE, FileCloser>;

struct Target {
    uint8_t* out;
    int stride;
    int width;
    int height;
    double zoom;
};

void clearTarget(const Target& t) {
    for (int y = 0; y < t.height; ++y) std::memset(t.out + static_cast<ptrdiff_t>(y) * t.stride, 0, static_cast<size_t>(t.width) * 4);
}

bool sane(uint32_t w, uint32_t h) {
    return w > 0 && h > 0 && w <= kMaxDimension && h <= kMaxDimension;
}

bool covers(const CoverPlacement& p, const Target& t) {
    return p.x <= 0 && p.y <= 0 && p.x + p.w >= t.width && p.y + p.h >= t.height;
}

struct JpegError {
    jpeg_error_mgr mgr;
    std::jmp_buf jump;
};
void jpegExit(j_common_ptr info) {
    std::longjmp(reinterpret_cast<JpegError*>(info->err)->jump, 1);
}
void jpegQuiet(j_common_ptr, int) {}

// Objects with destructors live here, outside the setjmp frames.
struct Job {
    std::optional<CoverScaler> scaler;
    std::vector<uint8_t> row;
    std::vector<uint8_t> whole;  // interlaced PNG only
    std::vector<png_bytep> pointers;
    bool opaque = true;
};

bool jpegCover(FILE* file, const Target& t, Job& job, CoverResult& result) {
    jpeg_decompress_struct info;
    JpegError error;
    info.err = jpeg_std_error(&error.mgr);
    error.mgr.error_exit = jpegExit;
    error.mgr.emit_message = jpegQuiet;
    if (setjmp(error.jump)) {
        jpeg_destroy_decompress(&info);
        return false;
    }
    jpeg_create_decompress(&info);
    jpeg_stdio_src(&info, file);
    jpeg_read_header(&info, TRUE);
    if (!sane(info.image_width, info.image_height)) {
        jpeg_destroy_decompress(&info);
        return false;
    }
    const int w = static_cast<int>(info.image_width);
    const int h = static_cast<int>(info.image_height);
    const CoverPlacement place = coverPlacement(w, h, t.width, t.height, t.zoom);
    // Smallest DCT size (eighths) that still covers the placed picture.
    unsigned eighths = 1;
    while (eighths < 8 && (static_cast<double>(w) * eighths / 8 < place.w || static_cast<double>(h) * eighths / 8 < place.h)) {
        ++eighths;
    }
    info.scale_num = eighths;
    info.scale_denom = 8;
    info.out_color_space = JCS_EXT_BGRA;
    jpeg_start_decompress(&info);
    job.row.resize(static_cast<size_t>(info.output_width) * 4);
    job.scaler.emplace(static_cast<int>(info.output_width), static_cast<int>(info.output_height), place, t.out,
                       t.stride, t.width, t.height);
    while (info.output_scanline < info.output_height) {
        JSAMPROW row = job.row.data();
        jpeg_read_scanlines(&info, &row, 1);
        job.scaler->row(job.row.data());
    }
    jpeg_finish_decompress(&info);
    jpeg_destroy_decompress(&info);
    result = {w, h, covers(place, t)};
    return true;
}

// Returns whether every pixel was opaque.
bool premultiply(uint8_t* bgra, size_t pixels) {
    bool opaque = true;
    for (size_t i = 0; i < pixels; ++i, bgra += 4) {
        const unsigned a = bgra[3];
        if (a == 255) continue;
        opaque = false;
        for (int c = 0; c < 3; ++c) bgra[c] = static_cast<uint8_t>((bgra[c] * a + 127) / 255);
    }
    return opaque;
}

void pngQuiet(png_structp, png_const_charp) {}

bool pngCover(FILE* file, const Target& t, Job& job, CoverResult& result) {
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, pngQuiet);
    if (!png) return false;
    png_infop info = png_create_info_struct(png);
    if (!info || setjmp(png_jmpbuf(png))) {
        png_destroy_read_struct(&png, &info, nullptr);
        return false;
    }
    png_init_io(png, file);
    png_read_info(png, info);
    const png_uint_32 w = png_get_image_width(png, info);
    const png_uint_32 h = png_get_image_height(png, info);
    if (!sane(w, h)) png_error(png, "size");
    const int type = png_get_color_type(png, info);
    const bool alpha = (type & PNG_COLOR_MASK_ALPHA) != 0 || png_get_valid(png, info, PNG_INFO_tRNS) != 0;
    png_set_expand(png);
    png_set_scale_16(png);
    png_set_gray_to_rgb(png);
    png_set_bgr(png);
    png_set_filler(png, 0xff, PNG_FILLER_AFTER);
    const int passes = png_set_interlace_handling(png);
    png_read_update_info(png, info);
    const size_t rowBytes = static_cast<size_t>(w) * 4;
    if (png_get_rowbytes(png, info) != rowBytes) png_error(png, "format");
    const CoverPlacement place = coverPlacement(static_cast<int>(w), static_cast<int>(h), t.width, t.height, t.zoom);
    job.scaler.emplace(static_cast<int>(w), static_cast<int>(h), place, t.out, t.stride, t.width, t.height);
    if (passes > 1) {
        job.whole.resize(rowBytes * h);
        job.pointers.resize(h);
        for (png_uint_32 y = 0; y < h; ++y) job.pointers[y] = job.whole.data() + rowBytes * y;
        png_read_image(png, job.pointers.data());
    } else {
        job.row.resize(rowBytes);
    }
    for (png_uint_32 y = 0; y < h; ++y) {
        uint8_t* row = passes > 1 ? job.pointers[y] : job.row.data();
        if (passes == 1) png_read_row(png, row, nullptr);
        if (alpha && !premultiply(row, w)) job.opaque = false;
        job.scaler->row(row);
    }
    png_destroy_read_struct(&png, &info, nullptr);
    result = {static_cast<int>(w), static_cast<int>(h), job.opaque && covers(place, t)};
    return true;
}

bool webpCover(FILE* file, const Target& t, Job& job, CoverResult& result) {
    struct stat st{};
    if (fstat(fileno(file), &st) != 0 || st.st_size <= 0) return false;
    const auto size = static_cast<size_t>(st.st_size);
    void* map = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fileno(file), 0);
    if (map == MAP_FAILED) return false;
    const auto* data = static_cast<const uint8_t*>(map);
    WebPDecoderConfig config;
    bool ok = WebPInitDecoderConfig(&config) && WebPGetFeatures(data, size, &config.input) == VP8_STATUS_OK
           && !config.input.has_animation
           && sane(static_cast<uint32_t>(config.input.width), static_cast<uint32_t>(config.input.height));
    if (ok) {
        const int w = config.input.width;
        const int h = config.input.height;
        const CoverPlacement place = coverPlacement(w, h, t.width, t.height, t.zoom);
        config.output.colorspace = MODE_bgrA;
        if (place.w < w) {  // libwebp shrinks while decoding
            config.options.use_scaling = 1;
            config.options.scaled_width = std::clamp(static_cast<int>(std::ceil(place.w)), 1, w);
            config.options.scaled_height = std::clamp(static_cast<int>(std::ceil(place.h)), 1, h);
        }
        ok = WebPDecode(data, size, &config) == VP8_STATUS_OK;
        if (ok) {
            const WebPRGBABuffer& rgba = config.output.u.RGBA;
            job.scaler.emplace(config.output.width, config.output.height, place, t.out, t.stride, t.width, t.height);
            for (int y = 0; y < config.output.height; ++y) {
                job.scaler->row(rgba.rgba + static_cast<ptrdiff_t>(y) * rgba.stride);
            }
            result = {w, h, !config.input.has_alpha && covers(place, t)};
        }
        WebPFreeDecBuffer(&config.output);
    }
    munmap(map, size);
    return ok;
}

// ImageMagick, already shrunk to about the size needed, as PNG on a pipe.
bool magickCover(const std::string& path, const Target& t, Job& job, CoverResult& result) {
    const auto w = std::to_string(static_cast<int>(std::ceil(t.width * std::max(1.0, t.zoom))));
    const auto h = std::to_string(static_cast<int>(std::ceil(t.height * std::max(1.0, t.zoom))));
    const std::string source = path + "[0]";
    const std::string size = w + "x" + h + "^";
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) return false;
    const pid_t child = fork();
    if (child < 0) {
        close(fds[0]);
        close(fds[1]);
        return false;
    }
    if (child == 0) {
        dup2(fds[1], STDOUT_FILENO);
        execlp("magick", "magick", source.c_str(), "-resize", size.c_str(), "-depth", "8", "-interlace", "none",
               "PNG32:-", static_cast<char*>(nullptr));
        _exit(127);
    }
    close(fds[1]);
    bool ok = false;
    if (File file{fdopen(fds[0], "rb")}) ok = pngCover(file.get(), t, job, result);
    else close(fds[0]);
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    return ok;
}

}  // namespace

CoverPlacement coverPlacement(int imageW, int imageH, int targetW, int targetH, double zoom) {
    if (imageW <= 0 || imageH <= 0) return {};
    const double scale =
        std::max(static_cast<double>(targetW) / imageW, static_cast<double>(targetH) / imageH) * zoom;
    const double w = imageW * scale;
    const double h = imageH * scale;
    return {(targetW - w) / 2, (targetH - h) / 2, w, h};
}

std::vector<CoverScaler::Span> CoverScaler::spans(int src, double offset, double size, int target) {
    std::vector<Span> out(static_cast<size_t>(target));
    if (size <= 0) return out;
    const double step = src / size;  // source pixels per target pixel
    for (int i = 0; i < target; ++i) {
        const double centre = i + 0.5 - offset;
        if (centre < 0 || centre > size) continue;
        Span& span = out[static_cast<size_t>(i)];
        if (step > 1) {
            const double a = std::max(0.0, (centre - 0.5) * step);
            const double b = std::min<double>(src, (centre + 0.5) * step);
            span.first = std::clamp(static_cast<int>(a), 0, src - 1);
            const int last = std::clamp(static_cast<int>(std::ceil(b)) - 1, span.first, src - 1);
            double sum = 0;
            for (int s = span.first; s <= last; ++s) {
                const double part = std::max(0.0, std::min<double>(b, s + 1) - std::max<double>(a, s));
                span.weights.push_back(static_cast<float>(part));
                sum += part;
            }
            if (sum <= 0) span.weights.assign(1, 1.0F);
            else for (float& v : span.weights) v = static_cast<float>(v / sum);
        } else {
            const double at = std::clamp(centre * step - 0.5, 0.0, src - 1.0);
            span.first = std::min(static_cast<int>(at), src - 1);
            const double fraction = at - span.first;
            span.weights.push_back(static_cast<float>(1 - fraction));
            if (fraction > 0 && span.first + 1 < src) span.weights.push_back(static_cast<float>(fraction));
        }
    }
    return out;
}

CoverScaler::CoverScaler(int srcW, int srcH, const CoverPlacement& place, uint8_t* out, int stride, int targetW,
                         int targetH)
    : srcW_(srcW), out_(out), stride_(stride), targetW_(targetW), targetH_(targetH),
      columns_(spans(srcW, place.x, place.w, targetW)), rows_(spans(srcH, place.y, place.h, targetH)),
      line_(static_cast<size_t>(targetW) * 4) {}

void CoverScaler::row(const uint8_t* bgra) {
    const int y = y_++;
    // Target rows whose source range starts here (or that lie outside).
    while (nextTarget_ < targetH_) {
        const Span& span = rows_[static_cast<size_t>(nextTarget_)];
        if (!span.weights.empty()) {
            if (span.first > y) break;
            pending_.push_back({nextTarget_, std::vector<float>(line_.size(), 0.0F)});
        }
        ++nextTarget_;
    }
    if (pending_.empty()) return;

    for (int x = 0; x < targetW_; ++x) {
        const Span& span = columns_[static_cast<size_t>(x)];
        float sum[4] = {0, 0, 0, 0};
        const uint8_t* p = bgra + static_cast<ptrdiff_t>(span.first) * 4;
        for (const float w : span.weights) {
            for (int c = 0; c < 4; ++c) sum[c] += w * p[c];
            p += 4;
        }
        std::copy(sum, sum + 4, &line_[static_cast<size_t>(x) * 4]);
    }
    for (Pending& pending : pending_) {
        const Span& span = rows_[static_cast<size_t>(pending.target)];
        const int index = y - span.first;
        if (index < 0 || index >= static_cast<int>(span.weights.size())) continue;
        const float w = span.weights[static_cast<size_t>(index)];
        for (size_t i = 0; i < line_.size(); ++i) pending.sum[i] += w * line_[i];
        if (index + 1 < static_cast<int>(span.weights.size())) continue;
        uint8_t* dst = out_ + static_cast<ptrdiff_t>(pending.target) * stride_;
        for (size_t i = 0; i < line_.size(); ++i) {
            dst[i] = static_cast<uint8_t>(std::clamp(pending.sum[i] + 0.5F, 0.0F, 255.0F));
        }
        pending.target = -1;
    }
    std::erase_if(pending_, [](const Pending& p) { return p.target < 0; });
}

bool decodeImageCover(const std::string& path, uint8_t* out, int stride, int targetW, int targetH, double zoom,
                      CoverResult& result) {
    if (targetW <= 0 || targetH <= 0 || zoom <= 0) return false;
    const Target target{out, stride, targetW, targetH, zoom};
    File file{std::fopen(path.c_str(), "rbe")};
    if (!file) return false;
    uint8_t magic[12] = {};
    const size_t got = std::fread(magic, 1, sizeof magic, file.get());
    std::rewind(file.get());
    if (got < sizeof magic) return false;
    {
        Job job;
        bool ok = false;
        if (magic[0] == 0xFF && magic[1] == 0xD8) ok = jpegCover(file.get(), target, job, result);
        else if (std::memcmp(magic, "\x89PNG", 4) == 0) ok = pngCover(file.get(), target, job, result);
        else if (std::memcmp(magic, "RIFF", 4) == 0 && std::memcmp(magic + 8, "WEBP", 4) == 0) {
            ok = webpCover(file.get(), target, job, result);
        }
        if (ok) return true;
    }
    clearTarget(target);  // a half-decoded picture
    Job job;
    return magickCover(path, target, job, result);
}

}  // namespace codenamemeep
