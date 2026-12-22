// The bar's hover popups: StyledPopup.qml with BatteryPopup, ResourcesPopup
// and ClockWidgetPopup as content. The content is a few columns of a header
// row (StyledPopupHeaderRow) and value rows (StyledPopupValueRow).
#pragma once

#include <cairo/cairo.h>

#include <ctime>
#include <string>
#include <vector>

#include "bar/system.h"
#include "foundation/i18n.h"
#include "foundation/theme.h"
#include "services/todo.h"
#include "services/weather.h"
#include "ui/paint.h"
#include "ui/types.h"

namespace codenamemeep {

enum class HoverPopupKind { None, Battery, Resources, Clock, Weather };

struct PopupValueRow {
    std::string icon;
    std::string label;
    std::string value;  // "" hides the value text
};

struct PopupColumn {
    std::string headerIcon;
    std::string headerLabel;
    double headerGap = 4;     // between the header and the first row
    double rowGap = 4;
    bool stretchRows = true;  // rows in a ColumnLayout fill its width (value right-aligned)
    std::vector<PopupValueRow> rows;
    std::string trailingText;  // ClockWidgetPopup's to-do list, right under the last row
};

struct HoverPopupContent {
    std::vector<PopupColumn> columns;
    double columnSpacing = 12;
};

HoverPopupContent batteryPopupContent(const BatteryInfo& battery, const Translation& tr);
HoverPopupContent resourcesPopupContent(const ResourceUsage& usage, const Translation& tr);
// `uptimeSeconds` from /proc/uptime.
HoverPopupContent clockPopupContent(std::time_t now, double uptimeSeconds, const std::vector<TodoItem>& todos,
                                    const Translation& tr);
// DateTime.qml's uptime: "1d, 2h, 3m", parts that are 0 left out (minutes always when alone).
std::string formatUptime(double seconds);

struct PopupOp {
    enum class Kind { Symbol, Text, Card } kind = Kind::Text;  // Card: WeatherCard's background
    Rect box;
    std::string text;
    TextStyle style;   // Text
    double iconSize = 0;  // Symbol
    int weight = 0;       // Symbol weight override (0: MaterialSymbol's default)
    bool rightAlign = false;
};

struct HoverPopupLayout {
    Rect background;     // in window coordinates (elevationMargin inset)
    double windowWidth = 0;
    double windowHeight = 0;
    std::vector<PopupOp> ops;  // relative to the window
};

HoverPopupLayout layoutHoverPopup(const HoverPopupContent& content, const Theme& theme, const TextMeasurer& measurer);
// WeatherPopup.qml: the place and temperatures, eight WeatherCards in two
// columns, the last refresh.
HoverPopupLayout layoutWeatherPopup(const WeatherData& data, const Theme& theme, const TextMeasurer& measurer,
                                    const Translation& tr);
void drawHoverPopup(cairo_t* cr, const Theme& theme, const HoverPopupLayout& layout);

}  // namespace codenamemeep
