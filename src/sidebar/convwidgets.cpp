#include "sidebar/convwidgets.h"

#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>

#include "sidebar/converter.h"
#include "ui/loading.h"

namespace codenamemeep {

namespace {

constexpr double kButtonContentHeight = 17;  // TextMetrics("Abc"), rounded up by the RowLayout
constexpr double kButtonHPadding = 12;
constexpr double kButtonVPadding = 8;
constexpr double kFlowSpacing = 2;

double ceilWidth(double w) {
    return std::ceil(w - 1e-6);
}

double roundEdge(double v) {
    return std::floor(v + 0.5);
}

}  // namespace

double groupButtonImplicitWidth(const TextMeasurer& m, const Theme& theme, const std::string& icon,
                                const std::string& text) {
    const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.larger, 0);
    const TextStyle textStyle = styledText(theme, text, theme.pixelSize.small);
    return kButtonHPadding * 2 + ceilWidth(qtSymbolWidth(m, icon, iconStyle)) + 4 +
           ceilWidth(m.naturalWidth(text, textStyle));
}

void layoutGroupButton(const TextMeasurer& m, const Theme& theme, GroupButtonGeometry& b) {
    const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.larger, 0);
    const TextStyle textStyle = styledText(theme, b.text, theme.pixelSize.small);
    const double iconW = qtSymbolWidth(m, b.icon, iconStyle);
    const double textW = m.naturalWidth(b.text, textStyle);
    const double iconCell = ceilWidth(iconW);
    const double textCell = ceilWidth(textW);
    // contentItem RowLayout at the padding; cells grow in proportion to
    // their preferred widths, items keep theirs and sit at the cell start.
    const double rowX = b.rect.x + kButtonHPadding;
    const double rowY = b.rect.y + kButtonVPadding;
    const double rowW = b.rect.w - 2 * kButtonHPadding;
    const double factor = std::max(1.0, (rowW - 4) / (iconCell + textCell));
    const double textX = rowX + roundEdge(iconCell * factor + 4);
    const double iconH = m.lineHeight(iconStyle);
    const double textH = m.lineHeight(textStyle);
    const double iconItemY = rowY + roundEdge(kButtonContentHeight / 2);
    b.iconBox = {rowX + qtCenterOffset(iconCell, iconW), iconItemY + qtCenterOffset(0, iconH), iconW, iconH};
    b.textBox = {textX + qtCenterOffset(textCell, textW), rowY + qtCenterOffset(kButtonContentHeight, textH), textW,
                 textH};
}

double layoutGroupFlow(const TextMeasurer& m, const Theme& theme, std::vector<GroupButtonGeometry>& buttons,
                       double width) {
    double fx = 0;
    double fy = 0;
    double height = 0;
    for (GroupButtonGeometry& b : buttons) {
        const double w = groupButtonImplicitWidth(m, theme, b.icon, b.text);
        if (fx > 0 && fx + w > width) {
            fx = 0;
            fy += kGroupButtonHeight + kFlowSpacing;
        }
        b.rect = {fx, fy, w, kGroupButtonHeight};
        layoutGroupButton(m, theme, b);
        fx += w + kFlowSpacing;
        height = fy + kGroupButtonHeight;
    }
    // onYChanged: leftmost/rightmost follow the Flow's rows.
    for (size_t i = 0; i < buttons.size(); ++i) {
        buttons[i].leftmost = i == 0 || buttons[i - 1].rect.y != buttons[i].rect.y;
        buttons[i].rightmost = i + 1 == buttons.size() || buttons[i + 1].rect.y != buttons[i].rect.y;
    }
    return height;
}

ConvertSection layoutConvertSection(const TextMeasurer& m, const Theme& theme, const Rect& slot, double flowHeight,
                                    double scroll) {
    const TextStyle small = styledText(theme, "", theme.pixelSize.small);
    const double labelH = m.lineHeight(styledText(theme, "", theme.pixelSize.smaller));
    const double x = slot.x + kConvertMargin;
    const double w = slot.w - 2 * kConvertMargin;
    ConvertSection s;
    s.formatLabel = {x, slot.y + kConvertMargin - scroll, w, labelH};
    s.dropZone = {x, s.formatLabel.bottom() + kConvertSpacing, w, 100};
    s.convertLabel = {x, s.dropZone.bottom() + kConvertSpacing, ceilWidth(m.naturalWidth("Convert to:", small)),
                      m.lineHeight(small)};
    s.flow = {x, s.convertLabel.bottom() + kConvertFlowGap, w, flowHeight};
    return s;
}

