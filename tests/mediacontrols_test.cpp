// Module 15b verification: the popup's geometry against the QML's, colours,
// text and time formatting, the visualizer's data, merging of duplicate
// players, MultiEffect's blur, and the cover helper process with good,
// broken and missing files.
#include <cairo/cairo.h>
#include <poll.h>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "media/coverart.h"
#include "ui/blur.h"
#include "media/mediacontrols.h"

using namespace codenamemeep;
namespace fs = std::filesystem;
using Clock = MediaControls::Clock;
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

bool near(double a, double b, double eps = 1e-6) {
    return std::abs(a - b) <= eps;
}

void testText() {
    CHECK(friendlyTime(0) == "0:00" && friendlyTime(65.9) == "1:05" && friendlyTime(3700) == "1:01:40");
    CHECK(friendlyTime(-1) == "0:00" && friendlyTime(NAN) == "0:00");
    CHECK(friendlyTime(INFINITY).size() < 40);

    TextSwap swap;
    const auto t0 = Clock::now();
    swap.set("a", t0);  // the first text does not animate
    CHECK(!swap.running() && swap.frame(t0).text == "a");
    swap.set("b", t0);
    const auto out = swap.frame(t0 + milliseconds(100));
    CHECK(out.text == "a" && out.x < 0 && out.x > -6 && near(out.opacity, 0.5, 0.01));
    const auto in = swap.frame(t0 + milliseconds(200));
    CHECK(in.text == "b" && in.x > 0 && in.opacity > 0 && in.opacity < 1);
    CHECK(swap.frame(t0 + milliseconds(300)).opacity == 1 && !swap.running());
    // A change on the way in runs again afterwards.
    swap.set("c", t0 + milliseconds(400));
    swap.frame(t0 + milliseconds(600));
    swap.set("d", t0 + milliseconds(620));
    swap.frame(t0 + milliseconds(700));
    CHECK(swap.running());
    swap.frame(t0 + milliseconds(900));
    CHECK(swap.frame(t0 + milliseconds(1100)).text == "d" && !swap.running());
}

void testVisualizer() {
    CHECK((parseVisualizerLine("1;20;300;") == std::vector<double>{1, 20, 300}));
    CHECK((parseVisualizerLine("5;x;;nan;7") == std::vector<double>{5, 7}));
    CHECK(parseVisualizerLine("").empty() && smoothVisualizer({}).empty());
    CHECK(parseVisualizerLine(std::string(100000, '1')).size() <= 1);
    std::string many;
    for (int i = 0; i < 5000; ++i) many += "1;";
    CHECK(parseVisualizerLine(many).size() == 512);
    const auto smooth = smoothVisualizer({0, 0, 100, 0, 0, 0});
    CHECK(near(smooth[0], 20) && near(smooth[4], 20) && near(smooth[5], 0));
}

void testLayout() {
    const Theme theme;
    const TextMeasurer measurer;
    const MediaCardLayout l = mediaCardLayout(theme, measurer, 0, true);
    const auto is = [](const Rect& r, double x, double y, double w, double h) {
        return near(r.x, x) && near(r.y, y) && near(r.w, w) && near(r.h, h);
    };
    CHECK(is(l.background, 10, 10, 420, 140));
    CHECK(is(l.art, 23, 23, 114, 114));
    CHECK(near(l.title.x, 152) && near(l.title.w, 265));
    CHECK(is(l.previous, 152, 107, 24, 24) && is(l.next, 393, 107, 24, 24));
    CHECK(is(l.bar, 181, 101, 207, 36));
    CHECK(is(l.play, 373, 52, 44, 44));
    CHECK(near(l.time.bottom(), 96));
    const MediaCardLayout plain = mediaCardLayout(theme, measurer, 150, false);  // never had a slider
    CHECK(is(plain.previous, 152, 263, 24, 24) && is(plain.play, 373, 214, 44, 44));

    SettingsStore config;
    config.root() = json::object();
    MediaPlacement p = mediaPlacement(config, theme, 1920, 1080);
    CHECK(p.top && p.left && !p.bottom && !p.right && near(p.marginTop, 40) && near(p.marginLeft, 1390 - 960));
    config.root() = json::parse(R"({"bar":{"bottom":true}})");
    p = mediaPlacement(config, theme, 1920, 1080);
    CHECK(!p.top && p.bottom && p.left && near(p.marginBottom, 40));
    config.root() = json::parse(R"({"bar":{"bottom":true,"vertical":true}})");
    p = mediaPlacement(config, theme, 1920, 1080);
    CHECK(p.top && p.right && !p.left && !p.bottom && near(p.marginTop, 300) && near(p.marginRight, 40));
}

