// Port of the rice's widgets/shapes library (itself a port of androidx
// graphics-shapes): RoundedPolygon.fromVertices with per-vertex rounding,
// star/circle helpers, customPolygon repetition and normalization. Only what
// the used shapes need; no morphing.
#include "ui/shapes.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <optional>

namespace codenamemeep {
namespace {

constexpr double kDistanceEpsilon = 1e-4;

struct P {
    double x = 0;
    double y = 0;
    P operator+(P o) const { return {x + o.x, y + o.y}; }
    P operator-(P o) const { return {x - o.x, y - o.y}; }
    P operator*(double k) const { return {x * k, y * k}; }
    P operator/(double k) const { return {x / k, y / k}; }
    double dist() const { return std::sqrt(x * x + y * y); }
    P dir() const { return *this / dist(); }
    double dot(P o) const { return x * o.x + y * o.y; }
    P rotate90() const { return {-y, x}; }
    bool clockwise(P o) const { return x * o.y - y * o.x > 0; }
};

P interpolate(P a, P b, double t) {
    return a * (1 - t) + b * t;
}

P directionVector(double x, double y) {
    const double d = std::sqrt(x * x + y * y);
    return {x / d, y / d};
}

struct Rounding {
    double radius = 0;
    double smoothing = 0;
};

using Cubic = ShapeCubic;

Cubic straightLine(double x0, double y0, double x1, double y1) {
    return {x0, y0, x0 + (x1 - x0) / 3, y0 + (y1 - y0) / 3, x0 + (x1 - x0) * 2 / 3, y0 + (y1 - y0) * 2 / 3, x1, y1};
}

Cubic circularArc(double cx, double cy, double x0, double y0, double x1, double y1) {
    const P p0d = directionVector(x0 - cx, y0 - cy);
    const P p1d = directionVector(x1 - cx, y1 - cy);
    const P r0 = p0d.rotate90();
    const P r1 = p1d.rotate90();
    const bool clockwise = r0.dot({x1 - cx, y1 - cy}) >= 0;
    const double cosa = p0d.dot(p1d);
    if (cosa > 0.999) return straightLine(x0, y0, x1, y1);
    const double k = P{x0 - cx, y0 - cy}.dist() * 4 / 3
                   * (std::sqrt(2 * (1 - cosa)) - std::sqrt(1 - cosa * cosa)) / (1 - cosa) * (clockwise ? 1 : -1);
    return {x0, y0, x0 + r0.x * k, y0 + r0.y * k, x1 - r1.x * k, y1 - r1.y * k, x1, y1};
}

bool zeroLength(const Cubic& c) {
    return std::abs(c[0] - c[6]) < kDistanceEpsilon && std::abs(c[1] - c[7]) < kDistanceEpsilon;
}

Cubic reversed(const Cubic& c) {
    return {c[6], c[7], c[4], c[5], c[2], c[3], c[0], c[1]};
}

P pointOnCurve(const Cubic& c, double t) {
    const double u = 1 - t;
    return {c[0] * u * u * u + c[2] * 3 * t * u * u + c[4] * 3 * t * t * u + c[6] * t * t * t,
            c[1] * u * u * u + c[3] * 3 * t * u * u + c[5] * 3 * t * t * u + c[7] * t * t * t};
}

std::pair<Cubic, Cubic> split(const Cubic& c, double t) {
    const double u = 1 - t;
    const P p = pointOnCurve(c, t);
    return {Cubic{c[0], c[1], c[0] * u + c[2] * t, c[1] * u + c[3] * t, c[0] * u * u + c[2] * 2 * u * t + c[4] * t * t,
                  c[1] * u * u + c[3] * 2 * u * t + c[5] * t * t, p.x, p.y},
            Cubic{p.x, p.y, c[2] * u * u + c[4] * 2 * u * t + c[6] * t * t,
                  c[3] * u * u + c[5] * 2 * u * t + c[7] * t * t, c[4] * u + c[6] * t, c[5] * u + c[7] * t, c[6],
                  c[7]}};
}

// RoundedCorner
struct Corner {
    P p0, p1, p2;
    Rounding rounding;
    P d1, d2;
    double cornerRadius = 0;
    double smoothing = 0;
    double cosAngle = 0;
    double sinAngle = 0;
    double expectedRoundCut = 0;

