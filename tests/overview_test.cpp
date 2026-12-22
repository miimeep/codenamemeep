// Module 21 verification: desktop entries (Exec parsing, ids, NoDisplay,
// locale names, the first data dir winning), LauncherSearch's result order
// for each prefix, the search bar's prefix shapes, the fuzzy highlight, the
// cliphist image test, SongRec's JSON and the shape morph's end points.
#include <unistd.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "overlay/fuzzysort.h"
#include "overview/apps.h"
#include "overview/launcher.h"
#include "overview/searchview.h"
#include "services/songrec.h"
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

void write(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << text;
}

void testExec() {
    CHECK((parseDesktopExec("firefox %u") == std::vector<std::string>{"firefox"}));
    CHECK((parseDesktopExec("\"/opt/my app/run\" --flag %F") == std::vector<std::string>{"/opt/my app/run", "--flag"}));
    // Quickshell leaves field codes inside quotes alone.
    CHECK((parseDesktopExec("sh -c \"echo \\\"hi\\\" 100%%\"") == std::vector<std::string>{"sh", "-c", "echo \"hi\" 100%%"}));
    CHECK((parseDesktopExec("run 100%%") == std::vector<std::string>{"run", "100%"}));
    CHECK(parseDesktopExec("").empty());
}

fs::path makeApps() {
    const fs::path root = fs::temp_directory_path() / ("cnm-overview-test-" + std::to_string(getpid()));
    fs::remove_all(root);
    const fs::path a = root / "a/applications";
    const fs::path b = root / "b/applications";
    write(a / "zqalpha.desktop", "[Desktop Entry]\nType=Application\nName=ZqAlpha Tool\nName[de]=ZqAlpha Werkzeug\n"
                                 "Exec=alpha %U\nIcon=alpha\nTerminal=true\nActions=extra;\n\n"
                                 "[Desktop Action extra]\nName=ZqAlpha Extra\nExec=alpha --extra\n");
    write(a / "sub/zqbeta.desktop", "[Desktop Entry]\nType=Application\nName=ZqBeta Tool\nExec=beta\nPath=/tmp\n");
    write(a / "hidden.desktop", "[Desktop Entry]\nType=Application\nName=Hidden\nExec=h\nNoDisplay=true\n");
    write(b / "zqalpha.desktop", "[Desktop Entry]\nType=Application\nName=Shadowed\nExec=other\n");
    write(b / "gamma.desktop", "[Desktop Entry]\nType=Application\nName=Gamma\nExec=gamma\n");
    return root;
}

void testApps(const fs::path& root) {
    const auto apps = loadDesktopApps({root / "a", root / "b"}, "de_DE");
    CHECK(apps.size() == 3);
    bool alpha = false, beta = false, gamma = false;
    for (const DesktopApp& app : apps) {
        if (app.id == "zqalpha") {
            alpha = true;
            CHECK(app.name == "ZqAlpha Werkzeug");  // Name[de] for de_DE
            CHECK(app.runInTerminal);
            CHECK(app.actions.size() == 1 && app.actions[0].name == "ZqAlpha Extra");
            CHECK((app.command == std::vector<std::string>{"alpha"}));
        }
        if (app.id == "sub-zqbeta") {
            beta = true;
            CHECK(app.workingDirectory == "/tmp");
        }
        if (app.id == "gamma") gamma = true;
        CHECK(app.name != "Hidden" && app.name != "Shadowed");
    }
    CHECK(alpha && beta && gamma);
}

void testFuzzy() {
    // The rice's fuzzysort ranks the shorter target first on a tie in matches.
    const std::vector<std::string> targets{"ZqAlpha Tool ", "ZqAlpha Extra ", "ZqBeta Tool ", "ZqBeta Extra "};
    const std::vector<int> order = fuzzyGo("zq", targets);
    CHECK((order == std::vector<int>{2, 3, 0, 1}));
    CHECK(fuzzyGo("xyz", targets).empty());
}

