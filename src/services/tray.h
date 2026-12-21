// Quickshell.Services.SystemTray and services/TrayService.qml: the
// StatusNotifierItems on the session bus. codenamemeep is the
// StatusNotifierWatcher when that name is free; when another program holds it
// (qs, a desktop), it registers as a host with that watcher and reads its
// items instead, and takes the name over once the holder goes. Everything is
// signals and async calls on the daemon's one bus connection (poll() loop).
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "services/dbus.h"

namespace codenamemeep {

enum class TrayStatus { Passive, Active, NeedsAttention };

// An IconPixmap entry: ARGB32 in network byte order, as sent.
struct TrayPixmap {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> argb;
};

struct TrayItem {
    std::string service;  // the bus name it was registered under
    std::string path;     // its object path
    std::string owner;    // the unique name behind `service`
    std::string id;
    std::string title;
    TrayStatus status = TrayStatus::Active;
    std::string iconName;
    std::string iconThemePath;
    std::string attentionIconName;
    // Of IconPixmap / AttentionIconPixmap, only those nearest the sizes the
    // bar draws (20 px at scale 1 and 2) are kept.
    std::vector<TrayPixmap> iconPixmaps;
    std::vector<TrayPixmap> attentionPixmaps;
    std::string tooltipTitle;
    std::string tooltipDescription;
    std::string menuPath;  // com.canonical.dbusmenu object; empty: none
    bool itemIsMenu = false;
    uint64_t iconSerial = 0;  // changes whenever the icon may look different
    bool ready = false;       // the first GetAll has answered

    // SystemTrayItem.icon: the attention icon while NeedsAttention.
    const std::string& shownIconName() const;
    const std::vector<TrayPixmap>& shownPixmaps() const;
    bool hasMenu() const { return !menuPath.empty(); }
    // "service/path": the watcher's RegisteredStatusNotifierItems entry.
    std::string key() const { return service + path; }

    static constexpr size_t kMaxText = 1024;
};

// SystemTrayItem.createPixmap: the pixmap nearest `size` (sum of the width
// and height differences); nullptr when there is none.
const TrayPixmap* nearestTrayPixmap(const std::vector<TrayPixmap>& pixmaps, int size);
// Keeps the pixmaps nearest each of `sizes`, drops the rest.
std::vector<TrayPixmap> keepNearestPixmaps(std::vector<TrayPixmap> pixmaps, const std::vector<int>& sizes);
// A registration string ("service/path", "service", or just "/path" from
// `sender`) as service and path.
std::pair<std::string, std::string> parseTrayService(const std::string& text, const std::string& sender);
// The order SystemTray.items shows: by id, ignoring case.
bool trayItemBefore(const TrayItem& a, const TrayItem& b);

// TrayService.qml's pinned / unpinned split.
struct TraySplit {
    std::vector<const TrayItem*> pinned;    // in the bar
    std::vector<const TrayItem*> unpinned;  // in the overflow menu
};
TraySplit splitTrayItems(const std::vector<const TrayItem*>& items, const std::vector<std::string>& pinnedIds,
                         bool invertPinned, bool filterPassive);
// TrayService.getTooltipForItem.
std::string trayTooltip(const TrayItem& item, bool showItemId);

class Tray {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr const char* kWatcherName = "org.kde.StatusNotifierWatcher";
    static constexpr size_t kMaxItems = 64;

    struct Env {
        std::function<void()> changed;  // the items or how one looks changed
        std::vector<int> pixmapSizes = {20, 40};
    };

    Tray(SessionBus& bus, Env env);
    ~Tray();
    Tray(const Tray&) = delete;
    Tray& operator=(const Tray&) = delete;

    void start();
    void stop();  // the bus went away

    // Ready items, in SystemTray.items order.
    std::vector<const TrayItem*> items() const;
    const TrayItem* find(const std::string& key) const;

    void activate(const std::string& key, int x, int y);
    void secondaryActivate(const std::string& key, int x, int y);

    bool isWatcher() const { return watcher_; }
    const std::string& status() const { return status_; }

    int timeoutMs(Clock::time_point now) const;
    void tick(Clock::time_point now);

private:
    struct Item;

    static int onRegisterItem(sd_bus_message* m, void* data, sd_bus_error*);
    static int onRegisterHost(sd_bus_message* m, void* data, sd_bus_error*);
    static int propItems(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void* data,
                         sd_bus_error*);
    static int propHostRegistered(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*,
                                  sd_bus_error*);
    static int propVersion(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*,
                           sd_bus_error*);
    static int onWatcherOwner(sd_bus_message* m, void* data, sd_bus_error*);
    static int onWatcherItems(sd_bus_message* m, void* data, sd_bus_error*);
    static int onWatcherItemSignal(sd_bus_message* m, void* data, sd_bus_error*);
    static int onItemSignal(sd_bus_message* m, void* data, sd_bus_error*);
    static int onItemOwnerChanged(sd_bus_message* m, void* data, sd_bus_error*);
    static int onItemOwner(sd_bus_message* m, void* data, sd_bus_error*);
    static int onItemProperties(sd_bus_message* m, void* data, sd_bus_error*);

    void requestName();
    void becomeHost();
    void dropHost();
    void add(const std::string& service, const std::string& path, const std::string& owner);
    void remove(Item& item);
    void removeOwner(const std::string& owner);
    void watchOwner(Item& item);
    void fetch(Item& item);
    void readProperties(Item& item, sd_bus_message* m);
    Item* findItem(const std::string& owner, const std::string& path);
    void changed();
    void emitWatcherSignal(const char* member, const std::string& text);

    SessionBus& bus_;
    Env env_;
    std::vector<std::unique_ptr<Item>> items_;
    BusSlot object_;
    BusSlot watcherOwnerMatch_;
    BusSlot itemSignalMatch_;
    // Host mode: what the other watcher says.
    BusSlot hostItemsCall_;
    BusSlot hostRegisterCall_;
    BusSlot hostRegisteredMatch_;
    BusSlot hostUnregisteredMatch_;
    std::string hostName_;
    bool watcher_ = false;
    bool host_ = false;
    std::optional<Clock::time_point> retry_;
    std::string status_ = "not started";
};

}  // namespace codenamemeep
