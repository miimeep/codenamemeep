// The wallpaper selector (selector/selector.h): the folder listing, its
// navigation and keys, and a frame drawn with thumbnails from the decode
// helper (this binary run again, as the daemon does).
#include <poll.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "foundation/i18n.h"
#include "foundation/theme.h"
#include "selector/selector.h"

using namespace codenamemeep;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(expr)                                                        \
    do {                                                                   \
        if (!(expr)) {                                                     \
            std::cerr << "FAIL line " << __LINE__ << ": " << #expr << "\n"; \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static void picture(const fs::path& file, double red, double blue, int age) {
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 320, 180);
    cairo_t* cr = cairo_create(s);
    cairo_set_source_rgb(cr, red, 0.3, blue);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_write_to_png(s, file.c_str());
    cairo_surface_destroy(s);
    fs::last_write_time(file, fs::file_time_type::clock::now() - std::chrono::hours(age));
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == kDecodeWallpaperArg) return decodeWallpaperMain(argc, argv);
    const fs::path root = fs::temp_directory_path() / ("codenamemeep-selector-" + std::to_string(getpid()));
    fs::remove_all(root);
    const fs::path walls = root / "Wallpapers";
    fs::create_directories(walls / "sub");
    picture(walls / "Blue Sky.png", 0.2, 0.9, 1);
    picture(walls / "red sunset.png", 0.9, 0.2, 2);
    picture(walls / "sky red.png", 0.6, 0.6, 3);
    std::ofstream(walls / "notes.txt") << "x";
    std::ofstream(walls / ".hidden.png") << "x";
    std::ofstream(walls / "broken.jpg") << "not a jpeg";
    fs::last_write_time(walls / "broken.jpg", fs::file_time_type::clock::now() - std::chrono::hours(9));
    fs::last_write_time(walls / "sub", fs::file_time_type::clock::now() - std::chrono::hours(10));

    const auto names = [](const std::vector<WallpaperEntry>& list) {
        std::string out;
        for (const WallpaperEntry& e : list) out += e.path.filename().string() + (e.directory ? "/" : "") + ";";
        return out;
    };
    CHECK(names(listWallpapers(walls)) == "Blue Sky.png;red sunset.png;sky red.png;broken.jpg;sub/;");  // newest first
    CHECK(names(listWallpapers(walls, "SKY")) == "Blue Sky.png;sky red.png;sub/;");
    CHECK(names(listWallpapers(walls, "sky red")) == "sky red.png;sub/;");  // words in that order
    CHECK(listWallpapers(root / "none").empty());

    Theme theme;
    Translation translation;
    std::vector<std::pair<fs::path, bool>> applied;
    int closed = 0;
    std::vector<bool> picker;
    WallpaperSelectorView::Env env;
    env.close = [&] { ++closed; };
    env.apply = [&](const fs::path& file, bool dark) { applied.push_back({file, dark}); };
    env.systemPicker = [&](bool, bool always) { picker.push_back(always); };
    env.quickDirs = {{"home", "Home", root}, {"", "---", {}}, {"wallpaper", "Wallpapers", walls}};
    env.current = (walls / "red sunset.png").string();
    env.dark = false;
    env.marginTop = 45;
    env.maxWidth = 1000;
    env.maxHeight = 600;
    WallpaperSelectorView view(theme, translation, env, walls);
    const PanelLayer layer = view.layer();
    CHECK(layer.width == 1000 && layer.height == 555 && layer.marginTop == 45 && layer.focusGrab);
    view.setSize(1200, 690);

    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1200, 690);
    cairo_t* cr = cairo_create(surface);
    auto now = std::chrono::steady_clock::now();
    view.draw(cr, now);
    CHECK(view.decoding() && view.thumbnails() == 0);
    for (int i = 0; i < 200 && view.decoding(); ++i) {
        std::vector<pollfd> fds;
        view.appendPollFds(fds);
        poll(fds.data(), fds.size(), 100);
        view.dispatch(fds, 0, now);
    }
    CHECK(!view.decoding() && view.thumbnails() == 4);  // the broken one is remembered too
    view.draw(cr, now += std::chrono::seconds(2));
    CHECK(!view.decoding());
    if (const char* shot = std::getenv("CNM_SHOT")) cairo_surface_write_to_png(surface, shot);

    const KeyModifiers none;
    KeyModifiers alt;
    alt.alt = true;
    // Typing searches; "/" alone only starts one.
    view.key(XKB_KEY_slash, "/", none);
    CHECK(view.query().empty());
    view.key(XKB_KEY_s, "s", none);
    view.key(XKB_KEY_u, "u", none);
    CHECK(view.query() == "su" && view.entries().size() == 2);
    view.key(XKB_KEY_BackSpace, "\b", none);
    view.key(XKB_KEY_BackSpace, "\b", none);
    CHECK(view.query().empty() && view.entries().size() == 5);
    // Arrows move and stop at the ends; Enter on a folder goes in.
    view.key(XKB_KEY_Left, "", none);
    CHECK(view.current() == 0);
    view.key(XKB_KEY_Down, "", none);
    CHECK(view.current() == 4);
    view.key(XKB_KEY_Return, "\r", none);
    CHECK(view.folder() == walls / "sub" && view.entries().empty() && applied.empty() && closed == 0);
    view.key(XKB_KEY_Left, "", alt);
    CHECK(view.folder() == walls);
    view.key(XKB_KEY_Right, "", alt);
    CHECK(view.folder() == walls / "sub");
    view.key(XKB_KEY_Up, "", alt);
    CHECK(view.folder() == walls);
    view.setFolder(walls / "Blue Sky.png");  // a file: its folder
    view.setFolder(root / "none");
    CHECK(view.folder() == walls);
    // Enter on a picture applies it and closes.
    view.key(XKB_KEY_Return, "\r", none);
    CHECK(applied.size() == 1 && applied[0].first == walls / "Blue Sky.png" && !applied[0].second && closed == 1);
    // Ctrl+L types a path.
    KeyModifiers ctrl;
    ctrl.ctrl = true;
    view.key(XKB_KEY_l, "\f", ctrl);
    view.key(XKB_KEY_BackSpace, "", ctrl);
    view.key(XKB_KEY_Escape, "", none);
    CHECK(closed == 1);  // Escape left the address bar only
    view.key(XKB_KEY_Escape, "", none);
    CHECK(closed == 2);
    view.focusLost();
    CHECK(closed == 3);

    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    fs::remove_all(root);
    if (failures) return 1;
    std::cout << "selector: all checks passed\n";
    return 0;
}
