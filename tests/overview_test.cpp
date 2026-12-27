// Module 21 verification: desktop entries (Exec parsing, ids, NoDisplay,
// locale names, the first data dir winning), LauncherSearch's result order
// for each prefix, the search bar's prefix shapes, the fuzzy highlight, the
// cliphist image test, SongRec's JSON and the shape morph's end points.
#include <poll.h>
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
#include "overview/workspaces.h"
#include "foundation/theme.h"
#include "foundation/i18n.h"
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

// Super+V: ";" lists `cliphist list` (a fake on PATH here), and picking an
// entry decodes exactly that line into wl-copy.
void testClipboard(const fs::path& root) {
    const fs::path bin = root / "bin";
    fs::create_directories(bin);
    {
        std::ofstream f(bin / "cliphist");
        f << "#!/bin/sh\n[ \"$1\" = list ] && printf '3\\t100%% done\\n2\\tit'\\''s\\n1\\t[[ binary data 3 KiB png 64x64 ]]\\n'\n";
    }
    fs::permissions(bin / "cliphist", fs::perms::owner_all);
    const std::string oldPath = getenv("PATH") ? getenv("PATH") : "";
    setenv("PATH", (bin.string() + ":" + oldPath).c_str(), 1);

    LauncherConfig config;
    LauncherEnv env;
    std::vector<std::vector<std::string>> spawned;
    env.spawn = [&](const std::vector<std::string>& argv, const std::string&) { spawned.push_back(argv); };
    env.dataDirs = {root / "a"};
    env.locale = "C";
    env.userActions = root / "none";
    env.emojiScript = root / "none.sh";
    LauncherSearch search(config, env);
    auto now = std::chrono::steady_clock::now();
    search.setQuery(";", now);
    CHECK(search.results().empty());  // cliphist list is running
    for (int i = 0; i < 100 && search.results().empty(); ++i) {
        std::vector<pollfd> fds;
        search.appendPollFds(fds);
        if (fds.empty()) break;
        poll(fds.data(), fds.size(), 50);
        size_t index = 0;
        search.dispatch(fds, index, std::chrono::steady_clock::now());
    }
    const auto& r = search.results();
    CHECK(r.size() == 3);
    if (r.size() == 3) {
        CHECK(r[0].name == "100% done" && r[1].name == "it's");
        r[0].execute();
        CHECK(!spawned.empty() && spawned.back().size() == 3);
        // printf with the entry as its format would turn "100%% done" into "100% done"
        // and break `cliphist decode`'s ID lookup.
        if (!spawned.empty()) CHECK(spawned.back()[2].find("printf '%s\\n' '3\t100% done'") != std::string::npos);
    }
    setenv("PATH", oldPath.c_str(), 1);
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

void testGrid() {
    OverviewData data;
    CHECK(parseOverviewMonitors(R"([{"id":0,"name":"DP-1","x":0,"y":0,"width":1920,"height":1080,"scale":1.0,
        "transform":0,"reserved":[0,40,0,0],"activeWorkspace":{"id":7,"name":"7"}}])", data));
    CHECK(parseOverviewClients(R"([
        {"address":"0x1","mapped":true,"class":"kitty","title":"K","workspace":{"id":1},"monitor":0,
         "at":[966,61],"size":[933,998],"floating":false,"fullscreen":0,"xwayland":false},
        {"address":"0x2","mapped":true,"class":"fl","title":"F","workspace":{"id":2},"monitor":0,
         "at":[100,140],"size":[400,300],"floating":true,"fullscreen":0,"xwayland":true},
        {"address":"0x3","mapped":false,"class":"x","workspace":{"id":1},"monitor":0,"at":[0,0],"size":[1,1]},
        {"address":"0x4","mapped":true,"class":"far","workspace":{"id":11},"monitor":0,"at":[0,40],"size":[10,10]}
    ])", data));
    CHECK(data.clients.size() == 3);  // the unmapped one is left out
    CHECK(!parseOverviewClients("oops", data));

    Theme theme;
    Translation translation;
    PanelUi ui(theme, translation);
    WorkspaceGrid grid(ui, OverviewConfig{}, {});
    grid.setData(data, "DP-1");
    CHECK(std::abs(grid.workspaceWidth() - 345.6) < 1e-9);
    CHECK(std::abs(grid.workspaceHeight() - 187.2) < 1e-9);
    CHECK(std::abs(grid.width() - 1788) < 1e-6);  // 5 x 345.6 + 4 x 5 + 20 + 20
    CHECK(grid.activeWorkspace() == 7 && grid.group() == 0);
    CHECK(grid.workspaceAt(1, 2) == 8);
    const auto placed = grid.placed();
    CHECK(placed.size() == 2);  // workspace 11 is in the next group
    if (placed.size() == 2) {
        CHECK(placed[0].client->address == "0x1");  // tiled first (lower z)
        CHECK(std::abs(placed[0].rect.x - 966 * 0.18) < 1e-9);
        CHECK(std::abs(placed[0].rect.y - 21 * 0.18) < 1e-9);
        CHECK(std::abs(placed[0].rect.w - 933 * 0.18) < 1e-9);
        CHECK(placed[0].radii.topLeft == 12 && placed[0].radii.bottomRight == 12);  // the minimum
        CHECK(placed[1].z == 2);  // floating
        CHECK(std::abs(placed[1].rect.x - (345.6 + 5 + 100 * 0.18)) < 1e-9);
    }
}

}  // namespace

