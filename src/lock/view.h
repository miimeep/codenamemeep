// The ii lock screen (modules/ii/lock/LockSurface.qml and PasswordChars.qml,
// with Background.qml's locked wallpaper and clock). No Wayland and no PAM
// here: LockModel holds what every screen shares (LockContext.qml), LockView
// draws one screen and turns the pointer into requests. The locker
// (lock/locker.h) acts on them.
#pragma once

#include <cairo/cairo.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "background/widgets.h"
#include "ui/anim.h"
#include "ui/paint.h"

namespace codenamemeep {

enum class LockAction { Unlock, Poweroff, Reboot };

enum class LockRequest {
    None,
    Authenticate,  // check the password, then do `target`
    Poweroff,      // act at once (lock.security.requirePasswordToPower off)
    Reboot,
    Suspend,
};

class LockModel {
public:
    static constexpr size_t kMaxChars = 512;
    static constexpr auto kClearAfter = std::chrono::seconds(10);  // passwordClearTimer

    LockModel();
    ~LockModel();
    LockModel(const LockModel&) = delete;
    LockModel& operator=(const LockModel&) = delete;

    // A key press: `text` is what it types.
    LockRequest key(uint32_t sym, const std::string& text, const KeyModifiers& mods, Clock::time_point now);
    void setCtrl(bool held) { ctrl_ = held; }
    // The confirm button.
    LockRequest submit(Clock::time_point now);
    // The power and restart buttons.
    LockRequest power(LockAction action, bool requirePassword, Clock::time_point now);
    void authFailed(Clock::time_point now);
    // The clear timer. True when something changed.
    bool tick(Clock::time_point now);
    int timeoutMs(Clock::time_point now) const;

    const std::string& password() const { return text_; }
    size_t length() const { return born_.size(); }
    size_t cursor() const { return cursor_; }
    bool selected() const { return selected_; }
    bool failed() const { return failed_; }
    bool busy() const { return busy_; }
    bool ctrl() const { return ctrl_; }
    bool keepAwake() const { return keepAwake_; }  // Ctrl+Enter
    LockAction target() const { return target_; }
    Clock::time_point born(size_t i) const { return born_[i]; }
    // ErrorShakeAnimation: the field's offset.
    double shake(Clock::time_point now) const;
    bool animating(Clock::time_point now) const;

private:
    size_t offsetOf(size_t index) const;  // byte offset of the index-th character
    void clear();
    void insert(const std::string& text, Clock::time_point now);
    void erase(size_t index);

    std::string text_;                     // UTF-8, never reallocated
    std::vector<Clock::time_point> born_;  // one per character
    size_t cursor_ = 0;
    bool selected_ = false;
    bool failed_ = false;
    bool busy_ = false;
    bool ctrl_ = false;
    bool keepAwake_ = false;
    LockAction target_ = LockAction::Unlock;
    std::optional<Clock::time_point> clearAt_;
    std::optional<Clock::time_point> shakeStart_;
};

struct LockViewConfig {
    bool blur = true;
    int blurRadius = 100;
    double extraZoom = 1.1;
    bool centerClock = true;
    bool showLockedText = true;
    bool requirePasswordToPower = false;
    bool materialShapeChars = true;
    ClockWidgetConfig clock;  // with style = styleLocked
    static LockViewConfig read(const SettingsStore& config);
};

// What the toolbars show besides the model.
struct LockStatus {
    std::string username;
    std::string layout;  // HyprlandXkb.currentLayoutCode
    bool battery = false;
    double percentage = 1;
    bool charging = false;
    bool low = false;
    bool fingerprint = false;
};

// GaussianBlur's stand-in: three box blurs of an ARGB32 picture, for a
// deviation of `sigma` pixels.
void blurPicture(cairo_surface_t* surface, double sigma);

class LockView {
public:
    LockView(const Theme& theme, const TextMeasurer& measurer, const Translation& tr, LockViewConfig config,
             LockModel& model, const LockStatus& status);
    ~LockView();
    LockView(const LockView&) = delete;
    LockView& operator=(const LockView&) = delete;

    void setSize(double width, double height, int scale);
    // The wallpaper, already blurred, covering the screen at any resolution.
    // Not owned; must outlive the view or be replaced.
    void setWallpaper(cairo_surface_t* picture, Clock::time_point now);
    void draw(cairo_t* cr, Clock::time_point now);

    void pointerMotion(double x, double y);
    void pointerLeave();
    void press(double x, double y);
    LockRequest release(double x, double y, Clock::time_point now);

    bool animating(Clock::time_point now) const;
    int timeoutMs(Clock::time_point now) const;

    // Layout, for drawing and hit testing.
    struct Layout {
        Rect left, main, right;
        Rect field, confirm;
        Rect sleep, power, reboot;
        double fingerprintX = 0, userX = 0, layoutX = 0, batteryX = 0;
    };
    Layout layout() const;

private:
    enum class Button { None, Confirm, Sleep, Power, Reboot };
    Button buttonAt(double x, double y) const;
    void drawBackground(cairo_t* cr, Clock::time_point now);
    void drawClock(cairo_t* cr, Clock::time_point now);
    void drawToolbar(cairo_t* cr, const Rect& r);
    void drawMain(cairo_t* cr, const Layout& l, Clock::time_point now);
    void drawLeft(cairo_t* cr, const Layout& l);
    void drawRight(cairo_t* cr, const Layout& l);
    void drawChars(cairo_t* cr, const Rect& field, Clock::time_point now);
    void drawButton(cairo_t* cr, const Rect& r, Button id, bool toggled, const std::string& icon, double iconSize);
    TextStyle plain(const std::string& text) const;

    const Theme& theme_;
    const TextMeasurer& measurer_;
    const Translation& tr_;
    LockViewConfig config_;
    LockModel& model_;
    const LockStatus& status_;
    ClockWidgetView clock_;
    cairo_surface_t* wallpaper_ = nullptr;
    cairo_surface_t* settled_ = nullptr;  // the zoomed wallpaper at buffer size, once it stands still
    double width_ = 0, height_ = 0;
    int scale_ = 1;
    Tween zoom_;
    Tween appear_;
    Tween fade_;
    bool appeared_ = false;
    Button hover_ = Button::None;
    Button down_ = Button::None;
    Tween cursorX_;
    Tween scroll_;
    bool placed_ = false;
};

}  // namespace codenamemeep
