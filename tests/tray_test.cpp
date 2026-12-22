// Module 20 verification: the tray's TrayService rules (pinned / unpinned
// split, order, tooltip), pixmap choice, registration strings, the overflow
// popup and tooltip geometry, the icon tint and the bounded icon cache.
#include <cairo.h>

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#include "bar/traymenu.h"
#include "bar/trayview.h"
#include "foundation/theme.h"
#include "services/dbusmenu.h"
#include "services/tray.h"

using namespace codenamemeep;

namespace {

int failures = 0;

#define CHECK(expr)                                                      \
    do {                                                                 \
        if (!(expr)) {                                                   \
            std::cerr << "FAIL line " << __LINE__ << ": " #expr << '\n'; \
            ++failures;                                                  \
        }                                                                \
    } while (false)

bool near(double a, double b, double tolerance = 0.001) {
    return std::abs(a - b) <= tolerance;
}

TrayItem item(const std::string& id, TrayStatus status = TrayStatus::Active) {
    TrayItem i;
    i.service = ":1." + id;
    i.path = "/StatusNotifierItem";
    i.id = id;
    i.status = status;
    i.iconName = "icon-" + id;
    i.ready = true;
    return i;
}

std::vector<std::string> ids(const std::vector<const TrayItem*>& items) {
    std::vector<std::string> out;
    for (const TrayItem* i : items) out.push_back(i->id);
    return out;
}

TrayPixmap pixmap(int w, int h) {
    TrayPixmap p;
    p.width = w;
    p.height = h;
    p.argb.assign(static_cast<size_t>(w * h * 4), 0xff);
    return p;
}

void testSplit() {
    // The rig's items: Fcitx pinned in the user's config, cnmpas Passive.
    const TrayItem fcitx = item("Fcitx");
    const TrayItem mail = item("cnmmail");
    const TrayItem passive = item("cnmpas", TrayStatus::Passive);
    const TrayItem attention = item("alert", TrayStatus::NeedsAttention);
    const std::vector<const TrayItem*> all = {&attention, &passive, &mail, &fcitx};

    // invertPinnedItems false: only the listed ones are in the bar.
    TraySplit s = splitTrayItems(all, {"Fcitx"}, false, true);
    CHECK(ids(s.pinned) == std::vector<std::string>({"Fcitx"}));
    CHECK(ids(s.unpinned) == std::vector<std::string>({"alert", "cnmmail"}));
    // invertPinnedItems true: the listed ones go to the menu.
    s = splitTrayItems(all, {"Fcitx"}, true, true);
    CHECK(ids(s.pinned) == std::vector<std::string>({"alert", "cnmmail"}));
    CHECK(ids(s.unpinned) == std::vector<std::string>({"Fcitx"}));
    // filterPassive false keeps Passive items.
    s = splitTrayItems(all, {}, true, false);
    CHECK(s.pinned.size() == 4 && s.unpinned.empty());
    // Ids match exactly.
    s = splitTrayItems(all, {"fcitx"}, false, true);
    CHECK(s.pinned.empty());
}

void testOrderAndTooltip() {
    TrayItem a = item("zzfirst");
    TrayItem b = item("aalast");
    TrayItem c = item("Bmail");
    CHECK(trayItemBefore(b, c) && trayItemBefore(c, a) && !trayItemBefore(a, b));  // by id, any case

    TrayItem t = item("Fcitx");
    t.title = "Input Method";
    CHECK(trayTooltip(t, false) == "Input Method");
    t.tooltipTitle = "Keyboard";
    t.tooltipDescription = "US";
    CHECK(trayTooltip(t, false) == "Keyboard • US");
    CHECK(trayTooltip(t, true) == "Keyboard • US\n[Fcitx]");
    TrayItem bare = item("bare");
    CHECK(trayTooltip(bare, false) == "bare");

    // The attention icon while NeedsAttention.
    TrayItem n = item("n", TrayStatus::NeedsAttention);
    CHECK(n.shownIconName() == "icon-n");  // no attention icon: the normal one
    n.attentionIconName = "alarm";
    CHECK(n.shownIconName() == "alarm");
}

void testPixmaps() {
    const std::vector<TrayPixmap> list = {pixmap(16, 16), pixmap(22, 22), pixmap(48, 48), pixmap(64, 64)};
    CHECK(nearestTrayPixmap(list, 20)->width == 22);
    CHECK(nearestTrayPixmap(list, 40)->width == 48);
    CHECK(nearestTrayPixmap(list, 100)->width == 64);
    CHECK(nearestTrayPixmap({}, 20) == nullptr);
    const std::vector<TrayPixmap> kept = keepNearestPixmaps(list, {20, 40});
    CHECK(kept.size() == 2 && kept[0].width == 22 && kept[1].width == 48);
    CHECK(keepNearestPixmaps({pixmap(22, 22)}, {20, 40}).size() == 1);  // one pixmap serves both

    // ARGB in network order -> premultiplied, scaled to the requested size.
    TrayPixmap red;
    red.width = red.height = 2;
    for (int i = 0; i < 4; ++i) red.argb.insert(red.argb.end(), {0x80, 0xff, 0x00, 0x00});
    cairo_surface_t* s = trayPixmapSurface(red, 2);
    CHECK(s != nullptr);
    if (s) {
        cairo_surface_flush(s);
        const uint32_t p = *reinterpret_cast<uint32_t*>(cairo_image_surface_get_data(s));
        CHECK((p >> 24) == 0x80 && ((p >> 16) & 0xff) == 0x80 && (p & 0xffff) == 0);
        cairo_surface_destroy(s);
    }
    TrayPixmap broken;
    broken.width = 4;
    broken.height = 4;  // no data
    CHECK(trayPixmapSurface(broken, 20) == nullptr);
}

void testRegistration() {
    using P = std::pair<std::string, std::string>;
    CHECK(parseTrayService("org.kde.StatusNotifierItem-1-1", ":1.5") == P("org.kde.StatusNotifierItem-1-1", "/StatusNotifierItem"));
    CHECK(parseTrayService("/org/ayatana/NotificationItem/x", ":1.7") == P(":1.7", "/org/ayatana/NotificationItem/x"));
    CHECK(parseTrayService(":1.9/StatusNotifierItem", ":1.2") == P(":1.9", "/StatusNotifierItem"));
}

void testPopupLayout() {
    // The rig: 8 unpinned items, elevationMargin 10 -> 3 columns, 100 x 100 background.
    const TrayPopupLayout l = layoutTrayPopup(8, 10);
    CHECK(near(l.background.x, 10) && near(l.background.y, 10));
    CHECK(near(l.background.w, 100) && near(l.background.h, 100));
    CHECK(near(l.windowWidth, 120) && near(l.windowHeight, 120));
    CHECK(l.cells.size() == 8);
    CHECK(near(l.cells[0].x, 20) && near(l.cells[0].y, 20));
    CHECK(near(l.cells[2].x, 80) && near(l.cells[3].y, 50));
    CHECK(near(l.cells[7].x, 50) && near(l.cells[7].y, 80));
    // Two items: 2 columns, one row.
    const TrayPopupLayout two = layoutTrayPopup(2, 10);
    CHECK(near(two.background.w, 70) && near(two.background.h, 40));
    // One item.
    const TrayPopupLayout one = layoutTrayPopup(1, 10);
    CHECK(near(one.background.w, 40) && near(one.background.h, 40));

    // "Input Method" in the rig: 93 x 25 background, 113 x 35 window.
    const TrayToolTipLayout t = layoutTrayToolTip(73, 15);
    CHECK(near(t.background.w, 93) && near(t.background.h, 25));
    CHECK(near(t.windowWidth, 113) && near(t.windowHeight, 35));
    CHECK(near(t.background.x, 10) && near(t.background.y, 5));
    CHECK(near(t.text.x, 20) && near(t.text.y, 10));
}

void testTint() {
    // The missing-icon magenta (217, 0, 216) under colOnLayer0 at 10 %: the
    // rig's QML shows (166, 126, 166) over the popup.
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
    auto* p = reinterpret_cast<uint32_t*>(cairo_image_surface_get_data(s));
    *p = 0xffd900d8;
    cairo_surface_mark_dirty(s);
    tintTrayIcon(s, Color{0.898, 0.882, 0.906, 0.1});
    cairo_surface_flush(s);
    const int r = static_cast<int>((*p >> 16) & 0xff);
    const int g = static_cast<int>((*p >> 8) & 0xff);
    const int b = static_cast<int>(*p & 0xff);
    CHECK(std::abs(r - 166) <= 2 && std::abs(g - 126) <= 2 && std::abs(b - 166) <= 2);
    // Transparent pixels stay transparent; alpha is kept.
    *p = 0x00000000;
    cairo_surface_mark_dirty(s);
    tintTrayIcon(s, Color{1, 1, 1, 0.1});
    cairo_surface_flush(s);
    CHECK(*p == 0);
    cairo_surface_destroy(s);
}

void testIconCache() {
    int loads = 0;
    TrayIcons icons([&loads](const TrayItem&, int pixels) {
        ++loads;
        return cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixels, pixels);
    });
    TrayItem a = item("a");
    const Color none{0, 0, 0, 0};
    CHECK(icons.get(a, 20, none) != nullptr && loads == 1);
    CHECK(icons.get(a, 20, none) != nullptr && loads == 1);  // cached
    icons.get(a, 40, none);  // another scale: another picture
    CHECK(loads == 2 && icons.size() == 2);
    a.iconSerial++;  // the icon changed
    icons.get(a, 20, none);
    CHECK(loads == 3 && icons.size() == 2);
    icons.get(a, 20, Color{1, 1, 1, 0.1});  // the tint changed
    CHECK(loads == 4 && icons.size() == 2);
    // Bounded: the least recently used go first.
    std::vector<TrayItem> many;
    for (int i = 0; i < 40; ++i) many.push_back(item("m" + std::to_string(i)));
    for (const TrayItem& m : many) icons.get(m, 20, none);
    CHECK(icons.size() == TrayIcons::kCapacity);
    const int before = loads;
    icons.get(many.back(), 20, none);
    CHECK(loads == before);
    icons.get(many.front(), 20, none);  // evicted long ago
    CHECK(loads == before + 1);
    icons.clear();
    CHECK(icons.size() == 0);
}

