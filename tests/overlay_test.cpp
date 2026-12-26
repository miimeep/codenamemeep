// Module 9 verification: the overlay (Overlay.qml, OverlayContent,
// OverlayTaskbar, StyledOverlayWidget) and FloatingImage. Geometry numbers
// come from the QML item tree of an offscreen Quickshell instance at
// 1920x1080 (the rice's modules/ii/overlay with the Basic style); input
// follows the QML handlers (MouseArea resize, DragHandler drag with Qt's
// 10 px threshold, RippleButton clicks on release, altAction on press).
#include <gif_lib.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "foundation/store.h"
#include "foundation/theme.h"
#include "overlay/floatingimage.h"
#include "overlay/overlay.h"
#include "overlay/widgets.h"
#include "ui/gif.h"
#include "ui/paint.h"

using namespace codenamemeep;

namespace {

int failures = 0;

#define CHECK(expr)                                                      \
    do {                                                                 \
        if (!(expr)) {                                                   \
            std::cerr << "FAIL line " << __LINE__ << ": " #expr << '\n'; \
            ++failures;                                                  \
        }                                                                \
    } while (false)

bool near(double a, double b, double eps = 0.02) {
    return std::fabs(a - b) < eps;
}

bool same(const Rect& r, double x, double y, double w, double h) {
    return near(r.x, x) && near(r.y, y) && near(r.w, w) && near(r.h, h);
}

#define CHECK_RECT(r, ex, ey, ew, eh)                                                                     \
    do {                                                                                                  \
        if (!same((r), (ex), (ey), (ew), (eh))) {                                                          \
            CHECK(same((r), (ex), (ey), (ew), (eh)));                                                      \
            std::cerr << "  " #r " = " << (r).x << "," << (r).y << " " << (r).w << "x" << (r).h << "\n"; \
        }                                                                                                 \
    } while (false)

constexpr uint32_t kLeft = kOverlayLeftButton;
constexpr uint32_t kRight = kOverlayRightButton;

const char* kStates = R"({"overlay": {
  "open": ["crosshair", "recorder", "volumeMixer", "resources", "fpsLimiter"],
  "crosshair": {"pinned": false, "clickthrough": true, "x": 827, "y": 441, "width": 250, "height": 100},
  "floatingImage": {"pinned": false, "clickthrough": true, "x": 1000, "y": 300, "width": 154, "height": 154, "opacity": 1},
  "fpsLimiter": {"pinned": false, "clickthrough": false, "x": 1570, "y": 615, "width": 280, "height": 80},
  "recorder": {"pinned": false, "clickthrough": false, "x": 80, "y": 80, "width": 350, "height": 130}
}})";

const char* kConfig = R"({
  "overlay": {"openingZoomAnimation": true, "darkenScreen": true, "clickthroughOpacity": 0.8,
              "floatingImage": {"imageSource": "https://example.org/a b'c.gif", "localImagePath": "",
                                "useLocalFile": false, "scale": 0.5}},
  "networking": {"userAgent": "UA/1.0"}
})";

// A widget with fixed traits and minimum size, standing in for the
// subclasses whose content comes in Module 9b.
class StubWidget : public OverlayWidget {
public:
    StubWidget(OverlayEnv& env, OverlayHost& host, std::string id, Traits traits, double minW, double minH)
        : OverlayWidget(env, host, std::move(id)), traits_(traits), minW_(minW), minH_(minH) {}
    Traits traits() const override { return traits_; }
    double minimumWidth() const override { return minW_; }
    double minimumHeight() const override { return minH_; }
    void drawContent(cairo_t*, const OverlayFrame&, bool) override {}
    bool contentPress(double, double, uint32_t) override { return takePress; }
    bool takePress = false;

private:
    Traits traits_;
    double minW_;
    double minH_;
};

struct Fixture {
    Theme theme;
    TextMeasurer measurer;
    SettingsStore config;
    SettingsStore persistent;
    std::vector<std::vector<std::string>> spawned;
    std::unique_ptr<Overlay> overlay;
    int closes = 0;

