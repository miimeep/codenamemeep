// Module 9b verification: the overlay widgets (crosshair, recorder,
// resources, notes, volumeMixer). Geometry numbers come from the QML item
// tree of an offscreen Quickshell instance at 1920x1080 with the rice's
// modules/ii/overlay (Basic style); the volume mixer dump ran against the
// real Pipewire (read-only) with the streams of the time.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "foundation/paths.h"
#include "bar/system.h"
#include "foundation/store.h"
#include "foundation/theme.h"
#include "overlay/appicons.h"
#include "overlay/crosshair.h"
#include "overlay/fuzzysort.h"
#include "overlay/notes.h"
#include "overlay/overlay.h"
#include "overlay/recorder.h"
#include "overlay/resources.h"
#include "overlay/volumemixer.h"
#include "ui/paint.h"
#include "ui/shapes.h"

using namespace codenamemeep;
namespace fs = std::filesystem;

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

struct Env {
    Theme theme;
    TextMeasurer measurer;
    SettingsStore config;
    SettingsStore persistent;
    std::vector<std::vector<std::string>> spawned;
    ResourceHistory history;
    int closes = 0;
    OverlayEnv env;
    OverlayHost host;

    explicit Env(const fs::path& notes = "/tmp/cnm-test-none/notes.txt")
        : env{theme, measurer, config, persistent, nullptr, "/home/u", "/tmp/cnm-test/images", {}, &history,
              "/home/u/.config/quickshell/ii", notes} {
        config.root() = json::parse(R"({"crosshair": {"code": "0;P;d;1;0l;10;0o;2;1b;0"},
                                        "screenRecord": {"savePath": "/home/u/Videos"},
                                        "resources": {"historyLength": 60}})");
        persistent.root() = json::parse(R"({"overlay": {
            "volumeMixer": {"x": 72, "y": 276, "width": 350, "height": 600, "tabIndex": 0},
            "resources": {"tabIndex": 0}, "notes": {}, "recorder": {}, "crosshair": {}}})");
        env.testSpawn = [this](const std::vector<std::string>& argv) { spawned.push_back(argv); };
        host.closeOverlay = [this] { ++closes; };
    }
};

// ------------------------------------------------------------------ crosshair

void testCrosshair() {
    const CrosshairSpec d = parseCrosshairCode("");
    CHECK(d.outline && d.innerLines && d.outerLines && !d.centerDot);
    CHECK(crosshairColorHex(d) == "#FFFFFF");

    // The user's code: center dot on, inner lines 10 long, outer lines off.
    const CrosshairSpec s = parseCrosshairCode("0;P;d;1;0l;10;0o;2;1b;0");
    CHECK(s.centerDot);
    CHECK(s.innerLineLength == 10 && s.innerLineVerticalLength == 10);
    CHECK(s.innerLineOffset == 2);
    CHECK(!s.outerLines);
    CHECK(crosshairImplicitSize(s) == 32);

    Env e;
    CrosshairWidget w(e.env, e.host);
    CHECK(w.clickthrough());
    CHECK(!w.traits().resizable && !w.traits().fancyBorders);
    CHECK(w.minimumWidth() == 32);
    OverlayFrame f;
    f.content = {835, 490, 250, 100};
    w.frame = f;
    CHECK_RECT(w.contentItem(f), 944, 524, 32, 32);
    // Dump: the dot at 958,538 4x4 and the first inner line at 963,538 12x4
    // (border 1 included), relative to the 944,524 content item.
    const std::vector<CrosshairRect> rects = crosshairRects(s);
    CHECK(rects.size() == 5);  // dot + 4 inner lines
    if (rects.size() == 5) {
        CHECK_RECT(rects[0].rect, 14, 14, 4, 4);
        CHECK_RECT(rects[1].rect, 19, 14, 12, 4);
        CHECK(rects[1].borderWidth == 1);
    }
}

// ------------------------------------------------------------------ recorder

