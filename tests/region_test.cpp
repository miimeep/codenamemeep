// Region selector: Hyprland parsing, RegionFunctions, ScreenshotAction
// commands and RegionSelection's mouse handling.
#include <filesystem>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <time.h>

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#include "foundation/i18n.h"
#include "foundation/theme.h"
#include "region/region.h"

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

const char* kMonitors = R"([
  {"id":0,"name":"DP-1","x":0,"y":0,"width":1920,"height":1080,"scale":1.0,"activeWorkspace":{"id":1}},
  {"id":1,"name":"DP-2","x":1920,"y":0,"width":1920,"height":1080,"scale":1.0,"activeWorkspace":{"id":4}}])";
const char* kClients = R"([
  {"address":"0x1","class":"kitty","workspace":{"id":1},"at":[966,61],"size":[933,998],"floating":false},
  {"address":"0x2","class":"pavucontrol","workspace":{"id":1},"at":[600,300],"size":[500,400],"floating":true},
  {"address":"0x3","class":"other","workspace":{"id":2},"at":[0,0],"size":[10,10],"floating":false},
  {"address":"0x4","class":"under","workspace":{"id":1},"at":[1500,100],"size":[300,300],"floating":false},
  {"address":"0x5","class":"right","workspace":{"id":4},"at":[1950,60],"size":[900,900],"floating":false}])";
const char* kLayers = R"({
  "DP-1":{"levels":{"0":[{"x":0,"y":0,"w":1920,"h":1080,"namespace":"wallpaper"}],
                    "2":[{"x":0,"y":0,"w":1920,"h":40,"namespace":"quickshell:bar"},
                         {"x":1460,"y":50,"w":450,"h":1020,"namespace":"quickshell:sidebarRight"}]}},
  "DP-2":{"levels":{"2":[]}}})";

void testParse() {
    const RegionTargets t = parseRegionTargets(kMonitors, kClients, kLayers, "DP-1");
    CHECK(t.layers.size() == 1);  // the bar is left out
    CHECK(t.layers.size() == 1 && t.layers[0].label == "quickshell:sidebarRight");
    // Floating first; kitty and "under" lie under the sidebar layer.
    CHECK(t.windows.size() == 1);
    CHECK(!t.windows.empty() && t.windows[0].label == "pavucontrol");
    const RegionTargets right = parseRegionTargets(kMonitors, kClients, kLayers, "DP-2");
    CHECK(right.windows.size() == 1 && right.windows[0].x == 30);  // monitor-local
    CHECK(parseRegionTargets("bad", kClients, kLayers, "DP-1").windows.empty());
    CHECK(parseRegionTargets(kMonitors, kClients, kLayers, "nope").windows.empty());

    CHECK(std::abs(intersectionOverUnion({0, 0, 10, 10, {}}, {5, 0, 10, 10, {}}) - 50.0 / 150) < 1e-12);
    CHECK(intersectionOverUnion({0, 0, 10, 10, {}}, {10, 0, 10, 10, {}}) == 0);

    const auto images = parseImageRegions(R"([{"at":[10,10],"size":[100,100]},{"at":[20,20],"size":[10,10]},
        {"at":[500,500],"size":[50,50]},{"bad":1},{"at":[900,900],"size":[40,40]}])");
    CHECK(images.size() == 4);
    const auto kept = filterImageRegions(images, {{880, 880, 100, 100, {}}});
    // The 900,900 one overlaps a window too much; of the two nested ones the smaller stays.
    CHECK(kept.size() == 2);
    CHECK(kept.size() == 2 && kept[0].x == 20 && kept[1].x == 500);
    CHECK(parseImageRegions("not json").empty());
}

