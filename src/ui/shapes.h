// Material 3 expressive shapes: a C++ port of the rice's shapes library
// (androidx graphics-shapes RoundedPolygon, as in widgets/shapes/), limited to
// the shapes the ported modules use. Shapes are normalized to the unit square.
#pragma once

#include <cairo/cairo.h>

#include <array>
#include <vector>

#include "ui/types.h"

namespace codenamemeep {

enum class MaterialShapeKind { Bun, SoftBurst, Cookie9Sided, Pentagon, Pill, Sunny, Cookie4Sided, Oval, Circle, Cookie7Sided, VerySunny, Ghostish };

// One cubic: anchor0, control0, control1, anchor1.
using ShapeCubic = std::array<double, 8>;

// Cubics of the normalized shape (computed once per kind and kept: a few KB).
const std::vector<ShapeCubic>& materialShapeCubics(MaterialShapeKind kind);

// ShapeCanvas: the normalized shape scaled to min(w, h), at the rect's
// top-left, rotated by `degrees` around the rect centre.
void appendMaterialShape(cairo_t* cr, MaterialShapeKind kind, const Rect& rect, double degrees = 0);

}  // namespace codenamemeep
