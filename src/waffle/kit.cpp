#include "waffle/kit.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

#include <pango/pangocairo.h>

#include "foundation/store.h"

namespace codenamemeep {

namespace {

Color hex(const char* text) {
    Color c;
    Color::parse(text, c);
    return c;
}

Color transparentize(const Color& c, double percentage = 1) {
    return Color::transparentize(c, percentage);
}

enum KitFx : unsigned { kKitAcrylic = 0xff00, kKitAcrylicBorder, kKitShiny, kKitSlider, kKitSwitch, kKitSwitchKnob };

}  // namespace

const WaffleTransitions& waffleTransitions() {
    static const WaffleTransitions t;
    return t;
}

WaffleLooks WaffleLooks::make(const Theme& theme, bool transparency) {
    WaffleLooks l;
    l.dark = theme.m3colors.darkmode;
    const bool dark = l.dark;
    l.backgroundTransparency = transparency ? 0.16 : 0;
    const double panelBackgroundTransparency = transparency ? 0.14 : 0;
    const double panelLayerTransparency = dark ? 0.9 : 0.7;
    const double contentTransparency = dark ? 0.87 : 0.5;
    // lightColors / darkColors
    const Color bgPanelBody = dark ? hex("#242424") : hex("#F2F2F2");
    const Color bgPanelSeparator = dark ? hex("#191919") : hex("#E0E0E0");
    const Color bg0 = dark ? hex("#1C1C1C") : hex("#EEEEEE");
    const Color bg0Border = dark ? hex("#404040") : hex("#BEBEBE");
    const Color bg1 = dark ? hex("#2C2C2C") : hex("#F7F7F7");
    const Color bg1Hover = dark ? hex("#292929") : hex("#F7F7F7");
    const Color bg1Active = dark ? hex("#252525") : hex("#EFEFEF");
    const Color bg1Border = dark ? hex("#bebebe") : hex("#E9E9E9");
    const Color bg2 = dark ? hex("#313131") : hex("#FBFBFB");
    const Color bg2Hover = dark ? hex("#363636") : hex("#ffffff");
    const Color bg2Active = dark ? hex("#2B2B2B") : hex("#eeeeee");
    const Color bg2Border = dark ? hex("#404040") : hex("#E0E0E0");

    WaffleColors& c = l.colors;
    c.shadow = transparentize(hex("#161616"), 0.62);
    c.ambientShadow = transparentize(hex("#000000"), 0.75);
    c.bgPanelFooterBase = bg0;
    c.bgPanelFooterBackground = transparentize(bg0, panelBackgroundTransparency);
    c.bgPanelFooter = transparentize(c.bgPanelFooterBackground, panelLayerTransparency);
    c.bgPanelBodyBase = bgPanelBody;
    c.bgPanelBody = Color::solveOverlayColor(c.bgPanelFooterBackground, bgPanelBody, 1 - panelLayerTransparency);
    c.bgPanelSeparator = Color::solveOverlayColor(bgPanelBody, bgPanelSeparator, 1 - panelBackgroundTransparency);
    c.bg0Base = bg0;
    c.bg0 = transparentize(bg0, l.backgroundTransparency);
    c.bg0Border = transparentize(bg0Border, l.backgroundTransparency);
    c.bg1Base = bg1;
    c.bg1 = Color::solveOverlayColor(bg0, bg1, 1 - contentTransparency);
    c.bg1Hover = Color::solveOverlayColor(bg0, bg1Hover, 1 - contentTransparency);
    c.bg1Active = Color::solveOverlayColor(bg0, bg1Active, 1 - contentTransparency);
    c.bg1Border = Color::solveOverlayColor(bg0, bg1Border, 1 - contentTransparency);
    c.bg2Base = bg2;
    c.bg2 = Color::solveOverlayColor(bgPanelBody, bg2, 1 - contentTransparency);
    c.bg2Hover = Color::solveOverlayColor(bgPanelBody, bg2Hover, 1 - contentTransparency);
    c.bg2Active = Color::solveOverlayColor(bgPanelBody, bg2Active, 1 - contentTransparency);
    c.bg2Border = Color::solveOverlayColor(bgPanelBody, bg2Border, 1 - contentTransparency);
    c.subfg = dark ? hex("#CED1D7") : hex("#5C5C5C");
    c.fg = dark ? hex("#FFFFFF") : hex("#000000");
    c.fg1 = dark ? hex("#D1D1D1") : hex("#626262");
    c.inactiveIcon = dark ? hex("#494949") : hex("#C4C4C4");
    c.link = dark ? hex("#A7C9FC") : hex("#235CCF");
    c.controlBgInactive = dark ? hex("#CDCECF") : hex("#555458");
    c.controlBg = dark ? hex("#9B9B9B") : hex("#807F85");
    c.controlBgHover = dark ? hex("#CFCED1") : hex("#57575B");
    c.controlFg = dark ? hex("#454545") : hex("#FFFFFF");
    c.inputBg = transparentize(bg0, dark ? 0.5 : 0.4);
    c.danger = hex("#C42B1C");
    c.dangerActive = hex("#B62D1F");
    c.warning = hex("#FF9900");
    c.accent = theme.color("colPrimary");
    c.accentHover = theme.color("colPrimaryHover");
    c.accentActive = theme.color("colPrimaryActive");
    c.accentUnfocused = dark ? hex("#989898") : hex("#848484");
    c.accentFg = c.accent.hslLightness() < 0.5 ? hex("#FFFFFF") : hex("#000000");
    c.selection = theme.color("colPrimaryContainer");
    c.selectionFg = theme.color("colOnPrimaryContainer");
    return l;
}

const SvgIcon* FluentIcons::get(const std::string& name) {
    if (name.empty()) return nullptr;
    const auto it = icons_.find(name);
    if (it != icons_.end()) return it->second.get();
    // Fluent names only: no paths.
    if (name.find('/') != std::string::npos || name.find("..") != std::string::npos) return nullptr;
    std::unique_ptr<SvgIcon> icon;
    std::ifstream in(dir_ / (name + ".svg"), std::ios::binary);
    if (in) {
        std::ostringstream text;
        text << in.rdbuf();
        auto parsed = std::make_unique<SvgIcon>();
        if (parsed->parse(text.str())) icon = std::move(parsed);
    }
    // Bounded: a panel draws a few dozen names at most.
    if (icons_.size() >= 128) icons_.clear();
    return icons_.emplace(name, std::move(icon)).first->second.get();
}

WaffleKit::WaffleKit(const Theme& theme, const TextMeasurer& measurer, const Translation& tr, const SettingsStore& config,
                     const std::filesystem::path& iconsDir, IconCache::Loader appIcons)
    : theme_(theme), measurer_(measurer), tr_(tr), config_(config), icons_(iconsDir / "fluent"),
      apps_(std::move(appIcons), 64) {
    refresh();
}

void WaffleKit::refresh() {
    looks_ = WaffleLooks::make(theme_, config_.getBool("appearance.transparency.enable", false));
}

bool WaffleKit::barAtBottom() const {
    return config_.getBool("waffles.bar.bottom", true);
}

bool WaffleKit::leftAlignApps() const {
    return config_.getBool("waffles.bar.leftAlignApps", false);
}

TextStyle WaffleKit::text(double pixelSize, int weight) const {
    return {"Noto Sans", pixelSize, "wght=" + std::to_string(weight) + ",wdth=25", weight};
}

void WaffleKit::drawText(cairo_t* cr, const std::string& s, const TextStyle& style, const Rect& box, const Color& color,
                         HAlign align, bool elide) const {
    codenamemeep::drawText(cr, s, style, box, color, align, elide);
}

void WaffleKit::drawTextRight(cairo_t* cr, const std::string& s, const TextStyle& style, const Rect& box,
                              const Color& color) const {
    const TextSize m = measure(s, style);
    const double w = std::min(box.w, m.width + 1);
    codenamemeep::drawText(cr, s, style, {box.right() - w, box.y, w + 1, box.h}, color, HAlign::Left, true);
}

void WaffleKit::drawWrapped(cairo_t* cr, const std::string& s, const TextStyle& style, const Rect& box, int maxLines,
                            const Color& color, bool center, bool markup) const {
    if (s.empty() || box.w <= 0) return;
    PangoLayout* layout = makeWrappedLayout(cr, s, style, box.w, markup);
    pango_layout_set_height(layout, -std::max(1, maxLines));
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    pango_layout_set_alignment(layout, center ? PANGO_ALIGN_CENTER : PANGO_ALIGN_LEFT);
    cairo_save(cr);
    setColor(cr, color);
    cairo_move_to(cr, box.x, box.y);
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr);
    g_object_unref(layout);
}

