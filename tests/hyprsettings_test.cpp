// foundation/hyprsettings: settings.lua from the config's "hyprland" values
// (and nothing a user types can break the Lua), the monitor/bind/cursor
// readers, the xkb names, and the Bluetooth restore rule.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include <unistd.h>

#include "foundation/hyprsettings.h"
#include "services/bluez.h"

using namespace codenamemeep;
namespace fs = std::filesystem;

namespace {

int failures = 0;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond);              \
            ++failures;                                                              \
        }                                                                            \
    } while (0)

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

SettingsStore store(const char* text) {
    SettingsStore s;
    s.root() = json::parse(text);
    return s;
}

const fs::path& scratch() {
    static const fs::path dir = fs::temp_directory_path() / ("cnm-hyprsettings-test-" + std::to_string(getpid()));
    return dir;
}

// luac -p on the text: true when it parses (or luac is not installed).
bool luaParses(const std::string& text) {
    if (std::system("command -v luac >/dev/null 2>&1") != 0) return true;
    fs::create_directories(scratch());
    const fs::path file = scratch() / "settings.lua";
    std::ofstream(file) << text;
    return std::system(("luac -p '" + file.string() + "' 2>/dev/null").c_str()) == 0;
}

const char* kBaseLst =
    "! model\n  pc105           Generic 105-key PC\n\n"
    "! layout\n  us              English (US)\n  ru              Russian\n  de              German\n\n"
    "! variant\n  phonetic        ru: Russian (phonetic)\n  intl            us: English (US, intl., with dead keys)\n\n"
    "! option\n  grp                  Switching to another layout\n";

void testKeyboard() {
    // Nothing set: no input block at all, so the rest of the config keeps its say.
    const std::string empty = renderHyprSettings(store("{}"));
    CHECK(!contains(empty, "hl.config") && !contains(empty, "hl.monitor") && !contains(empty, "hl.bind"));
    CHECK(luaParses(empty));

    const XkbNames names = parseXkbNames(kBaseLst);
    CHECK(names.layouts.size() == 3 && names.layouts.at("ru") == "Russian");
    CHECK(names.variants.at("ru:phonetic") == "Russian (phonetic)");
    CHECK(checkLayouts(names, "us,ru", ",phonetic").empty());
    CHECK(checkLayouts(names, "us,r", "") == "Unknown layout: r");
    CHECK(checkLayouts(names, "us,ru", ",fonetic") == "Unknown variant for ru: fonetic");
    CHECK(!checkLayouts(names, "us", ",phonetic").empty());  // more variants than layouts
    CHECK(layoutLabel(names, "us,ru", ",phonetic", 0) == "English (US)");
    CHECK(layoutLabel(names, "us,ru", ",phonetic", 1) == "Russian (phonetic)");
    CHECK(layoutLabel(names, "us,xx", "", 1) == "xx");
    CHECK(splitList(",phonetic").size() == 2 && splitList("").empty());

    const SettingsStore kb = store(R"J({"hyprland": {"input": {"kbLayout": "us,ru", "kbVariant": ",phonetic",
        "kbOptions": "caps:escape,grp:alt_shift_toggle", "layoutSwitch": "grp:win_space_toggle"}}})J");
    const std::string lua = renderHyprSettings(kb, &names);
    CHECK(contains(lua, "kb_layout = \"us,ru\""));
    CHECK(contains(lua, "kb_variant = \",phonetic\""));
    // The old grp: option goes; the chosen switch keys come last.
    CHECK(contains(lua, "kb_options = \"caps:escape,grp:win_space_toggle\""));
    CHECK(luaParses(lua));
    // "None" keeps the other options and drops grp:.
    CHECK(mergeKbOptions("grp:caps_toggle, caps:escape", "") == "caps:escape");

    // A half-typed layout xkb does not know is left out (with the names);
    // without them it goes through when the characters are fine.
    const SettingsStore half = store(R"J({"hyprland": {"input": {"kbLayout": "us,r"}}})J");
    CHECK(!contains(renderHyprSettings(half, &names), "kb_layout"));
    CHECK(contains(renderHyprSettings(half), "kb_layout = \"us,r\""));

    // Hostile text never reaches the file.
    const SettingsStore evil = store(R"J({"hyprland": {"input": {"kbLayout": "us\") os.execute(\"rm -rf ~\") --",
        "kbOptions": "a\nb", "layoutSwitch": "grp:x\"y"}}})J");
    const std::string evilLua = renderHyprSettings(evil);
    CHECK(!contains(evilLua, "os.execute") && !contains(evilLua, "kb_layout") && !contains(evilLua, "kb_options"));
    CHECK(luaParses(evilLua));
}

