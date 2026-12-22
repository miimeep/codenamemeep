#include "bar/system.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <vector>

#include "bar/process.h"

#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <sys/socket.h>
#include <unistd.h>

namespace codenamemeep {

namespace fs = std::filesystem;

namespace {

std::string readFile(const fs::path& file) {
    std::ifstream in(file);
    if (!in) return {};
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

std::string readFirstLine(const fs::path& file) {
    std::ifstream in(file);
    std::string value;
    if (in) std::getline(in, value);
    while (!value.empty() && (value.back() == '\r' || value.back() == ' ')) value.pop_back();
    return value;
}

bool parseLong(const std::string& text, long long& out) {
    if (text.empty()) return false;
    size_t i = 0;
    const bool negative = text[0] == '-';
    if (negative) ++i;
    if (i == text.size()) return false;
    long long value = 0;
    for (; i < text.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(text[i]))) return false;
        value = value * 10 + (text[i] - '0');
    }
    out = negative ? -value : value;
    return true;
}

// textMeminfo.match(/KEY: *(\d+)/)?.[1] ?? fallback
double meminfoValue(const std::string& text, const std::string& key, double fallback) {
    const size_t pos = text.find(key + ":");
    if (pos == std::string::npos) return fallback;
    size_t i = pos + key.size() + 1;
    while (i < text.size() && text[i] == ' ') ++i;
    const size_t start = i;
    while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) ++i;
    if (i == start) return fallback;
    return std::stod(text.substr(start, i - start));
}

bool contains(const std::string& text, const char* needle) {
    return text.find(needle) != std::string::npos;
}

}  // namespace

BatteryInfo readBatteryInfo(const fs::path& powerSupplyRoot) {
    BatteryInfo info;
    std::error_code ec;
    if (!fs::is_directory(powerSupplyRoot, ec)) return info;
    std::vector<fs::path> entries;
    for (const auto& entry : fs::directory_iterator(powerSupplyRoot, ec)) entries.push_back(entry.path());
    std::sort(entries.begin(), entries.end());
    for (const auto& path : entries) {
        // isLaptopBattery: a system battery, not a peripheral (scope=Device).
        if (readFirstLine(path / "type") != "Battery") continue;
        if (readFirstLine(path / "scope") == "Device") continue;
        long long capacity = 0;
        if (!parseLong(readFirstLine(path / "capacity"), capacity)) continue;
        info.available = true;
        info.percentage = std::clamp(static_cast<double>(capacity), 0.0, 100.0) / 100.0;
        const std::string status = readFirstLine(path / "status");
        info.charging = status == "Charging";
        info.chargeState = status == "Charging" ? 1 : status == "Full" ? 4 : 2;
        // energy_* in µWh and power_now in µW; batteries that report charge_*
        // (µAh) and current_now (µA) are converted with voltage_now (µV).
        auto value = [&](const char* name) {
            long long v = 0;
            return parseLong(readFirstLine(path / name), v) ? static_cast<double>(v) : -1.0;
        };
        const double voltage = value("voltage_now") > 0 ? value("voltage_now") / 1e6 : -1;
        double now = value("energy_now"), full = value("energy_full"), design = value("energy_full_design");
        double rate = value("power_now");
        if (now < 0 && voltage > 0 && value("charge_now") >= 0) {
            now = value("charge_now") * voltage;
            full = value("charge_full") * voltage;
            design = value("charge_full_design") * voltage;
        }
        if (rate < 0 && voltage > 0 && value("current_now") >= 0) rate = value("current_now") * voltage;
        info.energyRate = rate > 0 ? std::abs(rate) / 1e6 : 0;
        if (full > 0 && design > 0) info.health = full / design * 100;
        if (rate > 0 && now >= 0) {
            if (info.chargeState == 1 && full > now) info.timeToFull = (full - now) / rate * 3600;
            if (info.chargeState == 2) info.timeToEmpty = now / rate * 3600;
        }
        return info;
    }
    return info;
}

