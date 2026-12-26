// Cairo drawing for the left sidebar host. Geometry from sidebar/left, colors
// and fonts from the Module 1 Theme.
#pragma once

#include <cairo/cairo.h>

#include <vector>

#include "foundation/theme.h"
#include "sidebar/left.h"
#include "ui/effects.h"
#include "ui/paint.h"

namespace codenamemeep {

struct SidebarLeftPointer {
    bool inside = false;
    double x = -1;
    double y = -1;
    int pressedTab = -1;  // the tab whose button holds the left button
    double pressX = -1;
    double pressY = -1;
};

// Between fx.begin() and fx.end().
void renderSidebarLeft(cairo_t* cr, const SidebarLeftLayout& layout, const SidebarLeftState& state,
                       const std::vector<SidebarLeftTab>& tabs, const SidebarLeftPointer& pointer, const Theme& theme,
                       Effects& fx, ShadowCache* shadow = nullptr);

}  // namespace codenamemeep
