// Module 2 verification: bar geometry against the QML, hit testing, the
// Hyprland/xkb/system parsers, and Qt-style date formatting.
#include <unistd.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include "bar/hyprland.h"
#include "bar/layout.h"
#include "bar/process.h"
#include "bar/svgicon.h"
#include "bar/system.h"
#include "bar/workspaceicons.h"
#include "foundation/config.h"
#include "foundation/paths.h"
#include "foundation/theme.h"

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

bool near(double a, double b) {
    return std::abs(a - b) < 0.001;
}

void writeFile(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::trunc);
    out << text;
}

// Deterministic metrics: text is 0.5 px per char per pixel size, Material
// Symbols are one em wide; line height is 1.25 em.
TextSize stubMeasure(const std::string& text, const TextStyle& style) {
    const bool symbol = style.family.find("Material Symbols") != std::string::npos;
    const double width = symbol ? style.pixelSize : static_cast<double>(text.size()) * 0.5 * style.pixelSize;
    return {width, style.pixelSize * 1.25};
}

BarInputs defaultInputs() {
    BarInputs in;
    in.workspaces.shownCount = 10;
    for (int i = 0; i < 10; ++i) {
        in.workspaces.ids.push_back(i + 1);
        in.workspaces.occupied.push_back(false);
    }
    return in;
}

struct Fixture {
    Config config;
    Theme theme;

    explicit Fixture(const fs::path& file) {
        const Paths paths = Paths::detect();
        fs::remove(file);
        CHECK(config.load(file, paths.defaultsDir() / "config.default.json", 0));
        theme.applyConfig(config);
    }

    BarLayout layout(double width, const BarInputs& in = defaultInputs()) {
        theme.applyConfig(config);  // the daemon re-applies on every config change
        return computeBarLayout(config, theme, width, in, stubMeasure);
    }
};

void testDefaultGeometry(const fs::path& dir) {
    Fixture f(dir / "geometry.json");
    const BarLayout l = f.layout(1920);
    CHECK(l.visible);
    CHECK(l.windowHeight == 63);  // barHeight + screenRounding
    CHECK(near(l.barHeight, 40));
    CHECK(near(l.contentTop, 0));
    CHECK(l.exclusiveZone == 40);
    CHECK(l.marginRight == 0 && l.marginBottom == 0);
    CHECK(near(l.inputRegion.y, -2) && near(l.inputRegion.h, 44));
    CHECK(l.corners);
    CHECK(near(l.leftCorner.y, 40) && near(l.leftCorner.w, 23));
    CHECK(near(l.rightCorner.x, 1897));
    CHECK(near(l.backgroundRadius, 0) && !l.backgroundBorder);

    CHECK(l.centerStyle == 0);
    CHECK(near(l.centerSideModuleWidth, 360));
    CHECK(near(l.middleSection.w, 988));  // 360 * 2 + 260 + 4 * 2
    CHECK(near(l.middleSection.x, 466));
    CHECK(near(l.leftCenterGroup.x, 466) && near(l.leftCenterGroup.h, 40));
    CHECK(near(l.middleCenterGroup.x, 830) && near(l.middleCenterGroup.w, 260));  // padding resets to 0
    CHECK(near(l.rightCenterGroup.x, 1094));
    CHECK(near(l.workspaces.x, 830) && near(l.workspaces.h, 40));
    CHECK(l.workspaceCells.size() == 10);
    CHECK(near(l.workspaceCells[3].x, 908));
    CHECK(l.workspaceLabels[0] == "1" && l.workspaceLabels[1] == "2" && l.workspaceLabels[2] == "3");

    // Resources: "100" is 22.5 px wide with the stub; all three shown (no media).
    CHECK(l.resourceSlots[0].shown && l.resourceSlots[1].shown && l.resourceSlots[2].shown);
    CHECK(l.resourceSlots[0].icon == "memory" && l.resourceSlots[2].icon == "planner_review");
    CHECK(near(l.resources.x, 471) && near(l.resources.w, 153.5));
    CHECK(near(l.resourceSlots[1].rect.x, 525.5));
    CHECK(near(l.resourceSlots[1].circle.w, 20) && near(l.resourceSlots[1].circle.y, 10));
    CHECK(l.mediaVisible);
    CHECK(near(l.media.x, 628.5) && near(l.media.w, 192.5));
    CHECK(near(l.mediaText.x, 652.5) && near(l.mediaText.w, 164.5));

    // Right group: clock fills, util buttons (snip, keyboard, dark mode) right-aligned.
    CHECK(l.utilVisible && l.showDate && !l.batteryVisible);
    CHECK(l.utilButtonList.size() == 3);
    CHECK(l.utilButtonList[0].kind == UtilKind::ScreenSnip);
    CHECK(l.utilButtonList[1].kind == UtilKind::Keyboard);
    CHECK(l.utilButtonList[2].kind == UtilKind::DarkMode);
    CHECK(near(l.utilButtons.x, 1355) && near(l.utilButtons.w, 94) && near(l.utilButtons.y, 7));
    CHECK(near(l.utilButtonList[1].rect.x, 1389) && near(l.utilButtonList[1].rect.w, 26));
    CHECK(near(l.clock.x, 1099) && near(l.clock.w, 252));

    // Left side
    CHECK(l.leftButtonVisible && l.activeWindowVisible);
    CHECK(near(l.leftButton.x, 23) && near(l.leftButton.w, 29.5) && near(l.leftButton.y, 5.25));
    CHECK(near(l.leftButtonIcon.w, 19.5) && near(l.leftButtonIcon.x, 28));
    CHECK(near(l.activeWindow.x, 62.5) && near(l.activeWindow.w, 380.5));

    // Right side: network symbol only -> 19 + 2*10 wide, 23.75 + 2*5 tall.
    CHECK(near(l.rightSide.x, 1454));
    CHECK(l.indicators.size() == 1 && l.indicators[0].kind == IndicatorKind::Network);
    CHECK(l.indicators[0].text == "wifi_find");
    CHECK(near(l.rightButton.w, 39) && near(l.rightButton.h, 33.75));
    CHECK(near(l.rightButton.x, 1858));
}