void testColors() {
    const Color red{1, 0, 0, 1};
    const Color c = Color::adaptToAccent({0.2, 0.4, 0.6, 0.5}, red);  // lightness 0.4, alpha kept
    CHECK(near(c.r, 0.8, 1e-3) && near(c.g, 0, 1e-3) && near(c.b, 0, 1e-3) && near(c.a, 0.5));
    const Color gray = Color::adaptToAccent({0.2, 0.4, 0.6, 1}, {0.7, 0.7, 0.7, 1});
    CHECK(near(gray.r, 0.4, 1e-3) && near(gray.r, gray.b));
    const Color violet{0.5, 0.1, 0.9, 1};
    const Color same = Color::adaptToAccent(violet, violet);
    CHECK(near(same.r, violet.r, 1e-3) && near(same.g, violet.g, 1e-3) && near(same.b, violet.b, 1e-3));
}

MprisPlayer player(const char* title, double position, double length, const char* art) {
    MprisPlayer p;
    p.title = title;
    p.state = PlaybackState::Paused;
    p.position = static_cast<int64_t>(position * 1e6);
    p.length = static_cast<int64_t>(length * 1e6);
    p.artUrl = art;
    return p;
}

void testMerge() {
    const auto now = Clock::now();
    const auto merged = [now](const std::vector<MprisPlayer>& players) {
        std::vector<const MprisPlayer*> in;
        for (const auto& p : players) in.push_back(&p);
        std::vector<size_t> out;
        for (const MprisPlayer* p : mergeSamePlayers(in, now)) out.push_back(static_cast<size_t>(p - players.data()));
        return out;
    };
    using V = std::vector<size_t>;
    CHECK(merged({}) == V{});
    // The same title: the one with a cover is shown.
    CHECK((merged({player("Song", 90, 200, ""), player("Song - YouTube", 10, 100, "file:///a")}) == V{1}));
    CHECK((merged({player("Song", 90, 200, ""), player("Song", 10, 100, "")}) == V{0}));
    CHECK((merged({player("A", 90, 200, "x"), player("B", 10, 100, "y")}) == V{0, 1}));
    // Signed differences, as written in the QML: behind counts as equal.
    CHECK((merged({player("A", 10, 100, "x"), player("B", 90, 200, "y")}) == V{0}));
    // An empty title matches no title.
    CHECK((merged({player("", 90, 200, "x"), player("B", 10, 100, "y")}) == V{0, 1}));
}

void testUrls() {
    CHECK(localPathFromUrl("file:///a%20b/%C3%A9.png") == "/a b/\u00e9.png");
    CHECK(localPathFromUrl("file://localhost/x") == "/x");
    CHECK(localPathFromUrl("https://example.org/x").empty() && localPathFromUrl("file://").empty());
    CHECK(localPathFromUrl("file:///a%00b").empty() && localPathFromUrl("file:///100%") == "/100%");
}

void testBlur() {
    // A flat area stays flat in the middle and fades at its edges, evenly.
    const std::vector<float> flat(static_cast<size_t>(kCardWidth * kCardHeight), 200.0F);
    const auto out = multiEffectBlur(flat, kCardWidth, kCardHeight, 1, kGlowWidth, kGlowHeight);
    const auto at = [&out](int x, int y) { return out[static_cast<size_t>(y * kGlowWidth + x)]; };
    CHECK(out.size() == static_cast<size_t>(kGlowWidth * kGlowHeight));
    CHECK(at(kGlowWidth / 2, kGlowHeight / 2) > 170 && at(kGlowWidth / 2, kGlowHeight / 2) <= 200.01F);
    CHECK(at(0, 0) < 80 && at(0, 0) > 20);
    CHECK(near(at(3, 17), at(kGlowWidth - 4, 17), 12) && at(0, 17) < at(10, 17));

    // blur: 0 leaves the picture alone; a wider output shows what spills over the sides.
    std::vector<float> dot(40 * 40);
    dot[20 * 40 + 20] = 255;
    const auto same = multiEffectBlur(dot, 40, 40, 1, 40, 40, 0, 32);
    CHECK(near(same[20 * 40 + 20], 255, 0.01) && near(same[20 * 40 + 22], 0, 0.01));
    const std::vector<float> square(40 * 40, 255.0F);
    const auto wide = multiEffectBlur(square, 40, 40, 1, 40 + 64, 40, 1, 32, 32);
    CHECK(wide.size() == 104 * 40);
    const auto across = [&wide](int x) { return wide[static_cast<size_t>(20 * 104 + x)]; };
    CHECK(across(28) > 5 && across(28) < across(40) && across(40) < across(52) && across(0) < 5);
}