void testCommands() {
    RegionConfig c;
    const std::string p = "/tmp/x/image-DP-1";
    auto cmd = snipCommand(10.4, 20.6, 100.5, 50, p, SnipAction::Copy, c, "/r.sh");
    CHECK(cmd.size() == 3 && cmd[0] == "bash" && cmd[1] == "-c");
    CHECK(cmd[2] == "magick /tmp/x/image-DP-1 -crop 101x50+10+21 +repage - | wl-copy && rm '/tmp/x/image-DP-1'");
    cmd = snipCommand(0, 0, 5, 5, "/a'b", SnipAction::Edit, c, "/r.sh");
    CHECK(cmd[2] == "magick /a'\\''b -crop 5x5+0+0 +repage - | swappy -f - && rm '/a'\\''b'");
    c.useSatty = true;
    CHECK(snipCommand(0, 0, 5, 5, p, SnipAction::Edit, c, "")[2].find("| satty -f - &&") != std::string::npos);
    CHECK(snipCommand(1, 2, 3, 4, p, SnipAction::Record, c, "/r.sh")[2] == "'/r.sh' --region '1,2 3x4'");
    CHECK(snipCommand(1, 2, 3, 4, p, SnipAction::RecordWithSound, c, "/r.sh")[2] == "'/r.sh' --region '1,2 3x4' --sound");
    const std::string ocr = snipCommand(1, 2, 3, 4, p, SnipAction::CharRecognition, c, "")[2];
    CHECK(ocr == "magick /tmp/x/image-DP-1 -crop 3x4+1+2 +repage '/tmp/x/image-DP-1' && tesseract '/tmp/x/image-DP-1' "
                 "stdout -l $(tesseract --list-langs | awk 'NR>1{print $1}' | tr '\\n' '+' | sed 's/\\+$/\\n/') | "
                 "wl-copy && rm '/tmp/x/image-DP-1'");
    const auto searchCmd = snipCommand(1, 2, 3, 4, p, SnipAction::Search, c, "");
    const std::string search = searchCmd[2];
    CHECK(search.find("xdg-open \"$1$url\"") != std::string::npos);
    // The configured engine is an argument, never script text.
    CHECK(searchCmd.size() == 5 && searchCmd[4] == c.imageSearchBase && search.find("lens.google") == std::string::npos);
    CHECK(search.find("litterbox.catbox.moe") != std::string::npos);
    c.savePath = "/home/u/Pictures";
    const std::string saved = snipCommand(0, 0, 5, 5, p, SnipAction::Copy, c, "")[2];
    CHECK(saved.find("mkdir -p '/home/u/Pictures' && saveFileName=") == 0);
    CHECK(saved.find("| tee >(wl-copy) > \"$savePath\" && rm '") != std::string::npos);
}

struct Rig {
    Theme theme;
    Translation translation;
    PanelUi ui{theme, translation};
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 800, 600);
    std::vector<std::vector<std::string>> ran;
    int dismissed = 0;
    RegionView::Clock::time_point t0 = RegionView::Clock::now();
    RegionView view;

    Rig(SnipAction action, SelectionMode mode, double scale = 1, const std::string& shot = "/s/image-X")
        : view(ui, RegionConfig{}, action, mode, 800, 600, scale, shot, "/r.sh",
               RegionView::Env{[this] { ++dismissed; }, [this](std::vector<std::string> c) { ran.push_back(c); },
                               {}, {}, {}},
               t0) {
        draw();
    }
    ~Rig() { cairo_surface_destroy(surface); }
    void draw(cairo_surface_t* frame = nullptr) {
        cairo_t* cr = cairo_create(surface);
        ui.begin(cr, {0, 0, 800, 600}, RegionView::Clock::now());
        view.draw(frame, RegionView::Clock::now());
        ui.end();
        cairo_destroy(cr);
    }
};