void testSearch(const fs::path& root) {
    LauncherConfig config;
    LauncherEnv env;
    std::vector<std::vector<std::string>> spawned;
    env.spawn = [&](const std::vector<std::string>& argv, const std::string&) { spawned.push_back(argv); };
    env.dataDirs = {root / "a", root / "b"};
    env.locale = "C";
    env.userActions = root / "none";
    env.emojiScript = root / "none.sh";
    LauncherSearch search(config, env);
    const auto now = std::chrono::steady_clock::now();

    search.setQuery("zq", now);
    const auto& r = search.results();
    CHECK(r.size() == 5);
    if (r.size() == 5) {
        CHECK(r[0].name == "ZqBeta Tool" && r[0].type == "App");
        CHECK(r[1].name == "ZqAlpha Tool");
        CHECK(r[2].type == "Command" && r[3].type == "Math result" && r[4].type == "Web search");
        CHECK(r[2].monospace && r[3].monospace && !r[4].monospace);
        CHECK(r[1].actions.size() == 1);
        // A Terminal=true app runs in the terminal.
        if (r[1].execute) r[1].execute();
        CHECK(!spawned.empty() && spawned.back().size() == 3 && spawned.back()[0] == "bash");
    }
    search.setQuery("$ls", now);
    CHECK(!search.results().empty() && search.results()[0].type == "Command");
    search.setQuery("?cats", now);
    CHECK(!search.results().empty() && search.results()[0].type == "Web search" && search.results()[0].name == "cats");
    search.setQuery("=2+3", now);
    CHECK(!search.results().empty() && search.results()[0].type == "Math result");
    search.setQuery("/", now);
    CHECK(search.results().size() >= 8 && search.results()[0].name == "/accentcolor");
    search.setQuery(">", now);
    // Every app, then the default rows (the app prefix does not hide them).
    CHECK(search.results().size() == 6 && search.results()[2].name == "Gamma" && search.results()[3].type == "Command");
    search.setQuery("", now);
    CHECK(search.results().empty());
}

void testLooks() {
    LauncherPrefixes p;
    CHECK(searchPrefixLook("", p).shape == MaterialShapeKind::Cookie7Sided);
    CHECK(std::string(searchPrefixLook(">fi", p).symbol) == "apps");
    CHECK(searchPrefixLook(";x", p).shape == MaterialShapeKind::Gem);
    CHECK(searchPrefixLook(":smile", p).shape == MaterialShapeKind::Sunny);
    CHECK(searchPrefixLook("=1", p).shape == MaterialShapeKind::PuffyDiamond);
    CHECK(searchPrefixLook("$ls", p).shape == MaterialShapeKind::PixelCircle);
    CHECK(searchPrefixLook("?q", p).shape == MaterialShapeKind::SoftBurst);
    CHECK(searchPrefixLook("/dark", p).shape == MaterialShapeKind::Pill);

    const std::vector<bool> marks = highlightedBytes("VSCodium", "co");
    CHECK(marks.size() == 8 && marks[2] && marks[3] && !marks[0] && !marks[4]);
    CHECK(highlightedBytes("co", "co") == std::vector<bool>(2, false));
    CHECK(cliphistEntryIsImage("12\t[[ binary data 3 KiB png 64x64 ]]"));
    CHECK(!cliphistEntryIsImage("12\tplain text"));

    const auto track = parseRecognition(R"({"track":{"title":"Song","subtitle":"Band","url":"https://x"}})");
    CHECK(track && track->title == "Song" && track->subtitle == "Band" && track->url == "https://x");
    CHECK(!parseRecognition("{}"));
    CHECK(!parseRecognition("not json"));

    const ShapeMorph morph(MaterialShapeKind::Cookie7Sided, MaterialShapeKind::Pill);
    CHECK(!morph.asCubics(0).empty());
    CHECK(morph.asCubics(0).size() == morph.asCubics(1).size());
    CHECK(morph.asCubics(1.2).size() == morph.asCubics(0.5).size());  // the overshoot
}

}  // namespace

int main() {
    testExec();
    const fs::path root = makeApps();
    testApps(root);
    testFuzzy();
    testSearch(root);
    testLooks();
    fs::remove_all(root);
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "overview: all checks passed\n";
    return 0;
}
