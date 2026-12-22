#include "bar/svgicon.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <utility>

namespace codenamemeep {

namespace {

constexpr double kPi = std::numbers::pi;

// ------------------------------------------------------------ number lexer

struct Lexer {
    const std::string& s;
    size_t i = 0;

    void skipSeparators() {
        while (i < s.size() && (std::isspace(static_cast<unsigned char>(s[i])) || s[i] == ',')) ++i;
    }
    bool atNumber() {
        skipSeparators();
        if (i >= s.size()) return false;
        const char c = s[i];
        return std::isdigit(static_cast<unsigned char>(c)) || c == '-' || c == '+' || c == '.';
    }
    bool number(double& out) {
        if (!atNumber()) return false;
        // strtod accepts "1e-3" and stops at the second '.' of "0.5.5".
        const char* begin = s.c_str() + i;
        char* end = nullptr;
        out = std::strtod(begin, &end);
        if (end == begin) return false;
        i += static_cast<size_t>(end - begin);
        return true;
    }
    // Arc flags may be written without separators: "a1 1 0 011 1".
    bool flag(double& out) {
        skipSeparators();
        if (i < s.size() && (s[i] == '0' || s[i] == '1')) {
            out = s[i] == '1' ? 1 : 0;
            ++i;
            return true;
        }
        return false;
    }
};

std::vector<double> numberList(const std::string& text) {
    std::vector<double> out;
    Lexer lex{text};
    double v = 0;
    while (lex.number(v)) out.push_back(v);
    return out;
}

double lengthValue(const std::string& text, double fallback) {
    if (text.empty()) return fallback;
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    return end == text.c_str() ? fallback : v;
}

// SVG 1.1 F.6.5: endpoint to centre parameterisation.
void arcTo(cairo_t* cr, double x1, double y1, double rx, double ry, double angleDeg, bool largeArc, bool sweep,
           double x2, double y2) {
    if (x1 == x2 && y1 == y2) return;
    rx = std::abs(rx);
    ry = std::abs(ry);
    if (rx == 0 || ry == 0) {
        cairo_line_to(cr, x2, y2);
        return;
    }
    const double phi = angleDeg * kPi / 180.0;
    const double cosPhi = std::cos(phi);
    const double sinPhi = std::sin(phi);
    const double dx = (x1 - x2) / 2.0;
    const double dy = (y1 - y2) / 2.0;
    const double x1p = cosPhi * dx + sinPhi * dy;
    const double y1p = -sinPhi * dx + cosPhi * dy;
    const double lambda = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if (lambda > 1) {
        rx *= std::sqrt(lambda);
        ry *= std::sqrt(lambda);
    }
    const double num = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p;
    const double den = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
    double coef = den == 0 ? 0 : std::sqrt(std::max(0.0, num / den));
    if (largeArc == sweep) coef = -coef;
    const double cxp = coef * rx * y1p / ry;
    const double cyp = -coef * ry * x1p / rx;
    const double cx = cosPhi * cxp - sinPhi * cyp + (x1 + x2) / 2.0;
    const double cy = sinPhi * cxp + cosPhi * cyp + (y1 + y2) / 2.0;
    const double theta1 = std::atan2((y1p - cyp) / ry, (x1p - cxp) / rx);
    double delta = std::atan2((-y1p - cyp) / ry, (-x1p - cxp) / rx) - theta1;
    if (sweep && delta < 0) delta += 2 * kPi;
    if (!sweep && delta > 0) delta -= 2 * kPi;

    cairo_matrix_t saved;
    cairo_get_matrix(cr, &saved);
    cairo_translate(cr, cx, cy);
    cairo_rotate(cr, phi);
    cairo_scale(cr, rx, ry);
    if (sweep) cairo_arc(cr, 0, 0, 1, theta1, theta1 + delta);
    else cairo_arc_negative(cr, 0, 0, 1, theta1, theta1 + delta);
    cairo_set_matrix(cr, &saved);
}

// ------------------------------------------------------------ XML subset

struct Element {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attrs;
    bool selfClosing = false;
    bool closing = false;