// "install ": nothing listed until a name is typed, then scripts/packages.sh
// over fake pacman, portageq and curl (and a fake fzf, a plain substring match).
void testInstallCommands() {
    const auto has = [](std::initializer_list<const char*> present) {
        return [names = std::vector<std::string>(present.begin(), present.end())](const std::string& n) {
            return std::find(names.begin(), names.end(), n) != names.end();
        };
    };
    const PackageSystem arch = packageSystem("NAME=CachyOS\nID=cachyos\nID_LIKE=arch\n", has({"sudo", "yay"}));
    CHECK(arch.family == "arch" && arch.helper == "yay" && arch.sudo == "sudo");
    CHECK(packageSystem("ID=arch\n", has({"yay", "paru"})).helper == "paru");
    const PackageSystem gentoo = packageSystem("ID=gentoo\n", has({"doas"}));
    CHECK(gentoo.family == "gentoo" && gentoo.helper.empty() && gentoo.sudo == "doas");
    CHECK(packageSystem("ID=fedora\n", has({"sudo"})).family.empty());

    using Argv = std::vector<std::string>;
    CHECK((installCommand(arch, {"firefox", "extra"}) == Argv{"yay", "-S", "extra/firefox"}));
    CHECK((installCommand(arch, {"foo-git", "aur"}) == Argv{"yay", "-S", "aur/foo-git"}));
    const PackageSystem bare = packageSystem("ID=arch\n", has({"sudo"}));
    CHECK((installCommand(bare, {"firefox", "extra"}) == Argv{"sudo", "pacman", "-S", "extra/firefox"}));
    CHECK(installCommand(bare, {"foo-git", "aur"}).empty());
    CHECK((installCommand(gentoo, {"gui-wm/hyprland", "guru"}) == Argv{"doas", "emerge", "-av", "gui-wm/hyprland::guru"}));

    CHECK(parsePackages("ok\textra\t1\n-Rns\textra\t0\nx;reboot\taur\t0\n$(id)\taur\t0\nbad line\n").size() == 1);
    const Argv term = terminalCommand("kitty -1", {"sudo", "pacman", "-S", "extra/a b;c"});
    CHECK(term.size() == 8 && term[2].find("kitty -1 -e ") == 0 && term.back() == "extra/a b;c");
    CHECK(term[2].find("pacman") == std::string::npos && term[3].find("pacman") == std::string::npos);
}

