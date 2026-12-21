// com.canonical.dbusmenu for an open tray menu (Quickshell's QsMenuOpener on a
// StatusNotifierItem's Menu). Exists only while the menu is open: opening
// sends AboutToShow(0), GetLayout(0, -1) and, once the layout is in,
// Event(0, "opened"); LayoutUpdated refetches, ItemsPropertiesUpdated patches.
// Everything is async on the daemon's bus connection, in the poll() loop.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "services/dbus.h"

namespace codenamemeep {

enum class MenuToggle { None, CheckBox, RadioButton };

struct DbusMenuEntry {
    int32_t id = 0;
    std::string text;  // the label with its mnemonic underscores taken out
    bool separator = false;
    bool enabled = true;
    bool visible = true;
    std::string iconName;
    std::vector<uint8_t> iconData;  // PNG
    MenuToggle toggle = MenuToggle::None;
    int32_t toggleState = -1;  // 0 off, 1 on, anything else partial
    bool submenu = false;      // children-display "submenu"
    std::vector<DbusMenuEntry> children;

    bool hasChildren() const { return submenu || !children.empty(); }
    // QsMenuEntry.checkState: Qt.Checked / PartiallyChecked / Unchecked.
    bool checked() const { return toggleState == 1; }
    bool partial() const { return toggleState != 0 && toggleState != 1; }
};

// "_Open" -> "Open", "a__b" -> "a_b" (Qt's mnemonic marker is "&" and stays).
std::string dbusMenuLabel(const std::string& raw);
// Finds an entry by id in `root` (nullptr: none).
const DbusMenuEntry* findMenuEntry(const DbusMenuEntry& root, int32_t id);

class DbusMenu {
public:
    static constexpr size_t kMaxEntries = 512;
    static constexpr int kMaxDepth = 8;
    static constexpr size_t kMaxIconData = 512 * 1024;
    static constexpr size_t kMaxText = 256;

    // `changed`: the layout or an entry changed.
    DbusMenu(SessionBus& bus, std::string destination, std::string path, std::function<void()> changed);
    ~DbusMenu();  // Event(0, "closed") for what is still open
    DbusMenu(const DbusMenu&) = delete;
    DbusMenu& operator=(const DbusMenu&) = delete;

    void open();
    bool loaded() const { return loaded_; }
    const DbusMenuEntry& root() const { return root_; }

    // A submenu shown (pushed) / hidden (popped).
    void submenuOpened(int32_t id);
    void submenuClosed(int32_t id);
    // QsMenuEntry.triggered().
    void triggered(int32_t id);

    // For tests: parse a GetLayout reply's layout struct, positioned at it.
    static bool readLayout(sd_bus_message* m, DbusMenuEntry& out);

private:
    static int onAboutToShow(sd_bus_message* m, void* data, sd_bus_error* error);
    static int onLayout(sd_bus_message* m, void* data, sd_bus_error* error);
    static int onLayoutUpdated(sd_bus_message* m, void* data, sd_bus_error* error);
    static int onPropertiesUpdated(sd_bus_message* m, void* data, sd_bus_error* error);
    void fetchLayout();
    void event(int32_t id, const char* name);

    SessionBus& bus_;
    std::string destination_;
    std::string path_;
    std::function<void()> changed_;
    DbusMenuEntry root_;
    bool loaded_ = false;
    bool openedSent_ = false;
    std::vector<int32_t> openSubmenus_;
    BusSlot aboutToShowCall_;
    BusSlot layoutCall_;
    BusSlot layoutUpdatedMatch_;
    BusSlot propertiesMatch_;
};

}  // namespace codenamemeep
