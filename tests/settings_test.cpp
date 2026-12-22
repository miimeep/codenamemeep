// Module 11 verification: SystemInfo (quote-agnostic os-release parsing,
// distro icon and logo, session fields) and the Settings window with its
// About page, against an offscreen dump of the qs Settings app (settings.qml,
// 1100 x 750 on About, and 850 x 500 collapsed on Bar).
#include <cairo.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "foundation/sysinfo.h"
#include "overlay/appicons.h"
#include "settings/about.h"
#include "settings/barpage.h"
#include "settings/form.h"
#include "settings/interfacepage.h"
#include "settings/settings.h"

using namespace codenamemeep;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

int failures = 0;

#define CHECK(expr)                                                      \
    do {                                                                 \
        if (!(expr)) {                                                   \
            std::cerr << "FAIL line " << __LINE__ << ": " #expr << '\n'; \
            ++failures;                                                  \
        }                                                                \
    } while (false)

bool near(double a, double b, double tolerance = 0.5) {
    return std::abs(a - b) <= tolerance;
}

#define CHECK_RECT(r, X, Y, W, H)                                                                         \
    do {                                                                                                  \
        if (!(near((r).x, X) && near((r).y, Y) && near((r).w, W) && near((r).h, H))) {                    \
            std::cerr << "FAIL line " << __LINE__ << ": " #r " != " << X << "," << Y << " " << W << "x" << H \
                      << '\n';                                                                            \
            std::cerr << "  " #r " = " << (r).x << "," << (r).y << " " << (r).w << "x" << (r).h << "\n"; \
            ++failures;                                                                                   \
        }                                                                                                 \
    } while (false)

// ------------------------------------------------------------------ SystemInfo

void testOsRelease() {
    // The user's Gentoo file: single quotes everywhere.
    const std::string gentoo =
        "NAME='Gentoo'\nID='gentoo'\nPRETTY_NAME='Gentoo Linux'\nVERSION='2.18'\nVERSION_ID='2.18'\n"
        "HOME_URL='https://www.gentoo.org/'\nSUPPORT_URL='https://www.gentoo.org/support/'\n"
        "BUG_REPORT_URL='https://bugs.gentoo.org/'\nANSI_COLOR='1;32'\n";
    const SystemInfo g = parseSystemInfo(gentoo);
    CHECK(g.distroName == "Gentoo Linux");
    CHECK(g.distroId == "gentoo");
    CHECK(g.distroIcon == "gentoo-symbolic");
    CHECK(g.logo == "gentoo-symbolic");  // no LOGO: the icon
    CHECK(g.homeUrl == "https://www.gentoo.org/");
    CHECK(g.supportUrl == "https://www.gentoo.org/support/");
    CHECK(g.bugReportUrl == "https://bugs.gentoo.org/");
    CHECK(g.documentationUrl.empty() && g.privacyPolicyUrl.empty());

    // Arch: double quotes, bare ID, LOGO set.
    const SystemInfo a = parseSystemInfo(
        "NAME=\"Arch Linux\"\nPRETTY_NAME=\"Arch Linux\"\nID=arch\nBUILD_ID=rolling\n"
        "HOME_URL=\"https://archlinux.org/\"\nDOCUMENTATION_URL=\"https://wiki.archlinux.org/\"\n"
        "PRIVACY_POLICY_URL=\"https://terms.archlinux.org/docs/privacy-policy/\"\nLOGO=archlinux-logo\n");
    CHECK(a.distroName == "Arch Linux");
    CHECK(a.distroIcon == "arch-symbolic");
    CHECK(a.logo == "archlinux-logo");
    CHECK(a.documentationUrl == "https://wiki.archlinux.org/");
    CHECK(a.privacyPolicyUrl == "https://terms.archlinux.org/docs/privacy-policy/");

    // Quote-agnostic: bare values are read too (the QML regexes needed quotes).
    const SystemInfo bare = parseSystemInfo("PRETTY_NAME=Bare\nHOME_URL=https://bare.example/\nID=debian\n");
    CHECK(bare.distroName == "Bare");
    CHECK(bare.homeUrl == "https://bare.example/");
    CHECK(bare.distroIcon == "debian-symbolic");

    // NAME fallback drops the first "Linux" (any case) and trims.
    CHECK(parseSystemInfo("NAME=\"Foo LINUX\"\n").distroName == "Foo");
    CHECK(parseSystemInfo("VERSION=1\n").distroName == "Unknown");
    CHECK(parseSystemInfo("PRETTY_NAME=\"\"\nNAME='Bar'\n").distroName == "Bar");  // empty -> fallback

    // Escapes in double quotes; single quotes are literal; CRLF; prefixes don't match.
    CHECK(osReleaseField("X=\"a \\\"b\\\" \\$c\"\n", "X") == "a \"b\" $c");
    CHECK(osReleaseField("X='a \\n'\n", "X") == "a \\n");
    CHECK(osReleaseField("X=\"v\"\r\n", "X") == "v");
    CHECK(!osReleaseField("XY=1\n", "X"));
    CHECK(osReleaseField("A=1\nX=first\nX=second\n", "X") == "first");

    // The distro icon mapping (moved here from the bar).
    CHECK(distroIconName("NAME='Gentoo'\nID='gentoo'\n") == "gentoo-symbolic");
    CHECK(distroIconName("ID=funtoo\n") == "gentoo-symbolic");
    CHECK(distroIconName("ID=popos\n") == "ubuntu-symbolic");
    CHECK(distroIconName("ID=opensuse-tumbleweed\n") == "linux-symbolic");
    CHECK(distroIconName("ID=arch\nPRETTY_NAME=\"Nyarch Linux\"\n") == "nyarch-symbolic");
    CHECK(parseOsReleaseId("ID=\"cachyos\"\n") == "cachyos");

    SystemInfo s;
    setSessionInfo(s, "Hyprland", "wayland-1");
    CHECK(s.desktopEnvironment == "Hyprland" && s.windowingSystem == "Wayland");
    setSessionInfo(s, nullptr, "");
    CHECK(s.desktopEnvironment.empty() && s.windowingSystem == "X11");

    // The live file and user.
    const SystemInfo live = loadSystemInfo();
    CHECK(!live.username.empty());
    CHECK(loadSystemInfo("/nonexistent/os-release").distroName == "Unknown");
}

