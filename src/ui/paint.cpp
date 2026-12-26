#include "ui/paint.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <sstream>

#include <fontconfig/fontconfig.h>
#include <hb-ot.h>
#include <pango/pangocairo.h>

namespace codenamemeep {

namespace {

constexpr double kPi = std::numbers::pi;

// The font's default optical size, or a negative value without an opsz axis.
// Bounded: one entry per font family in the theme.
double defaultOpticalSize(PangoContext* context, const std::string& family) {
    static std::map<std::string, double> cache;
    if (const auto it = cache.find(family); it != cache.end()) return it->second;
    double value = -1;
    PangoFontDescription* desc = pango_font_description_new();
    pango_font_description_set_family(desc, family.c_str());
    pango_font_description_set_absolute_size(desc, 16 * PANGO_SCALE);
    if (PangoFont* font = pango_context_load_font(context, desc)) {
        if (hb_font_t* hb = pango_font_get_hb_font(font)) {
            hb_ot_var_axis_info_t info;
            if (hb_ot_var_find_axis_info(hb_font_get_face(hb), HB_OT_TAG_VAR_AXIS_OPTICAL_SIZE, &info)) {
                value = info.default_value;
            }
        }
        g_object_unref(font);
    }
    pango_font_description_free(desc);
    cache[family] = value;
    return value;
}

}  // namespace

void setColor(cairo_t* cr, const Color& c) {
    cairo_set_source_rgba(cr, c.r, c.g, c.b, c.a);
}

Color withAlpha(Color c, double factor) {
    c.a *= factor;
    return c;
}

void roundedRect(cairo_t* cr, const Rect& r, CornerRadii radii) {
    const double limit = std::min(r.w, r.h) / 2.0;
    const auto clampR = [limit](double v) { return std::clamp(v, 0.0, std::max(0.0, limit)); };
    const double tl = clampR(radii.topLeft), tr = clampR(radii.topRight);
    const double br = clampR(radii.bottomRight), bl = clampR(radii.bottomLeft);
    cairo_new_sub_path(cr);
    if (tr > 0) cairo_arc(cr, r.x + r.w - tr, r.y + tr, tr, -kPi / 2, 0);
    else cairo_move_to(cr, r.x + r.w, r.y);
    if (br > 0) cairo_arc(cr, r.x + r.w - br, r.y + r.h - br, br, 0, kPi / 2);
    else cairo_line_to(cr, r.x + r.w, r.y + r.h);
    if (bl > 0) cairo_arc(cr, r.x + bl, r.y + r.h - bl, bl, kPi / 2, kPi);
    else cairo_line_to(cr, r.x, r.y + r.h);
    if (tl > 0) cairo_arc(cr, r.x + tl, r.y + tl, tl, kPi, 1.5 * kPi);
    else cairo_line_to(cr, r.x, r.y);
    cairo_close_path(cr);
}

void fillRounded(cairo_t* cr, const Rect& r, CornerRadii radii, const Color& c) {
    if (r.w <= 0 || r.h <= 0 || c.a <= 0) return;
    cairo_new_path(cr);
    roundedRect(cr, r, radii);
    setColor(cr, c);
    cairo_fill(cr);
}

void strokeRoundedBorder(cairo_t* cr, const Rect& r, double radius, const Color& c) {
    if (r.w <= 1 || r.h <= 1 || c.a <= 0) return;
    cairo_new_path(cr);
    roundedRect(cr, {r.x + 0.5, r.y + 0.5, r.w - 1, r.h - 1}, radius - 0.5);
    setColor(cr, c);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
}

void roundedRect(cairo_t* cr, const Rect& r, double radius) {
    const double rad = std::clamp(radius, 0.0, std::min(r.w, r.h) / 2.0);
    cairo_new_sub_path(cr);
    if (rad <= 0) {
        cairo_rectangle(cr, r.x, r.y, r.w, r.h);
        return;
    }
    cairo_arc(cr, r.x + r.w - rad, r.y + rad, rad, -kPi / 2, 0);
    cairo_arc(cr, r.x + r.w - rad, r.y + r.h - rad, rad, 0, kPi / 2);
    cairo_arc(cr, r.x + rad, r.y + r.h - rad, rad, kPi / 2, kPi);
    cairo_arc(cr, r.x + rad, r.y + rad, rad, kPi, 1.5 * kPi);
    cairo_close_path(cr);
}

void fillRounded(cairo_t* cr, const Rect& r, double radius, const Color& c) {
    if (r.w <= 0 || r.h <= 0 || c.a <= 0) return;
    cairo_new_path(cr);
    roundedRect(cr, r, radius);
    setColor(cr, c);
    cairo_fill(cr);
}

void preferTwemoji() {
    static const char kRules[] =
        "<?xml version=\"1.0\"?><!DOCTYPE fontconfig SYSTEM \"fonts.dtd\"><fontconfig>"
        "<match target=\"pattern\"><test name=\"family\" compare=\"eq\"><string>Noto Color Emoji</string></test>"
        "<edit name=\"family\" mode=\"prepend\" binding=\"strong\"><string>Twemoji</string></edit></match>"
        "<match target=\"pattern\">"
        "<edit name=\"family\" mode=\"append_last\" binding=\"weak\"><string>Twemoji</string></edit></match>"
        "</fontconfig>";
    if (!FcInit()) return;
    FcConfig* config = FcConfigGetCurrent();
    FcConfigParseAndLoadFromMemory(config, reinterpret_cast<const FcChar8*>(kRules), FcTrue);
}

PangoLayout* makeLayout(cairo_t* cr, const std::string& text, const TextStyle& style) {
    PangoLayout* layout = pango_cairo_create_layout(cr);
    PangoFontDescription* desc = pango_font_description_new();
    pango_font_description_set_family(desc, style.family.c_str());
    pango_font_description_set_absolute_size(desc, style.pixelSize * PANGO_SCALE);
    if (style.weight > 0) pango_font_description_set_weight(desc, static_cast<PangoWeight>(std::clamp(style.weight, 100, 1000)));
    // Pango derives `opsz` from the point size; Qt renders the font's default
    // instance unless the QML sets the axis (MaterialSymbol does). Pin the
    // default so text widths match the QML bar.
    std::string variations = style.variations;
    if (variations.find("opsz") == std::string::npos) {
        const double opsz = defaultOpticalSize(pango_layout_get_context(layout), style.family);
        if (opsz > 0) {
            std::ostringstream axis;
            axis << (variations.empty() ? "" : ",") << "opsz=" << opsz;
            variations += axis.str();
        }
    }
    if (!variations.empty()) pango_font_description_set_variations(desc, variations.c_str());
    pango_layout_set_font_description(layout, desc);
    pango_font_description_free(desc);
    pango_layout_set_text(layout, text.c_str(), -1);
    return layout;
}

PangoLayout* makeWrappedLayout(cairo_t* cr, const std::string& text, const TextStyle& style, double width,
                               bool markup, bool wordOnly) {
    PangoLayout* layout = makeLayout(cr, markup ? std::string{} : text, style);
    if (markup) pango_layout_set_markup(layout, text.c_str(), -1);
    pango_layout_set_width(layout, static_cast<int>(std::max(1.0, width) * PANGO_SCALE));
    pango_layout_set_wrap(layout, wordOnly ? PANGO_WRAP_WORD : PANGO_WRAP_WORD_CHAR);
    // Baselines one font height apart, like QTextLayout (no rounded-up line boxes).
    pango_layout_set_line_spacing(layout, 1.0f);
    return layout;
}

void drawText(cairo_t* cr, const std::string& text, const TextStyle& style, const Rect& box,
              const Color& color, HAlign align, bool elide) {
    if (text.empty() || box.w <= 0) return;
    PangoLayout* layout = makeLayout(cr, text, style);
    pango_layout_set_alignment(layout, align == HAlign::Center ? PANGO_ALIGN_CENTER : PANGO_ALIGN_LEFT);
    if (elide) {
        pango_layout_set_width(layout, static_cast<int>(box.w * PANGO_SCALE));
        pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    }
    PangoRectangle ink;
    PangoRectangle logical;
    pango_layout_get_pixel_extents(layout, &ink, &logical);
    double x = box.x;
    if (align == HAlign::Center) {
        if (!elide) x = box.x + (box.w - logical.width) / 2.0 - logical.x;
        // A cut line counts as full width in Pango; Qt centres what is left.
        else if (pango_layout_is_ellipsized(layout)) x = box.x + (box.w - ink.width) / 2.0 - ink.x;
    }
    const double y = box.y + (box.h - logical.height) / 2.0 - logical.y;
    cairo_save(cr);
    setColor(cr, color);
    cairo_move_to(cr, std::round(x), std::round(y));
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr);
    g_object_unref(layout);
}

