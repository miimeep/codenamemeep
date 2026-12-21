// Module 17b verification: the texts (symbols, times, bodies as markup), and
// the popup column on a private bus: card geometry, expanding, hovering and
// leaving, swiping, middle click, action buttons, and no timer once at rest.
#include <linux/input-event-codes.h>
#include <pango/pango.h>
#include <unistd.h>

#include <filesystem>
#include <iostream>
#include <memory>

#include "notificationbus.h"
#include "notifications/popup.h"
#include "notifications/text.h"

using namespace codenamemeep;
using namespace codenamemeep::test;
using std::chrono::milliseconds;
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

std::string plain(const std::string& markup) {
    char* text = nullptr;
    if (!pango_parse_markup(markup.c_str(), -1, 0, nullptr, &text, nullptr, nullptr)) return "INVALID";
    std::string out = text;
    g_free(text);
    return out;
}

void testText() {
    CHECK(notificationSymbol("Battery low") == "power");
    CHECK(notificationSymbol("Something") == "chat");
    const int64_t now = 1797879450000;
    CHECK(friendlyNotificationTime(now - 20'000, now) == "Now");
    CHECK(friendlyNotificationTime(now - 5 * 60'000, now) == "5m");

    auto blocks = parseNotificationBody("a <b>bold</b> <a href=\"https://x.org/?a=1&amp;b=2\">link</a><br>c", "#308cc6");
    CHECK(blocks.size() == 1 && plain(blocks[0].markup) == "a bold link\nc");
    CHECK(blocks[0].links.size() == 1 && blocks[0].links[0].url == "https://x.org/?a=1&b=2" && blocks[0].links[0].start == 7
          && blocks[0].links[0].end == 11);
    blocks = parseNotificationBody("x<img src=\"/tmp/a.png\">y", "#308cc6");
    CHECK(blocks.size() == 3 && blocks[1].image == "/tmp/a.png");
    // Broken markup never reaches Pango unbalanced.
    for (const char* text : {"1 < 2 && 3 > 2", "<b><i>x</b></i>", "<b", "</b>x", "<a href='q", "&bogus; &#x41; &#0;", "<script>x</script>",
                             "<b>open", "<span foreground='red'>s</span>"}) {
        for (const BodyBlock& b : parseNotificationBody(text, "#308cc6")) CHECK(plain(b.markup) != "INVALID");
        CHECK(plain(firstBodyLine(text, "#308cc6")) != "INVALID");
    }
}

void testPopup(const std::string& address, const fs::path& dir) {
    const Theme theme;
    const Translation translation;
    SessionBus bus;
    bus.open(address);
    std::unique_ptr<NotificationPopup> view;
    Notifications::Env serviceEnv;
    serviceEnv.historyFile = dir / "notifications.json";
    serviceEnv.imageDir = dir / "images";
    serviceEnv.defaultTimeout = [] { return 7000; };
    serviceEnv.changed = [&view] {
        if (view) view->update();
    };
    Notifications service(bus, std::move(serviceEnv));
    service.start();
    Client client(address);
    std::string copied;
    view = std::make_unique<NotificationPopup>(NotificationPopup::Env{
        theme, translation, service, [](const std::string&, int) { return std::optional<fs::path>(); }, {}, dir / "icons",
        dir / "images", [](const std::string&) {}, [&copied](const std::string& text) { copied = text; }});
    view->setSize(410, 1000);
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 410, 1000);
    auto now = NotificationPopup::Clock::now();
    // Frames until nothing moves.
    const auto settle = [&] {
        for (int i = 0; i < 200; ++i) {
            view->tick(now);
            if (!view->needsDraw()) break;
            cairo_t* cr = cairo_create(surface);
            view->draw(cr, now);
            cairo_destroy(cr);
            now += milliseconds(16);
        }
        CHECK(!view->needsDraw());
    };
    const auto has = [&](const std::string& text) { return view->summary().find(text) != std::string::npos; };
    const auto click = [&](double x, double y, uint32_t button) {
        view->pointerMotion(x, y);
        view->press(x, y, button);
        view->release(x, y, button);
        settle();
    };

    // The time a notification came decides the order of the groups.
    notify(bus, service, client, {.app = "One"});
    usleep(2000);
    notify(bus, service, client, {.app = "Two", .actions = {"open", "Open"}});
    usleep(2000);
    notify(bus, service, client, {.app = "Two", .summary = "second"});
    settle();
    CHECK(has("group Two y=0 h=80 count=2"));
    CHECK(has("group One y=83 h=59 count=1"));
    CHECK(view->inputRect().w > 0 && view->paintedBottom() > 142 && view->paintedBottom() < 180);

    // Right click expands and collapses; the pointer keeps the group from expiring.
    click(200, 20, BTN_RIGHT);
    CHECK(has("count=2 expanded hovered"));
    click(200, 20, BTN_RIGHT);
    CHECK(has("group Two y=0 h=80 count=2 hovered"));

    // A short drag springs back, a long one to the right dismisses.
    view->press(200, 20, BTN_LEFT);
    view->pointerMotion(240, 20);
    view->release(240, 20, BTN_LEFT);
    settle();
    CHECK(service.list().size() == 3);
    // Leaving ends the group's popups, but the list keeps them. (Moving within
    // the column would pass the pointer on to the card that slides up.)
    view->pointerLeave();
    settle();
    CHECK(service.popupCount() == 1 && service.list().size() == 3);
    CHECK(has("group One y=0 h=59"));
    view->pointerMotion(200, 20);
    settle();
    view->press(200, 20, BTN_LEFT);
    for (int x = 210; x <= 320; x += 10) view->pointerMotion(x, 20);
    view->release(320, 20, BTN_LEFT);
    settle();
    CHECK(service.popupCount() == 0 && service.list().size() == 2 && !service.find(1));
    CHECK(view->timeoutMs(now) == -1);
    view->pointerLeave();

    // Buttons of an expanded card: close, the actions, copy.
    notify(bus, service, client, {.app = "Three", .body = "copy me", .actions = {"open", "Open"}});
    settle();
    click(200, 20, BTN_RIGHT);
    CHECK(has("h=98 count=1 expanded"));
    client.signals.clear();
    click(145, 80, BTN_LEFT);
    pump(bus, service, client, [&] { return client.signals.size() == 2; });
    CHECK(client.signals.size() == 2 && client.signals[0] == "Action 4 open");
    CHECK(!service.find(4));
    view->pointerLeave();
    settle();

    // Middle click dismisses.
    notify(bus, service, client, {.app = "Four"});
    settle();
    click(200, 20, BTN_MIDDLE);
    CHECK(service.list().size() == 2 && service.popupCount() == 0);
    CHECK(copied.empty());
    cairo_surface_destroy(surface);
    view.reset();
}

}  // namespace

int main() {
    testText();
    const PrivateBus bus;
    if (bus.address.empty()) {
        std::cerr << "dbus-daemon is not installed: only the pure checks ran\n";
        return failures ? 1 : 77;
    }
    char pattern[] = "/tmp/cnm-popup-XXXXXX";
    const fs::path dir = mkdtemp(pattern);
    testPopup(bus.address, dir);
    fs::remove_all(dir);
    if (failures == 0) std::cout << "notificationpopup: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