// ------------------------------------------------------------------ window

struct Env {
    Theme theme;
    TextMeasurer measurer;
    SettingsStore config;
    SystemInfo info;
    std::vector<std::string> opened;
    std::vector<std::string> copied;
    int closes = 0;
    SettingsEnv env;
    SettingsHost host;

    Env()
        : info(parseSystemInfo("PRETTY_NAME='Gentoo Linux'\nID='gentoo'\nHOME_URL='https://www.gentoo.org/'\n"
                               "SUPPORT_URL='https://www.gentoo.org/support/'\n"
                               "BUG_REPORT_URL='https://bugs.gentoo.org/'\n")),
          env{theme, measurer, config, nullptr, info, fs::path(CODENAMEME_SOURCE_ROOT) / "assets/icons",
              "/home/u/.config/illogical-impulse/config.json", "/tmp/cnm-test-settings-icons", {}, {}} {
        config.root() = json::parse(R"({"windows": {"showTitlebar": true, "centerTitle": true}})");
        env.linkColor = {0.56, 0.79, 0.99, 1};
        host.close = [this] { ++closes; };
        host.openUrl = [this](const std::string& url) { opened.push_back(url); };
        host.copyText = [this](const std::string& text) { copied.push_back(text); };
    }
};

void testPages() {
    CHECK(settingsPages().size() == 8);
    CHECK(std::string(settingsPages()[2].icon) == "toast" && settingsPages()[2].iconRotation == 180);
    CHECK(settingsPageIndex("about") == 7);
    CHECK(settingsPageIndex("Interface") == 4);
    CHECK(settingsPageIndex("3") == 3);
    CHECK(!settingsPageIndex("8"));
    CHECK(!settingsPageIndex("ai"));
}