void testVariants(const fs::path& dir) {
    Fixture f(dir / "variants.json");

    // Keyboard layouts, mute indicators and bluetooth widen the right button.
    BarInputs in = defaultInputs();
    in.layoutCodes = {"us", "ru"};
    in.layoutCode = "us";
    in.bluetooth.available = true;
    in.audio.sinkMuted = true;
    in.network.ethernet = true;
    BarLayout l = f.layout(1920, in);
    CHECK(l.indicators.size() == 4);
    CHECK(l.indicators[0].kind == IndicatorKind::VolumeMuted);
    CHECK(l.indicators[1].kind == IndicatorKind::Keyboard && l.indicators[1].text == "us");
    CHECK(l.indicators[2].text == "lan");
    CHECK(l.indicators[3].text == "bluetooth_disabled");
    CHECK(near(l.rightButton.w, (19 + 15) + (15 + 15) + 19 + (15 + 19) + 20));
    CHECK(near(l.indicators[1].rect.x, l.rightButton.x + 10 + 34));
    // The layout code opens the layout menu; the rest of the button is still the sidebar's.
    const Rect kb = l.indicators[1].rect;
    CHECK(hitTestBar(l, kb.cx(), kb.cy()).region == BarRegion::KeyboardLayout);
    CHECK(hitTestBar(l, l.indicators[2].rect.cx(), l.indicators[2].rect.cy()).region == BarRegion::RightSidebarButton);

    // Battery takes 30 px at the right of the clock group.
    in = defaultInputs();
    in.battery.available = true;
    in.battery.percentage = 0.42;
    l = f.layout(1920, in);
    CHECK(l.batteryVisible);
    CHECK(near(l.battery.x, 1419) && near(l.batteryBar.w, 30) && near(l.batteryBar.h, 18));
    CHECK(near(l.utilButtons.x, 1321));
    CHECK(near(l.clock.w, 218));

    // Shortened forms (thresholds are inclusive: threshold >= width).
    l = f.layout(1200);
    CHECK(l.centerStyle == 1 && near(l.centerSideModuleWidth, 280));
    CHECK(near(l.middleSection.w, 828));
    CHECK(!l.utilVisible && !l.activeWindowVisible && l.showDate && l.mediaVisible);
    l = f.layout(1000);
    CHECK(l.centerStyle == 2 && near(l.centerSideModuleWidth, 190));
    CHECK(!l.showDate && !l.mediaVisible);
    CHECK(near(l.resources.w, 180));  // fills the group (190 - 2 * 5)

    // Borderless: invisible 1 px separators still take Row space.
    f.config.set("bar.borderless", true);
    l = f.layout(1920);
    CHECK(near(l.middleSection.w, 998) && near(l.middleSection.x, 461));
    f.config.set("bar.borderless", false);

    // verbose: false -> 140 px side modules, no date or util buttons.
    f.config.set("bar.verbose", false);
    l = f.layout(1920);
    CHECK(near(l.centerSideModuleWidth, 140) && !l.showDate && !l.utilVisible);
    f.config.set("bar.verbose", true);

    // Float: barHeight grows by 2 * gapsOut and the zone by one gap.
    f.config.set("bar.cornerStyle", 1);
    l = f.layout(1920);
    CHECK(near(l.barHeight, 50) && l.windowHeight == 73);
    CHECK(near(l.background.x, 5) && near(l.background.y, 5));
    CHECK(near(l.background.w, 1910) && near(l.background.h, 40));
    CHECK(near(l.backgroundRadius, 18) && l.backgroundBorder);
    CHECK(!l.corners && l.floatShadow);
    CHECK(l.exclusiveZone == 45);
    CHECK(near(l.leftCenterGroup.y, 5));
    CHECK(hitTestBar(l, 1000, 2).region == BarRegion::Workspaces);  // 50 px item overflows the group
    CHECK(hitTestBar(l, 1200, 2).region == BarRegion::Clock);
    CHECK(hitTestBar(l, 1096, 2).region == BarRegion::None);  // group padding, above the 40 px group
    f.config.set("bar.floatStyleShadow", false);
    CHECK(!f.layout(1920).floatShadow);

    // Plain rectangle: no corners, no inset.
    f.config.set("bar.cornerStyle", 2);
    l = f.layout(1920);
    CHECK(!l.corners && near(l.background.x, 0) && near(l.barHeight, 40));
    f.config.set("bar.cornerStyle", 0);

    // showBackground: false also removes the round decorators.
    f.config.set("bar.showBackground", false);
    CHECK(!f.layout(1920).corners);
    f.config.set("bar.showBackground", true);

    // Bottom bar: content sits below the corner strip.
    f.config.set("bar.bottom", true);
    l = f.layout(1920);
    CHECK(near(l.contentTop, 23) && near(l.leftCorner.y, 0));
    f.config.set("bar.autoHide.enable", true);
    l = f.layout(1920);
    CHECK(near(l.contentTop, 63) && l.exclusiveZone == 0);
    f.config.set("bar.bottom", false);

    // Auto-hide on top: hidden above the screen, shown on hover/super.
    l = f.layout(1920);
    CHECK(near(l.contentTop, -40) && near(l.inputRegion.y, -42) && near(l.inputRegion.bottom(), 2));
    in = defaultInputs();
    in.pointerInside = true;
    l = f.layout(1920, in);
    CHECK(near(l.contentTop, 0) && l.exclusiveZone == 0);  // pushWindows false
    f.config.set("bar.autoHide.pushWindows", true);
    CHECK(f.layout(1920, in).exclusiveZone == 40);
    in = defaultInputs();
    in.superHeld = true;
    CHECK(near(f.layout(1920, in).contentTop, 0));
    f.config.set("bar.autoHide.enable", false);

    f.config.set("interactions.deadPixelWorkaround.enable", true);
    l = f.layout(1920);
    CHECK(l.marginRight == -1 && l.marginBottom == 0);
    f.config.set("bar.bottom", true);
    CHECK(f.layout(1920).marginBottom == -1);
    f.config.set("bar.bottom", false);
    f.config.set("interactions.deadPixelWorkaround.enable", false);

    // Policies hide the left sidebar button.
    f.config.set("policies.ai", 0);
    f.config.set("policies.weeb", 0);
    l = f.layout(1920);
    CHECK(!l.leftButtonVisible && near(l.activeWindow.x, 33));
    f.config.set("policies.ai", 1);
    f.config.set("policies.weeb", 1);

    // numberMap and alwaysShowNumbers
    f.config.set("bar.workspaces.alwaysShowNumbers", true);
    CHECK(f.layout(1920).showNumbers);
    in = defaultInputs();
    in.screenLocked = true;
    CHECK(!f.layout(1920, in).showNumbers);
    CHECK(!f.layout(1920, in).visible);
    in = defaultInputs();
    in.barOpen = false;
    CHECK(!f.layout(1920, in).visible);

    // Utility buttons follow config order and visibility.
    f.config.set("bar.utilButtons.showMicToggle", true);
    f.config.set("bar.utilButtons.showScreenSnip", false);
    l = f.layout(1920);
    CHECK(l.utilButtonList.size() == 3);
    CHECK(l.utilButtonList[0].kind == UtilKind::Keyboard && l.utilButtonList[1].kind == UtilKind::Mic);
}

