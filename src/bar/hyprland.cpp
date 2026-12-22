#include "bar/hyprland.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <sstream>

#include <nlohmann/json.hpp>

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

namespace codenamemeep {

using json = nlohmann::json;

namespace {

json parseOrNull(const std::string& text) {
    return json::parse(text, nullptr, false);
}

int intOr(const json& object, const char* key, int fallback) {
    if (!object.is_object()) return fallback;
    const auto it = object.find(key);
    return it != object.end() && it->is_number() ? it->get<int>() : fallback;
}

std::string stringOr(const json& object, const char* key) {
    if (!object.is_object()) return {};
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

HyprWindow windowFromJson(const json& value) {
    HyprWindow window;
    window.address = stringOr(value, "address");
    window.windowClass = stringOr(value, "class");
    window.title = stringOr(value, "title");
    window.fullscreen = (intOr(value, "fullscreen", 0) & 2) != 0;
    if (const auto ws = value.find("workspace"); ws != value.end()) window.workspace = intOr(*ws, "id", 0);
    if (const auto size = value.find("size"); size != value.end() && size->is_array() && size->size() >= 2
        && (*size)[0].is_number() && (*size)[1].is_number()) {
        window.width = (*size)[0].get<double>();
        window.height = (*size)[1].get<double>();
    }
    return window;
}

std::string trim(const std::string& text) {
    const size_t start = text.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return {};
    const size_t end = text.find_last_not_of(" \t\r\n");
    return text.substr(start, end - start + 1);
}

int connectUnix(const std::filesystem::path& path, bool nonBlocking) {
    const std::string value = path.string();
    sockaddr_un addr{};
    if (value.empty() || value.size() >= sizeof addr.sun_path) return -1;
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, value.c_str(), value.size() + 1);
    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
        close(fd);
        return -1;
    }
    if (nonBlocking) {
        const int flags = fcntl(fd, F_GETFL);
        if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    } else {
        // Never let a stuck compositor freeze the daemon's loop.
        timeval timeout{0, 500000};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
    }
    return fd;
}

}  // namespace

bool parseMonitorsJson(const std::string& text, HyprlandSnapshot& out) {
    const json value = parseOrNull(text);
    if (!value.is_array()) return false;
    out.monitors.clear();
    for (const auto& item : value) {
        HyprMonitor monitor;
        monitor.id = intOr(item, "id", 0);
        monitor.name = stringOr(item, "name");
        if (const auto ws = item.find("activeWorkspace"); ws != item.end()) {
            monitor.activeWorkspace = intOr(*ws, "id", 1);
        }
        if (const auto sp = item.find("specialWorkspace"); sp != item.end()) {
            monitor.specialWorkspaceName = stringOr(*sp, "name");
        }
        if (const auto focused = item.find("focused"); focused != item.end() && focused->is_boolean()) {
            monitor.focused = focused->get<bool>();
        }
        out.monitors.push_back(std::move(monitor));
    }
    return true;
}

bool parseWorkspacesJson(const std::string& text, HyprlandSnapshot& out) {
    const json value = parseOrNull(text);
    if (!value.is_array()) return false;
    out.workspaceIds.clear();
    for (const auto& item : value) {
        if (item.is_object() && item.contains("id") && item["id"].is_number()) {
            out.workspaceIds.push_back(item["id"].get<int>());
        }
    }
    return true;
}

bool parseClientsJson(const std::string& text, HyprlandSnapshot& out) {
    const json value = parseOrNull(text);
    if (!value.is_array()) return false;
    out.windows.clear();
    for (const auto& item : value) {
        if (item.is_object()) out.windows.push_back(windowFromJson(item));
    }
    return true;
}

bool parseActiveWindowJson(const std::string& text, HyprlandSnapshot& out) {
    const json value = parseOrNull(text);
    if (!value.is_object()) return false;
    // Hyprland answers `{}` when no window is focused.
    if (stringOr(value, "address").empty()) out.activeWindow.reset();
    else out.activeWindow = windowFromJson(value);
    return true;
}

const HyprWindow* biggestWindowForWorkspace(const HyprlandSnapshot& snapshot, int workspaceId) {
    const HyprWindow* best = nullptr;
    double bestArea = 0;
    for (const auto& window : snapshot.windows) {
        if (window.workspace != workspaceId) continue;
        const double area = window.width * window.height;
        // reduce() starts from null; a strictly bigger area replaces it.
        if (best == nullptr ? area > 0 : area > bestArea) {
            best = &window;
            bestArea = area;
        }
    }
    return best;
}