void testExpandedLayout() {
    Env e;
    SettingsWindow w(e.env, e.host, 7);
    const Clock::time_point now = Clock::now();
    const SettingsLayout l = w.layout(now);
    CHECK(w.expanded());
    // Dump (1100 x 750, About): "Settings" 508,12; close 1057,8 35x35, symbol 1065,14.
    CHECK(near(l.title.x, 508, 1) && l.title.y == 12);
    CHECK_RECT(l.close, 1057, 8, 35, 35);
    CHECK(l.closeSymbol.x == 1065 && l.closeSymbol.y == 14 && l.closeSymbol.h == 23);
    // Rail: wrapper 13,53 150x684; expand 21,53 40x40; FAB 13,103 133x56, icon 28,115, text 59,122.
    CHECK_RECT(l.railWrapper, 13, 53, 150, 684);
    CHECK_RECT(l.expand, 21, 53, 40, 40);
    CHECK(l.expandSymbol.x == 29 && l.expandSymbol.y == 59 && l.expandSymbol.h == 28);
    CHECK(near(l.fab.x, 13) && near(l.fab.y, 103) && near(l.fab.w, 133, 1) && l.fab.h == 56);
    CHECK(l.fabIcon.x == 28 && l.fabIcon.y == 115);
    CHECK(l.fabText.x == 59 && l.fabText.y == 122);
    // Tabs from 194, 56 apart; the About highlight 13,586 115.58x56.
    CHECK(l.tabTop == 194);
    CHECK_RECT(l.tabs[0].background, 13, 194, 114.70, 56);
    CHECK(l.tabs[0].symbol.x == 29 && l.tabs[0].symbol.y == 207);
    CHECK(l.tabs[0].text.x == 69 && l.tabs[0].text.y == 213);
    CHECK(l.tabs[2].symbol.x == 29 && l.tabs[2].symbol.y == 319);
    CHECK_RECT(l.tabs[3].background, 13, 362, 153.22, 56);
    CHECK_RECT(l.highlight, 13, 586, 115.58, 56);
    CHECK(near(l.tabs[0].hit.w, 154));
    // Content 176,48 916x694.
    CHECK_RECT(l.content, 176, 48, 916, 694);
    CHECK_RECT(l.page, 176, 48, 916, 694);
}

void testAboutLayout() {
    Env e;
    SettingsWindow w(e.env, e.host, 7);
    const Clock::time_point now = Clock::now();
    AboutPage* about = dynamic_cast<AboutPage*>(w.page());
    CHECK(about != nullptr);
    if (!about) return;
    about->setViewport(w.layout(now).page);
    const std::vector<AboutSection>& s = about->sections();
    CHECK(s.size() == 2);
    if (s.size() != 2) return;
    // Distro: header icon 334,66 23x28, title 363,68; logo 495,108; name 595,121; link 595,154.
    CHECK(s[0].headerIcon.x == 334 && s[0].headerIcon.y == 66);
    CHECK(s[0].headerText.x == 363 && s[0].headerText.y == 68 && s[0].headerText.h == 24);
    CHECK(near(s[0].headerText.w, 52.31, 0.25));  // Qt: 52.3125 (wght 450)
    CHECK_RECT(s[0].logo, 495, 108, 80, 80);
    CHECK(s[0].name.x == 595 && s[0].name.y == 121 && s[0].name.h == 28);
    CHECK(s[0].link.x == 595 && s[0].link.y == 154 && s[0].link.h == 21);
    // Buttons at 202: 334 151, 490 148, 643 133, 781 138; icon 345,208; text 368,210.
    CHECK(s[0].buttons.size() == 4);
    const double xs[] = {334, 490, 643, 781};
    const double ws[] = {151, 148, 133, 138};
    for (size_t i = 0; i < 4 && i < s[0].buttons.size(); ++i) {
        CHECK(near(s[0].buttons[i].rect.x, xs[i], 1) && near(s[0].buttons[i].rect.w, ws[i], 1));
        CHECK(s[0].buttons[i].rect.y == 202 && s[0].buttons[i].rect.h == 35);
    }
    CHECK(s[0].buttons[0].icon.x == 345 && s[0].buttons[0].icon.y == 208);
    CHECK(s[0].buttons[0].text.x == 368 && s[0].buttons[0].text.y == 210);
    CHECK(s[0].buttons[3].url.empty() && s[0].buttons[1].url == "https://www.gentoo.org/support/");
    // Dotfiles at 267: logo 441,307; name 541,320; buttons at 401 (87 px Issues).
    CHECK(s[1].headerText.y == 267);
    CHECK(near(s[1].logo.x, 441, 1) && s[1].logo.y == 307);
    CHECK(near(s[1].name.x, 541, 1) && s[1].name.y == 320);
    CHECK(s[1].buttons[1].rect.y == 401 && near(s[1].buttons[1].rect.x, 490, 1) && near(s[1].buttons[1].rect.w, 87, 1));
    CHECK(near(s[1].buttons[3].rect.x, 712, 2) && near(s[1].buttons[3].rect.w, 95, 1));
    // 368 + 100 < 694: nothing to scroll at 750 px.
    CHECK(about->maxContentY() == 0);
}