    std::string attr(const char* key) const {
        for (const auto& [k, v] : attrs) {
            if (k == key) return v;
        }
        return {};
    }
};

// Returns false at end of input. Skips comments, processing instructions,
// doctypes and CDATA.
bool nextElement(const std::string& s, size_t& pos, Element& out) {
    for (;;) {
        pos = s.find('<', pos);
        if (pos == std::string::npos) return false;
        if (s.compare(pos, 4, "<!--") == 0) {
            const size_t end = s.find("-->", pos + 4);
            if (end == std::string::npos) return false;
            pos = end + 3;
            continue;
        }
        if (s.compare(pos, 9, "<![CDATA[") == 0) {
            const size_t end = s.find("]]>", pos);
            if (end == std::string::npos) return false;
            pos = end + 3;
            continue;
        }
        if (s.compare(pos, 2, "<?") == 0 || s.compare(pos, 2, "<!") == 0) {
            const size_t end = s.find('>', pos);
            if (end == std::string::npos) return false;
            pos = end + 1;
            continue;
        }
        break;
    }
    out = Element{};
    size_t i = pos + 1;
    if (i < s.size() && s[i] == '/') {
        out.closing = true;
        ++i;
    }
    const size_t nameStart = i;
    while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i])) && s[i] != '>' && s[i] != '/') ++i;
    out.name = s.substr(nameStart, i - nameStart);
    for (;;) {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        if (i >= s.size()) return false;
        if (s[i] == '>') {
            ++i;
            break;
        }
        if (s[i] == '/') {
            out.selfClosing = true;
            ++i;
            continue;
        }
        const size_t keyStart = i;
        while (i < s.size() && s[i] != '=' && s[i] != '>' && !std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        std::string key = s.substr(keyStart, i - keyStart);
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        if (i < s.size() && s[i] == '=') {
            ++i;
            while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
            if (i < s.size() && (s[i] == '"' || s[i] == '\'')) {
                const char quote = s[i++];
                const size_t end = s.find(quote, i);
                if (end == std::string::npos) return false;
                out.attrs.emplace_back(std::move(key), s.substr(i, end - i));
                i = end + 1;
                continue;
            }
        }
        if (!key.empty()) out.attrs.emplace_back(std::move(key), std::string{});
    }
    pos = i;
    return true;
}

bool isSkippedContainer(const std::string& name) {
    static const char* const kSkipped[] = {
        "defs", "clipPath", "mask", "linearGradient", "radialGradient", "pattern", "metadata",
        "title", "desc", "style", "symbol", "marker", "filter", "text", "script", "sodipodi:namedview",
    };
    for (const char* skipped : kSkipped) {
        if (name == skipped) return true;
    }
    return name.find(':') != std::string::npos;  // editor namespaces (rdf:, cc:, inkscape:)
}

// ------------------------------------------------------------ styles

struct Style {
    std::string fillPaint = "#000000";  // the fill/stroke values, for renderColored
    std::string strokePaint;
    bool fill = true;
    double fillOpacity = 1;
    bool stroke = false;
    double strokeOpacity = 1;
    double strokeWidth = 1;
    bool evenOdd = false;
    double opacity = 1;  // accumulated group opacity
    bool hidden = false;
    cairo_matrix_t matrix;
};

std::string trim(std::string s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    const size_t b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string{} : s.substr(a, b - a + 1);
}

void applyProperty(Style& style, const std::string& key, const std::string& rawValue) {
    const std::string value = trim(rawValue);
    if (key == "fill") {
        style.fill = value != "none" && value != "transparent";
        style.fillPaint = value;
    } else if (key == "stroke") {
        style.stroke = !value.empty() && value != "none" && value != "transparent";
        style.strokePaint = value;
    }
    else if (key == "fill-opacity") style.fillOpacity = std::clamp(lengthValue(value, 1), 0.0, 1.0);
    else if (key == "stroke-opacity") style.strokeOpacity = std::clamp(lengthValue(value, 1), 0.0, 1.0);
    else if (key == "stroke-width") style.strokeWidth = lengthValue(value, 1);
    else if (key == "fill-rule") style.evenOdd = value == "evenodd";
    else if (key == "opacity") style.opacity *= std::clamp(lengthValue(value, 1), 0.0, 1.0);
    else if (key == "display") style.hidden = style.hidden || value == "none";
    else if (key == "visibility") style.hidden = value == "hidden" || value == "collapse";
}