// MaterialSymbol.qml centred in `box`, where Qt puts it: outlines are not
// hinted (Font.PreferNoHinting) and the line is the font's own 1.2 em with the
// baseline at 1.1 em, not Pango's rounded metrics. While turning, the
// baseline is not snapped to whole pixels either.
void drawSymbol(cairo_t* cr, const std::string& name, const Theme& theme, double size, const Rect& box, const Color& color,
                double degrees, double fill) {
    if (fill > 0 && fill < 1) {
        drawSymbol(cr, name, theme, size, box, color, degrees);
        drawSymbol(cr, name, theme, size, box, withAlpha(color, fill), degrees, 1);
        return;
    }
    if (degrees != 0 && degrees != 180) {
        // On its way: the upright glyph's picture is turned. Text at a new
        // angle on every frame would leave a font per frame in the caches.
        cairo_matrix_t m;
        cairo_get_matrix(cr, &m);
        const double scale = std::max(1.0, std::hypot(m.xx, m.yx));
        const double side = std::ceil(size * 1.5);
        const int pixels = static_cast<int>(std::ceil(side * scale));
        cairo_surface_t* upright = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixels, pixels);
        cairo_surface_set_device_scale(upright, scale, scale);
        cairo_t* on = cairo_create(upright);
        drawSymbol(on, name, theme, size, {0, 0, side, side}, color, 0, fill);
        cairo_destroy(on);
        cairo_save(cr);
        cairo_translate(cr, box.cx(), box.cy());
        cairo_rotate(cr, degrees * std::numbers::pi / 180);
        cairo_set_source_surface(cr, upright, -side / 2, -side / 2);
        cairo_paint(cr);
        cairo_restore(cr);
        cairo_surface_destroy(upright);
        return;
    }
    cairo_save(cr);
    cairo_font_options_t* options = cairo_font_options_create();
    cairo_font_options_set_hint_style(options, CAIRO_HINT_STYLE_NONE);
    cairo_set_font_options(cr, options);
    cairo_font_options_destroy(options);
    cairo_translate(cr, box.cx(), box.cy());
    cairo_rotate(cr, degrees * std::numbers::pi / 180);
    double baseline = size * 1.1 - std::ceil(size * 1.2 - 1e-6) / 2;
    if (degrees == 0) baseline = std::round(box.cy() + baseline) - box.cy();
    PangoLayout* layout = makeLayout(cr, name, materialSymbol(theme, size, fill));
    setColor(cr, color);
    cairo_move_to(cr, -size / 2, baseline - pango_layout_get_baseline(layout) / static_cast<double>(PANGO_SCALE));
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
    cairo_restore(cr);
}

