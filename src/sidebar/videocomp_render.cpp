// Drawing for VideoCompressorView (see videocomp.h). Colours, radii and
// text follow VideoCompressor.qml and the Styled* widgets it uses (Basic
// style); the QML colour/opacity/value Behaviors are not animated.
#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>

#include "sidebar/converter.h"
#include "sidebar/videocomp.h"

namespace codenamemeep {

namespace {

using Status = ConvertStatus;

}  // namespace

void VideoCompressorView::draw(cairo_t* cr, Clock::time_point now) {
    fx_.begin(now);
    const VideoCompLayout l = layout();
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    const VideoCompressorService& s = env_.service;
    const Color onLayer1 = theme.color("colOnLayer1");
    const Status status = s.status();
    const bool converting = status == Status::Converting;
    const bool progress = converting && s.progressFraction() > 0;

    cairo_save(cr);
    cairo_rectangle(cr, slot_.x, slot_.y, slot_.w, slot_.h);
    cairo_clip(cr);

    const std::string format = "MP4 \u00b7 H.264 + AAC";
    drawText(cr, format, styledText(theme, format, theme.pixelSize.smaller), l.formatLabel, withAlpha(onLayer1, 0.4),
             HAlign::Center, false);

    // Drop zone.
    DropZoneLook look;
    look.status = status;
    look.idleIcon = "movie";
    look.spinner = !progress;
    look.spinnerElapsedMs = std::chrono::duration<double, std::milli>(Clock::now() - s.convertingSince()).count();
    switch (status) {
        case Status::Idle:
            look.text = "Click or drop video file(s) here\ncompress to ~" + s.sizeLabel() + " MB MP4";
            break;
        case Status::Hover:
            look.text = "Release to compress to ~" + s.sizeLabel() + " MB MP4";
            break;
        case Status::Converting:
            look.text = progress ? "Compressing\u2026 " +
                                       std::to_string(static_cast<long long>(std::floor(s.progressFraction() * 100 + 0.5))) + "%"
                                 : s.statusMessage();
            break;
        default:
            look.text = s.statusMessage();
            break;
    }
    drawConverterDropZone(cr, theme, fx_, fxKey(1), m, l.dropZone, look);

    if (progress) {
        // StyledProgressBar (not wavy): the fill, the track after a 4 px gap,
        // and the 4 px stop point at the end.
        const Rect& bar = l.progressBar;
        const double p = std::clamp(s.progressFraction(), 0.0, 1.0);
        const Color highlight = theme.color("colPrimary");
        if (bar.w * p > 0) fillRounded(cr, {bar.x, bar.y, bar.w * p, bar.h}, bar.h / 2, highlight);
        const double trackW = (1 - p) * bar.w - 4;
        if (trackW > 0) fillRounded(cr, {bar.right() - trackW, bar.y, trackW, bar.h}, bar.h / 2,
                                    theme.m3("m3secondaryContainer"));
        fillRounded(cr, {bar.right() - 4, bar.y, 4, 4}, 2, highlight);
    }

    drawText(cr, "Target size:", styledText(theme, "Target size:", theme.pixelSize.small), l.targetLabel,
             withAlpha(onLayer1, 0.7), HAlign::Left, false);

    std::vector<double> stops;
    for (double v : videoSizeOptions()) {
        stops.push_back((v - VideoCompressorService::kSliderFrom) /
                        (VideoCompressorService::kSliderTo - VideoCompressorService::kSliderFrom));
    }
    drawXsSlider(cr, theme, l.slider, s.sliderPosition(), sliderDragging_, stops);
    drawSizeSlot(cr, l);

    drawText(cr, "Preset:", styledText(theme, "Preset:", theme.pixelSize.small), l.presetLabel,
             withAlpha(onLayer1, 0.7), HAlign::Left, false);

    const Hit hover = pointerInside_ ? hitTest(pointerX_, pointerY_) : Hit{};
    for (size_t i = 0; i < l.presets.size(); ++i) {
        const GroupButtonGeometry& b = l.presets[i];
        const bool hovered = hover.kind == HitKind::Preset && hover.index == i;
        const bool down = hovered && pressed_.kind == HitKind::Preset && pressed_.index == i;
        drawGroupButton(cr, theme, fx_, fxKey(0, i), b, s.selectedPreset() == b.value, hovered, down);
    }
    // Cancel: toggled and enabled only while converting, 50 % otherwise.
    const bool cancelHovered = converting && hover.kind == HitKind::Cancel;
    drawGroupButton(cr, theme, fx_, fxKey(2), l.cancel, converting, cancelHovered, cancelHovered && pressed_.kind == HitKind::Cancel,
                    converting ? 1.0 : 0.5);
    fx_.end();
    cairo_restore(cr);

    // The slider's ToolTip is a popup above the page's clip.
    if (sliderDragging_) {
        drawXsSliderTooltip(cr, theme, l.slider, s.sliderPosition(),
                            std::to_string(static_cast<long long>(std::floor(s.sliderValue() + 0.5))));
    }
}

void VideoCompressorView::drawSizeSlot(cairo_t* cr, const VideoCompLayout& l) {
    const Theme& theme = env_.theme;
    const VideoCompressorService& s = env_.service;
    const Rect& slot = l.sizeSlot;
    if (!s.sizeEditing()) {
        // StyledText, right-aligned, colPrimary at full opacity while hovered.
        const std::string text = s.sizeLabel() + " MB";
        const TextStyle style = styledText(theme, text, theme.pixelSize.small);
        const double w = env_.measurer.naturalWidth(text, style);
        const bool hovered = pointerInside_ && hitTest(pointerX_, pointerY_).kind == HitKind::SizeLabel;
        const Color color = hovered ? theme.color("colPrimary") : withAlpha(theme.color("colOnLayer1"), 0.7);
        drawText(cr, text, style, {slot.right() - w, slot.y, w, slot.h}, color, HAlign::Left, false);
        return;
    }
    // StyledTextInput (native rendering, full hinting), right-aligned, with
    // the 1 px cursor while the window has focus.
    const std::string& text = s.sizeEditText();
    const TextStyle style = styledText(theme, text, theme.pixelSize.small);
    PangoLayout* layout = makeLayout(cr, text, style);
    PangoRectangle logical;
    pango_layout_get_extents(layout, nullptr, &logical);
    const double textW = logical.width / static_cast<double>(PANGO_SCALE);
    const double lineH = logical.height / static_cast<double>(PANGO_SCALE);
    const size_t caret = std::min(cursor_, text.size());
    PangoRectangle strong;
    pango_layout_get_cursor_pos(layout, static_cast<int>(caret), &strong, nullptr);
    const double caretX = strong.x / static_cast<double>(PANGO_SCALE);
    // Right alignment keeps room for the cursor at the end of the line.
    const double x = std::round(slot.right() - textW - 1);
    const double y = std::round(slot.y + (slot.h - lineH) / 2);
    cairo_save(cr);
    setColor(cr, theme.color("colOnLayer1"));
    cairo_move_to(cr, x - logical.x / static_cast<double>(PANGO_SCALE), y);
    pango_cairo_show_layout(cr, layout);
    if (windowFocused_ && cursorVisible_) {
        cairo_rectangle(cr, std::round(x + caretX), y, 1, lineH);
        cairo_fill(cr);
    }
    cairo_restore(cr);
    g_object_unref(layout);
}

}  // namespace codenamemeep