bool decode(const fs::path& path, int size, std::optional<CoverArt>& out) {
    CoverArtDecoder decoder;
    if (!decoder.start(path.string(), size)) return false;
    for (int i = 0; i < 500 && decoder.running(); ++i) {
        std::vector<pollfd> fds;
        decoder.appendPollFds(fds);
        poll(fds.data(), fds.size(), 20);
        size_t index = 0;
        if (decoder.dispatch(fds, index)) break;
    }
    out = std::move(decoder.result());
    return true;
}

void testDecode(const fs::path& dir) {
    // Left half red, right half blue; square and wide.
    for (const int w : {200, 400}) {
        cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, 200);
        cairo_t* cr = cairo_create(s);
        cairo_set_source_rgb(cr, 1, 0, 0);
        cairo_paint(cr);
        cairo_set_source_rgb(cr, 0, 0, 1);
        cairo_rectangle(cr, w * 0.75, 0, w, 200);
        cairo_fill(cr);
        cairo_destroy(cr);
        const fs::path file = dir / (std::to_string(w) + ".png");
        cairo_surface_write_to_png(s, file.c_str());
        cairo_surface_destroy(s);
        std::optional<CoverArt> art;
        CHECK(decode(file, 114, art) && art);
        if (!art) continue;
        CHECK(art->thumb.size() == 114 * 114 * 4 && art->glow.size() == 105 * 35 * 4 && art->scrim.size() == 105 * 35);
        CHECK(art->thumb[2] > 250 && art->thumb[0] < 5);  // BGRA: red on the left
        // Of the whole picture, also what the square thumbnail cuts off.
        CHECK(art->average && near(art->average->r, 0.75, 0.02) && near(art->average->b, 0.25, 0.02));
        const size_t middle = static_cast<size_t>(17 * 105 + 52);
        CHECK(near(art->scrim[middle], 255 * 0.7, 25));
        CHECK(near(art->glow[middle * 4 + 3], 255 * 0.3, 14));
    }
    std::optional<CoverArt> art;
    std::ofstream(dir / "broken.png") << "\x89PNG\r\n\x1a\nnope";
    CHECK(decode(dir / "broken.png", 114, art) && !art);
    CHECK(!decode(dir / "missing.png", 114, art) && !decode(dir, 114, art));
}

void testPopup(const fs::path& dir) {
    setenv("PATH", "/nonexistent", 1);  // no cava
    const Theme theme;
    const Config config;
    const Translation translation;
    SessionBus bus;
    Mpris mpris(bus, [] {});
    MediaControls popup({theme, config, translation, mpris, dir / "covers", dir / "cava.txt"});
    const TextSize size = popup.size();
    CHECK(near(size.width, 440) && size.height > 100 && size.height < 130);
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 440, 160);
    cairo_t* cr = cairo_create(s);
    popup.draw(cr, Clock::now());
    CHECK(!popup.needsDraw());  // the placeholder rests
    cairo_destroy(cr);
    cairo_surface_destroy(s);
    popup.press(50, 50, 0x110);
    popup.pointerMotion(60, 60);
    popup.release(60, 60, 0x110);
    popup.pointerLeave();
    CHECK(popup.summary().starts_with("cards=0"));
    CHECK(!fs::exists(dir / "covers"));  // made only for a download
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], kDecodeCoverArg) == 0) return decodeCoverMain(argc, argv);
    char name[] = "/tmp/codenamemeep-media-XXXXXX";
    if (!mkdtemp(name)) return 1;
    const fs::path dir = name;
    testText();
    testVisualizer();
    testLayout();
    testColors();
    testMerge();
    testUrls();
    testBlur();
    testDecode(dir);
    testPopup(dir);
    fs::remove_all(dir);
    if (failures == 0) std::cout << "media controls tests passed\n";
    return failures == 0 ? 0 : 1;
}
