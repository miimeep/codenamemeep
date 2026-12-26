// Widgets shared by the three Converter components (AudioConverter,
// ImageConverter, VideoCompressor): SelectionGroupButton geometry and
// drawing in a Flow, the XS StyledSlider with its stop indicators and
// tooltip, and the status-coloured drop zone.
#pragma once

#include <cairo.h>

#include <chrono>
#include <string>
#include <vector>

#include "foundation/theme.h"
#include "services/audioconvert.h"
#include "ui/effects.h"
#include "ui/paint.h"
#include "ui/types.h"

namespace codenamemeep {

// A SelectionGroupButton's items: its rect, the MaterialSymbol box and the
// StyledText box (RowLayout cells grow in proportion to their content).
struct GroupButtonGeometry {
    Rect rect;
    Rect iconBox;
    Rect textBox;
    std::string value;
    std::string text;
    std::string icon;
    bool leftmost = false;
    bool rightmost = false;
};

// SelectionGroupButton: padding 12/8, 19 px icon, 4 px spacing,
// TextMetrics("Abc") content height rounded up by the RowLayout.
inline constexpr double kGroupButtonHeight = 17 + 2 * 8;

// Fills icon/text boxes for a SelectionGroupButton at `rect`.
void layoutGroupButton(const TextMeasurer& m, const Theme& theme, GroupButtonGeometry& b);
// The button's implicit width.
double groupButtonImplicitWidth(const TextMeasurer& m, const Theme& theme, const std::string& icon,
                                const std::string& text);
// Flow { spacing: 2 } of SelectionGroupButtons at `width`, from (0, 0).
// Returns the Flow's height; leftmost/rightmost follow the rows.
double layoutGroupFlow(const TextMeasurer& m, const Theme& theme, std::vector<GroupButtonGeometry>& buttons,
                       double width);
// colPrimary when toggled, colSecondaryContainer otherwise (Hover/Active
// variants), full radius when toggled or at a row end, unsharpenmore
// elsewhere. `opacity` is the button's own (0.5 for a disabled Cancel).
// GroupButton.qml's Behaviors: colour and radii move with elementMoveFast,
// kept in `fx` under `key` (its `b` part is taken).
void drawGroupButton(cairo_t* cr, const Theme& theme, Effects& fx, FxKey key, const GroupButtonGeometry& b,
                     bool toggled, bool hovered, bool down, double opacity = 1);

// Rectangle { border.width: w }: the border is drawn inside the item.
void strokeInside(cairo_t* cr, const Rect& r, double radius, double width, const Color& c);

// The Convert section's column, the same for its Images and Audio sub-tabs so
// that nothing moves between them: the formats line, the drop zone,
// "Convert to:" and the format buttons, stacked from the top of `slot`.
inline constexpr double kConvertMargin = 8;
inline constexpr double kConvertSpacing = 10;
inline constexpr double kConvertFlowGap = 8;  // under "Convert to:"

struct ConvertSection {
    Rect formatLabel;
    Rect dropZone;
    Rect convertLabel;
    Rect flow;
};
// `scroll` moves the column up (the Images sub-tab's Flickable).
ConvertSection layoutConvertSection(const TextMeasurer& m, const Theme& theme, const Rect& slot, double flowHeight,
                                    double scroll = 0);

// StyledSlider { configuration: XS } (Basic style: 45 px tall, 4 px handle
// margins). `position` is visualPosition, `stops` the stop indicators'
// normalized positions.
inline constexpr double kXsSliderHeight = 45;
// `trackHeight`: the configuration (XS 12, S 18, M 30). `dividers`: gaps in
// the track (dividerValues).
void drawXsSlider(cairo_t* cr, const Theme& theme, const Rect& slider, double position, bool pressed,
                  const std::vector<double>& stops, double trackHeight = 12,
                  const std::vector<double>& dividers = {});
// Slider.position for a pointer at x (handle 3 px wide, 4 px padding).
double xsSliderPositionAt(const Rect& slider, double x, double handleWidth = 3);
// The StyledToolTip over the handle while pressed.
void drawXsSliderTooltip(cairo_t* cr, const Theme& theme, const Rect& slider, double position,
                         const std::string& text);

// A converter drop zone (radius normal; colours by dropStatus): background,
// border, the state icon (`idleIcon` when idle) or the 48 px loading
// indicator while converting with `spinner`, and the centred wrapped text
// 22 px below the centre (60 % opacity when idle).
struct DropZoneLook {
    ConvertStatus status = ConvertStatus::Idle;
    const char* idleIcon = "";
    std::string text;
    bool spinner = true;  // the loading indicator while converting
    double spinnerElapsedMs = 0;
};
// Its background and border colours move with elementMoveFast.
void drawConverterDropZone(cairo_t* cr, const Theme& theme, Effects& fx, FxKey key, const TextMeasurer& m,
                           const Rect& zone, const DropZoneLook& look);

}  // namespace codenamemeep
