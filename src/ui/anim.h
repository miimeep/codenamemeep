// Behavior { NumberAnimation } for widgets drawn with Cairo: a value that
// moves to a new target along a QEasingCurve. Time comes from the caller,
// so nothing runs (no timer, no frame callback) unless a tween is moving:
// a window draws at `now`, then keeps requesting frames while running(now).
#pragma once

#include <chrono>
#include <vector>

#include "foundation/theme.h"

namespace codenamemeep {

// Off while Hyprland's animations are off (game mode): the shell's own
// Behaviors then take their target at once. Spinners and progress bars, which
// show that something is happening, keep moving.
void setAnimationsEnabled(bool on);
bool animationsEnabled();
// `duration`, or 0 while animations are off.
int animationMs(int duration);

// QEasingCurve::BezierSpline for an `easing.bezierCurve` list. QML ignores
// a list whose length is not a multiple of 6 (emphasizedFirstHalf has 8
// numbers), which leaves the curve empty: linear.
double splineEase(const std::vector<double>& curve, double t);

// The named QEasingCurves the rice uses next to its BezierSplines.
enum class Easing {
    Spline,     // `curve`
    OutSine,    // AnimatedTabIndexPair
    InOutQuad,  // ListView's highlight move (SwipeView): SmoothedAnimation from rest
    OutCubic,   // CircularProgress
};

struct Tween {
    using Clock = std::chrono::steady_clock;

    double from = 0;
    double to = 0;
    Clock::time_point start{};
    int durationMs = 0;
    std::vector<double> curve;
    Easing easing = Easing::Spline;

    // Sets the value without animating.
    void jump(double value);
    // Behavior on the property: animates from the current value to `target`.
    // An unchanged target keeps a running animation going.
    void animateTo(double target, int duration, const std::vector<double>& bezier, Clock::time_point now);
    void animateTo(double target, int duration, Easing named, Clock::time_point now);
    void animateTo(double target, const AnimationSpec& spec, Clock::time_point now) {
        animateTo(target, spec.duration, spec.bezier, now);
    }
    double value(Clock::time_point now) const;
    bool running(Clock::time_point now) const;

private:
    bool retarget(double target, int duration, Clock::time_point now);
};

// AnimatedTabIndexPair.qml: the same index followed by a fast value (100 ms)
// and a slow one (300 ms), both OutSine. An indicator drawn from the lower to
// the higher of the two stretches towards its target, then contracts.
struct TabIndexPair {
    using Clock = Tween::Clock;

    Tween lead;
    Tween trail;
    bool placed = false;
    int leadMs = 100;   // idx1Duration
    int trailMs = 300;  // idx2Duration

    // The first index is taken as is (a binding's initial value has no Behavior).
    void moveTo(double index, Clock::time_point now);
    void reset() { placed = false; }
    double low(Clock::time_point now) const;
    double high(Clock::time_point now) const;
    bool running(Clock::time_point now) const { return lead.running(now) || trail.running(now); }
};

}  // namespace codenamemeep
