// Small layout helpers shared by the overlay frame and its widgets.
#pragma once

#include <cmath>
#include <string>
#include <vector>

#include "foundation/theme.h"
#include "ui/anim.h"
#include "ui/effects.h"
#include "ui/paint.h"
#include "ui/types.h"

namespace codenamemeep {

// Math.round: half up.
inline double jsRound(double v) {
    return std::floor(v + 0.5);
}

// A layout cell rounds an implicit size up.
inline double cell(double v) {
    return std::ceil(v - 1e-6);
}

// QtQuick Text's implicitHeight: the font's line height.
inline double textHeight(const TextMeasurer& m, const TextStyle& style) {
    return std::ceil(m.lineHeight(style) - 1e-6);
}

// StyledToolTip (ToolTip padding 10/5 around StyledToolTipContent, which
// pads the text by 10/5 again; smaller main font), centred above `anchor`
// and kept 6 px inside `bounds`. `popup` is the ToolTip, `background` the
// coloured rectangle.
struct ToolTipGeometry {
    Rect popup;
    Rect background;
};
TextStyle toolTipTextStyle(const Theme& theme);
ToolTipGeometry layoutToolTip(double textWidth, double textHeight, const Rect& anchor, const Rect& bounds);
void drawToolTip(cairo_t* cr, const Theme& theme, const std::string& text, const Rect& anchor, const Rect& bounds);

// SecondaryTabBar of SecondaryTabButtons (Basic TabBar: buttons share the
// width with 1 px spacing; each is 42 px tall).
inline constexpr double kSecondaryTabBarHeight = 42;
struct SecondaryTab {
    std::string icon;
    std::string text;
};
struct SecondaryTabLayout {
    Rect bar;
    struct Button {
        Rect rect;
        Rect background;  // inset 3, rounding.normal
        Rect icon;
        Rect text;
    };
    std::vector<Button> buttons;
};
SecondaryTabLayout layoutSecondaryTabBar(const Theme& theme, const TextMeasurer& m, const Rect& bar,
                                         const std::vector<SecondaryTab>& tabs);
// `hovered`/`pressed`: button index or -1; the press was at (pressX, pressY).
// Between fx.begin() and fx.end().
void drawSecondaryTabBar(cairo_t* cr, const Theme& theme, const SecondaryTabLayout& layout,
                         const std::vector<SecondaryTab>& tabs, int current, int hovered, int pressed,
                         Effects& fx, TabIndexPair& indicator, double pressX, double pressY);
// The button under (x, y), or -1.
int secondaryTabAt(const SecondaryTabLayout& layout, double x, double y);
// The WheelHandler: incrementCurrentIndex on a downward wheel, decrement upward.
int secondaryTabWheel(int current, int count, double steps);

}  // namespace codenamemeep
