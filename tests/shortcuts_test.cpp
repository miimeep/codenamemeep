// Module 12 verification: the global shortcut table (names and QML handler
// mapping), the conflict plan against `j/globalshortcuts`, the Super-tap
// release/interrupt state machine (Overview.qml), the qs process scan, the
// environment overrides, and that the drop-in Hyprland snippet's status table
// lists every shortcut this daemon registers.
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <unistd.h>

#include "services/shortcuts.h"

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

std::string command(const char* name, bool pressed) {
    const ShortcutSpec* spec = findShortcut(name);
    if (!spec) return "<missing>";
    const char* c = pressed ? spec->onPressed : spec->onReleased;
    return c ? c : "";
}

void testTable() {
    const auto& table = portedShortcuts();
    std::set<std::string> names;
    for (const ShortcutSpec& spec : table) {
        CHECK(names.insert(spec.name).second);  // unique
        CHECK(spec.description && *spec.description);
        if (spec.action == ShortcutAction::Command) CHECK(spec.onPressed || spec.onReleased);
    }
    CHECK(table.size() == 45);

    // QML handlers mapped to the IPC commands that implement them.
    CHECK(command("barToggle", true) == "bar toggle");
    CHECK(command("barOpen", true) == "bar open");
    CHECK(command("barClose", true) == "bar close");
    CHECK(command("sidebarLeftToggle", true) == "sidebarLeft toggle");
    CHECK(command("panelFamilyCycle", true) == "panelFamily cycle");
    CHECK(command("sidebarLeftOpen", true) == "sidebarLeft open");
    CHECK(command("sidebarLeftClose", true) == "sidebarLeft close");
    CHECK(command("sidebarLeftToggleDetach", true) == "sidebarLeft detach");
    CHECK(command("mediaControlsToggle", true) == "mediaControls toggle");
    CHECK(command("mediaControlsOpen", true) == "mediaControls open");
    CHECK(command("mediaControlsClose", true) == "mediaControls close");
    CHECK(command("osdVolumeTrigger", true) == "osdVolume trigger");
    CHECK(command("osdVolumeHide", true) == "osdVolume hide");
    CHECK(command("overlayToggle", true) == "overlay toggle");
    CHECK(command("workspaceNumber", true) == "bar superdown");
    CHECK(command("workspaceNumber", false) == "bar superup");
    CHECK(command("brightnessIncrease", true) == "brightness increment");
    CHECK(command("brightnessDecrease", true) == "brightness decrement");
    CHECK(command("settingsToggle", true) == "settings toggle");
    CHECK(command("barToggle", false).empty());  // press-only
    CHECK(command("sessionToggle", true) == "session toggle");
    CHECK(command("sessionOpen", true) == "session open");
    CHECK(command("cheatsheetToggle", true) == "cheatsheet toggle");
    CHECK(command("wallpaperSelectorToggle", true) == "wallpaperSelector toggle");
    CHECK(command("wallpaperSelectorRandom", true) == "wallpaperSelector random");
    CHECK(command("cheatsheetClose", true) == "cheatsheet close");
    CHECK(command("oskToggle", true) == "osk toggle");
    CHECK(command("oskOpen", true) == "osk open");

    CHECK(findShortcut("searchToggleRelease")->action == ShortcutAction::SearchRelease);
    CHECK(findShortcut("searchToggleReleaseInterrupt")->action == ShortcutAction::SearchInterrupt);
    CHECK(findShortcut("searchToggle")->action == ShortcutAction::SearchToggle);
    CHECK(findShortcut("overviewWorkspacesToggle")->action == ShortcutAction::SearchToggle);
    CHECK(findShortcut("overviewWorkspacesClose")->action == ShortcutAction::SearchClose);
    CHECK(findShortcut("overviewClipboardToggle")->action == ShortcutAction::ClipboardToggle);
    CHECK(findShortcut("overviewEmojiToggle")->action == ShortcutAction::EmojiToggle);

    CHECK(command("lock", true) == "lock");

    // Never registered: features not ported, or kept on their fallback.
    CHECK(command("regionScreenshot", true) == "region screenshot");
    CHECK(command("regionSearch", true) == "region search");
    CHECK(command("regionOcr", true) == "region ocr");
    CHECK(command("regionRecord", true) == "region record");
    CHECK(command("regionRecordWithSound", true) == "region recordWithSound");
    for (const char* name : {"lockFocus", "screenTranslate", "osdTrigger"}) {
        CHECK(findShortcut(name) == nullptr);
    }
}