void testHitTesting(const fs::path& dir) {
    Fixture f(dir / "hits.json");
    const BarLayout l = f.layout(1920);
    BarHit hit = hitTestBar(l, 908 + 13, 20);
    CHECK(hit.region == BarRegion::Workspaces && hit.index == 3);
    CHECK(workspaceHoverIndex(l, 830) == 0 && workspaceHoverIndex(l, 1089.9) == 9);
    hit = hitTestBar(l, 1389 + 13, 20);
    CHECK(hit.region == BarRegion::UtilButton && hit.index == 1);
    CHECK(hitTestBar(l, 1200, 20).region == BarRegion::Clock);
    CHECK(hitTestBar(l, 1096, 20).region == BarRegion::RightCenterGroup);  // group padding
    CHECK(hitTestBar(l, 1353, 20).region == BarRegion::RightCenterGroup);  // spacing
    CHECK(hitTestBar(l, 30, 20).region == BarRegion::LeftSidebarButton);
    CHECK(hitTestBar(l, 200, 20).region == BarRegion::LeftSide);
    CHECK(hitTestBar(l, 1700, 20).region == BarRegion::RightSide);
    CHECK(hitTestBar(l, 1870, 20).region == BarRegion::RightSidebarButton);
    CHECK(hitTestBar(l, 700, 20).region == BarRegion::Media);
    CHECK(hitTestBar(l, 480, 20).region == BarRegion::Resources);
    CHECK(hitTestBar(l, 823, 20).region == BarRegion::None);  // Row spacing
    CHECK(hitTestBar(l, 100, 50).region == BarRegion::None);  // corner strip
    BarInputs locked = defaultInputs();
    locked.screenLocked = true;
    CHECK(hitTestBar(f.layout(1920, locked), 500, 20).region == BarRegion::None);
}

