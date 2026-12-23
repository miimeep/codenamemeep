// The dock, the background widgets, the weather service's parsing and the
// waffle family's panels (taskbar, Start, action centre, notification
// centre): their models, layouts, input and a draw of each on an image
// surface (written as PNGs to $PANELS_TEST_PNG_DIR when set).
#include <poll.h>
#include <fstream>
#include <cairo/cairo.h>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include <unistd.h>

#include "overview/overview.h"
#include "background/widgets.h"
#include "bar/layout.h"
#include "dock/dock.h"
#include "foundation/i18n.h"
#include "foundation/store.h"
#include "foundation/theme.h"
#include "services/weather.h"
#include "ui/paint.h"
#include "ui/shapes.h"
#include "waffle/actioncenter.h"
#include "waffle/kit.h"
#include "waffle/notificationcenter.h"
#include "waffle/startmenu.h"
#include "waffle/taskbar.h"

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
    } while (0)

using Clock = std::chrono::steady_clock;

struct Fixture {
    fs::path dir = [] {
        char name[] = "/tmp/codenamemeep-panels-XXXXXX";
        return fs::path(mkdtemp(name));
    }();
    Theme theme;
    Translation translation;
    SettingsStore config;
    TextMeasurer measurer;
    std::unique_ptr<WaffleKit> kit;

    Fixture() {
        const fs::path data = fs::path(CODENAMEME_SOURCE_ROOT) / "data";
        config.load(dir / "config.json", data / "config.default.json");
        kit = std::make_unique<WaffleKit>(theme, measurer, translation, config,
                                          fs::path(CODENAMEME_SOURCE_ROOT) / "assets" / "icons",
                                          [](const std::string&, int) -> cairo_surface_t* { return nullptr; });
    }
    ~Fixture() {
        kit.reset();
        fs::remove_all(dir);  // made by this fixture
    }
};

// Draws `view` at `w` x `h` until its animations settle; returns whether
// anything was painted.
bool render(PanelView& view, int w, int h, const char* name) {
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    view.setSize(w, h);
    auto now = Clock::now();
    for (int i = 0; i < 60; ++i) {
        cairo_t* cr = cairo_create(surface);
        cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
        cairo_paint(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        view.draw(cr, now);
        cairo_destroy(cr);
        if (view.timeoutMs(now) != 0) break;
        now += std::chrono::milliseconds(16);
    }
    cairo_surface_flush(surface);
    bool painted = false;
    const unsigned char* data = cairo_image_surface_get_data(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    for (int y = 0; y < h && !painted; ++y) {
        const auto* row = reinterpret_cast<const uint32_t*>(data + y * stride);
        for (int x = 0; x < w; ++x) {
            if (row[x] >> 24) {
                painted = true;
                break;
            }
        }
    }
    if (const char* out = std::getenv("PANELS_TEST_PNG_DIR")) {
        cairo_surface_write_to_png(surface, (fs::path(out) / (std::string(name) + ".png")).c_str());
    }
    cairo_surface_destroy(surface);
    return painted;
}

void testWeather() {
    CHECK(weatherCityPath("New York") == "New+York");
    CHECK(weatherCityPath("a/b?c#d").find('/') == std::string::npos);
    CHECK(weatherSymbol("113") == "clear_day");
    CHECK(weatherSymbol("999") == "cloud");
    const auto d = parseWeatherJson(R"({"current_condition":[{"temp_C":"7","temp_F":"45","weatherCode":"116",
        "humidity":"81","FeelsLikeC":"5"}],"nearest_area":[{"areaName":[{"value":"Somewhere"}]}],
        "weather":[{"astronomy":[{"sunrise":"07:01 AM","sunset":"04:12 PM"}]}]})", false, "12:00");
    CHECK(d && d->valid && d->temp == "7°C" && d->wCode == "116" && d->city == "Somewhere" && d->humidity == "81%");
    CHECK(d && d->sunrise == "07:01 AM");
    const auto f = parseWeatherJson(R"({"current_condition":[{"temp_F":"45"}]})", true, "");
    CHECK(f && f->temp == "45°F");
    CHECK(!parseWeatherJson("<html>error</html>", false, ""));
}

