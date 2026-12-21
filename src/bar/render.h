// Cairo/Pango renderer for the bar. All geometry comes from
// bar/layout, all colors and fonts from the Module 1 Theme.
#pragma once

#include <cairo/cairo.h>

#include <array>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

#include "bar/layout.h"
#include "bar/svgicon.h"
#include "bar/trayview.h"
#include "bar/workspaceicons.h"
#include "ui/anim.h"
#include "ui/effects.h"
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
    WorkspaceIcons* icons = nullptr;  // without it, no app icons
    int scale = 1;                    // of the output
    TrayIcons* trayIcons = nullptr;   // without it, no tray icons
    Color trayTint{};                 // tray.monochromeIcons: the ColorOverlay colour; alpha 0: none
};

// What moves in one bar window; lives and dies with it.
struct BarAnimations {
    using Clock = std::chrono::steady_clock;

    TabIndexPair active;       // Workspaces.qml activeIndicator
    TabIndexPair interaction;  // interactionIndicator (hovered or active cell)
    // Occupied pills: undirectionalWidth, undirectionalLength, undirectionalOffset.
    std::vector<std::array<Tween, 3>> occupied;
    std::vector<std::string> iconClass;  // per cell, kept while its icon fades out
    Tween specialBlur;
    Tween specialLength;
    bool placed = false;
    Effects fx;

    bool running(Clock::time_point now) const;
};

class BarRenderer {
public:
    explicit BarRenderer(std::filesystem::path iconsDir);
    BarRenderer(const BarRenderer&) = delete;
    BarRenderer& operator=(const BarRenderer&) = delete;

    TextSize measure(const std::string& text, const TextStyle& style) const;
    TextMeasure measurer() const;
    const TextMeasurer& textMeasurer() const { return textMeasurer_; }

    void render(cairo_t* cr, const BarLayout& layout, const BarInputs& inputs, const RenderContext& ctx,
                BarAnimations& anim, BarAnimations::Clock::time_point now);

private:
    std::filesystem::path iconsDir_;
    TextMeasurer textMeasurer_;
    // Single-entry icon cache: the bar shows one SVG icon at a time.
    std::string iconName_;
    SvgIcon icon_;

    void drawWorkspaceIcons(cairo_t* cr, const BarLayout& layout, const BarInputs& inputs, const RenderContext& ctx,
                            BarAnimations& anim);
    void drawWorkspaces(cairo_t* cr, const BarLayout& layout, const BarInputs& inputs, const RenderContext& ctx,
                        BarAnimations& anim, BarAnimations::Clock::time_point now);
    const SvgIcon& icon(const std::string& name);
    void drawIcon(cairo_t* cr, const std::string& name, const Rect& rect, const Color& color);
};

}  // namespace codenamemeep