void testHyprland() {
    HyprlandSnapshot s;
    CHECK(parseMonitorsJson(R"([{"id":0,"name":"DP-2","focused":true,
        "activeWorkspace":{"id":13,"name":"13"},"specialWorkspace":{"id":0,"name":""}},
        {"id":1,"name":"HDMI-A-1","focused":false,
        "activeWorkspace":{"id":2,"name":"2"},"specialWorkspace":{"id":-98,"name":"special:magic"}}])", s));
    CHECK(s.monitors.size() == 2 && s.monitors[0].activeWorkspace == 13);
    CHECK(parseWorkspacesJson(R"([{"id":11},{"id":13},{"id":15},{"id":2},{"id":-98}])", s));
    CHECK(parseClientsJson(R"([
        {"address":"0x1","class":"kitty","title":"shell","workspace":{"id":13},"size":[800,600]},
        {"address":"0x2","class":"helium","title":"web","workspace":{"id":13},"size":[1900,1000]},
        {"address":"0x3","class":"discord","title":"chat","workspace":{"id":2},"size":[100,100]}])", s));
    CHECK(parseActiveWindowJson(R"({"address":"0x1","class":"kitty","title":"shell","workspace":{"id":13},"size":[800,600]})", s));
    CHECK(s.activeWindow && s.activeWindow->windowClass == "kitty");
    CHECK(biggestWindowForWorkspace(s, 13)->windowClass == "helium");
    CHECK(biggestWindowForWorkspace(s, 99) == nullptr);
    CHECK(!parseMonitorsJson("not json", s));

    WorkspaceView v = computeWorkspaceView(s, "DP-2", 10);
    CHECK(v.group == 1 && v.activeIndex == 2 && v.ids.front() == 11 && v.ids.back() == 20);
    CHECK(v.occupied[0] && v.occupied[2] && v.occupied[4] && !v.occupied[1]);
    CHECK(!v.specialActive);
    // Focused monitor with an activated window: the focused window's text.
    CHECK(!v.appFallback && v.appText == "kitty" && v.titleText == "shell");

    // Other monitor: biggest window of its workspace, special workspace name stripped.
    v = computeWorkspaceView(s, "HDMI-A-1", 10);
    CHECK(v.group == 0 && v.activeIndex == 1);
    CHECK(v.appText == "discord" && v.specialActive && v.specialName == "magic");

    // No activated window: the active workspace is "fake" (not occupied).
    CHECK(parseActiveWindowJson("{}", s));
    CHECK(!s.activeWindow);
    v = computeWorkspaceView(s, "DP-2", 10);
    CHECK(v.fakeWorkspace == 13 && !v.occupied[2] && v.occupied[0]);
    CHECK(v.appText == "helium");  // falls back to the biggest window
    s.windows.clear();
    v = computeWorkspaceView(s, "DP-2", 10);
    CHECK(v.appFallback && v.titleFallback && v.activeWorkspace == 13);
    v = computeWorkspaceView(s, "unknown", 5);
    CHECK(v.activeWorkspace == 1 && v.ids.size() == 5);

    // Event stream framing keeps partial lines.
    std::string buffer = "workspace>>3\nactivewindow>>kitty,sh";
    auto lines = takeEventLines(buffer);
    CHECK(lines.size() == 1 && lines[0] == "workspace>>3" && buffer == "activewindow>>kitty,sh");
    buffer += "ell\n";
    lines = takeEventLines(buffer);
    CHECK(lines.size() == 1 && eventName(lines[0]) == "activewindow" && eventData(lines[0]) == "kitty,shell");
    CHECK(buffer.empty());

    CHECK(focusWorkspaceDispatch(4) == "hl.dsp.focus({workspace = 4})");
    CHECK(focusRelativeWorkspaceDispatch(1) == "hl.dsp.focus({workspace = \"r+1\"})");
    CHECK(focusRelativeWorkspaceDispatch(-1) == "hl.dsp.focus({workspace = \"r-1\"})");
}

