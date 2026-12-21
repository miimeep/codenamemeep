// The right sidebar (modules/ii/sidebarRight): SidebarRightContent.qml's
// layout, its header row and the parts below it. No Wayland inside; the
// daemon creates it when the sidebar opens and deletes it when it closes.
#pragma once

#include <cairo/cairo.h>

#include <chrono>
#include <optional>
#include <string>
#include <vector>

#include <poll.h>

#include "bar/svgicon.h"
#include "rightbar/dialogs.h"
#include "rightbar/env.h"
#include "rightbar/panelui.h"
#include "rightbar/quickpanel.h"

namespace codenamemeep {

// DateTime.uptime
std::string uptimeText(double seconds);

class RightSidebar {
public:
    using Clock = std::chrono::steady_clock;

    explicit RightSidebar(RightEnv env);

    void draw(cairo_t* cr, double width, double height, Clock::time_point now);
    bool needsDraw() const { return ui_.dirty || ui_.animating(); }
    // When all that changes is a dialog's progress bar: where it is.
    std::optional<Rect> partialRect() const;
    void drawPartial(cairo_t* cr, Clock::time_point now);
    void requestRedraw() { ui_.dirty = true; }

    void pointerMotion(double x, double y) { ui_.motion(x, y); }
    void pointerLeave() { ui_.leave(); }
    void press(double x, double y, uint32_t button) { ui_.press(x, y, button); }
    void release(double x, double y, uint32_t button) { ui_.release(x, y, button); }
    void wheel(double steps, bool detents) { ui_.wheel(steps, detents); }
    // Returns true when it needs a redraw.
    void key(uint32_t keysym, const std::string& text, KeyModifiers mods);

    void tick(Clock::time_point now);
    int timeoutMs(Clock::time_point now) const;

    void setKeyboardFocus(bool focused);
    void paste(const std::string& text);
    void audioChanged() { dialogs_.audioChanged(); }
    RightDialogs& dialogs() { return dialogs_; }
    PanelUi& ui() { return ui_; }  // tests
    QuickPanel& quickPanel() { return quick_; }

private:
    void drawHeader(const Rect& row);
    void readUptime(Clock::time_point now);

    RightEnv env_;
    PanelUi ui_;
    QuickPanel quick_;
    RightDialogs dialogs_;
    SvgIcon distro_;
    int headerClick_ = -1;
    std::string uptime_;
    Clock::time_point uptimeDue_{};
};

}  // namespace codenamemeep