void drawGroupButton(cairo_t* cr, const Theme& theme, Effects& fx, FxKey key, const GroupButtonGeometry& b,
                     bool toggled, bool hovered, bool down, double opacity) {
    const auto col = [&theme](const char* name) { return theme.color(name); };
    const Color target = toggled ? col(down ? "colPrimaryActive" : hovered ? "colPrimaryHover" : "colPrimary")
                               : col(down      ? "colSecondaryContainerActive"
                                     : hovered ? "colSecondaryContainerHover"
                                               : "colSecondaryContainer");
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    const Color fill = fx.color(key, target, fast);
    const double full = b.rect.h / 2;
    const double left = fx.value(key + 1, (toggled || b.leftmost) ? full : theme.rounding.unsharpenmore, fast);
    const double right = fx.value(key + 2, (toggled || b.rightmost) ? full : theme.rounding.unsharpenmore, fast);
    // Item opacity applies to the composited button.
    if (opacity < 1) cairo_push_group(cr);
    fillRounded(cr, b.rect, CornerRadii{left, right, right, left}, fill);
    const Color fg = col(toggled ? "colOnPrimary" : "colOnSecondaryContainer");
    drawText(cr, b.icon, materialSymbol(theme, theme.pixelSize.larger, 0), b.iconBox, fg, HAlign::Left, false);
    drawText(cr, b.text, styledText(theme, b.text, theme.pixelSize.small), b.textBox, fg, HAlign::Left, false);
    if (opacity < 1) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, opacity);
    }
}

void strokeInside(cairo_t* cr, const Rect& r, double radius, double width, const Color& c) {
    if (r.w <= width || r.h <= width || c.a <= 0) return;
    const double half = width / 2;
    cairo_new_path(cr);
    roundedRect(cr, {r.x + half, r.y + half, r.w - width, r.h - width}, radius - half);
    setColor(cr, c);
    cairo_set_line_width(cr, width);
    cairo_stroke(cr);
}

void drawXsSlider(cairo_t* cr, const Theme& theme, const Rect& slider, double position, bool pressed,
                  const std::vector<double>& stops, double trackHeight, const std::vector<double>& dividers) {
    const double vp = std::clamp(position, 0.0, 1.0);
    const double effW = slider.w - 8;
    const double handleW = pressed ? 1.5 : 3;
    const double trackH = trackHeight;
    const double trackRadius = trackH >= 30 ? 9 : trackH >= 18 ? 6 : trackH / 2;
    const double unsharpen = theme.rounding.unsharpen;
    const double trackY = slider.y + qtCenterOffset(slider.h, trackH);
    // The track in pieces: 2 px before and after each divider, 4 px around the handle.
    std::vector<double> left{0};
    std::vector<double> right{vp};
    for (double d : dividers) {
        if (std::abs(d - vp) * effW <= 4 + handleW / 2 - 2) continue;
        (d < vp ? left : right).push_back(d);
    }
    left.push_back(vp);
    right.push_back(1);
    const auto piece = [&](double x, double w, bool roundLeft, bool roundRight, const char* color) {
        if (w <= 0) return;
        const double l = roundLeft ? trackRadius : unsharpen;
        const double r = roundRight ? trackRadius : unsharpen;
        fillRounded(cr, {slider.x + x, trackY, w, trackH}, CornerRadii{l, r, r, l}, theme.color(color));
    };
    for (size_t i = 0; i + 1 < left.size(); ++i) {
        const double from = i > 0 ? left[i] * effW + 4 + 2 : 0;
        const double to = i + 2 < left.size() ? left[i + 1] * effW + 4 - 2 : vp * effW - handleW / 2;
        piece(from, to - from, i == 0, false, "colPrimary");
    }
    for (size_t i = 0; i + 1 < right.size(); ++i) {
        const double from = i > 0 ? right[i] * effW + 4 + 2 : vp * effW + 4 + handleW / 2 + 4;
        const double to = i + 2 < right.size() ? right[i + 1] * effW + 4 - 2 : slider.w;
        piece(from, to - from, false, i + 2 == right.size(), "colSecondaryContainer");
    }
    // TrackDots: dotColor past the handle, dotColorHighlighted under the fill.
    for (double stop : stops) {
        const Rect dot{slider.x + 4 + stop * effW - 1.5, slider.y + qtCenterOffset(slider.h, 3), 3, 3};
        fillRounded(cr, dot, 1.5, theme.m3(stop > vp ? "m3onSecondaryContainer" : "m3onPrimary"));
    }
    const double handleH = std::max(33.0, trackH + 9);
    fillRounded(cr, {slider.x + 4 + vp * effW - handleW / 2, slider.y + qtCenterOffset(slider.h, handleH), handleW, handleH},
                handleW / 2, theme.color("colPrimary"));
}

double xsSliderPositionAt(const Rect& slider, double x, double handleWidth) {
    const double available = slider.w - 8 - handleWidth;
    return std::clamp((x - slider.x - 4 - handleWidth / 2) / std::max(1.0, available), 0.0, 1.0);
}