void testDockModel() {
    std::vector<HyprWindow> windows = {
        {"0x1", "kitty", "a", 1, 800, 600, false},
        {"0x2", "Firefox", "b", 1, 1200, 800, false},
        {"0x3", "kitty", "c", 2, 800, 600, false},
        {"0x4", "steam_app_1", "d", 3, 100, 100, false},
    };
    const auto apps = taskbarApps({"org.kde.dolphin", "Kitty"}, {"^steam_app_.*"}, windows, "0x3");
    // The pinned ones first (lower case), the separator, then the rest by window order.
    CHECK(apps.size() == 4);
    CHECK(apps.size() == 4 && apps[0].appId == "org.kde.dolphin" && apps[0].pinned && apps[0].windows.empty());
    CHECK(apps.size() == 4 && apps[1].appId == "kitty" && apps[1].windows.size() == 2);
    CHECK(apps.size() == 4 && apps[1].windows.size() == 2 && apps[1].windows[1].active && !apps[1].windows[0].active);
    CHECK(apps.size() == 4 && apps[2].separator);
    CHECK(apps.size() == 4 && apps[3].appId == "firefox" && !apps[3].pinned);
    // Nothing pinned: no separator.
    const auto unpinned = taskbarApps({}, {}, windows, "");
    CHECK(std::none_of(unpinned.begin(), unpinned.end(), [](const TaskbarApp& a) { return a.separator; }));
}

void testDockView(Fixture& f) {
    DockView::Env env{f.theme, f.measurer, f.translation, {}, {}, {}, {}, {}, {}, {}};
    std::vector<std::string> launched;
    env.loadIcon = [](const std::string&, int) -> cairo_surface_t* { return nullptr; };
    env.launch = [&](const std::string& id) { launched.push_back(id); };
    DockConfig config = DockConfig::read(f.config);
    DockView view(std::move(env), config, true, 1);
    view.setScreenWidth(1920);
    view.setApps(taskbarApps({"kitty"}, {}, {}, ""));
    const PanelLayer pinned = view.layer();
    CHECK(pinned.exclusiveZone > 0);
    CHECK(pinned.width > 0 && pinned.width < 1920);  // only as wide as the dock
    CHECK(render(view, pinned.width, pinned.height, "dock"));
    view.setPinned(false);
    CHECK(view.layer().exclusiveZone <= 0);
}