void testRecorder() {
    Env e;
    RecorderWidget w(e.env, e.host, "/home/u/.config/quickshell/ii");
    OverlayFrame f;
    f.content = {94, 129, 350, 130};
    w.frame = f;
    const RecorderWidget::Layout l = w.layout(f);
    CHECK_RECT(l.column, 122, 138, 294, 112);
    CHECK_RECT(l.buttons[0], 122, 138, 66, 66);
    CHECK_RECT(l.buttons[1], 198, 138, 66, 66);
    // Qt measures "Open recordings folder" 159.97 px, Pango 160.22: the
    // button's cell() width lands on 203 instead of 202.
    CHECK(near(l.folderButton.x, 168) && near(l.folderButton.y, 214) && near(l.folderButton.h, 36));
    CHECK(l.folderButton.w >= 202 && l.folderButton.w <= 203);

    CHECK((w.command(0) == std::vector<std::string>{selfExecutable(), "region", "screenshot"}));
    CHECK((w.command(2) == std::vector<std::string>{selfExecutable(), "region", "recordWithSound"}));
    CHECK((w.command(1) == std::vector<std::string>{"bash", "-c", "grim - | wl-copy"}));
    CHECK(w.command(3)[0] == "/home/u/.config/quickshell/ii/scripts/videos/record.sh");
    CHECK((w.command(4) == std::vector<std::string>{"xdg-open", "file:///home/u/Videos"}));

    // A click closes the overlay first, then runs the command.
    const Rect b = l.buttons[1];
    w.contentHover(b.cx(), b.cy(), true);
    CHECK(w.contentPress(b.cx(), b.cy(), kLeft));
    w.contentRelease(b.cx(), b.cy(), kLeft);
    CHECK(e.closes == 1);
    CHECK(e.spawned.size() == 1 && e.spawned[0] == w.command(1));
    const std::optional<OverlayToolTip> tip = w.contentToolTip();
    CHECK(tip && !tip->text.empty());
}

// ------------------------------------------------------------------ resources

void testResources() {
    CHECK(jsToFixed(16.25, 1) == "16.3");
    CHECK(jsToFixed(1.005, 2) == "1.00");
    CHECK(jsToFixed(std::nan(""), 1) == "NaN");
    CHECK(jsToFixed(0, 1) == "0.0");
    CHECK(kbToGbString(16 * 1024 * 1024) == "16.0 GB");

    ResourceHistory h;
    ResourceUsage u;
    for (int i = 0; i < 5; ++i) {
        u.cpuUsage = i / 10.0;
        h.push(u, 3);
    }
    CHECK(h.cpu.size() == 3 && near(h.cpu.front(), 0.2) && near(h.cpu.back(), 0.4));

    Env e;
    ResourcesWidget w(e.env, e.host);
    CHECK(w.percentText() == "NaN%");
    u.cpuUsage = 0.163;
    e.history.push(u, 60);
    CHECK(w.percentText() == "16.3%");
    OverlayFrame f;
    f.content = {1542, 847, 350, 200};
    w.frame = f;
    const ResourcesWidget::Layout l = w.layout(f);
    CHECK_RECT(l.tabs.bar, 1546, 851, 342, 42);
    CHECK_RECT(l.summary, 1554, 909, 326, 126);
    CHECK(near(l.graph.y, 909) && near(l.graph.h, 126) && near(l.graph.right(), 1880));
    CHECK(near(l.of.y, l.percent.bottom() + 2));

    // Tabs click on press; the index persists; a wheel step moves along.
    const Rect ram = l.tabs.buttons[1].rect;
    CHECK(w.contentPress(ram.cx(), ram.cy(), kLeft));
    w.contentRelease(ram.cx(), ram.cy(), kLeft);
    CHECK(w.tabIndex() == 1);
    CHECK(e.persistent.find("overlay.resources.tabIndex")->get<int>() == 1);
    CHECK(w.contentWheel(ram.cx(), ram.cy(), -1, true));
    CHECK(w.tabIndex() == 2);
}