WorkspaceView computeWorkspaceView(const HyprlandSnapshot& snapshot,
                                   const std::string& monitorName,
                                   int shownCount) {
    WorkspaceView view;
    view.shownCount = std::max(1, shownCount);

    const HyprMonitor* monitor = nullptr;
    const HyprMonitor* focusedMonitor = nullptr;
    for (const auto& candidate : snapshot.monitors) {
        if (candidate.name == monitorName) monitor = &candidate;
        if (candidate.focused) focusedMonitor = &candidate;
    }
    view.activeWorkspace = monitor ? monitor->activeWorkspace : 1;
    view.group = (view.activeWorkspace - 1) >= 0
        ? (view.activeWorkspace - 1) / view.shownCount
        : -(((-(view.activeWorkspace - 1)) + view.shownCount - 1) / view.shownCount);
    const int rawIndex = (view.activeWorkspace - 1) % view.shownCount;
    view.activeIndex = rawIndex;  // JS % keeps the sign; negative ids hide the indicator

    const bool currentWorkspaceNotFake = snapshot.activeWindow.has_value();
    view.fakeWorkspace = currentWorkspaceNotFake ? -9999 : view.activeWorkspace;

    for (int i = 0; i < view.shownCount; ++i) {
        const int id = view.group * view.shownCount + i + 1;
        view.ids.push_back(id);
        const bool exists = std::find(snapshot.workspaceIds.begin(), snapshot.workspaceIds.end(), id)
                          != snapshot.workspaceIds.end();
        view.occupied.push_back(exists && id != view.fakeWorkspace);
    }

    if (monitor) {
        std::string name = monitor->specialWorkspaceName;
        if (name.compare(0, 8, "special:") == 0) name.erase(0, 8);
        view.specialName = name;
        view.specialActive = !name.empty();
    }

    const HyprWindow* biggest = biggestWindowForWorkspace(snapshot, view.activeWorkspace);
    const bool focusingThisMonitor = focusedMonitor && monitor && focusedMonitor->name == monitor->name;
    if (focusingThisMonitor && snapshot.activeWindow && biggest) {
        view.appText = snapshot.activeWindow->windowClass;
        view.titleText = snapshot.activeWindow->title;
        view.appFallback = view.titleFallback = false;
    } else if (biggest) {
        view.appText = biggest->windowClass;
        view.titleText = biggest->title;
        view.appFallback = view.titleFallback = false;
    }
    return view;
}

bool parseDevicesJson(const std::string& text, XkbState& xkb) {
    const json value = parseOrNull(text);
    if (!value.is_object() || !value.contains("keyboards") || !value["keyboards"].is_array()) return false;
    for (const auto& keyboard : value["keyboards"]) {
        if (!keyboard.is_object() || !keyboard.value("main", false)) continue;
        xkb.layoutCodes.clear();
        xkb.layoutList = stringOr(keyboard, "layout");
        xkb.mainKeyboard = stringOr(keyboard, "name");
        xkb.variantList = stringOr(keyboard, "variant");
        xkb.optionList = stringOr(keyboard, "options");
        xkb.activeIndex = keyboard.contains("active_layout_index") && keyboard["active_layout_index"].is_number_integer()
                              ? keyboard["active_layout_index"].get<int>()
                              : 0;
        std::stringstream layouts(stringOr(keyboard, "layout"));
        std::string code;
        while (std::getline(layouts, code, ',')) xkb.layoutCodes.push_back(code);
        if (xkb.layoutCodes.empty()) xkb.layoutCodes.push_back("");
        xkb.currentLayoutName = stringOr(keyboard, "active_keymap");
        return true;
    }
    return false;
}