void drawXsSliderTooltip(cairo_t* cr, const Theme& theme, const Rect& slider, double position,
                         const std::string& text) {
    const double vp = std::clamp(position, 0.0, 1.0);
    const TextStyle style = styledText(theme, text, theme.pixelSize.smaller);
    PangoLayout* layout = makeLayout(cr, text, style);
    PangoRectangle logical;
    pango_layout_get_pixel_extents(layout, nullptr, &logical);
    const double tw = logical.width;
    const double th = logical.height;
    // ToolTip over the handle: padding 10/5 around StyledToolTipContent
    // (which pads the text 10/5 again), 3 px above it.
    const Rect handle{slider.x + 4 + vp * (slider.w - 8) - 0.75, slider.y + 6, 1.5, 33};
    const double popupW = tw + 40;
    const double popupH = th + 20;
    const double px = handle.x + (handle.w - popupW) / 2;
    const double py = handle.y - popupH - 3;
    const Rect bg{std::round(px + 10), std::round(py + 5), tw + 20, th + 10};
    fillRounded(cr, bg, theme.rounding.verysmall, theme.color("colTooltip"));
    cairo_save(cr);
    setColor(cr, theme.color("colOnTooltip"));
    cairo_move_to(cr, bg.x + 10 - logical.x, bg.y + 5 - logical.y);
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr);
    g_object_unref(layout);
}

void drawConverterDropZone(cairo_t* cr, const Theme& theme, Effects& fx, FxKey key, const TextMeasurer& m,
                           const Rect& zone, const DropZoneLook& look) {
    using Status = ConvertStatus;
    const auto col = [&theme](const char* name) { return theme.color(name); };
    const Status status = look.status;

    Color bg = col("colLayer1");
    Color border = col("colOutline");
    switch (status) {
        case Status::Hover: bg = col("colPrimaryContainer"); border = col("colPrimary"); break;
        case Status::Converting: bg = col("colSecondaryContainer"); border = col("colSecondary"); break;
        case Status::Done: bg = col("colTertiaryContainer"); border = col("colTertiary"); break;
        case Status::Error:
            bg = col("colError");
            bg.a = 0.15;  // Qt.rgba(colError.r, .g, .b, 0.15)
            border = col("colError");
            break;
        case Status::Idle: break;
    }
    const double radius = theme.rounding.normal;
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    fillRounded(cr, zone, radius, fx.color(key, bg, fast));
    strokeInside(cr, zone, radius, status == Status::Hover ? 2 : 1, fx.color(key + 1, border, fast));

    Color accent = col("colOnLayer1");
    if (status == Status::Hover) accent = col("colPrimary");
    else if (status == Status::Done) accent = col("colTertiary");
    else if (status == Status::Error) accent = col("colError");

    if (status == Status::Converting) {
        if (look.spinner) {
            const double size = 48;
            const Rect box{zone.x + qtCenterOffset(zone.w, size), zone.y + qtCenterOffset(zone.h, size) - 14, size,
                           size};
            LoadingIndicatorState state;
            state.loading = true;
            state.elapsedMs = look.spinnerElapsedMs;
            drawMaterialLoadingIndicator(cr, box, state, col("colPrimary"), col("colOnPrimary"),
                                         theme.animationCurves.standard);
        }
    } else {
        const char* icon = status == Status::Hover  ? "download"
                         : status == Status::Done   ? "check_circle"
                         : status == Status::Error  ? "error"
                                                    : look.idleIcon;
        const TextStyle style = materialSymbol(theme, 32, status == Status::Done ? 1 : 0);
        const double w = qtSymbolWidth(m, icon, style);
        const double h = m.lineHeight(style);
        const Rect box{zone.x + qtCenterOffset(zone.w, w), zone.y + qtCenterOffset(zone.h, h) - 14, w, h};
        drawText(cr, icon, style, box, accent, HAlign::Left, false);
    }

    if (look.text.empty()) return;
    const TextStyle style = styledText(theme, look.text, theme.pixelSize.small);
    const double textW = zone.w - 24;
    PangoLayout* layout = makeWrappedLayout(cr, look.text, style, textW);
    pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);
    const double h = pango_layout_get_line_count(layout) * m.lineHeight(style);
    const double x = zone.x + qtCenterOffset(zone.w, textW);
    const double y = zone.y + qtCenterOffset(zone.h, h) + 22;
    cairo_save(cr);
    setColor(cr, withAlpha(accent, status == Status::Idle ? 0.6 : 1.0));
    cairo_move_to(cr, std::round(x), std::round(y));
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr);
    g_object_unref(layout);
}

}  // namespace codenamemeep