double WaffleKit::wrappedHeight(cairo_t* cr, const std::string& s, const TextStyle& style, double width, int maxLines,
                                bool markup) const {
    if (s.empty() || width <= 0) return 0;
    PangoLayout* layout = makeWrappedLayout(cr, s, style, width, markup);
    pango_layout_set_height(layout, -std::max(1, maxLines));
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    int w = 0, h = 0;
    pango_layout_get_pixel_size(layout, &w, &h);
    g_object_unref(layout);
    return h;
}

void WaffleKit::fluent(cairo_t* cr, const std::string& name, const Rect& box, const Color& color, bool filled,
                       double degrees) {
    const SvgIcon* icon = icons_.get(filled ? name + "-filled" : name);
    if (!icon && filled) icon = icons_.get(name);
    if (!icon) return;
    cairo_save(cr);
    if (degrees != 0) {
        cairo_translate(cr, box.cx(), box.cy());
        cairo_rotate(cr, degrees * M_PI / 180);
        cairo_translate(cr, -box.cx(), -box.cy());
    }
    setColor(cr, color);
    icon->render(cr, box.x, box.y, box.w, box.h);
    cairo_restore(cr);
}

bool WaffleKit::fluentColored(cairo_t* cr, const std::string& name, const Rect& box, bool lightDark, double opacity) {
    const std::string file = lightDark ? name + (looks_.dark ? "-dark" : "-light") : name;
    const SvgIcon* icon = icons_.get(file);
    if (!icon) return false;
    cairo_save(cr);
    setColor(cr, c().fg);  // currentColor
    icon->renderColored(cr, box.x, box.y, box.w, box.h, opacity);
    cairo_restore(cr);
    return true;
}