void testView() {
    {
        Rig r(SnipAction::Copy, SelectionMode::RectCorners);
        r.view.motion(100, 100);
        r.view.press(100, 100, BTN_LEFT);
        r.view.motion(150, 120);
        r.view.motion(300, 250);
        r.view.release(300, 250, BTN_LEFT);
        CHECK(r.ran.size() == 1 && r.dismissed == 1);
        CHECK(!r.ran.empty() && r.ran[0][2].find("-crop 200x150+100+100 ") != std::string::npos);
    }
    {
        // Right button: annotate. Scale 2: device pixels.
        Rig r(SnipAction::Copy, SelectionMode::RectCorners, 2);
        r.view.press(300, 250, BTN_RIGHT);
        r.view.motion(100, 100);
        r.view.release(100, 100, BTN_RIGHT);
        CHECK(r.view.action() == SnipAction::Edit);
        CHECK(!r.ran.empty() && r.ran[0][2].find("-crop 400x300+200+200 +repage - | swappy") != std::string::npos);
    }
    {
        // A click on a window takes it with the selection padding.
        Rig r(SnipAction::Copy, SelectionMode::RectCorners);
        RegionTargets t;
        t.windows.push_back({50, 60, 200, 100, "kitty"});
        r.view.setTargets(t);
        r.view.motion(100, 100);
        CHECK(r.view.targeted() != nullptr);
        r.view.press(100, 100, BTN_LEFT);
        r.view.release(100, 100, BTN_LEFT);
        CHECK(!r.ran.empty() && r.ran[0][2].find("-crop 210x110+45+55 ") != std::string::npos);
        // Content regions come first.
        Rig q(SnipAction::Copy, SelectionMode::RectCorners);
        q.view.setTargets(t);
        q.view.setImageRegions({{90, 90, 20, 20, {}}});
        q.view.motion(100, 100);
        CHECK(q.view.targeted() && q.view.targeted()->w == 20);
    }
    {
        // A click on nothing: the QML still runs a 0x0 crop after dismissing.
        Rig r(SnipAction::Copy, SelectionMode::RectCorners);
        r.view.press(100, 100, BTN_LEFT);
        r.view.release(100, 100, BTN_LEFT);
        CHECK(r.dismissed == 2 && r.ran.size() == 1);
        CHECK(!r.ran.empty() && r.ran[0][2].find("-crop 0x0+100+100 ") != std::string::npos);
    }
    {
        // Circle: the points' bounds, padded by padding + stroke / 2 (13).
        Rig r(SnipAction::Search, SelectionMode::Circle);
        r.view.press(200, 200, BTN_LEFT);
        r.view.motion(250, 180);
        r.view.motion(300, 260);
        r.view.motion(220, 300);
        r.view.release(220, 300, BTN_LEFT);
        CHECK(!r.ran.empty() && r.ran[0][2].find("-crop 106x146+207+167 +repage '/s/image-X'") != std::string::npos);
    }
    {
        // Recording: the selector stays, in its breathing phase.
        Rig r(SnipAction::Record, SelectionMode::RectCorners);
        r.view.press(10, 10, BTN_LEFT);
        r.view.motion(110, 60);
        r.view.release(110, 60, BTN_LEFT);
        CHECK(r.dismissed == 0 && r.view.recording());
        CHECK(!r.ran.empty() && r.ran[0][2] == "'/r.sh' --region '10,10 100x50'");
        const auto now = RegionView::Clock::now();
        const double o = r.view.postOpacity(now);
        CHECK(o >= 0.3 && o <= 0.9);
        CHECK(!r.view.key(XKB_KEY_Escape));
    }
    {
        // The toolbar: Circle tab, then the close button; Escape dismisses.
        Rig r(SnipAction::Copy, SelectionMode::RectCorners);
        // Let the toolbar slide in.
        for (int i = 0; i < 100 && r.view.animating(RegionView::Clock::now()); ++i) {
            struct timespec ts{0, 10'000'000};
            nanosleep(&ts, nullptr);
            r.draw();
        }
        r.draw();
        const Rect bar = r.view.toolbarRect(RegionView::Clock::now());
        CHECK(std::abs(bar.y - (600 - 56 - 8)) < 1e-9);
        // The second tab is right of the middle of the tab bar.
        const double tabsW = bar.w - 6 - 48 - 16;
        const double cx = bar.x + 8 + tabsW * 0.75;
        r.view.motion(cx, bar.y + 28);
        r.draw();
        r.view.press(cx, bar.y + 28, BTN_LEFT);
        r.view.release(cx, bar.y + 28, BTN_LEFT);
        CHECK(r.view.mode() == SelectionMode::Circle);
        CHECK(r.ran.empty());
        r.draw();
        const double fx = bar.x + bar.w - 24;
        r.view.motion(fx, bar.y + 28);
        r.draw();
        r.view.press(fx, bar.y + 28, BTN_LEFT);
        r.view.release(fx, bar.y + 28, BTN_LEFT);
        CHECK(r.dismissed == 1 && r.ran.empty());
        CHECK(r.view.key(XKB_KEY_Escape) && r.dismissed == 2);
        CHECK(r.view.timeoutMs(r.t0 + std::chrono::milliseconds(400)) == 600);
        CHECK(r.view.timeoutMs(r.t0 + std::chrono::milliseconds(1400)) == -1);
    }
}

}  // namespace