// The Bar page's Tray section (BarConfig.qml): the header as About's, then two
// 40 px ConfigSwitch rows 4 apart; clicks write tray.invertPinnedItems /
// tray.monochromeIcons through the host.
void testBarPage() {
    Env e;
    std::vector<std::pair<std::string, bool>> writes;
    e.host.setBool = [&](const std::string& key, bool value) {
        writes.emplace_back(key, value);
        e.config.set(key, value);
    };
    e.config.set("tray.invertPinnedItems", false);
    e.config.set("tray.monochromeIcons", true);
    SettingsWindow w(e.env, e.host, 2);
    BarPage* page = dynamic_cast<BarPage*>(w.page());
    CHECK(page != nullptr);
    if (!page) return;
    page->setViewport(w.layout(Clock::now()).page);
    const std::vector<SettingsSection>& s = page->sections();
    CHECK(s.size() == 1 && s[0].rows.size() == 2);
    if (s.size() != 1 || s[0].rows.size() != 2) return;
    CHECK(s[0].title == "Tray" && s[0].symbol == "shelf_auto_hide");
    // Header as About's: icon 334,66 (hanging 2 px above the 24 px title row), title 363,68.
    CHECK(s[0].headerIcon.x == 334 && s[0].headerIcon.y == 66);
    CHECK(s[0].headerText.x == 363 && s[0].headerText.y == 68 && s[0].headerText.h == 24);
    // Rows from 68 + 24 + 6, 44 apart, the column's 600 px wide.
    CHECK_RECT(s[0].rows[0].rect, 334, 98, 600, 40);
    CHECK_RECT(s[0].rows[1].rect, 334, 142, 600, 40);
    CHECK_RECT(s[0].rows[0].toggle, 887, 106, 39, 24);
    CHECK(s[0].rows[0].icon.x == 343 && s[0].rows[0].text.x == 371);
    CHECK(s[0].rows[0].key == "tray.invertPinnedItems" && s[0].rows[1].key == "tray.monochromeIcons");
    CHECK(s[0].rows[0].symbol == "keep" && s[0].rows[1].symbol == "colors");

    // A click anywhere on the row flips it.
    w.pointerMotion(500, 118);
    w.press(500, 118, kSettingsLeftButton);
    w.release(500, 118, kSettingsLeftButton);
    CHECK(writes.size() == 1 && writes.back() == std::make_pair(std::string("tray.invertPinnedItems"), true));
    CHECK(e.config.getBool("tray.invertPinnedItems", false));
    w.press(900, 160, kSettingsLeftButton);
    w.release(900, 160, kSettingsLeftButton);
    CHECK(writes.size() == 2 && writes.back() == std::make_pair(std::string("tray.monochromeIcons"), false));
    // Released off the row: no click.
    w.press(500, 118, kSettingsLeftButton);
    w.release(500, 300, kSettingsLeftButton);
    CHECK(writes.size() == 2);
    // Right clicks do nothing.
    w.press(500, 118, kSettingsRightButton);
    w.release(500, 118, kSettingsRightButton);
    CHECK(writes.size() == 2);
}

void testCollapsed() {
    Env e;
    SettingsWindow w(e.env, e.host, 2);
    w.resize(850, 500);
    std::this_thread::sleep_for(std::chrono::milliseconds(450));  // the rail animations settle
    Clock::time_point now = Clock::now();
    w.tick(now);
    CHECK(!w.expanded());
    CHECK(!w.animating(now));
    const SettingsLayout l = w.layout(now);
    // Dump (850 x 500, Bar): wrapper 56 wide, FAB 56x56, highlight 13,318 56x32.
    CHECK_RECT(l.railWrapper, 13, 53, 56, 434);
    CHECK_RECT(l.fab, 13, 103, 56, 56);
    CHECK(l.fabReveal.w == 0);
    CHECK_RECT(l.highlight, 13, 318, 56, 32);
    CHECK_RECT(l.tabs[0].background, 13, 206, 56, 32);
    CHECK(l.tabs[0].text.x == 22 && l.tabs[0].text.y == 240);
    CHECK(l.tabs[3].text.x == 2 && l.tabs[3].text.y == 408);  // "Background" overhangs
    CHECK(l.expandRotation == -180);
    CHECK_RECT(l.content, 82, 48, 760, 444);

    // Growing past 900 follows the binding until the expand button breaks it.
    w.resize(1000, 600);
    CHECK(w.expanded());
    w.toggleExpanded();
    CHECK(!w.expanded());
    w.resize(1200, 700);
    CHECK(!w.expanded());
}