void applyTransform(cairo_matrix_t& matrix, const std::string& text) {
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t open = text.find('(', pos);
        if (open == std::string::npos) break;
        const size_t close = text.find(')', open);
        if (close == std::string::npos) break;
        const std::string name = trim(text.substr(pos, open - pos));
        const std::vector<double> a = numberList(text.substr(open + 1, close - open - 1));
        cairo_matrix_t m;
        cairo_matrix_init_identity(&m);
        if (name == "matrix" && a.size() == 6) {
            cairo_matrix_init(&m, a[0], a[1], a[2], a[3], a[4], a[5]);
        } else if (name == "translate" && !a.empty()) {
            cairo_matrix_init_translate(&m, a[0], a.size() > 1 ? a[1] : 0);
        } else if (name == "scale" && !a.empty()) {
            cairo_matrix_init_scale(&m, a[0], a.size() > 1 ? a[1] : a[0]);
        } else if (name == "rotate" && !a.empty()) {
            const double r = a[0] * kPi / 180.0;
            if (a.size() >= 3) {
                cairo_matrix_init_translate(&m, a[1], a[2]);
                cairo_matrix_rotate(&m, r);
                cairo_matrix_translate(&m, -a[1], -a[2]);
            } else {
                cairo_matrix_init_rotate(&m, r);
            }
        } else if (name == "skewX" && !a.empty()) {
            cairo_matrix_init(&m, 1, 0, std::tan(a[0] * kPi / 180.0), 1, 0, 0);
        } else if (name == "skewY" && !a.empty()) {
            cairo_matrix_init(&m, 1, std::tan(a[0] * kPi / 180.0), 0, 1, 0, 0);
        }
        // New transforms apply innermost: point' = parent * m * point.
        cairo_matrix_t result;
        cairo_matrix_multiply(&result, &m, &matrix);
        matrix = result;
        pos = close + 1;
        while (pos < text.size() && (std::isspace(static_cast<unsigned char>(text[pos])) || text[pos] == ',')) ++pos;
    }
}

Style childStyle(const Style& parent, const Element& e) {
    Style style = parent;
    style.opacity = parent.opacity;
    for (const auto& [key, value] : e.attrs) {
        if (key != "style" && key != "transform") applyProperty(style, key, value);
    }
    // The style attribute wins over presentation attributes.
    const std::string css = e.attr("style");
    size_t pos = 0;
    while (pos < css.size()) {
        size_t end = css.find(';', pos);
        if (end == std::string::npos) end = css.size();
        const std::string decl = css.substr(pos, end - pos);
        const size_t colon = decl.find(':');
        if (colon != std::string::npos) applyProperty(style, trim(decl.substr(0, colon)), decl.substr(colon + 1));
        pos = end + 1;
    }
    const std::string transform = e.attr("transform");
    if (!transform.empty()) applyTransform(style.matrix, transform);
    return style;
}

// ------------------------------------------------------------ paints

struct GradientStop {
    double offset = 0;
    double r = 0, g = 0, b = 0, a = 1;
};

struct Gradient {
    bool radial = false;
    std::vector<std::pair<std::string, std::string>> attrs;  // own attributes
    std::vector<GradientStop> stops;
    std::string href;
};

// #rgb, #rrggbb, rgb(r, g, b) and a few names. False when not a colour.
bool parseColor(const std::string& text, double& r, double& g, double& b) {
    const std::string v = trim(text);
    const auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    if (!v.empty() && v[0] == '#') {
        int d[6] = {0};
        const size_t n = v.size() - 1;
        if (n != 3 && n != 6) return false;
        for (size_t i = 0; i < n; ++i) {
            d[i] = hex(v[i + 1]);
            if (d[i] < 0) return false;
        }
        if (n == 3) {
            r = d[0] * 17 / 255.0;
            g = d[1] * 17 / 255.0;
            b = d[2] * 17 / 255.0;
        } else {
            r = (d[0] * 16 + d[1]) / 255.0;
            g = (d[2] * 16 + d[3]) / 255.0;
            b = (d[4] * 16 + d[5]) / 255.0;
        }
        return true;
    }
    if (v.rfind("rgb(", 0) == 0) {
        const std::vector<double> n = numberList(v.substr(4));
        if (n.size() < 3) return false;
        r = std::clamp(n[0] / 255.0, 0.0, 1.0);
        g = std::clamp(n[1] / 255.0, 0.0, 1.0);
        b = std::clamp(n[2] / 255.0, 0.0, 1.0);
        return true;
    }
    static const std::pair<const char*, unsigned> kNames[] = {
        {"black", 0x000000}, {"white", 0xffffff}, {"red", 0xff0000}, {"green", 0x008000}, {"blue", 0x0000ff},
        {"gray", 0x808080},  {"grey", 0x808080},  {"yellow", 0xffff00}, {"orange", 0xffa500},
    };
    for (const auto& [name, rgb] : kNames) {
        if (v == name) {
            r = ((rgb >> 16) & 0xff) / 255.0;
            g = ((rgb >> 8) & 0xff) / 255.0;
            b = (rgb & 0xff) / 255.0;
            return true;
        }
    }
    return false;
}

