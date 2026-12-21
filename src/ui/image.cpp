#include "ui/image.h"

#include <jpeglib.h>
#include <webp/decode.h>

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>

namespace codenamemeep {
namespace {

// Refuse absurd dimensions before allocating anything.
constexpr int kMaxDimension = 16384;

bool readFile(const std::string& path, std::vector<unsigned char>& out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const std::streamoff size = in.tellg();
    if (size <= 0 || static_cast<size_t>(size) > kMaxImageFileBytes) return false;
    out.resize(static_cast<size_t>(size));
    in.seekg(0);
    return static_cast<bool>(in.read(reinterpret_cast<char*>(out.data()), size));
}

// Scales `src` to exactly w x h (or returns it when it already matches).
cairo_surface_t* scaledTo(cairo_surface_t* src, int w, int h) {
    const int sw = cairo_image_surface_get_width(src);
    const int sh = cairo_image_surface_get_height(src);
    if (sw == w && sh == h) return src;
    cairo_surface_t* dst = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(dst);
    cairo_scale(cr, static_cast<double>(w) / sw, static_cast<double>(h) / sh);
    cairo_set_source_surface(cr, src, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(src);
    cairo_surface_flush(dst);
    return dst;
}

struct JpegError {
    jpeg_error_mgr mgr;
    std::jmp_buf jump;
};

void jpegErrorExit(j_common_ptr info) {
    std::longjmp(reinterpret_cast<JpegError*>(info->err)->jump, 1);
}

void jpegSilence(j_common_ptr, int) {}

cairo_surface_t* decodeJpeg(const std::vector<unsigned char>& data, int maxW, int maxH) {
    jpeg_decompress_struct info;
    JpegError error;
    info.err = jpeg_std_error(&error.mgr);
    error.mgr.error_exit = jpegErrorExit;
    error.mgr.emit_message = jpegSilence;
    cairo_surface_t* volatile surface = nullptr;
    if (setjmp(error.jump)) {
        jpeg_destroy_decompress(&info);
        if (surface) cairo_surface_destroy(surface);
        return nullptr;
    }
    jpeg_create_decompress(&info);
    jpeg_mem_src(&info, data.data(), static_cast<unsigned long>(data.size()));
    if (jpeg_read_header(&info, TRUE) != JPEG_HEADER_OK || info.image_width == 0 || info.image_height == 0
        || info.image_width > kMaxDimension || info.image_height > kMaxDimension) {
        jpeg_destroy_decompress(&info);
        return nullptr;
    }
    int fitW = 0;
    int fitH = 0;
    fitImageSize(static_cast<int>(info.image_width), static_cast<int>(info.image_height), maxW, maxH, fitW, fitH);
    // Largest DCT downscale that still covers the target size.
    unsigned denom = 8;
    while (denom > 1 && (static_cast<int>(info.image_width / denom) < fitW
                         || static_cast<int>(info.image_height / denom) < fitH)) {
        denom /= 2;
    }
    info.scale_num = 1;
    info.scale_denom = denom;
    info.out_color_space = JCS_EXT_BGRA;  // cairo ARGB32 byte order on little endian, alpha 0xff
    info.dct_method = JDCT_ISLOW;
    jpeg_start_decompress(&info);
    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, static_cast<int>(info.output_width),
                                         static_cast<int>(info.output_height));
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        jpeg_destroy_decompress(&info);
        cairo_surface_destroy(surface);
        return nullptr;
    }
    cairo_surface_flush(surface);
    unsigned char* pixels = cairo_image_surface_get_data(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    while (info.output_scanline < info.output_height) {
        JSAMPROW row = pixels + static_cast<ptrdiff_t>(info.output_scanline) * stride;
        jpeg_read_scanlines(&info, &row, 1);
    }
    jpeg_finish_decompress(&info);
    jpeg_destroy_decompress(&info);
    cairo_surface_mark_dirty(surface);
    return scaledTo(surface, fitW, fitH);
}

cairo_surface_t* decodeWebp(const std::vector<unsigned char>& data, int maxW, int maxH) {
    WebPDecoderConfig config;
    if (!WebPInitDecoderConfig(&config)) return nullptr;
    if (WebPGetFeatures(data.data(), data.size(), &config.input) != VP8_STATUS_OK) return nullptr;
    const int width = config.input.width;
    const int height = config.input.height;
    if (width <= 0 || height <= 0 || width > kMaxDimension || height > kMaxDimension) return nullptr;
    int fitW = 0;
    int fitH = 0;
    fitImageSize(width, height, maxW, maxH, fitW, fitH);
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, fitW, fitH);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return nullptr;
    }
    cairo_surface_flush(surface);
    config.options.use_scaling = 1;
    config.options.scaled_width = fitW;
    config.options.scaled_height = fitH;
    config.output.colorspace = MODE_bgrA;  // premultiplied, as cairo expects
    config.output.is_external_memory = 1;
    config.output.u.RGBA.rgba = cairo_image_surface_get_data(surface);
    config.output.u.RGBA.stride = cairo_image_surface_get_stride(surface);
    config.output.u.RGBA.size = static_cast<size_t>(config.output.u.RGBA.stride) * static_cast<size_t>(fitH);
    const VP8StatusCode status = WebPDecode(data.data(), data.size(), &config);
    WebPFreeDecBuffer(&config.output);
    if (status != VP8_STATUS_OK) {
        cairo_surface_destroy(surface);
        return nullptr;
    }
    cairo_surface_mark_dirty(surface);
    return surface;
}