// QtQuick's RectangularShadow (offset 0,1; spread 1) as measured: its alpha
// falls off as a Gaussian edge, half way at the rectangle itself. Drawn as
// 1 px rings, each adding what the profile lacks there.
void drawShadow(cairo_t* cr, const Rect& r, double radius, const Color& shadow, double blur) {
    const double sigma = std::max(blur, 1.0) * 4 / 9;
    const int outer = static_cast<int>(std::ceil(blur)) + 1;
    double below = 0;
    for (int grow = outer; grow >= -2; --grow) {
        const double wanted =
            grow == -2 ? shadow.a : shadow.a * 0.5 * std::erfc((grow - 0.5) / (sigma * std::sqrt(2.0)));
        const double alpha = below < 1 ? (wanted - below) / (1 - below) : 0;
        below = wanted;
        const Rect layer{r.x - grow, r.y + 1 - grow, r.w + grow * 2, r.h + grow * 2};
        fillRounded(cr, layer, std::max(0.0, radius + grow), Color{shadow.r, shadow.g, shadow.b, alpha});
    }
}

void ShadowCache::clear() {
    for (cairo_surface_t*& strip : strips_) {
        if (strip) cairo_surface_destroy(strip);
        strip = nullptr;
    }
    scale_ = 0;
}