void testInput() {
    Env e;
    SettingsWindow w(e.env, e.host, 7);
    // Rail button press switches on press; the page swaps after the 100 ms fade out.
    w.press(40, 194 + 56 * 4 + 20, kSettingsLeftButton);
    w.release(40, 194 + 56 * 4 + 20, kSettingsLeftButton);
    CHECK(w.currentPage() == 4);
    CHECK(w.shownPage() == 7);
    CHECK(w.animating(Clock::now()));
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    w.tick(Clock::now());
    CHECK(w.shownPage() == 4);
    CHECK(w.page() != nullptr);  // Module 23: the Interface page
    const SettingsLayout mid = w.layout(Clock::now());
    CHECK(mid.page.y > 48 && mid.pageOpacity < 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(220));
    w.tick(Clock::now());
    CHECK(w.layout(Clock::now()).page.y == 48);

    // Ctrl+PageDown / PageUp / Tab; Shift breaks `modifiers === ControlModifier`.
    KeyModifiers ctrl;
    ctrl.ctrl = true;
    CHECK(w.key(XKB_KEY_Page_Down, "", ctrl) && w.currentPage() == 5);
    CHECK(w.key(XKB_KEY_Page_Up, "", ctrl) && w.currentPage() == 4);
    w.setCurrentPage(7);
    CHECK(w.key(XKB_KEY_Page_Down, "", ctrl) && w.currentPage() == 7);  // clamped
    CHECK(w.key(XKB_KEY_Tab, "", ctrl) && w.currentPage() == 0);        // wraps
    KeyModifiers ctrlShift = ctrl;
    ctrlShift.shift = true;
    CHECK(!w.key(XKB_KEY_ISO_Left_Tab, "", ctrlShift) && w.currentPage() == 0);
    CHECK(!w.key(XKB_KEY_Page_Down, "", KeyModifiers{}));

    // FAB: left press opens config.json; right press copies it and shows "Path copied" for 1.5 s.
    w.press(30, 130, kSettingsLeftButton);
    w.release(30, 130, kSettingsLeftButton);
    CHECK(e.opened.size() == 1 && e.opened.back() == "/home/u/.config/illogical-impulse/config.json");
    w.press(30, 130, kSettingsRightButton);
    w.release(30, 130, kSettingsRightButton);
    CHECK(e.copied.size() == 1 && e.copied.back() == "/home/u/.config/illogical-impulse/config.json");
    const int wait = w.timeoutMs(Clock::now());
    CHECK(wait >= 0 && wait <= 1500);

    // Close clicks on release; the expand button toggles on press.
    w.press(1070, 20, kSettingsLeftButton);
    CHECK(e.closes == 0);
    w.release(500, 500, kSettingsLeftButton);
    CHECK(e.closes == 1);
    const bool before = w.expanded();
    w.press(40, 70, kSettingsLeftButton);
    w.release(40, 70, kSettingsLeftButton);
    CHECK(w.expanded() != before);
}

