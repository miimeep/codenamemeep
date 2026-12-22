// Bar hover popups, on-screen keyboard, session screen, cheatsheet, the apps.*
// kcm fallback and Real-ESRGAN detection.
#include <cairo/cairo.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "bar/hoverpopup.h"
#include "bar/system.h"
#include "cheatsheet/cheatsheet.h"
#include "foundation/paths.h"
#include "osk/osk.h"
#include "services/apps.h"
#include "session/session.h"

using namespace codenamemeep;
namespace fs = std::filesystem;

namespace {

int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            ++failures;                                                 \
            std::cerr << "FAIL line " << __LINE__ << ": " #cond << '\n'; \
        }                                                               \
    } while (0)

void write(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << text << '\n';
}

fs::path scratch() {
    const fs::path root = fs::temp_directory_path() / ("cnm-shell-test-" + std::to_string(::getpid()));
    fs::remove_all(root);
    fs::create_directories(root);
    return root;
}

// ------------------------------------------------------------------ popups

void testBattery(const fs::path& root) {
    const fs::path bat = root / "power" / "BAT0";
    write(bat / "type", "Battery");
    write(bat / "capacity", "50");
    write(bat / "status", "Discharging");
    write(bat / "energy_now", "25000000");          // 25 Wh
    write(bat / "energy_full", "50000000");         // 50 Wh
    write(bat / "energy_full_design", "62500000");  // health 80 %
    write(bat / "power_now", "12500000");           // 12.5 W: 2 h left
    const BatteryInfo info = readBatteryInfo(root / "power");
    CHECK(info.available && info.chargeState == 2 && !info.charging);
    CHECK(std::abs(info.energyRate - 12.5) < 1e-9);
    CHECK(std::abs(info.health - 80) < 1e-9);
    CHECK(std::abs(info.timeToEmpty - 7200) < 1e-6);

    const Translation tr;
    HoverPopupContent c = batteryPopupContent(info, tr);
    CHECK(c.columns.size() == 1);
    if (c.columns.size() == 1) {
        const auto& rows = c.columns[0].rows;
        CHECK(rows.size() == 3);
        if (rows.size() == 3) {
            CHECK(rows[0].label == "Time to empty:" && rows[0].value == "2h, 0m");
            CHECK(rows[1].label == "Discharging:" && rows[1].value == "12.50W");
            CHECK(rows[2].label == "Health:" && rows[2].value == "80.0%");
        }
    }
    // Full: no time row, "Fully charged" without a value.
    BatteryInfo full = info;
    full.chargeState = 4;
    c = batteryPopupContent(full, tr);
    CHECK(c.columns[0].rows.size() == 2 && c.columns[0].rows[0].label == "Fully charged" &&
          c.columns[0].rows[0].value.empty());

    // charge_* + current_now × voltage_now batteries.
    const fs::path bat1 = root / "power2" / "BAT1";
    write(bat1 / "type", "Battery");
    write(bat1 / "capacity", "90");
    write(bat1 / "status", "Charging");
    write(bat1 / "voltage_now", "10000000");  // 10 V
    write(bat1 / "charge_now", "4500000");    // 45 Wh
    write(bat1 / "charge_full", "5000000");
    write(bat1 / "charge_full_design", "5000000");
    write(bat1 / "current_now", "1000000");  // 10 W
    const BatteryInfo charging = readBatteryInfo(root / "power2");
    CHECK(charging.charging && charging.chargeState == 1);
    CHECK(std::abs(charging.energyRate - 10) < 1e-6 && std::abs(charging.timeToFull - 1800) < 1e-3);
}