// ------------------------------------------------------------------ notes

std::string readFile(const fs::path& p) {
    std::ifstream in(p);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

void testNotes() {
    const std::vector<NotesBullet> b = parseNotesBullets("hello\n- 4x Slab\r\n-1x nope\n  - 1x Boat\n- ");
    CHECK(b.size() == 2);
    if (b.size() == 2) {
        CHECK(b[0].content == "4x Slab");
        CHECK(b[0].start == 6);
        CHECK(b[1].content == "1x Boat");
    }
    CHECK(parseNotesBullets("").empty());

    const fs::path dir = fs::temp_directory_path() / "cnm-notes-test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const fs::path file = dir / "notes.txt";
    {
        std::ofstream(file) << "a\n- copy me\n";
    }
    using namespace std::chrono_literals;
    {
        Env e(file);
        NotesWidget w(e.env, e.host);
        OverlayFrame f;
        f.content = {1455, 142, 424, 308};
        w.frame = f;
        CHECK(w.text() == "a\n- copy me\n");
        CHECK(w.lineSpacing() == 19);  // QFontMetrics: round(ascent) + round(descent) + leading
        cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 4, 4);
        cairo_t* cr = cairo_create(s);
        w.drawContent(cr, f, true);
        cairo_destroy(cr);
        cairo_surface_destroy(s);
        CHECK(w.statusText().find("Saved") == 0);

        // Typing at the end: "Saving..." until the 500 ms debounce fires.
        w.focusChanged(true);
        const NotesWidget::Layout l = w.layout(f);
        w.contentPress(l.view.x + 30, l.view.bottom() - 5, kLeft);
        w.contentRelease(l.view.x + 30, l.view.bottom() - 5, kLeft);
        CHECK(w.editorFocused());
        CHECK(w.cursor() == w.text().size());
        w.key('x', "x", {});
        CHECK(w.text() == "a\n- copy me\nx");
        CHECK(w.saving() && w.statusText() == "Saving...");
        CHECK(readFile(file) == "a\n- copy me\n");
        w.tick(Clock::now() + 600ms);
        CHECK(!w.saving());
        CHECK(readFile(file) == "a\n- copy me\nx");

        // Undo restores the text (and saves again after the debounce).
        KeyModifiers ctrl;
        ctrl.ctrl = true;
        w.key('z', "z", ctrl);
        CHECK(w.text() == "a\n- copy me\n");
        w.key('x', "x", {});
        w.key('y', "y", {});
        // The pending save is flushed when the widget goes away.
    }
    CHECK(readFile(file) == "a\n- copy me\nxy");
    fs::remove_all(dir);
}

// ------------------------------------------------------------------ volume mixer

const char* kPactlList = R"({
 "sinks": [{"index": 51, "name": "alsa_output.hdmi", "description": "Graphics Card HDMI [LG ULTRAGEAR]",
            "properties": {"node.nick": "LG ULTRAGEAR", "device.class": "sound"}},
           {"index": 52, "name": "alsa_output.analog", "description": "Speakers", "properties": {}}],
 "sources": [{"index": 53, "name": "alsa_output.hdmi.monitor", "description": "Monitor of HDMI",
              "properties": {"device.class": "monitor"}},
             {"index": 35, "name": "alsa_input.usb", "description": "USB PnP Audio Device Mono",
              "properties": {"node.nick": "USB PnP Audio Device", "device.class": "sound"}}],
 "sink_inputs": [{"index": 80, "mute": false,
                  "volume": {"front-left": {"value": 65536}, "front-right": {"value": 32768}},
                  "properties": {"application.icon-name": "helium", "application.name": "Helium",
                                 "media.name": "Playback", "node.name": "Helium"}}],
 "source_outputs": [{"index": 64, "mute": true, "volume": {"mono": {"value": 65536}},
                     "properties": {"node.name": "gsr-default_output", "media.name": "gsr-default_output",
                                    "application.name": "gsr-default_output"}},
                    {"index": 66, "mute": false, "volume": {"mono": {"value": 0}},
                     "properties": {"node.name": "bare", "node.description": "Described"}}]
})";
const char* kPactlInfo = R"({"default_sink_name": "alsa_output.hdmi", "default_source_name": "alsa_input.usb"})";