ResourceUsage ResourceSampler::sample(const std::string& meminfo, const std::string& stat) {
    ResourceUsage usage;
    const double memoryTotal = meminfoValue(meminfo, "MemTotal", 1);
    const double memoryFree = meminfoValue(meminfo, "MemAvailable", 0);
    const double swapTotal = meminfoValue(meminfo, "SwapTotal", 1);
    const double swapFree = meminfoValue(meminfo, "SwapFree", 0);
    usage.memoryTotalKb = memoryTotal;
    usage.swapTotalKb = swapTotal;
    usage.memoryFreeKb = memoryFree;
    usage.swapFreeKb = swapFree;
    usage.memoryUsedPercentage = memoryTotal > 0 ? (memoryTotal - memoryFree) / memoryTotal : 0;
    usage.swapUsedPercentage = swapTotal > 0 ? (swapTotal - swapFree) / swapTotal : 0;

    usage.cpuUsage = lastCpu_;
    const std::string cpuLine = stat.substr(0, stat.find('\n'));
    if (cpuLine.compare(0, 3, "cpu") == 0) {
        std::istringstream fields(cpuLine);
        std::string label;
        fields >> label;
        std::vector<double> stats;
        double value = 0;
        // /^cpu\s+(\d+) x7/: only the first seven fields count.
        while (stats.size() < 7 && fields >> value) stats.push_back(value);
        if (stats.size() == 7) {
            double total = 0;
            for (double v : stats) total += v;
            const double idle = stats[3];
            if (havePrevious_) {
                const double totalDiff = total - previousTotal_;
                const double idleDiff = idle - previousIdle_;
                usage.cpuUsage = totalDiff > 0 ? (1 - idleDiff / totalDiff) : 0;
            }
            previousTotal_ = total;
            previousIdle_ = idle;
            havePrevious_ = true;
        }
    }
    lastCpu_ = usage.cpuUsage;
    return usage;
}

ResourceUsage ResourceSampler::sampleSystem() {
    return sample(readFile("/proc/meminfo"), readFile("/proc/stat"));
}

void parseConnectionType(const std::string& text, NetworkInfo& info) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) lines.push_back(line);
    while (!lines.empty() && lines.back().find_first_not_of(" \t\r") == std::string::npos) lines.pop_back();
    std::string connectivity;
    if (!lines.empty()) {
        connectivity = lines.back();
        lines.pop_back();
    }
    bool hasEthernet = false;
    std::string wifiStatus = "disconnected";
    for (const auto& entry : lines) {
        if (contains(entry, "ethernet") && contains(entry, "connected")) {
            hasEthernet = true;
        } else if (contains(entry, "wifi:")) {
            if (contains(entry, "disconnected")) wifiStatus = "disconnected";
            else if (contains(entry, "connected")) wifiStatus = connectivity == "limited" ? "limited" : "connected";
            else if (contains(entry, "connecting")) wifiStatus = "connecting";
            else if (contains(entry, "unavailable")) wifiStatus = "disabled";
        }
    }
    info.ethernet = hasEthernet;
    info.wifiStatus = wifiStatus;
}

int parseActiveSignal(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (line.compare(0, 4, "yes:") != 0) continue;
        const size_t end = line.find(':', 4);
        long long value = 0;
        if (parseLong(line.substr(4, end == std::string::npos ? std::string::npos : end - 4), value)) {
            return static_cast<int>(value);
        }
    }
    return 0;
}

std::string networkMaterialSymbol(const NetworkInfo& info) {
    if (info.ethernet) return "lan";
    if (info.wifiEnabled && info.wifiStatus == "connected") {
        const int s = info.strength;
        if (s > 83) return "signal_wifi_4_bar";
        if (s > 67) return "network_wifi";
        if (s > 50) return "network_wifi_3_bar";
        if (s > 33) return "network_wifi_2_bar";
        if (s > 17) return "network_wifi_1_bar";
        return "signal_wifi_0_bar";
    }
    if (info.wifiStatus == "connecting") return "signal_wifi_statusbar_not_connected";
    if (info.wifiStatus == "disconnected") return "wifi_find";
    if (info.wifiStatus == "disabled") return "signal_wifi_off";
    return "signal_wifi_bad";
}