    Fixture() {
        config.root() = json::parse(kConfig);
        persistent.root() = json::parse(kStates);
        OverlayEnv env{theme, measurer, config, persistent, nullptr, "/home/u", "/tmp/cnm-test/images", {}, nullptr, "/home/u/.config/quickshell/ii", "/tmp/cnm-test/notes.txt"};
        env.testSpawn = [this](const std::vector<std::string>& argv) { spawned.push_back(argv); };
        OverlayHost host;
        host.closeOverlay = [this] {
            ++closes;
            overlay->setOpen(false);
        };
        auto factory = [](const std::string& id, OverlayEnv& e, OverlayHost& h) -> std::unique_ptr<OverlayWidget> {
            if (id == "crosshair") {
                OverlayWidget::Traits t;
                t.fancyBorders = false;
                t.showCenterButton = true;
                t.showClickabilityButton = false;
                t.resizable = false;
                t.fixedOpacity = true;
                return std::make_unique<StubWidget>(e, h, id, t, 32, 32);  // CrosshairContent: 32x32
            }
            if (id == "recorder") return std::make_unique<StubWidget>(e, h, id, OverlayWidget::Traits{}, 310, 130);
            return createOverlayWidget(id, e, h);
        };
        overlay = std::make_unique<Overlay>(env, std::move(host), factory);
        overlay->setScreenSize(1920, 1080);
    }

    double num(const std::string& key) { return persistent.find(key)->get<double>(); }
    bool flag(const std::string& key) { return persistent.find(key)->get<bool>(); }
    std::vector<std::string> list() { return overlay->openList(); }
};

void click(Overlay& o, double x, double y, uint32_t button = kLeft) {
    o.pointerMotion(x, y);
    o.press(x, y, button);
    o.release(x, y, button);
}

void drag(Overlay& o, double x, double y, double x2, double y2, uint32_t button = kLeft) {
    o.pointerMotion(x, y);
    o.press(x, y, button);
    const int steps = 8;
    for (int i = 1; i <= steps; ++i) o.pointerMotion(x + (x2 - x) * i / steps, y + (y2 - y) * i / steps);
    o.release(x2, y2, button);
}

// A 4x4 GIF: red, then a 2x2 blue block at (2,2) with one transparent
// pixel (disposed to background), then a green pixel at (0,0).
bool writeTestGif(const std::string& path) {
    int error = 0;
    GifFileType* g = EGifOpenFileName(path.c_str(), false, &error);
    if (!g) return false;
    GifColorType colors[4] = {{255, 0, 0}, {0, 0, 255}, {0, 255, 0}, {0, 0, 0}};
    ColorMapObject* map = GifMakeMapObject(4, colors);
    EGifPutScreenDesc(g, 4, 4, 2, 0, map);
    const auto gce = [g](int disposal, int delay, int transparent) {
        GraphicsControlBlock gcb;
        gcb.DisposalMode = disposal;
        gcb.UserInputFlag = false;
        gcb.DelayTime = delay;
        gcb.TransparentColor = transparent;
        GifByteType ext[4];
        const size_t n = EGifGCBToExtension(&gcb, ext);
        EGifPutExtension(g, GRAPHICS_EXT_FUNC_CODE, static_cast<int>(n), ext);
    };
    gce(DISPOSE_DO_NOT, 5, NO_TRANSPARENT_COLOR);
    EGifPutImageDesc(g, 0, 0, 4, 4, false, nullptr);
    GifPixelType red[4] = {0, 0, 0, 0};
    for (int y = 0; y < 4; ++y) EGifPutLine(g, red, 4);
    gce(DISPOSE_BACKGROUND, 0, 3);
    EGifPutImageDesc(g, 2, 2, 2, 2, false, nullptr);
    GifPixelType blue1[2] = {1, 1};
    GifPixelType blue2[2] = {1, 3};
    EGifPutLine(g, blue1, 2);
    EGifPutLine(g, blue2, 2);
    gce(DISPOSE_DO_NOT, 7, NO_TRANSPARENT_COLOR);
    EGifPutImageDesc(g, 0, 0, 1, 1, false, nullptr);
    GifPixelType green[1] = {2};
    EGifPutLine(g, green, 1);
    const bool ok = EGifCloseFile(g, &error) == GIF_OK;
    GifFreeMapObject(map);
    return ok;
}

uint32_t pixel(cairo_surface_t* s, int x, int y) {
    cairo_surface_flush(s);
    const unsigned char* data = cairo_image_surface_get_data(s);
    return *reinterpret_cast<const uint32_t*>(data + y * cairo_image_surface_get_stride(s) + x * 4);
}