// The <linearGradient>s and <radialGradient>s of the document, by id.
std::vector<std::pair<std::string, Gradient>> collectGradients(const std::string& text);

const Gradient* findGradient(const std::vector<std::pair<std::string, Gradient>>& all, const std::string& id) {
    for (const auto& [key, g] : all) {
        if (key == id) return &g;
    }
    return nullptr;
}

// An attribute of the gradient or of the one it references (xlink:href).
std::string gradientAttr(const std::vector<std::pair<std::string, Gradient>>& all, const Gradient* g, const char* key) {
    for (int depth = 0; g && depth < 8; ++depth) {
        for (const auto& [k, v] : g->attrs) {
            if (k == key) return v;
        }
        g = g->href.empty() ? nullptr : findGradient(all, g->href);
    }
    return {};
}

const std::vector<GradientStop>* gradientStops(const std::vector<std::pair<std::string, Gradient>>& all,
                                               const Gradient* g) {
    for (int depth = 0; g && depth < 8; ++depth) {
        if (!g->stops.empty()) return &g->stops;
        g = g->href.empty() ? nullptr : findGradient(all, g->href);
    }
    return nullptr;
}

// The paint for a fill/stroke value, in the root coordinates the shapes are
// stored in. `matrix`: the element's user space; `bbox`: its path extents in
// that space (objectBoundingBox units). nullptr: currentColor or nothing.
cairo_pattern_t* makePaint(const std::string& value, double alpha, const cairo_matrix_t& matrix, const double bbox[4],
                           const std::vector<std::pair<std::string, Gradient>>& gradients) {
    const std::string v = trim(value);
    double r = 0, g = 0, b = 0;
    if (v.empty() || v == "currentColor") return nullptr;
    if (parseColor(v, r, g, b)) return cairo_pattern_create_rgba(r, g, b, alpha);
    if (v.rfind("url(", 0) != 0) return cairo_pattern_create_rgba(0, 0, 0, alpha);
    const size_t hash = v.find('#');
    const size_t close = v.find(')');
    if (hash == std::string::npos || close == std::string::npos || close < hash) return nullptr;
    const Gradient* grad = findGradient(gradients, v.substr(hash + 1, close - hash - 1));
    const std::vector<GradientStop>* stops = gradientStops(gradients, grad);
    if (!grad || !stops || stops->empty()) return nullptr;
    const auto attr = [&](const char* key, double fallback) {
        const std::string s = gradientAttr(gradients, grad, key);
        if (s.empty()) return fallback;
        const double n = lengthValue(s, fallback);
        return s.back() == '%' ? n / 100 : n;
    };
    const bool userSpace = gradientAttr(gradients, grad, "gradientUnits") == "userSpaceOnUse";
    cairo_pattern_t* pattern = nullptr;
    if (grad->radial) {
        const double cx = attr("cx", 0.5), cy = attr("cy", 0.5), rr = attr("r", 0.5);
        const double fx = attr("fx", cx), fy = attr("fy", cy);
        pattern = cairo_pattern_create_radial(fx, fy, 0, cx, cy, rr);
    } else {
        pattern = cairo_pattern_create_linear(attr("x1", 0), attr("y1", 0), attr("x2", 1), attr("y2", 0));
    }
    for (const GradientStop& s : *stops) {
        cairo_pattern_add_color_stop_rgba(pattern, s.offset, s.r, s.g, s.b, s.a * alpha);
    }
    // Gradient space -> (gradientTransform) -> units -> element space -> root.
    cairo_matrix_t m;
    cairo_matrix_init_identity(&m);
    applyTransform(m, gradientAttr(gradients, grad, "gradientTransform"));
    if (!userSpace) {
        cairo_matrix_t box;
        cairo_matrix_init(&box, std::max(1e-9, bbox[2]), 0, 0, std::max(1e-9, bbox[3]), bbox[0], bbox[1]);
        cairo_matrix_t t;
        cairo_matrix_multiply(&t, &m, &box);
        m = t;
    }
    cairo_matrix_t total;
    cairo_matrix_multiply(&total, &m, &matrix);
    if (cairo_matrix_invert(&total) == CAIRO_STATUS_SUCCESS) cairo_pattern_set_matrix(pattern, &total);
    return pattern;
}