void testCursorMonitorsBinds() {
    const SettingsStore c = store(R"J({"hyprland": {"cursor": {"theme": "Bibata-Modern-Ice", "size": 32}}})J");
    const std::string lua = renderHyprSettings(c);
    CHECK(contains(lua, "hl.env(\"XCURSOR_THEME\", \"Bibata-Modern-Ice\")"));
    CHECK(contains(lua, "hl.env(\"HYPRCURSOR_SIZE\", \"32\")"));
    CHECK(contains(lua, "hyprctl setcursor 'Bibata-Modern-Ice' 32"));
    CHECK(contains(lua, "hl.env(\"XCURSOR_PATH\", mine .. \":\" .. path)"));
    CHECK(luaParses(lua));
    CHECK(!contains(renderHyprSettings(store(R"J({"hyprland": {"cursor": {"theme": "x'; rm -rf ~; '"}}})J")), "XCURSOR"));
    CHECK(validCursorTheme("Adwaita") && !validCursorTheme("../etc") && !validCursorTheme(".hidden"));

    const SettingsStore m = store(R"J({"hyprland": {"monitors": [
        {"output": "DP-2", "mode": "2560x1440@74.97", "position": "0x0", "scale": 1.25, "transform": 1},
        {"output": "HDMI-A-1", "disabled": true},
        {"output": "eDP-1", "mode": "oops\")", "position": "-1920x0", "scale": 99},
        {"output": "bad name\"", "mode": "1920x1080"}]}})J");
    const std::string mon = renderHyprSettings(m);
    CHECK(contains(mon, "hl.monitor({ output = \"DP-2\", mode = \"2560x1440@74.97\", position = \"0x0\", scale = 1.25, "
                        "transform = 1 })"));
    CHECK(contains(mon, "hl.monitor({ output = \"HDMI-A-1\", disabled = true })"));
    // A bad mode falls back to preferred; the scale is clamped.
    CHECK(contains(mon, "output = \"eDP-1\", mode = \"preferred\", position = \"-1920x0\", scale = 4"));
    CHECK(!contains(mon, "bad name"));
    CHECK(luaParses(mon));
    const SettingsStore clone = store(R"J({"hyprland": {"monitors": [
        {"output": "HDMI-A-1", "mode": "1920x1080", "position": "0x0", "mirror": "eDP-1"},
        {"output": "eDP-1", "mode": "1920x1080", "mirror": "eDP-1"}]}})J");
    const std::string cloned = renderHyprSettings(clone);
    CHECK(contains(cloned, "output = \"HDMI-A-1\", mode = \"1920x1080\", position = \"0x0\", scale = 1, mirror = \"eDP-1\" })"));
    CHECK(!contains(cloned, "output = \"eDP-1\", mode = \"1920x1080\", position = \"auto\", scale = 1, mirror"));
    CHECK(luaParses(cloned));
    CHECK(monitorRuleJson(monitorRules(clone)[0]).value("mirror", std::string()) == "eDP-1");
    const std::vector<MonitorInfo> infos = parseMonitorsJson(
        R"J([{"id": 0, "name": "eDP-1", "mirrorOf": "none"}, {"id": 1, "name": "HDMI-A-1", "mirrorOf": "0"}])J");
    CHECK(infos.size() == 2 && infos[0].mirrorOf.empty() && infos[1].mirrorOf == "eDP-1");
    const std::string fast = renderHyprSettings(store(R"J({"hyprland": {"monitors": [
        {"output": "eDP-1", "mode": "1920x1080@60.03"},
        {"output": "HDMI-A-1", "mode": "1920x1080@143.86", "mirror": "eDP-1"}]}})J"));
    CHECK(contains(fast, "output = \"eDP-1\", mode = \"1920x1080@60.03\", position = \"auto\", scale = 1, mirror = \"HDMI-A-1\""));
    CHECK(!contains(fast, "mirror = \"eDP-1\""));
    const std::vector<MonitorInfo> some = parseMonitorsJson(
        R"J([{"id": 0, "name": "eDP-1", "disabled": true}, {"id": 1, "name": "HDMI-A-1"}, {"id": 2, "name": "DP-1", "mirrorOf": "1"}])J");
    CHECK(hiddenMonitors(some, {}) == std::vector<std::string>{"HDMI-A-1"});
    CHECK(hiddenMonitors(some, {"HDMI-A-1"}).empty());
    CHECK(monitorRepairCommand("HDMI-A-1").find("output = \"HDMI-A-1\", disabled = true") != std::string::npos);
    CHECK(monitorRepairCommand("x'; rm").empty());
    const std::string guarded = renderHyprSettings(store(R"J({"hyprland": {"monitors": [
        {"output": "eDP-1", "disabled": true}, {"output": "HDMI-A-1", "mode": "1920x1080"}]}})J"));
    CHECK(contains(guarded, "hl.monitor({ output = \"eDP-1\", disabled = true })"));
    CHECK(contains(guarded, "hl.monitor({ output = \"eDP-1\", mode = \"preferred\", position = \"auto\", scale = 1 })"));
    CHECK(contains(guarded, "hl.on(\"monitor.removed\", apply)"));
    CHECK(luaParses(guarded));
    CHECK(contains(monitorLines(guarded), "disabled = true") && contains(monitorLines(guarded), "HDMI-A-1"));
    CHECK(monitorLines(mon).size() > 0 && monitorLines(mon) == monitorLines(mon + "hl.bind(\"x\")\n"));
    CHECK(monitorLines(renderHyprSettings(store("{}"))).empty());
    CHECK(validMode("1920x1080@143.98") && validMode("1920x1080") && validMode("preferred"));
    CHECK(!validMode("1920x1080@") && !validMode("x1080") && !validMode("1920x1080@60.0.1"));
    CHECK(validPosition("-1920x-1080") && validPosition("auto") && !validPosition("1x2x3"));

    UserBind ok{"super + shift + E", "exec", "kitty -1 btop", "Open \"btop\""};
    CHECK(checkUserBind(ok).empty());
    CHECK(normalizeBindKeys("super+shift + E") == "SUPER + SHIFT + E");
    CHECK(!checkUserBind({"SUPER + SHIFT", "exec", "x", ""}).empty());        // no key
    CHECK(!checkUserBind({"SUPER + E + F", "exec", "x", ""}).empty());        // two keys
    CHECK(!checkUserBind({"SUPER + E", "exec", "", ""}).empty());             // no command
    CHECK(!checkUserBind({"SUPER + E", "shell", "a b", ""}).empty());         // not a name
    CHECK(!checkUserBind({"SUPER + \"E", "close", "", ""}).empty());          // bad key text
    CHECK(!checkUserBind({"SUPER + E", "launch_missiles", "", ""}).empty());  // no such action
    CHECK(checkUserBind({"SUPER + mouse:272", "float", "", ""}).empty());
    const SettingsStore b = store(R"J({"hyprland": {"binds": [
        {"keys": "super + shift + E", "action": "exec", "arg": "notify-send \"hi\" 'there'", "description": "Say \"hi\""},
        {"keys": "SUPER + O", "action": "shell", "arg": "overviewWorkspacesToggle"},
        {"keys": "SUPER + ALT + P", "action": "pin"},
        {"keys": "SUPER + E", "action": "exec", "arg": ""}]}})J");
    const std::string binds = renderHyprSettings(b);
    CHECK(contains(binds, "hl.bind(\"SUPER + SHIFT + E\", hl.dsp.exec_cmd(\"notify-send \\\"hi\\\" 'there'\"), "
                          "{ description = \"Say \\\"hi\\\"\" })"));
    CHECK(contains(binds, "hl.dsp.global(\"quickshell:overviewWorkspacesToggle\")"));
    CHECK(contains(binds, "hl.bind(\"SUPER + ALT + P\", hl.dsp.window.pin(), { description = \"Custom: SUPER + ALT + P\" })"));
    CHECK(!contains(binds, "\"SUPER + E\""));  // the incomplete one is left out
    CHECK(luaParses(binds));
    CHECK(userBinds(b).size() == 4 && userBindJson(ok)["keys"] == "super + shift + E");
    CHECK(luaQuote("a\"b\\c\nd") == "\"a\\\"b\\\\c\\nd\"");
}