void testHelpers() {
    CHECK(overlayWidgetTitle("floatingImage") == "Floating Image");
    CHECK(overlayWidgetTitle("volumeMixer") == "Volume Mixer");
    CHECK(overlayWidgetTitle("crosshair") == "Crosshair");
    CHECK(overlayAvailableWidgets().size() == 6);
    CHECK(!overlayWidgetInfo("fpsLimiter"));
    CHECK(std::string(overlayWidgetInfo("notes")->symbol) == "note_stack");

    CHECK(shellSingleQuoteEscape("a'b") == "a'\\''b");
    const auto argv = imageDownloaderArgv("/t/x y", "http://h/a'b", "UA'1");
    CHECK(argv.size() == 3 && argv[0] == "bash" && argv[1] == "-c");
    CHECK(argv[2] == "mkdir -p $(dirname '/t/x y'); [ -f '/t/x y' ] || curl -sSL --proto '=http,https' --proto-redir '=http,https' 'http://h/a'\\''b' -H 'User-Agent: "
                     "UA'\\''1' -o '/t/x y' && file '/t/x y'");
    CHECK(imageDownloaderArgv("/f", "u", "")[2]
          == "mkdir -p $(dirname '/f'); [ -f '/f' ] || curl -sSL --proto '=http,https' --proto-redir '=http,https' 'u' -o '/f' && file '/f'");

    auto size = parseImageDimensions("/tmp/x: GIF image data, version 89a, 308 x 308\n");
    CHECK(size && size->first == 308 && size->second == 308);
    size = parseImageDimensions("/p: PNG image data, 640 x 400, 8-bit/color RGBA, non-interlaced");
    CHECK(size && size->first == 640 && size->second == 400);
    // The first match wins, like the QML regex (JPEG density first).
    size = parseImageDimensions("/j: JPEG image data, JFIF standard 1.01, density 72x72, precision 8, 1920x1080");
    CHECK(size && size->first == 72 && size->second == 72);
    CHECK(!parseImageDimensions("/x: cannot open `/x' (No such file or directory)"));

    CHECK(floatingImageLocalPath("  ~/Pictures/a.gif \n", "/home/u") == "/home/u/Pictures/a.gif");
    CHECK(floatingImageLocalPath("file:///srv/b.png", "/home/u") == "/srv/b.png");
    CHECK(floatingImageLocalPath("~", "/home/u") == "~");
    CHECK(md5Hex("") == "d41d8cd98f00b204e9800998ecf8427e");
    CHECK(md5Hex("https://media1.tenor.com/m/bKvei4Aj6cMAAAAC/jacksfilms-yiay.gif")
          == "df893c66d0eecffe86d2696e3567fe74");

    CHECK(gifFrameDelayMs(0) == 100);
    CHECK(gifFrameDelayMs(1) == 100);
    CHECK(gifFrameDelayMs(4) == 40);
}

void testGif(const std::string& path) {
    GifStream gif;
    CHECK(!gif.open("/nonexistent.gif"));
    CHECK(gif.open(path));
    CHECK(gif.width() == 4 && gif.height() == 4 && gif.animated());
    CHECK(gif.delayMs() == 50);
    CHECK(pixel(gif.canvas(), 0, 0) == 0xFFFF0000u);
    CHECK(gif.advance());
    CHECK(gif.delayMs() == 100);  // 0 -> 100 ms
    CHECK(pixel(gif.canvas(), 2, 2) == 0xFF0000FFu);
    CHECK(pixel(gif.canvas(), 3, 3) == 0xFFFF0000u);  // transparent index keeps the red
    CHECK(gif.advance());
    CHECK(gif.delayMs() == 70);
    CHECK(pixel(gif.canvas(), 0, 0) == 0xFF00FF00u);
    CHECK(pixel(gif.canvas(), 2, 2) == 0u);  // DISPOSE_BACKGROUND cleared the blue block
    CHECK(pixel(gif.canvas(), 1, 1) == 0xFFFF0000u);
    CHECK(gif.advance());  // loops back to the first frame on a cleared canvas
    CHECK(gif.delayMs() == 50);
    CHECK(pixel(gif.canvas(), 0, 0) == 0xFFFF0000u && pixel(gif.canvas(), 2, 2) == 0xFFFF0000u);
    gif.close();
    CHECK(!gif.isOpen());
}

