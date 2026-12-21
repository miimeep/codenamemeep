#include "services/tray.h"

#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>

namespace codenamemeep {

namespace {

constexpr const char* kWatcherPath = "/StatusNotifierWatcher";
constexpr const char* kWatcherInterface = "org.kde.StatusNotifierWatcher";
constexpr const char* kItemInterface = "org.kde.StatusNotifierItem";
constexpr const char* kDefaultItemPath = "/StatusNotifierItem";
// After the watcher's holder goes: a restarting one goes first.
constexpr auto kNameGrace = std::chrono::milliseconds(2000);
constexpr int kMaxPixmapSide = 1024;

std::string cut(const char* text, size_t limit = TrayItem::kMaxText) {
    if (!text) return {};
    const size_t length = strnlen(text, limit + 1);
    size_t n = std::min(length, limit);
    if (n < length) {
        while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) --n;
    }
    return std::string(text, n);
}

// Reads a variant holding a basic `type`; anything else is skipped.
template <typename T>
bool readVariant(sd_bus_message* m, char type, T& out) {
    const char* contents = nullptr;
    if (sd_bus_message_peek_type(m, nullptr, &contents) < 0 || !contents) return false;
    if (contents[0] != type || contents[1] != '\0') {
        sd_bus_message_skip(m, "v");
        return false;
    }
    return sd_bus_message_read(m, "v", contents, &out) >= 0;
}

bool readStringVariant(sd_bus_message* m, std::string& out) {
    const char* value = nullptr;
    const char* contents = nullptr;
    if (sd_bus_message_peek_type(m, nullptr, &contents) < 0 || !contents) return false;
    if ((contents[0] != 's' && contents[0] != 'o') || contents[1] != '\0') {
        sd_bus_message_skip(m, "v");
        return false;
    }
    if (sd_bus_message_read(m, "v", contents, &value) < 0) return false;
    out = cut(value);
    return true;
}

// a(iiay), the message positioned inside the array.
void readPixmapArray(sd_bus_message* m, std::vector<TrayPixmap>& out) {
    while (sd_bus_message_enter_container(m, 'r', "iiay") > 0) {
        int32_t width = 0;
        int32_t height = 0;
        const void* data = nullptr;
        size_t size = 0;
        if (sd_bus_message_read(m, "ii", &width, &height) >= 0 && sd_bus_message_read_array(m, 'y', &data, &size) >= 0
            && width > 0 && height > 0 && width <= kMaxPixmapSide && height <= kMaxPixmapSide
            && size == static_cast<size_t>(width) * static_cast<size_t>(height) * 4) {
            TrayPixmap p;
            p.width = width;
            p.height = height;
            p.argb.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
            out.push_back(std::move(p));
        }
        sd_bus_message_exit_container(m);
    }
}

bool readPixmapsVariant(sd_bus_message* m, std::vector<TrayPixmap>& out) {
    const char* contents = nullptr;
    if (sd_bus_message_peek_type(m, nullptr, &contents) < 0 || !contents || std::strcmp(contents, "a(iiay)") != 0) {
        sd_bus_message_skip(m, "v");
        return false;
    }
    out.clear();
    if (sd_bus_message_enter_container(m, 'v', "a(iiay)") < 0) return false;
    if (sd_bus_message_enter_container(m, 'a', "(iiay)") >= 0) {
        readPixmapArray(m, out);
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    return true;
}

// ToolTip: (sa(iiay)ss) = icon name, icon pixmaps, title, description.
bool readTooltipVariant(sd_bus_message* m, std::string& title, std::string& description) {
    const char* contents = nullptr;
    if (sd_bus_message_peek_type(m, nullptr, &contents) < 0 || !contents
        || std::strcmp(contents, "(sa(iiay)ss)") != 0) {
        sd_bus_message_skip(m, "v");
        return false;
    }
    if (sd_bus_message_enter_container(m, 'v', contents) < 0) return false;
    bool ok = false;
    if (sd_bus_message_enter_container(m, 'r', "sa(iiay)ss") >= 0) {
        const char* icon = nullptr;
        const char* t = nullptr;
        const char* d = nullptr;
        ok = sd_bus_message_read(m, "s", &icon) >= 0 && sd_bus_message_skip(m, "a(iiay)") >= 0
             && sd_bus_message_read(m, "ss", &t, &d) >= 0;
        if (ok) {
            title = cut(t);
            description = cut(d);
        }
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    return ok;
}

TrayStatus parseStatus(const std::string& s) {
    if (s == "Passive") return TrayStatus::Passive;
    if (s == "NeedsAttention") return TrayStatus::NeedsAttention;
    return TrayStatus::Active;
}

bool samePixmaps(const std::vector<TrayPixmap>& a, const std::vector<TrayPixmap>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].width != b[i].width || a[i].height != b[i].height || a[i].argb != b[i].argb) return false;
    }
    return true;
}

}  // namespace

