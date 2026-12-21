// The QML Behaviors of small items (button colours, radii, ripples), kept by
// key instead of by item: a window's draw code asks for a value every frame
// and gets the animated one. Nothing here has a timer; the window requests
// another frame while running() is true.
//
// Memory: entries exist only for keys drawn in the last frame, and those
// given a resting value only while they are away from it, so an idle window
// keeps next to nothing. Everything is freed with the window.
#pragma once

#include <cairo/cairo.h>

#include <chrono>
#include <cstdint>
#include <vector>

#include "foundation/color.h"
#include "foundation/theme.h"
#include "ui/paint.h"
#include "ui/types.h"

namespace codenamemeep {

using FxKey = uint64_t;

// `kind`: what is drawn (each window has its own enum); `a`/`b`: which one.
constexpr FxKey fxKey(unsigned kind, size_t a = 0, size_t b = 0) {
    return (static_cast<FxKey>(kind & 0xffff) << 48) | (static_cast<FxKey>(a & 0xffffff) << 24) |
           static_cast<FxKey>(b & 0xffffff);
}

class Effects {
public:
    using Clock = std::chrono::steady_clock;

    // Brackets one draw at `now`; end() forgets what this draw did not use.
    void begin(Clock::time_point now);
    void end();
    Clock::time_point now() const { return now_; }
    // Something asked for since begin() is still moving at its `now`.
    bool running() const;

    // Behavior on a property. The first value is taken as is.
    double value(FxKey key, double target, const AnimationSpec& spec);
    Color color(FxKey key, const Color& target, const AnimationSpec& spec);
    // The same for a property that is `rest` except while hovered or pressed:
    // it starts from `rest` and is not stored while there.
    double value(FxKey key, double rest, double target, const AnimationSpec& spec);
    Color color(FxKey key, const Color& rest, const Color& target, const AnimationSpec& spec);

    // RippleButton.qml's ripple, clipped to the button: starts at (x, y) when
    // `down` turns true, grows for 1200 ms, fades for 2400 ms after release.
    void ripple(cairo_t* cr, FxKey key, const Rect& button, double radius, const Color& color, bool down, double x,
                double y, const Theme& theme);
    // A RippleButton's background: `color` (rest -> hover) under its ripple.
    void rippleButton(cairo_t* cr, FxKey key, const Rect& button, double radius, const Color& rest,
                      const Color& color, const Color& rippleColor, bool down, double x, double y,
                      const Theme& theme);

    size_t size() const { return entries_.size() + ripples_.size(); }

private:
    struct Entry {
        FxKey key = 0;
        Color from;  // numbers use `r`
        Color to;
        Clock::time_point start{};
        const AnimationSpec* spec = nullptr;  // the Theme's; nullptr: settled
        bool used = false;
    };
    struct Ripple {
        FxKey key = 0;
        double x = 0;  // from the button's top left
        double y = 0;
        Clock::time_point start{};
        Clock::time_point released{};
        bool down = true;
        bool used = false;
    };

    Entry* find(FxKey key);
    Color current(const Entry& e) const;
    Color step(FxKey key, const Color* rest, const Color& target, const AnimationSpec& spec);

    Clock::time_point now_{};
    std::vector<Entry> entries_;
    std::vector<Ripple> ripples_;
};

}  // namespace codenamemeep
