// SysTrayMenu.qml / SysTrayMenuEntry.qml: a tray item's menu. A PopupWindow
// (elevationMargin around a colLayer0 background with 4 px padding) holding a
// StackView of pages: the menu, then any submenus pushed on it. Each page is a
// ColumnLayout of 36 px RippleButtons: "Back" (submenus), "Pin"/"Unpin" (the
// first page only), a 1 px colSubtext rule, then the entries (1 px
// m3outlineVariant separators with 4 px margins), with check/radio and icon
// columns when any entry of the page needs them.
//
// This file knows nothing about Wayland: the host makes the popup surface
// while the menu is open and destroys it with this object.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "foundation/theme.h"
#include "services/dbusmenu.h"
#include "ui/effects.h"
#include "ui/paint.h"
#include "ui/types.h"

typedef struct _cairo cairo_t;
typedef struct _cairo_surface cairo_surface_t;

namespace codenamemeep {

struct TrayMenuRow {
    enum class Kind { Back, Pin, Rule, Separator, Entry };
    Kind kind = Kind::Entry;
    Rect rect;  // in the page, x from 0, full page width
    int32_t id = 0;  // the entry (Entry, Separator)
    const DbusMenuEntry* entry = nullptr;
    double implicitWidth = 0;
};

struct TrayMenuPage {
    int32_t id = 0;  // 0: the menu itself
    bool isSubMenu = false;
    bool checkColumn = false;  // specialInteractionColumnNeeded
    bool iconColumn = false;   // iconColumnNeeded
    std::vector<TrayMenuRow> rows;
    double implicitWidth = 0;
    double implicitHeight = 0;
};

class TrayMenuView {
public:
    static constexpr double kRowHeight = 36;
    static constexpr double kPadding = 4;  // popupBackground.padding
    static constexpr double kHorizontalPadding = 12;
    static constexpr double kSpacing = 8;
    static constexpr double kColumn = 20;  // the check/radio and icon columns

    struct Env {
        const Theme& theme;
        const TextMeasurer& measurer;
        std::function<std::string(const char*)> tr;
        // The entry's icon at `pixels` (owned by the caller; nullptr: none).
        std::function<cairo_surface_t*(const DbusMenuEntry&, int pixels)> icon;
    };
    // What the host does for the menu's actions.
    struct Host {
        std::function<void()> togglePin;              // TrayService.togglePin(item id)
        std::function<void(int32_t)> triggered;       // QsMenuEntry.triggered()
        std::function<void(int32_t)> submenuOpened;   // a page pushed
        std::function<void(int32_t)> submenuClosed;   // a page popped
        std::function<void()> close;                  // root.close() (dismiss)
    };

    TrayMenuView(Env env, Host host, std::string itemId, bool pinned);

    // The menu's tree; call again whenever it changes.
    void setMenu(const DbusMenuEntry* root);
    void setPinned(bool pinned) { pinned_ = pinned; }
    // The rule under Pin/Back (off for the shell's own menus, which have neither).
    void setShowRule(bool show) { showRule_ = show; }

    // PopupWindow implicit size: the widest and tallest page on the stack,
    // plus the background's padding and the elevation margins.
    double windowWidth() const;
    double windowHeight() const;
    size_t depth() const { return stack_.size(); }
    const TrayMenuPage& current() const { return pages_.back(); }
    const std::vector<TrayMenuPage>& pages() const { return pages_; }

    // `now` drives the background's growth and the page fades.
    void draw(cairo_t* cr, Effects& fx);
    // Pointer in window coordinates; each returns true when a redraw is needed.
    bool motion(double x, double y);
    void leave();
    bool press(double x, double y, uint32_t button);
    bool release(double x, double y, uint32_t button);

    // The row under (x, y) on the current page (-1: none). Window coordinates.
    int rowAt(double x, double y) const;
    // The current page's background rect at rest, in the window.
    Rect background() const;
    // The page's origin in the window.
    double pageX() const;
    double pageY() const;

private:
    TrayMenuPage buildPage(int32_t id, bool isSubMenu, bool showPin) const;
    void rebuild();
    void push(int32_t id);
    void pop();
    double textWidth(const std::string& text, double size) const;
    double symbolWidth(const std::string& name, double size) const;

    Env env_;
    Host host_;
    std::string itemId_;
    bool pinned_ = false;
    bool showRule_ = true;
    const DbusMenuEntry* root_ = nullptr;
    std::vector<int32_t> stack_ = {0};
    std::vector<TrayMenuPage> pages_;
    unsigned pageSerial_ = 0;  // a new page fades in
    int hovered_ = -1;
    int pressed_ = -1;
    double pressX_ = -1;
    double pressY_ = -1;
};

}  // namespace codenamemeep