void testXkb() {
    XkbState xkb;
    CHECK(parseDevicesJson(R"json({"keyboards":[
        {"name":"a","layout":"de","active_keymap":"German","main":false},
        {"name":"b","layout":"us,ru","variant":",phonetic","options":"grp:win_space_toggle",
         "active_layout_index":1,"active_keymap":"English (US)","main":true}]})json", xkb));
    CHECK(xkb.layoutCodes.size() == 2 && xkb.layoutCodes[1] == "ru");
    // The main keyboard's lists, for the layout menu and Settings.
    CHECK(xkb.layoutList == "us,ru" && xkb.variantList == ",phonetic" && xkb.optionList == "grp:win_space_toggle");
    CHECK(xkb.activeIndex == 1 && xkb.mainKeyboard == "b");
    const std::string baseLst =
        "! model\n  pc104           Generic 104-key PC\n"
        "! layout\n  us              English (US)\n  ru              Russian\n"
        "! variant\n  chr             us: Cherokee\n  phonetic        ru: Russian (phonetic)\n";
    resolveLayoutCode(xkb, baseLst);
    CHECK(xkb.currentLayoutCode == "us");
    xkb.currentLayoutName = "Russian (phonetic)";
    resolveLayoutCode(xkb, baseLst);
    CHECK(xkb.currentLayoutCode == "ru:phonetic");
    CHECK(xkb.cache.count("Russian (phonetic)") == 1);
    CHECK(abbreviateLayoutCode("ru:phonetic") == "ru\nphon");
    CHECK(abbreviateLayoutCode("de-latin1") == "de");
    CHECK(abbreviateLayoutCode("us") == "us");
}

void testSystem(const fs::path& dir) {
    // Battery: peripheral batteries (scope=Device) are ignored.
    const fs::path power = dir / "power_supply";
    writeFile(power / "hidpp_battery_0" / "type", "Battery\n");
    writeFile(power / "hidpp_battery_0" / "scope", "Device\n");
    writeFile(power / "hidpp_battery_0" / "capacity", "90\n");
    CHECK(!readBatteryInfo(power).available);
    writeFile(power / "BAT0" / "type", "Battery\n");
    writeFile(power / "BAT0" / "capacity", "55\n");
    writeFile(power / "BAT0" / "status", "Charging\n");
    BatteryInfo battery = readBatteryInfo(power);
    CHECK(battery.available && near(battery.percentage, 0.55) && battery.charging);
    writeFile(power / "BAT0" / "status", "Full\n");
    CHECK(!readBatteryInfo(power).charging);
    CHECK(!readBatteryInfo(dir / "missing").available);

    // Resources
    ResourceSampler sampler;
    const std::string meminfo = "MemTotal:       1000 kB\nMemAvailable:    250 kB\nSwapTotal:       200 kB\nSwapFree:        150 kB\n";
    ResourceUsage usage = sampler.sample(meminfo, "cpu  10 0 10 80 0 0 0 0 0 0\ncpu0 1 2\n");
    CHECK(near(usage.memoryUsedPercentage, 0.75) && near(usage.swapUsedPercentage, 0.25) && near(usage.cpuUsage, 0));
    usage = sampler.sample(meminfo, "cpu  40 0 20 140 0 0 0 0 0 0\n");
    CHECK(near(usage.cpuUsage, 1 - 60.0 / 100.0));
    // ResourceUsage.qml: missing SwapTotal defaults to 1 and SwapFree to 0.
    CHECK(near(sampler.sample("MemTotal: 10 kB\nMemAvailable: 5 kB\n", "").swapUsedPercentage, 1));
    CHECK(near(sampler.sample("MemTotal: 10 kB\nSwapTotal: 0 kB\n", "").swapUsedPercentage, 0));

    // Network (Network.qml string matching, including its ethernet rule)
    NetworkInfo net;
    parseConnectionType("wifi:connected\nethernet:unavailable\nloopback:connected (externally)\nfull\n", net);
    CHECK(!net.ethernet && net.wifiStatus == "connected");
    parseConnectionType("wifi:connected\nlimited\n", net);
    CHECK(net.wifiStatus == "limited");
    parseConnectionType("ethernet:connected\nwifi:unavailable\nfull\n", net);
    CHECK(net.ethernet && net.wifiStatus == "disabled");
    CHECK(networkMaterialSymbol(net) == "lan");
    net = NetworkInfo{};
    net.wifiEnabled = true;
    net.wifiStatus = "connected";
    net.strength = parseActiveSignal("no:30:2412:Other\nyes:70:5180:Home\n");
    CHECK(net.strength == 70 && networkMaterialSymbol(net) == "network_wifi");
    net.strength = 90;
    CHECK(networkMaterialSymbol(net) == "signal_wifi_4_bar");
    net.strength = 10;
    CHECK(networkMaterialSymbol(net) == "signal_wifi_0_bar");
    net.wifiStatus = "connecting";
    CHECK(networkMaterialSymbol(net) == "signal_wifi_statusbar_not_connected");
    net.wifiStatus = "limited";
    CHECK(networkMaterialSymbol(net) == "signal_wifi_bad");

    // Bluetooth from sysfs
    const fs::path bt = dir / "bluetooth";
    const fs::path rfkill = dir / "rfkill";
    CHECK(!readBluetoothInfo(bt, rfkill).available);
    fs::create_directories(bt / "hci0");
    writeFile(rfkill / "rfkill0" / "type", "bluetooth\n");
    writeFile(rfkill / "rfkill0" / "soft", "1\n");
    writeFile(rfkill / "rfkill0" / "hard", "0\n");
    BluetoothInfo info = readBluetoothInfo(bt, rfkill);
    CHECK(info.available && !info.enabled && bluetoothMaterialSymbol(info) == "bluetooth_disabled");
    writeFile(rfkill / "rfkill0" / "soft", "0\n");
    CHECK(bluetoothMaterialSymbol(readBluetoothInfo(bt, rfkill)) == "bluetooth");
    fs::create_directories(bt / "hci0:256");
    CHECK(bluetoothMaterialSymbol(readBluetoothInfo(bt, rfkill)) == "bluetooth_connected");

    // Audio
    WpctlVolume vol = parseWpctlVolume("Volume: 0.40 [MUTED]\n");
    CHECK(vol.valid && near(vol.volume, 0.4) && vol.muted);
    vol = parseWpctlVolume("Volume: 1.00\n");
    CHECK(vol.valid && !vol.muted);
    CHECK(!parseWpctlVolume("").valid);
    CHECK(near(steppedVolume(0.05, true), 0.06) && near(steppedVolume(0.5, true), 0.52));
    CHECK(near(steppedVolume(0.995, true), 1.0) && near(steppedVolume(0.005, false), 0.0));

    // os-release: single quotes (the dot-changes fix), double quotes, bare.
    CHECK(distroIconName("NAME='Gentoo'\nID='gentoo'\n") == "gentoo-symbolic");
    CHECK(distroIconName("ID=\"arch\"\n") == "arch-symbolic");
    CHECK(distroIconName("ID=popos\n") == "ubuntu-symbolic");
    CHECK(distroIconName("ID=opensuse-tumbleweed\n") == "linux-symbolic");
    CHECK(distroIconName("ID=arch\nPRETTY_NAME=\"Nyarch Linux\"\n") == "nyarch-symbolic");
    CHECK(parseOsReleaseId("VERSION_ID=1\n") == "unknown");
}