// ---------------------------------------------------------------- free helpers

const std::string& TrayItem::shownIconName() const {
    return status == TrayStatus::NeedsAttention && (!attentionIconName.empty() || !attentionPixmaps.empty())
               ? attentionIconName
               : iconName;
}

const std::vector<TrayPixmap>& TrayItem::shownPixmaps() const {
    return status == TrayStatus::NeedsAttention && (!attentionIconName.empty() || !attentionPixmaps.empty())
               ? attentionPixmaps
               : iconPixmaps;
}

const TrayPixmap* nearestTrayPixmap(const std::vector<TrayPixmap>& pixmaps, int size) {
    const TrayPixmap* best = nullptr;
    int bestDiff = 0;
    for (const TrayPixmap& p : pixmaps) {
        const int diff = std::abs(size - p.width) + std::abs(size - p.height);
        if (!best || diff < bestDiff) {
            best = &p;
            bestDiff = diff;
        }
    }
    return best;
}

std::vector<TrayPixmap> keepNearestPixmaps(std::vector<TrayPixmap> pixmaps, const std::vector<int>& sizes) {
    std::vector<bool> keep(pixmaps.size(), false);
    for (int size : sizes) {
        if (const TrayPixmap* p = nearestTrayPixmap(pixmaps, size)) keep[static_cast<size_t>(p - pixmaps.data())] = true;
    }
    std::vector<TrayPixmap> out;
    for (size_t i = 0; i < pixmaps.size(); ++i) {
        if (keep[i]) out.push_back(std::move(pixmaps[i]));
    }
    return out;
}

std::pair<std::string, std::string> parseTrayService(const std::string& text, const std::string& sender) {
    if (!text.empty() && text[0] == '/') return {sender, text};
    const size_t slash = text.find('/');
    if (slash == std::string::npos) return {text, kDefaultItemPath};
    return {text.substr(0, slash), text.substr(slash)};
}

bool trayItemBefore(const TrayItem& a, const TrayItem& b) {
    return strcasecmp(a.id.c_str(), b.id.c_str()) < 0;
}

TraySplit splitTrayItems(const std::vector<const TrayItem*>& items, const std::vector<std::string>& pinnedIds,
                         bool invertPinned, bool filterPassive) {
    TraySplit out;
    for (const TrayItem* item : items) {
        if (filterPassive && item->status == TrayStatus::Passive) continue;
        const bool listed = std::find(pinnedIds.begin(), pinnedIds.end(), item->id) != pinnedIds.end();
        (listed != invertPinned ? out.pinned : out.unpinned).push_back(item);
    }
    return out;
}

std::string trayTooltip(const TrayItem& item, bool showItemId) {
    std::string result = !item.tooltipTitle.empty() ? item.tooltipTitle : !item.title.empty() ? item.title : item.id;
    if (!item.tooltipDescription.empty()) result += " • " + item.tooltipDescription;
    if (showItemId) result += "\n[" + item.id + "]";
    return result;
}

// ---------------------------------------------------------------- Tray

struct Tray::Item {
    Tray* tray = nullptr;
    TrayItem data;
    BusSlot ownerCall;
    BusSlot ownerMatch;
    BusSlot fetchCall;
    bool fetchAgain = false;
};


Tray::Tray(SessionBus& bus, Env env) : bus_(bus), env_(std::move(env)) {
    hostName_ = "org.kde.StatusNotifierHost-" + std::to_string(getpid());
}

Tray::~Tray() {
    items_.clear();
    if (bus_.get()) {
        if (watcher_) sd_bus_release_name(bus_.get(), kWatcherName);
        sd_bus_release_name(bus_.get(), hostName_.c_str());
    }
}

