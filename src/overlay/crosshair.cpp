#include "overlay/crosshair.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string_view>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <vector>

#include "foundation/color.h"
#include "sidebar/converter.h"

namespace codenamemeep {

namespace {

constexpr const char* kDefaultCode =
    "c;0;u;FFFFFF;h;1;o;0.5;t;1;d;0;a;1;z;2;0a;0.8;0l;6;0v;6;0g;0;0t;2;0o;3;1b;1;1a;0.35;1l;2;1v;2;1g;0;1t;2;1o;10";

std::vector<std::string> splitSemicolons(const std::string& code) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        const size_t end = code.find(';', start);
        out.push_back(code.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return out;
}

// JS parseFloat: the longest numeric prefix after leading whitespace; NaN
// when there is none.
double parseFloatJs(const std::string& text) {
    const char* begin = text.c_str();
    while (*begin == ' ' || *begin == '\t' || *begin == '\n' || *begin == '\r') ++begin;
    if (std::string_view(begin).rfind("Infinity", 0) == 0) return std::numeric_limits<double>::infinity();
    if (std::string_view(begin).rfind("-Infinity", 0) == 0) return -std::numeric_limits<double>::infinity();
    if (std::string_view(begin).rfind("+Infinity", 0) == 0) return std::numeric_limits<double>::infinity();
    // strtod also takes hex, nan and inf, which parseFloat does not.
    const char* p = begin;
    if (*p == '+' || *p == '-') ++p;
    if (!(std::isdigit(static_cast<unsigned char>(*p)) || (*p == '.' && std::isdigit(static_cast<unsigned char>(p[1]))))) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) return *begin == '-' ? -0.0 : 0.0;
    char* end = nullptr;
    return std::strtod(begin, &end);
}

// A QML `int` property assigned a JS number (ToInt32).
int toInt32(double v) {
    if (!std::isfinite(v)) return 0;
    const double t = std::trunc(v);
    const double m = std::fmod(t, 4294967296.0);
    double u = m < 0 ? m + 4294967296.0 : m;
    if (u >= 2147483648.0) u -= 4294967296.0;
    return static_cast<int>(u);
}

// Returns false when the code made loadFromCode throw (a colorCode key
// without a value): the rest of the function did not run.
bool loadFromCode(CrosshairSpec& s, const std::string& code) {
    const std::vector<std::string> args = splitSemicolons(code);
    for (size_t i = 0; i < args.size(); i += 2) {
        const std::string& key = args[i];
        const bool hasValue = i + 1 < args.size();
        const std::string value = hasValue ? args[i + 1] : std::string();
        const double number = hasValue ? parseFloatJs(value) : std::numeric_limits<double>::quiet_NaN();
        const bool flag = hasValue && value == "1";
        if (key == "c") s.color = toInt32(number);
        else if (key == "u") {
            if (!hasValue) return false;  // undefined.slice() throws
            s.colorCode = "#" + value.substr(0, 6);
        } else if (key == "h") s.outline = flag;
        else if (key == "o") s.outlineOpacity = number;
        else if (key == "t") s.outlineThickness = toInt32(number);
        else if (key == "d") s.centerDot = flag;
        else if (key == "a") s.centerDotOpacity = number;
        else if (key == "z") s.centerDotSize = toInt32(number);
        else if (key == "0a") s.innerLineOpacity = number;
        else if (key == "0l") s.innerLineLength = toInt32(number);
        else if (key == "0v") s.innerLineVerticalLength = toInt32(number);
        else if (key == "0g") s.innerLineUnbindAxesLengths = flag;
        else if (key == "0t") s.innerLineThickness = toInt32(number);
        else if (key == "0o") s.innerLineOffset = toInt32(number);
        else if (key == "1b") s.outerLines = flag;
        else if (key == "1a") s.outerLineOpacity = number;
        else if (key == "1l") s.outerLineLength = toInt32(number);
        else if (key == "1v") s.outerLineVerticalLength = toInt32(number);
        else if (key == "1g") s.outerLineUnbindAxesLengths = flag;
        else if (key == "1t") s.outerLineThickness = toInt32(number);
        else if (key == "1o") s.outerLineOffset = toInt32(number);
    }
    if (!s.innerLineUnbindAxesLengths) s.innerLineVerticalLength = s.innerLineLength;
    if (!s.outerLineUnbindAxesLengths) s.outerLineVerticalLength = s.outerLineLength;
    return true;
}

Color parseHexColor(const std::string& hex, bool& ok) {
    ok = false;
    if (hex.size() != 7 || hex[0] != '#') return {};
    unsigned value = 0;
    for (size_t i = 1; i < 7; ++i) {
        const char c = hex[i];
        unsigned d;
        if (c >= '0' && c <= '9') d = static_cast<unsigned>(c - '0');
        else if (c >= 'a' && c <= 'f') d = static_cast<unsigned>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = static_cast<unsigned>(c - 'A' + 10);
        else return {};
        value = value * 16 + d;
    }
    ok = true;
    return {((value >> 16) & 0xff) / 255.0, ((value >> 8) & 0xff) / 255.0, (value & 0xff) / 255.0, 1};
}

Color crosshairColor(const CrosshairSpec& s) {
    bool ok = false;
    const Color c = parseHexColor(crosshairColorHex(s), ok);
    // An invalid colour string leaves the colour unset (transparent black).
    return ok ? c : Color{0, 0, 0, 0};
}

// ColorUtils.transparentize(c, 1 - opacity)
Color withOpacity(Color c, double opacity) {
    if (!std::isfinite(opacity)) opacity = 0;
    c.a = std::clamp(c.a * opacity, 0.0, 1.0);
    return c;
}

// Item { anchors.fill: parent; rotation: index * 90 } around its centre.
Rect rotateAboutCentre(const Rect& r, double size, int quarterTurns) {
    const double c = size / 2;
    const double x0 = r.x - c;
    const double y0 = r.y - c;
    const double x1 = r.right() - c;
    const double y1 = r.bottom() - c;
    switch (quarterTurns & 3) {
        case 1: return {c - y1, c + x0, r.h, r.w};       // (x, y) -> (-y, x)
        case 2: return {c - x1, c - y1, r.w, r.h};       // (x, y) -> (-x, -y)
        case 3: return {c + y0, c - x1, r.h, r.w};       // (x, y) -> (y, -x)
        default: return r;
    }
}

// A non-antialiased scene graph rectangle covers the pixels whose centres
// fall inside it.
double snapEdge(double v) {
    return std::ceil(v - 0.5);
}

}  // namespace