void testMixerData() {
    const MixerData d = parseMixerData(kPactlList, kPactlInfo);
    CHECK(d.devices[0].size() == 2 && d.devices[1].size() == 1);  // the monitor is no node
    CHECK(d.devices[0][0].friendly == "LG ULTRAGEAR");
    CHECK(d.devices[0][1].friendly == "Speakers");
    CHECK(d.devices[1][0].friendly == "USB PnP Audio Device");
    CHECK(d.currentDevice(0) == 0 && d.currentDevice(1) == 0);
    CHECK(d.streams[0].size() == 1 && d.streams[1].size() == 2);
    if (d.streams[0].size() == 1) {
        CHECK(d.streams[0][0].index == 80);
        CHECK(near(d.streams[0][0].volume, 0.75));
        CHECK(mixerEntryText(d.streams[0][0]) == "Helium \u2022 Playback");
        CHECK(d.streams[0][0].iconName == "helium");
    }
    if (d.streams[1].size() == 2) {
        CHECK(d.streams[1][0].muted);
        CHECK(mixerEntryText(d.streams[1][0]) == "gsr-default_output \u2022 gsr-default_output");
        CHECK(mixerEntryText(d.streams[1][1]) == "Described");  // no application.name, no media.name
    }
    const MixerData empty = parseMixerData("not json", "");
    CHECK(empty.devices[0].empty() && empty.currentDevice(0) == -1);
}