std::vector<std::pair<std::string, Gradient>> collectGradients(const std::string& text) {
    std::vector<std::pair<std::string, Gradient>> out;
    size_t pos = 0;
    Element e;
    Gradient* open = nullptr;
    while (nextElement(text, pos, e) && out.size() < 64) {
        const bool isGradient = e.name == "linearGradient" || e.name == "radialGradient";
        if (e.closing) {
            if (isGradient) open = nullptr;
            continue;
        }
        if (isGradient) {
            Gradient g;
            g.radial = e.name == "radialGradient";
            for (const auto& [k, v] : e.attrs) {
                if (k == "xlink:href" || k == "href") g.href = v.rfind('#', 0) == 0 ? v.substr(1) : v;
                else g.attrs.emplace_back(k, v);
            }
            out.emplace_back(e.attr("id"), std::move(g));
            open = e.selfClosing ? nullptr : &out.back().second;
            continue;
        }
        if (open && e.name == "stop") {
            GradientStop s;
            const std::string offset = e.attr("offset");
            s.offset = std::clamp(lengthValue(offset, 0) / (!offset.empty() && offset.back() == '%' ? 100 : 1), 0.0, 1.0);
            std::string color = e.attr("stop-color");
            double opacity = e.attr("stop-opacity").empty() ? 1 : lengthValue(e.attr("stop-opacity"), 1);
            const std::string css = e.attr("style");
            size_t p = 0;
            while (p < css.size()) {
                size_t end = css.find(';', p);
                if (end == std::string::npos) end = css.size();
                const std::string decl = css.substr(p, end - p);
                const size_t colon = decl.find(':');
                if (colon != std::string::npos) {
                    const std::string key = trim(decl.substr(0, colon));
                    const std::string value = trim(decl.substr(colon + 1));
                    if (key == "stop-color") color = value;
                    else if (key == "stop-opacity") opacity = lengthValue(value, 1);
                }
                p = end + 1;
            }
            if (!parseColor(color.empty() ? "#000000" : color, s.r, s.g, s.b)) s.r = s.g = s.b = 0;
            s.a = std::clamp(opacity, 0.0, 1.0);
            open->stops.push_back(s);
        }
    }
    return out;
}

// Builds the element's geometry into the current path. Returns false when
// the element draws nothing.
bool buildShape(cairo_t* cr, const Element& e) {
    const auto num = [&](const char* key, double fallback = 0) { return lengthValue(e.attr(key), fallback); };
    if (e.name == "path") {
        return SvgIcon::appendPathData(cr, e.attr("d"));
    }
    if (e.name == "rect") {
        const double x = num("x"), y = num("y"), w = num("width"), h = num("height");
        if (w <= 0 || h <= 0) return false;
        double rx = num("rx", -1), ry = num("ry", -1);
        if (rx < 0) rx = ry;
        if (ry < 0) ry = rx;
        rx = std::clamp(rx, 0.0, w / 2);
        ry = std::clamp(ry, 0.0, h / 2);
        if (rx <= 0 || ry <= 0) {
            cairo_rectangle(cr, x, y, w, h);
            return true;
        }
        cairo_new_sub_path(cr);
        cairo_matrix_t saved;
        const auto corner = [&](double cx, double cy, double from) {
            cairo_get_matrix(cr, &saved);
            cairo_translate(cr, cx, cy);
            cairo_scale(cr, rx, ry);
            cairo_arc(cr, 0, 0, 1, from, from + kPi / 2);
            cairo_set_matrix(cr, &saved);
        };
        corner(x + w - rx, y + ry, -kPi / 2);
        corner(x + w - rx, y + h - ry, 0);
        corner(x + rx, y + h - ry, kPi / 2);
        corner(x + rx, y + ry, kPi);
        cairo_close_path(cr);
        return true;
    }
    if (e.name == "circle" || e.name == "ellipse") {
        const double cx = num("cx"), cy = num("cy");
        const double rx = e.name == "circle" ? num("r") : num("rx");
        const double ry = e.name == "circle" ? rx : num("ry");
        if (rx <= 0 || ry <= 0) return false;
        cairo_matrix_t saved;
        cairo_get_matrix(cr, &saved);
        cairo_new_sub_path(cr);
        cairo_translate(cr, cx, cy);
        cairo_scale(cr, rx, ry);
        cairo_arc(cr, 0, 0, 1, 0, 2 * kPi);
        cairo_set_matrix(cr, &saved);
        cairo_close_path(cr);
        return true;
    }
    if (e.name == "polygon" || e.name == "polyline" || e.name == "line") {
        std::vector<double> p = e.name == "line"
            ? std::vector<double>{num("x1"), num("y1"), num("x2"), num("y2")}
            : numberList(e.attr("points"));
        if (p.size() < 4) return false;
        cairo_move_to(cr, p[0], p[1]);
        for (size_t i = 2; i + 1 < p.size(); i += 2) cairo_line_to(cr, p[i], p[i + 1]);
        if (e.name == "polygon") cairo_close_path(cr);
        return true;
    }
    return false;
}

}  // namespace

