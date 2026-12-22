// The parts of Network.qml only the right sidebar shows: the connection's
// name, the access points and connecting to them, through nmcli children
// watched by the poll loop. The bar's own state comes from bar/system.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include <poll.h>

#include "bar/process.h"

namespace codenamemeep {

struct WifiNetwork {
    std::string ssid;
    std::string bssid;
    std::string security;
    int strength = 0;
    int frequency = 0;
    bool active = false;
    bool askingPassword = false;

    bool isSecure() const { return !security.empty(); }  // WifiAccessPoint.qml
};

// getNetworks: `nmcli -g ACTIVE,SIGNAL,FREQ,SSID,BSSID,SECURITY d w`, one entry
// per SSID (the active or the strongest), the active one first, then by signal.
std::vector<WifiNetwork> parseWifiNetworks(const std::string& output);

class Wifi {
public:
    static constexpr size_t kMaxNetworks = 128;

    explicit Wifi(std::function<void()> changed) : changed_(std::move(changed)) {}

    // Reads everything again (Network.update()).
    void refresh();
    const std::string& networkName() const { return networkName_; }
    bool enabled() const { return enabled_; }
    bool scanning() const { return rescan_.running(); }
    const std::vector<WifiNetwork>& networks() const { return networks_; }
    // Why the list is empty: nmcli missing or NetworkManager not running.
    const std::string& error() const { return error_; }
    const std::string& connectTarget() const { return target_; }

    // The sidebar closed: only the name stays.
    void release() { std::vector<WifiNetwork>().swap(networks_); }

    void enable(bool enabled = true);
    void rescan();
    void connect(const std::string& ssid);
    void changePassword(const std::string& ssid, const std::string& password);
    void cancelPassword(const std::string& ssid);

    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t index);

    // The refresh command's output, for tests.
    void parse(const std::string& output);

private:
    WifiNetwork* find(const std::string& ssid);

    std::function<void()> changed_;
    std::string networkName_;
    bool enabled_ = false;
    std::string error_;
    std::vector<WifiNetwork> networks_;
    std::string target_;  // wifiConnectTarget
    ChildProcess read_;
    ChildProcess radio_;
    ChildProcess rescan_;
    ChildProcess connect_;
    ChildProcess password_;
    bool stale_ = false;
};

}  // namespace codenamemeep
