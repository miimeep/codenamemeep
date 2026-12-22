// Minimal SVG renderer for the rice's *-symbolic icons (CustomIcon with
// colorize: true). Only coverage matters, so paint servers (gradients) count
// as solid. Supports <svg viewBox>, <g>, <path>, <rect>, <circle>, <ellipse>,
// <polygon>, <polyline>, <line>, transforms, fill/stroke, fill-rule and
// opacity; <defs>, <clipPath>, <mask>, metadata and editor elements are
// skipped. Replaces librsvg, which pulled in libxml2, ICU and GIO (~6 MB RSS)
// for a single 20 px icon.
#pragma once

#include <cairo/cairo.h>

#include <string>
#include <vector>

namespace codenamemeep {

class SvgIcon {
public:
    SvgIcon() = default;
    ~SvgIcon();
    SvgIcon(const SvgIcon&) = delete;
    SvgIcon& operator=(const SvgIcon&) = delete;
    SvgIcon(SvgIcon&& other) noexcept;
    SvgIcon& operator=(SvgIcon&& other) noexcept;

    bool parse(const std::string& text);
    bool empty() const { return shapes_.empty(); }
    double viewX() const { return viewX_; }
    double viewY() const { return viewY_; }
    double viewWidth() const { return viewW_; }
    double viewHeight() const { return viewH_; }

    // Draws the icon's alpha coverage with the current source into
    // (x, y, w, h), preserveAspectRatio="xMidYMid meet".
    void render(cairo_t* cr, double x, double y, double w, double h) const;
    // The icon in its own colours (solid fills and strokes, linear and radial
    // gradients with their units and transforms), for WAppIcon's coloured
    // icons; "currentColor" takes the current source. `opacity` multiplies.
    void renderColored(cairo_t* cr, double x, double y, double w, double h, double opacity = 1) const;

    // Parses an SVG path "d" attribute into the current path of `cr`.
    static bool appendPathData(cairo_t* cr, const std::string& d);

private:
    struct Shape {
        cairo_path_t* path = nullptr;
        double fillAlpha = 0;   // 0 = no fill
        bool evenOdd = false;
        double strokeAlpha = 0;  // 0 = no stroke
        double strokeWidth = 0;
        // renderColored: the paints (owned; nullptr = currentColor).
        cairo_pattern_t* fillPaint = nullptr;
        cairo_pattern_t* strokePaint = nullptr;
    };

    void clear();

    std::vector<Shape> shapes_;
    double viewX_ = 0;
    double viewY_ = 0;
    double viewW_ = 0;
    double viewH_ = 0;
};

}  // namespace codenamemeep