void testAboutInput() {
    Env e;
    SettingsWindow w(e.env, e.host, 7);
    // "Report a Bug" (643,202 133x35), released elsewhere: RippleButton still clicks.
    w.pointerMotion(700, 220);
    w.press(700, 220, kSettingsLeftButton);
    w.release(10, 10, kSettingsLeftButton);
    CHECK(e.opened.size() == 1 && e.opened.back() == "https://bugs.gentoo.org/");
    // "Privacy Policy" has no URL: nothing opens.
    w.press(850, 220, kSettingsLeftButton);
    w.release(850, 220, kSettingsLeftButton);
    CHECK(e.opened.size() == 1);
    // The home link opens only when released over it.
    w.press(620, 160, kSettingsLeftButton);
    w.release(620, 160, kSettingsLeftButton);
    CHECK(e.opened.size() == 2 && e.opened.back() == "https://www.gentoo.org/");
    w.press(620, 160, kSettingsLeftButton);
    w.release(620, 300, kSettingsLeftButton);
    CHECK(e.opened.size() == 2);
    // Dotfiles "Donate".
    w.press(740, 418, kSettingsLeftButton);
    w.release(740, 418, kSettingsLeftButton);
    CHECK(e.opened.back() == "https://github.com/sponsors/end-4");

    // At the minimum size the page scrolls: 368 + 100 over a 444 px pane.
    w.resize(kSettingsMinWidth, kSettingsMinHeight);
    w.pointerMotion(500, 300);
    // A notch flicks: the content moves over the next frames, 72 px in all
    // unless the end comes first.
    CHECK(w.wheel(1, true));
    CHECK(w.animating(Clock::now()));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    w.tick(Clock::now());
    cairo_surface_t* scratch = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, kSettingsMinWidth, kSettingsMinHeight);
    cairo_t* scr = cairo_create(scratch);
    w.draw(scr, 1, Clock::now());
    CHECK(near(w.page()->contentY(), 24));
    CHECK(!w.wheel(1, true));  // at the end
    CHECK(w.wheel(-10, false));
    CHECK(near(w.page()->contentY(), 14));
    cairo_destroy(scr);
    cairo_surface_destroy(scratch);
}

const FormItem* findItem(const std::vector<FormItem>& items, const std::string& key) {
    for (const FormItem& item : items) {
        if (item.key == key && item.shown) return &item;
        if (const FormItem* found = findItem(item.children, key)) return found;
    }
    return nullptr;
}

const FormItem* findText(const std::vector<FormItem>& items, const std::string& text) {
    for (const FormItem& item : items) {
        if (item.text == text && item.shown) return &item;
        if (const FormItem* found = findText(item.children, text)) return found;
    }
    return nullptr;
}