void testFrameGeometry() {
    Fixture f;
    Overlay& o = *f.overlay;
    CHECK(!o.wantsWindow());
    CHECK(o.widgets().empty());
    o.setOpen(true);
    CHECK(o.wantsWindow());
    // Every listed widget exists except fpsLimiter, which is never built.
    CHECK(o.widgets().size() == 4);
    CHECK(o.widget("crosshair") && o.widget("recorder") && !o.widget("fpsLimiter"));
    CHECK(o.keyboardMode() == Overlay::KeyboardMode::Exclusive);

    // Crosshair: fancyBorders false, center button, no resize, 250x100 content.
    const OverlayFrame c = o.frameFor(*o.widget("crosshair"));
    CHECK_RECT(c.widget, 827, 441, 266, 157);
    CHECK_RECT(c.border, 835, 449, 250, 141);
    CHECK_RECT(c.titleBar, 835, 449, 250, 42);
    CHECK(near(c.icon.x, 847) && near(c.icon.y, 458));
    CHECK(near(c.title.x, 873) && near(c.title.y, 461) && near(c.title.w, 110));
    CHECK(c.buttons.size() == 3);
    CHECK(c.buttons[0].kind == OverlayTitleButton::Center && std::string(c.buttons[0].icon) == "recenter");
    CHECK_RECT(c.buttons[0].rect, 985, 455, 30, 30);
    CHECK(near(c.buttons[0].iconBox.x, 990) && near(c.buttons[0].iconBox.y, 458));
    CHECK_RECT(c.content, 835, 490, 250, 100);

    // Recorder: min 310x130 over the stored 350x130.
    const OverlayFrame r = o.frameFor(*o.widget("recorder"));
    CHECK_RECT(r.widget, 80, 80, 378, 193);
    CHECK_RECT(r.content, 94, 129, 350, 130);

    // FloatingImage: the transparency slider while open.
    o.toggleWidget("floatingImage");
    OverlayWidget* fi = o.widget("floatingImage");
    CHECK(fi);
    const OverlayFrame fo = o.frameFor(*fi);
    CHECK_RECT(fo.widget, 1000, 300, 340, 232);
    CHECK_RECT(fo.border, 1008, 308, 324, 216);
    CHECK_RECT(fo.titleBar, 1008, 308, 324, 57);
    CHECK(near(fo.icon.x, 1020) && near(fo.icon.y, 325));
    CHECK(near(fo.title.x, 1046) && near(fo.title.y, 327) && near(fo.title.w, 102));
    CHECK(fo.sliderShown);
    CHECK(near(fo.sliderIcon.x, 1150) && near(fo.sliderIcon.y, 326));
    CHECK_RECT(fo.slider, 1171.98, 314, 90, 45);
    CHECK(fo.buttons.size() == 2);
    CHECK_RECT(fo.buttons[0].rect, 1264, 322, 30, 30);  // keep
    CHECK_RECT(fo.buttons[1].rect, 1296, 322, 30, 30);  // close
    CHECK(near(fo.buttons[0].iconBox.x, 1269) && near(fo.buttons[0].iconBox.y, 325));
    CHECK_RECT(fo.content, 1014, 364, 312, 154);

    // The open list keeps fpsLimiter where it was; the push goes last.
    CHECK((f.list() == std::vector<std::string>{"crosshair", "recorder", "volumeMixer", "resources", "fpsLimiter",
                                                 "floatingImage"}));

    // Taskbar: six buttons (no FPS limiter), separator, time; no battery.
    o.setTime("");
    Overlay::TaskbarLayout t = o.taskbarLayout();
    CHECK(t.buttons.size() == 6);
    CHECK_RECT(t.rect, (1920 - 327) / 2.0, 50, 327, 60);
    CHECK_RECT(t.buttons[0], 804.5, 58, 44, 44);
    CHECK_RECT(t.buttons[5], 804.5 + 5 * 48, 58, 44, 44);
    CHECK(near(t.buttonIcons[0].x, 814.5) && near(t.buttonIcons[0].y, 65));
    CHECK(near(t.buttonRadius, 15));
    CHECK_RECT(t.separator1, 804.5 + 284 + 6, 68, 1, 24);
    CHECK(near(t.time.x, 804.5 + 284 + 6 + 1 + 6 + 8) && near(t.time.y, 66));
    CHECK(!t.battery);
    o.setBattery(true, 0.5, false, false);
    t = o.taskbarLayout();
    CHECK(t.battery && t.rect.w > 327 + 26);
    CHECK(near(t.separator2.x, t.time.right() + 6 + 6));
    CHECK(near(t.batteryIcon.x, t.separator2.x + 1 + 6 + 6));
}