CrosshairSpec parseCrosshairCode(const std::string& code) {
    CrosshairSpec s;
    if (loadFromCode(s, kDefaultCode)) loadFromCode(s, code);
    return s;
}

std::string crosshairColorHex(const CrosshairSpec& s) {
    static const char* kColors[] = {"#FFFFFF", "#00FF00", "#7FFF00", "#DFFF00",
                                    "#FFFF00", "#00FFFF", "#FF00FF", "#FF0000"};
    if (s.color >= 0 && s.color <= 7) return kColors[s.color];
    if (s.color == 8) return s.colorCode;
    return "#FFFFFF";
}

double crosshairImplicitSize(const CrosshairSpec& s) {
    const int border = s.outline ? s.outlineThickness : 0;
    const int innerOffset = toInt32(s.centerDotSize / 2.0 + 1 + s.innerLineOffset);
    const int outerOffset = toInt32(s.centerDotSize / 2.0 + 1 + s.outerLineOffset);
    const double dot = s.centerDotSize + border * 2.0;
    const double inner = (innerOffset + s.innerLineLength + border) * 2.0;
    const double outer = (outerOffset + s.outerLineLength + border) * 2.0;
    return std::max({dot, inner, outer}) + 2;
}

std::vector<CrosshairRect> crosshairRects(const CrosshairSpec& s) {
    std::vector<CrosshairRect> out;
    const double size = crosshairImplicitSize(s);
    const int border = s.outline ? s.outlineThickness : 0;
    const Color base = crosshairColor(s);
    const Color borderColor = withOpacity({0, 0, 0, 1}, 1 - (1 - s.outlineOpacity));
    const Color innerColor = withOpacity(base, s.innerLineOpacity);
    const Color outerColor = withOpacity(base, s.outerLineOpacity);
    const int innerOffset = toInt32(s.centerDotSize / 2.0 + 1 + s.innerLineOffset);
    const int outerOffset = toInt32(s.centerDotSize / 2.0 + 1 + s.outerLineOffset);

    // z 0: the centre dot (first child), then horizontal inner lines; z 1:
    // vertical inner lines; z 2/3: the outer lines the same way.
    struct Hair {
        bool visible;
        int index;
        int thickness;
        int offset;
        int length;
        Color color;
    };
    std::vector<Hair> hairs;
    const auto addLines = [&](bool enabled, int thickness, int offset, int length, int vertical, Color color,
                              int parity) {
        for (int index = parity; index < 4; index += 2) {
            const int hairLength = index % 2 == 0 ? length : vertical;
            hairs.push_back({enabled && hairLength > 0, index, thickness, offset, hairLength, color});
        }
    };

    if (s.centerDot) {
        const double dot = s.centerDotSize + border * 2.0;
        const double offset = qtCenterOffset(size, dot);
        out.push_back({{offset, offset, dot, dot}, base, borderColor, border, s.centerDotOpacity});
    }
    addLines(s.innerLines, s.innerLineThickness, innerOffset, s.innerLineLength, s.innerLineVerticalLength,
             innerColor, 0);
    addLines(s.innerLines, s.innerLineThickness, innerOffset, s.innerLineLength, s.innerLineVerticalLength,
             innerColor, 1);
    addLines(s.outerLines, s.outerLineThickness, outerOffset, s.outerLineLength, s.outerLineVerticalLength,
             outerColor, 0);
    addLines(s.outerLines, s.outerLineThickness, outerOffset, s.outerLineLength, s.outerLineVerticalLength,
             outerColor, 1);
    for (const Hair& h : hairs) {
        if (!h.visible) continue;
        const int pixelCorrection = (h.thickness % 2 == 1 && h.index > 1) ? 1 : 0;
        const double height = h.thickness + border * 2.0;
        const Rect r{size / 2 + h.offset - border + pixelCorrection, size / 2 - height / 2, h.length + border * 2.0,
                     height};
        out.push_back({rotateAboutCentre(r, size, h.index), h.color, borderColor, border, 1});
    }
    return out;
}