void ShadowCache::draw(cairo_t* cr, const Rect& r, double radius, const Color& shadow, double blur) {
    cairo_matrix_t m;
    cairo_get_matrix(cr, &m);
    const double inset = std::max(0.0, radius) + 4;
    const double left = std::ceil(r.x + inset), top = std::ceil(r.y + inset);
    const double right = std::floor(r.right() - inset), bottom = std::floor(r.bottom() - inset);
    if (right <= left || bottom <= top) {
        drawShadow(cr, r, radius, shadow, blur);  // too small to have a core
        return;
    }
    const bool same = scale_ == m.xx && rect_.x == r.x && rect_.y == r.y && rect_.w == r.w && rect_.h == r.h &&
                      radius_ == radius && blur_ == blur && color_.r == shadow.r && color_.g == shadow.g &&
                      color_.b == shadow.b && color_.a == shadow.a;
    if (!same) {
        clear();
        rect_ = r;
        radius_ = radius;
        blur_ = blur;
        color_ = shadow;
        scale_ = m.xx;
        const double grow = std::ceil(blur) + 3;
        const double x0 = std::floor(r.x - grow), y0 = std::floor(r.y - grow);
        const double x1 = std::ceil(r.right() + grow), y1 = std::ceil(r.bottom() + grow);
        core_ = {left, top, right - left, bottom - top};
        parts_[0] = {x0, y0, x1 - x0, top - y0};
        parts_[1] = {x0, bottom, x1 - x0, y1 - bottom};
        parts_[2] = {x0, top, left - x0, bottom - top};
        parts_[3] = {right, top, x1 - right, bottom - top};
        for (int i = 0; i < 4; ++i) {
            const Rect& p = parts_[i];
            strips_[i] = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, static_cast<int>(std::ceil(p.w * scale_)),
                                                    static_cast<int>(std::ceil(p.h * scale_)));
            cairo_surface_set_device_scale(strips_[i], scale_, scale_);
            cairo_t* on = cairo_create(strips_[i]);
            cairo_translate(on, -p.x, -p.y);
            drawShadow(on, r, radius, shadow, blur);
            cairo_destroy(on);
        }
    }
    fillRounded(cr, core_, 0, shadow);
    for (int i = 0; i < 4; ++i) {
        const Rect& p = parts_[i];
        cairo_save(cr);
        cairo_set_source_surface(cr, strips_[i], p.x, p.y);
        cairo_rectangle(cr, p.x, p.y, p.w, p.h);
        cairo_fill(cr);
        cairo_restore(cr);
    }
}

namespace {

// Unhinted, unrounded font metrics for a measuring layout.
void useDesignMetrics(PangoLayout* layout) {
    PangoContext* context = pango_layout_get_context(layout);
    cairo_font_options_t* options = cairo_font_options_create();
    cairo_font_options_set_hint_metrics(options, CAIRO_HINT_METRICS_OFF);
    cairo_font_options_set_hint_style(options, CAIRO_HINT_STYLE_NONE);
    pango_cairo_context_set_font_options(context, options);
    cairo_font_options_destroy(options);
    pango_context_set_round_glyph_positions(context, FALSE);
    pango_layout_context_changed(layout);
}

}  // namespace

