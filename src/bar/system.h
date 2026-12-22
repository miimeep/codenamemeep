// System data shown in the bar, ported from the rice's services:
// Battery.qml (sysfs instead of UPower), ResourceUsage.qml (/proc),
// Network.qml (nmcli), BluetoothStatus.qml (sysfs instead of BlueZ D-Bus),
// Audio.qml mute/volume (wpctl instead of the Pipewire QML module) and the
// distroIcon mapping of SystemInfo.qml. Parsers are pure for unit tests.
#pragma once

#include "foundation/sysinfo.h"  // distroIconName (SystemInfo.qml)

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace codenamemeep {

struct BatteryInfo {
    bool available = false;   // UPower displayDevice.isLaptopBattery
    double percentage = 1.0;
    bool charging = false;    // chargeState == Charging
    // For BatteryPopup.qml, as UPower derives them from the same sysfs files.
    int chargeState = 2;        // UPower: 1 charging, 2 discharging, 4 fully charged
    double energyRate = 0;      // W
    double timeToFull = 0;      // s (0: unknown)
    double timeToEmpty = 0;     // s
    double health = 0;          // energy_full / energy_full_design, %
};

BatteryInfo readBatteryInfo(
    const std::filesystem::path& powerSupplyRoot = "/sys/class/power_supply");

struct ResourceUsage {
    double memoryUsedPercentage = 0;
    double swapUsedPercentage = 0;
    double cpuUsage = 0;
    double memoryTotalKb = 1;  // MemTotal (1 when missing, as the QML)
    double swapTotalKb = 1;    // SwapTotal
    double memoryFreeKb = 0;   // MemAvailable (ResourceUsage.memoryFree)
    double swapFreeKb = 0;     // SwapFree
};

// ResourceUsage.qml's histories (one entry per tick; the oldest dropped
// when longer than historyLength) and maxAvailable*String.
struct ResourceHistory {
    std::vector<double> cpu;
    std::vector<double> memory;
    std::vector<double> swap;
    ResourceUsage last;
    void push(const ResourceUsage& usage, int historyLength);
};
// kbToGbString: (kb / 1024^2).toFixed(1) + " GB"
std::string kbToGbString(double kb);
// `lscpu | grep 'CPU max MHz'` in GHz, toFixed(0), from cpufreq's
// cpuinfo_max_freq (the same maximum, without a process).
std::string maxCpuString(const std::filesystem::path& cpuRoot = "/sys/devices/system/cpu");
// Number.prototype.toFixed
std::string jsToFixed(double value, int digits);

class ResourceSampler {
public:
    // One ResourceUsage.qml tick from the texts of /proc/meminfo and /proc/stat.
    ResourceUsage sample(const std::string& meminfo, const std::string& stat);
    ResourceUsage sampleSystem();

private:
    bool havePrevious_ = false;
    double previousTotal_ = 0;
    double previousIdle_ = 0;
    double lastCpu_ = 0;
};

struct NetworkInfo {
    bool ethernet = false;
    bool wifiEnabled = false;
    std::string wifiStatus = "disconnected";  // connected/limited/connecting/disconnected/disabled
    int strength = 0;                         // Network.active.strength
};

// Network.qml updateConnectionType: `nmcli -t -f TYPE,STATE d status && nmcli -t -f CONNECTIVITY g`
void parseConnectionType(const std::string& text, NetworkInfo& info);
// `nmcli -g ACTIVE,SIGNAL,... d w`: signal of the row whose ACTIVE is "yes"
int parseActiveSignal(const std::string& text);
std::string networkMaterialSymbol(const NetworkInfo& info);
NetworkInfo readNetworkInfo();

// Kernel link/address/route change notifications (NETLINK_ROUTE). Replaces a
// resident `nmcli monitor` child (~10 MB RSS) as the trigger for
// readNetworkInfo(). Returns a non-blocking fd, or -1.
int openNetlinkRouteSocket();
// Drains pending messages; returns true if any arrived.
bool drainNetlink(int fd);

struct BluetoothInfo {
    bool available = false;
    bool enabled = false;
    bool connected = false;
};

BluetoothInfo readBluetoothInfo(const std::filesystem::path& bluetoothRoot = "/sys/class/bluetooth",
                                const std::filesystem::path& rfkillRoot = "/sys/class/rfkill");
std::string bluetoothMaterialSymbol(const BluetoothInfo& info);

struct AudioInfo {
    bool sinkMuted = false;
    bool sourceMuted = false;
    double sinkVolume = 0;
    double sourceVolume = 0;
    bool sinkValid = false;  // there is a default sink
};

struct WpctlVolume {
    bool valid = false;
    double volume = 0;
    bool muted = false;
};

WpctlVolume parseWpctlVolume(const std::string& text);
// The default sink's name (`pactl get-default-sink`); empty without pactl.
std::string readDefaultSinkName();
AudioInfo readAudioInfo();
// Audio.qml incrementVolume/decrementVolume step rule; returns the new volume.
double steppedVolume(double current, bool up);

}  // namespace codenamemeep
