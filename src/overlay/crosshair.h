// crosshair/{Crosshair,CrosshairContent}.qml: a Valorant-style crosshair
// drawn from the `crosshair.code` config string. Not resizable, always
// clickthrough, full opacity, no fancy borders.
#pragma once

#include <string>

#include "overlay/overlay.h"

namespace codenamemeep {

// CrosshairContent's raw properties after reloadFromCode().
struct CrosshairSpec {
    int color = 0;
    std::string colorCode = "#FFFFFF";
    bool outline = true;
    double outlineOpacity = 0.5;
    int outlineThickness = 1;
    bool centerDot = false;
    double centerDotOpacity = 1;
    int centerDotSize = 2;
    bool innerLines = true;  // no code key
    double innerLineOpacity = 0.8;
    int innerLineLength = 6;
    int innerLineVerticalLength = 6;
    bool innerLineUnbindAxesLengths = false;
    int innerLineThickness = 2;
    int innerLineOffset = 3;
    bool outerLines = true;
    double outerLineOpacity = 0.35;
    int outerLineLength = 2;
    int outerLineVerticalLength = 2;
    bool outerLineUnbindAxesLengths = false;
    int outerLineThickness = 2;
    int outerLineOffset = 10;
};

// loadFromCode(defaultCode) then loadFromCode(code).
CrosshairSpec parseCrosshairCode(const std::string& code);
// The crosshair colour (crosshairColor) as #RRGGBB.
std::string crosshairColorHex(const CrosshairSpec& spec);
// CrosshairContent.implicitWidth (= implicitHeight).
double crosshairImplicitSize(const CrosshairSpec& spec);

// One Rectangle of the crosshair, in the content item's coordinates
// (rotation applied), drawn in this order.
struct CrosshairRect {
    Rect rect;
    Color fill;
    Color border;
    int borderWidth = 0;
    double opacity = 1;
};
std::vector<CrosshairRect> crosshairRects(const CrosshairSpec& spec);

class CrosshairWidget : public OverlayWidget {
public:
    CrosshairWidget(OverlayEnv& env, OverlayHost& host);

    Traits traits() const override;
    bool clickthrough() const override { return true; }  // `clickthrough: true`
    double minimumWidth() const override { return size_; }
    double minimumHeight() const override { return size_; }
    void drawContent(cairo_t* cr, const OverlayFrame& frame, bool overlayOpen) override;
    void configChanged() override;

    const CrosshairSpec& spec() const { return spec_; }
    // The CrosshairContent item (anchors.centerIn the content container).
    Rect contentItem(const OverlayFrame& frame) const;

private:
    std::string code_;
    CrosshairSpec spec_;
    double size_ = 0;
};

}  // namespace codenamemeep
