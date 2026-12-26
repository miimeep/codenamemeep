// Cairo/Pango drawing primitives shared by all surfaces.
#pragma once

#include <cairo/cairo.h>

#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "foundation/color.h"
#include "ui/types.h"

typedef struct _PangoLayout PangoLayout;

namespace codenamemeep {

enum class HAlign { Left, Center };

struct CornerRadii {
    double topLeft = 0;
    double topRight = 0;
    double bottomRight = 0;
    double bottomLeft = 0;
};

void setColor(cairo_t* cr, const Color& c);
Color withAlpha(Color c, double factor);
// Rectangle radius, clamped to half the smaller side like QtQuick.
void roundedRect(cairo_t* cr, const Rect& r, double radius);
void roundedRect(cairo_t* cr, const Rect& r, CornerRadii radii);
void fillRounded(cairo_t* cr, const Rect& r, double radius, const Color& c);
void fillRounded(cairo_t* cr, const Rect& r, CornerRadii radii, const Color& c);
// Rectangle { border.width: 1 }: the border is drawn inside the item.
void strokeRoundedBorder(cairo_t* cr, const Rect& r, double radius, const Color& c);
// Approximates StyledRectangularShadow (blur 9, spread 1, offset 0,1).
void drawShadow(cairo_t* cr, const Rect& r, double radius, const Color& shadow, double blur);

// Pango layout for `style`, with the font's default optical size pinned the
// way Qt renders variable fonts. Caller unrefs.
PangoLayout* makeLayout(cairo_t* cr, const std::string& text, const TextStyle& style);

// Emoji are drawn with Twemoji, as in the ii rice, even where fontconfig
// would fall back to Noto Color Emoji first: Twemoji goes in front of Noto in
// every fallback list, and at the end of lists without an emoji font. Text the
// requested font covers (digits, '#', '*') stays in it. Without Twemoji
// installed, nothing changes. Call once, before the first layout.
void preferTwemoji();
// A layout wrapped at `width` (Text.Wrap; Text.WordWrap when `wordOnly`).
// `markup`: the text is Pango markup. Caller unrefs.
PangoLayout* makeWrappedLayout(cairo_t* cr, const std::string& text, const TextStyle& style, double width,
                               bool markup = false, bool wordOnly = false);

// StyledText: vertically centred in `box`; elided on the right when `elide`.
void drawText(cairo_t* cr, const std::string& text, const TextStyle& style, const Rect& box,
              const Color& color, HAlign align, bool elide);

// drawShadow() for a panel that stays put: its edges are kept as four strips
// (a few hundred kilobytes, gone with this object) instead of being drawn as a
// dozen full-height paths in every frame.
class ShadowCache {
public:
    ShadowCache() = default;
    ~ShadowCache() { clear(); }
    ShadowCache(const ShadowCache&) = delete;
    ShadowCache& operator=(const ShadowCache&) = delete;

    // `cr` may be scaled, but not rotated or shifted by part of a pixel.
    void draw(cairo_t* cr, const Rect& r, double radius, const Color& shadow, double blur);
    void clear();

private:
    Rect rect_;
    double radius_ = 0, blur_ = 0, scale_ = 0;
    Color color_;
    Rect core_;  // under the panel: a plain fill
    Rect parts_[4];
    cairo_surface_t* strips_[4] = {};
};

class TextMeasurer;

// Left-aligned text with its baseline where QtQuick Text puts it: the line
// centred in `box`, the baseline at the font's design ascent, rounded.
// drawText() centres Pango's hinted box instead, which can land a pixel lower.
void drawTextOnQtBaseline(cairo_t* cr, const TextMeasurer& measurer, const std::string& text, const TextStyle& style,
                          const Rect& box, const Color& color);

// MaterialSymbol.qml centred in `box`, as Qt places it, turned by `degrees`.
// `fill` between 0 and 1 blends the outlined and the filled glyph.
void drawSymbol(cairo_t* cr, const std::string& name, const Theme& theme, double size, const Rect& box,
                const Color& color, double degrees = 0, double fill = 0);

// Pango metrics on a 1x1 scratch surface.
class TextMeasurer {
public:
    TextMeasurer();
    ~TextMeasurer();
    TextMeasurer(const TextMeasurer&) = delete;
    TextMeasurer& operator=(const TextMeasurer&) = delete;

    TextSize measure(const std::string& text, const TextStyle& style) const;
    TextSize measureWrapped(const std::string& text, const TextStyle& style, double width, bool markup = false,
                            bool wordOnly = false) const;
    // Unrounded logical width (QtQuick Text's implicitWidth is its ceiling).
    double naturalWidth(const std::string& text, const TextStyle& style) const;
    // Qt's line height for the font (QFontMetrics ascent + descent, as the
    // font's own unrounded metrics give it): what QtQuick Text lays lines out by.
    double lineHeight(const TextStyle& style) const;
    // QFontMetricsF::ascent(): the unhinted ascent.
    double ascent(const TextStyle& style) const;
    // Scratch context for layout queries (hit testing text).
    cairo_t* context() const { return cr_; }
    TextMeasure measurer() const;
    // Forgets the remembered sizes (the sidebar closing).
    void forget() const { std::unordered_map<std::string, TextSize>().swap(sizes_); }

private:
    template <class F>
    TextSize cached(char kind, const std::string& text, const TextStyle& style, F compute) const;
    TextSize shape(const std::string& text, const TextStyle& style) const;
    double shapeNaturalWidth(const std::string& text, const TextStyle& style) const;
    mutable std::unordered_map<std::string, TextSize> sizes_;  // bounded (kCachedTexts)

    cairo_surface_t* surface_ = nullptr;
    cairo_t* cr_ = nullptr;
    mutable std::vector<std::pair<std::string, double>> lineHeights_;  // a few styles; bounded
    mutable std::vector<std::pair<std::string, double>> ascents_;      // the same
};

}  // namespace codenamemeep
