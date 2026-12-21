// The right sidebar (modules/ii/sidebarRight): SidebarRightContent.qml's
// layout, its header row and the parts below it. No Wayland inside; the
// daemon creates it when the sidebar opens and deletes it when it closes.
#pragma once

#include <cairo/cairo.h>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <poll.h>

#include "bar/svgicon.h"
#include "rightbar/bottom.h"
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
    bool needsDraw() const {
        return ui_.dirty || ui_.animating() || bottom_->animating() || (list_ && list_->needsDraw());
    }
    // When all that changes is a dialog's progress bar: where it is.
    std::optional<Rect> partialRect(Clock::time_point now) const;
    void drawPartial(cairo_t* cr, Clock::time_point now);
    void requestRedraw() { ui_.dirty = true; }

    void pointerMotion(double x, double y);
    void pointerLeave();
    void press(double x, double y, uint32_t button);
    void release(double x, double y, uint32_t button);
    void wheel(double steps, bool detents);
    // The notification list (Notifications.list changed).
    void notificationsChanged();
    void setScale(int scale);
    void appendPollFds(std::vector<pollfd>& fds);
    void dispatch(const std::vector<pollfd>& fds, size_t first);
    NotificationPopup* notificationList() { return list_.get(); }
    // Returns true when it needs a redraw.
    void key(uint32_t keysym, const std::string& text, KeyModifiers mods);

    void tick(Clock::time_point now);
    int timeoutMs(Clock::time_point now) const;

    void setKeyboardFocus(bool focused);
    void paste(const std::string& text);
    void audioChanged() { dialogs_.audioChanged(); }
    RightDialogs& dialogs() { return dialogs_; }
    BottomGroup& bottom() { return *bottom_; }
    Todo& todo() { return todo_; }
    PanelUi& ui() { return ui_; }  // tests
    QuickPanel& quickPanel() { return quick_; }

private:
    void drawHeader(const Rect& row);
    void drawCentre(const Rect& box);
    bool overList(double x, double y) const;
    void readUptime(Clock::time_point now);

    RightEnv env_;
    PanelUi ui_;
    QuickPanel quick_;
    RightDialogs dialogs_;
    Todo todo_;
    std::unique_ptr<BottomGroup> bottom_;
    std::unique_ptr<NotificationPopup> list_;
    Rect listRect_;
    bool listPressed_ = false;
    bool listHovered_ = false;
    int statusClick_ = -1;
    SvgIcon distro_;
    int headerClick_ = -1;
    std::string uptime_;
    Clock::time_point uptimeDue_{};
};

}  // namespace codenamemeep
