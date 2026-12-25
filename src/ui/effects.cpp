#include "ui/effects.h"

#include <algorithm>
#include <cmath>

#include "ui/anim.h"

namespace codenamemeep {

namespace {

constexpr int kRippleGrowMs = 1200;  // RippleButton.rippleDuration
constexpr int kRippleFadeMs = kRippleGrowMs * 2;

bool same(const Color& a, const Color& b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

double msSince(Effects::Clock::time_point start, Effects::Clock::time_point now) {
    return std::max(0.0, std::chrono::duration<double, std::milli>(now - start).count());
}

}  // namespace

void Effects::begin(Clock::time_point now) {
    now_ = now;
    for (Entry& e : entries_) e.used = false;
    for (Ripple& r : ripples_) r.used = false;
}

void Effects::end() {
    std::erase_if(entries_, [](const Entry& e) { return !e.used; });
    std::erase_if(ripples_, [](const Ripple& r) { return !r.used; });
}

bool Effects::running() const {
    for (const Entry& e : entries_) {
        if (e.used && e.spec) return true;
    }
    for (const Ripple& r : ripples_) {
        // A held ripple is still once it is fully grown.
        if (r.used && (!r.down || msSince(r.start, now_) < kRippleGrowMs)) return true;
    }
    return false;
}

Effects::Entry* Effects::find(FxKey key) {
    for (Entry& e : entries_) {
        if (e.key == key) return &e;
    }
    return nullptr;
}

Color Effects::current(const Entry& e) const {
    if (!e.spec) return e.to;
    const double t = splineEase(e.spec->bezier, msSince(e.start, now_) / std::max(1, e.spec->duration));
    // ColorAnimation: each unpremultiplied channel on its own.
    const auto mix = [t](double a, double b) { return a + (b - a) * t; };
    return {mix(e.from.r, e.to.r), mix(e.from.g, e.to.g), mix(e.from.b, e.to.b), mix(e.from.a, e.to.a)};
}

Color Effects::step(FxKey key, const Color* rest, const Color& target, const AnimationSpec& spec) {
    Entry* e = find(key);
    if (!e) {
        if (rest && same(*rest, target)) return target;
        Entry created;
        created.key = key;
        created.from = created.to = rest ? *rest : target;
        entries_.push_back(created);
        e = &entries_.back();
    }
    if (e->spec && msSince(e->start, now_) >= e->spec->duration) e->spec = nullptr;
    if (!same(e->to, target)) {
        e->from = current(*e);
        e->to = target;
        e->start = now_;
        e->spec = animationMs(spec.duration) > 0 ? &spec : nullptr;
    }
    // Back at rest: leave it unused, so end() drops it.
    e->used = e->spec || !rest || !same(*rest, target);
    return current(*e);
}

Color Effects::color(FxKey key, const Color& target, const AnimationSpec& spec) {
    return step(key, nullptr, target, spec);
}

Color Effects::color(FxKey key, const Color& rest, const Color& target, const AnimationSpec& spec) {
    return step(key, &rest, target, spec);
}

double Effects::value(FxKey key, double target, const AnimationSpec& spec) {
    return step(key, nullptr, {target, 0, 0, 0}, spec).r;
}

double Effects::value(FxKey key, double rest, double target, const AnimationSpec& spec) {
    const Color from{rest, 0, 0, 0};
    return step(key, &from, {target, 0, 0, 0}, spec).r;
}

void Effects::ripple(cairo_t* cr, FxKey key, const Rect& button, double radius, const Color& color, bool down,
                     double x, double y, const Theme& theme) {
    if (!animationsEnabled()) return;  // end() drops any ripple left over
    auto it = std::find_if(ripples_.begin(), ripples_.end(), [key](const Ripple& r) { return r.key == key; });
    if (it == ripples_.end()) {
        if (!down) return;
        it = ripples_.insert(ripples_.end(), Ripple{});
        it->key = key;
        it->down = false;
    }
    if (down && !it->down) {  // pressed (again): restart
        it->x = x - button.x;
        it->y = y - button.y;
        it->start = now_;
    } else if (!down && it->down) {
        it->released = now_;
    }
    it->down = down;
    const double fadeMs = down ? 0 : msSince(it->released, now_);
    if (fadeMs >= kRippleFadeMs) return;  // over; end() drops it
    it->used = true;

    const std::vector<double>& curve = theme.animationCurves.standardDecel;
    const double grown = splineEase(curve, msSince(it->start, now_) / kRippleGrowMs);
    const double opacity = 1 - splineEase(curve, fadeMs / kRippleFadeMs);
    // rippleAnim.radius: the button's diagonal. The RadialGradient is solid up
    // to 0.3 of it and gone at 0.5.
    const double reach = std::hypot(button.w, button.h) * grown * 0.5;
    if (reach <= 0 || opacity <= 0 || color.a <= 0) return;
    const double cx = button.x + it->x;
    const double cy = button.y + it->y;
    const double alpha = color.a * opacity;
    cairo_pattern_t* gradient = cairo_pattern_create_radial(cx, cy, 0, cx, cy, reach);
    cairo_pattern_add_color_stop_rgba(gradient, 0, color.r, color.g, color.b, alpha);
    cairo_pattern_add_color_stop_rgba(gradient, 0.6, color.r, color.g, color.b, alpha);
    cairo_pattern_add_color_stop_rgba(gradient, 1, color.r, color.g, color.b, 0);
    cairo_new_path(cr);
    roundedRect(cr, button, radius);
    cairo_set_source(cr, gradient);
    cairo_fill(cr);
    cairo_pattern_destroy(gradient);
}

void Effects::rippleButton(cairo_t* cr, FxKey key, const Rect& button, double radius, const Color& rest,
                           const Color& target, const Color& rippleColor, bool down, double x, double y,
                           const Theme& theme) {
    fillRounded(cr, button, radius, color(key, rest, target, theme.animation.elementMoveFast));
    ripple(cr, key, button, radius, rippleColor, down, x, y, theme);
}

}  // namespace codenamemeep