void testMixerWidget() {
    Env e;
    VolumeMixerWidget w(e.env, e.host);
    CHECK(w.data().streams[0].empty());  // tests never run pactl
    w.setData(parseMixerData(kPactlList, kPactlInfo));
    OverlayFrame f;
    f.content = {86, 325, 350, 600};
    w.frame = f;
    VolumeMixerWidget::Layout l = w.layout(f);
    CHECK_RECT(l.tabs.bar, 92, 331, 338, 42);
    CHECK_RECT(l.page, 104, 393, 314, 514);
    CHECK_RECT(l.list, 81, 371, 360, 490);
    CHECK_RECT(l.combo, 104, 861, 314, 40);
    CHECK(l.entries.size() == 1);
    if (l.entries.size() == 1) {
        CHECK_RECT(l.entries[0].row, 101, 385, 320, 60);
        CHECK_RECT(l.entries[0].icon, 101, 397, 36, 36);
        CHECK_RECT(l.entries[0].text, 143, 385, 278, 19);
        CHECK_RECT(l.entries[0].slider, 143, 400, 278, 45);
    }

    // Clicking the icon toggles the mute; the tooltip follows it.
    const Rect icon = l.entries[0].icon;
    w.contentHover(icon.cx(), icon.cy(), true);
    std::optional<OverlayToolTip> tip = w.contentToolTip();
    CHECK(tip && tip->text == "Click to mute");
    w.contentPress(icon.cx(), icon.cy(), kLeft);
    w.contentRelease(icon.cx(), icon.cy(), kLeft);
    CHECK(!e.spawned.empty() && e.spawned.back() ==
                                    (std::vector<std::string>{"pactl", "set-sink-input-mute", "80", "1"}));
    tip = w.contentToolTip();
    CHECK(tip && tip->text == "Click to unmute");

    // Dragging the slider: one pactl per percent, the full raw value.
    const Rect slider = l.entries[0].slider;
    e.spawned.clear();
    w.contentPress(slider.x + 4 + 0.75 + (slider.w - 8 - 1.5) * 0.5, slider.cy(), kLeft);
    w.contentMotion(slider.x + 4 + 0.75 + (slider.w - 8 - 1.5) * 0.5 + 0.1, slider.cy());
    w.contentRelease(slider.x + 4 + 0.75 + (slider.w - 8 - 1.5) * 0.5, slider.cy(), kLeft);
    CHECK(e.spawned.size() == 1);
    CHECK(!e.spawned.empty() && e.spawned[0] ==
                                    (std::vector<std::string>{"pactl", "set-sink-input-volume", "80", "32768"}));
    CHECK(near(w.data().streams[0][0].volume, 0.5));

    // The combo box opens its popup below; an item sets the default device.
    e.spawned.clear();
    w.contentPress(l.combo.cx(), l.combo.cy(), kLeft);
    w.contentRelease(l.combo.cx(), l.combo.cy(), kLeft);
    CHECK(w.popupOpen());
    const std::optional<Rect> popup = w.popupRect();
    CHECK(popup && same(*popup, 104, 905, 314, 2 * 40 + 2 + 16));
    const Rect item = w.popupItemRect(1);
    CHECK_RECT(item, 112, 955, 298, 40);
    w.contentPress(item.cx(), item.cy(), kLeft);
    w.contentRelease(item.cx(), item.cy(), kLeft);
    CHECK(!w.popupOpen());
    CHECK(!e.spawned.empty() && e.spawned.back() ==
                                    (std::vector<std::string>{"pactl", "set-default-sink", "alsa_output.analog"}));
    CHECK(w.data().currentDevice(0) == 1);
    // A press elsewhere closes it.
    w.contentPress(l.combo.cx(), l.combo.cy(), kLeft);
    w.contentRelease(l.combo.cx(), l.combo.cy(), kLeft);
    CHECK(w.popupOpen());
    w.pressedElsewhere();
    CHECK(!w.popupOpen());

    // Tabs: the Input page, persisted; source outputs use their commands.
    const Rect input = l.tabs.buttons[1].rect;
    w.contentPress(input.cx(), input.cy(), kLeft);
    w.contentRelease(input.cx(), input.cy(), kLeft);
    CHECK(w.tabIndex() == 1);
    CHECK(e.persistent.find("overlay.volumeMixer.tabIndex")->get<int>() == 1);
    l = w.layout(f);
    CHECK(l.entries.size() == 2);
    if (l.entries.size() == 2) {
        CHECK_RECT(l.entries[1].row, 101, 449, 320, 60);
        const Rect icon2 = l.entries[0].icon;
        w.contentPress(icon2.cx(), icon2.cy(), kLeft);
        w.contentRelease(icon2.cx(), icon2.cy(), kLeft);
        CHECK(e.spawned.back() == (std::vector<std::string>{"pactl", "set-source-output-mute", "64", "0"}));
    }

    // Many streams scroll; the list clamps.
    MixerData many = parseMixerData(kPactlList, kPactlInfo);
    for (int i = 0; i < 12; ++i) many.streams[1].push_back(many.streams[1][0]);
    w.setData(many);
    l = w.layout(f);
    const double total = 14 * 60 + 13 * 4 + 14 + 12;
    CHECK(w.contentWheel(l.list.cx(), l.list.cy(), -100, true));
    CHECK(near(w.scroll(), total - 490));
    CHECK(w.contentWheel(l.list.cx(), l.list.cy(), 100, true));
    CHECK(near(w.scroll(), 0));

    // Drawing runs (placeholder included) without a pactl.
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 500, 1000);
    cairo_t* cr = cairo_create(s);
    w.drawContent(cr, f, true);
    w.setData({});
    w.drawContent(cr, f, true);
    cairo_destroy(cr);
    cairo_surface_destroy(s);
}

// ------------------------------------------------------------------ icons