CrosshairWidget::CrosshairWidget(OverlayEnv& env, OverlayHost& host) : OverlayWidget(env, host, "crosshair") {
    configChanged();
}

OverlayWidget::Traits CrosshairWidget::traits() const {
    Traits t;
    t.fancyBorders = false;
    t.showCenterButton = true;
    t.fixedOpacity = true;
    t.showClickabilityButton = false;
    t.resizable = false;
    return t;
}

void CrosshairWidget::configChanged() {
    const std::string code = env_.config.getString("crosshair.code", "");
    if (code == code_ && size_ > 0) return;
    code_ = code;
    spec_ = parseCrosshairCode(code_);
    size_ = crosshairImplicitSize(spec_);
    requestRedraw();
}

Rect CrosshairWidget::contentItem(const OverlayFrame& frame) const {
    return {frame.content.x + qtCenterOffset(frame.content.w, size_),
            frame.content.y + qtCenterOffset(frame.content.h, size_), size_, size_};
}

void CrosshairWidget::drawContent(cairo_t* cr, const OverlayFrame& frame, bool) {
    const Rect item = contentItem(frame);
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    // Snap in device pixels, as the scene graph rasterizes.
    const auto snapped = [&](const Rect& r) {
        double x0 = item.x + r.x, y0 = item.y + r.y, x1 = item.x + r.right(), y1 = item.y + r.bottom();
        cairo_user_to_device(cr, &x0, &y0);
        cairo_user_to_device(cr, &x1, &y1);
        x0 = snapEdge(x0);
        y0 = snapEdge(y0);
        x1 = snapEdge(x1);
        y1 = snapEdge(y1);
        cairo_device_to_user(cr, &x0, &y0);
        cairo_device_to_user(cr, &x1, &y1);
        return Rect{x0, y0, x1 - x0, y1 - y0};
    };
    for (const CrosshairRect& r : crosshairRects(spec_)) {
        const bool group = r.opacity < 1;
        if (group) cairo_push_group(cr);
        const Rect outer = snapped(r.rect);
        if (r.borderWidth > 0 && r.border.a > 0) {
            // The border ring, then the fill inside it (they do not overlap).
            const double b = r.borderWidth;
            Rect inner = snapped({r.rect.x + b, r.rect.y + b, r.rect.w - 2 * b, r.rect.h - 2 * b});
            if (inner.w < 0 || inner.h < 0) inner = {outer.x + outer.w / 2, outer.y + outer.h / 2, 0, 0};
            setColor(cr, r.border);
            cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
            cairo_rectangle(cr, outer.x, outer.y, outer.w, outer.h);
            if (inner.w > 0 && inner.h > 0) cairo_rectangle(cr, inner.x, inner.y, inner.w, inner.h);
            cairo_fill(cr);
            cairo_set_fill_rule(cr, CAIRO_FILL_RULE_WINDING);
            if (inner.w > 0 && inner.h > 0) {
                setColor(cr, r.fill);
                cairo_rectangle(cr, inner.x, inner.y, inner.w, inner.h);
                cairo_fill(cr);
            }
        } else {
            const double b = r.borderWidth;
            const Rect inner = snapped({r.rect.x + b, r.rect.y + b, r.rect.w - 2 * b, r.rect.h - 2 * b});
            if (inner.w > 0 && inner.h > 0) {
                setColor(cr, r.fill);
                cairo_rectangle(cr, inner.x, inner.y, inner.w, inner.h);
                cairo_fill(cr);
            }
        }
        if (group) {
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, std::isfinite(r.opacity) ? std::clamp(r.opacity, 0.0, 1.0) : 0.0);
        }
    }
    cairo_restore(cr);
}

}  // namespace codenamemeep