void Tray::start() {
    sd_bus* bus = bus_.get();
    if (!bus) {
        status_ = "no session bus";
        return;
    }
    static const sd_bus_vtable vtable[] = {
        SD_BUS_VTABLE_START(0),
        SD_BUS_METHOD("RegisterStatusNotifierItem", "s", "", &Tray::onRegisterItem, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_METHOD("RegisterStatusNotifierHost", "s", "", &Tray::onRegisterHost, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_PROPERTY("RegisteredStatusNotifierItems", "as", &Tray::propItems, 0, 0),
        SD_BUS_PROPERTY("IsStatusNotifierHostRegistered", "b", &Tray::propHostRegistered, 0, 0),
        SD_BUS_PROPERTY("ProtocolVersion", "i", &Tray::propVersion, 0, SD_BUS_VTABLE_PROPERTY_CONST),
        SD_BUS_SIGNAL("StatusNotifierItemRegistered", "s", 0),
        SD_BUS_SIGNAL("StatusNotifierItemUnregistered", "s", 0),
        SD_BUS_SIGNAL("StatusNotifierHostRegistered", "", 0),
        SD_BUS_SIGNAL("StatusNotifierHostUnregistered", "", 0),
        SD_BUS_VTABLE_END,
    };
    int r = sd_bus_add_object_vtable(bus, object_.out(), kWatcherPath, kWatcherInterface, vtable, this);
    if (r >= 0) {
        const std::string rule = std::string("type='signal',sender='org.freedesktop.DBus',path='/org/freedesktop/DBus',"
                                             "interface='org.freedesktop.DBus',member='NameOwnerChanged',arg0='")
                                 + kWatcherName + "'";
        r = sd_bus_add_match_async(bus, watcherOwnerMatch_.out(), rule.c_str(), &Tray::onWatcherOwner, nullptr, this);
    }
    if (r >= 0) {
        r = sd_bus_add_match_async(bus, itemSignalMatch_.out(),
                                   "type='signal',interface='org.kde.StatusNotifierItem'", &Tray::onItemSignal,
                                   nullptr, this);
    }
    if (r < 0) {
        status_ = std::string("failed: ") + std::strerror(-r);
        std::fprintf(stderr, "codenamemeep: tray: %s\n", std::strerror(-r));
        return;
    }
    sd_bus_request_name(bus, hostName_.c_str(), 0);
    requestName();
}

void Tray::stop() {
    items_.clear();
    dropHost();
    object_.reset();
    watcherOwnerMatch_.reset();
    itemSignalMatch_.reset();
    watcher_ = false;
    retry_.reset();
    status_ = "no session bus";
    changed();
}

void Tray::requestName() {
    retry_.reset();
    if (watcher_ || !bus_.get()) return;
    const int r = sd_bus_request_name(bus_.get(), kWatcherName, 0);
    if (r >= 0) {
        watcher_ = true;
        dropHost();
        status_ = "watcher";
        // Items that were shown through the old watcher stay; they register
        // again with this one on its NameOwnerChanged, which only refreshes them.
        sd_bus_emit_signal(bus_.get(), kWatcherPath, kWatcherInterface, "StatusNotifierHostRegistered", "");
        return;
    }
    if (r == -EEXIST) {
        becomeHost();
        return;
    }
    status_ = std::string("failed: ") + std::strerror(-r);
    std::fprintf(stderr, "codenamemeep: could not take %s: %s\n", kWatcherName, std::strerror(-r));
}

void Tray::becomeHost() {
    sd_bus* bus = bus_.get();
    dropHost();
    host_ = true;
    status_ = "host (another program is the watcher)";
    const auto match = [&](BusSlot& slot, const char* member) {
        const std::string rule = std::string("type='signal',sender='") + kWatcherName + "',path='" + kWatcherPath
                                 + "',interface='" + kWatcherInterface + "',member='" + member + "'";
        sd_bus_add_match_async(bus, slot.out(), rule.c_str(), &Tray::onWatcherItemSignal, nullptr, this);
    };
    match(hostRegisteredMatch_, "StatusNotifierItemRegistered");
    match(hostUnregisteredMatch_, "StatusNotifierItemUnregistered");
    // A reply handler even though the answer is unused: with a slot and no
    // handler, sd-bus calls a null function when the reply arrives.
    static constexpr sd_bus_message_handler_t ignoreReply = [](sd_bus_message*, void*, sd_bus_error*) { return 0; };
    sd_bus_call_method_async(bus, hostRegisterCall_.out(), kWatcherName, kWatcherPath, kWatcherInterface,
                             "RegisterStatusNotifierHost", ignoreReply, nullptr, "s", hostName_.c_str());
    sd_bus_call_method_async(bus, hostItemsCall_.out(), kWatcherName, kWatcherPath, "org.freedesktop.DBus.Properties",
                             "Get", &Tray::onWatcherItems, this, "ss", kWatcherInterface,
                             "RegisteredStatusNotifierItems");
}

void Tray::dropHost() {
    host_ = false;
    hostItemsCall_.reset();
    hostRegisterCall_.reset();
    hostRegisteredMatch_.reset();
    hostUnregisteredMatch_.reset();
}

int Tray::onWatcherOwner(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Tray*>(data);
    const char* name = nullptr;
    const char* before = nullptr;
    const char* after = nullptr;
    if (sd_bus_message_read(m, "sss", &name, &before, &after) < 0 || std::strcmp(name, kWatcherName) != 0) return 0;
    if (self.watcher_) return 0;
    if (*after == '\0') {
        self.retry_ = Clock::now() + kNameGrace;
        self.dropHost();
        self.status_ = "waiting for the watcher name";
    } else {
        self.retry_.reset();
        self.becomeHost();  // a new watcher: register with it and read its items again
    }
    return 0;
}

int Tray::onWatcherItems(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Tray*>(data);
    self.hostItemsCall_.reset();
    if (sd_bus_message_is_method_error(m, nullptr)) return 0;
    if (sd_bus_message_enter_container(m, 'v', "as") < 0) return 0;
    if (sd_bus_message_enter_container(m, 'a', "s") >= 0) {
        const char* text = nullptr;
        while (sd_bus_message_read(m, "s", &text) > 0) {
            const auto [service, path] = parseTrayService(text, {});
            if (!service.empty()) self.add(service, path, service[0] == ':' ? service : std::string());
        }
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    return 0;
}

int Tray::onWatcherItemSignal(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Tray*>(data);
    const char* text = nullptr;
    if (!self.host_ || sd_bus_message_read(m, "s", &text) < 0) return 0;
    const auto [service, path] = parseTrayService(text, {});
    if (service.empty()) return 0;
    if (std::strcmp(sd_bus_message_get_member(m), "StatusNotifierItemRegistered") == 0) {
        self.add(service, path, service[0] == ':' ? service : std::string());
    } else {
        for (auto& item : self.items_) {
            if (item->data.service == service && item->data.path == path) {
                self.remove(*item);
                break;
            }
        }
    }
    return 0;
}

int Tray::onRegisterItem(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Tray*>(data);
    const char* text = nullptr;
    int r = sd_bus_message_read(m, "s", &text);
    if (r < 0) return r;
    const char* sender = sd_bus_message_get_sender(m);
    const auto [service, path] = parseTrayService(text, sender ? sender : "");
    if (service.empty()) return sd_bus_reply_method_errorf(m, "org.freedesktop.DBus.Error.InvalidArgs", "no service");
    // The sender owns the name it registers (well-known or its own unique one).
    self.add(service, path, sender ? sender : service);
    return sd_bus_reply_method_return(m, "");
}

int Tray::onRegisterHost(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Tray*>(data);
    sd_bus_emit_signal(self.bus_.get(), kWatcherPath, kWatcherInterface, "StatusNotifierHostRegistered", "");
    return sd_bus_reply_method_return(m, "");
}

int Tray::propItems(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void* data,
                    sd_bus_error*) {
    auto& self = *static_cast<Tray*>(data);
    int r = sd_bus_message_open_container(reply, 'a', "s");
    for (const auto& item : self.items_) {
        if (r >= 0) r = sd_bus_message_append(reply, "s", item->data.key().c_str());
    }
    return r < 0 ? r : sd_bus_message_close_container(reply);
}

int Tray::propHostRegistered(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*,
                             sd_bus_error*) {
    return sd_bus_message_append(reply, "b", 1);
}

int Tray::propVersion(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*,
                      sd_bus_error*) {
    return sd_bus_message_append(reply, "i", 0);
}

void Tray::add(const std::string& service, const std::string& path, const std::string& owner) {
    for (auto& item : items_) {
        if (item->data.service == service && item->data.path == path) {
            fetch(*item);  // registered again (a new watcher): read it afresh
            return;
        }
    }
    if (items_.size() >= kMaxItems) return;
    auto item = std::make_unique<Item>();
    item->tray = this;
    item->data.service = service;
    item->data.path = path;
    item->data.owner = owner;
    Item& ref = *item;
    items_.push_back(std::move(item));
    if (watcher_) emitWatcherSignal("StatusNotifierItemRegistered", ref.data.key());
    if (ref.data.owner.empty()) {
        sd_bus_call_method_async(bus_.get(), ref.ownerCall.out(), "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "GetNameOwner", &Tray::onItemOwner, &ref, "s",
                                 service.c_str());
        return;
    }
    watchOwner(ref);
    fetch(ref);
}

int Tray::onItemOwner(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& item = *static_cast<Item*>(data);
    Tray& self = *item.tray;
    item.ownerCall.reset();
    const char* owner = nullptr;
    if (sd_bus_message_is_method_error(m, nullptr) || sd_bus_message_read(m, "s", &owner) < 0) {
        self.remove(item);
        return 0;
    }
    item.data.owner = owner;
    self.watchOwner(item);
    self.fetch(item);
    return 0;
}

void Tray::watchOwner(Item& item) {
    const std::string rule = "type='signal',sender='org.freedesktop.DBus',path='/org/freedesktop/DBus',"
                             "interface='org.freedesktop.DBus',member='NameOwnerChanged',arg0='"
                             + item.data.owner + "'";
    sd_bus_add_match_async(bus_.get(), item.ownerMatch.out(), rule.c_str(), &Tray::onItemOwnerChanged, nullptr, this);
}

int Tray::onItemOwnerChanged(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Tray*>(data);
    const char* name = nullptr;
    const char* before = nullptr;
    const char* after = nullptr;
    if (sd_bus_message_read(m, "sss", &name, &before, &after) < 0 || *after != '\0') return 0;
    self.removeOwner(name);
    return 0;
}

void Tray::removeOwner(const std::string& owner) {
    for (size_t i = items_.size(); i-- > 0;) {
        if (items_[i]->data.owner == owner) remove(*items_[i]);
    }
}

void Tray::remove(Item& item) {
    const auto it = std::find_if(items_.begin(), items_.end(), [&](const auto& p) { return p.get() == &item; });
    if (it == items_.end()) return;
    const bool wasReady = item.data.ready;
    const std::string key = item.data.key();
    items_.erase(it);  // drops its matches and pending calls
    if (watcher_) emitWatcherSignal("StatusNotifierItemUnregistered", key);
    if (wasReady) changed();
}

void Tray::fetch(Item& item) {
    if (item.fetchCall) {
        item.fetchAgain = true;
        return;
    }
    item.fetchAgain = false;
    const std::string& destination = item.data.owner.empty() ? item.data.service : item.data.owner;
    const int r = sd_bus_call_method_async(bus_.get(), item.fetchCall.out(), destination.c_str(),
                                           item.data.path.c_str(), "org.freedesktop.DBus.Properties", "GetAll",
                                           &Tray::onItemProperties, &item, "s", kItemInterface);
    if (r < 0) remove(item);
}

int Tray::onItemProperties(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& item = *static_cast<Item*>(data);
    Tray& self = *item.tray;
    // The slot is done with; dropping it here is what the reply ends anyway.
    item.fetchCall.reset();
    if (sd_bus_message_is_method_error(m, nullptr)) {
        if (!item.data.ready) self.remove(item);  // nothing there: a bogus registration
        return 0;
    }
    self.readProperties(item, m);
    const bool again = item.fetchAgain;
    item.data.ready = true;
    self.changed();
    if (again) self.fetch(item);
    return 0;
}

void Tray::readProperties(Item& item, sd_bus_message* m) {
    TrayItem& d = item.data;
    const std::string oldName = d.iconName;
    const std::string oldTheme = d.iconThemePath;
    const std::string oldAttention = d.attentionIconName;
    const TrayStatus oldStatus = d.status;
    std::vector<TrayPixmap> icons;
    std::vector<TrayPixmap> attention;
    bool iconsGiven = false;
    bool attentionGiven = false;
    if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return;
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char* key = nullptr;
        if (sd_bus_message_read(m, "s", &key) < 0) break;
        const std::string_view name(key);
        std::string text;
        if (name == "Id") {
            readStringVariant(m, d.id);
        } else if (name == "Title") {
            readStringVariant(m, d.title);
        } else if (name == "Status") {
            if (readStringVariant(m, text)) d.status = parseStatus(text);
        } else if (name == "IconName") {
            readStringVariant(m, d.iconName);
        } else if (name == "IconThemePath") {
            readStringVariant(m, d.iconThemePath);
        } else if (name == "AttentionIconName") {
            readStringVariant(m, d.attentionIconName);
        } else if (name == "Menu") {
            if (readStringVariant(m, text)) d.menuPath = text == "/" ? std::string() : text;
        } else if (name == "ItemIsMenu") {
            int value = 0;
            if (readVariant(m, 'b', value)) d.itemIsMenu = value != 0;
        } else if (name == "IconPixmap") {
            iconsGiven = readPixmapsVariant(m, icons);
        } else if (name == "AttentionIconPixmap") {
            attentionGiven = readPixmapsVariant(m, attention);
        } else if (name == "ToolTip") {
            readTooltipVariant(m, d.tooltipTitle, d.tooltipDescription);
        } else {
            sd_bus_message_skip(m, "v");
        }
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    bool iconChanged = d.iconName != oldName || d.iconThemePath != oldTheme || d.attentionIconName != oldAttention
                       || d.status != oldStatus;
    if (iconsGiven) {
        icons = keepNearestPixmaps(std::move(icons), env_.pixmapSizes);
        if (!samePixmaps(icons, d.iconPixmaps)) {
            d.iconPixmaps = std::move(icons);
            iconChanged = true;
        }
    }
    if (attentionGiven) {
        attention = keepNearestPixmaps(std::move(attention), env_.pixmapSizes);
        if (!samePixmaps(attention, d.attentionPixmaps)) {
            d.attentionPixmaps = std::move(attention);
            iconChanged = true;
        }
    }
    if (iconChanged || !d.ready) ++d.iconSerial;
}

Tray::Item* Tray::findItem(const std::string& owner, const std::string& path) {
    for (auto& item : items_) {
        if (item->data.owner == owner && item->data.path == path) return item.get();
    }
    return nullptr;
}

int Tray::onItemSignal(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Tray*>(data);
    const char* sender = sd_bus_message_get_sender(m);
    const char* path = sd_bus_message_get_path(m);
    if (!sender || !path) return 0;
    Item* item = self.findItem(sender, path);
    if (!item) return 0;
    if (std::strcmp(sd_bus_message_get_member(m), "NewStatus") == 0) {
        const char* status = nullptr;
        if (sd_bus_message_read(m, "s", &status) >= 0) {
            const TrayStatus s = parseStatus(status ? status : "");
            if (s != item->data.status) {
                item->data.status = s;
                ++item->data.iconSerial;
                if (item->data.ready) self.changed();
            }
        }
        return 0;
    }
    self.fetch(*item);  // NewIcon, NewTitle, NewToolTip, ...: read them all again
    return 0;
}

void Tray::emitWatcherSignal(const char* member, const std::string& text) {
    sd_bus_emit_signal(bus_.get(), kWatcherPath, kWatcherInterface, member, "s", text.c_str());
}

void Tray::changed() {
    if (env_.changed) env_.changed();
}

std::vector<const TrayItem*> Tray::items() const {
    std::vector<const TrayItem*> out;
    for (const auto& item : items_) {
        if (item->data.ready) out.push_back(&item->data);
    }
    std::stable_sort(out.begin(), out.end(), [](const TrayItem* a, const TrayItem* b) { return trayItemBefore(*a, *b); });
    return out;
}

const TrayItem* Tray::find(const std::string& key) const {
    for (const auto& item : items_) {
        if (item->data.ready && item->data.key() == key) return &item->data;
    }
    return nullptr;
}

void Tray::activate(const std::string& key, int x, int y) {
    const TrayItem* item = find(key);
    if (!item) return;
    const std::string& destination = item->owner.empty() ? item->service : item->owner;
    sd_bus_call_method_async(bus_.get(), nullptr, destination.c_str(), item->path.c_str(), kItemInterface, "Activate",
                             nullptr, nullptr, "ii", x, y);
}

void Tray::secondaryActivate(const std::string& key, int x, int y) {
    const TrayItem* item = find(key);
    if (!item) return;
    const std::string& destination = item->owner.empty() ? item->service : item->owner;
    sd_bus_call_method_async(bus_.get(), nullptr, destination.c_str(), item->path.c_str(), kItemInterface,
                             "SecondaryActivate", nullptr, nullptr, "ii", x, y);
}

int Tray::timeoutMs(Clock::time_point now) const {
    if (!retry_) return -1;
    return static_cast<int>(std::max<long long>(
        0, std::chrono::duration_cast<std::chrono::milliseconds>(*retry_ - now).count() + 1));
}

void Tray::tick(Clock::time_point now) {
    if (retry_ && now >= *retry_) requestName();
}

}  // namespace codenamemeep