void testAppIcons() {
    const fs::path root = fs::temp_directory_path() / "cnm-icons-test";
    fs::remove_all(root);
    const fs::path data = root / "share";
    fs::create_directories(data / "applications");
    fs::create_directories(data / "icons/hicolor/48x48/apps");
    fs::create_directories(data / "icons/hicolor/256x256/apps");
    fs::create_directories(data / "icons/mytheme/apps/48");
    std::ofstream(data / "icons/hicolor/index.theme")
        << "[Icon Theme]\nName=Hicolor\nDirectories=48x48/apps,256x256/apps\n"
           "[48x48/apps]\nSize=48\nType=Threshold\n[256x256/apps]\nSize=256\nType=Threshold\n";
    std::ofstream(data / "icons/mytheme/index.theme")
        << "[Icon Theme]\nName=Mine\nInherits=hicolor\nDirectories=apps/48\n[apps/48]\nSize=48\nType=Fixed\n";
    const auto png = [](const fs::path& p, int size) {
        cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
        cairo_surface_write_to_png(s, p.c_str());
        cairo_surface_destroy(s);
    };
    png(data / "icons/hicolor/48x48/apps/helium.png", 48);
    png(data / "icons/hicolor/256x256/apps/helium.png", 256);
    png(data / "icons/mytheme/apps/48/foot.png", 48);
    png(data / "icons/hicolor/48x48/apps/image-missing.png", 48);
    std::ofstream(data / "applications/org.example.Thing.desktop")
        << "[Desktop Entry]\nName=Thing App\nIcon=foot\nStartupWMClass=thingy\n";
    std::ofstream(data / "applications/org.hidden.One.desktop")
        << "[Desktop Entry]\nName=Hiddn\nIcon=foot\nNoDisplay=true\n";
    std::ofstream(root / "real.desktop") << "[Desktop Entry]\nName=Linked\nIcon=helium\n";
    fs::create_symlink(root / "real.desktop", data / "applications/org.linked.App.desktop");

    AppIconResolver r({data}, root, "mytheme");
    CHECK(r.iconExists("helium"));     // inherited hicolor
    CHECK(r.iconExists("foot"));
    CHECK(!r.iconExists("nothing"));
    CHECK(r.iconPath("helium", 36)->filename() == "helium.png");
    CHECK(r.iconPath("helium", 36)->parent_path().parent_path().filename() == "48x48");
    CHECK(r.iconPath("helium", 200)->parent_path().parent_path().filename() == "256x256");
    CHECK(r.guessIcon("org.example.Thing") == "foot");  // desktop entry id
    CHECK(r.guessIcon("footclient") == "foot");        // substitution
    CHECK(r.guessIcon("steam_app_42") == "steam_icon_42");
    CHECK(r.guessIcon("Helium") == "helium");          // lowercased
    CHECK(r.guessIcon("thingy") == "foot");            // heuristic: StartupWMClass
    CHECK(r.guessIcon("zzz") == "application-x-executable");
    CHECK(r.iconExists("helium-beta-2"));              // cut at its dashes
    CHECK(r.guessIcon("Helium Browser") == "helium-browser");
    CHECK(r.guessIcon("thng") == "foot");              // fuzzy, by name
    CHECK(r.guessIcon("org.linked.App") == "helium");  // a symlink's own name counts
    CHECK(r.guessIcon("hiddn") == "application-x-executable");  // NoDisplay: not searched
    CHECK(r.guessIcon("org.hidden.One") == "foot");             // but found by id
    // VolumeMixerEntry: the icon name first, then the node name.
    CHECK(r.streamIcon("helium", "x", 36)->filename() == "helium.png");
    CHECK(r.streamIcon("", "Helium", 36)->filename() == "helium.png");
    CHECK(r.streamIcon("", "zzz", 36)->filename() == "image-missing.png");
    cairo_surface_t* s = loadIconSurface(*r.iconPath("helium", 36), 36, root / "cache");
    CHECK(s && cairo_image_surface_get_width(s) == 48);
    if (s) cairo_surface_destroy(s);

    // The colour scheme of kdeglobals in SVG icons (without rsvg-convert: nothing to see).
    fs::create_directories(root / "config");
    std::ofstream(root / "config/kdeglobals") << "[Icons]\nTheme=mytheme\n[Colors:Window]\nForegroundNormal=#00ff00\n"
                                                 "BackgroundNormal=1,2,3\n[Colors:Selection]\nBackgroundNormal=#0000ff\n";
    const AppIconResolver themed = AppIconResolver::fromEnvironment(root, root / "config");
    CHECK(themed.themeName() == "mytheme");
    CHECK(themed.svgStyle().find(".ColorScheme-Text{color:#00ff00;}") != std::string::npos);
    CHECK(themed.svgStyle().find(".ColorScheme-Background{color:rgb(1,2,3);}") != std::string::npos);
    std::ofstream(root / "scheme.svg")
        << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"8\" height=\"8\"><style type=\"text/css\" id=\"current-color-scheme\">"
           ".ColorScheme-Text{color:#ff0000;}</style><path class=\"ColorScheme-Text\" style=\"fill:currentColor\" d=\"M0 0h8v8H0z\"/></svg>";
    s = loadIconSurface(root / "scheme.svg", 8, root / "cache", themed.svgStyle());
    if (s) {
        cairo_surface_flush(s);
        CHECK((*reinterpret_cast<uint32_t*>(cairo_image_surface_get_data(s)) & 0xffffff) == 0x00ff00);
        cairo_surface_destroy(s);
    }
    s = missingIconSurface(18);
    CHECK(s && cairo_image_surface_get_width(s) == 18);
    cairo_surface_destroy(s);
    fs::remove_all(root);
}