void testClosedAndPinned() {
    Fixture f;
    Overlay& o = *f.overlay;
    o.setOpen(true);
    o.toggleWidget("floatingImage");
    o.togglePinned("floatingImage");
    CHECK(f.flag("overlay.floatingImage.pinned"));
    o.setOpen(false);
    // Only the pinned widget survives the close; the window stays.
    CHECK(o.widgets().size() == 1 && o.widget("floatingImage"));
    CHECK(o.wantsWindow());
    // The scrim and taskbar fade out over 200 ms, then the taskbar part goes.
    CHECK(o.scrimColor(Overlay::Clock::now()).a > 0);
    CHECK(o.scrimColor(Overlay::Clock::now() + std::chrono::milliseconds(250)).a == 0);
    // A new window zooms from 1.08 to 1 (elementMoveEnter, 400 ms).
    const auto shown = Overlay::Clock::now();
    o.windowShown(shown);
    CHECK(o.zoom(shown) == 1.08);
    CHECK(o.zoom(shown + std::chrono::milliseconds(200)) < 1.08);
    CHECK(o.zoom(shown + std::chrono::milliseconds(400)) == 1);
    CHECK(o.scrimColor(shown + std::chrono::milliseconds(250)).a == 0);  // opened by a pin: no scrim
    // Closed: no slider row, so a 30 px title row.
    const OverlayFrame fc = o.frameFor(*o.widget("floatingImage"));
    CHECK(!fc.sliderShown);
    CHECK_RECT(fc.titleBar, 1008, 308, 210, 42);
    CHECK_RECT(fc.content, 1014, 349, 198, 154);
    // clickthrough: no input and no keyboard.
    CHECK(o.keyboardMode() == Overlay::KeyboardMode::None);
    CHECK(o.clickableRegions().empty());
    CHECK(!o.inputRegionFor("floatingImage"));
    // Clickable: the contentItem region, OnDemand keyboard.
    f.persistent.set("overlay.floatingImage.clickthrough", false);
    CHECK(o.keyboardMode() == Overlay::KeyboardMode::OnDemand);
    const auto region = o.inputRegionFor("floatingImage");
    CHECK(region && same(*region, 1014, 349, 198, 154));
    // A closed widget does not drag: the press is ignored.
    drag(o, 1100, 400, 1200, 500);
    CHECK(f.num("overlay.floatingImage.x") == 1000);
    // Wheel zoom works on the content while clickable: root size x 1.1.
    o.wheel(1100, 400, -1, true);
    CHECK(f.num("overlay.floatingImage.width") == std::floor(fc.widget.w * 1.1 + 0.5));
    CHECK(f.num("overlay.floatingImage.height") == std::floor(fc.widget.h * 1.1 + 0.5));
    // Unpinned and closed: nothing left.
    f.persistent.set("overlay.floatingImage.pinned", false);
    o.sync();
    CHECK(o.widgets().empty() && !o.wantsWindow());
    // A pinned widget not in the open list does not count.
    f.persistent.set("overlay.floatingImage.pinned", true);
    o.closeWidget("floatingImage");
    CHECK(!o.wantsWindow());
}

