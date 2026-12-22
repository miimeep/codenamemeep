#include "services/bluez.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#include <strings.h>

namespace codenamemeep {

namespace {

constexpr const char* kService = "org.bluez";
constexpr const char* kProperties = "org.freedesktop.DBus.Properties";
constexpr size_t kMaxName = 256;

// 10-20-30-40-50-60: BlueZ's alias for a device that gave no name.
bool isMac(const std::string& name) {
    if (name.size() != 17) return false;
    for (size_t i = 0; i < name.size(); ++i) {
        if (i % 3 == 2 ? name[i] != '-' : !std::isxdigit(static_cast<unsigned char>(name[i]))) return false;
    }
    return true;
}

struct Object {
    BluetoothDevice device;
    bool isDevice = false;
    bool isAdapter = false;
    bool powered = false;
    bool discovering = false;
};

// a{sv} of one interface.
int readProperties(sd_bus_message* m, const std::string& interface, Object& out) {
    int r = sd_bus_message_enter_container(m, 'a', "{sv}");
    if (r < 0) return r;
    while ((r = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
        const char* key = nullptr;
        if ((r = sd_bus_message_read_basic(m, 's', &key)) < 0) return r;
        const std::string name = key;
        char type = 0;
        const char* contents = nullptr;
        if ((r = sd_bus_message_peek_type(m, &type, &contents)) < 0) return r;
        const std::string signature = contents ? contents : "";
        if (signature == "b") {
            int value = 0;
            if ((r = sd_bus_message_read(m, "v", "b", &value)) < 0) return r;
            if (name == "Powered") out.powered = value != 0;
            else if (name == "Discovering") out.discovering = value != 0;
            else if (name == "Paired") out.device.paired = value != 0;
            else if (name == "Connected") out.device.connected = value != 0;
        } else if (signature == "s") {
            const char* value = nullptr;
            if ((r = sd_bus_message_read(m, "v", "s", &value)) < 0) return r;
            const std::string text(value, strnlen(value, kMaxName));
            if (name == "Alias" && interface == "org.bluez.Device1") out.device.name = text;
            else if (name == "Icon") out.device.icon = text;
        } else if (signature == "y" && name == "Percentage") {
            uint8_t value = 0;
            if ((r = sd_bus_message_read(m, "v", "y", &value)) < 0) return r;
            out.device.battery = value / 100.0;
        } else if ((r = sd_bus_message_skip(m, "v")) < 0) {
            return r;
        }
        if ((r = sd_bus_message_exit_container(m)) < 0) return r;
    }
    return r < 0 ? r : sd_bus_message_exit_container(m);
}

}  // namespace

void sortBluetoothDevices(std::vector<BluetoothDevice>& devices) {
    const auto rank = [](const BluetoothDevice& d) { return d.connected ? 0 : d.paired ? 1 : 2; };
    std::stable_sort(devices.begin(), devices.end(), [&](const BluetoothDevice& a, const BluetoothDevice& b) {
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        if (isMac(a.name) != isMac(b.name)) return isMac(b.name);
        return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
    });
}

int Bluez::onReply(sd_bus_message* m, void* data, sd_bus_error*) {
    if (const sd_bus_error* e = sd_bus_message_get_error(m)) {
        std::fprintf(stderr, "codenamemeep: bluetooth: %s\n", e->message ? e->message : e->name);
    }
    --static_cast<Bluez*>(data)->calls_;
    return 0;
}

void Bluez::close() {
    wantDiscovery_ = false;
    closing_ = true;
    if (calls_ == 0) drop();
}

void Bluez::drop() {
    propertiesMatch_.reset();
    objectsMatch_.reset();
    pending_.reset();
    bus_.close();
    calls_ = 0;
    closing_ = known_ = false;
    adapter_.clear();
    std::vector<BluetoothDevice>().swap(devices_);
    powered_ = discovering_ = false;
}

void Bluez::open() {
    closing_ = false;
    if (bus_.get() || !bus_.open(SessionBus::systemAddress())) return;
    sd_bus_match_signal_async(bus_.get(), propertiesMatch_.out(), kService, nullptr, kProperties, "PropertiesChanged",
                              onSignal, nullptr, this);
    sd_bus_match_signal_async(bus_.get(), objectsMatch_.out(), kService, "/", "org.freedesktop.DBus.ObjectManager", nullptr,
                              onSignal, nullptr, this);
    refresh();
}

void Bluez::process() {
    if (!bus_.get()) return;
    const bool alive = bus_.process();
    if (alive && !(closing_ && calls_ <= 0)) return;
    drop();
    changed_();
}

void Bluez::refresh() {
    if (!bus_.get()) return;
    if (pending_) {
        stale_ = true;
        return;
    }
    stale_ = false;
    sd_bus_message* m = nullptr;
    if (sd_bus_message_new_method_call(bus_.get(), &m, kService, "/", "org.freedesktop.DBus.ObjectManager",
                                       "GetManagedObjects") < 0) {
        return;
    }
    sd_bus_message_set_auto_start(m, 0);  // looking does not start bluetoothd
    sd_bus_call_async(bus_.get(), pending_.out(), m, onObjects, this, 0);
    sd_bus_message_unref(m);
}

int Bluez::onObjects(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Bluez*>(data);
    self.pending_.reset();
    std::string adapter;
    bool powered = false;
    bool discovering = false;
    std::vector<BluetoothDevice> devices;
    if (!sd_bus_message_is_method_error(m, nullptr) && sd_bus_message_enter_container(m, 'a', "{oa{sa{sv}}}") >= 0) {
        while (sd_bus_message_enter_container(m, 'e', "oa{sa{sv}}") > 0) {
            const char* path = nullptr;
            Object object;
            bool ok = sd_bus_message_read_basic(m, 'o', &path) >= 0 && sd_bus_message_enter_container(m, 'a', "{sa{sv}}") >= 0;
            while (ok && sd_bus_message_enter_container(m, 'e', "sa{sv}") > 0) {
                const char* interface = nullptr;
                ok = sd_bus_message_read_basic(m, 's', &interface) >= 0;
                if (!ok) break;
                const std::string name = interface;
                object.isAdapter |= name == "org.bluez.Adapter1";
                object.isDevice |= name == "org.bluez.Device1";
                if (name.rfind("org.bluez.", 0) == 0) ok = readProperties(m, name, object) >= 0;
                else ok = sd_bus_message_skip(m, "a{sv}") >= 0;
                ok = ok && sd_bus_message_exit_container(m) >= 0;
            }
            if (!ok) break;
            object.device.path = path;
            if (object.isAdapter && adapter.empty()) {
                adapter = path;
                powered = object.powered;
                discovering = object.discovering;
            }
            if (object.isDevice && devices.size() < kMaxDevices) devices.push_back(std::move(object.device));
            if (sd_bus_message_exit_container(m) < 0 || sd_bus_message_exit_container(m) < 0) break;
        }
    }
    sortBluetoothDevices(devices);
    self.adapter_ = std::move(adapter);
    self.powered_ = powered;
    self.discovering_ = discovering;
    self.devices_ = std::move(devices);
    self.known_ = true;
    if (self.wantDiscovery_ && powered && !discovering) {  // asked for before the adapter was up
        self.wantDiscovery_ = false;
        self.call(self.adapter_, "org.bluez.Adapter1", "StartDiscovery");
    }
    if (self.stale_) self.refresh();
    self.changed_();
    return 0;
}

int Bluez::onSignal(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Bluez*>(data);
    if (sd_bus_message_is_signal(m, kProperties, "PropertiesChanged") > 0) {
        // A scan sends signal strengths all the time; only what is shown counts.
        const char* interface = nullptr;
        if (sd_bus_message_read_basic(m, 's', &interface) < 0 || std::strncmp(interface, "org.bluez.", 10) != 0) return 0;
        bool shown = false;
        if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return 0;
        while (!shown && sd_bus_message_enter_container(m, 'e', "sv") > 0) {
            const char* key = nullptr;
            if (sd_bus_message_read_basic(m, 's', &key) < 0) return 0;
            static const std::vector<std::string> kShown = {"Powered", "Discovering", "Paired", "Connected",
                                                            "Alias",   "Icon",        "Percentage"};
            shown = std::find(kShown.begin(), kShown.end(), key) != kShown.end();
            if (sd_bus_message_skip(m, "v") < 0 || sd_bus_message_exit_container(m) < 0) return 0;
        }
        if (!shown) return 0;
    }
    self.refresh();
    return 0;
}

const BluetoothDevice* Bluez::firstActive() const {
    return !devices_.empty() && devices_.front().connected ? &devices_.front() : nullptr;
}

size_t Bluez::activeCount() const {
    return static_cast<size_t>(std::count_if(devices_.begin(), devices_.end(), [](const auto& d) { return d.connected; }));
}

void Bluez::call(const std::string& path, const char* interface, const char* member) {
    if (!bus_.get() || path.empty()) return;
    ++calls_;
    sd_bus_call_method_async(bus_.get(), nullptr, kService, path.c_str(), interface, member, onReply, this, "");
}

std::optional<bool> bluetoothRestore(std::optional<bool> saved, bool powered) {
    const bool want = saved.value_or(false);
    if (want == powered) return std::nullopt;
    return want;
}

void Bluez::setEnabled(bool enabled) {
    if (!bus_.get() || adapter_.empty()) return;
    if (onSetEnabled) onSetEnabled(enabled);
    ++calls_;
    sd_bus_call_method_async(bus_.get(), nullptr, kService, adapter_.c_str(), kProperties, "Set", onReply, this, "ssv",
                             "org.bluez.Adapter1", "Powered", "b", static_cast<int>(enabled));
}

void Bluez::setDiscovering(bool discovering) {
    wantDiscovery_ = discovering && (!known_ || !powered_);
    if (wantDiscovery_ || discovering == discovering_) return;
    call(adapter_, "org.bluez.Adapter1", discovering ? "StartDiscovery" : "StopDiscovery");
}

void Bluez::forget(const std::string& path) {
    if (!bus_.get() || adapter_.empty()) return;
    ++calls_;
    sd_bus_call_method_async(bus_.get(), nullptr, kService, adapter_.c_str(), "org.bluez.Adapter1", "RemoveDevice", onReply,
                             this, "o", path.c_str());
}

}  // namespace codenamemeep