// Scores computed with the rice's fuzzysort.js.
void testFuzzy() {
    const auto is = [](const char* search, const char* target, double score) {
        const auto s = fuzzyScore(search, target);
        return s && std::abs(*s - score) < 1e-9 * std::abs(score);
    };
    CHECK(is("krita", "org.kde.krita ", -4.525591715976331));
    CHECK(is("mail", "Thunderbird Mail ", -6.622145328719723));
    CHECK(is("fox", "firefox ", -322.75));
    CHECK(is("lbo", "libreoffice-base ", -37014));
    CHECK(is("ff", "firefox ", -19006));
    CHECK(is("code oss", "Code - OSS ", -3.825055363321799));
    CHECK(is("b a", "ab ", -104));
    CHECK(is("prism la", "Prism Launcher ", -3.500828402366864));
    CHECK(!fuzzyScore("nope", "firefox ") && !fuzzyScore("", "x") && !fuzzyScore("x", "") && !fuzzyScore("  ", "x"));
    CHECK(fuzzyBest("fire", {"campfire ", "firefox ", "fir tree "}) == 1);
    CHECK(fuzzyBest("zz", {"a ", "b "}) == -1 && fuzzyBest("a", {}) == -1);
}

void testShape() {
    CHECK(!materialShapeCubics(MaterialShapeKind::Cookie7Sided).empty());
    // Normalized into the unit square.
    double minX = 1, minY = 1, maxX = 0, maxY = 0;
    for (const ShapeCubic& c : materialShapeCubics(MaterialShapeKind::Cookie7Sided)) {
        for (int i = 0; i < 8; i += 2) {
            minX = std::min(minX, c[i]);
            maxX = std::max(maxX, c[i]);
            minY = std::min(minY, c[i + 1]);
            maxY = std::max(maxY, c[i + 1]);
        }
    }
    CHECK(minX >= -0.01 && minY >= -0.01 && maxX <= 1.01 && maxY <= 1.01);
}

}  // namespace

int main() {
    testCrosshair();
    testRecorder();
    testResources();
    testNotes();
    testMixerData();
    testMixerWidget();
    testAppIcons();
    testFuzzy();
    testShape();
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "overlay widgets: all checks passed\n";
    return 0;
}