void testResourcesAndUptime() {
    const Translation tr;
    ResourceUsage u;
    u.memoryTotalKb = 16 * 1024 * 1024;
    u.memoryFreeKb = 4 * 1024 * 1024;
    u.swapTotalKb = 1;  // no swap
    u.cpuUsage = 0.256;
    HoverPopupContent c = resourcesPopupContent(u, tr);
    CHECK(c.columns.size() == 2);  // RAM and CPU: the swap column needs swap
    CHECK(c.columns.back().rows[0].value == "26%");
    u.swapTotalKb = 8 * 1024 * 1024;
    CHECK(resourcesPopupContent(u, tr).columns.size() == 3);

    CHECK(formatUptime(59) == "0m");
    CHECK(formatUptime(3 * 86400 + 2 * 3600 + 5 * 60) == "3d, 2h, 5m");
    CHECK(formatUptime(3600) == "1h");

    const HoverPopupContent clock = clockPopupContent(0, 120, {{"water plants", false}, {"done one", true}}, tr);
    CHECK(!clock.columns.empty());
    if (!clock.columns.empty()) {
        CHECK(clock.columns[0].trailingText.find("water plants") != std::string::npos);
        CHECK(clock.columns[0].trailingText.find("done one") == std::string::npos);
    }

    // The layout puts every text inside the background.
    Theme theme;
    TextMeasurer measurer;
    const HoverPopupLayout layout = layoutHoverPopup(c, theme, measurer);
    CHECK(layout.background.w > 0 && layout.windowWidth >= layout.background.right());
    for (const PopupOp& op : layout.ops) {
        CHECK(op.box.x >= layout.background.x - 0.5 && op.box.right() <= layout.background.right() + 0.5);
    }
}

// ------------------------------------------------------------------ osk

void testOsk() {
    const fs::path layouts = fs::path(CODENAMEME_SOURCE_ROOT) / "data/osk/layouts.json";
    const OskLayoutData us = loadOskLayout(layouts, "English (US)");
    CHECK(us.name == "English (US)" && us.rows.size() >= 5);
    CHECK(loadOskLayout(layouts, "Klingon").name == "English (US)");  // defaultLayout
    CHECK(loadOskLayout(layouts, "German").name == "German");

    Theme theme;
    std::vector<std::pair<int, bool>> sent;
    int hides = 0;
    OskView view(theme, us, false,
                 {[&](int code, bool down) { sent.emplace_back(code, down); }, [&] { ++hides; }});
    view.setWidth(1920);
    CHECK(view.windowHeight() > 0 && view.background().w > 0 && view.background().w <= 1920);

    // Find the keys on screen by probing: Shift (42) and A (30).
    const Rect bg = view.background();
    auto findKey = [&](int code) -> std::pair<double, double> {
        for (double y = bg.y + 2; y < bg.bottom(); y += 4) {
            for (double x = bg.x + 2; x < bg.right(); x += 4) {
                sent.clear();
                view.press(x, y);
                view.release();
                const bool hit = !sent.empty() && sent.front().first == code;
                view.releaseAll();
                if (hit) {
                    sent.clear();
                    return {x, y};
                }
            }
        }
        return {-1, -1};
    };
    const auto a = findKey(30);
    CHECK(a.first >= 0);
    sent.clear();
    view.press(a.first, a.second);
    view.release();
    CHECK((sent == std::vector<std::pair<int, bool>>{{30, true}, {30, false}}));

    // Shift: one tap shifts the next key, a second tap within 300 ms locks caps.
    const auto shift = findKey(42);
    CHECK(shift.first >= 0);
    if (shift.first >= 0) {
        view.releaseAll();
        CHECK(view.shiftMode() == 0);
        view.press(shift.first, shift.second);
        view.release();
        CHECK(view.shiftMode() == 1);
        sent.clear();
        view.press(a.first, a.second);
        view.release();
        CHECK(view.shiftMode() == 0);  // a normal key ends a one-shot shift
        CHECK(std::find(sent.begin(), sent.end(), std::make_pair(42, false)) != sent.end());  // and lets Shift go
        view.press(shift.first, shift.second);
        view.release();
        view.press(shift.first, shift.second);
        view.release();
        CHECK(view.shiftMode() == 2);
        view.press(a.first, a.second);
        view.release();
        CHECK(view.shiftMode() == 2);  // caps lock stays
        view.releaseAll();
        CHECK(view.shiftMode() == 0);
    }
    sent.clear();
    view.releaseAll();
    CHECK(sent.empty());  // nothing held: nothing to send up
}