void testInput() {
    Fixture f;
    Overlay& o = *f.overlay;
    o.setOpen(true);
    o.toggleWidget("floatingImage");
    o.parts();

    // Drag from the title bar (left button): moves after the 10 px threshold.
    drag(o, 1100, 330, 1200, 400);
    CHECK(f.num("overlay.floatingImage.x") == 1100 && f.num("overlay.floatingImage.y") == 370);
    CHECK(f.num("overlay.floatingImage.width") == 154);
    // Below the threshold nothing moves.
    drag(o, 1200, 400, 1205, 405);
    CHECK(f.num("overlay.floatingImage.x") == 1100);
    // Right button drags too.
    drag(o, 1200, 400, 1180, 380, kRight);
    CHECK(f.num("overlay.floatingImage.x") == 1080 && f.num("overlay.floatingImage.y") == 350);

    // Resize from the bottom-right corner (inside resizeMargin).
    OverlayFrame fr = o.frameFor(*o.widget("floatingImage"));
    drag(o, fr.widget.right() - 3, fr.widget.bottom() - 3, fr.widget.right() + 47, fr.widget.bottom() + 27);
    CHECK(f.num("overlay.floatingImage.width") == 204 && f.num("overlay.floatingImage.height") == 184);
    CHECK(f.num("overlay.floatingImage.x") == 1080);
    // Top edge (no x direction): the half picks left; growing up and left
    // moves the origin, limited by the minimum size.
    fr = o.frameFor(*o.widget("floatingImage"));
    drag(o, fr.widget.x + 20, fr.widget.y + 2, fr.widget.x - 10, fr.widget.y - 18);
    CHECK(f.num("overlay.floatingImage.width") == 234 && f.num("overlay.floatingImage.height") == 204);
    CHECK(f.num("overlay.floatingImage.x") == 1050 && f.num("overlay.floatingImage.y") == 330);
    fr = o.frameFor(*o.widget("floatingImage"));
    drag(o, fr.widget.x + 2, fr.widget.y + 2, fr.widget.x + 400, fr.widget.y + 400);
    CHECK(f.num("overlay.floatingImage.width") == 48 && f.num("overlay.floatingImage.height") == 48);
    CHECK(f.num("overlay.floatingImage.x") == 1050 + 234 - 48 && f.num("overlay.floatingImage.y") == 330 + 204 - 48);

    // Crosshair: not resizable, so its margin drags.
    const OverlayFrame c = o.frameFor(*o.widget("crosshair"));
    drag(o, c.widget.x + 2, c.widget.y + 2, c.widget.x + 32, c.widget.y + 2);
    CHECK(f.num("overlay.crosshair.x") == 857 && f.num("overlay.crosshair.width") == 250);

    // Center button (crosshair).
    o.parts();
    const OverlayFrame c2 = o.frameFor(*o.widget("crosshair"));
    click(o, c2.buttons[0].rect.cx(), c2.buttons[0].rect.cy());
    CHECK(f.num("overlay.crosshair.x") == std::floor((1920 - 250) / 2.0 - 8 + 0.5));
    CHECK(f.num("overlay.crosshair.y") == std::floor((1080 - 100) / 2.0 - 42 + 1 - 8 + 0.5));
    // A press that leaves the button before release does not click.
    o.parts();
    const OverlayFrame c3 = o.frameFor(*o.widget("crosshair"));
    o.press(c3.buttons[1].rect.cx(), c3.buttons[1].rect.cy(), kLeft);  // keep
    o.pointerMotion(c3.buttons[1].rect.cx() + 5, c3.buttons[1].rect.y - 3);
    o.release(c3.buttons[1].rect.cx() + 5, c3.buttons[1].rect.y - 3, kLeft);
    CHECK(!f.flag("overlay.crosshair.pinned"));
    // Dragging from a button moves the widget instead (the DragHandler steals).
    const double cx = f.num("overlay.crosshair.x");
    drag(o, c3.buttons[1].rect.cx(), c3.buttons[1].rect.cy(), c3.buttons[1].rect.cx() + 40, c3.buttons[1].rect.cy());
    CHECK(!f.flag("overlay.crosshair.pinned") && f.num("overlay.crosshair.x") == cx + 40);
    // Pin, then the clickability button appears only for widgets that show it.
    o.parts();
    const OverlayFrame c4 = o.frameFor(*o.widget("crosshair"));
    click(o, c4.buttons[1].rect.cx(), c4.buttons[1].rect.cy());
    CHECK(f.flag("overlay.crosshair.pinned"));
    CHECK(o.frameFor(*o.widget("crosshair")).buttons.size() == 3);
    const OverlayFrame rec = o.frameFor(*o.widget("recorder"));
    CHECK(rec.buttons.size() == 2);
    o.togglePinned("recorder");
    const OverlayFrame rec2 = o.frameFor(*o.widget("recorder"));
    CHECK(rec2.buttons.size() == 3 && rec2.buttons[0].kind == OverlayTitleButton::Clickability);
    CHECK(rec2.buttons[0].toggled);  // !clickthrough
    o.parts();
    click(o, rec2.buttons[0].rect.cx(), rec2.buttons[0].rect.cy());
    CHECK(f.flag("overlay.recorder.clickthrough"));
    // Close button removes it from the open list.
    o.parts();
    const OverlayFrame rec3 = o.frameFor(*o.widget("recorder"));
    click(o, rec3.buttons.back().rect.cx(), rec3.buttons.back().rect.cy());
    CHECK(!o.widget("recorder"));
    CHECK((f.list() == std::vector<std::string>{"crosshair", "volumeMixer", "resources", "fpsLimiter",
                                                 "floatingImage"}));

    // Transparency slider: press sets contentOpacity at the pointer.
    o.parts();
    OverlayFrame fs = o.frameFor(*o.widget("floatingImage"));
    o.pointerMotion(fs.slider.x + 4 + 0.25 * (fs.slider.w - 8), fs.slider.cy());
    o.press(fs.slider.x + 4 + 0.25 * (fs.slider.w - 8), fs.slider.cy(), kLeft);
    CHECK(near(f.num("overlay.floatingImage.opacity"), 0.25, 0.03));
    // The part grows for the tooltip while pressed.
    bool grown = false;
    for (const auto& part : o.parts()) {
        if (part.key == "floatingImage") grown = part.rect.y < fs.widget.y;
    }
    CHECK(grown);
    o.pointerMotion(fs.slider.right(), fs.slider.cy());
    o.release(fs.slider.right(), fs.slider.cy(), kLeft);
    CHECK(near(f.num("overlay.floatingImage.opacity"), 1));
    CHECK(f.num("overlay.floatingImage.x") == 1050 + 234 - 48);  // the slider does not drag

    // Taskbar: left click toggles, right press centers (altAction).
    o.setTime("");
    o.parts();
    Overlay::TaskbarLayout t = o.taskbarLayout();
    click(o, t.buttons[2].cx(), t.buttons[2].cy());  // recorder back on
    CHECK(f.list().back() == "recorder" && o.widget("recorder"));
    click(o, t.buttons[1].cx(), t.buttons[1].cy(), kRight);  // floatingImage: center
    const OverlayFrame fc = o.frameFor(*o.widget("floatingImage"));
    CHECK(f.num("overlay.floatingImage.x") == std::floor((1920 - fc.border.w) / 2 - 8 + 0.5));
    CHECK(o.widget("floatingImage"));  // still open
    click(o, t.buttons[1].cx(), t.buttons[1].cy());
    CHECK(!o.widget("floatingImage"));
    CHECK(std::find(f.list().begin(), f.list().end(), "fpsLimiter") != f.list().end());

    // The taskbar background is not a button: the canvas behind it closes.
    click(o, t.separator1.x, t.rect.y + 3);
    CHECK(!o.isOpen());
    o.setOpen(true);
    // Esc closes.
    CHECK(o.key(XKB_KEY_Escape, "", {}));
    CHECK(!o.isOpen());
    CHECK(!o.key(XKB_KEY_Escape, "", {}));
    // Canvas press, then release elsewhere, still clicks (full-screen area).
    o.setOpen(true);
    o.press(10, 1000, kLeft);
    o.release(30, 1000, kLeft);
    CHECK(!o.isOpen());
    // Right click on the canvas does nothing.
    o.setOpen(true);
    click(o, 10, 1000, kRight);
    CHECK(o.isOpen());
}

