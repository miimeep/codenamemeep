// Cairo/Pango renderer for the bar. All geometry comes from
// bar/layout, all colors and fonts from the Module 1 Theme.
#pragma once

#include <cairo/cairo.h>

#include <ctime>
#include <filesystem>
#include <string>

#include "bar/layout.h"
#include "bar/svgicon.h"
#include "ui/paint.h"
#include "foundation/i18n.h"
#include "foundation/store.h"
#include "foundation/theme.h"

namespace codenamemeep {

struct RenderContext {
    const Theme& theme;
    const Translation& translation;
    const SettingsStore& config;
    std::time_t now;
    std::string leftIconName;  // e.g. "gentoo-symbolic"
};

class BarRenderer {
public:
    explicit BarRenderer(std::filesystem::path iconsDir);
    BarRenderer(const BarRenderer&) = delete;
    BarRenderer& operator=(const BarRenderer&) = delete;

    TextSize measure(const std::string& text, const TextStyle& style) const;
    TextMeasure measurer() const;
    const TextMeasurer& textMeasurer() const { return textMeasurer_; }

    void render(cairo_t* cr, const BarLayout& layout, const BarInputs& inputs, const RenderContext& ctx);

private:
    std::filesystem::path iconsDir_;
    TextMeasurer textMeasurer_;
    // Single-entry icon cache: the bar shows one SVG icon at a time.
    std::string iconName_;
    SvgIcon icon_;

    const SvgIcon& icon(const std::string& name);
    void drawIcon(cairo_t* cr, const std::string& name, const Rect& rect, const Color& color);
};

}  // namespace codenamemeep
