#include "services/dbus.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace codenamemeep {

bool SessionBus::open(const std::string& address) {
    if (bus_) return true;
    int r = 0;
    if (address.empty()) {
        r = sd_bus_open_user(&bus_);
    } else {
        r = sd_bus_new(&bus_);
        if (r >= 0) r = sd_bus_set_address(bus_, address.c_str());
        if (r >= 0) r = sd_bus_set_bus_client(bus_, 1);
        if (r >= 0) r = sd_bus_start(bus_);
    }
    if (r >= 0) return true;
    std::fprintf(stderr, "codenamemeep: no session bus: %s\n", std::strerror(-r));
    bus_ = sd_bus_unref(bus_);
    return false;
}

std::string SessionBus::systemAddress() {
    const char* address = std::getenv("DBUS_SYSTEM_BUS_ADDRESS");
    return address && *address ? address : "unix:path=/run/dbus/system_bus_socket";
}

void SessionBus::close() {
    if (bus_) bus_ = sd_bus_flush_close_unref(bus_);
}

int SessionBus::fd() const {
    return bus_ ? std::max(-1, sd_bus_get_fd(bus_)) : -1;
}

short SessionBus::events() const {
    const int events = bus_ ? sd_bus_get_events(bus_) : 0;
    return static_cast<short>(std::max(0, events));
}

int SessionBus::timeoutMs(Clock::time_point now) const {
    uint64_t due = UINT64_MAX;  // CLOCK_MONOTONIC, as steady_clock
    if (!bus_ || sd_bus_get_timeout(bus_, &due) < 0 || due == UINT64_MAX) return -1;
    const auto at = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count());
    return due <= at ? 0 : static_cast<int>(std::min<uint64_t>((due - at + 999) / 1000, 60000));
}

bool SessionBus::process() {
    if (!bus_) return false;
    // Bounded, so a flood of signals cannot starve the Wayland side; what is
    // left makes timeoutMs() 0.
    for (int i = 0; i < 128; ++i) {
        const int r = sd_bus_process(bus_, nullptr);
        if (r < 0) return false;
        if (r == 0) break;
    }
    return true;
}

}  // namespace codenamemeep
