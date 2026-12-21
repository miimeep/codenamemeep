// A private dbus-daemon and a Notify client for the notification tests. The
// user's session bus is never opened.
#pragma once

#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "services/notifications.h"

namespace codenamemeep::test {

struct PrivateBus {
    pid_t child = -1;
    std::string address;  // empty: dbus-daemon is not installed

    PrivateBus() {
        int fds[2];
        if (pipe(fds) != 0) return;
        child = fork();
        if (child == 0) {
            dup2(fds[1], STDOUT_FILENO);
            close(fds[0]);
            execlp("dbus-daemon", "dbus-daemon", "--session", "--nofork", "--print-address=1", static_cast<char*>(nullptr));
            _exit(127);
        }
        close(fds[1]);
        for (char c; read(fds[0], &c, 1) == 1 && c != '\n';) address += c;
        close(fds[0]);
    }
    ~PrivateBus() {
        if (child <= 0) return;
        if (!address.empty()) kill(child, SIGTERM);
        waitpid(child, nullptr, 0);
    }
};

struct Sent {
    std::string app = "app";
    std::string summary = "summary";
    std::string body = "body";
    uint32_t replaces = 0;
    std::vector<std::string> actions = {};
    int expire = 0;
    std::string icon = {};
    int urgency = 1;
    bool transient = false;
    std::string imagePath = {};
    int imageSide = 0;  // image-data: an opaque square
};

struct Client {
    SessionBus bus;
    sd_bus_slot* match = nullptr;
    std::vector<std::string> signals;  // "Closed 3 2", "Action 3 open"
    uint32_t id = 0;
    int replies = 0;
    int errors = 0;

    explicit Client(const std::string& address) {
        bus.open(address);
        sd_bus_match_signal(bus.get(), &match, nullptr, "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
                            nullptr, &Client::onSignal, this);
    }
    ~Client() { sd_bus_slot_unref(match); }

    static int onSignal(sd_bus_message* m, void* data, sd_bus_error*) {
        auto& self = *static_cast<Client*>(data);
        uint32_t id = 0;
        if (sd_bus_message_is_signal(m, nullptr, "NotificationClosed")) {
            uint32_t reason = 0;
            sd_bus_message_read(m, "uu", &id, &reason);
            self.signals.push_back("Closed " + std::to_string(id) + " " + std::to_string(reason));
        } else if (sd_bus_message_is_signal(m, nullptr, "ActionInvoked")) {
            const char* key = "";
            sd_bus_message_read(m, "us", &id, &key);
            self.signals.push_back("Action " + std::to_string(id) + " " + key);
        }
        return 0;
    }
    static int onReply(sd_bus_message* m, void* data, sd_bus_error*) {
        auto& self = *static_cast<Client*>(data);
        ++self.replies;
        if (sd_bus_message_is_method_error(m, nullptr)) ++self.errors;
        else sd_bus_message_read(m, "u", &self.id);
        return 0;
    }

    sd_bus_message* call(const char* member) {
        sd_bus_message* m = nullptr;
        sd_bus_message_new_method_call(bus.get(), &m, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                                       "org.freedesktop.Notifications", member);
        return m;
    }
    void send(sd_bus_message* m) {
        sd_bus_call_async(bus.get(), nullptr, m, &Client::onReply, this, 2'000'000);
        sd_bus_message_unref(m);
        sd_bus_flush(bus.get());
    }
    void close(uint32_t closed) {
        sd_bus_message* m = call("CloseNotification");
        sd_bus_message_append(m, "u", closed);
        send(m);
    }
    void notify(const Sent& s) {
        sd_bus_message* m = call("Notify");
        sd_bus_message_append(m, "susss", s.app.c_str(), s.replaces, s.icon.c_str(), s.summary.c_str(), s.body.c_str());
        sd_bus_message_open_container(m, 'a', "s");
        for (const std::string& a : s.actions) sd_bus_message_append(m, "s", a.c_str());
        sd_bus_message_close_container(m);
        sd_bus_message_open_container(m, 'a', "{sv}");
        sd_bus_message_append(m, "{sv}", "urgency", "y", s.urgency);
        sd_bus_message_append(m, "{sv}", "x-unknown", "(is)", 1, "x");
        if (s.transient) sd_bus_message_append(m, "{sv}", "transient", "b", 1);
        if (!s.imagePath.empty()) sd_bus_message_append(m, "{sv}", "image-path", "s", s.imagePath.c_str());
        if (s.imageSide > 0) {
            const std::vector<uint8_t> data(static_cast<size_t>(s.imageSide * s.imageSide * 3), 200);
            sd_bus_message_open_container(m, 'e', "sv");
            sd_bus_message_append(m, "s", "image-data");
            sd_bus_message_open_container(m, 'v', "(iiibiiay)");
            sd_bus_message_open_container(m, 'r', "iiibiiay");
            sd_bus_message_append(m, "iiibii", s.imageSide, s.imageSide, s.imageSide * 3, 0, 8, 3);
            sd_bus_message_append_array(m, 'y', data.data(), data.size());
            sd_bus_message_close_container(m);
            sd_bus_message_close_container(m);
            sd_bus_message_close_container(m);
        }
        sd_bus_message_close_container(m);
        sd_bus_message_append(m, "i", s.expire);
        send(m);
    }
};

// The daemon's loop: poll on both connections until `done`, or `ms` have gone.
inline bool pump(SessionBus& bus, Notifications& service, Client& client, const std::function<bool()>& done, int ms = 2000) {
    using Clock = std::chrono::steady_clock;
    const auto end = Clock::now() + std::chrono::milliseconds(ms);
    while (true) {
        bus.process();
        client.bus.process();
        service.tick(Clock::now());
        if (done()) return true;
        if (Clock::now() >= end) return false;
        sd_bus_flush(bus.get());
        pollfd fds[2] = {{bus.fd(), POLLIN, 0}, {client.bus.fd(), POLLIN, 0}};
        const int wait = service.timeoutMs(Clock::now());
        poll(fds, 2, wait < 0 ? 5 : std::min(wait, 5));
    }
}

inline uint32_t notify(SessionBus& bus, Notifications& service, Client& client, const Sent& sent) {
    const int before = client.replies;
    client.notify(sent);
    pump(bus, service, client, [&] { return client.replies > before; });
    return client.id;
}

}  // namespace codenamemeep::test
