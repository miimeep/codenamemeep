// Module 14 verification: which picture the config asks for, its placement
// against Qt's PreserveAspectCrop, row-wise scaling of every format, failures,
// the decode helper process, and the file watcher that notices a switch.
#include <cairo/cairo.h>
#include <webp/encode.h>

#include <cstdio>
#include <jpeglib.h>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "bar/hyprland.h"
#include "foundation/watch.h"
#include "services/wallpaper.h"
#include "ui/cover.h"

using namespace codenamemeep;
namespace fs = std::filesystem;
using std::chrono::milliseconds;

namespace {

int failures = 0;

#define CHECK(expr)                                                      \
    do {                                                                 \
        if (!(expr)) {                                                   \
            std::cerr << "FAIL line " << __LINE__ << ": " #expr << '\n'; \
            ++failures;                                                  \
        }                                                                \
    } while (false)

fs::path dir;

bool near(double a, double b, double eps = 1e-6) {
    return std::abs(a - b) <= eps;
}

struct Image {
    int w, h;
    std::vector<uint8_t> px;
    Image(int width, int height) : w(width), h(height), px(static_cast<size_t>(width) * height * 4) {}
    uint8_t* at(int x, int y) { return &px[(static_cast<size_t>(y) * w + x) * 4]; }
};

// Smooth gradients: x in red, y in green.
Image gradient(int w, int h) {
    Image image(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint8_t* p = image.at(x, y);
            p[0] = 40;
            p[1] = static_cast<uint8_t>(255 * y / (h - 1));
            p[2] = static_cast<uint8_t>(255 * x / (w - 1));
            p[3] = 255;
        }
    }
    return image;
}

void writeJpeg(const fs::path& path, Image& image) {
    FILE* f = std::fopen(path.c_str(), "wb");
    jpeg_compress_struct info;
    jpeg_error_mgr error;
    info.err = jpeg_std_error(&error);
    jpeg_create_compress(&info);
    jpeg_stdio_dest(&info, f);
    info.image_width = static_cast<JDIMENSION>(image.w);
    info.image_height = static_cast<JDIMENSION>(image.h);
    info.input_components = 4;
    info.in_color_space = JCS_EXT_BGRX;
    jpeg_set_defaults(&info);
    jpeg_set_quality(&info, 95, TRUE);
    jpeg_start_compress(&info, TRUE);
    for (int y = 0; y < image.h; ++y) {
        JSAMPROW row = image.at(0, y);
        jpeg_write_scanlines(&info, &row, 1);
    }
    jpeg_finish_compress(&info);
    jpeg_destroy_compress(&info);
    std::fclose(f);
}

void writePng(const fs::path& path, Image& image, bool alpha) {
    cairo_surface_t* s = cairo_image_surface_create_for_data(
        image.px.data(), alpha ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_RGB24, image.w, image.h, image.w * 4);
    cairo_surface_write_to_png(s, path.c_str());
    cairo_surface_destroy(s);
}

void writeWebp(const fs::path& path, Image& image) {
    uint8_t* data = nullptr;
    const size_t size = WebPEncodeLosslessBGRA(image.px.data(), image.w, image.h, image.w * 4, &data);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<char*>(data), static_cast<std::streamsize>(size));
    WebPFree(data);
}

void testSource() {
    CHECK(wallpaperIsVideo("/a/b.mp4") && wallpaperIsVideo("/a/b.mov") && !wallpaperIsVideo("/a/b.MP4"));
    SettingsStore config;
    CHECK(wallpaperSource(config).path.empty());
    config.set("background.wallpaperPath", "/a/b c.jpg");
    CHECK((wallpaperSource(config) == WallpaperSource{"/a/b c.jpg", 1}));
    config.set("background.parallax.workspaceZoom", 1.07);
    CHECK(wallpaperSource(config).zoom == 1.07);
    config.set("background.thumbnailPath", "/a/thumb.jpg");
    config.set("background.wallpaperPath", "/a/b.mp4");
    CHECK(wallpaperSource(config).path.empty());  // mpvpaper shows it
    // The bundled default when nothing (or a missing file) is set; never for videos.
    const std::string fallback = CODENAMEME_SOURCE_ROOT "/data/wallpapers/default.jpg";
    CHECK(wallpaperSource(config, fallback).path.empty());
    config.set("background.wallpaperPath", "/nonexistent/wall.jpg");
    CHECK(wallpaperSource(config, fallback).path == fallback);
    config.set("background.wallpaperPath", "");
    CHECK(wallpaperSource(config, fallback).path == fallback);
    config.set("background.wallpaperPath", "file://" + fallback);
    CHECK(wallpaperSource(config, fallback).path == fallback);

    HyprlandSnapshot hypr;
    CHECK(parseMonitorsJson(R"([{"id":0,"name":"DP-1","activeWorkspace":{"id":2}},
                               {"id":1,"name":"DP-2","activeWorkspace":{"id":3}}])", hypr));
    const auto clients = [&](const char* full, const char* workspace) {
        parseClientsJson(std::string(R"([{"address":"0x1","fullscreen":)") + full + R"(,"workspace":{"id":)" + workspace
                             + "}}]", hypr);
        return wallpaperHidden(config, hypr, "DP-1");
    };
    CHECK(clients("2", "2") && !clients("1", "2") && !clients("0", "2") && !clients("2", "3"));
    config.set("background.hideWhenFullscreen", false);
    CHECK(!clients("2", "2"));
}