void resolveLayoutCode(XkbState& xkb, const std::string& baseLst) {
    if (const auto it = xkb.cache.find(xkb.currentLayoutName); it != xkb.cache.end()) {
        xkb.currentLayoutCode = it->second;
        return;
    }
    std::istringstream lines(baseLst);
    std::string line;
    while (std::getline(lines, line)) {
        const std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '!') continue;

        // /^\s*(\S+)\s+(.+)$/  -> layout line: code, description
        const size_t firstEnd = trimmed.find_first_of(" \t");
        if (firstEnd == std::string::npos) continue;
        const std::string first = trimmed.substr(0, firstEnd);
        const size_t secondStart = trimmed.find_first_not_of(" \t", firstEnd);
        if (secondStart == std::string::npos) continue;
        const std::string rest = trimmed.substr(secondStart);
        if (rest == xkb.currentLayoutName) {
            xkb.cache[rest] = first;
            xkb.currentLayoutCode = first;
            return;
        }

        // /^\s*(\S+)\s+(\S+)\s+(.+)$/ -> variant line: variant, "layout:", description
        const size_t secondEnd = rest.find_first_of(" \t");
        if (secondEnd == std::string::npos) continue;
        const std::string second = rest.substr(0, secondEnd);
        const size_t thirdStart = rest.find_first_not_of(" \t", secondEnd);
        if (thirdStart == std::string::npos) continue;
        const std::string description = rest.substr(thirdStart);
        if (description == xkb.currentLayoutName) {
            const std::string complex = second + first;
            xkb.cache[description] = complex;
            xkb.currentLayoutCode = complex;
            return;
        }
    }
}

std::string abbreviateLayoutCode(const std::string& fullCode) {
    std::string out;
    std::stringstream parts(fullCode);
    std::string layout;
    bool first = true;
    while (std::getline(parts, layout, ':')) {
        if (!first) out += '\n';
        first = false;
        const std::string base = layout.substr(0, layout.find('-'));
        out += base.substr(0, 4);
    }
    // "a:".split(':') yields a trailing empty element in JS.
    if (!fullCode.empty() && fullCode.back() == ':') out += '\n';
    return out;
}

std::vector<std::string> takeEventLines(std::string& buffer) {
    std::vector<std::string> lines;
    size_t start = 0;
    for (size_t newline = buffer.find('\n'); newline != std::string::npos;
         newline = buffer.find('\n', start)) {
        if (newline > start) lines.push_back(buffer.substr(start, newline - start));
        start = newline + 1;
    }
    buffer.erase(0, start);
    return lines;
}

std::string eventName(const std::string& line) {
    const size_t separator = line.find(">>");
    return separator == std::string::npos ? line : line.substr(0, separator);
}

std::string eventData(const std::string& line) {
    const size_t separator = line.find(">>");
    return separator == std::string::npos ? std::string{} : line.substr(separator + 2);
}

std::filesystem::path hyprlandSocketDir(const std::filesystem::path& runtimeDir) {
    const char* signature = std::getenv("HYPRLAND_INSTANCE_SIGNATURE");
    if (signature == nullptr || *signature == '\0' || runtimeDir.empty()) return {};
    return runtimeDir / "hypr" / signature;
}

int connectHyprlandEvents(const std::filesystem::path& runtimeDir) {
    const auto dir = hyprlandSocketDir(runtimeDir);
    return dir.empty() ? -1 : connectUnix(dir / ".socket2.sock", true);
}

std::string hyprlandRequest(const std::filesystem::path& runtimeDir, const std::string& request) {
    const auto dir = hyprlandSocketDir(runtimeDir);
    if (dir.empty()) return {};
    const int fd = connectUnix(dir / ".socket.sock", false);
    if (fd < 0) return {};
    std::string reply;
    if (write(fd, request.data(), request.size()) == static_cast<ssize_t>(request.size())) {
        char buf[16384];
        ssize_t n;
        while ((n = read(fd, buf, sizeof buf)) > 0) reply.append(buf, static_cast<size_t>(n));
    }
    close(fd);
    return reply;
}

bool hyprlandDispatch(const std::filesystem::path& runtimeDir, const std::string& dispatch) {
    return trim(hyprlandRequest(runtimeDir, "dispatch " + dispatch)) == "ok";
}

std::string focusWorkspaceDispatch(int workspaceId) {
    return "hl.dsp.focus({workspace = " + std::to_string(workspaceId) + "})";
}

std::string focusRelativeWorkspaceDispatch(int delta) {
    return std::string("hl.dsp.focus({workspace = \"") + (delta > 0 ? "r+1" : "r-1") + "\"})";
}

std::string moveCursorDispatch(int x, int y) {
    return "hl.dsp.cursor.move({x = " + std::to_string(x) + ", y = " + std::to_string(y) + "})";
}

bool parseCursorPosJson(const std::string& text, int& x, int& y) {
    const json value = json::parse(text, nullptr, false);
    if (!value.is_object() || !value.contains("x") || !value.contains("y")) return false;
    if (!value["x"].is_number() || !value["y"].is_number()) return false;
    x = value["x"].get<int>();
    y = value["y"].get<int>();
    return true;
}

}  // namespace codenamemeep