void testWidgets(Fixture& f) {
    const auto h = ClockWidgetView::handsAt(3, 30, 15);
    CHECK(std::abs(h.hourDegrees - (-90 + 30 * 3.5)) < 1e-9);
    CHECK(std::abs(h.minuteDegrees - (-90 + 6 * 30)) < 1e-9);
    CHECK(std::abs(h.secondDegrees - (6 * 15 + 90)) < 1e-9);
    const auto region = parseRegionJson(R"({"center_x": 640.5, "center_y": 300, "dominant_color": "#336699"})");
    CHECK(region && region->centerX == 640.5 && region->centerY == 300 && region->dominant);
    CHECK(!parseRegionJson("not json"));
    const Color light = colorWithLightness(Color{0.2, 0.4, 0.6, 1}, 0.9);
    CHECK(light.r > 0.7 && light.g > 0.7 && light.b > 0.7);
    // The cookie outlines are cached and closed.
    const auto& twelve = cookieCubics(12);
    CHECK(!twelve.empty() && &twelve == &cookieCubics(12));
    CHECK(!cookieCubics(4).empty() && !cookieCubics(0).empty() && !cookieCubics(20).empty());

    ClockWidgetConfig clock = ClockWidgetConfig::read(f.config);
    clock.placement = "free";
    BackgroundWidgetView::Env env{f.theme, f.measurer, f.translation, {}};
    double savedX = -1;
    env.savePosition = [&](double x, double) { savedX = x; };
    ClockWidgetView view(std::move(env), clock);
    view.setScreen(1920, 1080);
    const PanelLayer layer = view.layer();
    CHECK(layer.layer == PanelLayer::Layer::Bottom);  // the background layer, under windows
    CHECK(layer.width > 0 && layer.width < 1920 && layer.height < 1080);
    CHECK(render(view, layer.width, layer.height, "clock-widget"));
    // Dragging a free widget saves its place.
    view.press(layer.width / 2.0, layer.height / 2.0, BTN_LEFT);
    view.pointerMotion(layer.width / 2.0 + 40, layer.height / 2.0);
    view.release(layer.width / 2.0 + 40, layer.height / 2.0, BTN_LEFT);
    CHECK(savedX >= 0);

    WeatherWidgetConfig weather = WeatherWidgetConfig::read(f.config);
    weather.placement = "free";
    WeatherWidgetView wview(BackgroundWidgetView::Env{f.theme, f.measurer, f.translation, {}}, weather);
    wview.setScreen(1920, 1080);
    wview.setWeather("7°C", "partly_cloudy_day");
    const PanelLayer wl = wview.layer();
    CHECK(render(wview, wl.width, wl.height, "weather-widget"));
}

void testWaffleIcons() {
    NetworkInfo n;
    n.ethernet = true;
    CHECK(waffleInternetIcon(n) == "ethernet");
    n = NetworkInfo{false, true, "connected", 80};
    CHECK(waffleInternetIcon(n) == "wifi-1");
    n.strength = 30;
    CHECK(waffleInternetIcon(n) == "wifi-3");
    n.wifiStatus = "disabled";
    n.wifiEnabled = false;
    CHECK(waffleInternetIcon(n) == "wifi-off");
    AudioInfo a;
    a.sinkMuted = true;
    CHECK(waffleVolumeIcon(a) == "speaker-mute");
    a.sinkMuted = false;
    a.sinkVolume = 0;
    CHECK(waffleVolumeIcon(a) == "speaker-none");
    a.sinkVolume = 0.3;
    CHECK(waffleVolumeIcon(a) == "speaker-1");
    a.sinkVolume = 0.8;
    CHECK(waffleVolumeIcon(a) == "speaker");
    BatteryInfo b;
    b.available = true;
    b.percentage = 0.55;
    CHECK(waffleBatteryLevelIcon(b) == "battery-6");
    CHECK(waffleBatteryIcon(b) == "battery-0");
    b.percentage = 0.95;
    CHECK(waffleBatteryLevelIcon(b) == "battery-full");
    b.charging = true;
    CHECK(waffleBatteryIcon(b) == "battery-charge");

    WaffleToggleState s;
    s.bluetooth = {true, true, true};
    CHECK(waffleToggleLook("bluetooth", s).icon == "bluetooth-connected" && waffleToggleLook("bluetooth", s).hasMenu);
    CHECK(waffleToggleLook("darkMode", s).icon == "dark-theme" && !waffleToggleLook("darkMode", s).hasMenu);
    s.silent = true;
    CHECK(waffleToggleLook("notifications", s).icon == "alert-snooze");
    s.powerProfile = "power-saver";
    CHECK(waffleToggleLook("powerProfile", s).icon == "leaf-two");
    // Every icon the toggles name is bundled.
    for (const std::string type : {"antiFlashbang", "bluetooth", "cloudflareWarp", "colorPicker", "darkMode", "easyEffects",
                                   "gameMode", "idleInhibitor", "mic", "musicRecognition", "network", "nightLight",
                                   "notifications", "onScreenKeyboard", "powerProfile", "screenSnip"}) {
        const std::string icon = waffleToggleLook(type, s).icon;
        const bool found = fs::exists(fs::path(CODENAMEME_SOURCE_ROOT) / "assets/icons/fluent" / (icon + ".svg"));
        if (!found) std::cerr << "  missing fluent icon " << icon << '\n';
        CHECK(found);
    }
}

void testCalendar() {
    std::tm today{};
    today.tm_year = 2026 - 1900;
    today.tm_mon = 11;
    today.tm_mday = 22;
    // December 2026 starts on a Tuesday.
    const auto monday = waffleCalendarMonth(2026, 12, 1, today);
    CHECK(monday.size() == 42);
    CHECK(monday[0].month == 11 && monday[0].day == 30 && !monday[0].inMonth);
    CHECK(monday[1].month == 12 && monday[1].day == 1 && monday[1].inMonth);
    CHECK(monday[22].day == 22 && monday[22].today);
    const auto sunday = waffleCalendarMonth(2026, 12, 0, today);
    CHECK(sunday[0].day == 29 && sunday[2].day == 1);
    CHECK(std::count_if(sunday.begin(), sunday.end(), [](const WaffleCalendarDay& d) { return d.today; }) == 1);
}

void testTaskbar(Fixture& f) {
    int start = 0, actionCenter = 0, notificationCenter = 0, overview = 0;
    std::vector<std::string> focused, launched, pins;
    WaffleBarView::Env env;
    env.toggleStart = [&] { ++start; };
    env.toggleActionCenter = [&] { ++actionCenter; };
    env.toggleNotificationCenter = [&] { ++notificationCenter; };
    env.toggleOverview = [&] { ++overview; };
    env.focusWindow = [&](const std::string& a) { focused.push_back(a); };
    env.togglePin = [&](const std::string& id) { pins.push_back(id); };
    env.appInfo = [&](const std::string& id) {
        WaffleAppInfo info;
        info.name = id == "kitty" ? "Kitty" : id;
        info.launch = [&launched, id] { launched.push_back(id); };
        return info;
    };
    WaffleBarView bar(*f.kit, std::move(env));
    WaffleBarState state;
    state.time = "12:34";
    state.date = "Tue, 22/12";
    state.network = NetworkInfo{false, true, "connected", 80};
    state.audio.sinkVolume = 0.5;
    state.battery.available = true;
    state.battery.percentage = 0.7;
    state.apps = taskbarApps({"org.kde.dolphin"}, {}, {{"0x1", "kitty", "shell", 1, 800, 600, false}}, "0x1");
    state.apps.erase(std::remove_if(state.apps.begin(), state.apps.end(), [](const TaskbarApp& a) { return a.separator; }),
                     state.apps.end());
    bar.setState(state);
    PanelLayer layer = bar.layer();
    CHECK(layer.height == WaffleBarView::kBarHeight && layer.exclusiveZone == WaffleBarView::kBarHeight);
    CHECK((layer.anchor & 2u) != 0);  // waffles.bar.bottom
    CHECK(render(bar, 1920, layer.height, "waffle-taskbar"));
    // The centred row: Start, Search, Task View, then the tasks.
    const Rect startRect = bar.partRect(WaffleBarView::Part::Start, -1);
    CHECK(startRect.w == 44 && std::abs(startRect.x - (1920 - (44 * 3 + 44 * 2)) / 2.0) <= 1);
    const auto click = [&](const Rect& r, uint32_t button) {
        bar.pointerMotion(r.cx(), r.cy());
        bar.press(r.cx(), r.cy(), button);
        bar.release(r.cx(), r.cy(), button);
    };
    click(startRect, BTN_LEFT);
    CHECK(start == 1);
    click(bar.partRect(WaffleBarView::Part::System, -1), BTN_LEFT);
    CHECK(actionCenter == 1);
    click(bar.partRect(WaffleBarView::Part::Widgets, -1), BTN_LEFT);
    CHECK(actionCenter == 2);
    click(bar.partRect(WaffleBarView::Part::Time, -1), BTN_LEFT);
    CHECK(notificationCenter == 1);
    click(bar.partRect(WaffleBarView::Part::TaskView, -1), BTN_LEFT);
    CHECK(overview == 1);
    // A pinned app without windows launches; one with a window is focused.
    click(bar.partRect(WaffleBarView::Part::Task, 0), BTN_LEFT);
    CHECK(launched.size() == 1 && launched[0] == "org.kde.dolphin");
    click(bar.partRect(WaffleBarView::Part::Task, 1), BTN_LEFT);
    CHECK(focused.size() == 1 && focused[0] == "0x1");
    // The right-click menu grows the surface towards the screen and grabs focus.
    click(bar.partRect(WaffleBarView::Part::Task, 1), BTN_RIGHT);
    layer = bar.layer();
    CHECK(layer.height > WaffleBarView::kBarHeight && layer.focusGrab);
    CHECK(layer.input.size() == 2);
    CHECK(render(bar, 1920, layer.height, "waffle-taskbar-menu"));
    CHECK(bar.key(XKB_KEY_Escape, "", KeyModifiers{}));
    render(bar, 1920, layer.height, "waffle-taskbar-closed");
    CHECK(bar.layer().height == WaffleBarView::kBarHeight);
    bar.setSize(1920, WaffleBarView::kBarHeight);  // the compositor's configure for the smaller size
    // Start's right-click menu.
    click(startRect, BTN_RIGHT);
    CHECK(bar.layer().focusGrab);
    bar.focusLost();
    render(bar, 1920, bar.layer().height, "waffle-taskbar-closed2");
    CHECK(!bar.layer().focusGrab);
}

void testStartMenu(Fixture& f) {
    int closed = 0;
    std::vector<std::string> launched;
    StartMenuView::Env env;
    env.apps = {{"kitty", "Kitty", "kitty", {"System", "TerminalEmulator"}},
                {"firefox", "Firefox", "firefox", {"Network", "WebBrowser"}},
                {"gimp", "GIMP", "gimp", {"Graphics"}}};
    env.pinnedStart = [] { return std::vector<std::string>{"firefox", "kitty"}; };
    env.pinnedTaskbar = [](const std::string&) { return false; };
    env.launch = [&](const std::string& id) { launched.push_back(id); };
    env.close = [&] { ++closed; };
    env.userName = "user";
    StartMenuView view(*f.kit, std::move(env));
    view.setScreenHeight(1080);
    const PanelLayer layer = view.layer();
    CHECK(layer.keyboard == PanelLayer::Keyboard::OnDemand && layer.focusGrab);
    CHECK(layer.width == static_cast<int>(view.paneWidth() + 24));
    CHECK(render(view, layer.width, layer.height, "waffle-start"));
    // The first pinned app (left top of the grid) launches.
    const double gridX = 12 + 1 + 32 + 48, gridY = 12 + 1 + 64 + 1 + 25 + 18 + 16 + 42;
    view.pointerMotion(gridX, gridY);
    view.press(gridX, gridY, BTN_LEFT);
    view.release(gridX, gridY, BTN_LEFT);
    CHECK(launched.size() == 1 && launched[0] == "firefox" && closed == 1);
    // Typing searches; Backspace edits; Escape closes.
    CHECK(view.key(0, "f", KeyModifiers{}));
    CHECK(view.query() == "f" && view.searching());
    render(view, layer.width, layer.height, "waffle-start-search");
    CHECK(view.key(XKB_KEY_BackSpace, "", KeyModifiers{}));
    CHECK(view.query().empty());
    CHECK(view.key(XKB_KEY_Escape, "", KeyModifiers{}));
    CHECK(closed == 2);
    view.beginClose();
    CHECK(!view.layer().focusGrab);
}

// Clipboard pictures: a fake `cliphist` on PATH lists two images, a text and
// a broken one; the thumbnails are decoded for Start and the overview's rows.
void testClipboardThumbnails(Fixture& f) {
    const fs::path bin = f.dir / "bin";
    fs::create_directories(bin);
    const auto picture = [&](const char* name, int w, int h) {
        cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
        cairo_t* cr = cairo_create(s);
        cairo_pattern_t* g = cairo_pattern_create_linear(0, 0, w, h);
        cairo_pattern_add_color_stop_rgb(g, 0, 0.95, 0.35, 0.3);
        cairo_pattern_add_color_stop_rgb(g, 1, 0.2, 0.4, 0.9);
        cairo_set_source(cr, g);
        cairo_paint(cr);
        cairo_pattern_destroy(g);
        cairo_destroy(cr);
        cairo_surface_write_to_png(s, (f.dir / name).c_str());
        cairo_surface_destroy(s);
    };
    picture("7.png", 800, 600);
    picture("5.png", 900, 150);
    {
        std::ofstream out(bin / "cliphist");
        out << "#!/bin/sh\n"
               "case $1 in\n"
               "list) printf '7\\t[[ binary data 12 KiB png 800x600 ]]\\n6\\tplain text\\n'\n"
               "      printf '5\\t[[ binary data 3 KiB png 900x150 ]]\\n4\\t[[ binary data 9 KiB png 64x64 ]]\\n' ;;\n"
               "decode) [ -f \"" << f.dir.string() << "/$2.png\" ] && exec cat \"" << f.dir.string() << "/$2.png\"; exit 1 ;;\n"
               "esac\n";
    }
    fs::permissions(bin / "cliphist", fs::perms::owner_all);
    const std::string oldPath = getenv("PATH") ? getenv("PATH") : "";
    setenv("PATH", (bin.string() + ":" + oldPath).c_str(), 1);

    ClipImage image;
    CHECK(parseClipImage("7\t[[ binary data 1.5 MiB png 800x600 ]]", image));
    CHECK(image.id == "7" && image.format == "png" && image.size == "1.5 MiB" && image.width == 800);
    CHECK(image.label() == "PNG \xC2\xB7 800\xC3\x97" "600 \xC2\xB7 1.5 MiB");
    CHECK(!parseClipImage("7\tplain [[ binary data ]]", image));
    CHECK(!parseClipImage("; rm -rf\t[[ binary data 1 KiB png 1x1 ]]", image));

    LauncherEnv env;
    env.spawn = [](const std::vector<std::string>&, const std::string&) {};
    env.userActions = f.dir / "none";
    env.emojiScript = f.dir / "none.sh";
    LauncherSearch* search = nullptr;
    const auto pump = [](PanelView& view) {
        for (int i = 0; i < 100; ++i) {
            std::vector<pollfd> fds;
            view.appendPollFds(fds);
            bool waiting = false;
            for (const pollfd& p : fds) waiting = waiting || p.fd >= 0;
            if (!waiting) break;
            poll(fds.data(), fds.size(), 50);
            view.dispatch(fds, 0, Clock::now());
        }
    };
    StartMenuView::Env start;
    start.makeSearch = [&] {
        auto s = std::make_unique<LauncherSearch>(LauncherConfig{}, env);
        search = s.get();
        return s;
    };
    start.pinnedStart = [] { return std::vector<std::string>{}; };
    start.pinnedTaskbar = [](const std::string&) { return false; };
    start.close = [] {};
    start.initialQuery = ";";
    StartMenuView view(*f.kit, std::move(start));
    view.setScreenHeight(1080);
    const PanelLayer layer = view.layer();
    render(view, layer.width, layer.height, "waffle-clipboard");
    pump(view);  // `cliphist list`
    render(view, layer.width, layer.height, "waffle-clipboard");  // asks for the pictures
    pump(view);
    CHECK(render(view, layer.width, layer.height, "waffle-clipboard"));
    CHECK(view.entries().size() == 4);
    CHECK(search && search->thumbnailGeneration() > 0);

    // The cache on its own: a broken entry is remembered, not retried.
    ClipThumbnails thumbs;
    const auto wait = [&thumbs] {
        for (int i = 0; i < 100 && thumbs.busy(); ++i) {
            std::vector<pollfd> fds;
            thumbs.appendPollFds(fds);
            poll(fds.data(), fds.size(), 50);
            size_t index = 0;
            thumbs.dispatch(fds, index);
        }
    };
    CHECK(thumbs.get("7", 128, 96) == nullptr && thumbs.busy());
    CHECK(thumbs.get("4", 64, 64) == nullptr);
    wait();
    cairo_surface_t* s = thumbs.get("7", 128, 96);
    CHECK(s && cairo_image_surface_get_width(s) == 128 && cairo_image_surface_get_height(s) == 96);
    CHECK(thumbs.get("4", 64, 64) == nullptr && !thumbs.busy() && thumbs.cached() == 2);
    // Many large ones: the byte bound holds.
    for (int i = 0; i < 12; ++i) {
        thumbs.get("7", 800 - i, 600);
        wait();
    }
    CHECK(thumbs.bytes() <= ClipThumbnails::kMaxBytes && thumbs.cached() < 14);

    // The overview's rows (ii).
    OverviewView::Env overview;
    overview.close = [] {};
    overview.grid.enable = false;
    OverviewView rows(f.theme, f.translation, std::move(overview),
                      std::make_unique<LauncherSearch>(LauncherConfig{}, env));
    rows.opened(false, Clock::now());
    rows.setSearchingText(";", Clock::now());
    const int w = static_cast<int>(std::ceil(rows.surfaceWidth()));
    const int h = static_cast<int>(std::ceil(rows.surfaceHeight()));
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    auto at = Clock::now();
    for (int i = 0; i < 60; ++i) {
        cairo_t* cr = cairo_create(surface);
        rows.draw(cr, w, h, at);
        cairo_destroy(cr);
        std::vector<pollfd> fds;
        rows.appendPollFds(fds);
        poll(fds.data(), fds.size(), 10);
        size_t index = 0;
        rows.dispatch(fds, index, Clock::now());
        at += std::chrono::milliseconds(50);
        rows.tick(at);
    }
    if (const char* out = std::getenv("PANELS_TEST_PNG_DIR")) {
        cairo_surface_write_to_png(surface, (fs::path(out) / "overview-clipboard.png").c_str());
    }
    cairo_surface_destroy(surface);
    setenv("PATH", oldPath.c_str(), 1);
}

void testActionCenter(Fixture& f) {
    int closed = 0, settings = 0;
    std::vector<std::string> actions;
    double volume = -1;
    ActionCenterView::Env env;
    env.toggleTypes = [] { return std::vector<std::string>{"network", "bluetooth", "darkMode", "idleInhibitor", "mic",
                                                           "nightLight", "gameMode"}; };
    env.toggle = [&](const std::string& type) {
        QuickToggle t;
        t.name = type;
        t.toggled = type == "darkMode";
        t.action = [&actions, type] { actions.push_back(type); };
        t.alt = [&actions, type] { actions.push_back("menu:" + type); };
        return t;
    };
    env.state = [] { return WaffleToggleState{}; };
    env.brightness = [] { return 0.5; };
    env.audio = [] {
        AudioInfo a;
        a.sinkVolume = 0.25;
        return a;
    };
    env.setVolume = [&](double v) { volume = v; };
    env.battery = [] {
        BatteryInfo b;
        b.available = true;
        b.percentage = 0.8;
        return b;
    };
    env.openSettings = [&] { ++settings; };
    env.close = [&] { ++closed; };
    ActionCenterView view(*f.kit, std::move(env));
    CHECK(view.pages() == 2);
    const PanelLayer layer = view.layer();
    CHECK((layer.anchor & 8u) != 0 && layer.focusGrab);
    CHECK(render(view, layer.width, layer.height, "waffle-action-center"));
    // The first toggle's main part, then its menu half.
    const double top = layer.height - 12 - view.contentHeight() + 1;
    const double tx = 12 + 1 + 22 + 20, ty = top + 22 + 24;
    view.pointerMotion(tx, ty);
    view.press(tx, ty, BTN_LEFT);
    view.release(tx, ty, BTN_LEFT);
    CHECK(actions.size() == 1 && actions[0] == "network");
    view.pointerMotion(tx + 50, ty);
    view.press(tx + 50, ty, BTN_LEFT);
    view.release(tx + 50, ty, BTN_LEFT);
    CHECK(actions.size() == 2 && actions[1] == "menu:network");
    // A click in the margin closes it.
    view.press(2, 2, BTN_LEFT);
    view.release(2, 2, BTN_LEFT);
    CHECK(closed == 1);
    CHECK(view.key(XKB_KEY_Escape, "", KeyModifiers{}) && closed == 2);
    (void)volume;
    (void)settings;
}

void testNotificationCenter(Fixture& f) {
    int closed = 0, focusChange = 0;
    NotificationCenterView::Env env;
    env.format = [](std::time_t t, const std::string& pattern) { return formatDateTime(t, pattern); };
    env.focusRunning = [] { return false; };
    env.focusMinutes = [] { return 25; };
    env.changeFocus = [&](int m) { focusChange += m; };
    env.close = [&] { ++closed; };
    NotificationCenterView view(*f.kit, std::move(env));
    const PanelLayer layer = view.layer();
    CHECK((layer.anchor & (1u | 2u | 8u)) == (1u | 2u | 8u));
    CHECK(render(view, layer.width, 1032, "waffle-notification-center"));
    // The focus footer's "+" adds five minutes.
    const double footerY = 1032 - 12 - 1 - 47 / 2.0;
    const double plusX = 12 + 1 + 16 + 24 + 81 + 12;
    view.pointerMotion(plusX, footerY);
    view.press(plusX, footerY, BTN_LEFT);
    view.release(plusX, footerY, BTN_LEFT);
    CHECK(focusChange == 5);
    view.press(2, 2, BTN_LEFT);
    view.release(2, 2, BTN_LEFT);
    CHECK(closed == 1);
}

}  // namespace

int main() {
    setenv("TZ", "UTC", 1);
    tzset();
    Fixture f;
    testWeather();
    testDockModel();
    testDockView(f);
    testWidgets(f);
    testWaffleIcons();
    testCalendar();
    testTaskbar(f);
    testStartMenu(f);
    testClipboardThumbnails(f);
    testActionCenter(f);
    testNotificationCenter(f);
    if (failures) std::cerr << failures << " failure(s)\n";
    return failures ? 1 : 0;
}