// ------------------------------------------------------------------ session

void testSession() {
    Theme theme;
    const Translation tr;
    TextMeasurer measurer;
    std::vector<SessionAction> ran;
    int hides = 0;
    SessionView view(theme, tr, measurer, {[&](SessionAction a) { ran.push_back(a); }, [&] { ++hides; }});
    view.setSize(1920, 1080);
    CHECK(view.focused() == 0);
    view.key(XKB_KEY_Right);
    view.key(XKB_KEY_Right);
    CHECK(view.focused() == 2);  // Lock, Sleep, Logout
    view.key(XKB_KEY_Down);
    CHECK(view.focused() == 6);  // the second row: Reboot
    view.key(XKB_KEY_Return);
    CHECK(ran.size() == 1 && ran[0] == SessionAction::Reboot);
    view.key(XKB_KEY_Escape);
    CHECK(hides >= 1);
    const int before = hides;
    view.press(5, 5);  // outside every button
    view.release(5, 5);
    CHECK(hides == before + 1 && ran.size() == 1);

    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1920, 1080);
    cairo_t* cr = cairo_create(surface);
    view.setWarnings(true, true);
    view.draw(cr);  // draws without crashing, warnings included
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
}

// ------------------------------------------------------------------ cheatsheet

void testCheatsheet() {
    const std::string json = R"([
        {"modmask": 64, "key": "Slash", "description": "Shell: Toggle cheatsheet"},
        {"modmask": 64, "key": "1", "description": "Workspace: Focus workspace 1"},
        {"modmask": 64, "key": "2", "description": "Workspace: Focus workspace 2"},
        {"modmask": 65, "key": "Left", "description": "Window: Move left"},
        {"modmask": 65, "key": "Right", "description": "Window: Move right"},
        {"modmask": 0, "key": "Print", "description": "Screenshot"},
        {"modmask": 64, "key": "Q", "description": ""}
    ])";
    const std::vector<HyprBind> binds = parseBindsJson(json);
    CHECK(binds.size() == 7);
    CHECK(parseBindsJson("not json").empty());
    CHECK((bindCategories(binds) == std::vector<std::string>{"Shell", "Workspace", "Window"}));

    const std::vector<CheatCategory> cats = cheatsheetCategories(binds, {});
    CHECK(cats.size() == 4);
    if (cats.size() == 4) {
        CHECK(cats[0].title == "Shell" && cats[0].lines.size() == 1);
        CHECK(cats[0].lines[0].key == "/" && cats[0].lines[0].comment == "Toggle cheatsheet");
        // 1..0 fold into one <Number> line, Left/Right into <Direction>.
        CHECK(cats[1].lines.size() == 1 && cats[1].lines[0].key == "<Number>" &&
              cats[1].lines[0].comment == "Focus workspace <Number>");
        CHECK(cats[2].lines.size() == 1 && cats[2].lines[0].key == "<Direction>" &&
              cats[2].lines[0].comment == "Move <Direction>");
        CHECK(cats[3].title == "Uncategorized" && cats[3].lines.size() == 1 && cats[3].lines[0].mods.empty());
    }
    CheatsheetOptions split;
    split.splitButtons = true;
    const auto splitCats = cheatsheetCategories(binds, split);
    CHECK(!splitCats.empty() && splitCats[2].lines[0].mods.size() == 2);  // Super, Shift

    Theme theme;
    const Translation tr;
    TextMeasurer measurer;
    int hides = 0;
    CheatsheetView view(theme, tr, measurer, cats, {}, {[&] { ++hides; }});
    view.setSize(1920, 1080);
    CHECK(view.background().w > 0 && view.background().w < 1920);
    view.key(XKB_KEY_Escape);
    CHECK(hides == 1);
    view.press(2, 2);  // outside the card
    view.release(2, 2);
    CHECK(hides == 2);
    view.scroll(120);  // no crash when everything fits
}

