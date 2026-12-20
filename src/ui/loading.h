// MaterialLoadingIndicator.qml: a colBg circle with a MaterialShape that
// keeps rotating (12 s per turn) and, every 800 ms, leaps 90° to the next
// shape with a zoom pulse. Pure drawing; the caller paces frames.
#pragma once

#include <cairo.h>

#include <vector>

#include "foundation/color.h"
#include "ui/types.h"

namespace codenamemeep {

struct LoadingIndicatorState {
    bool loading = true;
    double elapsedMs = 0;     // since `loading` became true
    double pullProgress = 0;  // pullRotation while not loading
    double scale = 1;         // the item's `scale`
};

// `box` is the implicitSize square; `standardCurve` is
// Appearance.animationCurves.standard (cubic bezier control points).
void drawMaterialLoadingIndicator(cairo_t* cr, const Rect& box, const LoadingIndicatorState& state,
                                  const Color& background, const Color& shape,
                                  const std::vector<double>& standardCurve);

// Cubic bezier easing (x1, y1, x2, y2) evaluated at progress t.
double bezierEase(double x1, double y1, double x2, double y2, double t);

}  // namespace codenamemeep
