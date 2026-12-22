// The waffle family's look (modules/waffle/looks/): Looks.qml's colours,
// radii, fonts and transitions, Fluent icons (FluentIcon/WAppIcon) and the
// small controls every waffle panel draws (WButton, AcrylicButton, WPane,
// WSlider, WSwitch, separators). One WaffleKit per panel view, dropped with it.
#pragma once

#include <cairo/cairo.h>

#include <filesystem>
#include <map>
#include <memory>
#include <string>

#include "bar/iconcache.h"
#include "bar/svgicon.h"
#include "foundation/color.h"
#include "foundation/i18n.h"
#include "foundation/theme.h"
#include "ui/effects.h"
#include "ui/paint.h"

namespace codenamemeep {

class SettingsStore;

// Looks.colors (dark or light, with the transparency applied).
struct WaffleColors {
    Color shadow, ambientShadow;
    Color bgPanelFooterBase, bgPanelFooterBackground, bgPanelFooter, bgPanelBodyBase, bgPanelBody, bgPanelSeparator;
    Color bg0Base, bg0, bg0Border;
    Color bg1Base, bg1, bg1Hover, bg1Active, bg1Border;
    Color bg2Base, bg2, bg2Hover, bg2Active, bg2Border;
    Color subfg, fg, fg1, inactiveIcon, link;
    Color controlBgInactive, controlBg, controlBgHover, controlFg, inputBg;
    Color danger, dangerActive, warning;
    Color accent, accentHover, accentActive, accentUnfocused, accentFg;
    Color selection, selectionFg;
};

struct WaffleLooks {
    bool dark = true;
    double backgroundTransparency = 0;
    WaffleColors colors;
    // Looks.radius
    static constexpr double radiusSmall = 2;
    static constexpr double radiusMedium = 4;
    static constexpr double radiusLarge = 8;
    static constexpr double radiusXLarge = 12;
    // Looks.font.pixelSize
    static constexpr double fontNormal = 11;
    static constexpr double fontLarge = 13;
    static constexpr double fontLarger = 15;
    static constexpr double fontXLarger = 17;
    // Looks.font.weight (Noto is not Segoe)
    static constexpr int weightThin = 400;
    static constexpr int weightRegular = 500;
    static constexpr int weightStrong = 600;
    static constexpr int weightStronger = 666;
    static constexpr int weightStrongest = 700;

    static WaffleLooks make(const Theme& theme, bool transparency);
};

// Looks.transition, as AnimationSpecs.
struct WaffleTransitions {
    AnimationSpec color{80, 0, {0, 1, 1, 1, 1, 1}};
    AnimationSpec opacity{120, 0, {0, 1, 1, 1, 1, 1}};
    AnimationSpec resize{200, 0, {0, 1, 1, 1, 1, 1}};
    AnimationSpec enter{250, 0, {0, 1, 1, 1, 1, 1}};
    AnimationSpec exit{250, 0, {1, 0, 1, 1, 1, 1}};
    AnimationSpec move{170, 0, {0.42, 0, 0.58, 1, 1, 1}};
    AnimationSpec open{200, 0, {0, 1, 1, 1, 1, 1}};   // WBarAttachedPanelContent's OpenAnim
    AnimationSpec close{150, 0, {1, 0, 1, 1, 1, 1}};  // its CloseAnim
};
const WaffleTransitions& waffleTransitions();

// Fluent SVGs by name (assets/icons/fluent), parsed when first drawn.
class FluentIcons {
public:
    explicit FluentIcons(std::filesystem::path dir) : dir_(std::move(dir)) {}
    // nullptr when there is no such icon.
    const SvgIcon* get(const std::string& name);
    size_t size() const { return icons_.size(); }

private:
    std::filesystem::path dir_;
    std::map<std::string, std::unique_ptr<SvgIcon>> icons_;  // nullptr: missing
};

enum class WButtonState { Rest, Hover, Down };

class WaffleKit {
public:
    WaffleKit(const Theme& theme, const TextMeasurer& measurer, const Translation& tr, const SettingsStore& config,
              const std::filesystem::path& iconsDir, IconCache::Loader appIcons);