// ------------------------------------------------------------------ apps / esrgan

void testAppCommands() {
    CHECK(appCommandScript("pavucontrol") == "pavucontrol");
    const std::string net = appCommandScript("kcmshell6 kcm_networkmanagement", "foot");
    CHECK(net.find("kcmshell6 --list") != std::string::npos);
    CHECK(net.find("nm-connection-editor") != std::string::npos);
    CHECK(net.find("exec foot nmtui") != std::string::npos);
    CHECK(net.find("exec kcmshell6 kcm_networkmanagement") != std::string::npos);
    const std::string bt = appCommandScript("kcmshell6 kcm_bluetooth");
    CHECK(bt.find("blueman-manager") != std::string::npos);
    CHECK(appCommandScript("kcmshell6 kcm_users").find("notify-send") != std::string::npos);

    // The fallback really runs: no kcmshell6 on this PATH, a fake nm-connection-editor.
    const fs::path root = scratch();
    write(root / "bin" / "nm-connection-editor", "#!/bin/sh\necho EDITOR-RAN");
    fs::permissions(root / "bin" / "nm-connection-editor", fs::perms::owner_all);
    const std::string cmd = "PATH='" + (root / "bin").string() + ":/usr/bin:/bin' bash -c '"
                          + std::string("eval \"$0\"' '") + net + "' > '" + (root / "out").string() + "' 2>&1";
    // Paths with quotes would break this; the scratch dir has none.
    if (net.find('\'') == std::string::npos) {
        CHECK(std::system(cmd.c_str()) == 0);
        std::ifstream out(root / "out");
        std::string line;
        std::getline(out, line);
        CHECK(line == "EDITOR-RAN");
    }
    fs::remove_all(root);
}

void testRealEsrgan() {
    const fs::path root = scratch();
    setenv("CODENAMEMEEP_REALESRGAN_DIR", (root / "esrgan").c_str(), 1);
    setenv("PATH", (root / "nobin").c_str(), 1);
    Paths paths = Paths::detect();
    paths.configHome = root / "config";
    CHECK(paths.findRealEsrgan().binary.empty());
    write(root / "esrgan" / "realesrgan-ncnn-vulkan", "#!/bin/sh");
    fs::permissions(root / "esrgan" / "realesrgan-ncnn-vulkan", fs::perms::owner_all);
    CHECK(paths.findRealEsrgan().binary.empty());  // no models yet
    write(root / "esrgan" / "models" / "realesr-animevideov3-x2.param", "");
    CHECK(paths.findRealEsrgan().binary == root / "esrgan" / "realesrgan-ncnn-vulkan");
    CHECK(paths.findRealEsrgan().models == root / "esrgan" / "models");

    // A packaged binary on PATH with its models under share/.
    unsetenv("CODENAMEMEEP_REALESRGAN_DIR");
    Paths other = Paths::detect();
    other.dataHome = root / "data";
    other.configHome = root / "config";
    write(root / "usr" / "bin" / "realesrgan-ncnn-vulkan", "#!/bin/sh");
    fs::permissions(root / "usr" / "bin" / "realesrgan-ncnn-vulkan", fs::perms::owner_all);
    write(root / "usr" / "share" / "realesrgan-ncnn-vulkan" / "models" / "realesrgan-x4plus.param", "");
    setenv("PATH", (root / "usr" / "bin").c_str(), 1);
    CHECK(other.findRealEsrgan().models == root / "usr" / "share" / "realesrgan-ncnn-vulkan" / "models");
    fs::remove_all(root);
}