void WaffleKit::appIcon(cairo_t* cr, const std::string& name, const Rect& box, double opacity) {
    const int px = std::max(1, static_cast<int>(std::lround(box.w * 2)));  // crisp at scale 2 as well
    cairo_surface_t* icon = apps_.get(name, px);
    if (!icon) {
        fluent(cr, "app-generic", box, c().fg);
        return;
    }
    cairo_save(cr);
    cairo_translate(cr, box.x, box.y);
    const double k = box.w / std::max(1, cairo_image_surface_get_width(icon));
    cairo_scale(cr, k, k);
    cairo_set_source_surface(cr, icon, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_paint_with_alpha(cr, opacity);
    cairo_restore(cr);
}

Color WaffleKit::buttonColor(WButtonState state, bool checked, const Color& rest) const {
    if (checked) {
        if (state == WButtonState::Down) return c().accentActive;
        if (state == WButtonState::Hover) return c().accentHover;
        return c().accent;
    }
    if (state == WButtonState::Down) return c().bg2Active;
    if (state == WButtonState::Hover) return c().bg2Hover;
    return rest;
}

void WaffleKit::acrylic(cairo_t* cr, FxKey key, const Rect& r, const Color& color, const Color& border, bool shiny,
                        double radius) {
    const auto& tr = waffleTransitions();
    const Color fill = fx_->color(key ^ (static_cast<FxKey>(kKitAcrylic) << 32), color, tr.color);
    fillRounded(cr, r, radius, fill);
    const Color edge = fx_->color(key ^ (static_cast<FxKey>(kKitAcrylicBorder) << 32), border, tr.color);
    if (edge.a > 0.001) strokeRoundedBorder(cr, r, radius, edge);
    // The top highlight: a 1 px line fading at both ends (bottom in light mode).
    const Color highlight = transparentize(c().bg1Hover, 0.7);
    const double shine = fx_->value(key ^ (static_cast<FxKey>(kKitShiny) << 32), shiny ? 1 : 0, tr.color);
    if (shine <= 0.001 || r.w <= 2) return;
    const double y = looks_.dark ? r.y + 0.5 : r.bottom() - 0.5;
    cairo_pattern_t* grad = cairo_pattern_create_linear(r.x, 0, r.right(), 0);
    const double fade = std::max(1.0, radius) / r.w;
    const double a = highlight.a * shine;
    cairo_pattern_add_color_stop_rgba(grad, 0, highlight.r, highlight.g, highlight.b, 0);
    cairo_pattern_add_color_stop_rgba(grad, fade, highlight.r, highlight.g, highlight.b, a);
    cairo_pattern_add_color_stop_rgba(grad, 1 - fade, highlight.r, highlight.g, highlight.b, a);
    cairo_pattern_add_color_stop_rgba(grad, 1, highlight.r, highlight.g, highlight.b, 0);
    cairo_set_source(cr, grad);
    cairo_set_line_width(cr, 1);
    cairo_move_to(cr, r.x + radius, y);
    cairo_line_to(cr, r.right() - radius, y);
    cairo_stroke(cr);
    cairo_pattern_destroy(grad);
}

void WaffleKit::shadow(cairo_t* cr, const Rect& r, double radius) {
    drawShadow(cr, {r.x, r.y + 2, r.w, r.h}, radius, c().shadow, 10);
    strokeRoundedBorder(cr, {r.x - 1, r.y - 1, r.w + 2, r.h + 2}, radius + 1, c().ambientShadow);
}

void WaffleKit::paneBegin(cairo_t* cr, const Rect& r, double radius) {
    shadow(cr, r, radius);
    cairo_save(cr);
    roundedRect(cr, r, radius);
    cairo_clip(cr);
    fillRounded(cr, r, radius, c().bgPanelFooterBackground);
}

void WaffleKit::paneEnd(cairo_t* cr) {
    cairo_restore(cr);
}

void WaffleKit::separator(cairo_t* cr, double x, double y, double width) const {
    cairo_rectangle(cr, x, y, width, 1);
    setColor(cr, c().bgPanelSeparator);
    cairo_fill(cr);
}

void WaffleKit::slider(cairo_t* cr, FxKey key, const Rect& r, double value, bool hovered, bool pressed) {
    value = std::clamp(value, 0.0, 1.0);
    const double track = 4;
    const double d = 20;
    const double cy = r.cy();
    const double split = r.x + r.w * value;
    fillRounded(cr, {r.x, cy - track / 2, split - r.x, track}, {track / 2, 0, 0, track / 2}, c().accent);
    fillRounded(cr, {split, cy - track / 2, r.right() - split, track}, {0, track / 2, track / 2, 0}, c().controlBg);
    const double hx = r.x + value * (r.w - d);
    cairo_new_path(cr);
    cairo_arc(cr, hx + d / 2, cy, d / 2, 0, 2 * M_PI);
    setColor(cr, c().controlFg);
    cairo_fill(cr);
    const double inner = fx_->value(key ^ (static_cast<FxKey>(kKitSlider) << 32), pressed ? 10 : hovered ? 14 : 12,
                                   waffleTransitions().enter);
    cairo_new_path(cr);
    cairo_arc(cr, hx + d / 2, cy, inner / 2, 0, 2 * M_PI);
    setColor(cr, c().accent);
    cairo_fill(cr);
}

void WaffleKit::toggleSwitch(cairo_t* cr, FxKey key, double x, double y, bool checked, bool pressed) {
    const Rect r{x, y, 40, 20};
    const AnimationSpec& spec = theme_.animation.elementMoveFast;
    const Color bg = fx_->color(key ^ (static_cast<FxKey>(kKitSwitch) << 32), checked ? c().accent : c().bg1, spec);
    fillRounded(cr, r, 10, bg);
    strokeRoundedBorder(cr, r, 10, checked ? c().accent : c().controlBgInactive);
    const double w = pressed ? 17 : 12;
    const double h = pressed ? 14 : 12;
    const double left = checked ? r.right() - 4 - w : r.x + 4;
    const double kx = fx_->value(key ^ (static_cast<FxKey>(kKitSwitchKnob) << 32), left, spec);
    fillRounded(cr, {kx, r.cy() - h / 2, w, h}, h / 2, checked ? c().accentFg : c().controlBgInactive);
}

}  // namespace codenamemeep
