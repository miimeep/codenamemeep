// BluetoothStatus.qml over BlueZ on the system bus. Connected only while
// something shows the state (the right sidebar), and freed with it: closing
// the connection also ends a running discovery.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "services/dbus.h"

namespace codenamemeep {

struct BluetoothDevice {
    std::string path;
    std::string name;  // Alias, as Quickshell's `name`
    std::string icon;
    bool paired = false;
    bool connected = false;
    std::optional<double> battery;  // 0..1
};

class Bluez {
public:
    static constexpr size_t kMaxDevices = 128;

    explicit Bluez(std::function<void()> changed) : changed_(std::move(changed)) {}
    Bluez(const Bluez&) = delete;
    Bluez& operator=(const Bluez&) = delete;

    void open();
    // Lets go of the bus and the list, once calls still under way are answered
    // (BlueZ gives up pairing when its caller leaves).
    void close();
    SessionBus& bus() { return bus_; }
    void process();

    bool known() const { return known_; }  // the first answer has come
    bool available() const { return !adapter_.empty(); }
    bool enabled() const { return powered_; }
    bool discovering() const { return discovering_; }
    // firstActiveDevice, activeDeviceCount
    const BluetoothDevice* firstActive() const;
    size_t activeCount() const;
    // friendlyDeviceList: connected, then paired, then the rest, each by name.
    const std::vector<BluetoothDevice>& devices() const { return devices_; }

    // Powers the adapter on or off (the shell's toggles); onSetEnabled hears it.
    void setEnabled(bool enabled);
    std::function<void(bool)> onSetEnabled;
    const std::string& adapter() const { return adapter_; }
    void setDiscovering(bool discovering);
    void connect(const std::string& path) { call(path, "org.bluez.Device1", "Connect"); }
    void disconnect(const std::string& path) { call(path, "org.bluez.Device1", "Disconnect"); }
    void pair(const std::string& path) { call(path, "org.bluez.Device1", "Pair"); }
    void forget(const std::string& path);

private:
    static int onObjects(sd_bus_message* m, void* data, sd_bus_error* error);
    static int onReply(sd_bus_message* m, void* data, sd_bus_error* error);
    static int onSignal(sd_bus_message* m, void* data, sd_bus_error* error);
    void refresh();
    void drop();
    void call(const std::string& path, const char* interface, const char* member);

    std::function<void()> changed_;
    SessionBus bus_;
    BusSlot propertiesMatch_;
    BusSlot objectsMatch_;
    BusSlot pending_;
    bool stale_ = false;  // something changed while a request was out
    bool wantDiscovery_ = false;
    bool closing_ = false;
    int calls_ = 0;
    bool known_ = false;
    std::string adapter_;
    bool powered_ = false;
    bool discovering_ = false;
    std::vector<BluetoothDevice> devices_;
};

// What to set an adapter to when it first appears: the last state the user
// chose in the shell (`saved`), off when they never chose; nullopt when it
// already is.
std::optional<bool> bluetoothRestore(std::optional<bool> saved, bool powered);

// sortFunction and friendlyDeviceList.
void sortBluetoothDevices(std::vector<BluetoothDevice>& devices);

}  // namespace codenamemeep