void testParseAndPlan() {
    const std::string reply = R"([
{ "name": "quickshell:barToggle", "description": "Toggles bar on press" },
{ "name": "com.discord.libdiscord:toggleMute", "description": "" },
{ "name": "quickshell:lockFocus", "description": "Re-focuses the lock screen" }
])";
    const auto taken = parseGlobalShortcutsJson(reply);
    CHECK(taken.has_value());
    CHECK(taken->size() == 3);
    CHECK(taken->count("quickshell:barToggle") == 1);

    CHECK(parseGlobalShortcutsJson("[]").has_value());
    CHECK(parseGlobalShortcutsJson("[]")->empty());
    CHECK(!parseGlobalShortcutsJson("").has_value());           // no reply: register nothing
    CHECK(!parseGlobalShortcutsJson("unknown request").has_value());
    CHECK(!parseGlobalShortcutsJson("{}").has_value());

    // barToggle is held by someone else: skipped and reported, the rest register.
    ShortcutPlan plan = planShortcuts("quickshell", *taken);
    CHECK(plan.taken.size() == 1 && plan.taken[0] == "quickshell:barToggle");
    CHECK(plan.toRegister.size() == portedShortcuts().size() - 1);
    for (const ShortcutSpec* spec : plan.toRegister) CHECK(std::string(spec->name) != "barToggle");

    // A private test app id never collides with quickshell:* names.
    plan = planShortcuts("cnmtest", *taken);
    CHECK(plan.taken.empty());
    CHECK(plan.toRegister.size() == portedShortcuts().size());

    // Our own earlier registrations show up as taken on a retry: not conflicts.
    std::set<std::string> ownTaken;
    for (const ShortcutSpec& spec : portedShortcuts()) ownTaken.insert(std::string("quickshell:") + spec.name);
    std::set<std::string> mine;
    for (const ShortcutSpec& spec : portedShortcuts()) mine.insert(spec.name);
    plan = planShortcuts("quickshell", ownTaken, mine);
    CHECK(plan.toRegister.empty());
    CHECK(plan.taken.empty());
}

void testSuperTap() {
    // Tap: press arms, release fires.
    SuperTapState tap;
    CHECK(tap.armed());  // GlobalStates.superReleaseMightTrigger: true
    tap.pressed();
    CHECK(tap.released());

    // Super+3 (or a click/scroll): the interrupt disarms, the release only re-arms.
    tap.pressed();
    tap.interrupt();
    CHECK(!tap.armed());
    CHECK(!tap.released());
    CHECK(tap.armed());

    // The next plain tap fires again.
    tap.pressed();
    CHECK(tap.released());

    // Several keys in one hold still cancel exactly once.
    tap.pressed();
    tap.interrupt();
    tap.interrupt();
    CHECK(!tap.released());
    tap.pressed();
    CHECK(tap.released());

    // A release with no press seen (daemon started with Super held) behaves as
    // the QML: armed by default, so it fires.
    SuperTapState fresh;
    CHECK(fresh.released());
}

void testShellPids(const fs::path& dir) {
    fs::remove_all(dir);
    auto proc = [&](const std::string& pid, const std::string& comm) {
        fs::create_directories(dir / pid);
        std::ofstream(dir / pid / "comm") << comm << '\n';
    };
    proc("100", "qs");
    proc("200", "quickshell");
    proc("300", "qsomething");
    proc("400", "codenamemeep");
    proc("500", "qs");
    proc("700", "qs");
    std::ofstream(dir / "700" / "stat") << "700 (qs) Z 1 700 700 0 -1\n";  // exited, unreaped
    proc("800", "quickshell");
    std::ofstream(dir / "800" / "stat") << "800 (quickshell) S 1 800 800 0 -1\n";
    fs::create_directories(dir / "self");
    fs::create_directories(dir / "600");  // no comm (exited mid-scan)
    std::ofstream(dir / "uptime") << "1 1\n";

    auto pids = findShellPids(dir, 500);
    CHECK((pids == std::vector<int>{100, 200, 800}));  // self (500) and zombie (700) excluded, prefixes ignored
    pids = findShellPids(dir, 1, 1);
    CHECK(pids.size() == 1);  // bounded
    CHECK(findShellPids(dir / "missing", 1).empty());
    fs::remove_all(dir);
}