// ------------------------------------------------------------ SvgIcon

SvgIcon::~SvgIcon() {
    clear();
}

SvgIcon::SvgIcon(SvgIcon&& other) noexcept {
    *this = std::move(other);
}

SvgIcon& SvgIcon::operator=(SvgIcon&& other) noexcept {
    if (this != &other) {
        clear();
        shapes_ = std::move(other.shapes_);
        other.shapes_.clear();
        viewX_ = other.viewX_;
        viewY_ = other.viewY_;
        viewW_ = other.viewW_;
        viewH_ = other.viewH_;
    }
    return *this;
}

void SvgIcon::clear() {
    for (Shape& shape : shapes_) {
        if (shape.path) cairo_path_destroy(shape.path);
        if (shape.fillPaint) cairo_pattern_destroy(shape.fillPaint);
        if (shape.strokePaint) cairo_pattern_destroy(shape.strokePaint);
    }
    shapes_.clear();
}

bool SvgIcon::appendPathData(cairo_t* cr, const std::string& d) {
    Lexer lex{d};
    double cx = 0, cy = 0;          // current point
    double sx = 0, sy = 0;          // subpath start
    double lastCtrlX = 0, lastCtrlY = 0;
    char lastCmd = 0;
    char cmd = 0;
    bool any = false;
    for (;;) {
        lex.skipSeparators();
        if (lex.i >= d.size()) break;
        const char c = d[lex.i];
        if (std::isalpha(static_cast<unsigned char>(c))) {
            cmd = c;
            ++lex.i;
        } else if (cmd == 0) {
            return any;
        } else if (cmd == 'M') {
            cmd = 'L';  // implicit lineto after moveto
        } else if (cmd == 'm') {
            cmd = 'l';
        }
        const bool rel = std::islower(static_cast<unsigned char>(cmd));
        const char up = static_cast<char>(std::toupper(static_cast<unsigned char>(cmd)));
        const double ox = rel ? cx : 0;
        const double oy = rel ? cy : 0;
        double a[7];
        const auto read = [&](int n) {
            for (int k = 0; k < n; ++k) {
                if (!lex.number(a[k])) return false;
            }
            return true;
        };
        bool ok = true;
        switch (up) {
            case 'Z':
                cairo_close_path(cr);
                cx = sx;
                cy = sy;
                break;
            case 'M':
                if (!(ok = read(2))) break;
                cx = ox + a[0];
                cy = oy + a[1];
                sx = cx;
                sy = cy;
                cairo_move_to(cr, cx, cy);
                break;
            case 'L':
                if (!(ok = read(2))) break;
                cx = ox + a[0];
                cy = oy + a[1];
                cairo_line_to(cr, cx, cy);
                break;
            case 'H':
                if (!(ok = read(1))) break;
                cx = ox + a[0];
                cairo_line_to(cr, cx, cy);
                break;
            case 'V':
                if (!(ok = read(1))) break;
                cy = oy + a[0];
                cairo_line_to(cr, cx, cy);
                break;
            case 'C':
                if (!(ok = read(6))) break;
                cairo_curve_to(cr, ox + a[0], oy + a[1], ox + a[2], oy + a[3], ox + a[4], oy + a[5]);
                lastCtrlX = ox + a[2];
                lastCtrlY = oy + a[3];
                cx = ox + a[4];
                cy = oy + a[5];
                break;
            case 'S': {
                if (!(ok = read(4))) break;
                const bool smooth = lastCmd == 'C' || lastCmd == 'S';
                const double c1x = smooth ? 2 * cx - lastCtrlX : cx;
                const double c1y = smooth ? 2 * cy - lastCtrlY : cy;
                cairo_curve_to(cr, c1x, c1y, ox + a[0], oy + a[1], ox + a[2], oy + a[3]);
                lastCtrlX = ox + a[0];
                lastCtrlY = oy + a[1];
                cx = ox + a[2];
                cy = oy + a[3];
                break;
            }
            case 'Q':
            case 'T': {
                double qx, qy, ex, ey;
                if (up == 'Q') {
                    if (!(ok = read(4))) break;
                    qx = ox + a[0];
                    qy = oy + a[1];
                    ex = ox + a[2];
                    ey = oy + a[3];
                } else {
                    if (!(ok = read(2))) break;
                    const bool smooth = lastCmd == 'Q' || lastCmd == 'T';
                    qx = smooth ? 2 * cx - lastCtrlX : cx;
                    qy = smooth ? 2 * cy - lastCtrlY : cy;
                    ex = ox + a[0];
                    ey = oy + a[1];
                }
                // Quadratic to cubic.
                cairo_curve_to(cr, cx + 2.0 / 3.0 * (qx - cx), cy + 2.0 / 3.0 * (qy - cy),
                               ex + 2.0 / 3.0 * (qx - ex), ey + 2.0 / 3.0 * (qy - ey), ex, ey);
                lastCtrlX = qx;
                lastCtrlY = qy;
                cx = ex;
                cy = ey;
                break;
            }
            case 'A': {
                double rx, ry, rot, large, sweep, x, y;
                ok = lex.number(rx) && lex.number(ry) && lex.number(rot) && lex.flag(large) && lex.flag(sweep)
                  && lex.number(x) && lex.number(y);
                if (!ok) break;
                if (!cairo_has_current_point(cr)) cairo_move_to(cr, cx, cy);
                arcTo(cr, cx, cy, rx, ry, rot, large != 0, sweep != 0, ox + x, oy + y);
                cx = ox + x;
                cy = oy + y;
                break;
            }
            default:
                return any;
        }
        if (!ok) return any;  // per spec, render up to the first error
        any = true;
        lastCmd = up;
    }
    return any;
}

