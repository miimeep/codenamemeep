#include "ui/loading.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "ui/paint.h"
#include "ui/shapes.h"

namespace codenamemeep {

namespace {

constexpr MaterialShapeKind kLoadingShapes[] = {
    MaterialShapeKind::SoftBurst, MaterialShapeKind::Cookie9Sided, MaterialShapeKind::Pentagon,
    MaterialShapeKind::Pill,      MaterialShapeKind::Sunny,        MaterialShapeKind::Cookie4Sided,
    MaterialShapeKind::Oval,
};

double easeInOutQuad(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t < 0.5 ? 2 * t * t : 1 - std::pow(-2 * t + 2, 2) / 2;
}

}  // namespace

double bezierEase(double x1, double y1, double x2, double y2, double t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    double lo = 0;
    double hi = 1;
    double u = t;
    for (int i = 0; i < 40; ++i) {
        u = (lo + hi) / 2;
        const double x = 3 * (1 - u) * (1 - u) * u * x1 + 3 * (1 - u) * u * u * x2 + u * u * u;
        if (x < t) lo = u;
        else hi = u;
    }
    return 3 * (1 - u) * (1 - u) * u * y1 + 3 * (1 - u) * u * u * y2 + u * u * u;
}

void drawMaterialLoadingIndicator(cairo_t* cr, const Rect& box, const LoadingIndicatorState& state,
                                  const Color& background, const Color& shape,
                                  const std::vector<double>& standardCurve) {
    if (state.scale <= 0) return;
    double rotation = state.loading ? 0 : -(state.pullProgress * 360);
    size_t shapeIndex = 0;
    double zoom = 0;
    if (state.loading) {
        const double t = state.elapsedMs;
        rotation += std::fmod(t / 12000.0, 1.0) * 360;  // continuousRotation
        const long leaps = static_cast<long>(t / 800);
        const double since = t - static_cast<double>(leaps) * 800;
        if (leaps > 0) {
            rotation += static_cast<double>(leaps - 1) * 90 + easeInOutQuad(since / 350) * 90;
            shapeIndex = static_cast<size_t>(leaps) % std::size(kLoadingShapes);
            if (standardCurve.size() >= 4) {
                zoom = bezierEase(standardCurve[0], standardCurve[1], standardCurve[2], standardCurve[3],
                                  std::min(1.0, since / 750));
            }
        }
    }
    const double size = std::min(box.w, box.h);
    const double base = size * 0.7;
    const double diff = base * 1.2 - base;
    const double shapeSize = base + diff * std::min(zoom, 0.5) * 2 - diff * std::max(zoom - 0.5, 0.0) * 2;

    cairo_save(cr);
    cairo_translate(cr, box.cx(), box.cy());
    cairo_scale(cr, state.scale, state.scale);
    cairo_rotate(cr, rotation * M_PI / 180);
    cairo_translate(cr, -box.cx(), -box.cy());
    fillRounded(cr, box, size / 2, background);
    cairo_new_path(cr);
    appendMaterialShape(cr, kLoadingShapes[shapeIndex],
                        {box.cx() - shapeSize / 2, box.cy() - shapeSize / 2, shapeSize, shapeSize});
    setColor(cr, shape);
    cairo_fill(cr);
    cairo_restore(cr);
}

}  // namespace codenamemeep