void testCliphistWatcher(const fs::path& dir) {
    fs::remove_all(dir);
    auto proc = [&](const std::string& pid, const std::vector<std::string>& argv) {
        fs::create_directories(dir / pid);
        std::ofstream out(dir / pid / "cmdline", std::ios::binary);
        for (const auto& a : argv) out << a << '\0';
    };
    proc("10", {"wl-paste", "--type", "text"});  // no --watch: a one-shot paste
    proc("11", {"cliphist", "list"});
    fs::create_directories(dir / "12");  // kernel thread: no cmdline
    CHECK(!cliphistWatcherRunning(dir));
    proc("20", {"wl-paste", "--type", "text", "--watch", "cliphist", "store"});
    CHECK(cliphistWatcherRunning(dir));
    fs::remove_all(dir / "20");
    // the ii rice's form
    proc("30", {"wl-paste", "--type", "image", "--watch", "bash", "-c", "cliphist store && qs ipc call"});
    CHECK(cliphistWatcherRunning(dir));
    CHECK(!cliphistWatcherRunning(dir / "missing"));
    fs::remove_all(dir);
}

void testEnvironment() {
    CHECK(shortcutAppId(nullptr) == "quickshell");
    CHECK(shortcutAppId("") == "quickshell");
    CHECK(shortcutAppId("cnmtest") == "cnmtest");
    CHECK(shortcutAppId("org.example-app_1") == "org.example-app_1");
    CHECK(shortcutAppId("bad id") == "quickshell");
    CHECK(shortcutAppId("a:b") == "quickshell");
}

// docs/hyprland/codenamemeep.lua lists every quickshell: shortcut with its
// status; everything this daemon registers must be marked ported there.
void testSnippetTable() {
    std::ifstream in(fs::path(CODENAMEME_SOURCE_ROOT) / "docs/hyprland/codenamemeep.lua");
    CHECK(in.good());
    std::stringstream buffer;
    buffer << in.rdbuf();
    const std::string text = buffer.str();
    for (const ShortcutSpec& spec : portedShortcuts()) {
        const std::string row = std::string("--   ") + spec.name + " ";
        const size_t at = text.find(row);
        CHECK(at != std::string::npos);
        if (at == std::string::npos) {
            std::cerr << "  missing row for " << spec.name << '\n';
            continue;
        }
        const std::string line = text.substr(at, text.find('\n', at) - at);
        CHECK(line.find("ported") != std::string::npos);
    }

    // Its code (comments aside) never invokes qs: no `qs -c`/`qs -p`/TEST_ALIVE.
    std::istringstream lines(text);
    std::string line;
    bool inBlock = false;
    int codeLines = 0;
    while (std::getline(lines, line)) {
        const size_t start = line.find_first_not_of(' ');
        const std::string trimmed = start == std::string::npos ? "" : line.substr(start);
        if (inBlock) {
            if (trimmed.rfind("]]", 0) == 0) inBlock = false;
            continue;
        }
        if (trimmed.rfind("--[[", 0) == 0) {
            inBlock = true;
            continue;
        }
        if (trimmed.empty() || trimmed.rfind("--", 0) == 0) continue;
        ++codeLines;
        CHECK(line.find("qs -c") == std::string::npos);
        CHECK(line.find("qs -p") == std::string::npos);
        CHECK(line.find("TEST_ALIVE") == std::string::npos);
        CHECK(line.find("qsIsAlive") == std::string::npos);
    }
    CHECK(codeLines > 40);
}

}  // namespace

int main() {
    testTable();
    testParseAndPlan();
    testSuperTap();
    testShellPids(fs::temp_directory_path() / ("codenamemeep-shortcuts-test-" + std::to_string(getpid())));
    testCliphistWatcher(fs::temp_directory_path() / ("codenamemeep-cliphist-test-" + std::to_string(getpid())));
    testEnvironment();
    testSnippetTable();
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "shortcuts: all checks passed\n";
    return 0;
}