bool SvgIcon::parse(const std::string& text) {
    clear();
    viewX_ = viewY_ = viewW_ = viewH_ = 0;

    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_A8, 1, 1);
    cairo_t* cr = cairo_create(surface);

    const auto gradients = collectGradients(text);
    std::vector<Style> stack;
    Style root;
    cairo_matrix_init_identity(&root.matrix);
    stack.push_back(root);
    int skipDepth = 0;
    bool sawSvg = false;

    size_t pos = 0;
    Element e;
    while (nextElement(text, pos, e)) {
        if (e.closing) {
            if (skipDepth > 0) --skipDepth;
            else if (stack.size() > 1) stack.pop_back();
            continue;
        }
        if (skipDepth > 0 || isSkippedContainer(e.name)) {
            if (!e.selfClosing) ++skipDepth;
            continue;
        }
        const Style style = childStyle(stack.back(), e);
        if (e.name == "svg" && !sawSvg) {
            sawSvg = true;
            const std::vector<double> vb = numberList(e.attr("viewBox"));
            if (vb.size() == 4 && vb[2] > 0 && vb[3] > 0) {
                viewX_ = vb[0];
                viewY_ = vb[1];
                viewW_ = vb[2];
                viewH_ = vb[3];
            } else {
                viewW_ = lengthValue(e.attr("width"), 16);
                viewH_ = lengthValue(e.attr("height"), 16);
            }
        } else if (!style.hidden && (style.fill || style.stroke)) {
            cairo_new_path(cr);
            cairo_set_matrix(cr, &style.matrix);
            if (buildShape(cr, e)) {
                double bbox[4];
                double x2 = 0, y2 = 0;
                cairo_path_extents(cr, &bbox[0], &bbox[1], &x2, &y2);
                bbox[2] = x2 - bbox[0];
                bbox[3] = y2 - bbox[1];
                cairo_identity_matrix(cr);
                Shape shape;
                shape.path = cairo_copy_path(cr);
                shape.evenOdd = style.evenOdd;
                shape.fillAlpha = style.fill ? style.fillOpacity * style.opacity : 0;
                if (style.stroke) {
                    const double det = std::abs(style.matrix.xx * style.matrix.yy - style.matrix.xy * style.matrix.yx);
                    shape.strokeAlpha = style.strokeOpacity * style.opacity;
                    shape.strokeWidth = style.strokeWidth * std::sqrt(det);
                }
                if (shape.path->status == CAIRO_STATUS_SUCCESS) {
                    if (shape.fillAlpha > 0) {
                        shape.fillPaint = makePaint(style.fillPaint, shape.fillAlpha, style.matrix, bbox, gradients);
                    }
                    if (shape.strokeAlpha > 0) {
                        shape.strokePaint = makePaint(style.strokePaint, shape.strokeAlpha, style.matrix, bbox, gradients);
                    }
                    shapes_.push_back(shape);
                } else {
                    cairo_path_destroy(shape.path);
                }
            }
        }
        if (!e.selfClosing) stack.push_back(style);
    }

    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    return sawSvg && viewW_ > 0 && viewH_ > 0 && !shapes_.empty();
}