void testDateTime() {
    std::tm tm{};
    tm.tm_year = 126;
    tm.tm_mon = 5;
    tm.tm_mday = 15;
    tm.tm_hour = 13;
    tm.tm_min = 4;
    tm.tm_sec = 5;
    tm.tm_isdst = -1;
    const std::time_t t = std::mktime(&tm);
    CHECK(formatDateTime(t, "hh:mm") == "13:04");
    CHECK(formatDateTime(t, "h:mm ap") == "1:04 pm");
    CHECK(formatDateTime(t, "hh:mm AP") == "01:04 PM");
    CHECK(formatDateTime(t, "HH:mm:ss") == "13:04:05");
    CHECK(formatDateTime(t, "ddd, dd/MM") == "Mon, 15/06");
    CHECK(formatDateTime(t, "dddd, d MMMM yyyy") == "Monday, 15 June 2026");
    CHECK(formatDateTime(t, "dd/MM/yy") == "15/06/26");
    CHECK(formatDateTime(t, "'week' d") == "week 15");
}

void testTextStyles() {
    Theme theme;
    const TextStyle digits = styledText(theme, "42", 15);
    CHECK(digits.family == theme.fontFamily.numbers && digits.variations.empty());
    const TextStyle words = styledText(theme, "No media", 15);
    CHECK(words.family == theme.fontFamily.main && words.variations == "wght=450,wdth=100");
    const TextStyle symbol = materialSymbol(theme, 19, 1);
    CHECK(symbol.family == theme.fontFamily.iconMaterial && symbol.variations == "FILL=1,opsz=19,wght=600");
    CHECK(materialSymbol(theme, 17, 0).variations == "FILL=0,opsz=17,wght=400");
}

// Alpha coverage of an icon rendered into a size x size A8 surface.
double coverage(const SvgIcon& icon, int size, int px, int py) {
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_A8, size, size);
    cairo_t* cr = cairo_create(surface);
    cairo_set_source_rgba(cr, 0, 0, 0, 1);
    icon.render(cr, 0, 0, size, size);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    const unsigned char* data = cairo_image_surface_get_data(surface);
    const double value = data[py * cairo_image_surface_get_stride(surface) + px] / 255.0;
    cairo_surface_destroy(surface);
    return value;
}