    Corner(P a, P b, P c, Rounding r) : p0(a), p1(b), p2(c), rounding(r) {
        const P v01 = p0 - p1;
        const P v21 = p2 - p1;
        const double d01 = v01.dist();
        const double d21 = v21.dist();
        if (d01 > 0 && d21 > 0) {
            d1 = v01 / d01;
            d2 = v21 / d21;
            cornerRadius = r.radius;
            smoothing = r.smoothing;
            cosAngle = d1.dot(d2);
            sinAngle = std::sqrt(1 - cosAngle * cosAngle);
            expectedRoundCut = sinAngle > 1e-3 ? cornerRadius * (cosAngle + 1) / sinAngle : 0;
        }
    }

    double expectedCut() const { return (1 + smoothing) * expectedRoundCut; }

    double actualSmoothing(double allowedCut) const {
        if (allowedCut > expectedCut()) return smoothing;
        if (allowedCut > expectedRoundCut) {
            return smoothing * (allowedCut - expectedRoundCut) / (expectedCut() - expectedRoundCut);
        }
        return 0;
    }

    static bool lineIntersection(P q0, P e0, P q1, P e1, P& out) {
        const P rotated = e1.rotate90();
        const double den = e0.dot(rotated);
        if (std::abs(den) < kDistanceEpsilon) return false;
        const double num = (q1 - q0).dot(rotated);
        if (std::abs(den) < kDistanceEpsilon * std::abs(num)) return false;
        out = q0 + e0 * (num / den);
        return true;
    }

    static Cubic flanking(double roundCut, double smoothingValue, P corner, P sideStart, P circleIntersection,
                          P otherIntersection, P circleCenter, double radius) {
        const P sideDirection = (sideStart - corner).dir();
        const P curveStart = corner + sideDirection * (roundCut * (1 + smoothingValue));
        const P p = interpolate(circleIntersection, (circleIntersection + otherIntersection) / 2, smoothingValue);
        const P curveEnd = circleCenter + directionVector(p.x - circleCenter.x, p.y - circleCenter.y) * radius;
        const P tangent = (curveEnd - circleCenter).rotate90();
        P anchorEnd;
        if (!lineIntersection(sideStart, sideDirection, curveEnd, tangent, anchorEnd)) anchorEnd = circleIntersection;
        const P anchorStart = (curveStart + anchorEnd * 2) / 3;
        return {curveStart.x, curveStart.y, anchorStart.x, anchorStart.y, anchorEnd.x, anchorEnd.y, curveEnd.x, curveEnd.y};
    }

    std::vector<Cubic> cubics(double allowedCut0, double allowedCut1) const {
        const double allowedCut = std::min(allowedCut0, allowedCut1);
        if (expectedRoundCut < kDistanceEpsilon || allowedCut < kDistanceEpsilon || cornerRadius < kDistanceEpsilon) {
            return {straightLine(p1.x, p1.y, p1.x, p1.y)};
        }
        const double roundCut = std::min(allowedCut, expectedRoundCut);
        const double s0 = actualSmoothing(allowedCut0);
        const double s1 = actualSmoothing(allowedCut1);
        const double r = cornerRadius * roundCut / expectedRoundCut;
        const double centerDistance = std::sqrt(r * r + roundCut * roundCut);
        const P center = p1 + ((d1 + d2) / 2).dir() * centerDistance;
        const P i0 = p1 + d1 * roundCut;
        const P i2 = p1 + d2 * roundCut;
        const Cubic f0 = flanking(roundCut, s0, p1, p0, i0, i2, center, r);
        const Cubic f2 = reversed(flanking(roundCut, s1, p1, p2, i2, i0, center, r));
        return {f0, circularArc(center.x, center.y, f0[6], f0[7], f2[0], f2[1]), f2};
    }
};

struct Polygon {
    std::vector<std::vector<Cubic>> features;
    P center;

