// Hyprland data used by the bar: a port of services/HyprlandData.qml,
// services/HyprlandXkb.qml and modules/common/models/WorkspaceModel.qml.
// Parsing and view derivation are pure so they can be unit tested; the socket
// helpers talk to $XDG_RUNTIME_DIR/hypr/$HYPRLAND_INSTANCE_SIGNATURE.
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace codenamemeep {

struct HyprMonitor {
    int id = 0;
    std::string name;
    int activeWorkspace = 1;
    std::string specialWorkspaceName;  // raw, e.g. "special:magic"; empty if none
    bool focused = false;
};

struct HyprWindow {
    std::string address;
    std::string windowClass;
    std::string title;
    int workspace = 0;
    double width = 0;
    double height = 0;
    bool fullscreen = false;  // Toplevel.fullscreen (not merely maximised)
};

struct HyprlandSnapshot {
    std::vector<HyprMonitor> monitors;
    std::vector<int> workspaceIds;            // Hyprland.workspaces
    std::vector<HyprWindow> windows;          // HyprlandData.windowList
    std::optional<HyprWindow> activeWindow;   // ToplevelManager.activeToplevel (activated)
};

bool parseMonitorsJson(const std::string& text, HyprlandSnapshot& out);
bool parseWorkspacesJson(const std::string& text, HyprlandSnapshot& out);
bool parseClientsJson(const std::string& text, HyprlandSnapshot& out);
bool parseActiveWindowJson(const std::string& text, HyprlandSnapshot& out);

// HyprlandData.biggestWindowForWorkspace
const HyprWindow* biggestWindowForWorkspace(const HyprlandSnapshot& snapshot, int workspaceId);

// WorkspaceModel + ActiveWindow, resolved for one monitor.
struct WorkspaceView {
    int shownCount = 10;
    int activeWorkspace = 1;
    int group = 0;
    int activeIndex = 0;         // workspaceIndexInGroup
    int fakeWorkspace = -9999;
    std::vector<int> ids;        // getWorkspaceIdAt(i)
    std::vector<bool> occupied;  // already excludes the fake workspace
    bool specialActive = false;
    std::string specialName;

    // ActiveWindow.qml. When the *Fallback flag is set the text is empty and
    // the renderer shows Translation.tr("Desktop") / "Workspace N".
    std::string appText;
    std::string titleText;
    bool appFallback = true;
    bool titleFallback = true;
};

WorkspaceView computeWorkspaceView(const HyprlandSnapshot& snapshot,
                                   const std::string& monitorName,
                                   int shownCount);

// HyprlandXkb.qml
struct XkbState {
    std::vector<std::string> layoutCodes;
    // The main keyboard's xkb settings as Hyprland reports them.
    std::string layoutList;   // "us,ru"
    std::string variantList;  // ",phonetic"
    std::string optionList;   // "grp:win_space_toggle"
    int activeIndex = 0;      // active_layout_index
    std::string mainKeyboard; // its device name (switchxkblayout)
    std::string currentLayoutName;
    std::string currentLayoutCode;
    std::map<std::string, std::string> cache;
    bool needsLayoutRefresh = false;
};

bool parseDevicesJson(const std::string& text, XkbState& xkb);
// Resolves currentLayoutName to a code using the base.lst text.
void resolveLayoutCode(XkbState& xkb, const std::string& baseLst);
std::string abbreviateLayoutCode(const std::string& fullCode);

// Event stream ("EVENT>>DATA" lines). Splits complete lines out of `buffer`
// and leaves any trailing partial line in it.
std::vector<std::string> takeEventLines(std::string& buffer);
std::string eventName(const std::string& line);
std::string eventData(const std::string& line);

// Socket helpers. All return empty/-1/false when Hyprland is not available.
std::filesystem::path hyprlandSocketDir(const std::filesystem::path& runtimeDir);
int connectHyprlandEvents(const std::filesystem::path& runtimeDir);
std::string hyprlandRequest(const std::filesystem::path& runtimeDir, const std::string& request);
bool hyprlandDispatch(const std::filesystem::path& runtimeDir, const std::string& dispatch);

// The exact dispatch strings used by Workspaces.qml (Lua config syntax).
std::string focusWorkspaceDispatch(int workspaceId);
std::string focusRelativeWorkspaceDispatch(int delta);
// `hyprctl dispatch movecursor X Y` in Lua syntax (SidebarLeft pin workaround).
std::string moveCursorDispatch(int x, int y);
// `j/cursorpos` reply: {"x": .., "y": ..}.
bool parseCursorPosJson(const std::string& text, int& x, int& y);

}  // namespace codenamemeep