TextMeasurer::TextMeasurer() {
    surface_ = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
    cr_ = cairo_create(surface_);
}

TextMeasurer::~TextMeasurer() {
    cairo_destroy(cr_);
    cairo_surface_destroy(surface_);
}

namespace {

// Text worth remembering: labels, not paragraphs.
constexpr size_t kCachedTextBytes = 96;
constexpr size_t kCachedTexts = 512;

std::string measureKey(char kind, const std::string& text, const TextStyle& style) {
    std::string key;
    key.reserve(text.size() + style.family.size() + style.variations.size() + 32);
    key += kind;
    key += style.family;
    key += '\n';
    key += style.variations;
    key += '\n';
    key += std::to_string(style.pixelSize);
    key += '\n';
    key += std::to_string(style.weight);
    key += '\n';
    key += text;
    return key;
}

}  // namespace

// Shaping is by far the dearest part of a layout pass, and views lay
// themselves out for every frame and hit test.
template <class F>
TextSize TextMeasurer::cached(char kind, const std::string& text, const TextStyle& style, F compute) const {
    if (text.size() > kCachedTextBytes) return compute();
    std::string key = measureKey(kind, text, style);
    if (const auto it = sizes_.find(key); it != sizes_.end()) return it->second;
    const TextSize size = compute();
    if (sizes_.size() >= kCachedTexts) sizes_.clear();
    sizes_.emplace(std::move(key), size);
    return size;
}

TextSize TextMeasurer::measure(const std::string& text, const TextStyle& style) const {
    return cached('m', text, style, [&] { return shape(text, style); });
}

double TextMeasurer::naturalWidth(const std::string& text, const TextStyle& style) const {
    return cached('n', text, style, [&] { return TextSize{shapeNaturalWidth(text, style), 0}; }).width;
}

TextSize TextMeasurer::shape(const std::string& text, const TextStyle& style) const {
    PangoLayout* layout = makeLayout(cr_, text, style);
    PangoRectangle logical;
    pango_layout_get_pixel_extents(layout, nullptr, &logical);
    g_object_unref(layout);
    return {static_cast<double>(logical.width), static_cast<double>(logical.height)};
}

TextSize TextMeasurer::measureWrapped(const std::string& text, const TextStyle& style, double width, bool markup,
                                      bool wordOnly) const {
    PangoLayout* layout = makeWrappedLayout(cr_, text, style, width, markup, wordOnly);
    PangoRectangle logical;
    pango_layout_get_pixel_extents(layout, nullptr, &logical);
    g_object_unref(layout);
    return {static_cast<double>(logical.width), static_cast<double>(logical.height)};
}

double TextMeasurer::shapeNaturalWidth(const std::string& text, const TextStyle& style) const {
    // QtQuick Text's implicitWidth sums unhinted (26.6) advances: hinted
    // Pango metrics round each glyph and come out up to a pixel off.
    PangoLayout* layout = makeLayout(cr_, std::string{}, style);
    useDesignMetrics(layout);
    pango_layout_set_text(layout, text.c_str(), -1);
    PangoRectangle logical;
    pango_layout_get_extents(layout, nullptr, &logical);
    double width = logical.width / static_cast<double>(PANGO_SCALE);
    // QTextLine adds the last glyph's negative right bearing, in whole pixels
    // as FreeType's glyph metrics give it: ceil(ink right) - round(advance).
    // ("px" at 15 px and "Lock" at 12 px are one pixel wider in Qt.)
    if (const int lines = pango_layout_get_line_count(layout); lines == 1) {
        PangoLayoutLine* line = pango_layout_get_line_readonly(layout, 0);
        GSList* last = line && line->runs ? g_slist_last(line->runs) : nullptr;
        const auto* run = last ? static_cast<const PangoGlyphItem*>(last->data) : nullptr;
        if (run && run->glyphs && run->glyphs->num_glyphs > 0) {
            const PangoGlyphInfo& glyph = run->glyphs->glyphs[run->glyphs->num_glyphs - 1];
            if (!(glyph.glyph & PANGO_GLYPH_UNKNOWN_FLAG) && glyph.glyph != PANGO_GLYPH_EMPTY) {
                PangoRectangle ink;
                pango_font_get_glyph_extents(run->item->analysis.font, glyph.glyph, &ink, nullptr);
                const double inkRight = (ink.x + ink.width) / static_cast<double>(PANGO_SCALE);
                const double advance = glyph.geometry.width / static_cast<double>(PANGO_SCALE);
                if (ink.width > 0) width += std::max(0.0, std::ceil(inkRight - 1e-6) - std::round(advance));
            }
        }
    }
    g_object_unref(layout);
    return width;
}