NetworkInfo readNetworkInfo() {
    NetworkInfo info;
    if (!commandExists("nmcli")) return info;
    parseConnectionType(runCapture({"nmcli", "-t", "-f", "TYPE,STATE", "d", "status"})
                            + runCapture({"nmcli", "-t", "-f", "CONNECTIVITY", "g"}),
                        info);
    std::string radio = runCapture({"nmcli", "radio", "wifi"});
    while (!radio.empty() && std::isspace(static_cast<unsigned char>(radio.back()))) radio.pop_back();
    info.wifiEnabled = radio == "enabled";
    // Without a rescan: nmcli would wait for one (up to 10 s) when its list is old.
    info.strength =
        parseActiveSignal(runCapture({"nmcli", "-g", "ACTIVE,SIGNAL", "d", "w", "list", "--rescan", "no"}));
    return info;
}

int openNetlinkRouteSocket() {
    const int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_ROUTE);
    if (fd < 0) return -1;
    sockaddr_nl addr{};
    addr.nl_family = AF_NETLINK;
    addr.nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR | RTMGRP_IPV6_IFADDR | RTMGRP_IPV4_ROUTE;
    if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

bool drainNetlink(int fd) {
    bool any = false;
    char buf[8192];
    while (read(fd, buf, sizeof buf) > 0) any = true;
    return any;
}

BluetoothInfo readBluetoothInfo(const fs::path& bluetoothRoot, const fs::path& rfkillRoot) {
    BluetoothInfo info;
    std::error_code ec;
    if (fs::is_directory(bluetoothRoot, ec)) {
        for (const auto& entry : fs::directory_iterator(bluetoothRoot, ec)) {
            const std::string name = entry.path().filename().string();
            if (name.compare(0, 3, "hci") != 0) continue;
            // hciN is an adapter; hciN:HANDLE is an active connection.
            if (name.find(':') == std::string::npos) info.available = true;
            else info.connected = true;
        }
    }
    if (!info.available) return BluetoothInfo{};

    bool sawRfkill = false;
    bool unblocked = false;
    if (fs::is_directory(rfkillRoot, ec)) {
        for (const auto& entry : fs::directory_iterator(rfkillRoot, ec)) {
            if (readFirstLine(entry.path() / "type") != "bluetooth") continue;
            sawRfkill = true;
            if (readFirstLine(entry.path() / "soft") == "0" && readFirstLine(entry.path() / "hard") == "0") {
                unblocked = true;
            }
        }
    }
    info.enabled = sawRfkill ? unblocked : true;
    if (!info.enabled) info.connected = false;
    return info;
}

std::string bluetoothMaterialSymbol(const BluetoothInfo& info) {
    return info.connected ? "bluetooth_connected" : info.enabled ? "bluetooth" : "bluetooth_disabled";
}

WpctlVolume parseWpctlVolume(const std::string& text) {
    WpctlVolume out;
    const size_t pos = text.find("Volume:");
    if (pos == std::string::npos) return out;
    std::istringstream in(text.substr(pos + 7));
    double volume = 0;
    if (!(in >> volume)) return out;
    out.valid = true;
    out.volume = volume;
    out.muted = contains(text, "[MUTED]");
    return out;
}

AudioInfo readAudioInfo() {
    AudioInfo info;
    if (!commandExists("wpctl")) return info;
    const WpctlVolume sink = parseWpctlVolume(runCapture({"wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"}));
    const WpctlVolume source = parseWpctlVolume(runCapture({"wpctl", "get-volume", "@DEFAULT_AUDIO_SOURCE@"}));
    info.sinkMuted = sink.valid && sink.muted;
    info.sinkVolume = sink.volume;
    info.sinkValid = sink.valid;
    info.sourceMuted = source.valid && source.muted;
    info.sourceVolume = source.volume;
    return info;
}

