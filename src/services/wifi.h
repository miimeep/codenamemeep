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

// The child that connects to `ssid`, with `password` if not empty:
// `nmcli dev wifi connect SSID [password PASSWORD]`, stderr into stdout so
// the error can be shown. SSID and password reach nmcli as single arguments
// through the environment (any quotes, spaces, $ or ; in them stay literal)
// and never appear in bash's own command line.
struct WifiConnectCommand {
    std::vector<std::string> argv;
    std::vector<std::string> env;
};
WifiConnectCommand wifiConnectCommand(const std::string& ssid, const std::string& password);

// The message to show for a failed connect: nmcli's last "Error: ..." line
// without that prefix, else its last non-empty line, else the exit code.
std::string wifiConnectError(const std::string& output, int exitCode);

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
    // The last failed connect's message, and the network it was for.
    const std::string& connectError() const { return connectError_; }
    const std::string& connectErrorSsid() const { return connectErrorSsid_; }

    // The sidebar closed: only the name stays.
    void release() { std::vector<WifiNetwork>().swap(networks_); }

    void enable(bool enabled = true);
    void rescan();
    void connect(const std::string& ssid);
    // Connects with this password (saved in the profile NetworkManager makes
    // or updates). The password field stays open until it succeeds.
    void connectWithPassword(const std::string& ssid, const std::string& password);
    void cancelPassword(const std::string& ssid);

    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t index);

    // The refresh command's output, for tests.
    void parse(const std::string& output);

private:
    WifiNetwork* find(const std::string& ssid);
    void startConnect(const std::string& ssid, const std::string& password);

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
    bool withPassword_ = false;  // the running connect has a password
    std::string connectError_;
    std::string connectErrorSsid_;
    bool stale_ = false;
};

}  // namespace codenamemeep
