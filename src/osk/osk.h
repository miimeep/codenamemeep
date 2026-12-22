// OnScreenKeyboard.qml, OskContent.qml and OskKey.qml. The rice types with
// ydotool (a root daemon and uinput); here the keys go out through the
// compositor's zwp_virtual_keyboard_v1, which main.cpp owns: the view only
// says which evdev key went down or up.
#pragma once

#include <cairo/cairo.h>

#include <filesystem>
#include <chrono>
#include <functional>
#include <string>
#include <vector>

#include "foundation/theme.h"
#include "ui/types.h"

namespace codenamemeep {

struct OskKey {
    std::string label;
    std::string labelShift;
    std::string labelCaps;
    std::string shape;    // normal, fn, tab, caps, shift, control, space, expand, empty
    std::string keytype;  // normal, modkey, spacer
    int keycode = 0;      // linux/input-event-codes.h
};

struct OskLayoutData {
    std::string name;
    std::vector<std::vector<OskKey>> rows;
};

// layouts.json (layouts.js as JSON): `name`, else its defaultLayout.
OskLayoutData loadOskLayout(const std::filesystem::path& file, const std::string& name);

class OskView {
public:
    struct Env {
        std::function<void(int keycode, bool pressed)> key;
        std::function<void()> hide;  // the keyboard_hide button
    };

    OskView(const Theme& theme, OskLayoutData layout, bool pinned, Env env);

    // Lays the keyboard out for a window `outputWidth` wide (anchored left,
    // right and bottom); the window height follows the content.
    void setWidth(double outputWidth);
    double windowHeight() const { return windowHeight_; }
    Rect background() const { return background_; }
    bool pinned() const { return pinned_; }
    int shiftMode() const { return shiftMode_; }

    void draw(cairo_t* cr) const;
    void pointerMotion(double x, double y);
    void pointerLeave();
    void press(double x, double y);
    void release();
    // Loader.onActiveChanged: Ydotool.releaseAllKeys() when it closes.
    void releaseAll();

    bool needsDraw = true;

private:
    struct KeyBox {
        Rect rect;
        const OskKey* key = nullptr;
        bool toggled = false;  // modkeys that are not Shift
    };
    enum class Control { None, Pin, Hide };

    int hit(double x, double y) const;
    Control controlAt(double x, double y) const;
    bool isShift(const OskKey& key) const { return key.keycode == 42 || key.keycode == 54; }
    void releaseShiftKeys();
    std::string label(const OskKey& key) const;

    const Theme& theme_;
    OskLayoutData data_;
    bool pinned_ = false;
    Env env_;
    std::vector<KeyBox> keys_;
    Rect background_;
    Rect pinButton_;
    Rect hideButton_;
    Rect separator_;
    double windowHeight_ = 0;
    int hovered_ = -1;
    int pressed_ = -1;
    Control hoveredControl_ = Control::None;
    Control pressedControl_ = Control::None;
    int shiftMode_ = 0;  // Ydotool.shiftMode: 0 off, 1 on, 2 caps lock
    bool capsTimerStarted_ = false;
    std::chrono::steady_clock::time_point capsTimerAt_{};
    std::vector<int> down_;  // keys sent down and not yet up
};

}  // namespace codenamemeep