DbusMenuEntry entry(int32_t id, const std::string& text) {
    DbusMenuEntry e;
    e.id = id;
    e.text = text;
    return e;
}

// The rig's fake menu (faketray.py).
DbusMenuEntry fakeMenu() {
    DbusMenuEntry root = entry(0, "");
    DbusMenuEntry check = entry(2, "Show &notifications");
    check.toggle = MenuToggle::CheckBox;
    check.toggleState = 1;
    DbusMenuEntry sep = entry(3, "");
    sep.separator = true;
    DbusMenuEntry mode = entry(4, "Mode");
    mode.submenu = true;
    DbusMenuEntry fast = entry(41, "Fast");
    fast.toggle = MenuToggle::RadioButton;
    fast.toggleState = 1;
    mode.children = {fast, entry(42, "Slow")};
    DbusMenuEntry settings = entry(5, "Settings…");
    settings.iconName = "preferences-system";
    DbusMenuEntry hidden = entry(6, "Hidden");
    hidden.visible = false;
    root.children = {entry(1, "Open window"), check, sep, mode, settings, hidden, entry(7, "Quit")};
    return root;
}

void testMenu() {
    CHECK(dbusMenuLabel("_Open window") == "Open window");
    CHECK(dbusMenuLabel("Show &notifications") == "Show &notifications");
    CHECK(dbusMenuLabel("a__b_c") == "a_bc");
    const DbusMenuEntry root = fakeMenu();
    CHECK(findMenuEntry(root, 42) && findMenuEntry(root, 42)->text == "Slow");
    CHECK(findMenuEntry(root, 99) == nullptr);
    CHECK(findMenuEntry(root, 4)->hasChildren() && !findMenuEntry(root, 1)->hasChildren());

    Theme theme;
    TextMeasurer measurer;
    std::vector<std::string> log;
    TrayMenuView::Host host;
    host.togglePin = [&] { log.push_back("pin"); };
    host.triggered = [&](int32_t id) { log.push_back("clicked " + std::to_string(id)); };
    host.submenuOpened = [&](int32_t id) { log.push_back("opened " + std::to_string(id)); };
    host.submenuClosed = [&](int32_t id) { log.push_back("closed " + std::to_string(id)); };
    host.close = [&] { log.push_back("close"); };
    TrayMenuView view({theme, measurer, [](const char* t) { return std::string(t); }, {}}, host, "Fcitx", true);
    // Before the layout: Pin and the rule.
    CHECK(view.current().rows.size() == 2);
    view.setMenu(&root);
    const TrayMenuPage& page = view.current();
    // Pin, rule, 6 visible entries ("Hidden" left out).
    CHECK(page.rows.size() == 8);
    CHECK(page.checkColumn && page.iconColumn);
    CHECK(page.rows[0].kind == TrayMenuRow::Kind::Pin && near(page.rows[0].rect.h, 36));
    CHECK(page.rows[1].kind == TrayMenuRow::Kind::Rule && near(page.rows[1].rect.y, 40) && near(page.rows[1].rect.h, 1));
    CHECK(near(page.rows[2].rect.y, 45));                    // Open window
    CHECK(page.rows[4].kind == TrayMenuRow::Kind::Separator && near(page.rows[4].rect.y, 121));
    CHECK(near(page.rows[5].rect.y, 126));                   // Mode
    CHECK(near(page.implicitHeight, 234));
    // The rig: the background is 214 x 242 at (10, 10); the window 234 x 262.
    CHECK(near(view.windowHeight(), 262));
    CHECK(near(view.background().x, 10) && near(view.background().h, 242));
    CHECK(near(view.windowWidth(), view.background().w + 20));

    // Mode opens its page (left release), right press goes back.
    const double ox = view.pageX();
    const double oy = view.pageY();
    CHECK(view.rowAt(ox + 50, oy + 126 + 18) == 5);
    view.press(ox + 50, oy + 144, 0x110);
    view.release(ox + 50, oy + 144, 0x110);
    CHECK(view.depth() == 2 && log.back() == "opened 4");
    CHECK(view.current().rows[0].kind == TrayMenuRow::Kind::Back);
    CHECK(view.current().rows[1].kind == TrayMenuRow::Kind::Rule);  // no Pin row in a submenu
    CHECK(view.current().rows.size() == 4);
    view.press(ox + 50, oy + 60, 0x111);
    CHECK(view.depth() == 1 && log.back() == "closed 4");
    // Back is a press (downAction).
    view.press(ox + 50, oy + 144, 0x110);
    view.release(ox + 50, oy + 144, 0x110);
    view.press(ox + 50, oy + 18, 0x110);
    CHECK(view.depth() == 1 && log.back() == "closed 4");
    // An entry: clicked, then the menu closes; released anywhere.
    view.press(ox + 50, oy + 45 + 18, 0x110);
    view.release(ox + 500, oy + 500, 0x110);
    CHECK(log.size() >= 2 && log[log.size() - 2] == "clicked 1" && log.back() == "close");
    // Pin.
    view.press(ox + 50, oy + 18, 0x110);
    view.release(ox + 50, oy + 18, 0x110);
    CHECK(log.back() == "pin");
    // The separator and the rule do nothing.
    const size_t before = log.size();
    view.press(ox + 50, oy + 121, 0x110);
    view.release(ox + 50, oy + 121, 0x110);
    CHECK(log.size() == before);
    // A submenu whose entry goes away is popped.
    view.press(ox + 50, oy + 144, 0x110);
    view.release(ox + 50, oy + 144, 0x110);
    DbusMenuEntry smaller = fakeMenu();
    smaller.children.erase(smaller.children.begin() + 3);
    view.setMenu(&smaller);
    CHECK(view.depth() == 1);

    // The shell's own menu (the bar's keyboard layouts): no Pin, no rule; a
    // radio column for the layouts.
    DbusMenuEntry layouts;
    for (int i = 0; i < 2; ++i) {
        DbusMenuEntry e;
        e.id = 100 + i;
        e.text = i ? "Russian (phonetic)" : "English (US)";
        e.toggle = MenuToggle::RadioButton;
        e.toggleState = i == 1 ? 1 : 0;
        layouts.children.push_back(e);
    }
    DbusMenuEntry sep;
    sep.id = 1;
    sep.separator = true;
    layouts.children.push_back(sep);
    DbusMenuEntry more;
    more.id = 2;
    more.text = "Layouts and variants\u2026";
    layouts.children.push_back(more);
    std::vector<std::string> own;
    TrayMenuView::Host ownHost;
    ownHost.triggered = [&](int32_t id) { own.push_back("clicked " + std::to_string(id)); };
    ownHost.close = [&] { own.push_back("close"); };
    TrayMenuView local({theme, measurer, [](const char* t) { return std::string(t); }, {}}, ownHost, "", false);
    local.setShowRule(false);
    local.setMenu(&layouts);
    CHECK(local.current().rows.size() == 4 && local.current().rows[0].kind == TrayMenuRow::Kind::Entry);
    CHECK(local.current().checkColumn && near(local.current().rows[0].rect.y, 0));
    local.press(local.pageX() + 50, local.pageY() + 18, 0x110);
    local.release(local.pageX() + 50, local.pageY() + 18, 0x110);
    CHECK(own.size() == 2 && own[0] == "clicked 100" && own[1] == "close");
}

}  // namespace

int main() {
    testSplit();
    testOrderAndTooltip();
    testPixmaps();
    testRegistration();
    testPopupLayout();
    testTint();
    testIconCache();
    testMenu();
    if (failures == 0) std::cout << "tray: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