void testInterfacePage() {
    Env e;
    std::vector<std::string> writes;
    e.host.setValue = [&](const std::string& key, const json& value) {
        e.config.set(key, value);
        writes.push_back(key + "=" + value.dump());
    };
    e.config.root() = json::parse(R"({"cheatsheet": {"fontSize": {"key": 12}}, "lock": {"blur": {"extraZoom": 1.1}},
        "overview": {"orderRightLeft": false, "orderBottomUp": 1}, "crosshair": {"code": "0;P"},
        "sidebar": {"quickSliders": {"enable": false}, "cornerOpen": {"clickless": true}},
        "overlay": {"floatingImage": {"useLocalFile": false}}})");
    std::unique_ptr<SettingsPage> base = makeInterfacePage(e.env, e.host);
    auto* page = dynamic_cast<FormPage*>(base.get());
    CHECK(page != nullptr);
    page->setViewport({100, 50, 900, 20000});  // everything on screen
    const std::vector<FormItem>& items = page->items();
    CHECK(items.size() == 13);
    CHECK(items[0].text == "Cheat sheet" && items.back().text == "Fonts");

    // The Super key chips wrap onto a second line; each line's ends are rounded.
    const FormItem* superKey = findItem(items, "cheatsheet.superKey");
    CHECK(superKey && superKey->cells.size() == 19);
    CHECK(superKey->cells[0].h == 33);
    CHECK(superKey->cells.back().y > superKey->cells[0].y);
    size_t wrap = 0;
    while (wrap < superKey->cells.size() && superKey->cells[wrap].y == superKey->cells[0].y) ++wrap;
    CHECK(wrap > 1 && wrap < 19);
    CHECK(superKey->ends[wrap - 1].second && superKey->ends[wrap].first && !superKey->ends[1].first);

    // The "Corner open" Row (a switch and a spin box at their implicit widths,
    // plus the tooltip MouseArea's cell) widens every row past 600.
    const FormItem* dock = findItem(items, "dock.enable");
    CHECK(dock && dock->rect.w > 600 && dock->rect.h == 40);
    const FormItem* offset = findItem(items, "sidebar.cornerOpen.clicklessCornerVerticalOffset");
    CHECK(offset && near(offset->control.right() + 10, offset->rect.right()));
    CHECK(near(dock->rect.w, findItem(items, "sidebar.cornerOpen.clicklessCornerEnd")->rect.w +
                                 offset->rect.w));

    // A switch row toggles its option on click.
    page->press(dock->rect.cx(), dock->rect.cy(), kSettingsLeftButton);
    page->release(dock->rect.cx(), dock->rect.cy(), kSettingsLeftButton);
    CHECK(e.config.getBool("dock.enable"));
    CHECK(!writes.empty() && writes.back() == "dock.enable=true");

    // Spin boxes step on press, clamp, and scale (extraZoom shows * 100).
    const FormItem* keySize = findItem(items, "cheatsheet.fontSize.key");
    CHECK(keySize && near(keySize->control.w, 110) && near(keySize->control.h, 35));
    CHECK(near(keySize->rect.x, items[0].rect.x + 8));  // Layout.leftMargin
    page->press(keySize->control.right() - 5, keySize->control.cy(), kSettingsLeftButton);
    page->release(keySize->control.right() - 5, keySize->control.cy(), kSettingsLeftButton);
    CHECK(e.config.getInt("cheatsheet.fontSize.key") == 13);
    const FormItem* zoom = findItem(items, "lock.blur.extraZoom");
    page->press(zoom->control.right() - 5, zoom->control.cy(), kSettingsLeftButton);
    page->release(zoom->control.right() - 5, zoom->control.cy(), kSettingsLeftButton);
    CHECK(near(e.config.getDouble("lock.blur.extraZoom"), 1.12));
    const FormItem* osd = findItem(items, "osd.timeout");
    for (int i = 0; i < 3; ++i) {
        page->press(osd->control.x + 5, osd->control.cy(), kSettingsLeftButton);
        page->release(osd->control.x + 5, osd->control.cy(), kSettingsLeftButton);
    }
    CHECK(e.config.getInt("osd.timeout", -1) == -1);  // shown as `from` while missing: already at the bottom

    // Typing into the number.
    page->press(keySize->control.cx(), keySize->control.cy(), kSettingsLeftButton);
    page->release(keySize->control.cx(), keySize->control.cy(), kSettingsLeftButton);
    CHECK(page->textFocused() && page->editorText() == "13");
    page->key(XKB_KEY_End, "", {});
    page->key(XKB_KEY_BackSpace, "", {});
    CHECK(e.config.getInt("cheatsheet.fontSize.key") == 8);  // "1": clamped to from
    page->key(XKB_KEY_x, "x", {});                            // not a digit
    page->key(XKB_KEY_6, "6", {});
    CHECK(e.config.getInt("cheatsheet.fontSize.key") == 16);
    page->key(XKB_KEY_Escape, "", {});
    CHECK(!page->textFocused());

    // Selections: JavaScript ==, and the Lens one writes a bool.
    CHECK(looseEquals(json(false), json(0)) && looseEquals(json(1), json("1")) && !looseEquals(json("a"), json(0)));
    const FormItem* lens = findItem(items, "search.imageSearch.useCircleSelection");
    CHECK(lens && lens->cells.size() == 2);
    page->press(lens->cells[1].cx(), lens->cells[1].cy(), kSettingsLeftButton);
    page->release(lens->cells[1].cx(), lens->cells[1].cy(), kSettingsLeftButton);
    CHECK(e.config.getBool("search.imageSearch.useCircleSelection"));
    const FormItem* order = findItem(items, "overview.orderRightLeft");
    page->press(order->cells[1].cx(), order->cells[1].cy(), kSettingsLeftButton);
    page->release(order->cells[1].cx(), order->cells[1].cy(), kSettingsLeftButton);
    CHECK(writes.back() == "overview.orderRightLeft=1");

    // Disabled rows ignore clicks.
    const FormItem* brightness = findItem(items, "sidebar.quickSliders.showBrightness");
    CHECK(brightness && !brightness->active);
    const size_t before = writes.size();
    page->press(brightness->rect.cx(), brightness->rect.cy(), kSettingsLeftButton);
    page->release(brightness->rect.cx(), brightness->rect.cy(), kSettingsLeftButton);
    CHECK(writes.size() == before);
    CHECK(!findItem(items, "sidebar.cornerOpen.clicklessCornerEnd")->active);

    // Text areas: the floating placeholder moves the text down; typing writes.
    const FormItem* code = findItem(items, "crosshair.code");
    CHECK(code && near(code->rect.h, 56) && near(code->label.y - code->rect.y, 26));
    page->press(code->rect.right() - 5, code->rect.cy(), kSettingsLeftButton);
    page->release(code->rect.right() - 5, code->rect.cy(), kSettingsLeftButton);
    page->key(XKB_KEY_d, "d", {});
    CHECK(e.config.getString("crosshair.code") == "0;Pd");
    page->paste(";1\n");
    CHECK(e.config.getString("crosshair.code") == "0;Pd;1");
    page->key(XKB_KEY_Escape, "", {});
    const FormItem* monitor = findItem(items, "notifications.forceMonitor.name");
    CHECK(monitor && !monitor->active && near(monitor->label.y - monitor->rect.y, (56 - 19) / 2.0));

    // Visibility follows the option.
    CHECK(findItem(items, "overlay.floatingImage.imageSource") != nullptr);
    CHECK(findItem(items, "overlay.floatingImage.localImagePath") == nullptr);
    const FormItem* local = findItem(items, "overlay.floatingImage.useLocalFile");
    page->press(local->rect.cx(), local->rect.cy(), kSettingsLeftButton);
    page->release(local->rect.cx(), local->rect.cy(), kSettingsLeftButton);
    page->items();
    CHECK(findItem(items, "overlay.floatingImage.imageSource") == nullptr);
    CHECK(findItem(items, "overlay.floatingImage.localImagePath") != nullptr);

    // The hint's button opens the crosshair editor with the code.
    const FormItem* hint = findText(items, "Press Super+G to open the overlay and pin the crosshair");
    CHECK(hint && near(hint->control.h, 35));
    page->press(hint->control.cx(), hint->control.cy(), kSettingsLeftButton);
    page->release(hint->control.cx(), hint->control.cy(), kSettingsLeftButton);
    CHECK(!e.opened.empty() && e.opened.back() == "https://www.vcrdb.net/builder?c=0;Pd;1");

    // Draws without trouble.
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1100, 750);
    cairo_t* cr = cairo_create(surface);
    page->setViewport({100, 50, 900, 650});
    page->draw(cr, 1);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
}

