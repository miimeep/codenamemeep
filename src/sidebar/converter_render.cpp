// Drawing for the Converter page (see converter.h). Colours, radii and text
// follow AudioConverter.qml and SelectionGroupButton/GroupButton.qml; the
// QML colour/radius Behaviors are not animated.
#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>

#include "sidebar/converter.h"
#include "ui/loading.h"

namespace codenamemeep {

namespace {

using Status = AudioConverterService::Status;

std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// Rectangle { border.width: w }: drawn inside the item.
void strokeInside(cairo_t* cr, const Rect& r, double radius, double width, const Color& c) {
    if (r.w <= width || r.h <= width || c.a <= 0) return;
    const double half = width / 2;
    cairo_new_path(cr);
    roundedRect(cr, {r.x + half, r.y + half, r.w - width, r.h - width}, radius - half);
    setColor(cr, c);
    cairo_set_line_width(cr, width);
    cairo_stroke(cr);
}

}  // namespace

void ConverterTab::draw(cairo_t* cr) {
    const ConverterLayout l = layout();
    cairo_save(cr);
    // SwipeView { clip: true } inside the rounded colLayer1 page.
    cairo_new_path(cr);
    roundedRect(cr, l.page, env_.theme.rounding.normal);
    cairo_clip(cr);
    const Color line = env_.theme.color("colOutlineVariant");
    for (const Rect& r : l.lines) fillRounded(cr, r, 0, line);
    drawAudio(cr, l);
    image_->draw(cr);
    image_->drawPopup(cr);
    cairo_restore(cr);
}

void ConverterTab::drawAudio(cairo_t* cr, const ConverterLayout& l) {
    const Theme& theme = env_.theme;
    const AudioConverterService& audio = env_.audio;
    const Status status = audio.status();
    const auto col = [&theme](const char* name) { return theme.color(name); };
    const Color onLayer1 = col("colOnLayer1");

    // formatLabel: smaller, centred, 40 % opacity.
    const std::string label = audio.formatLabel();
    drawText(cr, label, styledText(theme, label, theme.pixelSize.smaller), l.formatLabel, withAlpha(onLayer1, 0.4),
             HAlign::Center, false);

    // Drop zone.
    Color bg = col("colLayer1");
    Color border = col("colOutline");
    switch (status) {
        case Status::Hover:
            bg = col("colPrimaryContainer");
            border = col("colPrimary");
            break;
        case Status::Converting:
            bg = col("colSecondaryContainer");
            border = col("colSecondary");
            break;
        case Status::Done:
            bg = col("colTertiaryContainer");
            border = col("colTertiary");
            break;
        case Status::Error:
            bg = col("colError");
            bg.a = 0.15;  // Qt.rgba(colError.r, .g, .b, 0.15)
            border = col("colError");
            break;
        case Status::Idle:
            break;
    }
    const double radius = theme.rounding.normal;
    fillRounded(cr, l.dropZone, radius, bg);
    strokeInside(cr, l.dropZone, radius, status == Status::Hover ? 2 : 1, border);

    Color accent = onLayer1;
    if (status == Status::Hover) accent = col("colPrimary");
    else if (status == Status::Done) accent = col("colTertiary");
    else if (status == Status::Error) accent = col("colError");

    if (status == Status::Converting) {
        const double size = 48;
        const Rect box{l.dropZone.x + qtCenterOffset(l.dropZone.w, size),
                       l.dropZone.y + qtCenterOffset(l.dropZone.h, size) - 14, size, size};
        LoadingIndicatorState state;
        state.loading = true;
        state.elapsedMs = std::chrono::duration<double, std::milli>(Clock::now() - audio.convertingSince()).count();
        drawMaterialLoadingIndicator(cr, box, state, col("colPrimary"), col("colOnPrimary"),
                                     theme.animationCurves.standard);
    } else {
        const char* icon = status == Status::Hover  ? "download"
                         : status == Status::Done   ? "check_circle"
                         : status == Status::Error  ? "error"
                                                    : "music_note";
        const TextStyle style = materialSymbol(theme, 32, status == Status::Done ? 1 : 0);
        const double w = qtSymbolWidth(env_.measurer, icon, style);
        const double h = env_.measurer.lineHeight(style);
        const Rect box{l.dropZone.x + qtCenterOffset(l.dropZone.w, w), l.dropZone.y + qtCenterOffset(l.dropZone.h, h) - 14,
                       w, h};
        drawText(cr, icon, style, box, accent, HAlign::Left, false);
    }

    std::string text;
    const std::string format = upper(audio.selectedFormat());
    switch (status) {
        case Status::Idle:
            text = "Click or drop audio file(s) here\nto convert to " + (format.empty() ? "" : "." + format);
            break;
        case Status::Hover:
            text = "Release to convert to ." + format;
            break;
        default:
            text = audio.statusMessage();
            break;
    }
    if (!text.empty()) {
        const TextStyle style = styledText(theme, text, theme.pixelSize.small);
        PangoLayout* layout = makeWrappedLayout(cr, text, style, l.dropText.w);
        pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);
        const int lines = pango_layout_get_line_count(layout);
        const double h = lines * env_.measurer.lineHeight(style);
        const double y = l.dropZone.y + qtCenterOffset(l.dropZone.h, h) + 22;
        cairo_save(cr);
        setColor(cr, withAlpha(accent, status == Status::Idle ? 0.6 : 1.0));
        cairo_move_to(cr, std::round(l.dropText.x), std::round(y));
        pango_cairo_show_layout(cr, layout);
        cairo_restore(cr);
        g_object_unref(layout);
    }

    // "Convert to:"
    drawText(cr, "Convert to:", styledText(theme, "Convert to:", theme.pixelSize.small), l.convertLabel,
             withAlpha(onLayer1, 0.7), HAlign::Left, false);

    // Format buttons.
    const Hit hover = pointerInside_ ? hitTest(pointerX_, pointerY_) : Hit{};
    const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.larger, 0);
    for (size_t i = 0; i < l.buttons.size(); ++i) {
        const ConverterFormatButton& b = l.buttons[i];
        const bool toggled = audio.selectedFormat() == b.value;
        const bool down = pressed_.kind == HitKind::FormatButton && pressed_.index == i;
        const bool hovered = hover.kind == HitKind::FormatButton && hover.index == i;
        const Color fill = toggled ? col(down ? "colPrimaryActive" : hovered ? "colPrimaryHover" : "colPrimary")
                                   : col(down      ? "colSecondaryContainerActive"
                                         : hovered ? "colSecondaryContainerHover"
                                                   : "colSecondaryContainer");
        const double full = b.rect.h / 2;
        const double left = (toggled || b.leftmost) ? full : theme.rounding.unsharpenmore;
        const double right = (toggled || b.rightmost) ? full : theme.rounding.unsharpenmore;
        fillRounded(cr, b.rect, CornerRadii{left, right, right, left}, fill);
        const Color fg = col(toggled ? "colOnPrimary" : "colOnSecondaryContainer");
        drawText(cr, b.icon, iconStyle, b.iconBox, fg, HAlign::Left, false);
        drawText(cr, b.text, styledText(theme, b.text, theme.pixelSize.small), b.textBox, fg, HAlign::Left, false);
    }
}

}  // namespace codenamemeep
