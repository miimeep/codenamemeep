// SessionScreen.qml and SessionActionButton.qml: the full-screen session
// menu (lock, sleep, logout, task manager, hibernate, shutdown, reboot,
// firmware reboot). The view lays out and draws; main.cpp runs the actions.
#pragma once

#include <cairo/cairo.h>

#include <functional>
#include <string>
#include <vector>

#include "foundation/i18n.h"
#include "foundation/theme.h"
#include "ui/paint.h"
#include "ui/types.h"

namespace codenamemeep {

enum class SessionAction { Lock, Sleep, Logout, TaskManager, Hibernate, Shutdown, Reboot, FirmwareReboot };

class SessionView {
public:
    struct Env {
        std::function<void(SessionAction)> run;  // the button's onClicked (then hide)
        std::function<void()> hide;
    };

    SessionView(const Theme& theme, const Translation& tr, const TextMeasurer& measurer, Env env);

    void setSize(double width, double height);
    // SessionWarnings: shown under the menu.
    void setWarnings(bool download, bool packageManager);

    void draw(cairo_t* cr) const;
    void pointerMotion(double x, double y);
    void pointerLeave();
    void press(double x, double y);
    void release(double x, double y);
    // Arrow keys move the focus (KeyNavigation), Enter activates, Escape hides.
    bool key(uint32_t keysym);

    int focused() const { return focused_; }
    bool needsDraw = true;

private:
    struct Button {
        SessionAction action;
        const char* icon;
        std::string text;
        Rect rect;
    };
    int buttonAt(double x, double y) const;
    void activate(int index);

    const Theme& theme_;
    const Translation& tr_;
    const TextMeasurer& measurer_;
    Env env_;
    double width_ = 0;
    double height_ = 0;
    std::vector<Button> buttons_;
    Rect title_;
    Rect instructions_;
    Rect subtitle_;  // DescriptionLabel with the focused button's text
    std::vector<std::pair<std::string, Rect>> warnings_;
    bool warnDownload_ = false;
    bool warnPackages_ = false;
    int focused_ = 0;
    int hovered_ = -1;
    int pressed_ = -1;
    bool keyboardDown_ = false;
};

}  // namespace codenamemeep
