// System data shown in the bar, ported from the rice's services:
// Battery.qml (sysfs instead of UPower), ResourceUsage.qml (/proc),
// Network.qml (nmcli), BluetoothStatus.qml (sysfs instead of BlueZ D-Bus),
// Audio.qml mute/volume (wpctl instead of the Pipewire QML module) and the
// distroIcon mapping of SystemInfo.qml. Parsers are pure for unit tests.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace codenamemeep {

struct BatteryInfo {
    bool available = false;   // UPower displayDevice.isLaptopBattery
    double percentage = 1.0;
    bool charging = false;    // chargeState == Charging
};

BatteryInfo readBatteryInfo(
    const std::filesystem::path& powerSupplyRoot = "/sys/class/power_supply");

struct ResourceUsage {
    double memoryUsedPercentage = 0;
    double swapUsedPercentage = 0;
    double cpuUsage = 0;
};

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
};

struct WpctlVolume {
    bool valid = false;
    double volume = 0;
    bool muted = false;
};

WpctlVolume parseWpctlVolume(const std::string& text);
AudioInfo readAudioInfo();
// Audio.qml incrementVolume/decrementVolume step rule; returns the new volume.
double steppedVolume(double current, bool up);

// SystemInfo.qml: quote-agnostic /etc/os-release ID -> "<distro>-symbolic".
std::string parseOsReleaseId(const std::string& osRelease);
std::string distroIconName(const std::string& osRelease);

}  // namespace codenamemeep