    Polygon transformed(const std::function<P(P)>& f) const {
        Polygon out;
        out.center = f(center);
        out.features.reserve(features.size());
        for (const auto& feature : features) {
            std::vector<Cubic> mapped;
            for (const Cubic& c : feature) {
                Cubic m{};
                for (int i = 0; i < 8; i += 2) {
                    const P q = f({c[i], c[i + 1]});
                    m[i] = q.x;
                    m[i + 1] = q.y;
                }
                mapped.push_back(m);
            }
            out.features.push_back(std::move(mapped));
        }
        return out;
    }

    // buildCubicList()
    std::vector<Cubic> cubics() const {
        std::vector<Cubic> result;
        std::optional<Cubic> first;
        std::optional<Cubic> last;
        std::vector<Cubic> splitStart;
        std::vector<Cubic> splitEnd;
        if (!features.empty() && features[0].size() == 3) {
            const auto halves = split(features[0][1], 0.5);
            splitStart = {features[0][0], halves.first};
            splitEnd = {halves.second, features[0][2]};
        }
        for (size_t i = 0; i <= features.size(); ++i) {
            const std::vector<Cubic>* list = nullptr;
            if (i == 0 && !splitEnd.empty()) list = &splitEnd;
            else if (i == features.size()) {
                if (splitStart.empty()) break;
                list = &splitStart;
            } else list = &features[i];
            for (const Cubic& c : *list) {
                if (!zeroLength(c)) {
                    if (last) result.push_back(*last);
                    last = c;
                    if (!first) first = c;
                } else if (last) {
                    (*last)[6] = c[6];
                    (*last)[7] = c[7];
                }
            }
        }
        if (last && first) {
            result.push_back(Cubic{(*last)[0], (*last)[1], (*last)[2], (*last)[3], (*last)[4], (*last)[5], (*first)[0],
                                   (*first)[1]});
        } else {
            result.push_back(Cubic{center.x, center.y, center.x, center.y, center.x, center.y, center.x, center.y});
        }
        return result;
    }

