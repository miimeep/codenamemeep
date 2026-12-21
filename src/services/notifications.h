// Notifications.qml and Quickshell's NotificationServer: the
// org.freedesktop.Notifications service, the list behind it with its popup
// flags and timeouts, and the history file. Driven by bus messages and one
// deadline; nothing runs while no popup is up.
//
// The name is asked for once and never queued for: another daemon that holds
// it (swaync, a running qs) is left alone, and the history file is neither
// read nor written while this daemon does not own the name.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "services/dbus.h"

namespace codenamemeep {

struct NotificationAction {
    std::string identifier;
    std::string text;
    bool operator==(const NotificationAction&) const = default;
};

struct Notification {
    int id = 0;           // Notif.notificationId: the bus id plus the offset
    uint32_t busId = 0;   // 0: from the history file, unknown to any sender
    std::vector<NotificationAction> actions;
    std::string appIcon;
    std::string appName;
    std::string body;
    std::string image;    // file://…, image://icon/…, or empty
    std::string summary;
    int64_t time = 0;     // milliseconds since the epoch
    int urgency = 1;
    bool transient = false;
    bool resident = false;
    bool popup = false;
    std::optional<std::chrono::steady_clock::time_point> deadline;  // its NotifTimer

    bool critical() const { return urgency == 2; }
};

// One entry of groupsByAppName. The pointers are valid until the list changes.
struct NotificationGroup {
    std::string appName;
    std::string appIcon;
    int64_t time = 0;
    std::vector<const Notification*> notifications;  // oldest first
};

class Notifications {
public:
    using Clock = std::chrono::steady_clock;

    // Bounds the QML does not have.
    static constexpr size_t kMaxHistory = 200;
    static constexpr size_t kMaxBody = 8192;
    static constexpr size_t kMaxText = 1024;
    static constexpr size_t kMaxActions = 16;
    // Pictures sent over the bus are kept as files of at most this size.
    static constexpr int kImageSize = 96;

    struct Env {
        std::filesystem::path historyFile;  // Directories.notificationsPath
        std::filesystem::path imageDir;
        std::function<int()> defaultTimeout;                             // notifications.timeout
        std::function<std::string(const std::string& desktopEntry)> desktopIcon;  // its Icon=
        std::function<void()> changed;  // the list, a popup flag, silent or unread
    };

    Notifications(SessionBus& bus, Env env);
    ~Notifications();
    Notifications(const Notifications&) = delete;
    Notifications& operator=(const Notifications&) = delete;

    // Puts the service on the bus and asks for the name.
    void start();
    void stop();  // the bus is gone
    bool ownsName() const { return owned_; }
    const std::string& status() const { return status_; }

    const std::vector<Notification>& list() const { return list_; }
    const Notification* find(int id) const;
    // popupGroupsByAppName / groupsByAppName in the order of (popup)AppNameList.
    std::vector<NotificationGroup> groups(bool popupsOnly) const;
    size_t popupCount() const;

    bool silent() const { return silent_; }
    void setSilent(bool silent);
    int unread() const { return unread_; }
    void markAllRead();
    void setSidebarOpen(bool open);  // popupInhibited's other half; opening also times out and reads all

    void discard(int id);
    void discardAll();
    void cancelTimeout(int id);
    void timeout(int id);
    void timeoutAll();
    void invokeAction(int id, const std::string& identifier);

    void tick(Clock::time_point now);
    int timeoutMs(Clock::time_point now) const;
    void flush();  // writes a pending change of the history file

private:
    static int onNotify(sd_bus_message* m, void* data, sd_bus_error* error);
    static int onClose(sd_bus_message* m, void* data, sd_bus_error* error);
    static int onCapabilities(sd_bus_message* m, void* data, sd_bus_error* error);
    static int onServerInformation(sd_bus_message* m, void* data, sd_bus_error* error);
    static int onOwnerChanged(sd_bus_message* m, void* data, sd_bus_error* error);
    static const sd_bus_vtable kVtable[];

    int notify(sd_bus_message* m);
    int readHints(sd_bus_message* m, Notification& n, std::string& desktopEntry, std::string& imagePath,
                  std::string& imageData);
    std::string storeImage(sd_bus_message* m);
    void requestName();
    void load();
    void save();
    void changed(bool save);
    void remove(size_t index, uint32_t reason);
    void emitClosed(uint32_t busId, uint32_t reason);
    void dropImage(const std::string& image);
    Notification* findMutable(int id);

    SessionBus& bus_;
    Env env_;
    BusSlot object_;
    BusSlot ownerMatch_;
    bool owned_ = false;
    std::string status_ = "not started";
    std::optional<Clock::time_point> retry_;

    std::vector<Notification> list_;  // oldest first
    uint32_t nextBusId_ = 1;
    int idOffset_ = 0;
    unsigned imageSerial_ = 0;
    bool silent_ = false;
    bool sidebarOpen_ = false;
    int unread_ = 0;
    bool dirty_ = false;
};

// The history file: JSON.stringify(list, null, 2).
std::string notificationsToJson(const std::vector<Notification>& list);
std::vector<Notification> notificationsFromJson(const std::string& text);

}  // namespace codenamemeep