std::string readDefaultSinkName() {
    if (!commandExists("pactl")) return {};
    std::string name = runCapture({"pactl", "get-default-sink"});
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) name.pop_back();
    return name;
}

double steppedVolume(double current, bool up) {
    const double step = current < 0.1 ? 0.01 : 0.02;
    return up ? std::min(1.0, current + step) : std::max(0.0, current - step);
}

}  // namespace codenamemeep

namespace codenamemeep {

void ResourceHistory::push(const ResourceUsage& usage, int historyLength) {
    last = usage;
    const auto add = [historyLength](std::vector<double>& history, double value) {
        history.push_back(value);
        // `if (length > historyLength) shift()`: one entry per tick.
        if (static_cast<long>(history.size()) > historyLength) history.erase(history.begin());
    };
    add(memory, usage.memoryUsedPercentage);
    add(swap, usage.swapUsedPercentage);
    add(cpu, usage.cpuUsage);
}

std::string jsToFixed(double value, int digits) {
    if (std::isnan(value)) return "NaN";
    if (std::isinf(value)) return value > 0 ? "Infinity" : "-Infinity";
    if (std::abs(value) >= 1e21) {
        char buffer[64];
        std::snprintf(buffer, sizeof buffer, "%.17g", value);
        return buffer;
    }
    const bool negative = value < 0;
    // The exact decimal expansion, then round half up on it.
    char buffer[512];
    std::snprintf(buffer, sizeof buffer, "%.80f", std::abs(value));
    std::string text = buffer;
    const size_t dot = text.find('.');
    std::string whole = text.substr(0, dot);
    std::string fraction = text.substr(dot + 1);
    const bool roundUp = fraction.size() > static_cast<size_t>(digits) && fraction[static_cast<size_t>(digits)] >= '5';
    std::string digitsText = whole + fraction.substr(0, static_cast<size_t>(digits));
    if (roundUp) {
        int i = static_cast<int>(digitsText.size()) - 1;
        while (i >= 0) {
            if (digitsText[static_cast<size_t>(i)] == '9') {
                digitsText[static_cast<size_t>(i)] = '0';
                --i;
            } else {
                ++digitsText[static_cast<size_t>(i)];
                break;
            }
        }
        if (i < 0) digitsText.insert(digitsText.begin(), '1');
    }
    const size_t wholeLength = digitsText.size() - static_cast<size_t>(digits);
    std::string out = digitsText.substr(0, wholeLength);
    if (digits > 0) out += "." + digitsText.substr(wholeLength);
    const bool zero = out.find_first_not_of("0.") == std::string::npos;
    return (negative && !zero) ? "-" + out : out;
}

std::string kbToGbString(double kb) {
    return jsToFixed(kb / (1024.0 * 1024.0), 1) + " GB";
}

std::string maxCpuString(const std::filesystem::path& cpuRoot) {
    std::error_code ec;
    double maxKhz = -1;
    for (const auto& entry : std::filesystem::directory_iterator(cpuRoot, ec)) {
        const std::string name = entry.path().filename().string();
        if (name.size() < 4 || name.compare(0, 3, "cpu") != 0 || !std::isdigit(static_cast<unsigned char>(name[3]))) {
            continue;
        }
        long long khz = 0;
        if (parseLong(readFirstLine(entry.path() / "cpufreq" / "cpuinfo_max_freq"), khz)) {
            maxKhz = std::max(maxKhz, static_cast<double>(khz));
        }
    }
    // parseFloat("") is NaN when lscpu has no "CPU max MHz" line.
    const double ghz = maxKhz < 0 ? std::nan("") : maxKhz / 1000.0 / 1000.0;
    return jsToFixed(ghz, 0) + " GHz";
}

}  // namespace codenamemeep
