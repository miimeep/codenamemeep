#include "foundation/color.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace codenamemeep {

namespace {

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

char upperHex(int value) {
    return value < 10 ? static_cast<char>('0' + value) : static_cast<char>('A' + value - 10);
}

}  // namespace

double clamp01(double x) {
    return std::min(1.0, std::max(0.0, x));
}

bool Color::parse(std::string_view text, Color& out) {
    if (text.size() < 4 || text.front() != '#') return false;
    const std::string_view digits = text.substr(1);
    auto valueAt = [&](size_t i) -> int {
        const int hi = hexDigit(digits[i]);
        const int lo = hexDigit(digits[i + 1]);
        return hi < 0 || lo < 0 ? -1 : hi * 16 + lo;
    };

    if (digits.size() == 3) {
        const int r = hexDigit(digits[0]), g = hexDigit(digits[1]), b = hexDigit(digits[2]);
        if (r < 0 || g < 0 || b < 0) return false;
        out = {r / 15.0, g / 15.0, b / 15.0, 1.0};
        return true;
    }
    if (digits.size() == 6) {
        const int r = valueAt(0), g = valueAt(2), b = valueAt(4);
        if (r < 0 || g < 0 || b < 0) return false;
        out = {r / 255.0, g / 255.0, b / 255.0, 1.0};
        return true;
    }
    if (digits.size() == 8) {
        // Qt's #AARRGGBB form.
        const int aa = valueAt(0), r = valueAt(2), g = valueAt(4), b = valueAt(6);
        if (aa < 0 || r < 0 || g < 0 || b < 0) return false;
        out = {r / 255.0, g / 255.0, b / 255.0, aa / 255.0};
        return true;
    }
    return false;
}

std::string Color::hex() const {
    const auto byte = [](double v) {
        return static_cast<int>(std::lround(clamp01(v) * 255.0));
    };
    const int ri = byte(r), gi = byte(g), bi = byte(b);
    std::string out = "#";
    out += upperHex(ri >> 4);
    out += upperHex(ri & 0xf);
    out += upperHex(gi >> 4);
    out += upperHex(gi & 0xf);
    out += upperHex(bi >> 4);
    out += upperHex(bi & 0xf);
    return out;
}

Color Color::mix(const Color& c1, const Color& c2, double percentage) {
    return {percentage * c1.r + (1 - percentage) * c2.r,
            percentage * c1.g + (1 - percentage) * c2.g,
            percentage * c1.b + (1 - percentage) * c2.b,
            percentage * c1.a + (1 - percentage) * c2.a};
}

Color Color::transparentize(const Color& c, double percentage) {
    return {c.r, c.g, c.b, c.a * (1 - percentage)};
}

Color Color::solveOverlayColor(const Color& base, const Color& target, double overlayOpacity) {
    // result = overlay * o + base * (1 - o); invert per channel.
    const double o = std::max(overlayOpacity, 1e-9);
    const double inv = 1.0 - overlayOpacity;
    return {clamp01((target.r - base.r * inv) / o),
            clamp01((target.g - base.g * inv) / o),
            clamp01((target.b - base.b * inv) / o),
            overlayOpacity};
}

Color Color::hsla(double h, double s, double l, double a) {
    h = std::fmod(h, 1.0);
    if (h < 0) h += 1.0;
    s = clamp01(s);
    l = clamp01(l);
    if (s == 0) return {l, l, l, a};
    const auto hue2rgb = [](double p, double q, double t) {
        if (t < 0) t += 1;
        if (t > 1) t -= 1;
        if (t < 1.0 / 6) return p + (q - p) * 6 * t;
        if (t < 1.0 / 2) return q;
        if (t < 2.0 / 3) return p + (q - p) * (2.0 / 3 - t) * 6;
        return p;
    };
    const double q = l < 0.5 ? l * (1 + s) : l + s - l * s;
    const double p = 2 * l - q;
    return {hue2rgb(p, q, h + 1.0 / 3), hue2rgb(p, q, h), hue2rgb(p, q, h - 1.0 / 3), a};
}

Color Color::adaptToAccent(const Color& c, const Color& accent) {
    const double high = std::max({accent.r, accent.g, accent.b});
    const double low = std::min({accent.r, accent.g, accent.b});
    const double d = high - low;
    double hue = 0;
    double saturation = 0;
    if (d > 0) {
        saturation = high + low < 1 ? d / (high + low) : d / (2 - high - low);
        if (high == accent.r) hue = (accent.g - accent.b) / d;
        else if (high == accent.g) hue = 2 + (accent.b - accent.r) / d;
        else hue = 4 + (accent.r - accent.g) / d;
    }
    return hsla(hue / 6, saturation, c.hslLightness(), c.a);
}

double Color::hslLightness() const {
    const double high = std::max({r, g, b});
    const double low = std::min({r, g, b});
    return (high + low) / 2.0;
}

}  // namespace codenamemeep
