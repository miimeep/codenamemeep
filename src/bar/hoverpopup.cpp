#include "bar/hoverpopup.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "bar/layout.h"

namespace codenamemeep {

namespace {

std::string fixed(double value, int digits) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", digits, value);
    return buf;
}

// BatteryPopup's formatTime: "1h, 5m" or "5m".
std::string formatTime(double seconds) {
    const auto total = static_cast<long long>(seconds);
    const long long h = total / 3600;
    const long long m = (total % 3600) / 60;
    return h > 0 ? std::to_string(h) + "h, " + std::to_string(m) + "m" : std::to_string(m) + "m";
}

std::string arg(std::string text, const std::string& value) {
    const size_t at = text.find("%1");
    if (at != std::string::npos) text.replace(at, 2, value);
    return text;
}

}  // namespace

std::string formatUptime(double seconds) {
    const auto s = static_cast<long long>(std::max(0.0, seconds));
    const long long days = s / 86400;
    const long long hours = (s % 86400) / 3600;
    const long long minutes = (s % 3600) / 60;
    std::string out;
    if (days > 0) out += std::to_string(days) + "d";
    if (hours > 0) out += (out.empty() ? "" : ", ") + std::to_string(hours) + "h";
    if (minutes > 0 || out.empty()) out += (out.empty() ? "" : ", ") + std::to_string(minutes) + "m";
    return out;
}

HoverPopupContent batteryPopupContent(const BatteryInfo& b, const Translation& tr) {
    PopupColumn column;
    column.headerIcon = "battery_android_full";
    column.headerLabel = tr.tr("Battery");
    const bool full = b.chargeState == 4;
    const double timeValue = b.charging ? b.timeToFull : b.timeToEmpty;
    if (!(full || timeValue <= 0 || b.energyRate <= 0.01)) {
        column.rows.push_back({"schedule", b.charging ? tr.tr("Time to full:") : tr.tr("Time to empty:"),
                               formatTime(timeValue)});
    }
    if (!(!full && b.energyRate == 0)) {
        column.rows.push_back({"bolt",
                               full ? tr.tr("Fully charged")
                                    : b.chargeState == 1 ? tr.tr("Charging:") : tr.tr("Discharging:"),
                               full ? "" : fixed(b.energyRate, 2) + "W"});
    }
    column.rows.push_back({"heart_check", tr.tr("Health:"), fixed(b.health, 1) + "%"});
    return {{column}, 12};
}

HoverPopupContent resourcesPopupContent(const ResourceUsage& u, const Translation& tr) {
    auto block = [&](const char* icon, const char* label, double used, double free, double total) {
        PopupColumn column;
        column.headerIcon = icon;
        column.headerLabel = label;
        column.headerGap = 8;
        column.stretchRows = false;  // a plain Column: each row at its implicit width
        column.rows = {{"clock_loader_60", tr.tr("Used:"), kbToGbString(used)},
                       {"check_circle", tr.tr("Free:"), kbToGbString(free)},
                       {"empty_dashboard", tr.tr("Total:"), kbToGbString(total)}};
        return column;
    };
    HoverPopupContent content;
    content.columns.push_back(block("memory", "RAM", u.memoryTotalKb - u.memoryFreeKb, u.memoryFreeKb, u.memoryTotalKb));
    // visible: ResourceUsage.swapTotal > 0 (the reader reports 1 when there is no SwapTotal line)
    if (u.swapTotalKb > 1) {
        content.columns.push_back(block("swap_horiz", "Swap", u.swapTotalKb - u.swapFreeKb, u.swapFreeKb, u.swapTotalKb));
    }
    PopupColumn cpu;
    cpu.headerIcon = "planner_review";
    cpu.headerLabel = "CPU";
    cpu.headerGap = 8;
    cpu.stretchRows = false;
    cpu.rows = {{"bolt", tr.tr("Load:"), std::to_string(static_cast<int>(std::lround(u.cpuUsage * 100))) + "%"}};
    content.columns.push_back(cpu);
    content.columnSpacing = 12;
    return content;
}

