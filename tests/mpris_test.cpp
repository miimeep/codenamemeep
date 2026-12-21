// Module 15 verification, on a private dbus-daemon with mock players: which
// player is active, what is read and when (nothing while a track plays),
// position arithmetic, controls, broken metadata, players coming and going,
// and the title clean-up. The user's session bus is never opened.
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "services/dbus.h"
#include "services/mpris.h"

using namespace codenamemeep;
using Clock = MprisPlayer::Clock;
using std::chrono::milliseconds;

namespace {

int failures = 0;

#define CHECK(expr)                                                      \
    do {                                                                 \
        if (!(expr)) {                                                   \
            std::cerr << "FAIL line " << __LINE__ << ": " #expr << '\n'; \
            ++failures;                                                  \
        }                                                                \
    } while (false)

bool near(double a, double b, double eps = 0.03) {
    return std::abs(a - b) <= eps;
}

const std::string kBase = "org.mpris.MediaPlayer2.";

// One player on its own connection.
struct Mock {
    SessionBus bus;
    sd_bus_slot* slot = nullptr;
    std::string status = "Stopped";
    std::string title = "Song";
    std::vector<std::string> artists = {"Artist"};
    std::string trackId = "/track/1";
    int64_t length = 200'000'000;
    int64_t position = 50'000'000;
    double rate = 1;
    bool canControl = true;
    std::string artUrl = std::string(100000, 'a');
    bool seekable = true;
    int64_t seekTarget = -1;
    std::vector<std::string> calls;
    std::map<std::string, int> reads;