void testReaders() {
    const std::vector<MonitorInfo> monitors = parseMonitorsJson(R"J([
        {"name": "DP-2", "description": "LG", "width": 1920, "height": 1080, "refreshRate": 143.981, "x": 0, "y": 0,
         "scale": 1, "transform": 0, "focused": true, "disabled": false,
         "availableModes": ["1920x1080@143.98Hz", "2560x1440@74.97Hz", "1920x1080@60.00Hz", "1920x1080@60.00Hz", "junk"]},
        {"description": "no name"}, 5])J");
    CHECK(monitors.size() == 1);
    CHECK(monitors[0].modes.size() == 3 && monitors[0].modes[1] == "2560x1440@74.97");
    CHECK(monitors[0].currentMode() == "1920x1080@143.98" && monitors[0].focused);
    CHECK(parseMonitorsJson("not json").empty());

    const std::vector<BindInfo> binds = parseBindList(R"J([
        {"modmask": 65, "key": "e", "description": "Files", "dispatcher": "exec", "arg": "dolphin"},
        {"modmask": 0, "key": "Print", "description": "", "dispatcher": "HL.Dispatcher(exec_cmd)", "arg": 12},
        {"modmask": 64}])J");
    CHECK(binds.size() == 2);
    CHECK(binds[0].keys == "SUPER + SHIFT + E" && binds[0].description == "Files" && binds[0].arg == "dolphin");
    CHECK(binds[1].keys == "Print" && binds[1].arg == "12");
    CHECK(modmaskText(64 | 4 | 8) == "SUPER + CTRL + ALT");

    fs::create_directories(scratch() / "icons/Theme-A/cursors");
    fs::create_directories(scratch() / "icons/Theme-B/hyprcursors");
    fs::create_directories(scratch() / "icons/NotACursor/48x48");
    fs::create_directories(scratch() / "icons/default/cursors");
    fs::create_directories(scratch() / "more/Theme-A/cursors");
    const std::vector<std::string> themes = cursorThemes({scratch() / "icons", scratch() / "more", scratch() / "missing"});
    CHECK(themes == (std::vector<std::string>{"Theme-A", "Theme-B"}));
}

void testBluetoothRestore() {
    // Never chosen: off.
    CHECK(bluetoothRestore(std::nullopt, true) == std::optional<bool>(false));
    CHECK(!bluetoothRestore(std::nullopt, false));
    // The last choice comes back; nothing to do when it already is.
    CHECK(bluetoothRestore(true, false) == std::optional<bool>(true));
    CHECK(!bluetoothRestore(true, true));
    CHECK(bluetoothRestore(false, true) == std::optional<bool>(false));
}

}  // namespace

int main() {
    testKeyboard();
    testCursorMonitorsBinds();
    testReaders();
    testBluetoothRestore();
    std::error_code ec;
    fs::remove_all(scratch(), ec);
    if (failures) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::puts("hyprsettings: all checks passed");
    return 0;
}
