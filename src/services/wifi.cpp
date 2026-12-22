#include "services/wifi.h"

#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace codenamemeep {

namespace {

constexpr const char* kSeparator = "\x1e";

// `nmcli -g` fields: ':' separated, with "\:" and "\\" escaped.
std::vector<std::string> fields(const std::string& line) {
    std::vector<std::string> out(1);
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '\\' && i + 1 < line.size()) out.back() += line[++i];
        else if (line[i] == ':') out.emplace_back();
        else out.back() += line[i];
    }
    return out;
}

}  // namespace

std::vector<WifiNetwork> parseWifiNetworks(const std::string& output) {
    std::vector<WifiNetwork> networks;
    std::istringstream in(output);
    std::string line;
    while (std::getline(in, line)) {
        const auto f = fields(line);
        if (f.size() < 4 || f[3].empty()) continue;
        WifiNetwork n;
        n.active = f[0] == "yes";
        n.strength = std::atoi(f[1].c_str());
        n.frequency = std::atoi(f[2].c_str());
        n.ssid = f[3];
        if (f.size() > 4) n.bssid = f[4];
        if (f.size() > 5) n.security = f[5];
        const auto same = std::find_if(networks.begin(), networks.end(), [&](const WifiNetwork& o) { return o.ssid == n.ssid; });
        if (same == networks.end()) {
            if (networks.size() < Wifi::kMaxNetworks) networks.push_back(std::move(n));
        } else if ((n.active && !same->active) || (n.active == same->active && !n.active && n.strength > same->strength)) {
            *same = std::move(n);
        }
    }
    std::stable_sort(networks.begin(), networks.end(), [](const WifiNetwork& a, const WifiNetwork& b) {
        return a.active != b.active ? a.active : a.strength > b.strength;
    });
    return networks;
}

WifiNetwork* Wifi::find(const std::string& ssid) {
    const auto it = std::find_if(networks_.begin(), networks_.end(), [&](const WifiNetwork& n) { return n.ssid == ssid; });
    return it == networks_.end() ? nullptr : &*it;
}

void Wifi::refresh() {
    if (read_.running()) {
        stale_ = true;
        return;
    }
    stale_ = false;
    // --rescan no: nmcli would otherwise wait for a scan when its list is old.
    read_.start({"sh", "-c",
                 "nmcli -t -f NAME c show --active | head -1; printf '\\036'; nmcli radio wifi; printf '\\036'; "
                 "nmcli -g ACTIVE,SIGNAL,FREQ,SSID,BSSID,SECURITY d w list --rescan no"},
                true, {"LANG=C.UTF-8", "LC_ALL=C.UTF-8"});
}

void Wifi::parse(const std::string& output) {
    const size_t first = output.find(kSeparator);
    const size_t second = first == std::string::npos ? first : output.find(kSeparator, first + 1);
    if (second == std::string::npos) return;
    const auto trimmed = [](std::string text) {
        while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
        return text;
    };
    if (const std::string name = trimmed(output.substr(0, first)); !name.empty()) networkName_ = name;
    enabled_ = trimmed(output.substr(first + 1, second - first - 1)) == "enabled";
    std::vector<WifiNetwork> networks = parseWifiNetworks(output.substr(second + 1));
    for (WifiNetwork& n : networks) {
        if (const WifiNetwork* old = find(n.ssid)) n.askingPassword = old->askingPassword;
    }
    networks_ = std::move(networks);
}

void Wifi::enable(bool enabled) {
    radio_.terminate();
    if (radio_.running()) spawnDetached({"nmcli", "radio", "wifi", enabled ? "on" : "off"});
    else radio_.start({"nmcli", "radio", "wifi", enabled ? "on" : "off"});
}

void Wifi::rescan() {
    if (!rescan_.running()) rescan_.start({"nmcli", "dev", "wifi", "list", "--rescan", "yes"});
}

void Wifi::connect(const std::string& ssid) {
    if (connect_.running()) return;
    if (WifiNetwork* n = find(ssid)) n->askingPassword = false;
    target_ = ssid;
    // Not `nmcli connection up`: this also makes a connection profile.
    connect_.start({"nmcli", "dev", "wifi", "connect", ssid}, false, {"LANG=C", "LC_ALL=C"});
    changed_();
}

void Wifi::changePassword(const std::string& ssid, const std::string& password) {
    if (password_.running() || connect_.running()) return;
    if (WifiNetwork* n = find(ssid)) n->askingPassword = false;
    target_ = ssid;
    // Through the environment, so that no process list shows it.
    password_.start({"bash", "-c", "nmcli connection modify \"$SSID\" wifi-sec.psk \"$PASSWORD\""}, false,
                    {"SSID=" + ssid, "PASSWORD=" + password});
    changed_();
}

void Wifi::cancelPassword(const std::string& ssid) {
    if (WifiNetwork* n = find(ssid)) n->askingPassword = false;
    changed_();
}

void Wifi::appendPollFds(std::vector<pollfd>& fds) const {
    for (const ChildProcess* p : {&read_, &radio_, &rescan_, &connect_, &password_}) p->appendPollFds(fds);
}

void Wifi::dispatch(const std::vector<pollfd>& fds, size_t index) {
    ChildProcess* const all[] = {&read_, &radio_, &rescan_, &connect_, &password_};
    bool done[5] = {};
    for (size_t i = 0; i < 5; ++i) done[i] = all[i]->dispatch(fds, index);
    if (done[0]) {
        const std::string output = read_.takeOutput();
        // The script runs three nmcli calls; when the last one fails there is
        // nothing to list: no nmcli (127) or no NetworkManager (8).
        const int code = read_.exitCode();
        error_ = code == 127 ? "nmcli is not installed (NetworkManager)"
               : code != 0   ? "NetworkManager is not running"
                             : "";
        parse(output);  // without NetworkManager the list part is empty
    }
    if (done[3]) {
        if (WifiNetwork* n = find(target_)) n->askingPassword = connect_.exitCode() != 0;
        target_.clear();
    }
    if (done[4]) {
        const std::string ssid = target_;
        connect(ssid);  // re-attempt with the new password
    }
    if (done[1] || done[2] || done[3] || (done[0] && stale_)) refresh();
    if (done[0] || done[1] || done[2] || done[3]) changed_();
}

}  // namespace codenamemeep
