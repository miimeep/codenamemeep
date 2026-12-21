#include "ui/anim.h"

#include <algorithm>

namespace codenamemeep {

namespace {

double cubic(double a, double b, double c, double d, double u) {
    const double v = 1 - u;
    return v * v * v * a + 3 * v * v * u * b + 3 * v * u * u * c + u * u * u * d;
}

}  // namespace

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

void Tween::animateTo(double target, int duration, const std::vector<double>& easing, Clock::time_point now) {
    if (target == to) return;
    from = value(now);
    to = target;
    start = now;
    durationMs = std::max(0, duration);
    curve = easing;
}

double Tween::value(Clock::time_point now) const {
    if (durationMs <= 0) return to;
    const double elapsed = std::chrono::duration<double, std::milli>(now - start).count();
    if (elapsed >= durationMs) return to;
    return from + (to - from) * splineEase(curve, std::max(0.0, elapsed) / durationMs);
}

bool Tween::running(Clock::time_point now) const {
    return durationMs > 0 && now - start < std::chrono::milliseconds(durationMs);
}

}  // namespace codenamemeep