// SHELL_TEST_PNG=DIR: pictures of the new surfaces in the bundled default
// colours, for checking them by eye without a compositor.
void dumpPictures(const fs::path& dir) {
    fs::create_directories(dir);
    Theme theme;
    theme.loadGenerated(fs::path(CODENAMEME_SOURCE_ROOT) / "data/colors.default.json");
    const Translation tr;
    TextMeasurer measurer;
    auto save = [&](const std::string& name, int w, int h, const std::function<void(cairo_t*)>& paint) {
        cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
        cairo_t* cr = cairo_create(surface);
        cairo_set_source_rgb(cr, 0.35, 0.35, 0.4);  // a stand-in wallpaper
        cairo_paint(cr);
        paint(cr);
        cairo_destroy(cr);
        cairo_surface_write_to_png(surface, (dir / (name + ".png")).c_str());
        cairo_surface_destroy(surface);
    };
    BatteryInfo b;
    b.available = true;
    b.percentage = 0.5;
    b.chargeState = 2;
    b.energyRate = 12.5;
    b.timeToEmpty = 7200;
    b.health = 80;
    const HoverPopupLayout battery = layoutHoverPopup(batteryPopupContent(b, tr), theme, measurer);
    save("battery-popup", static_cast<int>(battery.windowWidth), static_cast<int>(battery.windowHeight),
         [&](cairo_t* cr) { drawHoverPopup(cr, theme, battery); });
    ResourceUsage u;
    u.memoryTotalKb = 16 * 1024 * 1024;
    u.memoryFreeKb = 5 * 1024 * 1024;
    u.swapTotalKb = 8 * 1024 * 1024;
    u.swapFreeKb = 7 * 1024 * 1024;
    u.cpuUsage = 0.23;
    const HoverPopupLayout res = layoutHoverPopup(resourcesPopupContent(u, tr), theme, measurer);
    save("resources-popup", static_cast<int>(res.windowWidth), static_cast<int>(res.windowHeight),
         [&](cairo_t* cr) { drawHoverPopup(cr, theme, res); });
    OskView osk(theme, loadOskLayout(fs::path(CODENAMEME_SOURCE_ROOT) / "data/osk/layouts.json", "English (US)"), false,
                {[](int, bool) {}, [] {}});
    osk.setWidth(1920);
    save("osk", 1920, static_cast<int>(osk.windowHeight()), [&](cairo_t* cr) { osk.draw(cr); });
    SessionView session(theme, tr, measurer, {[](SessionAction) {}, [] {}});
    session.setSize(1920, 1080);
    session.setWarnings(true, false);
    save("session", 1920, 1080, [&](cairo_t* cr) { session.draw(cr); });
    const std::string json = R"([
        {"modmask": 64, "key": "Slash", "description": "Shell: Toggle cheatsheet"},
        {"modmask": 64, "key": "K", "description": "Shell: Toggle on-screen keyboard"},
        {"modmask": 12, "key": "Delete", "description": "Shell: Toggle session menu"},
        {"modmask": 64, "key": "1", "description": "Workspace: Focus workspace 1"},
        {"modmask": 64, "key": "2", "description": "Workspace: Focus workspace 2"},
        {"modmask": 65, "key": "Left", "description": "Window: Move left"},
        {"modmask": 64, "key": "Q", "description": "Window: Close"},
        {"modmask": 64, "key": "Return", "description": "App: Terminal"},
        {"modmask": 0, "key": "Print", "description": "Screenshot"}
    ])";
    CheatsheetView cheat(theme, tr, measurer, cheatsheetCategories(parseBindsJson(json), {}), {}, {[] {}});
    cheat.setSize(1920, 1080);
    save("cheatsheet", 1920, 1080, [&](cairo_t* cr) { cheat.draw(cr); });
}

}  // namespace

int main() {
    if (const char* dir = std::getenv("SHELL_TEST_PNG")) dumpPictures(dir);
    const std::string path = std::getenv("PATH") ? std::getenv("PATH") : "";
    const fs::path root = scratch();
    testBattery(root);
    fs::remove_all(root);
    testResourcesAndUptime();
    testOsk();
    testSession();
    testCheatsheet();
    testAppCommands();
    testRealEsrgan();
    setenv("PATH", path.c_str(), 1);
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "shell: all checks passed\n";
    return 0;
}
