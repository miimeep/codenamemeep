// A right sidebar on an image surface, with every service in a scratch place
// and every action recorded.
#pragma once

#include <cairo/cairo.h>
#include <cstdlib>
#include <unistd.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "rightbar/env.h"
#include "rightbar/right.h"
#include "rightbar/toggleservice.h"

namespace codenamemeep {

struct RightFixture {
    using Clock = std::chrono::steady_clock;
    static constexpr int kWidth = 460;
    static constexpr int kHeight = 1080;

    std::filesystem::path root;
    std::filesystem::path dir = [] {
        char name[] = "/tmp/codenamemeep-rightbar-XXXXXX";
        return std::filesystem::path(mkdtemp(name));
    }();
    Theme theme;
    Translation translation;
    SettingsStore config;
    SettingsStore persistent;
    NetworkInfo network{false, true, "connected", 80};
    BluetoothInfo bluetooth{true, true, false};
    AudioInfo audio{false, false, 0.4, 0.6, true};
    bool osk = false;
    IdleInhibit idle;
    std::vector<std::vector<std::string>> spawned;
    std::vector<std::string> delayed;
    std::vector<bool> muted;
    std::vector<std::pair<bool, double>> volumes;
    int closed = 0;
    int settings = 0;
    NightLight nightLight{[this](const std::vector<std::string>& argv) { spawned.push_back(argv); }};
    Brightness brightness{nightLight, [this](const std::vector<std::string>& argv) { spawned.push_back(argv); }, dir.string()};
    SessionBus bus;  // never opened
    Notifications notifications{bus, notificationsEnv()};
    Wifi wifi{[] {}};
    Bluez bluez{[] {}};
    std::string powerMode = "saver";  // a laptop
    ToggleService toggles{ToggleService::Env{translation, config, "/nonexistent/ii", dir,
                                             [this](const std::vector<std::string>& argv) { spawned.push_back(argv); }, [] {},
                                             [this] { return powerMode; },
                                             [this] { powerMode = powerMode == "saver" ? "performance" : "saver"; }}};
    Clock::time_point now = Clock::now();
    int64_t wallMs = 1'800'000'000'000;  // Date.now() for the timers
    std::vector<std::vector<std::string>> timerSpawned;
    std::optional<TimerService> timer;
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, kWidth, kHeight);

    RightFixture() {
        setenv("PATH", "/nonexistent", 1);  // no real warp-cli, hyprctl or busctl
        const std::filesystem::path data = std::filesystem::path(CODENAMEME_SOURCE_ROOT) / "data";
        config.load(dir / "config.json", data / "config.default.json");
        persistent.load(dir / "states.json", data / "states.default.json");
        timer.emplace(TimerService::Env{persistent, config, translation,
                                        [this](const std::vector<std::string>& argv) { timerSpawned.push_back(argv); },
                                        [this] { return wallMs; }});
        json list = json::array();
        for (const auto& [type, size] : std::vector<std::pair<const char*, int>>{
                 {"network", 2}, {"bluetooth", 2}, {"idleInhibitor", 1}, {"notifications", 1}, {"audio", 1}, {"mic", 1},
                 {"colorPicker", 1}, {"cloudflareWarp", 1}}) {
            list.push_back({{"type", type}, {"size", size}});
        }
        config.set("sidebar.quickToggles.android.toggles", list);
    }
    ~RightFixture() {
        cairo_surface_destroy(surface);
        std::filesystem::remove_all(dir);  // made by this fixture
    }

    Notifications::Env notificationsEnv() {
        Notifications::Env env;
        env.historyFile = dir / "notifications.json";
        env.imageDir = dir / "images";
        env.defaultTimeout = [] { return 7000; };
        env.changed = [] {};
        return env;
    }


    RightEnv env() {
        RightEnv e{theme, translation, config, persistent, network, bluetooth, audio, osk, idle, nightLight, brightness,
                   notifications, wifi, bluez, toggles, "DP-1", std::filesystem::path(CODENAMEME_SOURCE_ROOT) / "assets/icons",
                   "gentoo-symbolic", "/nonexistent/ii", {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, dir,
                   dir / "todo.json", &*timer};
        // 30 s into a minute: the uptime redraw is due 30 s of fake time later,
        // whatever the real uptime (near a minute boundary it broke the
        // "nothing to draw" checks now and then).
        std::ofstream(dir / "uptime") << "12030.00 1.00\n";
        e.uptimeFile = dir / "uptime";
        e.close = [this] { ++closed; };
        e.openSettings = [this] { ++settings; };
        e.openSession = [] {};
        e.toggleKeyboard = [this] { osk = !osk; };
        e.toggleIdle = [this] { idle.toggle(persistent); };
        e.spawn = [this](const std::vector<std::string>& argv) { spawned.push_back(argv); };
        e.spawnAfterClose = [this](const std::vector<std::string>& argv) { delayed = argv; };
        e.toggleMute = [this](bool sink) { muted.push_back(sink); };
        e.setVolume = [this](bool sink, double v) { volumes.emplace_back(sink, v); };
        e.notificationEnv = [this] {
            NotificationPopup::Env n{theme, translation, notifications, {}, {}, dir / "icons", dir / "images", {}, {}};
            n.iconPath = [](const std::string&, int) { return std::optional<std::filesystem::path>{}; };
            n.iconStyle = [] { return std::string{}; };
            n.openUrl = [](const std::string&) {};
            n.copyText = [](const std::string&) {};
            return n;
        };
        return e;
    }

    void frame(RightSidebar& view) {
        cairo_t* cr = cairo_create(surface);
        view.draw(cr, kWidth, kHeight, now);
        cairo_destroy(cr);
        now += std::chrono::milliseconds(16);
    }
    // Until nothing moves.
    void settle(RightSidebar& view) {
        for (int i = 0; i < 100; ++i) {
            frame(view);
            now += std::chrono::milliseconds(100);
            if (i > 2 && !view.needsDraw()) break;
        }
    }
    void move(RightSidebar& view, double x, double y) {
        view.pointerMotion(x, y);
        frame(view);
    }
    void click(RightSidebar& view, double x, double y) {
        view.pointerMotion(x, y);
        view.press(x, y, 0x110);
        view.release(x, y, 0x110);
        frame(view);
    }
};

}  // namespace codenamemeep