    void refresh();  // the theme or transparency changed
    const WaffleLooks& looks() const { return looks_; }
    const WaffleColors& c() const { return looks_.colors; }
    const Theme& theme() const { return theme_; }
    const TextMeasurer& measurer() const { return measurer_; }
    const Translation& tr() const { return tr_; }
    std::string t(const std::string& text) const { return tr_.tr(text); }
    // The animations of the view drawing now: each view keeps its own (an
    // Effects forgets what a draw did not use) and binds it before drawing.
    void use(Effects& fx) { fx_ = &fx; }
    void release(const Effects& fx) {
        if (fx_ == &fx) fx_ = &own_;
    }
    Effects& fx() { return *fx_; }
    bool barAtBottom() const;
    bool leftAlignApps() const;

    // WText: Noto Sans with the ui axes.
    TextStyle text(double pixelSize = WaffleLooks::fontNormal, int weight = WaffleLooks::weightRegular) const;
    TextSize measure(const std::string& s, const TextStyle& style) const { return measurer_.measure(s, style); }
    void drawText(cairo_t* cr, const std::string& s, const TextStyle& style, const Rect& box, const Color& color,
                  HAlign align = HAlign::Left, bool elide = true) const;
    void drawTextRight(cairo_t* cr, const std::string& s, const TextStyle& style, const Rect& box, const Color& color) const;
    // Text.Wrap with maximumLineCount and ElideRight, from the box's top.
    void drawWrapped(cairo_t* cr, const std::string& s, const TextStyle& style, const Rect& box, int maxLines,
                     const Color& color, bool center, bool markup = false) const;
    // Its height with that width and line count.
    double wrappedHeight(cairo_t* cr, const std::string& s, const TextStyle& style, double width, int maxLines,
                         bool markup = false) const;

    // FluentIcon (a mask in `color`); `filled` takes the -filled variant.
    void fluent(cairo_t* cr, const std::string& name, const Rect& box, const Color& color, bool filled = false,
                double degrees = 0);
    // WAppIcon with tryCustomIcon: the coloured Fluent SVG ("-dark"/"-light"
    // when `lightDark`), else false.
    bool fluentColored(cairo_t* cr, const std::string& name, const Rect& box, bool lightDark = false, double opacity = 1);
    // A system app icon (IconImage / WAppIcon without a custom icon).
    void appIcon(cairo_t* cr, const std::string& name, const Rect& box, double opacity = 1);

    // WButton's background colour for a state (checked: the accent ones).
    Color buttonColor(WButtonState state, bool checked, const Color& rest) const;
    // AcrylicRectangle: `color` with a 1 px border and, when shiny, a fading
    // top highlight. Animated by `key`.
    void acrylic(cairo_t* cr, FxKey key, const Rect& r, const Color& color, const Color& border, bool shiny,
                 double radius = WaffleLooks::radiusMedium);
    // WPane: its shadow, the bg2Border outline and the clip for the content
    // (call cairo_restore after drawing it).
    void paneBegin(cairo_t* cr, const Rect& r, double radius = WaffleLooks::radiusLarge);
    void paneEnd(cairo_t* cr);
    // WAmbientShadow / WRectangularShadow around a rect.
    void shadow(cairo_t* cr, const Rect& r, double radius);
    // WPanelSeparator
    void separator(cairo_t* cr, double x, double y, double width) const;
    // WSlider: track and handle; `hovered`/`pressed` for the inner dot.
    void slider(cairo_t* cr, FxKey key, const Rect& r, double value, bool hovered, bool pressed);
    // WSwitch at its implicit size (40 x 20).
    void toggleSwitch(cairo_t* cr, FxKey key, double x, double y, bool checked, bool pressed);

private:
    const Theme& theme_;
    const TextMeasurer& measurer_;
    const Translation& tr_;
    const SettingsStore& config_;
    WaffleLooks looks_;
    FluentIcons icons_;
    IconCache apps_;
    Effects own_;
    Effects* fx_ = &own_;
};

}  // namespace codenamemeep
