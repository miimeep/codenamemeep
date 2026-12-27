// The right sidebar (Module 19): toggle rows, the group layout, the toggle
// models and their actions, edit mode, the services' parsers and the zones.
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "rightbar/right.h"
#include "rightbar/toggleservice.h"
#include "rightbar_fixture.h"

using namespace codenamemeep;

namespace {

bool near(double a, double b, double e = 0.01) { return std::abs(a - b) < e; }

void testUptime() {
    assert(uptimeText(0) == "0m");
    assert(uptimeText(59) == "0m");
    assert(uptimeText(5520) == "1h, 32m");
    assert(uptimeText(7200) == "2h");
    assert(uptimeText(90061) == "1d, 1h, 1m");
}

void testRows() {
    const std::vector<QuickToggleSpec> user = {{"network", 2, 0}, {"bluetooth", 2, 1}, {"idleInhibitor", 1, 2},
                                               {"notifications", 1, 3}, {"audio", 1, 4}};
    const auto rows = quickToggleRows(user, 5);
    assert(rows.size() == 2 && rows[0].size() == 3 && rows[1].size() == 2);
    // A row that would be too full wraps before the toggle.
    assert(quickToggleRows({{"a", 2, 0}, {"b", 1, 1}, {"c", 2, 2}}, 4).size() == 2);
    assert(quickToggleRows({}, 5).empty());
}

void testGroupWidths() {
    // Measured from the QML at 425 px: 81 + 4 x 77 in the row of five.
    const auto five = buttonGroupWidths({77, 77, 77, 77, 77}, -1, 389);
    assert(near(five[0], 81) && near(five[1], 77) && near(five[4], 77));
    const auto wide = buttonGroupWidths({160, 160, 77}, -1, 401);
    assert(near(wide[0], 164) && near(wide[1], 160) && near(wide[2], 77));
    // A pressed button takes its room from its neighbours only.
    const auto pressed = buttonGroupWidths({40, 40, 60, 40}, 2, 160);
    assert(near(pressed[0], 40) && pressed[1] < 40 && pressed[3] < 40 && pressed[2] > 40);
    assert(near(pressed[0] + pressed[1] + pressed[2] + pressed[3], 160));
}

void testWifi() {
    const auto networks = parseWifiNetworks(
        "no:50:2412 MHz:Cafe:AA\\:BB:\nyes:40:5180 MHz:Home:CC\\:DD:WPA2\nno:90:2412 MHz:Home:EE\\:FF:WPA2\n"
        "no:70:2412 MHz:A\\:B:11\\:22:WPA2 WPA3\nno:80:2412 MHz::00\\:00:\nno:60:2412 MHz:Cafe:AB\\:CD:\n");
    assert(networks.size() == 3);
    assert(networks[0].ssid == "Home" && networks[0].active && networks[0].strength == 40);  // active beats strength
    assert(networks[1].ssid == "A:B" && networks[1].isSecure());
    assert(networks[2].ssid == "Cafe" && networks[2].strength == 60 && !networks[2].isSecure());
    Wifi wifi([] {});
    wifi.parse("Home Net\n\x1e" "enabled\n\x1e" "yes:77:5180 MHz:Home Net:CC\\:DD:WPA2\n");
    assert(wifi.networkName() == "Home Net" && wifi.enabled() && wifi.networks().size() == 1);
    wifi.parse("garbage");
    assert(wifi.networks().size() == 1);
    wifi.release();
    assert(wifi.networks().empty() && wifi.networkName() == "Home Net");
}

void testBluetoothOrder() {
    std::vector<BluetoothDevice> d(5);
    d[0].name = "10-20-30-40-50-60";
    d[1].name = "zebra";
    d[2].name = "Mouse", d[2].paired = true;
    d[3].name = "Phones", d[3].paired = d[3].connected = true;
    d[4].name = "alpha";
    sortBluetoothDevices(d);
    assert(d[0].name == "Phones" && d[1].name == "Mouse" && d[2].name == "alpha" && d[3].name == "zebra");
    assert(d[4].name[0] == '1');
}

void testHyprlandOption() {
    assert(parseHyprlandOption(R"({"option":"animations:enabled","int":0,"set":true})") == "0");
    assert(parseHyprlandOption(R"({"option":"x","bool":true,"set":true})") == "true");
    assert(parseHyprlandOption(R"({"option":"decoration:screen_shader","str":"/a.glsl","set":true})") == "/a.glsl");
    assert(parseHyprlandOption("no such option").empty());
}

void testHeaderAndToggles() {
    RightFixture f;
    RightSidebar view(f.env());
    f.frame(view);
    PanelUi& ui = view.ui();
    // The reference's places (sidebar 460 px wide).
    const Zone* network = ui.zone(fxKey(kRightToggle, 1));
    assert(network && near(network->rect.x, 26) && near(network->rect.y, 84) && near(network->rect.w, 164) && near(network->rect.h, 56));
    const Zone* edit = ui.zone(fxKey(kRightHeader, 1, 0));
    assert(edit && near(edit->rect.x, 266) && near(edit->rect.y, 24) && near(edit->rect.w, 40));

    // Settings closes the sidebar, then opens the window.
    f.click(view, 376, 44);
    assert(f.closed == 1 && f.settings == 1);
    f.click(view, 331, 44);
    assert(f.spawned.back() == (std::vector<std::string>{"hyprctl", "reload"}));

    // The icon box toggles, the rest of a wide toggle opens its dialog.
    const bool idle = f.idle.inhibit();
    f.click(view, 400, 112);
    assert(f.idle.inhibit() != idle);
    // Mic (row 2, third), then its right click.
    f.click(view, 235, 174);
    assert(f.muted == std::vector<bool>{false});
    // Colour picker: closes first, then runs.
    f.click(view, 317, 174);
    assert(f.closed == 2 && f.delayed == (std::vector<std::string>{"hyprpicker", "-a"}));
    // DND
    f.click(view, 67, 174);
    assert(f.notifications.silent());
}

void testEditMode() {
    RightFixture f;
    RightSidebar view(f.env());
    f.frame(view);
    const auto types = [&] {
        std::string out;
        for (const auto& t : *f.config.find("sidebar.quickToggles.android.toggles")) {
            out += t["type"].get<std::string>() + std::to_string(t["size"].get<int>()) + " ";
        }
        return out;
    };
    const std::string before = types();
    f.click(view, 286, 44);
    f.settle(view);
    assert(view.quickPanel().editMode);
    // RMB: size; wheel down: one place on; LMB: out of the list.
    f.move(view, 80, 112);
    view.press(80, 112, 0x111);
    assert(types().rfind("network1 bluetooth2 ", 0) == 0);
    f.settle(view);
    f.move(view, 60, 112);
    view.wheel(1, true);
    assert(types().rfind("bluetooth2 network1 ", 0) == 0);
    f.settle(view);
    f.click(view, 80, 112);
    assert(types().rfind("network1 idleInhibitor1 ", 0) == 0);
    assert(f.config.dirty());
    f.settle(view);
    // Bluetooth is now the first unused one; a click brings it back at the end.
    const Zone* unused = view.ui().zone(fxKey(kRightToggle, 2));
    assert(unused);
    f.click(view, unused->rect.cx(), unused->rect.cy());
    assert(types().find("bluetooth1") != std::string::npos);
    // The ends stay where they are.
    f.settle(view);
    f.move(view, 60, 112);
    const std::string now = types();
    view.wheel(-1, true);
    assert(types() == now && now != before);
}

void testBrokenConfig() {
    RightFixture f;
    f.config.set("sidebar.quickToggles.android.toggles",
                 json::array({json(3), json{{"type", 5}}, json{{"type", "nonsense"}, {"size", 1}},
                              json{{"type", "network"}, {"size", "big"}}, json{{"type", "audio"}, {"size", 99}}, nullptr}));
    f.config.set("sidebar.quickToggles.android.columns", 0);
    RightSidebar view(f.env());
    f.frame(view);
    f.config.set("sidebar.quickToggles.android.columns", 5);
    f.settle(view);
    f.config.set("sidebar.quickToggles.style", "classic");
    f.settle(view);
    f.config.set("sidebar.quickSliders.enable", true);
    f.config.set("sidebar.quickSliders.showMic", true);
    f.settle(view);
    f.click(view, 230, 180);
    f.settle(view);
}

void testSliders() {
    RightFixture f;
    f.config.set("sidebar.quickSliders.enable", true);
    f.config.set("sidebar.quickSliders.showBrightness", false);
    RightSidebar view(f.env());
    f.frame(view);
    const Zone* volume = view.ui().zone(fxKey(kRightSlider, 1));
    assert(volume);
    f.click(view, volume->rect.cx(), volume->rect.cy());
    assert(f.volumes.size() == 1 && f.volumes[0].first && near(f.volumes[0].second, 0.5));
}

void testToggleService() {
    RightFixture f;
    ToggleService& t = f.toggles;
    t.toggleGameMode();
    assert(t.gameMode());
    const auto on = f.spawned.back();
    assert(on[1] == "--file" && on[3] == "--set" && on[4] == "animations:enabled" && on[5] == "0");
    assert(on.size() == 3 + 9 * 3 + 2 * 2);
    assert(std::find(on.begin(), on.end(), "general:gaps_workspaces") != on.end());
    assert(on[on.size() - 4] == "--add-line" && on[on.size() - 3] == "hl.unbind(\"SUPER + Q\")");
    t.toggleGameMode();
    const auto& off = f.spawned.back();
    assert(!t.gameMode() && off[3] == "--reset" && off.size() == 3 + 9 * 2 + 2 * 2);
    assert(off[off.size() - 4] == "--remove-line" && off[off.size() - 3] == "hl.unbind(\"SUPER + Q\")");
    // Off -> weak.
    t.cycleAntiFlashbang();
    assert(f.spawned.back()[5].find("anti-flashbang-weak.glsl") != std::string::npos);
    t.togglePowerProfile();
    assert(t.powerProfile() == "performance");
    t.togglePowerProfile();
    assert(t.powerProfile() == "saver");
    f.powerMode.clear();  // a desktop
    assert(t.powerProfile().empty());
    f.powerMode = "saver";
    t.toggleWarp();
    assert(t.warpActive() && f.spawned.back() == (std::vector<std::string>{"warp-cli", "connect"}));
}

void testEscape() {
    RightFixture f;
    RightSidebar view(f.env());
    f.frame(view);
    view.key(0xff1b, "", {});
    assert(f.closed == 1);
}

void testJobs() {
    JobList jobs;
    std::string out;
    int code = -1;
    bool cancelled = true;
    jobs.run({"/bin/sh", "-c", "printf hi; exit 3"}, [&](int c, const std::string& text) {
        code = c;
        out = text;
    });
    const int id = jobs.run({"/bin/sleep", "5"}, [&](int, const std::string&) { cancelled = false; });
    jobs.cancel(id);
    for (int i = 0; i < 100 && !jobs.empty(); ++i) {
        std::vector<pollfd> fds;
        jobs.appendPollFds(fds);
        poll(fds.data(), fds.size(), 50);
        jobs.dispatch(fds, 0);
    }
    assert(jobs.empty() && code == 3 && out == "hi" && cancelled);
}

// Polls the service's children until `done`.
template <typename Service, typename Done>
void pump(Service& service, Done done) {
    for (int i = 0; i < 200 && !done(); ++i) {
        std::vector<pollfd> fds;
        service.appendPollFds(fds);
        poll(fds.data(), fds.size(), 20);
        service.dispatch(fds, 0);
    }
    assert(done());
}

// The dialog's top left corner on the 1080 px high surface.
constexpr double kDialogX = 58;
constexpr double kDialogY = 240;

// The connect command, run for real against a fake nmcli that records its
// arguments: SSID and password arrive as single, literal arguments; the first
// try without a password only opens the field; nmcli's error is kept.
void testWifiConnect() {
    const auto c = wifiConnectCommand("a", "");
    assert(c.argv.size() == 3 && c.argv[2].find("password") == std::string::npos);
    assert(std::find(c.env.begin(), c.env.end(), "SSID=a") != c.env.end());
    const auto p = wifiConnectCommand("a", "pw");
    assert(std::find(p.env.begin(), p.env.end(), "PASSWORD=pw") != p.env.end());
    assert(p.argv[2].find("pw") == std::string::npos);  // not on bash's command line

    assert(wifiConnectError("Error: Connection activation failed: (7) Secrets were required, but not provided.\n", 4) ==
           "Connection activation failed: (7) Secrets were required, but not provided.");
    assert(wifiConnectError("warning: x\nError: No network with SSID 'X' found.\n\n", 10) == "No network with SSID 'X' found.");
    assert(wifiConnectError("  something odd  \n", 1) == "something odd");
    assert(wifiConnectError("", 127) == "nmcli is not installed (NetworkManager)");
    assert(wifiConnectError("", 8) == "nmcli exited with code 8");

    const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("cnm-wifi-test-" + std::to_string(getpid()));
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    {
        std::ofstream fake(dir / "nmcli");
        // Wifi::refresh() (run after every connect) calls nmcli too: those
        // calls answer with the list and record nothing.
        fake << "#!/bin/sh\n"
                "case \"$1 $2 $3\" in\n"
                "  '-t -f NAME') echo Home; exit 0;;\n"
                "  'radio wifi ') echo enabled; exit 0;;\n"
                "  '-g ACTIVE,SIGNAL,FREQ,SSID,BSSID,SECURITY d') cat '" << (dir / "list").string() << "'; exit 0;;\n"
                "  'dev wifi connect') ;;\n"
                "  *) exit 0;;\n"
                "esac\n"
                "printf '%s\\n' \"$@\" > \"" << (dir / "args").string() << "\"\n"
                "case \"$(cat '" << (dir / "mode").string() << "')\" in\n"
                "  secrets) echo 'Error: Connection activation failed: (7) Secrets were required, but not provided.' >&2; exit 4;;\n"
                "  wrong) echo 'Error: Connection activation failed: (7) Secrets were required, but not provided.' >&2; exit 4;;\n"
                "  *) echo \"Device 'wlan0' successfully activated.\"; exit 0;;\n"
                "esac\n";
    }
    std::filesystem::permissions(dir / "nmcli", std::filesystem::perms::owner_all);
    const std::string oldPath = std::getenv("PATH") ? std::getenv("PATH") : "";
    // The fake first: the real nmcli is never reached.
    setenv("PATH", (dir.string() + ":/bin:/usr/bin").c_str(), 1);
    const auto mode = [&](const char* m) { std::ofstream(dir / "mode") << m; };
    const auto args = [&] {
        std::ifstream in(dir / "args");
        std::vector<std::string> out;
        for (std::string line; std::getline(in, line);) out.push_back(line);
        return out;
    };
    const std::string ssid = "My \"Cafe\" $HOME; `x`";
    const std::string password = "p@ss w\"rd'$(id) \\;";
    std::string list = "yes:70:2412 MHz:Home:CC\\:DD:WPA2\nno:60:2412 MHz:";
    for (char ch : ssid) list += ch == ':' || ch == '\\' ? std::string("\\") + ch : std::string(1, ch);
    list += ":AA\\:BB:WPA2\n";
    std::ofstream(dir / "list") << list;
    Wifi wifi([] {});
    wifi.parse("Home\n\x1e" "enabled\n\x1e" + list);
    assert(wifi.networks().size() == 2 && wifi.networks()[1].ssid == ssid);

    mode("secrets");
    wifi.connect(ssid);
    pump(wifi, [&] { return wifi.connectTarget().empty(); });
    assert((args() == std::vector<std::string>{"dev", "wifi", "connect", ssid}));
    assert(wifi.networks()[1].askingPassword && wifi.connectError().empty());  // just asks

    mode("wrong");
    wifi.connectWithPassword(ssid, password);
    assert(wifi.networks()[1].askingPassword && wifi.connectTarget() == ssid);
    pump(wifi, [&] { return wifi.connectTarget().empty(); });
    assert((args() == std::vector<std::string>{"dev", "wifi", "connect", ssid, "password", password}));
    assert(wifi.networks()[1].askingPassword && wifi.connectErrorSsid() == ssid);
    assert(wifi.connectError() == "Connection activation failed: (7) Secrets were required, but not provided.");

    mode("ok");
    wifi.connectWithPassword(ssid, password);
    assert(wifi.connectError().empty());  // cleared when retrying
    pump(wifi, [&] { return wifi.connectTarget().empty(); });
    assert(!wifi.networks()[1].askingPassword && wifi.connectError().empty());

    wifi.connectWithPassword(ssid, "");
    assert(wifi.connectError() == "Enter the password" && wifi.connectTarget().empty());
    wifi.cancelPassword(ssid);
    assert(wifi.connectError().empty());

    setenv("PATH", oldPath.c_str(), 1);
    std::filesystem::remove_all(dir);
}

void testWifiDialog() {
    RightFixture f;
    RightSidebar view(f.env());
    f.settle(view);
    RightDialogs& d = view.dialogs();
    d.open(RightDialog::Wifi);
    assert(d.shown());
    f.wifi.parse("Home\n\x1e" "enabled\n\x1e" "yes:77:5180 MHz:Home:CC\\:DD:WPA2\nno:60:2412 MHz:Other:AA\\:BB:WPA2\n");
    pump(f.wifi, [&] { return !f.wifi.scanning(); });
    f.wifi.parse("Home\n\x1e" "enabled\n\x1e" "yes:77:5180 MHz:Home:CC\\:DD:WPA2\nno:60:2412 MHz:Other:AA\\:BB:WPA2\n");
    f.settle(view);
    // The second row; nmcli "fails", so the password is asked for.
    f.click(view, kDialogX + 150, kDialogY + 68 + 47 + 20);
    assert(f.wifi.connectTarget() == "Other");
    pump(f.wifi, [&] { return f.wifi.connectTarget().empty(); });
    f.wifi.parse("Home\n\x1e" "enabled\n\x1e" "yes:77:5180 MHz:Home:CC\\:DD:WPA2\nno:60:2412 MHz:Other:AA\\:BB:WPA2\n");
    assert(f.wifi.networks()[1].askingPassword);
    f.settle(view);
    const double field = kDialogY + 68 + 47 + 12 + 23 + 8 + 9 + 28;
    assert(d.timeoutMs(f.now) == -1);  // no cursor to blink
    f.click(view, kDialogX + 200, field);
    assert(d.timeoutMs(PanelUi::Clock::now()) <= 501 && d.timeoutMs(PanelUi::Clock::now()) >= 0);
    f.click(view, kDialogX + 200, kDialogY + 480);  // empty: the field loses the keys
    view.key('x', "x", {});
    f.click(view, kDialogX + 200, field);
    for (const char* c : {"p", "\xc3\xa4", "s"}) view.key(static_cast<uint32_t>(c[0]), c, {});
    view.paste("s1\n");
    f.settle(view);
    view.key(XKB_KEY_Return, "\r", {});
    // The field stays (with its text) while connecting and after a failure.
    assert(f.wifi.networks()[1].askingPassword && f.wifi.connectTarget() == "Other");
    pump(f.wifi, [&] { return f.wifi.connectTarget().empty(); });
    assert(f.wifi.networks()[1].askingPassword);
    assert(f.wifi.connectErrorSsid() == "Other" && !f.wifi.connectError().empty());  // no nmcli here: shown, not swallowed
    f.settle(view);
    // Outside of it: the dialog goes, the sidebar stays.
    f.settle(view);
    f.click(view, kDialogX - 30, kDialogY);
    assert(!d.shown() && d.visible() && f.closed == 0);
    f.settle(view);
    assert(!d.visible());
}

void testNightDialog() {
    RightFixture f;
    RightSidebar view(f.env());
    f.settle(view);
    view.dialogs().open(RightDialog::NightLight);
    f.settle(view);
    const double top = 190;
    const bool automatic = f.config.getBool("light.night.automatic");
    f.click(view, kDialogX + 200, top + 165);
    assert(f.config.getBool("light.night.automatic") == !automatic);
    f.settle(view);
    f.click(view, kDialogX + 200, top + 125);
    assert(f.nightLight.temperatureActive());
    f.click(view, kDialogX + 200, top + 361);
    assert(f.config.getBool("light.antiFlashbang.enable"));
    f.click(view, kDialogX + 318, top + 224);
    assert(f.config.getInt("light.night.colorTemperature") == 1200);
    f.click(view, kDialogX + 33, top + 556);
    assert(f.nightLight.gamma() == NightLight::kGammaLowerLimit);
    // Its tooltip has bold and italic text.
    f.move(view, kDialogX + 100, top + 320);
    f.settle(view);
    view.key(XKB_KEY_Escape, "", {});
    assert(!view.dialogs().shown() && f.closed == 0);
    f.settle(view);
    view.key(XKB_KEY_Escape, "", {});
    assert(f.closed == 1);
}

void testVolumeDialog() {
    RightFixture f;
    RightSidebar view(f.env());
    f.settle(view);
    RightDialogs& d = view.dialogs();
    d.open(RightDialog::AudioOutput);
    MixerData data;
    for (uint32_t i = 0; i < 12; ++i) data.streams[0].push_back({i + 7, "none", "none", "App", std::nullopt, 0.5, false});
    data.devices[0] = {{"a", "Sink A"}, {"b", "Sink B"}};
    data.defaults[0] = "a";
    d.setMixer(data);
    f.settle(view);
    f.spawned.clear();
    f.click(view, kDialogX + 38, kDialogY + 61 + 14 + 30);
    assert((f.spawned.back() == std::vector<std::string>{"pactl", "set-sink-input-mute", "7", "1"}));
    f.click(view, kDialogX + 325, kDialogY + 61 + 14 + 38);
    assert(f.spawned.back()[1] == "set-sink-input-volume" && f.spawned.back()[2] == "7");
    // Twelve streams do not fit: the wheel scrolls.
    f.move(view, kDialogX + 100, kDialogY + 200);
    view.wheel(100, true);
    f.settle(view);
    f.click(view, kDialogX + 38, kDialogY + 487 - 12 - 30);
    assert((f.spawned.back() == std::vector<std::string>{"pactl", "set-sink-input-mute", "18", "1"}));
    // The device popup, reaching out of the dialog.
    f.click(view, kDialogX + 100, kDialogY + 507);
    f.settle(view);
    f.click(view, kDialogX + 100, kDialogY + 531 + 8 + 42 + 20);
    assert((f.spawned.back() == std::vector<std::string>{"pactl", "set-default-sink", "b"}));
    f.click(view, kDialogX + 100, kDialogY + 507);
    f.settle(view);
    f.click(view, kDialogX - 30, kDialogY);  // closes only the popup
    assert(d.shown());
    f.click(view, kDialogX + 300, kDialogY + 567);  // Done
    assert(!d.shown());
}

void testNotificationList() {
    RightFixture f;
    RightSidebar view(f.env());
    f.settle(view);
    assert(f.notifications.list().empty());
    const bool silent = f.notifications.silent();
    f.click(view, 50, 682);  // the status row's silent toggle
    assert(f.notifications.silent() != silent);
    f.click(view, 50, 682);
    assert(f.notifications.silent() == silent);
    f.click(view, 420, 682);  // clear: nothing to discard
    assert(f.notifications.list().empty());
    f.settle(view);
    assert(!view.needsDraw());
}

void testCalendarLayout() {
    // December 2026 starts on a Tuesday; the 21st is a Monday.
    CalendarGrid g = calendarLayout(2026, 12, 21, 0, true);
    assert(g.days[0][0].day == 30 && g.days[0][0].today == -1);
    assert(g.days[0][1].day == 1 && g.days[0][1].today == 0);
    assert(g.days[3][0].day == 21 && g.days[3][0].today == 1);
    assert(g.days[4][3].day == 31 && g.days[4][4].day == 1 && g.days[4][4].today == -1);
    assert(g.days[5][6].day == 10);
    // Not highlighted when another month is shown.
    g = calendarLayout(2027, 1, 1, 4, false);
    assert(g.days[0][4].day == 1 && g.days[0][4].today == 0);
    // getPrevMonthDays gives July 30 days: August 2026 (a Saturday) starts the
    // grid on the 26th, as the QML does.
    g = calendarLayout(2026, 8, 1, 5, false);
    assert(g.days[0][0].day == 26 && g.days[0][4].day == 30 && g.days[0][5].day == 1);
    // A month that starts on a Monday fills nothing before it.
    g = calendarLayout(2027, 2, 1, 0, false);
    assert(g.days[0][0].day == 1 && g.days[0][0].today == 0 && g.days[4][0].day == 1);
}

void testBottomGroup() {
    RightFixture f;
    {
        std::ofstream todo(f.dir / "todo.json");
        todo << R"([{"content":"a","done":false},{"content":"b","done":true},{"content":"c","done":false}])";
    }
    RightSidebar view(f.env());
    f.settle(view);
    assert(view.todo().remaining() == 2);
    BottomGroup& bottom = view.bottom();
    assert(!bottom.collapsed() && bottom.tab() == 0);
    assert(bottom.height() == BottomGroup::kExpandedHeight);
    const auto zoneOf = [&](FxKey id) {
        const Zone* z = view.ui().zone(id);
        assert(z);
        return z->rect;
    };
    // Calendar: next, next, the wheel back, then the month button.
    const Rect next = zoneOf(fxKey(kRightCalendar, 2));
    f.click(view, next.cx(), next.cy());
    f.settle(view);
    f.click(view, next.cx(), next.cy());
    f.settle(view);
    assert(bottom.monthShift() == 2);
    assert(!view.needsDraw());
    // Held for a while: one month per press.
    view.pointerMotion(next.cx(), next.cy());
    view.press(next.cx(), next.cy(), 0x110);
    f.frame(view);
    f.now += std::chrono::milliseconds(300);
    f.frame(view);
    view.release(next.cx(), next.cy(), 0x110);
    f.settle(view);
    assert(bottom.monthShift() == 3 && !view.needsDraw());
    view.pointerMotion(next.x - 100, next.y + 150);
    view.wheel(-1, true);
    f.settle(view);
    assert(bottom.monthShift() == 2);
    const Rect month = zoneOf(fxKey(kRightCalendar, 0));
    f.click(view, month.cx(), month.cy());
    f.settle(view);
    assert(bottom.monthShift() == 0);

    // The rail: To Do, saved in the states.
    const Rect todo = zoneOf(fxKey(kRightBottom, 2, 1));
    f.click(view, todo.cx(), todo.cy());
    f.settle(view);
    assert(bottom.tab() == 1 && f.persistent.getInt("sidebar.bottomGroup.tab") == 1);
    f.click(view, todo.cx(), todo.cy() - 56);
    f.settle(view);
    assert(bottom.tab() == 0 && bottom.monthShift() == 0);

    // Collapse: the card shrinks to its row and the state is saved.
    const Rect collapse = zoneOf(fxKey(kRightBottom, 0));
    f.click(view, collapse.cx(), collapse.cy());
    f.settle(view);
    assert(bottom.collapsed() && f.persistent.getBool("sidebar.bottomGroup.collapsed"));
    assert(bottom.height() == BottomGroup::kCollapsedHeight);
    assert(!view.ui().zone(fxKey(kRightCalendar, 2)));
    const Rect expand = zoneOf(fxKey(kRightBottom, 1));
    assert(expand.bottom() < RightFixture::kHeight && !view.needsDraw());
    f.click(view, expand.cx(), expand.cy());
    f.settle(view);
    assert(!bottom.collapsed() && bottom.height() == BottomGroup::kExpandedHeight);
    assert(view.ui().zone(fxKey(kRightCalendar, 2)) && !view.needsDraw());

    // A new sidebar starts collapsed when the state says so.
    bottom.setCollapsed(true);
    f.settle(view);
    RightSidebar again(f.env());
    assert(again.bottom().collapsed() && again.bottom().height() == BottomGroup::kCollapsedHeight);
}

void testTimerService() {
    RightFixture f;
    TimerService& t = *f.timer;
    // Pomodoro: start, pause, resume, then the phase ends at its deadline.
    assert(!t.pomodoroRunning() && t.pomodoroSecondsLeft() == 1500 && t.timeoutMs() == -1);
    t.togglePomodoro();
    assert(t.pomodoroRunning() && t.timeoutMs() == 1500 * 1000);
    f.wallMs += 100'000;
    assert(t.pomodoroSecondsLeft() == 1400);
    t.togglePomodoro();  // pause: the time left stays
    f.wallMs += 50'000;
    assert(!t.pomodoroRunning() && t.pomodoroSecondsLeft() == 1400 && t.timeoutMs() == -1);
    t.togglePomodoro();
    assert(t.timeoutMs() == 1400 * 1000);
    f.wallMs += 1400'000;
    assert(t.timeoutMs() == 0);
    t.tick();
    assert(t.pomodoroBreak() && !t.pomodoroLongBreak() && t.pomodoroCycle() == 0 && t.pomodoroSecondsLeft() == 300);
    assert(f.timerSpawned.size() == 1 && f.timerSpawned[0][0] == "notify-send" && f.timerSpawned[0][1] == "Pomodoro" &&
           f.timerSpawned[0][2] == "☕ Break: 5 minutes" && f.timerSpawned[0][4] == "Shell");
    f.wallMs += 300'000;
    t.tick();  // back to focus: the next cycle
    assert(!t.pomodoroBreak() && t.pomodoroCycle() == 1 && f.timerSpawned.back()[2] == "🔴 Focus: 25 minutes");
    // The fourth break is the long one.
    f.persistent.set("timer.pomodoro.cycle", 3);
    f.wallMs += 1500'000;
    t.tick();
    assert(t.pomodoroLongBreak() && t.pomodoroLapDuration() == 900 && f.timerSpawned.back()[2] == "🌿 Long break: 15 minutes");
    t.resetPomodoro();
    assert(!t.pomodoroRunning() && !t.pomodoroBreak() && t.pomodoroCycle() == 0 && t.pomodoroSecondsLeft() == 1500);

    // Stopwatch, in 10 ms units: laps, pause, reset.
    assert(!t.stopwatchRunning() && t.stopwatchTime() == 0);
    t.toggleStopwatch();
    f.wallMs += 1234;
    assert(t.stopwatchTime() == 123);
    t.stopwatchRecordLap();
    f.wallMs += 1000;
    t.stopwatchRecordLap();
    assert((t.stopwatchLaps() == std::vector<int>{123, 223}));
    t.toggleStopwatch();
    f.wallMs += 5000;
    assert(!t.stopwatchRunning() && t.stopwatchTime() == 223);
    t.toggleStopwatch();  // resumes where it was, laps kept
    f.wallMs += 100;
    assert(t.stopwatchTime() == 233 && t.stopwatchLaps().size() == 2);
    // The start is an int in the states, as in the QML: Date.now()/10 wraps,
    // and the difference still comes out right.
    assert(f.persistent.getInt("timer.stopwatch.start") != f.wallMs / 10 - 233);
    t.toggleStopwatch();
    t.stopwatchReset();
    assert(t.stopwatchTime() == 0 && t.stopwatchLaps().empty());
    t.toggleStopwatch();  // from 0: the laps start over
    assert(t.stopwatchRunning() && t.stopwatchLaps().empty());
}

void testTodoTab() {
    RightFixture f;
    {
        std::ofstream todo(f.dir / "todo.json");
        todo << R"([{"content":"a","done":false},{"content":"b","done":true}])";
    }
    RightSidebar view(f.env());
    view.setKeyboardFocus(true);
    view.bottom().selectTab(1);
    f.settle(view);
    const auto zoneOf = [&](FxKey id) {
        const Zone* z = view.ui().zone(id);
        assert(z);
        return z->rect;
    };
    // The FAB opens the dialog, typing goes into its field, Return adds the task.
    const Rect fab = zoneOf(fxKey(kRightTodo, 6));
    f.click(view, fab.cx(), fab.cy());
    f.settle(view);
    view.key(0x0063, "c", {});
    view.key(0x0064, "d", {});
    view.key(0xff0d, "\r", {});  // Return
    f.settle(view);
    assert(view.todo().list().size() == 3 && view.todo().list()[2].content == "cd" && view.todo().remaining() == 2);
    {
        std::ifstream in(f.dir / "todo.json");
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        assert(text == R"([{"content":"a","done":false},{"content":"b","done":true},{"content":"cd","done":false}])");
    }
    // Done, then deleted from the Done page.
    const Rect done = zoneOf(fxKey(kRightTodo, 3, 0));
    f.click(view, done.cx(), done.cy());
    f.settle(view);
    assert(view.todo().list()[0].done && view.todo().remaining() == 1);
    const Rect donePage = zoneOf(fxKey(kRightTodo, 0, 1));
    f.click(view, donePage.cx(), donePage.cy());
    f.settle(view);
    const Rect remove = zoneOf(fxKey(kRightTodo, 4, 1000));
    f.click(view, remove.cx(), remove.cy());
    f.settle(view);
    assert(view.todo().list().size() == 2 && view.todo().list()[0].content == "b");
    // Escape closes the dialog before the sidebar; its text is gone.
    f.click(view, fab.cx(), fab.cy());
    f.settle(view);
    view.key(0x0078, "x", {});
    view.key(0xff1b, "", {});  // Escape
    f.settle(view);
    assert(!f.closed && view.todo().list().size() == 2 && !view.needsDraw());
}

void testTimerTab() {
    RightFixture f;
    RightSidebar view(f.env());
    view.bottom().selectTab(2);
    f.settle(view);
    const auto zoneOf = [&](FxKey id) {
        const Zone* z = view.ui().zone(id);
        assert(z);
        return z->rect;
    };
    const Rect start = zoneOf(fxKey(kRightTimer, 1));
    f.click(view, start.cx(), start.cy());
    f.settle(view);
    assert(f.timer->pomodoroRunning() && !view.needsDraw());
    // Nothing to draw until a second has gone by; then the circle, and once
    // a full frame for Reset, which turns enabled.
    assert(!view.partialRect(f.now));
    f.wallMs += 1000;
    const std::optional<Rect> live = view.partialRect(f.now);
    assert(live && live->w == 200 && live->h == 200);
    view.tick(f.now);
    assert(view.needsDraw());
    f.frame(view);
    f.wallMs += 1000;
    view.tick(f.now);
    assert(!view.needsDraw() && view.partialRect(f.now));
    cairo_t* cr = cairo_create(f.surface);
    view.drawPartial(cr, f.now);
    cairo_destroy(cr);
    f.now += std::chrono::seconds(1);
    f.frame(view);
    assert(!view.partialRect(f.now) || view.partialRect(f.now)->w == 200);
    // The stopwatch page: Start, a lap, and its live row.
    const Rect stopwatch = zoneOf(fxKey(kRightTimer, 0, 1));
    f.click(view, stopwatch.cx(), stopwatch.cy());
    f.settle(view);
    const Rect swStart = zoneOf(fxKey(kRightTimer, 3));
    f.click(view, swStart.cx(), swStart.cy());
    f.settle(view);
    f.wallMs += 520;
    assert(f.timer->stopwatchRunning() && view.partialRect(f.now));
    // Lap turns enabled once the time leaves 0: a full frame, not the live row.
    view.tick(f.now);
    assert(view.needsDraw());
    f.settle(view);
    const Rect lap = zoneOf(fxKey(kRightTimer, 4));
    f.click(view, lap.cx(), lap.cy());
    f.settle(view);
    assert(f.timer->stopwatchLaps().size() == 1);
    // While another bottom tab shows, nothing ticks.
    view.bottom().selectTab(0);
    f.settle(view);
    f.wallMs += 1000;
    assert(!view.partialRect(f.now) && view.timeoutMs(f.now) > 1000);
}

}  // namespace

int main() {
    testUptime();
    testRows();
    testGroupWidths();
    testWifi();
    testBluetoothOrder();
    testHyprlandOption();
    testHeaderAndToggles();
    testEditMode();
    testBrokenConfig();
    testSliders();
    testToggleService();
    testEscape();
    testJobs();
    testWifiConnect();
    testWifiDialog();
    testNightDialog();
    testVolumeDialog();
    testNotificationList();
    testCalendarLayout();
    testBottomGroup();
    testTimerService();
    testTodoTab();
    testTimerTab();
    std::puts("rightbar: ok");
}