void testSvgIcon(const Paths& paths) {
    SvgIcon icon;
    // Square in the left half, editor/defs content ignored, hidden element skipped.
    CHECK(icon.parse(R"svg(<?xml version="1.0"?><!-- c -->
        <svg viewBox="0 0 10 10" xmlns="http://www.w3.org/2000/svg">
        <defs><linearGradient id="g"><stop offset="0"/></linearGradient><path d="M0 0H10V10Z"/></defs>
        <sodipodi:namedview id="n"/>
        <path d="M0 0h5v10H0z" style="fill:url(#g)"/>
        <rect x="5" y="0" width="5" height="10" display="none"/>
        </svg>)svg"));
    CHECK(near(icon.viewWidth(), 10));
    CHECK(coverage(icon, 20, 2, 10) > 0.99);
    CHECK(coverage(icon, 20, 17, 10) < 0.01);

    // Transforms, circles, fill="none" + stroke, evenodd holes, relative arcs.
    CHECK(icon.parse(R"svg(<svg width="20" height="20">
        <g transform="translate(10,10)"><circle r="4"/></g>
        <path fill="none" stroke="#000" stroke-width="2" d="M0 1H20"/>
        <path fill-rule="evenodd" d="M0 12h8v8h-8z M2 14h4v4h-4z"/>
        <path d="M12 16a4 4 0 1 0 8 0a4 4 0 1 0 -8 0z"/>
        </svg>)svg"));
    CHECK(coverage(icon, 20, 10, 10) > 0.99);  // translated circle centre
    CHECK(coverage(icon, 20, 10, 1) > 0.99);   // stroke
    CHECK(coverage(icon, 20, 10, 4) < 0.01);   // fill="none" area
    CHECK(coverage(icon, 20, 1, 13) > 0.99);   // evenodd ring
    CHECK(coverage(icon, 20, 4, 16) < 0.01);   // evenodd hole
    CHECK(coverage(icon, 20, 16, 16) > 0.99);  // arc-built circle
    CHECK(!icon.parse("not svg"));
    CHECK(icon.empty());

    // Every bundled icon parses.
    for (const auto& entry : fs::recursive_directory_iterator(paths.iconsDir())) {
        if (!entry.is_regular_file() || entry.path().extension() != ".svg") continue;
        if (entry.path().filename() == "empty.svg") continue;  // Fluent's blank placeholder: nothing to draw
        std::ifstream in(entry.path());
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        SvgIcon bundled;
        const bool ok = bundled.parse(text);
        if (!ok) std::cerr << "icon failed: " << entry.path() << '\n';
        CHECK(ok);
    }
}

uint32_t pixelAt(cairo_surface_t* s, int x, int y) {
    cairo_surface_flush(s);
    uint32_t p = 0;
    std::memcpy(&p, cairo_image_surface_get_data(s) + y * cairo_image_surface_get_stride(s) + x * 4, 4);
    return p;
}

cairo_surface_t* solid(int w, int h, double r, double g, double b) {
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(s);
    cairo_set_source_rgb(cr, r, g, b);
    cairo_paint(cr);
    cairo_destroy(cr);
    return s;
}

// Module 18: the app icons of the workspaces.
void testWorkspaceIcons() {
    CHECK(workspaceIconSize(26) == 18);  // roundToEven(17.94)

    // Red, luma 76.2, towards (1, 0.5, 0) by 0.8: (112, 30, 0); cut round.
    cairo_surface_t* red = solid(40, 40, 1, 0, 0);
    cairo_surface_t* icon = colorizeWorkspaceIcon(red, 18, Color{1, 0.5, 0, 1}, 0.8);
    CHECK(cairo_image_surface_get_width(icon) == 18);
    CHECK(pixelAt(icon, 9, 9) == 0xff701e00u);
    CHECK(pixelAt(icon, 0, 0) == 0);
    cairo_surface_destroy(icon);
    icon = colorizeWorkspaceIcon(red, 18, Color{1, 1, 1, 1}, 0);
    CHECK(pixelAt(icon, 9, 9) == 0xffff0000u);
    cairo_surface_destroy(icon);
    cairo_surface_destroy(red);
    // Not square: it fits.
    cairo_surface_t* wide = solid(40, 20, 1, 1, 1);
    icon = colorizeWorkspaceIcon(wide, 18, Color{1, 1, 1, 1}, 0);
    CHECK(pixelAt(icon, 9, 9) == 0xffffffffu && pixelAt(icon, 9, 2) == 0);
    cairo_surface_destroy(icon);
    cairo_surface_destroy(wide);

    int loads = 0;
    WorkspaceIcons icons([&loads](const std::string& name, int pixels) {
        ++loads;
        return name == "none" ? nullptr : solid(pixels, pixels, 0, 1, 0);
    });
    icons.setTint(Color{1, 1, 1, 1}, 0.8);
    icons.setCapacity(3);
    CHECK(icons.get("a", 18, false) == nullptr && loads == 0);
    cairo_surface_t* a = icons.get("a", 18);
    CHECK(a && icons.get("a", 18) == a && icons.get("a", 18, false) == a && loads == 1);
    icons.get("none", 18);
    CHECK(icons.get("none", 18) == nullptr && loads == 2);  // asked for once
    icons.get("b", 18);
    icons.get("a", 18);  // used again: "none" is now the oldest
    icons.get("c", 18);
    CHECK(icons.size() == 3 && loads == 4);
    CHECK(icons.get("a", 18, false) == a);
    icons.get("none", 18);
    CHECK(loads == 5);
    icons.setTint(Color{1, 1, 1, 1}, 0.8);
    CHECK(icons.size() == 3);
    icons.setTint(Color{1, 1, 1, 1}, 0.5);
    CHECK(icons.size() == 0);

    // biggestWindowForWorkspace: the first of the biggest, none without an area.
    HyprlandSnapshot snapshot;
    CHECK(parseClientsJson(R"([{"address":"1","class":"small","workspace":{"id":2},"size":[10,10]},
        {"address":"2","class":"big","workspace":{"id":2},"size":[100,10]},
        {"address":"3","class":"same","workspace":{"id":2},"size":[10,100]},
        {"address":"4","class":"other","workspace":{"id":3},"size":[900,900]},
        {"address":"5","class":"empty","workspace":{"id":4},"size":[0,0]}])", snapshot));
    CHECK(biggestWindowForWorkspace(snapshot, 2) && biggestWindowForWorkspace(snapshot, 2)->windowClass == "big");
    CHECK(!biggestWindowForWorkspace(snapshot, 4) && !biggestWindowForWorkspace(snapshot, 1));
}

// SysTray: the rig's measurements (1 pinned, 8 in the menu): button 35 px
// (expand_more 18.9 + 16), item 20, "•" 7.4 -> 8, 15 apart, 5 px left of the
// right sidebar button: x 1726, width 93 at a button x of 1824.
void testTray(const fs::path& dir) {
    Fixture f(dir / "tray.json");
    TrayItem pinned;
    pinned.id = "Fcitx";
    TrayItem other;
    other.id = "cnmmail";
    BarInputs in = defaultInputs();
    const BarLayout plain = f.layout(1920, in);
    CHECK(!plain.trayVisible || (!plain.trayOverflowVisible && plain.trayItems.empty() && !plain.traySeparatorVisible));

    in.trayPinned = {&pinned};
    in.trayUnpinned = {&other};
    in.trayAny = true;
    const NaturalWidth natural = [](const std::string& text, const TextStyle&) {
        return text == "expand_more" ? 18.9 : text == "•" ? 7.4 : 0.0;
    };
    f.theme.applyConfig(f.config);
    const BarLayout l = computeBarLayout(f.config, f.theme, 1920, in, stubMeasure, natural);
    CHECK(l.trayVisible && l.trayOverflowVisible && l.traySeparatorVisible);
    const double right = l.rightButton.x - 5;
    CHECK(near(l.tray.w, 93) && near(l.tray.x, right - 93));
    CHECK(near(l.trayOverflowButton.x, l.tray.x) && near(l.trayOverflowButton.w, 35));
    CHECK(near(l.trayOverflowButton.h, l.barHeight));
    CHECK(near(l.trayOverflowBackground.x, l.tray.x + 6) && near(l.trayOverflowBackground.w, 24));
    CHECK(near(l.trayOverflowBackground.y, l.contentTop + 8));
    CHECK(l.trayItems.size() == 1 && near(l.trayItems[0].x, l.tray.x + 50) && near(l.trayItems[0].w, 20));
    CHECK(near(l.traySeparator.x, l.tray.x + 85) && near(l.traySeparator.w, 8));

    // Hit testing: the chevron, the item, and the gap between them (the row behind).
    const double cy = l.contentTop + l.barHeight / 2;
    CHECK(hitTestBar(l, l.tray.x + 17, cy).region == BarRegion::TrayOverflow);
    const BarHit hit = hitTestBar(l, l.trayItems[0].x + 10, cy);
    CHECK(hit.region == BarRegion::TrayItem && hit.index == 0);
    CHECK(hitTestBar(l, l.tray.x + 42, cy).region == BarRegion::RightSide);

    // Nothing in the menu: no chevron; the item moves to the tray's left.
    in.trayUnpinned.clear();
    const BarLayout noMenu = computeBarLayout(f.config, f.theme, 1920, in, stubMeasure, natural);
    CHECK(!noMenu.trayOverflowVisible && near(noMenu.tray.w, 43) && near(noMenu.trayItems[0].x, noMenu.tray.x));
    // No items at all: the separator goes too.
    in.trayPinned.clear();
    in.trayAny = false;
    const BarLayout none = computeBarLayout(f.config, f.theme, 1920, in, stubMeasure, natural);
    CHECK(!none.traySeparatorVisible && none.trayItems.empty());
}

}  // namespace

// A child blocked on a full, unread pipe must not block cancel() or the destructor.
void testChildCancel() {
    const std::vector<std::string> flood{"bash", "-c", "trap '' TERM; exec yes 2>/dev/null"};
    {
        ChildProcess child;
        CHECK(child.start(flood, true));
        usleep(100000);
        child.cancel();
        CHECK(!child.running());
        CHECK(child.start(flood, true));  // usable at once
        usleep(100000);
    }  // ~ChildProcess returns (the test would time out otherwise)
}

int main() {
    testChildCancel();
    const fs::path dir = fs::temp_directory_path() / ("codenamemeep-bar-" + std::to_string(getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);

    testDefaultGeometry(dir);
    testVariants(dir);
    testHitTesting(dir);
    testTray(dir);
    testHyprland();
    testXkb();
    testSystem(dir / "sys");
    testDateTime();
    testTextStyles();
    testSvgIcon(Paths::detect());
    testWorkspaceIcons();

    fs::remove_all(dir);
    if (failures == 0) std::cout << "bar: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
