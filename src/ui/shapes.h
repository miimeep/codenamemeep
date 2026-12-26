// Material 3 expressive shapes: a C++ port of the rice's shapes library
// (androidx graphics-shapes RoundedPolygon, as in widgets/shapes/), limited to
// the shapes the ported modules use. Shapes are normalized to the unit square.
#pragma once

#include <cairo/cairo.h>

#include <array>
#include <vector>

#include "ui/types.h"

namespace codenamemeep {

enum class MaterialShapeKind { Bun, SoftBurst, Cookie9Sided, Pentagon, Pill, Sunny, Cookie4Sided, Oval, Circle, Cookie7Sided, VerySunny, Ghostish,
                               Clover4Leaf, Gem, PuffyDiamond, PixelCircle, Square,
                               Arrow, Diamond, ClamShell };

// One cubic: anchor0, control0, control1, anchor1.
using ShapeCubic = std::array<double, 8>;

// Cubics of the normalized shape (computed once per kind and kept: a few KB).
const std::vector<ShapeCubic>& materialShapeCubics(MaterialShapeKind kind);

// ShapeCanvas: the normalized shape scaled to min(w, h), at the rect's
// top-left, rotated by `degrees` around the rect centre.
void appendMaterialShape(cairo_t* cr, MaterialShapeKind kind, const Rect& rect, double degrees = 0);

// MaterialCookie.qml: the cookie with `sides` scallops (presets for 0/1
// (a circle), 4, 6, 7, 9 and 12, else a rounded star turned 30 degrees).
// Cached per count.
const std::vector<ShapeCubic>& cookieCubics(int sides);

// ShapeCanvas's morph between two shapes (shapes/morph.js). The rice's JS
// measurePolygon records no corner features (it compares a cubic index to
// `cubics.length / 2`, a float for the 1- or 3-cubic corners), so its feature
// mapper always falls back to the identity: the outlines are matched by
// progress from their first points, which this does too.
class ShapeMorph {
public:
    ShapeMorph(MaterialShapeKind from, MaterialShapeKind to);
    // The shape at `progress` (0: from, 1: to; the easing may overshoot).
    std::vector<ShapeCubic> asCubics(double progress) const;

private:
    std::vector<std::pair<ShapeCubic, ShapeCubic>> match_;
};

// ShapeCanvas.onPaint: `cubics` (normalized) scaled to min(w, h) from the
// rect's top-left.
void appendShapeCubics(cairo_t* cr, const std::vector<ShapeCubic>& cubics, const Rect& rect);

}  // namespace codenamemeep