void SvgIcon::render(cairo_t* cr, double x, double y, double w, double h) const {
    if (shapes_.empty() || viewW_ <= 0 || viewH_ <= 0 || w <= 0 || h <= 0) return;
    const double scale = std::min(w / viewW_, h / viewH_);
    cairo_pattern_t* source = cairo_pattern_reference(cairo_get_source(cr));
    cairo_save(cr);
    cairo_push_group_with_content(cr, CAIRO_CONTENT_ALPHA);
    cairo_translate(cr, x + (w - viewW_ * scale) / 2.0, y + (h - viewH_ * scale) / 2.0);
    cairo_scale(cr, scale, scale);
    cairo_translate(cr, -viewX_, -viewY_);
    for (const Shape& shape : shapes_) {
        cairo_new_path(cr);
        cairo_append_path(cr, shape.path);
        if (shape.fillAlpha > 0) {
            cairo_set_fill_rule(cr, shape.evenOdd ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING);
            cairo_set_source_rgba(cr, 0, 0, 0, shape.fillAlpha);
            cairo_fill_preserve(cr);
        }
        if (shape.strokeAlpha > 0 && shape.strokeWidth > 0) {
            cairo_set_source_rgba(cr, 0, 0, 0, shape.strokeAlpha);
            cairo_set_line_width(cr, shape.strokeWidth);
            cairo_stroke_preserve(cr);
        }
    }
    cairo_new_path(cr);
    cairo_pattern_t* mask = cairo_pop_group(cr);
    cairo_restore(cr);
    cairo_set_source(cr, source);
    cairo_mask(cr, mask);
    cairo_pattern_destroy(mask);
    cairo_pattern_destroy(source);
}

void SvgIcon::renderColored(cairo_t* cr, double x, double y, double w, double h, double opacity) const {
    if (shapes_.empty() || viewW_ <= 0 || viewH_ <= 0 || w <= 0 || h <= 0) return;
    const double scale = std::min(w / viewW_, h / viewH_);
    cairo_pattern_t* source = cairo_pattern_reference(cairo_get_source(cr));
    cairo_save(cr);
    cairo_push_group(cr);
    cairo_translate(cr, x + (w - viewW_ * scale) / 2.0, y + (h - viewH_ * scale) / 2.0);
    cairo_scale(cr, scale, scale);
    cairo_translate(cr, -viewX_, -viewY_);
    for (const Shape& shape : shapes_) {
        cairo_new_path(cr);
        cairo_append_path(cr, shape.path);
        if (shape.fillAlpha > 0) {
            cairo_set_fill_rule(cr, shape.evenOdd ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING);
            if (shape.fillPaint) cairo_set_source(cr, shape.fillPaint);
            else cairo_set_source(cr, source);
            cairo_fill_preserve(cr);
        }
        if (shape.strokeAlpha > 0 && shape.strokeWidth > 0) {
            if (shape.strokePaint) cairo_set_source(cr, shape.strokePaint);
            else cairo_set_source(cr, source);
            cairo_set_line_width(cr, shape.strokeWidth);
            cairo_stroke_preserve(cr);
        }
    }
    cairo_new_path(cr);
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, opacity);
    cairo_restore(cr);
    cairo_pattern_destroy(source);
}

}  // namespace codenamemeep