void testPlacement() {
    // Wider than the screen: full height, sides cropped evenly.
    CoverPlacement p = coverPlacement(4096, 1912, 1920, 1080, 1);
    CHECK(near(p.h, 1080) && near(p.y, 0) && near(p.w, 4096 * 1080.0 / 1912) && near(p.x, (1920 - p.w) / 2));
    // Taller: full width.
    p = coverPlacement(1000, 2000, 1920, 1080, 1);
    CHECK(near(p.w, 1920) && near(p.x, 0) && near(p.h, 3840) && near(p.y, -1380));
    p = coverPlacement(1920, 1080, 1920, 1080, 1.1);
    CHECK(near(p.w, 2112) && near(p.x, -96) && near(p.y, -54));
}

// Decodes and compares with the gradient's exact value under each pixel.
void checkFile(const fs::path& path, int w, int h, int tw, int th, double zoom, int tolerance, bool opaque) {
    Image out(tw, th);
    CoverResult result;
    const bool ok = decodeImageCover(path.string(), out.px.data(), tw * 4, tw, th, zoom, result);
    CHECK(ok);
    if (!ok) {
        std::cerr << "  " << path << '\n';
        return;
    }
    CHECK(result.opaque == opaque);
    const CoverPlacement p = coverPlacement(w, h, tw, th, zoom);
    int worst = 0;
    for (int y = 0; y < th; ++y) {
        for (int x = 0; x < tw; ++x) {
            const double u = std::clamp((x + 0.5 - p.x) * w / p.w - 0.5, 0.0, w - 1.0);
            const double v = std::clamp((y + 0.5 - p.y) * h / p.h - 0.5, 0.0, h - 1.0);
            const uint8_t* px = out.at(x, y);
            worst = std::max({worst, std::abs(px[2] - static_cast<int>(255 * u / (w - 1))),
                              std::abs(px[1] - static_cast<int>(255 * v / (h - 1))), std::abs(px[3] - 255)});
        }
    }
    CHECK(worst <= tolerance);
    if (worst > tolerance) std::cerr << "  " << path << " " << tw << "x" << th << " worst " << worst << '\n';
}

void testFormats() {
    const int sizes[][2] = {{800, 300}, {301, 700}, {160, 90}, {97, 55}};
    int n = 0;
    for (const auto& size : sizes) {
        Image image = gradient(size[0], size[1]);
        const fs::path base = dir / ("image" + std::to_string(n++));
        writeJpeg(base.string() + ".jpg", image);
        writePng(base.string() + ".png", image, false);
        writeWebp(base.string() + ".webp", image);
        for (const double zoom : {1.0, 1.25}) {
            for (const char* ext : {".jpg", ".png", ".webp"}) {
                checkFile(base.string() + ext, size[0], size[1], 192, 108, zoom, ext[1] == 'j' ? 6 : 3, true);
            }
        }
        // 1:1 is untouched.
        Image out(image.w, image.h);
        CoverResult result;
        CHECK(decodeImageCover(base.string() + ".png", out.px.data(), image.w * 4, image.w, image.h, 1, result));
        CHECK(out.px == image.px && result.imageW == image.w && result.imageH == image.h);
    }
    // Zoomed out: a transparent border.
    Image out(192, 108);
    CoverResult result;
    CHECK(decodeImageCover((dir / "image2.png").string(), out.px.data(), 192 * 4, 192, 108, 0.5, result));
    CHECK(!result.opaque && out.at(2, 2)[3] == 0 && out.at(96, 54)[3] == 255);

    // Alpha comes out premultiplied.
    Image half(64, 64);
    for (size_t i = 0; i < half.px.size(); i += 4) {
        half.px[i] = half.px[i + 1] = 0;
        half.px[i + 2] = half.px[i + 3] = 128;
    }
    writePng(dir / "alpha.png", half, true);
    Image small(32, 32);
    CHECK(decodeImageCover((dir / "alpha.png").string(), small.px.data(), 32 * 4, 32, 32, 1, result));
    CHECK(!result.opaque && small.at(9, 9)[3] == 128 && std::abs(small.at(9, 9)[2] - 128) <= 1);

    // An alpha channel that is opaque throughout still counts as opaque.
    Image full = gradient(64, 64);
    writePng(dir / "full.png", full, true);
    CHECK(decodeImageCover((dir / "full.png").string(), small.px.data(), 32 * 4, 32, 32, 1, result) && result.opaque);

    // Only the target rows a source row touches are held.
    std::vector<uint8_t> target(192 * 108 * 4);
    CoverScaler scaler(1000, 700, coverPlacement(1000, 700, 192, 108, 1), target.data(), 192 * 4, 192, 108);
    std::vector<uint8_t> row(4000, 200);
    size_t most = 0;
    for (int y = 0; y < 700; ++y) {
        scaler.row(row.data());
        most = std::max(most, scaler.pendingRows());
    }
    CHECK(most <= 2 && scaler.pendingRows() == 0 && target.front() == 200 && target.back() == 200);
}

