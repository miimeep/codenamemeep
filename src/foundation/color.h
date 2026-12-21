// Colour helpers equivalent to modules/common/functions/ColorUtils.qml.
#pragma once

#include <string>
#include <string_view>

namespace codenamemeep {

struct Color {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    double a = 1.0;

    static bool parse(std::string_view text, Color& out);
    std::string hex() const;  // #RRGGBB, uppercase

    static Color mix(const Color& c1, const Color& c2, double percentage);
    static Color transparentize(const Color& c, double percentage);
    static Color solveOverlayColor(const Color& base, const Color& target, double overlayOpacity);
    static Color hsla(double h, double s, double l, double a);
    // Hue and saturation of `accent`, lightness and alpha of `c`.
    static Color adaptToAccent(const Color& c, const Color& accent);
    double hslLightness() const;
};

double clamp01(double x);

}  // namespace codenamemeep