struct PngReader {
    const std::vector<unsigned char>* data;
    size_t offset;
};

cairo_status_t pngRead(void* closure, unsigned char* out, unsigned int length) {
    auto& reader = *static_cast<PngReader*>(closure);
    if (reader.offset + length > reader.data->size()) return CAIRO_STATUS_READ_ERROR;
    std::memcpy(out, reader.data->data() + reader.offset, length);
    reader.offset += length;
    return CAIRO_STATUS_SUCCESS;
}

uint32_t bigEndian32(const unsigned char* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16)
         | (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

cairo_surface_t* decodePng(const std::vector<unsigned char>& data, int maxW, int maxH) {
    // IHDR follows the 8-byte signature: length, "IHDR", width, height.
    if (data.size() < 24) return nullptr;
    const uint32_t width = bigEndian32(data.data() + 16);
    const uint32_t height = bigEndian32(data.data() + 20);
    if (width == 0 || height == 0 || width > 8192 || height > 8192) return nullptr;  // full decode: keep it small
    PngReader reader{&data, 0};
    cairo_surface_t* surface = cairo_image_surface_create_from_png_stream(pngRead, &reader);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return nullptr;
    }
    int fitW = 0;
    int fitH = 0;
    fitImageSize(static_cast<int>(width), static_cast<int>(height), maxW, maxH, fitW, fitH);
    return scaledTo(surface, fitW, fitH);
}

}  // namespace

void fitImageSize(int width, int height, int maxW, int maxH, int& outW, int& outH) {
    if (width <= 0 || height <= 0 || maxW <= 0 || maxH <= 0) {
        outW = outH = 0;
        return;
    }
    const double scale = std::min(static_cast<double>(maxW) / width, static_cast<double>(maxH) / height);
    outW = std::max(1, static_cast<int>(std::lround(width * scale)));
    outH = std::max(1, static_cast<int>(std::lround(height * scale)));
}

cairo_surface_t* decodeImageFile(const std::string& path, int maxW, int maxH) {
    if (maxW <= 0 || maxH <= 0) return nullptr;
    std::vector<unsigned char> data;
    if (!readFile(path, data)) return nullptr;
    return decodeImageBytes(data, maxW, maxH);
}

cairo_surface_t* decodeImageBytes(const std::vector<unsigned char>& data, int maxW, int maxH) {
    if (maxW <= 0 || maxH <= 0 || data.size() < 12) return nullptr;
    const unsigned char* d = data.data();
    if (d[0] == 0xFF && d[1] == 0xD8) return decodeJpeg(data, maxW, maxH);
    if (std::memcmp(d, "\x89PNG", 4) == 0) return decodePng(data, maxW, maxH);
    if (std::memcmp(d, "RIFF", 4) == 0 && std::memcmp(d + 8, "WEBP", 4) == 0) return decodeWebp(data, maxW, maxH);
    return nullptr;
}

}  // namespace codenamemeep