    Mock(const std::string& address, const std::string& name) {
        bus.open(address);
        static const sd_bus_vtable vtable[] = {
            SD_BUS_VTABLE_START(0),
            SD_BUS_METHOD("Play", "", "", method, 0),
            SD_BUS_METHOD("Pause", "", "", method, 0),
            SD_BUS_METHOD("Next", "", "", method, 0),
            SD_BUS_METHOD("Previous", "", "", method, 0),
            SD_BUS_METHOD("SetPosition", "ox", "", method, 0),
            SD_BUS_METHOD("Seek", "x", "", method, 0),
            SD_BUS_SIGNAL("Seeked", "x", 0),
            SD_BUS_PROPERTY("CanSeek", "b", get, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_PROPERTY("PlaybackStatus", "s", get, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_PROPERTY("Metadata", "a{sv}", get, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_PROPERTY("Position", "x", get, 0, 0),
            SD_BUS_PROPERTY("Rate", "d", get, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_PROPERTY("CanControl", "b", get, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_PROPERTY("CanPlay", "b", get, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_PROPERTY("CanPause", "b", get, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_PROPERTY("CanGoNext", "b", get, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_PROPERTY("CanGoPrevious", "b", get, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_VTABLE_END,
        };
        sd_bus_add_object_vtable(bus.get(), &slot, "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", vtable, this);
        sd_bus_request_name_async(bus.get(), nullptr, (kBase + name).c_str(), 0, nullptr, nullptr);
    }
    ~Mock() { sd_bus_slot_unref(slot); }

    static int method(sd_bus_message* m, void* data, sd_bus_error*) {
        Mock& self = *static_cast<Mock*>(data);
        self.calls.push_back(sd_bus_message_get_member(m));
        const char* track = nullptr;
        if (self.calls.back() == "SetPosition") sd_bus_message_read(m, "ox", &track, &self.seekTarget);
        if (self.calls.back() == "Seek") sd_bus_message_read(m, "x", &self.seekTarget);
        return sd_bus_reply_method_return(m, "");
    }
    static int get(sd_bus*, const char*, const char*, const char* property, sd_bus_message* reply, void* data,
                   sd_bus_error*) {
        Mock& self = *static_cast<Mock*>(data);
        const std::string name = property;
        ++self.reads[name];
        if (name == "PlaybackStatus") return sd_bus_message_append(reply, "s", self.status.c_str());
        if (name == "Position") return sd_bus_message_append(reply, "x", self.position);
        if (name == "Rate") return sd_bus_message_append(reply, "d", self.rate);
        if (name == "Metadata") {
            sd_bus_message_open_container(reply, 'a', "{sv}");
            sd_bus_message_append(reply, "{sv}", "xesam:title", "s", self.title.c_str());
            sd_bus_message_append(reply, "{sv}", "mpris:trackid", "o", self.trackId.c_str());
            if (self.length >= 0) sd_bus_message_append(reply, "{sv}", "mpris:length", "t", self.length);
            // Things to skip: nested containers and odd types.
            sd_bus_message_append(reply, "{sv}", "x:nested", "a{sv}", 1, "k", "(ii)", 1, 2);
            sd_bus_message_append(reply, "{sv}", "mpris:artUrl", "s", self.artUrl.c_str());
            sd_bus_message_open_container(reply, 'e', "sv");
            sd_bus_message_append(reply, "s", "xesam:artist");
            sd_bus_message_open_container(reply, 'v', "as");
            sd_bus_message_open_container(reply, 'a', "s");
            for (const auto& a : self.artists) sd_bus_message_append(reply, "s", a.c_str());
            for (int i = 0; i < 3; ++i) sd_bus_message_close_container(reply);
            return sd_bus_message_close_container(reply);
        }
        return sd_bus_message_append(reply, "b", name == "CanControl" ? self.canControl : name == "CanSeek" ? self.seekable : true);
    }
    void emit(std::vector<const char*> names) {
        names.push_back(nullptr);
        sd_bus_emit_properties_changed_strv(bus.get(), "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player",
                                            const_cast<char**>(names.data()));
    }
    void set(const std::string& state) {
        status = state;
        emit({"PlaybackStatus"});
    }
};

struct World {
    std::string address;
    SessionBus bus;
    int changes = 0;
    std::unique_ptr<Mpris> mpris;
    std::vector<std::unique_ptr<Mock>> mocks;

    void start() {
        bus.open(address);
        mpris = std::make_unique<Mpris>(bus, [this] { ++changes; });
        mpris->start();
    }
    Mock& add(const std::string& name, const std::string& status = "Stopped") {
        mocks.push_back(std::make_unique<Mock>(address, name));
        mocks.back()->status = status;
        return *mocks.back();
    }
    // The daemon's loop, for `ms`; returns how often our side woke up.
    int run(int ms) {
        const auto end = Clock::now() + milliseconds(ms);
        int wakes = 0;
        while (Clock::now() < end) {
            const auto now = Clock::now();
            if (mpris) mpris->tick(now);
            std::vector<pollfd> fds = {{bus.fd(), bus.events(), 0}};
            int timeout = static_cast<int>(std::chrono::ceil<milliseconds>(end - now).count());
            const auto consider = [&](int t) {
                if (t >= 0) timeout = std::min(timeout, t);
            };
            consider(bus.timeoutMs(now));
            if (mpris) consider(mpris->timeoutMs(now));
            for (auto& mock : mocks) {
                fds.push_back({mock->bus.fd(), mock->bus.events(), 0});
                consider(mock->bus.timeoutMs(now));
            }
            poll(fds.data(), fds.size(), timeout);
            if (fds[0].revents) ++wakes;
            if (bus.get()) bus.process();
            for (auto& mock : mocks) mock->bus.process();
        }
        return wakes;
    }
    std::string activeName() const {
        const MprisPlayer* p = mpris->active();
        return p ? p->name.substr(kBase.size()) : "";
    }
};

void testClean() {
    CHECK(cleanMusicTitle("") == "");
    CHECK(cleanMusicTitle("Plain (live)") == "Plain (live)");
    CHECK(cleanMusicTitle("  (Official) Song") == "Song");
    CHECK(cleanMusicTitle("[MV] {HD} Song [x]") == "Song [x]");  // one pass per bracket, in order
    CHECK(cleanMusicTitle("[MV](HD) Song") == "(HD) Song");
    CHECK(cleanMusicTitle("【東方】 Song") == "Song");
    CHECK(cleanMusicTitle("「OP」『ED』x") == "x");
    CHECK(cleanMusicTitle("(unclosed Song") == "(unclosed Song");
    CHECK(cleanMusicTitle("(only)") == "");
    CHECK(cleanMusicTitle("\u3000Song\u00a0\n") == "Song");
}

void testPosition() {
    MprisPlayer p;
    const auto t0 = Clock::now();
    CHECK(std::isnan(p.progress(t0)));  // stopped, nothing known: no arc
    p.position = 10'000'000;
    p.positionAt = t0;
    p.length = 40'000'000;
    CHECK(p.positionSeconds(t0) == 0);  // stopped
    p.state = PlaybackState::Playing;
    CHECK(near(p.progress(t0 + milliseconds(10000)), 0.5, 1e-9));
    p.rate = 2;
    CHECK(near(p.positionSeconds(t0 + milliseconds(5000)), 20, 1e-9));
    p.state = PlaybackState::Paused;
    CHECK(near(p.progress(t0 + milliseconds(10000)), 0.25, 1e-9));
    p.length = -1;  // unknown length: a full circle
    CHECK(p.progress(t0) == 1);
}

void testPlayers(const std::string& address) {
    World w;
    w.address = address;
    // One player exists before the service starts.
    Mock& a = w.add("a", "Paused");
    w.run(60);
    w.start();
    CHECK(!w.mpris->active());
    w.run(60);
    CHECK(w.activeName() == "a");
    const MprisPlayer* p = w.mpris->active();
    CHECK(p && p->title == "Song" && p->artist == "Artist" && p->length == 200'000'000);
    CHECK(p && near(p->progress(Clock::now()), 0.25, 0.001) && p->canTogglePlaying());

    // A second one, not playing, does not take over; playing does.
    Mock& b = w.add("b", "Paused");
    w.run(60);
    CHECK(w.activeName() == "a" && w.mpris->players(true).size() == 2);
    b.set("Playing");
    w.run(60);
    CHECK(w.activeName() == "b" && w.mpris->active()->isPlaying());
    CHECK(near(w.mpris->active()->positionSeconds(Clock::now()), 50, 0.1));

    // While it plays: no traffic at all, and the position moves on.
    w.run(150);
    const auto reads = b.reads;
    const int changes = w.changes;
    CHECK(w.run(500) == 0);
    CHECK(b.reads == reads && w.changes == changes);
    CHECK(w.mpris->timeoutMs(Clock::now()) == -1 && w.bus.timeoutMs(Clock::now()) == -1);
    CHECK(w.mpris->active()->positionSeconds(Clock::now()) > 50.4);

    // Seeked, then a late position after a state change.
    sd_bus_emit_signal(b.bus.get(), "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", "Seeked", "x",
                       int64_t{120'000'000});
    w.run(40);
    CHECK(near(w.mpris->active()->positionSeconds(Clock::now()), 120, 0.1));
    b.set("Paused");
    w.run(50);
    b.position = 77'000'000;
    w.run(100);
    CHECK(near(w.mpris->active()->positionSeconds(Clock::now()), 77, 1e-6));

    // A new track: metadata, and the position is asked again.
    b.title = std::string(3000, 'x') + "é";
    b.trackId = "/track/2";
    b.artists = {"One", "Two"};
    b.length = -1;
    b.position = 0;
    b.emit({"Metadata"});
    w.run(60);
    p = w.mpris->active();
    CHECK(p->title.size() == MprisPlayer::kMaxText && p->artist == "One, Two" && p->length == -1);
    CHECK(p->positionSeconds(Clock::now()) == 0);

    // Controls: Play or Pause by state, never PlayPause; only when allowed.
    w.mpris->togglePlaying();
    w.mpris->next();
    w.mpris->previous();
    w.run(40);
    CHECK((b.calls == std::vector<std::string>{"Play", "Next", "Previous"}) && a.calls.empty());

    // The popup's: one named player, and seeking (whole milliseconds).
    CHECK(p->artUrl.empty());  // far too long: an embedded picture
    b.artUrl = "https://example.org/cover.png";
    b.emit({"Metadata"});
    w.run(60);
    CHECK(w.mpris->active()->artUrl == b.artUrl);
    w.mpris->next(kBase + "a");
    w.mpris->previous(kBase + "a");
    w.mpris->togglePlaying(kBase + "a");
    w.mpris->next(kBase + "nobody");
    w.mpris->setPosition(kBase + "b", 12.3456);
    CHECK(near(w.mpris->active()->positionSeconds(Clock::now()), 12.345, 1e-9));
    w.run(40);
    CHECK((a.calls == std::vector<std::string>{"Next", "Previous", "Play"}));
    CHECK(b.calls.back() == "SetPosition" && b.seekTarget == 12'345'000);
    b.seekable = false;
    b.emit({"CanSeek"});
    w.run(40);
    w.mpris->setPosition(kBase + "b", 1);
    w.run(40);
    CHECK(b.seekTarget == 12'345'000);
    a.calls.clear();

    b.set("Playing");
    w.run(40);
    w.mpris->togglePlaying();
    w.run(40);
    CHECK(b.calls.back() == "Pause");
    b.canControl = false;
    b.emit({"CanControl"});
    a.set("Playing");
    w.run(40);
    CHECK(w.activeName() == "a");
    b.calls.clear();
    w.mpris->pauseAll();
    w.run(40);
    CHECK(b.calls.empty() && a.calls == std::vector<std::string>{"Pause"});

    // The active player quits: the next one is shown; then none.
    w.mocks.erase(w.mocks.begin());
    w.run(60);
    CHECK(w.activeName() == "b" && w.mpris->players(false).size() == 1);
    w.mocks.clear();
    w.run(60);
    CHECK(!w.mpris->active() && w.mpris->players(false).empty());
    w.mpris->togglePlaying();  // nobody there

    // Duplicates (MprisController.isRealPlayer).
    for (const char* name : {"playerctld", "firefox.instance1", "music.mpd", "mpd"}) w.add(name);
    w.run(100);
    CHECK(w.mpris->players(false).size() == 4 && w.mpris->players(true).size() == 2);
    w.add("plasma-browser-integration");
    w.run(100);
    CHECK(w.mpris->players(true).size() == 2);  // firefox gone, plasma there

    // The bus goes away.
    w.mpris->clear();
    CHECK(!w.mpris->active());
    w.mocks.clear();
    w.mpris.reset();
}

}  // namespace

int main() {
    testClean();
    testPosition();
    int fds[2];
    if (pipe(fds) != 0) return 1;
    const pid_t child = fork();
    if (child == 0) {
        dup2(fds[1], STDOUT_FILENO);
        close(fds[0]);
        execlp("dbus-daemon", "dbus-daemon", "--session", "--nofork", "--print-address=1", static_cast<char*>(nullptr));
        _exit(127);
    }
    close(fds[1]);
    std::string address;
    for (char c; read(fds[0], &c, 1) == 1 && c != '\n';) address += c;
    if (address.empty()) {
        std::cerr << "dbus-daemon is not installed: only the pure checks ran\n";
        waitpid(child, nullptr, 0);
        return failures ? 1 : 77;
    }
    testPlayers(address);
    SessionBus none;
    CHECK(!none.open("unix:path=/nonexistent/bus") && none.fd() == -1 && none.timeoutMs(Clock::now()) == -1);
    kill(child, SIGTERM);
    waitpid(child, nullptr, 0);
    if (failures == 0) std::cout << "mpris: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