void testFailures() {
    Image out(32, 32);
    CoverResult result;
    CHECK(!decodeImageCover((dir / "missing.jpg").string(), out.px.data(), 128, 32, 32, 1, result));
    std::ofstream(dir / "text.jpg") << "not an image at all";
    CHECK(!decodeImageCover((dir / "text.jpg").string(), out.px.data(), 128, 32, 32, 1, result));
    fs::copy_file(dir / "image0.png", dir / "cut.png");
    fs::resize_file(dir / "cut.png", fs::file_size(dir / "cut.png") / 2);
    decodeImageCover((dir / "cut.png").string(), out.px.data(), 128, 32, 32, 1, result);  // must not crash
}

bool waitFor(WallpaperDecoder& decoder) {
    for (int i = 0; i < 500; ++i) {
        std::vector<pollfd> fds;
        decoder.appendPollFds(fds);
        poll(fds.data(), static_cast<nfds_t>(fds.size()), 20);
        size_t index = 0;
        if (decoder.dispatch(fds, index)) return true;
    }
    return false;
}

void testHelper() {
    // This test binary answers --decode-wallpaper too (see main()).
    WallpaperDecoder decoder;
    CHECK(decoder.start((dir / "image0.jpg").string(), 192, 108, 1));
    CHECK(waitFor(decoder) && decoder.opaque());
    const int fd = decoder.takeMemory();
    CHECK(fd >= 0 && decoder.takeMemory() == -1);
    struct stat st{};
    CHECK(fstat(fd, &st) == 0 && st.st_size == 192 * 108 * 4);
    uint8_t px[4] = {};
    CHECK(pread(fd, px, 4, 0) == 4 && px[3] == 255);
    close(fd);
    CHECK(decoder.start((dir / "missing.jpg").string(), 192, 108, 1));
    CHECK(waitFor(decoder) && decoder.takeMemory() == -1);
    // Dropped while running: ends the helper.
    auto dropped = std::make_unique<WallpaperDecoder>();
    CHECK(dropped->start((dir / "image0.png").string(), 1920, 1080, 1));
    dropped.reset();
}

void testWatch() {
    const fs::path file = dir / "config.json";
    const fs::path defaults = dir / "defaults.json";
    std::ofstream(defaults) << R"({"background":{"wallpaperPath":"","hideWhenFullscreen":true}})";
    std::ofstream(file) << R"({"background":{"wallpaperPath":"/one.jpg"}})";
    SettingsStore config;
    CHECK(config.load(file, defaults));
    FileWatcher watcher;
    int calls = 0;
    bool changed = false;
    watcher.add(file, milliseconds(50), [&] {
        ++calls;
        changed = config.reloadExternal();
    });
    const auto settle = [&] {
        changed = false;
        calls = 0;
        const auto now = FileWatcher::Clock::now();
        watcher.readEvents(now);
        const bool pending = watcher.timeoutMs(now) == 50;
        watcher.tick(now + milliseconds(49));
        CHECK(calls == 0);
        watcher.tick(now + milliseconds(50));
        CHECK(watcher.timeoutMs(now) == -1);
        return pending;
    };
    CHECK(!settle() && calls == 0);
    const auto replace = [&](const char* text) {  // as switchwall.sh: jq > tmp && mv
        std::ofstream(file.string() + ".tmp") << text;
        fs::rename(file.string() + ".tmp", file);
    };
    replace(R"({"background":{"wallpaperPath":"/two.jpg"}})");
    replace(R"({"background":{"wallpaperPath":"/three.jpg"}})");
    CHECK(settle() && calls == 1 && changed);
    CHECK(config.getString("background.wallpaperPath") == "/three.jpg");
    CHECK(config.getBool("background.hideWhenFullscreen"));  // default merged
    // Broken file: the values stay, and nothing is queued to overwrite it.
    replace("{\"background\":");
    CHECK(settle() && calls == 1 && !changed && !config.dirty());
    CHECK(config.getString("background.wallpaperPath") == "/three.jpg");
    // Our own save is no change.
    CHECK(config.save());
    CHECK(settle() && calls == 1 && !changed);
    // Other files in the directory don't count.
    std::ofstream(dir / "other.json") << "{}";
    CHECK(!settle() && calls == 0);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == kDecodeWallpaperArg) return decodeWallpaperMain(argc, argv);
    char pattern[] = "/tmp/codenamemeep-wallpaper-XXXXXX";
    dir = mkdtemp(pattern);
    testSource();
    testPlacement();
    testFormats();
    testFailures();
    testHelper();
    testWatch();
    fs::remove_all(dir);
    if (failures == 0) std::cout << "wallpaper: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