void testInstallSearch(const fs::path& root) {
    const fs::path bin = root / "pkgbin";
    const auto program = [&bin](const char* name, const std::string& body) {
        write(bin / name, "#!/bin/sh\n" + body);
        fs::permissions(bin / name, fs::perms::owner_all);
    };
    program("pacman", "case $1 in -Sl) printf 'core bash 5 [installed]\\nextra firefox 1\\nmyrepo firefox-mine 2\\n';;"
                      " -Qmq) echo firefox-git;; esac\n");
    program("curl", "printf 'firefox-git\\nzzz\\n' | gzip\n");
    program("fzf", "for a; do case $a in --filter=*) q=${a#--filter=};; esac; done; grep -F -- \"$q\"; exit 0\n");
    program("portageq", "printf '[DEFAULT]\\nmain-repo = gentoo\\n\\n[gentoo]\\nlocation = %s/gentoo\\n\\n[guru]\\n"
                        "location = %s/guru\\n' \"$CNM_TREE\" \"$CNM_TREE\"\n");
    write(root / "tree/gentoo/www-client/firefox/firefox-1.0.ebuild", "");
    write(root / "tree/gentoo/www-client/firefox/firefox-2.0-r1.ebuild", "");
    write(root / "tree/guru/gui-apps/firefox-extra/firefox-extra-9999.ebuild", "");
    fs::create_directories(root / "vdb/www-client/firefox-2.0-r1");
    const std::string path = std::getenv("PATH");
    setenv("PATH", (bin.string() + ":" + path).c_str(), 1);
    setenv("XDG_CACHE_HOME", (root / "cache").c_str(), 1);
    setenv("CNM_PACMAN_DB", (root / "none").c_str(), 1);
    setenv("CNM_EMERGE_LOG", (root / "none").c_str(), 1);
    setenv("CNM_VDB", (root / "vdb").c_str(), 1);
    setenv("CNM_TREE", (root / "tree").c_str(), 1);

    for (const std::string family : {"arch", "gentoo"}) {
        std::vector<std::vector<std::string>> spawned;
        LauncherEnv env;
        env.spawn = [&](const std::vector<std::string>& argv, const std::string&) { spawned.push_back(argv); };
        env.packageScript = fs::path(CODENAMEME_SOURCE_ROOT) / "data/scripts/packages.sh";
        env.packageSystem = [&family] { return PackageSystem{family, family == "arch" ? "paru" : "", "sudo"}; };
        LauncherSearch search(LauncherConfig{}, env);
        auto now = std::chrono::steady_clock::now();
        search.setQuery("install ", now);
        CHECK(search.results().empty() && search.timeoutMs(now) == -1);  // nothing listed, nothing queued
        search.setQuery("install    ", now);
        CHECK(search.results().empty() && search.timeoutMs(now) == -1);
        search.setQuery("install firef", now);
        CHECK(search.timeoutMs(now) > 0);  // debounced
        CHECK(search.results().size() == 1 && search.results()[0].type == "Install");  // searching
        std::vector<pollfd> fds;
        search.appendPollFds(fds);
        CHECK(fds.empty());
        now += std::chrono::seconds(1);
        search.tick(now);
        search.setQuery("install firefox", now);  // typed while the first search runs
        for (int i = 0; i < 500; ++i) {
            search.tick(now += std::chrono::seconds(1));
            fds.clear();
            search.appendPollFds(fds);
            if (fds.empty()) break;
            poll(fds.data(), fds.size(), 100);
            size_t index = 0;
            search.dispatch(fds, index, now);
        }
        const auto& r = search.results();
        const size_t expected = family == "arch" ? 3 : 2;
        CHECK(r.size() == expected);
        if (r.size() != expected) continue;
        if (family == "arch") {
            CHECK(r[0].name == "firefox" && r[0].type == "extra");  // shortest name first
            CHECK(r[1].name == "firefox-git" && r[1].type == "aur \u00b7 installed");
            CHECK(r[2].type == "myrepo");
            r[1].execute();
            CHECK(!spawned.empty() && spawned.back().back() == "aur/firefox-git");
        } else {
            CHECK(r[0].name == "www-client/firefox" && r[0].type == "gentoo \u00b7 installed");
            CHECK(r[1].name == "gui-apps/firefox-extra" && r[1].type == "guru");
            r[1].execute();
            CHECK(!spawned.empty() && spawned.back().back() == "gui-apps/firefox-extra::guru");
        }
        search.setQuery("install ", now);
        CHECK(search.results().empty());
    }
    setenv("PATH", path.c_str(), 1);
}

int main() {
    testInstallCommands();
    testExec();
    const fs::path root = makeApps();
    testApps(root);
    testFuzzy();
    testSearch(root);
    testInstallSearch(root);
    testClipboard(root);
    testLooks();
    testGrid();
    fs::remove_all(root);
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "overview: all checks passed\n";
    return 0;
}