void testFloatingImage(const std::string& gifPath) {
    Fixture f;
    Overlay& o = *f.overlay;
    f.persistent.set("overlay.floatingImage.width", 0);
    f.persistent.set("overlay.floatingImage.height", 0);
    o.setOpen(true);
    o.toggleWidget("floatingImage");
    auto* fi = dynamic_cast<FloatingImageWidget*>(o.widget("floatingImage"));
    CHECK(fi);
    if (!fi) return;
    // Remote source: downloaded once into tempImages/md5(url).
    CHECK(f.spawned.size() == 1);
    CHECK(fi->filePath() == "/tmp/cnm-test/images/" + md5Hex("https://example.org/a b'c.gif"));
    CHECK(f.spawned.back() == imageDownloaderArgv(fi->filePath(), "https://example.org/a b'c.gif", "UA/1.0"));
    // A failed job (no size in the output) changes nothing.
    fi->finishDownload("");
    CHECK(fi->imageWidth() == 0 && !fi->hasImage());
    // Local file: reloads on the config change.
    f.config.set("overlay.floatingImage.useLocalFile", true);
    f.config.set("overlay.floatingImage.localImagePath", "file://" + gifPath);
    o.configChanged();
    CHECK(f.spawned.size() == 2 && fi->filePath() == gifPath);
    CHECK(f.spawned.back()[2].find("curl -sSL --proto '=http,https' --proto-redir '=http,https' '" + gifPath + "'") != std::string::npos);
    fi->finishDownload(gifPath + ": GIF image data, version 89a, 308 x 200\n");
    CHECK(fi->imageWidth() == 308 && fi->imageHeight() == 200);
    // initSizeIfUnset: image size x scale.
    CHECK(f.num("overlay.floatingImage.width") == 154 && f.num("overlay.floatingImage.height") == 100);
    CHECK(fi->hasImage() && fi->animated());
    // The scale applies only while the size is unset.
    f.config.set("overlay.floatingImage.scale", 1.0);
    o.configChanged();
    CHECK(f.num("overlay.floatingImage.width") == 154);
    // Animation: the frame timer.
    const auto now = OverlayWidget::Clock::now();
    CHECK(fi->timeoutMs(now) >= 0 && fi->timeoutMs(now) <= 50);
    CHECK(fi->tick(now + std::chrono::milliseconds(60)));
    CHECK(!fi->tick(now + std::chrono::milliseconds(61)));  // next frame is 100 ms later
    // Drawing works on a scaled surface (the content is drawn, not tested).
    o.parts();
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 400, 300);
    cairo_t* cr = cairo_create(s);
    cairo_translate(cr, -1000, -300);
    o.drawPart(cr, "floatingImage");
    cairo_destroy(cr);
    cairo_surface_destroy(s);
    // contentOpacity is the persistent opacity.
    fi->setContentOpacity(0.4);
    CHECK(near(f.num("overlay.floatingImage.opacity"), 0.4) && near(fi->contentOpacity(), 0.4));
    // Wheel up grows root.width x 1.1, clamped to 0.95 of the screen.
    o.parts();
    const OverlayFrame fr = o.frameFor(*fi);
    o.wheel(fr.content.cx(), fr.content.cy(), -1, true);
    CHECK(f.num("overlay.floatingImage.width") == std::floor(fr.widget.w * 1.1 + 0.5));
    for (int i = 0; i < 40; ++i) {
        o.parts();
        o.wheel(o.frameFor(*fi).content.cx(), o.frameFor(*fi).content.cy(), -1, true);
    }
    CHECK(f.num("overlay.floatingImage.width") == 1920 * 0.95 && f.num("overlay.floatingImage.height") == 1080 * 0.95);
    for (int i = 0; i < 80; ++i) {
        o.parts();
        o.wheel(o.frameFor(*fi).content.cx(), o.frameFor(*fi).content.cy(), 1, true);
    }
    // The root size includes the frame, so shrinking settles where
    // round(root.width / 1.1) no longer changes the frame (min 48 never reached).
    o.parts();
    const OverlayFrame settled = o.frameFor(*fi);
    CHECK(f.num("overlay.floatingImage.width") == std::floor(settled.widget.w / 1.1 + 0.5));
    CHECK(f.num("overlay.floatingImage.height") == std::floor(settled.widget.h / 1.1 + 0.5));
    // Wheel outside the content does nothing.
    o.parts();
    const double before = f.num("overlay.floatingImage.width");
    o.wheel(o.frameFor(*fi).titleBar.x + 3, o.frameFor(*fi).titleBar.y + 3, -1, true);
    CHECK(f.num("overlay.floatingImage.width") == before);
}

