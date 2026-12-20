// Module 1 verification: config schema, state format, theme structure and i18n.
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "foundation/color.h"
#include "foundation/config.h"
#include "foundation/i18n.h"
#include "foundation/paths.h"
#include "foundation/persistent.h"
#include "foundation/theme.h"

using namespace codenamemeep;
namespace fs = std::filesystem;

namespace {

int failures = 0;

#define CHECK(expr)                                                            \
    do {                                                                       \
        if (!(expr)) {                                                         \
            std::cerr << "FAIL line " << __LINE__ << ": " #expr << '\n';      \
            ++failures;                                                        \
        }                                                                      \
    } while (false)

bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

void writeJson(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::trunc);
    out << text;
}

void testPaths(const Paths& paths) {
    CHECK(endsWith(paths.configFile().string(), "illogical-impulse/config.json"));
    CHECK(endsWith(paths.stateFile().string(), "quickshell/states.json"));  // Persistent.qml: Directories.state
    CHECK(endsWith(paths.generatedColorsFile().string(), "quickshell/user/generated/colors.json"));
    CHECK(fs::exists(paths.iconsDir() / "gentoo-symbolic.svg"));
    CHECK(fs::is_directory(paths.dataDir()));
    CHECK(fs::exists(paths.defaultsDir() / "config.default.json"));
    CHECK(fs::exists(paths.translationsDir() / "en_US.json"));
}

void testConfig(const Paths& paths, const fs::path& dir) {
    Config cfg;
    CHECK(cfg.load(dir / "config.json", paths.defaultsDir() / "config.default.json", 0));
    CHECK(cfg.root().is_object());
    CHECK(cfg.root().size() == 42);  // every top-level property in Config.qml

    CHECK(cfg.getString("panelFamily") == "ii");
    CHECK(cfg.getInt("policies.ai") == 1);
    CHECK(cfg.getBool("appearance.extraBackgroundTint"));
    CHECK(cfg.getString("appearance.fonts.main") == "Google Sans Flex");
    CHECK(cfg.getBool("appearance.transparency.automatic"));
    CHECK(cfg.getDouble("appearance.transparency.backgroundTransparency") == 0.11);
    CHECK(cfg.getString("bar.topLeftIcon") == "distro");
    CHECK(cfg.getInt("bar.workspaces.shown") == 10);
    CHECK(cfg.getString("sidebar.booru.defaultProvider") == "yandere");
    CHECK(cfg.getString("light.night.from") == "19:00");
    CHECK(cfg.getDouble("overlay.floatingImage.scale") == 0.5);
    CHECK(!cfg.getBool("overlay.floatingImage.useLocalFile"));
    CHECK(cfg.getString("time.shortDateFormat") == "dd/MM");
    CHECK(cfg.root()["sidebar"]["quickToggles"]["android"]["toggles"].size() == 6);
    CHECK(cfg.root()["waffles"]["actionCenter"]["toggles"].size() == 16);

    // Config.qml setNestedValue coercion: bool, number and new nested keys.
    cfg.setFromString("bar.bottom", "true");
    CHECK(cfg.getBool("bar.bottom"));
    cfg.setFromString("bar.workspaces.shown", "12");
    CHECK(cfg.getInt("bar.workspaces.shown") == 12);
    cfg.setFromString("appearance.palette.accentColor", "ff00ff");
    CHECK(cfg.getString("appearance.palette.accentColor") == "ff00ff");
    cfg.setFromString("custom.deep.key", "3.5");
    CHECK(cfg.getDouble("custom.deep.key") == 3.5);
    CHECK(cfg.save());
    CHECK(!cfg.dirty());

    Config reloaded;
    CHECK(reloaded.load(dir / "config.json", paths.defaultsDir() / "config.default.json", 0));
    CHECK(reloaded.getBool("bar.bottom"));
    CHECK(reloaded.getInt("bar.workspaces.shown") == 12);
    CHECK(reloaded.getDouble("custom.deep.key") == 3.5);
}

void testState(const Paths& paths, const fs::path& dir) {
    Persistent state;
    CHECK(state.load(dir / "states.json", paths.defaultsDir() / "states.default.json", 0));
    CHECK(state.getBool("idle.inhibit"));  // default-on from the rice
    CHECK(state.getString("booru.provider") == "yandere");
    CHECK(state.getString("booru.gelbooruApiSuffix").empty());
    CHECK(!state.getBool("booru.allowNsfw"));
    CHECK(state.root()["overlay"]["open"].size() == 4);
    CHECK(state.getDouble("overlay.floatingImage.x") == 1650);
    CHECK(state.getDouble("overlay.floatingImage.opacity") == 1);
    CHECK(state.root()["timer"]["stopwatch"]["laps"].empty());

    state.set("overlay.floatingImage.opacity", 0.42);
    CHECK(state.getDouble("overlay.floatingImage.opacity") == 0.42);
    CHECK(state.save());
    Persistent reloaded;
    CHECK(reloaded.load(dir / "states.json", paths.defaultsDir() / "states.default.json", 0));
    CHECK(reloaded.getDouble("overlay.floatingImage.opacity") == 0.42);
}