double TextMeasurer::ascent(const TextStyle& style) const {
    const std::string key = style.family + '\n' + std::to_string(style.pixelSize) + '\n' + style.variations + '\n' + std::to_string(style.weight);
    for (const auto& [k, v] : ascents_) {
        if (k == key) return v;
    }
    PangoLayout* layout = makeLayout(cr_, "", style);
    useDesignMetrics(layout);
    PangoFontMetrics* metrics = pango_context_get_metrics(pango_layout_get_context(layout),
                                                          pango_layout_get_font_description(layout), nullptr);
    const double value = pango_font_metrics_get_ascent(metrics) / static_cast<double>(PANGO_SCALE);
    pango_font_metrics_unref(metrics);
    g_object_unref(layout);
    if (ascents_.size() >= 32) ascents_.erase(ascents_.begin());
    ascents_.emplace_back(key, value);
    return value;
}

void drawTextOnQtBaseline(cairo_t* cr, const TextMeasurer& measurer, const std::string& text, const TextStyle& style,
                          const Rect& box, const Color& color) {
    if (text.empty()) return;
    PangoLayout* layout = makeLayout(cr, text, style);
    PangoRectangle logical;
    pango_layout_get_pixel_extents(layout, nullptr, &logical);
    const double baseline = pango_layout_get_baseline(layout) / static_cast<double>(PANGO_SCALE);
    const double qtBaseline = std::round(box.y + (box.h - measurer.lineHeight(style)) / 2 + measurer.ascent(style));
    cairo_save(cr);
    setColor(cr, color);
    cairo_move_to(cr, std::round(box.x - logical.x), qtBaseline - baseline);
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr);
    g_object_unref(layout);
}

double TextMeasurer::lineHeight(const TextStyle& style) const {
    const std::string key = style.family + '\n' + std::to_string(style.pixelSize) + '\n' + style.variations + '\n' + std::to_string(style.weight);
    for (const auto& [k, v] : lineHeights_) {
        if (k == key) return v;
    }
    PangoLayout* layout = makeLayout(cr_, "", style);
    // QFontMetricsF::height(): design metrics, not hinted ones (Pango rounds
    // the ascent and descent separately: 16 instead of Qt's 15 at 12 px).
    useDesignMetrics(layout);
    PangoContext* context = pango_layout_get_context(layout);
    const PangoFontDescription* desc = pango_layout_get_font_description(layout);
    PangoFontMetrics* metrics = pango_context_get_metrics(context, desc, nullptr);
    double height = pango_font_metrics_get_height(metrics) / static_cast<double>(PANGO_SCALE);
    if (height <= 0) {
        height = (pango_font_metrics_get_ascent(metrics) + pango_font_metrics_get_descent(metrics))
               / static_cast<double>(PANGO_SCALE);
    }
    pango_font_metrics_unref(metrics);
    g_object_unref(layout);
    // Qt's Text height is the ceiling of the design height; Pango's
    // unhinted sum differs from FreeType's by a few hundredths.
    height = std::ceil(height - 0.05);
    if (lineHeights_.size() >= 32) lineHeights_.erase(lineHeights_.begin());
    lineHeights_.emplace_back(key, height);
    return height;
}

TextMeasure TextMeasurer::measurer() const {
    return [this](const std::string& text, const TextStyle& style) { return measure(text, style); };
}

}  // namespace codenamemeep