HoverPopupContent clockPopupContent(std::time_t now, double uptimeSeconds, const std::vector<TodoItem>& todos,
                                    const Translation& tr) {
    PopupColumn column;
    column.headerIcon = "calendar_month";
    column.headerLabel = formatDateTime(now, "dddd, MMMM dd, yyyy");
    column.rows.push_back({"timelapse", tr.tr("System uptime:"), formatUptime(uptimeSeconds)});
    column.rows.push_back({"checklist", tr.tr("To Do:"), ""});
    // getUpcomingTodos(): the first five unfinished ones.
    std::vector<const TodoItem*> open;
    for (const TodoItem& item : todos) {
        if (!item.done) open.push_back(&item);
    }
    if (open.empty()) {
        column.trailingText = tr.tr("No pending tasks");
    } else {
        for (size_t i = 0; i < open.size() && i < 5; ++i) {
            if (i) column.trailingText += '\n';
            column.trailingText += "  " + std::to_string(i + 1) + ". " + open[i]->content;
        }
        if (open.size() > 5) {
            column.trailingText += "\n  " + arg(tr.tr("... and %1 more"), std::to_string(open.size() - 5));
        }
    }
    return {{column}, 12};
}

HoverPopupLayout layoutHoverPopup(const HoverPopupContent& content, const Theme& theme, const TextMeasurer& measurer) {
    constexpr double kMargin = 10;  // popupBackground.margin
    const double iconSize = theme.pixelSize.large;
    // StyledPopupHeaderRow: DemiBold symbol and text (normal size).
    const TextStyle headerText{theme.fontFamily.main, static_cast<double>(theme.pixelSize.normal), "wght=600,wdth=100"};
    const TextStyle headerIcon = materialSymbol(theme, iconSize, 0, 600);
    const TextStyle rowIcon = materialSymbol(theme, iconSize, 0);
    auto rowText = [&](const std::string& text) { return styledText(theme, text, theme.pixelSize.small); };
    auto width = [&](const std::string& text, const TextStyle& style) {
        return std::ceil(measurer.naturalWidth(text, style));
    };
    const double headerHeight = std::max(measurer.lineHeight(headerIcon), measurer.lineHeight(headerText));

    struct ColumnBox {
        double width = 0;
        double height = 0;
        std::vector<double> rowWidths;
    };
    std::vector<ColumnBox> boxes;
    for (const PopupColumn& column : content.columns) {
        ColumnBox box;
        box.width = iconSize + 5 + width(column.headerLabel, headerText);
        box.height = headerHeight;
        for (size_t i = 0; i < column.rows.size(); ++i) {
            const PopupValueRow& row = column.rows[i];
            double w = iconSize + 4 + width(row.label, rowText(row.label));
            if (!row.value.empty()) w += 4 + width(row.value, rowText(row.value));
            box.rowWidths.push_back(w);
            box.width = std::max(box.width, w);
            const double h = std::max(measurer.lineHeight(rowIcon), measurer.lineHeight(rowText(row.label)));
            box.height += (i == 0 ? column.headerGap : column.rowGap) + h;
        }
        if (!column.trailingText.empty()) {
            size_t lines = 1;
            size_t start = 0;
            for (size_t nl; (nl = column.trailingText.find('\n', start)) != std::string::npos; start = nl + 1) {
                box.width = std::max(box.width, width(column.trailingText.substr(start, nl - start),
                                                      rowText(column.trailingText)));
                ++lines;
            }
            box.width = std::max(box.width, width(column.trailingText.substr(start), rowText(column.trailingText)));
            box.height += static_cast<double>(lines) * measurer.lineHeight(rowText(column.trailingText));
        }
        boxes.push_back(std::move(box));
    }
    double contentWidth = 0;
    double contentHeight = 0;
    for (size_t i = 0; i < boxes.size(); ++i) {
        contentWidth += boxes[i].width + (i ? content.columnSpacing : 0);
        contentHeight = std::max(contentHeight, boxes[i].height);
    }

    HoverPopupLayout l;
    const double margin = theme.sizes.elevationMargin;
    l.background = {margin, margin, std::ceil(contentWidth + kMargin * 2), std::ceil(contentHeight + kMargin * 2)};
    l.windowWidth = l.background.w + margin * 2;
    l.windowHeight = l.background.h + margin * 2;
    // anchors.centerIn: parent
    double x = std::round(l.background.x + (l.background.w - contentWidth) / 2);
    const double top = std::round(l.background.y + (l.background.h - contentHeight) / 2);
    for (size_t c = 0; c < content.columns.size(); ++c) {
        const PopupColumn& column = content.columns[c];
        const ColumnBox& box = boxes[c];
        double y = top;
        l.ops.push_back({PopupOp::Kind::Symbol, {x, y, iconSize, headerHeight}, column.headerIcon, {}, iconSize, 600});
        l.ops.push_back({PopupOp::Kind::Text,
                         {x + iconSize + 5, y, width(column.headerLabel, headerText), headerHeight},
                         column.headerLabel, headerText});
        y += headerHeight;
        for (size_t i = 0; i < column.rows.size(); ++i) {
            const PopupValueRow& row = column.rows[i];
            const TextStyle style = rowText(row.label);
            const double h = std::max(measurer.lineHeight(rowIcon), measurer.lineHeight(style));
            y += i == 0 ? column.headerGap : column.rowGap;
            l.ops.push_back({PopupOp::Kind::Symbol, {x, y, iconSize, h}, row.icon, {}, iconSize, 0});
            const double labelX = x + iconSize + 4;
            l.ops.push_back({PopupOp::Kind::Text, {labelX, y, width(row.label, style), h}, row.label, style});
            if (!row.value.empty()) {
                const TextStyle valueStyle = rowText(row.value);
                const double valueWidth = width(row.value, valueStyle);
                const double rowRight = x + (column.stretchRows ? box.width : box.rowWidths[i]);
                l.ops.push_back({PopupOp::Kind::Text, {rowRight - valueWidth, y, valueWidth, h}, row.value,
                                 valueStyle, 0, 0, true});
            }
            y += h;
        }
        if (!column.trailingText.empty()) {
            const TextStyle style = rowText(column.trailingText);
            const double lineHeight = measurer.lineHeight(style);
            size_t start = 0;
            while (true) {
                const size_t nl = column.trailingText.find('\n', start);
                const std::string line = column.trailingText.substr(start, nl == std::string::npos ? nl : nl - start);
                l.ops.push_back({PopupOp::Kind::Text, {x, y, box.width, lineHeight}, line, style});
                y += lineHeight;
                if (nl == std::string::npos) break;
                start = nl + 1;
            }
        }
        x += box.width + content.columnSpacing;
    }
    return l;
}