void testRender() {
    Env e;
    // Optional visual check with a real theme and icon theme.
    std::unique_ptr<AppIconResolver> icons;
    if (const char* colors = std::getenv("SETTINGS_TEST_COLORS")) e.theme.loadGenerated(colors);
    if (const char* home = std::getenv("SETTINGS_TEST_HOME")) {
        icons = std::make_unique<AppIconResolver>(AppIconResolver::fromEnvironment(home, fs::path(home) / ".config"));
        e.env.iconPath = [&icons](const std::string& name, int size) { return icons->iconPath(name, size); };
        e.env.linkColor = kdeLinkColor(fs::path(home) / ".config/kdeglobals");
    }
    SettingsWindow w(e.env, e.host, 7);
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1100, 750);
    cairo_t* cr = cairo_create(surface);
    w.pointerMotion(30, 130);  // the FAB tooltip
    w.draw(cr, 1, Clock::now());
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    // The content pane colour at its centre-bottom, the logo drawn (not the pane colour).
    const unsigned char* data = cairo_image_surface_get_data(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    const auto pixel = [&](int x, int y) {
        const unsigned char* p = data + y * stride + x * 4;
        return (p[2] << 16) | (p[1] << 8) | p[0];
    };
    CHECK(pixel(600, 700) != pixel(5, 700));  // container vs window background
    bool logoDrawn = false;
    for (int y = 110; y < 186 && !logoDrawn; ++y) {
        for (int x = 497; x < 573; ++x) {
            if (pixel(x, y) != pixel(600, 700)) {
                logoDrawn = true;
                break;
            }
        }
    }
    CHECK(logoDrawn);
    if (const char* out = std::getenv("SETTINGS_TEST_PNG")) cairo_surface_write_to_png(surface, out);
    cairo_surface_destroy(surface);
}

}  // namespace

int main() {
    testOsRelease();
    testPages();
    testExpandedLayout();
    testAboutLayout();
    testBarPage();
    testCollapsed();
    testInput();
    testAboutInput();
    testInterfacePage();
    testRender();
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "settings: all checks passed\n";
    return 0;
}
