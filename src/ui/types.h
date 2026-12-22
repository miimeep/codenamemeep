// Geometry and text-style types shared by every surface. No Wayland/Cairo.
#pragma once

#include <functional>
#include <string>

#include "foundation/theme.h"

namespace codenamemeep {

struct Rect {
    double x = 0;
    double y = 0;
    double w = 0;
    double h = 0;

    bool contains(double px, double py) const;
    double right() const { return x + w; }
    double bottom() const { return y + h; }
    double cx() const { return x + w / 2; }
    double cy() const { return y + h / 2; }
    bool operator==(const Rect&) const = default;
};

inline Rect centeredIn(const Rect& outer, double w, double h) {
    return {outer.x + (outer.w - w) / 2.0, outer.y + (outer.h - h) / 2.0, w, h};
}

struct TextStyle {
    std::string family;
    double pixelSize = 15;
    std::string variations;  // "wght=450,wdth=100" style; empty for none
    int weight = 0;          // font.weight for static fonts (0: the family's regular)
};

struct TextSize {
    double width = 0;
    double height = 0;
};

using TextMeasure = std::function<TextSize(const std::string& text, const TextStyle& style)>;

// StyledText: digit-only strings use the numbers family without axes.
TextStyle styledText(const Theme& theme, const std::string& text, double pixelSize);
// MaterialSymbol: FILL/opsz axes and the fill-dependent weight.
TextStyle materialSymbol(const Theme& theme, double iconSize, double fill, int weightOverride = 0);

struct KeyModifiers {
    bool ctrl = false;
    bool shift = false;
    bool alt = false;
    bool super = false;
    // Qt `event.modifiers === Qt.ControlModifier`
    bool ctrlOnly() const { return ctrl && !shift && !alt && !super; }
};

}  // namespace codenamemeep
