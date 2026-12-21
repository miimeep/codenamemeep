// Behavior { NumberAnimation } for widgets drawn with Cairo: a value that
// moves to a new target along a QEasingCurve. Time comes from the caller,
// so nothing runs (no timer, no frame callback) unless a tween is moving.
#pragma once

#include <chrono>
#include <vector>

#include "foundation/theme.h"

namespace codenamemeep {

// QEasingCurve::BezierSpline for an `easing.bezierCurve` list. QML ignores
// a list whose length is not a multiple of 6 (emphasizedFirstHalf has 8
// numbers), which leaves the curve empty: linear.
double splineEase(const std::vector<double>& curve, double t);

struct Tween {
    using Clock = std::chrono::steady_clock;

    double from = 0;
    double to = 0;
    Clock::time_point start{};
    int durationMs = 0;
    std::vector<double> curve;

    // Sets the value without animating.
    void jump(double value);
    // Behavior on the property: animates from the current value to `target`.
    // An unchanged target keeps a running animation going.
    void animateTo(double target, int duration, const std::vector<double>& easing, Clock::time_point now);
    void animateTo(double target, const AnimationSpec& spec, Clock::time_point now) {
        animateTo(target, spec.duration, spec.bezier, now);
    }
    double value(Clock::time_point now) const;
    bool running(Clock::time_point now) const;
};

}  // namespace codenamemeep