// The right button's drawing tool, over a white 800 x 600 frame at scale 2.
void testAnnotate() {
    const std::string shot = (std::filesystem::temp_directory_path() / "cnm-region-test-shot").string();
    const std::string png = shot + "-annotated.png";
    cairo_surface_t* frame = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1600, 1200);
    {
        cairo_t* cr = cairo_create(frame);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_paint(cr);
        cairo_destroy(cr);
    }
    Rig r(SnipAction::Copy, SelectionMode::RectCorners, 2, shot);
    r.draw(frame);
    r.view.press(100, 100, BTN_RIGHT);
    r.view.motion(300, 250);
    r.view.release(300, 250, BTN_RIGHT);
    const Annotator* a = r.view.annotator();
    CHECK(a && r.ran.empty() && r.dismissed == 0);
    if (!a) return;
    CHECK(a->selection() == (Rect{100, 100, 200, 150}) && a->tool() == Annotator::Tool::Arrow);
    const auto drag = [&](double x0, double y0, double x1, double y1) {
        r.view.press(x0, y0, BTN_LEFT);
        r.view.motion(x1, y1);
        r.view.release(x1, y1, BTN_LEFT);
    };
    const auto button = [&](int index) {
        const Rect b = a->layout().buttons[index];
        drag(b.cx(), b.cy(), b.cx(), b.cy());
    };
    drag(120, 120, 200, 120);
    CHECK(a->items().size() == 1);
    // A right click keeps a drawing.
    r.view.press(150, 150, BTN_RIGHT);
    CHECK(r.dismissed == 0);
    drag(150, 150, 151, 150);  // too small: nothing
    CHECK(a->items().size() == 1);
    KeyModifiers ctrl;
    ctrl.ctrl = true;
    r.view.key(XKB_KEY_z, "\x1a", ctrl);
    CHECK(a->items().empty());
    r.view.key(XKB_KEY_y, "\x19", ctrl);
    CHECK(a->items().size() == 1);

    // Text: typed, Backspace takes a whole character, Escape only ends it.
    button(static_cast<int>(Annotator::Tool::Text));
    drag(120, 180, 120, 180);
    CHECK(a->editingText());
    r.view.key(XKB_KEY_h, "h", {});
    r.view.key(XKB_KEY_eacute, "\xc3\xa9", {});
    r.view.key(XKB_KEY_BackSpace, "\b", {});
    r.view.key(XKB_KEY_Escape, "\x1b", {});
    CHECK(!a->editingText() && a->items().size() == 2 && a->items()[1].text == "h" && r.dismissed == 0);

    // Numbered markers count up; pixelate makes a mosaic.
    button(static_cast<int>(Annotator::Tool::Number));
    drag(130, 140, 130, 140);
    drag(170, 140, 170, 140);
    CHECK(a->items().size() == 4 && a->items()[3].number == 2);
    button(static_cast<int>(Annotator::Tool::Pixelate));
    drag(220, 200, 280, 240);
    CHECK(a->items().size() == 5 && a->items()[4].mosaic);

    // Undo during a drag takes the dragged item only; release leaves the rest.
    r.view.press(130, 210, BTN_LEFT);
    r.view.motion(160, 230);
    r.view.key(XKB_KEY_z, "\x1a", ctrl);
    r.view.motion(161, 231);
    r.view.release(161, 231, BTN_LEFT);
    CHECK(a->items().size() == 5);

    // Moving the area leaves the drawing on the picture.
    button(static_cast<int>(Annotator::Tool::Select));
    drag(250, 150, 260, 160);
    CHECK(a->selection() == (Rect{110, 110, 200, 150}) && a->items()[0].x0 == 120);

    r.draw(frame);
    r.view.key(XKB_KEY_Return, "\r", {});
    CHECK(r.dismissed == 1 && r.ran.size() == 1);
    CHECK(!r.ran.empty() && r.ran[0][2].find("wl-copy --type image/png < '") == 0);
    cairo_surface_t* out = cairo_image_surface_create_from_png(png.c_str());
    CHECK(cairo_image_surface_get_width(out) == 400 && cairo_image_surface_get_height(out) == 300);
    cairo_surface_flush(out);
    const unsigned char* data = cairo_image_surface_get_data(out);
    if (data) {
        // The arrow, at (150, 120) on the screen: red in the picture.
        const auto* row = reinterpret_cast<const uint32_t*>(data + 20 * cairo_image_surface_get_stride(out));
        CHECK((row[80] >> 16 & 0xff) > 200 && (row[80] >> 8 & 0xff) < 100);
    }
    cairo_surface_destroy(out);
    std::filesystem::remove(png);
    cairo_surface_destroy(frame);

    // Nothing drawn: a right click closes.
    cairo_surface_t* blank = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 800, 600);
    Rig q(SnipAction::Copy, SelectionMode::RectCorners);
    q.draw(blank);
    q.view.press(100, 100, BTN_RIGHT);
    q.view.motion(200, 200);
    q.view.release(200, 200, BTN_RIGHT);
    q.view.press(150, 150, BTN_RIGHT);
    CHECK(q.dismissed == 1 && q.ran.empty());
    cairo_surface_destroy(blank);
}

int main() {
    testParse();
    testCommands();
    testView();
    testAnnotate();
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "region: all checks passed\n";
    return 0;
}
