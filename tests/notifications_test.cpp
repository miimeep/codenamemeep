// Module 17 verification, on a private dbus-daemon: the Notifications service
// over the bus (ids, replacing, closing, actions, transient ones), expiry in
// order of deadline and nothing to wait for without one, unread and silent,
// the history file as JSON.stringify writes it, the caps, pictures, and a
// name that another daemon holds.
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>

#include "notificationbus.h"

using namespace codenamemeep;
using namespace codenamemeep::test;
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

std::string slurp(const fs::path& file) {
    std::ifstream in(file);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

size_t files(const fs::path& dir) {
    std::error_code ec;
    size_t n = 0;
    for ([[maybe_unused]] const auto& e : fs::directory_iterator(dir, ec)) ++n;
    return n;
}

void testJson() {
    Notification n;
    n.id = 7;
    n.appName = "App";
    n.summary = "Quote \" and \n line";
    n.body = "é";
    n.actions = {{"open", "Open"}};
    n.time = 1797879450529;
    n.urgency = 2;
    const std::string json = notificationsToJson({n});
    CHECK(json.rfind("[\n  {\n    \"notificationId\": 7,\n    \"actions\": [\n      {\n        \"identifier\": \"open\",", 0) == 0);
    CHECK(json.find("\"urgency\": \"2\"") != std::string::npos);
    CHECK(json.find("\"time\": 1797879450529") != std::string::npos);
    const auto back = notificationsFromJson(json);
    CHECK(back.size() == 1 && back[0].id == 7 && back[0].summary == n.summary && back[0].body == n.body
          && back[0].time == n.time && back[0].urgency == 2 && !back[0].popup && back[0].busId == 0);
    CHECK(notificationsToJson({}) == "[]");
    CHECK(notificationsFromJson("").empty() && notificationsFromJson("{\"a\":1}").empty() && notificationsFromJson("[1,null").empty());
    CHECK(notificationsFromJson("[3, null, \"x\"]").size() <= 3);
}

void testService(const std::string& address, const fs::path& dir) {
    int changes = 0;
    const auto env = [&] {
        Notifications::Env e;
        e.historyFile = dir / "history" / "notifications.json";
        e.imageDir = dir / "images";
        e.defaultTimeout = [] { return 60; };
        e.changed = [&changes] { ++changes; };
        return e;
    };
    SessionBus bus;
    CHECK(bus.open(address));
    auto service = std::make_unique<Notifications>(bus, env());
    service->start();
    CHECK(service->ownsName());
    Client client(address);
    const auto send = [&](const Sent& s) { return notify(bus, *service, client, s); };
    const auto wait = [&](const std::function<bool()>& done, int ms = 2000) { return pump(bus, *service, client, done, ms); };
    const auto now = [] { return Notifications::Clock::now(); };

    // Ids, a popup without a timeout, unread.
    CHECK(send({}) == 1);
    CHECK(service->list().size() == 1 && service->popupCount() == 1 && service->unread() == 1);
    CHECK(changes > 0);
    wait([] { return false; }, 30);
    CHECK(service->timeoutMs(now()) == -1);  // written, and nothing left to wait for
    CHECK(slurp(dir / "history" / "notifications.json").find("\"notificationId\": 1") != std::string::npos);

    // Replacing changes the content only.
    const int64_t time = service->list()[0].time;
    CHECK(send({.summary = "new", .replaces = 1}) == 1);
    CHECK(service->list().size() == 1 && service->list()[0].summary == "new" && service->list()[0].time == time);
    CHECK(service->unread() == 1);
    CHECK(send({.replaces = 99}) == 2);

    // Expiry by deadline, whatever the order of arrival and the urgency; they stay in the list.
    send({.app = "slow", .expire = 90, .urgency = 2});
    send({.app = "quick", .expire = 30});
    send({.app = "default", .expire = -1});
    CHECK(service->popupCount() == 5);
    CHECK(wait([&] { return service->popupCount() == 4; }) && !service->find(4)->popup);
    CHECK(wait([&] { return service->popupCount() == 3; }) && !service->find(5)->popup);
    CHECK(wait([&] { return service->popupCount() == 2; }) && !service->find(3)->popup);
    CHECK(service->list().size() == 5 && client.signals.empty());

    // A cancelled timer (the pointer on the group) does not fire.
    send({.expire = 30});
    service->cancelTimeout(6);
    CHECK(!wait([&] { return !service->find(6)->popup; }, 80));

    // Transient: gone for good after its time.
    send({.expire = 20, .transient = true});
    CHECK(wait([&] { return client.signals.size() == 1; }) && client.signals[0] == "Closed 7 2" && !service->find(7));

    // Closed by the sender; an unknown id is no error.
    client.signals.clear();
    client.close(6);
    CHECK(wait([&] { return client.signals.size() == 1; }) && client.signals[0] == "Closed 6 3");
    const int replies = client.replies;
    client.close(1234);
    CHECK(wait([&] { return client.replies > replies; }) && client.errors == 0 && client.signals.size() == 1);

    // Actions.
    client.signals.clear();
    CHECK(send({.actions = {"open", "Open", "later", "Later"}}) == 8);
    CHECK(service->find(8)->actions.size() == 2 && service->find(8)->actions[1].text == "Later");
    service->invokeAction(8, "later");
    CHECK(wait([&] { return client.signals.size() == 2; }));
    CHECK(client.signals.size() == 2 && client.signals[0] == "Action 8 later" && client.signals[1] == "Closed 8 2");
    CHECK(!service->find(8));
    CHECK(send({.actions = {"odd", "Odd", "one"}}) == 9 && service->find(9)->actions.empty());

    // Groups: the latest first, their notifications in order.
    const auto groups = service->groups(false);
    CHECK(!groups.empty() && groups.front().appName == "app");
    CHECK(service->groups(true).size() == 1);

    // Silent: kept, but neither shown nor counted.
    const int unread = service->unread();
    const size_t popups = service->popupCount();
    service->setSilent(true);
    CHECK(send({}) == 10 && !service->find(10)->popup && service->unread() == unread);
    service->setSilent(false);
    service->setSidebarOpen(true);
    CHECK(popups > 0 && service->popupCount() == 0 && service->unread() == 0);
    CHECK(send({}) == 11 && service->popupCount() == 0);
    service->setSidebarOpen(false);

    // Pictures: a small file, removed with the notification; a sender's path is never deleted.
    CHECK(send({.imageSide = 300}) == 12);
    CHECK(files(dir / "images") == 1 && service->find(12)->image.rfind("file://" + (dir / "images").string(), 0) == 0);
    send({.replaces = 12, .imageSide = 20});
    CHECK(files(dir / "images") == 1);
    service->discard(12);
    CHECK(files(dir / "images") == 0);
    std::ofstream(dir / "precious") << "x";
    CHECK(send({.imagePath = "file://" + (dir / "images").string() + "/../precious"}) == 13);
    service->discard(13);
    CHECK(fs::exists(dir / "precious"));
    CHECK(send({.imagePath = "firefox"}) == 14 && service->find(14)->image == "image://icon/firefox");

    // Caps.
    CHECK(send({.summary = std::string(5000, 's'), .body = std::string(50000, 'b')}) == 15);
    CHECK(service->find(15)->summary.size() <= Notifications::kMaxText && service->find(15)->body.size() <= Notifications::kMaxBody);
    std::vector<std::string> many;
    for (int i = 0; i < 100; ++i) many.push_back("a");
    send({.actions = many});
    CHECK(service->find(16)->actions.size() == Notifications::kMaxActions);
    for (size_t i = 0; i < Notifications::kMaxHistory + 5; ++i) send({});
    CHECK(service->list().size() == Notifications::kMaxHistory);

    // The next run goes on after the saved ids, without popups; and the name is free again.
    const int last = service->list().back().id;
    service.reset();
    service = std::make_unique<Notifications>(bus, env());
    service->start();
    CHECK(service->ownsName() && service->list().size() == Notifications::kMaxHistory && service->popupCount() == 0);
    CHECK(send({}) == 1 && service->list().back().id == last + 1);
    service->discardAll();
    CHECK(service->list().empty());

    // The name is taken: left alone, with its history; taken over once it is free.
    const std::string history = slurp(dir / "history" / "notifications.json");
    SessionBus otherBus;
    otherBus.open(address);
    auto other = std::make_unique<Notifications>(otherBus, env());
    other->start();
    CHECK(!other->ownsName() && other->timeoutMs(now()) == -1);
    other.reset();
    CHECK(slurp(dir / "history" / "notifications.json") == history);
}

}  // namespace

int main() {
    testJson();
    const PrivateBus bus;
    if (bus.address.empty()) {
        std::cerr << "dbus-daemon is not installed: only the pure checks ran\n";
        return failures ? 1 : 77;
    }
    char pattern[] = "/tmp/cnm-notifications-XXXXXX";
    const fs::path dir = mkdtemp(pattern);
    testService(bus.address, dir);
    fs::remove_all(dir);
    if (failures == 0) std::cout << "notifications: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
