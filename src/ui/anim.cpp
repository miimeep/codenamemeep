#include "ui/anim.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace codenamemeep {

namespace {

bool animationsOn = true;

double cubic(double a, double b, double c, double d, double u) {
    const double v = 1 - u;
    return v * v * v * a + 3 * v * v * u * b + 3 * v * u * u * c + u * u * u * d;
}

}  // namespace

void setAnimationsEnabled(bool on) { animationsOn = on; }
bool animationsEnabled() { return animationsOn; }
int animationMs(int duration) { return animationsOn ? duration : 0; }

double splineEase(const std::vector<double>& curve, double t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    if (curve.empty() || curve.size() % 6 != 0) return t;
    double x0 = 0;
    double y0 = 0;
    for (size_t i = 0; i + 5 < curve.size(); i += 6) {
        const double x3 = curve[i + 4];
        const double y3 = curve[i + 5];
        if (t <= x3 || i + 6 >= curve.size()) {
            // The segment's x(u) is monotonic for every curve the rice uses: bisect.
            double lo = 0;
            double hi = 1;
            double u = 0.5;
            for (int k = 0; k < 48; ++k) {
                u = (lo + hi) / 2;
                if (cubic(x0, curve[i], curve[i + 2], x3, u) < t) lo = u;
                else hi = u;
            }
            return cubic(y0, curve[i + 1], curve[i + 3], y3, u);
        }
        x0 = x3;
        y0 = y3;
    }
    return t;
}

void Tween::jump(double value) {
    from = to = value;
    durationMs = 0;
}

bool Tween::retarget(double target, int duration, Clock::time_point now) {
    if (target == to) return false;
    from = value(now);
    to = target;
    start = now;
    durationMs = std::max(0, animationMs(duration));
    return true;
}

void Tween::animateTo(double target, int duration, const std::vector<double>& bezier, Clock::time_point now) {
    if (!retarget(target, duration, now)) return;
    easing = Easing::Spline;
    curve = bezier;
}

void Tween::animateTo(double target, int duration, Easing named, Clock::time_point now) {
    if (!retarget(target, duration, now)) return;
    easing = named;
}

double Tween::value(Clock::time_point now) const {
    if (durationMs <= 0) return to;
    const double elapsed = std::chrono::duration<double, std::milli>(now - start).count();
    if (elapsed >= durationMs) return to;
    const double t = std::max(0.0, elapsed) / durationMs;
    double eased = t;
    switch (easing) {
        case Easing::Spline: eased = splineEase(curve, t); break;
        case Easing::OutSine: eased = std::sin(t * std::numbers::pi / 2); break;
        case Easing::InOutQuad: eased = t < 0.5 ? 2 * t * t : 1 - 2 * (1 - t) * (1 - t); break;
        case Easing::OutCubic: eased = 1 - (1 - t) * (1 - t) * (1 - t); break;
    }
    return from + (to - from) * eased;
}

bool Tween::running(Clock::time_point now) const {
    return durationMs > 0 && now - start < std::chrono::milliseconds(durationMs);
}

void TabIndexPair::moveTo(double index, Clock::time_point now) {
    if (!placed) {
        lead.jump(index);
        trail.jump(index);
        placed = true;
        return;
    }
    lead.animateTo(index, leadMs, Easing::OutSine, now);
    trail.animateTo(index, trailMs, Easing::OutSine, now);
}

double TabIndexPair::low(Clock::time_point now) const {
    return std::min(lead.value(now), trail.value(now));
}

double TabIndexPair::high(Clock::time_point now) const {
    return std::max(lead.value(now), trail.value(now));
}

}  // namespace codenamemeep