void testTheme(const fs::path& dir, const Config& cfg) {
    Theme theme;
    CHECK(theme.m3("m3background").hex() == "#141313");
    CHECK(theme.m3("m3primary").hex() == "#CBC4CB");
    CHECK(theme.m3colors.darkmode);
    CHECK(theme.syntaxHighlightingTheme() == "Monokai");

    theme.applyConfig(cfg);
    CHECK(theme.backgroundTransparency() == 0.0);  // appearance.transparency.enable = false
    CHECK(theme.contentTransparency() == 0.9);     // automatic = true
    CHECK(theme.color("colLayer0Base").hex() ==
          Color::mix(theme.m3("m3background"), theme.m3("m3primary"), 0.99).hex());
    CHECK(theme.color("colLayer0").a == 1.0);
    CHECK(theme.color("colOnLayer0").hex() == theme.m3("m3onBackground").hex());
    CHECK(theme.color("colLayer1").hex() ==
          Color::solveOverlayColor(theme.color("colLayer0Base"), theme.color("colLayer1Base"), 0.1).hex());
    // Exact QML quirk: colTertiaryContainerActive mixes with colLayer1Active.
    CHECK(theme.color("colTertiaryContainerActive").hex() ==
          Color::mix(theme.m3("m3tertiaryContainer"), theme.color("colLayer1Active"), 0.54).hex());

    const char* names[] = {"colSubtext", "colLayer0", "colLayer0Hover", "colLayer0Border",
        "colLayer1", "colOnLayer1Inactive", "colLayer2Disabled", "colLayer3Active",
        "colLayer4Hover", "colPrimary", "colOnPrimaryContainer", "colSecondaryContainerActive",
        "colTertiaryContainerHover", "colBackgroundSurfaceContainer", "colSurfaceContainerHighestActive",
        "colTooltip", "colOnTooltip", "colScrim", "colOutlineVariant", "colErrorContainerActive"};
    for (const char* name : names) CHECK(theme.colors.count(name) == 1);

    CHECK(theme.fontFamily.main == "Google Sans Flex");
    CHECK(theme.pixelSize.smaller == 12);
    CHECK(theme.rounding.normal == 17);
    CHECK(theme.sizes.sidebarWidth == 460);
    CHECK(theme.sizes.barHeight == 40);
    CHECK(theme.animation.elementMove.duration == 500);
    CHECK(theme.animationCurves.expressiveDefaultSpatial.size() == 6);

    // MaterialThemeLoader.qml: snake_case -> m3CamelCase, then darkmode from background.
    const fs::path generated = dir / "generated" / "colors.json";
    writeJson(generated, R"({"primary":"#123456","on_background":"#abcdef","background":"#ffffff"})");
    CHECK(theme.loadGenerated(generated));
    CHECK(theme.m3("m3primary").hex() == "#123456");
    CHECK(theme.m3("m3onBackground").hex() == "#ABCDEF");
    CHECK(!theme.m3colors.darkmode);
    CHECK(theme.syntaxHighlightingTheme() == "ayu Light");
    CHECK(!theme.loadGenerated(dir / "nonexistent.json"));

    Color parsed;
    CHECK(Color::parse("#fff", parsed) && parsed.r == 1);
    CHECK(Color::parse("#80123456", parsed) && parsed.a == 128.0 / 255.0);
    CHECK(!Color::parse("not-a-color", parsed));
    CHECK(Color::mix(Color{0, 0, 0}, Color{1, 1, 1}, 0.5).r == 0.5);
}

void testI18n(const Paths& paths, const fs::path& dir, const Config& cfg) {
    Translation tr;
    const fs::path generatedDir = dir / "generated-translations";
    writeJson(generatedDir / "en_US.json", R"({"Keep me": " Kept /*keep*/", "Only generated": "Gen"})");
    CHECK(tr.load(paths.translationsDir(), generatedDir, "en_US"));
    CHECK(tr.languageCode() == "en_US");
    CHECK(tr.size() > 600);  // verbatim en_US.json from dot-changes
    CHECK(tr.tr("Anime") == "Anime");
    CHECK(tr.tr("Keep awake") == "Keep awake");
    CHECK(tr.tr("Keep me") == "Kept");
    CHECK(tr.tr("Only generated") == "Gen");
    CHECK(tr.tr("This key is missing") == "This key is missing");
    CHECK(tr.tr("").empty());
    CHECK(!languageFromConfig(cfg).empty());
}

}  // namespace

int main() {
    const Paths paths = Paths::detect();
    const fs::path dir = fs::temp_directory_path() / ("codenamemeep-foundation-" + std::to_string(getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);

    testPaths(paths);
    testConfig(paths, dir);
    testState(paths, dir);

    Config cfg;
    cfg.load(dir / "config.json", paths.defaultsDir() / "config.default.json", 0);
    testTheme(dir, cfg);
    testI18n(paths, dir, cfg);

    fs::remove_all(dir);
    if (failures == 0) std::cout << "foundation: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