HoverPopupLayout layoutWeatherPopup(const WeatherData& d, const Theme& theme, const TextMeasurer& measurer,
                                    const Translation& tr) {
    constexpr double kMargin = 10;
    const auto width = [&](const std::string& text, const TextStyle& style) {
        return std::ceil(measurer.naturalWidth(text, style));
    };
    const auto text = [&](const std::string& s, double px, int weight = 0) {
        TextStyle style = styledText(theme, s, px);
        if (weight) style.variations = "wght=" + std::to_string(weight) + ",wdth=100";
        return style;
    };
    // Header: location_on + city (Medium), then the temperatures (smaller).
    const TextStyle cityStyle = text(d.city, theme.pixelSize.normal, 500);
    const TextStyle pinIcon = materialSymbol(theme, theme.pixelSize.large, 0, 500);
    const std::string temps = d.temp + " \u2022 " + arg(tr.tr("Feels like %1"), d.tempFeelsLike);
    const TextStyle tempStyle = text(temps, theme.pixelSize.smaller);
    const double cityRowH = std::max(measurer.lineHeight(pinIcon), measurer.lineHeight(cityStyle));
    const double cityRowW = theme.pixelSize.large + 6 + width(d.city, cityStyle);
    const double headerW = std::max(cityRowW, width(temps, tempStyle));
    const double headerH = cityRowH + 2 + measurer.lineHeight(tempStyle);

    struct Card {
        const char* symbol;
        std::string title;
        std::string value;
    };
    const std::vector<Card> cards = {
        {"wb_sunny", tr.tr("UV Index"), d.uv},
        {"air", tr.tr("Wind"), "(" + d.windDir + ") " + d.wind},
        {"rainy_light", tr.tr("Precipitation"), d.precip},
        {"humidity_low", tr.tr("Humidity"), d.humidity},
        {"visibility", tr.tr("Visibility"), d.visib},
        {"readiness_score", tr.tr("Pressure"), d.press},
        {"wb_twilight", tr.tr("Sunrise"), d.sunrise},
        {"bedtime", tr.tr("Sunset"), d.sunset},
    };
    const TextStyle cardIcon = materialSymbol(theme, theme.pixelSize.normal, 0);
    double cardW = 0;
    double cardInnerH = 0;
    for (const Card& c : cards) {
        const TextStyle titleStyle = text(c.title, theme.pixelSize.smaller);
        const TextStyle valueStyle = text(c.value, theme.pixelSize.small);
        const double row = theme.pixelSize.normal + 5 + width(c.title, titleStyle);
        cardW = std::max(cardW, std::max(row, width(c.value, valueStyle)) + 14 * 2);
        const double rowH = std::max(measurer.lineHeight(cardIcon), measurer.lineHeight(titleStyle));
        cardInnerH = std::max(cardInnerH, rowH - 10 + measurer.lineHeight(valueStyle));
    }
    const double cardH = cardInnerH + 14 * 2;
    const double gridW = cardW * 2 + 5;
    const double gridH = cardH * 4 + 5 * 3;
    const std::string footer = arg(tr.tr("Last refresh: %1"), d.lastRefresh);
    const TextStyle footerStyle = text(footer, theme.pixelSize.smaller, 500);
    const double contentW = std::max({headerW, gridW, width(footer, footerStyle)});
    const double contentH = headerH + 5 + gridH + 5 + measurer.lineHeight(footerStyle);

    HoverPopupLayout l;
    const double margin = theme.sizes.elevationMargin;
    l.background = {margin, margin, std::ceil(contentW + kMargin * 2), std::ceil(contentH + kMargin * 2)};
    l.windowWidth = l.background.w + margin * 2;
    l.windowHeight = l.background.h + margin * 2;
    const double left = std::round(l.background.x + (l.background.w - contentW) / 2);
    double y = std::round(l.background.y + (l.background.h - contentH) / 2);
    const auto centered = [&](double w) { return std::round(left + (contentW - w) / 2); };
    double x = centered(cityRowW);
    const double large = theme.pixelSize.large;
    l.ops.push_back({PopupOp::Kind::Symbol, {x, y, large, cityRowH}, "location_on", {}, large, 500});
    l.ops.push_back({PopupOp::Kind::Text, {x + large + 6, y, width(d.city, cityStyle), cityRowH}, d.city, cityStyle});
    y += cityRowH + 2;
    l.ops.push_back({PopupOp::Kind::Text, {centered(width(temps, tempStyle)), y, width(temps, tempStyle),
                                           measurer.lineHeight(tempStyle)},
                     temps, tempStyle});
    y += measurer.lineHeight(tempStyle) + 5;
    const double gridX = centered(gridW);
    for (size_t i = 0; i < cards.size(); ++i) {
        const Card& c = cards[i];
        const Rect box{gridX + static_cast<double>(i % 2) * (cardW + 5), y + static_cast<double>(i / 2) * (cardH + 5),
                       cardW, cardH};
        l.ops.push_back({PopupOp::Kind::Card, box, "", {}});
        const TextStyle titleStyle = text(c.title, theme.pixelSize.smaller);
        const TextStyle valueStyle = text(c.value, theme.pixelSize.small);
        const double rowH = std::max(measurer.lineHeight(cardIcon), measurer.lineHeight(titleStyle));
        const double rowW = theme.pixelSize.normal + 5 + width(c.title, titleStyle);
        const double top = box.y + (box.h - cardInnerH) / 2;
        const double rx = std::round(box.x + (box.w - rowW) / 2);
        l.ops.push_back({PopupOp::Kind::Symbol, {rx, top, static_cast<double>(theme.pixelSize.normal), rowH}, c.symbol,
                         {}, static_cast<double>(theme.pixelSize.normal), 0});
        l.ops.push_back({PopupOp::Kind::Text, {rx + theme.pixelSize.normal + 5, top, width(c.title, titleStyle), rowH},
                         c.title, titleStyle});
        const double vw = width(c.value, valueStyle);
        l.ops.push_back({PopupOp::Kind::Text, {std::round(box.x + (box.w - vw) / 2), top + rowH - 10, vw,
                                               measurer.lineHeight(valueStyle)},
                         c.value, valueStyle});
    }
    y += gridH + 5;
    const double fw = width(footer, footerStyle);
    l.ops.push_back({PopupOp::Kind::Text, {centered(fw), y, fw, measurer.lineHeight(footerStyle)}, footer, footerStyle});
    return l;
}

void drawHoverPopup(cairo_t* cr, const Theme& theme, const HoverPopupLayout& l) {
    const double radius = theme.rounding.small;
    drawShadow(cr, l.background, radius, theme.color("colShadow"), 0.9 * theme.sizes.elevationMargin);
    fillRounded(cr, l.background, radius, theme.m3("m3surfaceContainer"));
    const Rect& b = l.background;
    cairo_new_path(cr);
    roundedRect(cr, {b.x + 0.5, b.y + 0.5, b.w - 1, b.h - 1}, radius - 0.5);
    setColor(cr, theme.color("colLayer0Border"));
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    const Color color = theme.color("colOnSurfaceVariant");
    for (const PopupOp& op : l.ops) {
        if (op.kind == PopupOp::Kind::Card) {
            fillRounded(cr, op.box, theme.rounding.small, theme.color("colSurfaceContainerHigh"));
        } else if (op.kind == PopupOp::Kind::Symbol) {
            drawSymbol(cr, op.text, theme, op.iconSize, op.box, color);
        } else {
            drawText(cr, op.text, op.style, op.box, color, HAlign::Left, false);
        }
    }
}

}  // namespace codenamemeep