void testFdSlots(const std::string& gifPath) {
    // A real job (local file: `file` only, no network); the overlay's fd
    // slots stay aligned when the widget restarts its job before dispatch.
    Theme theme;
    TextMeasurer measurer;
    SettingsStore config;
    SettingsStore persistent;
    config.root() = json::parse(kConfig);
    config.set("overlay.floatingImage.useLocalFile", true);
    config.set("overlay.floatingImage.localImagePath", gifPath);
    persistent.root() = json::parse(kStates);
    OverlayEnv env{theme, measurer, config, persistent, nullptr, "/home/u", "/tmp/cnm-test/images", {}, nullptr, "/home/u/.config/quickshell/ii", "/tmp/cnm-test/notes.txt"};
    Overlay o(env, {}, createOverlayWidget);
    o.setOpen(true);
    o.toggleWidget("floatingImage");
    std::vector<pollfd> fds;
    o.appendPollFds(fds);
    CHECK(fds.size() == 2);
    // Restart (config change) between append and dispatch: the slots are skipped.
    config.set("overlay.floatingImage.localImagePath", gifPath + " ");
    o.configChanged();
    poll(fds.data(), fds.size(), 200);
    o.dispatch(fds, 0);  // must not touch the new job through stale slots
    // The new job finishes through fresh slots and loads the image.
    auto* fi = dynamic_cast<FloatingImageWidget*>(o.widget("floatingImage"));
    for (int i = 0; i < 50 && fi && !fi->hasImage(); ++i) {
        fds.clear();
        o.appendPollFds(fds);
        poll(fds.data(), fds.size(), 100);
        o.dispatch(fds, 0);
    }
    CHECK(fi && fi->hasImage() && fi->imageWidth() == 4 && fi->imageHeight() == 4);
    o.toggleWidget("floatingImage");  // closing frees it
    CHECK(!o.widget("floatingImage"));
}

}  // namespace

int main() {
    const std::string gifPath = (std::filesystem::temp_directory_path() / "codenamemeep-overlay-test.gif").string();
    CHECK(writeTestGif(gifPath));
    testHelpers();
    testGif(gifPath);
    testFrameGeometry();
    testClosedAndPinned();
    testInput();
    testFloatingImage(gifPath);
    testFdSlots(gifPath);
    std::filesystem::remove(gifPath);
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "overlay: all checks passed\n";
    return 0;
}