    Polygon normalized() const {
        double minX = std::numeric_limits<double>::max();
        double minY = minX;
        double maxX = -minX;
        double maxY = -minX;
        for (const Cubic& c : cubics()) {  // calculateBounds(approximate = true)
            if (zeroLength(c)) {
                minX = std::min(minX, c[0]);
                maxX = std::max(maxX, c[0]);
                minY = std::min(minY, c[1]);
                maxY = std::max(maxY, c[1]);
                continue;
            }
            for (int i = 0; i < 8; i += 2) {
                minX = std::min(minX, c[i]);
                maxX = std::max(maxX, c[i]);
                minY = std::min(minY, c[i + 1]);
                maxY = std::max(maxY, c[i + 1]);
            }
        }
        const double width = maxX - minX;
        const double height = maxY - minY;
        const double side = std::max(width, height);
        const double offsetX = (side - width) / 2 - minX;
        const double offsetY = (side - height) / 2 - minY;
        return transformed([&](P p) { return P{(p.x + offsetX) / side, (p.y + offsetY) / side}; });
    }
};

Polygon fromVertices(const std::vector<P>& vertices, const std::vector<Rounding>& rounding, P center) {
    const size_t n = vertices.size();
    std::vector<Corner> corners;
    corners.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        corners.emplace_back(vertices[(i + n - 1) % n], vertices[i], vertices[(i + 1) % n], rounding[i]);
    }
    struct Adjust {
        double roundCutRatio;
        double cutRatio;
    };
    std::vector<Adjust> adjusts(n);
    for (size_t ix = 0; ix < n; ++ix) {
        const Corner& a = corners[ix];
        const Corner& b = corners[(ix + 1) % n];
        const double expectedRoundCut = a.expectedRoundCut + b.expectedRoundCut;
        const double expectedCut = a.expectedCut() + b.expectedCut();
        const double sideSize = (vertices[ix] - vertices[(ix + 1) % n]).dist();
        if (expectedRoundCut > sideSize) adjusts[ix] = {sideSize / expectedRoundCut, 0};
        else if (expectedCut > sideSize) {
            adjusts[ix] = {1, (sideSize - expectedRoundCut) / (expectedCut - expectedRoundCut)};
        } else adjusts[ix] = {1, 1};
    }
    std::vector<std::vector<Cubic>> cornerCubics(n);
    for (size_t i = 0; i < n; ++i) {
        double allowed[2];
        for (size_t delta = 0; delta < 2; ++delta) {
            const Adjust& adj = adjusts[(i + n - 1 + delta) % n];
            allowed[delta] = corners[i].expectedRoundCut * adj.roundCutRatio
                           + (corners[i].expectedCut() - corners[i].expectedRoundCut) * adj.cutRatio;
        }
        cornerCubics[i] = corners[i].cubics(allowed[0], allowed[1]);
    }
    Polygon polygon;
    polygon.center = center;
    for (size_t i = 0; i < n; ++i) {
        polygon.features.push_back(cornerCubics[i]);
        const Cubic& end = cornerCubics[i].back();
        const Cubic& next = cornerCubics[(i + 1) % n].front();
        polygon.features.push_back({straightLine(end[6], end[7], next[0], next[1])});
    }
    return polygon;
}

P radial(double radius, double angle) {
    return {std::cos(angle) * radius, std::sin(angle) * radius};
}

Polygon star(int count, double radius, double innerRadius, Rounding rounding) {
    std::vector<P> vertices;
    for (int i = 0; i < count; ++i) {
        vertices.push_back(radial(radius, M_PI / count * 2 * i));
        vertices.push_back(radial(innerRadius, M_PI / count * (2 * i + 1)));
    }
    return fromVertices(vertices, std::vector<Rounding>(vertices.size(), rounding), {0, 0});
}

Polygon circle(int count) {
    const double polygonRadius = 1 / std::cos(M_PI / count);
    std::vector<P> vertices;
    for (int i = 0; i < count; ++i) vertices.push_back(radial(polygonRadius, M_PI / count * 2 * i));
    return fromVertices(vertices, std::vector<Rounding>(vertices.size(), Rounding{1, 0}), {0, 0});
}

struct PointNRound {
    P o;
    Rounding r;
};

P rotateAround(P p, double degrees, P center) {
    const double a = degrees * M_PI / 180;
    const P off = p - center;
    return P{off.x * std::cos(a) - off.y * std::sin(a), off.x * std::sin(a) + off.y * std::cos(a)} + center;
}

// customPolygon(pnr, reps) without mirroring.
Polygon customPolygon(const std::vector<PointNRound>& points, int reps) {
    const P center{0.5, 0.5};
    std::vector<P> vertices;
    std::vector<Rounding> rounding;
    const size_t np = points.size();
    for (size_t i = 0; i < np * reps; ++i) {
        vertices.push_back(rotateAround(points[i % np].o, static_cast<double>(i / np) * 360.0 / reps, center));
        rounding.push_back(points[i % np].r);
    }
    return fromVertices(vertices, rounding, center);
}

// graphics/matrix.js rotateZ + map: x' = cx - sy, y' = sx + cy.
std::function<P(P)> rotation(double degrees) {
    const double r = degrees * M_PI / 180;
    const double c = std::cos(r);
    const double s = std::sin(r);
    return [c, s](P p) { return P{c * p.x - s * p.y, s * p.x + c * p.y}; };
}

Polygon build(MaterialShapeKind kind) {
    const Rounding r15{0.15, 0};
    const Rounding r50{0.5, 0};
    const Rounding r100{1.0, 0};
    switch (kind) {
        case MaterialShapeKind::Bun:
            return customPolygon({{{0.796, 0.500}, {}},
                                  {{0.853, 0.518}, r100},
                                  {{0.992, 0.631}, r100},
                                  {{0.968, 1.000}, r100},
                                  {{0.032, 1 - 0.000}, r100},
                                  {{0.008, 1 - 0.369}, r100},
                                  {{0.147, 1 - 0.482}, r100},
                                  {{0.204, 1 - 0.500}, {}}},
                                 2)
                .normalized();
        case MaterialShapeKind::SoftBurst:
            return customPolygon({{{0.193, 0.277}, {0.053, 0}}, {{0.176, 0.055}, {0.053, 0}}}, 10)
                .transformed(rotation(180))
                .normalized();
        case MaterialShapeKind::Cookie7Sided:
            // Five rotate28th transforms about the origin, then normalized.
            return star(7, 1, 0.75, r50).normalized().transformed(rotation(5 * 360.0 / 28)).normalized();
        case MaterialShapeKind::Cookie9Sided:
            return star(9, 1, 0.8, r50).transformed(rotation(30)).normalized();
        case MaterialShapeKind::Pentagon:
            return customPolygon({{{0.828, 0.970}, {0.169, 0}},
                                  {{0.172, 0.970}, {0.169, 0}},
                                  {{-0.030, 0.365}, {0.164, 0}},
                                  {{0.500, -0.009}, {0.172, 0}},
                                  {{1.030, 0.365}, {0.164, 0}}},
                                 1)
                .normalized();
        case MaterialShapeKind::Pill:
            return customPolygon({{{0.428, -0.001}, {0.426, 0}},
                                  {{0.961, 0.039}, {0.426, 0}},
                                  {{1.001, 0.428}, {}},
                                  {{1.000, 0.609}, r100}},
                                 2)
                .transformed(rotation(180))
                .normalized();
        case MaterialShapeKind::Sunny:
            return star(8, 1, 0.8, r15).transformed(rotation(45)).normalized();
        case MaterialShapeKind::VerySunny:
            return customPolygon({{{0.500, 1.080}, {0.085, 0}}, {{0.358, 0.843}, {0.085, 0}}}, 8)
                .transformed(rotation(-45))
                .normalized();
        case MaterialShapeKind::Cookie4Sided:
            return customPolygon({{{1.237, 1.236}, {0.258, 0}}, {{0.500, 0.918}, {0.233, 0}}}, 4).normalized();
        case MaterialShapeKind::Oval: {
            const auto squash = [](P p) { return P{p.x, p.y * 0.64}; };
            return circle(8).transformed(rotation(-90)).transformed(squash).transformed(rotation(135)).normalized();
        }
        case MaterialShapeKind::Ghostish:
            return customPolygon({{{1.000, 1.140}, {0.254, 0.106}},
                                  {{0.575, 0.906}, {0.253, 0}},
                                  {{0.425, 0.906}, {0.253, 0}},
                                  {{0.000, 1.140}, {0.254, 0.106}},
                                  {{0.000, 0.000}, r100},
                                  {{0.500, 0.000}, r100},
                                  {{1.000, 0.000}, r100}},
                                 1)
                .normalized();
        case MaterialShapeKind::Circle:
            return circle(10).transformed(rotation(45)).normalized();
    }
    return circle(10).normalized();
}

}  // namespace

const std::vector<ShapeCubic>& materialShapeCubics(MaterialShapeKind kind) {
    static std::map<MaterialShapeKind, std::vector<ShapeCubic>> cache;
    auto it = cache.find(kind);
    if (it == cache.end()) it = cache.emplace(kind, build(kind).cubics()).first;
    return it->second;
}

void appendMaterialShape(cairo_t* cr, MaterialShapeKind kind, const Rect& rect, double degrees) {
    const auto& cubics = materialShapeCubics(kind);
    if (cubics.empty()) return;
    const double size = std::min(rect.w, rect.h);
    cairo_save(cr);
    cairo_translate(cr, rect.cx(), rect.cy());
    cairo_rotate(cr, degrees * M_PI / 180);
    cairo_translate(cr, -rect.w / 2, -rect.h / 2);
    cairo_scale(cr, size, size);
    cairo_move_to(cr, cubics[0][0], cubics[0][1]);
    for (const ShapeCubic& c : cubics) cairo_curve_to(cr, c[2], c[3], c[4], c[5], c[6], c[7]);
    cairo_close_path(cr);
    cairo_restore(cr);
}

}  // namespace codenamemeep
