// The daemon's one session-bus connection (sd-bus), driven by the main poll
// loop. Opened by the first service that needs it.
#pragma once

#include <chrono>
#include <cstdint>
#include <string>

// <systemd/sd-bus.h>, not <sd-bus.h>: libsystemd's headers sit only under
// /usr/include/systemd/ (its pkg-config adds no -I), while elogind ships both
// layouts, so this path works with either.
#include <systemd/sd-bus.h>

namespace codenamemeep {

// Owned sd_bus_slot: dropping it cancels the match or the pending call.
class BusSlot {
public:
    BusSlot() = default;
    ~BusSlot() { reset(); }
    BusSlot(const BusSlot&) = delete;
    BusSlot& operator=(const BusSlot&) = delete;
    void reset() { slot_ = sd_bus_slot_unref(slot_); }
    sd_bus_slot** out() {
        reset();
        return &slot_;
    }
    explicit operator bool() const { return slot_ != nullptr; }

private:
    sd_bus_slot* slot_ = nullptr;
};

class SessionBus {
public:
    using Clock = std::chrono::steady_clock;

    SessionBus() = default;
    ~SessionBus() { close(); }
    SessionBus(const SessionBus&) = delete;
    SessionBus& operator=(const SessionBus&) = delete;

    // `address` empty: the user's session bus. Returns false if there is none.
    bool open(const std::string& address = {});
    void close();
    // The system bus's address (DBUS_SYSTEM_BUS_ADDRESS, else the usual socket).
    static std::string systemAddress();
    sd_bus* get() const { return bus_; }

    // For poll(): valid until the next call into the bus.
    int fd() const;
    short events() const;
    int timeoutMs(Clock::time_point now) const;  // -1: none
    // Handles what has arrived. Returns false once the connection is lost.
    bool process();

private:
    sd_bus* bus_ = nullptr;
};

}  // namespace codenamemeep
