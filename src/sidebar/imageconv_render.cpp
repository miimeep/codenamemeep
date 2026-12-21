// Drawing for ImageConverterView (see imageconv.h). Colours, radii and text
// follow ImageConverter.qml and the Styled* widgets it uses (Basic style);
// the QML colour/size Behaviors are not animated.
#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>

#include "sidebar/converter.h"
#include "sidebar/imageconv.h"
#include "ui/loading.h"

namespace codenamemeep {

namespace {

using Mode = ImageConverterService::Mode;
using Status = ConvertStatus;

std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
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

std::string times(int a, int b) {
    return std::to_string(a) + " \u00d7 " + std::to_string(b);
}

// Basic-style palette roles (QPalette::Mid / Dark) for the ScrollBar.
const Color kPaletteMid{0xbd / 255.0, 0xbd / 255.0, 0xbd / 255.0, 1};
const Color kPaletteDark{0x9f / 255.0, 0x9f / 255.0, 0x9f / 255.0, 1};

}  // namespace

void ImageConverterView::draw(cairo_t* cr) {
    const ImageConvLayout l = layout();
    // An invisible item loses activeFocus; a hidden ComboBox closes its popup.
    if (focusedField_ && !l.resizeLoaded) focusedField_ = 0;
    if (popup_ >= 0 && !l.upscaleLoaded) popup_ = -1;
    if (l.contentY != contentY_) contentY_ = l.contentY;
    ensurePreview(l);

    const Theme& theme = env_.theme;
    const ImageConverterService& s = env_.service;
    const Color onLayer1 = theme.color("colOnLayer1");

    cairo_save(cr);
    // Flickable { clip: true }
    cairo_rectangle(cr, slot_.x, slot_.y, slot_.w, slot_.h);
    cairo_clip(cr);

    const std::string label =
        s.mode() == Mode::Upscale ? "Real-ESRGAN \u00b7 Vulkan" : "PNG \u00b7 JPG \u00b7 WEBP \u00b7 AVIF \u00b7 BMP \u00b7 GIF \u00b7 PDF \u00b7 TIFF";
    drawText(cr, label, styledText(theme, label, theme.pixelSize.smaller), l.formatLabel, withAlpha(onLayer1, 0.4),
             HAlign::Center, false);

    const Hit hover = pointerInside_ ? hitTest(pointerX_, pointerY_) : Hit{};
    for (size_t i = 0; i < 3; ++i) {
        const bool toggled = static_cast<size_t>(s.mode()) == i;
        drawGroupButton(cr, l.modes[i], toggled, hover.kind == HitKind::Mode && hover.index == i,
                        pressed_.kind == HitKind::Mode && pressed_.index == i && hover == pressed_);
    }

    if (l.convert) drawConvert(cr, l);
    else if (l.dropArea) drawDropArea(cr, l.dropZone, false);
    else if (l.resizeLoaded) drawResize(cr, l);
    else if (l.upscaleLoaded) drawUpscale(cr, l);

    drawScrollBar(cr, l);
    cairo_restore(cr);

    if (l.delayRow && sliderDragging_) drawSliderTooltip(cr, l.slider);
}

void ImageConverterView::drawGroupButton(cairo_t* cr, const GroupButtonGeometry& b, bool toggled, bool hovered,
                                         bool down) {
    const Theme& theme = env_.theme;
    const auto col = [&theme](const char* name) { return theme.color(name); };
    const Color fill = toggled ? col(down ? "colPrimaryActive" : hovered ? "colPrimaryHover" : "colPrimary")
                               : col(down      ? "colSecondaryContainerActive"
                                     : hovered ? "colSecondaryContainerHover"
                                               : "colSecondaryContainer");
    const double full = b.rect.h / 2;
    const double left = (toggled || b.leftmost) ? full : theme.rounding.unsharpenmore;
    const double right = (toggled || b.rightmost) ? full : theme.rounding.unsharpenmore;
    fillRounded(cr, b.rect, CornerRadii{left, right, right, left}, fill);
    const Color fg = col(toggled ? "colOnPrimary" : "colOnSecondaryContainer");
    drawText(cr, b.icon, materialSymbol(theme, theme.pixelSize.larger, 0), b.iconBox, fg, HAlign::Left, false);
    drawText(cr, b.text, styledText(theme, b.text, theme.pixelSize.small), b.textBox, fg, HAlign::Left, false);
}

void ImageConverterView::drawDropArea(cairo_t* cr, const Rect& area, bool convertZone) {
    const Theme& theme = env_.theme;
    const ImageConverterService& s = env_.service;
    const Status status = s.status();
    const auto col = [&theme](const char* name) { return theme.color(name); };
    const Color onLayer1 = col("colOnLayer1");

    Color bg = col("colLayer1");
    Color border = col("colOutline");
    switch (status) {
        case Status::Hover: bg = col("colPrimaryContainer"); border = col("colPrimary"); break;
        case Status::Converting: bg = col("colSecondaryContainer"); border = col("colSecondary"); break;
        case Status::Done: bg = col("colTertiaryContainer"); border = col("colTertiary"); break;
        case Status::Error:
            bg = col("colError");
            bg.a = 0.15;
            border = col("colError");
            break;
        case Status::Idle: break;
    }
    const double radius = theme.rounding.normal;
    fillRounded(cr, area, radius, bg);
    strokeInside(cr, area, radius, status == Status::Hover ? 2 : 1, border);

    Color accent = onLayer1;
    if (status == Status::Hover) accent = col("colPrimary");
    else if (status == Status::Done) accent = col("colTertiary");
    else if (status == Status::Error) accent = col("colError");

    if (status == Status::Converting) {
        const double size = 48;
        const Rect box{area.x + qtCenterOffset(area.w, size), area.y + qtCenterOffset(area.h, size) - 14, size, size};
        LoadingIndicatorState state;
        state.elapsedMs = std::chrono::duration<double, std::milli>(Clock::now() - s.convertingSince()).count();
        drawMaterialLoadingIndicator(cr, box, state, col("colPrimary"), col("colOnPrimary"),
                                     theme.animationCurves.standard);
    } else {
        const char* icon = status == Status::Hover  ? "download"
                         : status == Status::Done   ? "check_circle"
                         : status == Status::Error  ? "error"
                         : s.mode() == Mode::Upscale ? "zoom_in"
                                                     : "image";
        const TextStyle style = materialSymbol(theme, 32, status == Status::Done ? 1 : 0);
        const double w = qtSymbolWidth(env_.measurer, icon, style);
        const double h = env_.measurer.lineHeight(style);
        const Rect box{area.x + qtCenterOffset(area.w, w), area.y + qtCenterOffset(area.h, h) - 14, w, h};
        drawText(cr, icon, style, box, accent, HAlign::Left, false);
    }

    std::string text;
    const Mode mode = s.mode();
    if (mode == Mode::Upscale && !s.upscaleProbePassed()) {
        text = "Real-ESRGAN not found\nexpected in scripts/realesrgan/";
    } else if (status == Status::Idle) {
        text = convertZone            ? "Click or drop image file(s) here\nto convert to ." + upper(s.selectedFormat())
               : mode == Mode::Resize ? "Click or drop image file(s) here\nto resize"
                                      : "Click or drop image file(s) here\nto upscale";
    } else if (status == Status::Hover) {
        text = convertZone            ? "Release to convert to ." + upper(s.selectedFormat())
               : mode == Mode::Resize ? "Release to resize"
                                      : "Release to upscale";
    } else {
        text = s.statusMessage();
    }
    if (text.empty()) return;
    const TextStyle style = styledText(theme, text, theme.pixelSize.small);
    const double textW = area.w - 24;
    PangoLayout* layout = makeWrappedLayout(cr, text, style, textW);
    pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);
    const double h = pango_layout_get_line_count(layout) * env_.measurer.lineHeight(style);
    const double x = area.x + qtCenterOffset(area.w, textW);
    const double y = area.y + qtCenterOffset(area.h, h) + 22;
    cairo_save(cr);
    setColor(cr, withAlpha(accent, status == Status::Idle ? 0.6 : 1.0));
    cairo_move_to(cr, std::round(x), std::round(y));
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr);
    g_object_unref(layout);
}

void ImageConverterView::drawConvert(cairo_t* cr, const ImageConvLayout& l) {
    const Theme& theme = env_.theme;
    const ImageConverterService& s = env_.service;
    const Color onLayer1 = theme.color("colOnLayer1");
    drawDropArea(cr, l.dropZone, true);
    drawText(cr, "Convert to:", styledText(theme, "Convert to:", theme.pixelSize.small), l.convertLabel,
             withAlpha(onLayer1, 0.7), HAlign::Left, false);
    const Hit hover = pointerInside_ ? hitTest(pointerX_, pointerY_) : Hit{};
    for (size_t i = 0; i < l.formats.size(); ++i) {
        const GroupButtonGeometry& b = l.formats[i];
        drawGroupButton(cr, b, s.selectedFormat() == b.value, hover.kind == HitKind::Format && hover.index == i,
                        pressed_.kind == HitKind::Format && pressed_.index == i && hover == pressed_);
    }
    if (!l.delayRow) return;
    const TextStyle small = styledText(theme, "Delay:", theme.pixelSize.small);
    drawText(cr, "Delay:", small, l.delayLabel, withAlpha(onLayer1, 0.7), HAlign::Left, false);
    drawSlider(cr, l.slider);
    // Text.AlignRight in a 40 px item: wider text spills out on the left.
    const std::string value = std::to_string(s.gifDelay() * 10) + "ms";
    const double w = env_.measurer.naturalWidth(value, small);
    drawText(cr, value, small, {l.delayValue.right() - w, l.delayValue.y, w, l.delayValue.h},
             withAlpha(onLayer1, 0.7), HAlign::Left, false);
}

void ImageConverterView::drawSlider(cairo_t* cr, const Rect& slider) {
    const Theme& theme = env_.theme;
    const double vp = std::clamp((env_.service.delaySliderValue() - 1) / 99, 0.0, 1.0);
    const double effW = slider.w - 8;
    const double handleW = sliderDragging_ ? 1.5 : 3;
    const double trackH = 12;  // StyledSlider.Configuration.XS
    // trackRadius is height / 2 for XS, clamped by the 12 px track.
    const double trackRadius = std::min(slider.h / 2, trackH / 2);
    const double unsharpen = theme.rounding.unsharpen;
    const double trackY = slider.y + qtCenterOffset(slider.h, trackH);
    const double leftW = vp * effW - handleW / 2;
    if (leftW > 0) {
        fillRounded(cr, {slider.x, trackY, leftW, trackH}, CornerRadii{trackRadius, unsharpen, unsharpen, trackRadius},
                    theme.color("colPrimary"));
    }
    const double rightX = slider.x + vp * effW + 4 + handleW / 2 + 4;
    const double rightW = (1 - vp) * effW - handleW / 2;
    if (rightW > 0) {
        fillRounded(cr, {rightX, trackY, rightW, trackH}, CornerRadii{unsharpen, trackRadius, trackRadius, unsharpen},
                    theme.color("colSecondaryContainer"));
    }
    // Stop indicator at value 1 (stopIndicatorValues: [1]).
    const Rect dot{slider.x + 4 - 1.5, slider.y + qtCenterOffset(slider.h, 3), 3, 3};
    fillRounded(cr, dot, 1.5, theme.m3(0 > vp ? "m3onSecondaryContainer" : "m3onPrimary"));
    const double handleH = 33;
    fillRounded(cr, {slider.x + 4 + vp * effW - handleW / 2, slider.y + qtCenterOffset(slider.h, handleH), handleW, handleH},
                handleW / 2, theme.color("colPrimary"));
}

void ImageConverterView::drawSliderTooltip(cairo_t* cr, const Rect& slider) {
    const Theme& theme = env_.theme;
    const double vp = std::clamp((env_.service.delaySliderValue() - 1) / 99, 0.0, 1.0);
    const std::string text = std::to_string(static_cast<long long>(std::floor(env_.service.delaySliderValue() + 0.5)));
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

void ImageConverterView::drawStatusRow(cairo_t* cr, const Rect& row) {
    const Theme& theme = env_.theme;
    const ImageConverterService& s = env_.service;
    const Status status = s.status();
    if (status == Status::Idle) return;
    const bool converting = status == Status::Converting;
    double x = row.x;
    if (converting) {
        const Rect box{row.x, row.y + std::floor((row.h - 18) / 2 + 0.5), 18, 18};
        LoadingIndicatorState state;
        state.elapsedMs = std::chrono::duration<double, std::milli>(Clock::now() - s.convertingSince()).count();
        drawMaterialLoadingIndicator(cr, box, state, theme.color("colPrimary"), theme.color("colOnPrimary"),
                                     theme.animationCurves.standard);
        x += 18 + 8;
    }
    const std::string& text = s.statusMessage();
    const TextStyle style = styledText(theme, text, theme.pixelSize.small);
    const double width = row.right() - x;
    PangoLayout* layout = makeWrappedLayout(cr, text, style, std::max(1.0, width));
    const double h = std::max(1, pango_layout_get_line_count(layout)) * env_.measurer.lineHeight(style);
    const Color color = status == Status::Done    ? theme.color("colTertiary")
                        : status == Status::Error ? theme.color("colError")
                                                  : theme.color("colOnLayer1");
    cairo_save(cr);
    setColor(cr, withAlpha(color, converting ? 0.7 : 1));
    cairo_move_to(cr, std::round(x), std::round(row.y + std::max(0.0, std::floor((row.h - h) / 2 + 0.5))));
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr);
    g_object_unref(layout);
}

void ImageConverterView::drawPillButton(cairo_t* cr, const Rect& r, const char* icon, const std::string& text,
                                        bool secondary, bool enabled, HitKind kind) {
    const Theme& theme = env_.theme;
    const Hit hover = pointerInside_ ? hitTest(pointerX_, pointerY_) : Hit{};
    const bool hovered = enabled && hover.kind == kind;
    const bool down = enabled && pressed_.kind == kind && hovered;
    Color bg;
    Color fg;
    if (secondary) {
        bg = theme.color(down ? "colSecondaryContainerActive" : hovered ? "colSecondaryContainerHover"
                                                                        : "colSecondaryContainer");
        fg = theme.color("colOnSecondaryContainer");
    } else {
        bg = theme.color(down ? "colLayer1Active" : hovered ? "colLayer1Hover" : "colLayer2");
        fg = theme.color("colOnLayer1");
    }
    const double opacity = enabled ? 1.0 : 0.5;
    fillRounded(cr, r, r.h / 2, withAlpha(bg, opacity));
    // Basic Button: content at padding 8/6.
    const Rect content{r.x + 8, r.y + 6, r.w - 16, r.h - 12};
    if (text.empty()) {
        // Icon-only cancel: an 18 px symbol centred in the content item.
        const TextStyle style = materialSymbol(theme, 18, 0);
        const double w = qtSymbolWidth(env_.measurer, icon, style);
        const double h = env_.measurer.lineHeight(style);
        drawText(cr, icon, style,
                 {content.x + qtCenterOffset(content.w, w), content.y + qtCenterOffset(content.h, h), w, h},
                 withAlpha(fg, opacity), HAlign::Left, false);
        return;
    }
    const TextStyle iconStyle = materialSymbol(theme, 16, 0);
    const double iconH = env_.measurer.lineHeight(iconStyle);
    drawText(cr, icon, iconStyle, {content.x, content.y + std::floor((content.h - iconH) / 2 + 0.5), 16, iconH},
             withAlpha(fg, opacity), HAlign::Left, false);
    const TextStyle style = styledText(theme, text, theme.pixelSize.small);
    const double textH = env_.measurer.lineHeight(style);
    drawText(cr, text, style, {content.x + 22, content.y + std::floor((content.h - textH) / 2 + 0.5), content.w - 22, textH},
             withAlpha(fg, opacity), HAlign::Center, false);
}

void ImageConverterView::drawField(cairo_t* cr, const Rect& field, char axis) {
    const Theme& theme = env_.theme;
    const bool active = focusedField_ == axis && windowFocused_;
    fillRounded(cr, field, 6, theme.color("colLayer1"));
    strokeInside(cr, field, 6, 1, theme.color(active ? "colPrimary" : "colOutlineVariant"));
    const std::string& text = env_.service.fieldText(axis);
    const TextStyle style = styledText(theme, text, theme.pixelSize.small);
    const Rect input{field.x + 6, field.y, field.w - 12, field.h};
    PangoLayout* layout = makeLayout(cr, text, style);
    PangoRectangle logical;
    pango_layout_get_pixel_extents(layout, nullptr, &logical);
    size_t caret = text == cursorText_ ? std::min(cursor_, text.size()) : text.size();
    PangoRectangle strong;
    pango_layout_get_cursor_pos(layout, static_cast<int>(caret), &strong, nullptr);
    const double caretX = strong.x / static_cast<double>(PANGO_SCALE);
    // TextInput autoScroll: keep the caret inside the 40 px box.
    const double scroll = active ? std::max(0.0, caretX + 1 - input.w) : 0.0;
    const double lineH = env_.measurer.lineHeight(style);
    const double y = std::round(input.y + (input.h - lineH) / 2);
    cairo_save(cr);
    cairo_rectangle(cr, field.x + 1, field.y + 1, field.w - 2, field.h - 2);
    cairo_clip(cr);
    setColor(cr, theme.color("colOnLayer1"));
    cairo_move_to(cr, std::round(input.x - scroll), y);
    pango_cairo_show_layout(cr, layout);
    if (active && cursorVisible_) {
        cairo_rectangle(cr, std::round(input.x - scroll + caretX), y, 1, lineH);
        cairo_fill(cr);
    }
    cairo_restore(cr);
    g_object_unref(layout);
}

void ImageConverterView::drawPreviewImage(cairo_t* cr, const Rect& box, double radius) {
    if (!preview_ || box.w <= 0 || box.h <= 0) return;
    const int sw = cairo_image_surface_get_width(preview_);
    const int sh = cairo_image_surface_get_height(preview_);
    if (sw <= 0 || sh <= 0) return;
    cairo_save(cr);
    cairo_new_path(cr);
    roundedRect(cr, box, radius);
    cairo_clip(cr);
    cairo_translate(cr, box.x, box.y);
    cairo_scale(cr, box.w / sw, box.h / sh);
    cairo_set_source_surface(cr, preview_, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
    cairo_paint(cr);
    cairo_restore(cr);
}

void ImageConverterView::drawResize(cairo_t* cr, const ImageConvLayout& l) {
    const Theme& theme = env_.theme;
    const ImageConverterService& s = env_.service;
    const Color onLayer1 = theme.color("colOnLayer1");
    const TextStyle small = styledText(theme, "", theme.pixelSize.small);
    drawText(cr, "X", small, l.xLabel, withAlpha(onLayer1, 0.7), HAlign::Left, false);
    drawField(cr, l.xField, 'x');
    drawText(cr, "px", small, l.xPx, withAlpha(onLayer1, 0.7), HAlign::Left, false);
    drawText(cr, "Y", small, l.yLabel, withAlpha(onLayer1, 0.7), HAlign::Left, false);
    drawField(cr, l.yField, 'y');
    drawText(cr, "px", small, l.yPx, withAlpha(onLayer1, 0.7), HAlign::Left, false);

    // Lock: a 16 px check box symbol and "Lock".
    const bool lock = s.lockAspect();
    const TextStyle lockIcon = materialSymbol(theme, 16, 0);
    drawText(cr, lock ? "check_box" : "check_box_outline_blank", lockIcon,
             {l.lockItem.x, l.lockItem.y, 16, l.lockItem.h}, lock ? theme.color("colPrimary") : onLayer1, HAlign::Left,
             false);
    const TextStyle lockText = styledText(theme, "Lock", theme.pixelSize.smaller);
    const double lockH = env_.measurer.lineHeight(lockText);
    drawText(cr, "Lock", lockText,
             {l.lockItem.x + 20, l.lockItem.y + std::floor((l.lockItem.h - lockH) / 2 + 0.5), l.lockItem.w - 20, lockH},
             withAlpha(onLayer1, lock ? 1 : 0.7), HAlign::Left, false);

    const size_t files = s.pendingFiles().size();
    drawPillButton(cr, l.resizeButton, "photo_size_select_large",
                   files > 1 ? "Resize " + std::to_string(files) + " images" : "Resize", true, true,
                   HitKind::ResizeButton);
    drawPillButton(cr, l.cancelButton, "close", "Cancel", false, true, HitKind::CancelButton);
    drawStatusRow(cr, l.statusRow);

    // Preview: the chosen size's ratio, the image stretched into it.
    const Rect& pr = l.previewRect;
    fillRounded(cr, pr, theme.rounding.normal, theme.color("colLayer1"));
    strokeInside(cr, pr, theme.rounding.normal, 1, theme.color("colOutlineVariant"));
    cairo_save(cr);
    cairo_rectangle(cr, pr.x, pr.y, pr.w, pr.h);  // clip: true
    cairo_clip(cr);
    const std::string size = times(s.tmpX(), s.tmpY()) + " px";
    const TextStyle smaller = styledText(theme, size, theme.pixelSize.smaller);
    drawText(cr, size, smaller, {l.previewText.x, l.previewText.y, pr.w - 12, l.previewText.h},
             withAlpha(onLayer1, 0.5), HAlign::Left, false);
    drawPreviewImage(cr, l.ratioBox, 0);
    cairo_restore(cr);
}

void ImageConverterView::drawCombo(cairo_t* cr, const Rect& r, int combo) {
    const Theme& theme = env_.theme;
    const Hit hover = pointerInside_ ? hitTest(pointerX_, pointerY_) : Hit{};
    const bool hovered = hover.kind == HitKind::Combo && static_cast<int>(hover.index) == combo;
    const bool popupVisible = popup_ == combo;
    const bool pressed = pressed_.kind == HitKind::Combo && static_cast<int>(pressed_.index) == combo && hovered;
    const Color bg = theme.color((pressed && !popupVisible) ? "colSecondaryContainerActive"
                                 : hovered                  ? "colSecondaryContainerHover"
                                                            : "colSecondaryContainer");
    fillRounded(cr, r, r.h / 2, bg);
    const Color fg = theme.color("colOnSecondaryContainer");
    const ComboModel model = comboModel(combo);
    const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.larger, 0);
    const double iconW = qtSymbolWidth(env_.measurer, "keyboard_arrow_down", iconStyle);
    const double iconH = env_.measurer.lineHeight(iconStyle);
    // contentItem (width - indicator) with a RowLayout at margins 16.
    const double contentW = r.w - iconW;
    if (model.current >= 0 && static_cast<size_t>(model.current) < model.texts.size()) {
        const std::string& icon = model.icons[model.current];
        drawText(cr, icon, iconStyle, {r.x + 16, r.y + std::floor((r.h - iconH) / 2 + 0.5), 19, iconH}, fg,
                 HAlign::Left, false);
        const std::string& text = model.texts[model.current];
        const TextStyle style = styledText(theme, text, theme.pixelSize.small);
        const double textH = env_.measurer.lineHeight(style);
        drawText(cr, text, style, {r.x + 16 + 19 + 8, r.y + std::floor((r.h - textH) / 2 + 0.5), contentW - 32 - 27, textH},
                 fg, HAlign::Left, true);
    }
    // indicator: keyboard_arrow_down, turned over while the popup is open.
    const Rect ind{r.x + r.w - iconW - 16, r.y + r.h / 2 - iconH / 2, iconW, iconH};
    cairo_save(cr);
    if (popupVisible) {
        cairo_translate(cr, ind.cx(), ind.cy());
        cairo_rotate(cr, M_PI);
        cairo_translate(cr, -ind.cx(), -ind.cy());
    }
    drawText(cr, "keyboard_arrow_down", iconStyle, ind, fg, HAlign::Left, false);
    cairo_restore(cr);
}

void ImageConverterView::drawSwitch(cairo_t* cr, const Rect& r) {
    const Theme& theme = env_.theme;
    const bool checked = env_.service.upscaleTta();
    const bool down = pressed_.kind == HitKind::Switch;
    const double scale = 0.6;
    // Track.
    fillRounded(cr, r, r.h / 2, checked ? theme.color("colPrimary") : theme.color("colSurfaceContainerHighest"));
    strokeInside(cr, r, r.h / 2, 2 * scale, checked ? theme.color("colPrimary") : theme.m3("m3outline"));
    // Thumb.
    const double size = (down ? 28 : checked ? 24 : 16) * scale;
    const double margin = (checked ? (down ? 22 : 24) : (down ? 2 : 8)) * scale;
    const Rect thumb{r.x + margin, r.y + qtCenterOffset(r.h, size), size, size};
    fillRounded(cr, thumb, size / 2, checked ? theme.m3("m3onPrimary") : theme.m3("m3outline"));
}

void ImageConverterView::drawUpscale(cairo_t* cr, const ImageConvLayout& l) {
    const Theme& theme = env_.theme;
    const ImageConverterService& s = env_.service;
    const Color onLayer1 = theme.color("colOnLayer1");
    static const char* const kLabels[] = {"Model", "Size", "Format"};
    for (int i = 0; i < 3; ++i) {
        drawText(cr, kLabels[i], styledText(theme, kLabels[i], theme.pixelSize.small), l.comboLabels[i],
                 withAlpha(onLayer1, 0.7), HAlign::Left, false);
        drawCombo(cr, l.combos[i], i);
    }
    drawText(cr, "TTA", styledText(theme, "TTA", theme.pixelSize.small), l.ttaLabel, withAlpha(onLayer1, 0.7),
             HAlign::Left, false);
    const std::string tta = "Test-time augmentation (slower)";
    drawText(cr, tta, styledText(theme, tta, theme.pixelSize.smaller), l.ttaText, withAlpha(onLayer1, 0.5),
             HAlign::Left, true);
    drawSwitch(cr, l.ttaSwitch);

    const size_t files = s.pendingFiles().size();
    drawPillButton(cr, l.upscaleButton, "zoom_in", files > 1 ? "Upscale " + std::to_string(files) + " images" : "Upscale",
                   true, s.upscaleProbePassed() && !s.upscaleActive(), HitKind::UpscaleButton);
    drawPillButton(cr, l.upscaleCancel, "close", "", false, s.upscaleActive(), HitKind::UpscaleCancel);
    drawStatusRow(cr, l.statusRow);

    const std::string info = times(s.origX(), s.origY()) + " \u2192 " +
                             times(s.origX() * s.upscaleScale(), s.origY() * s.upscaleScale());
    drawText(cr, info, styledText(theme, info, theme.pixelSize.smaller), l.infoText, withAlpha(onLayer1, 0.6),
             HAlign::Center, false);
    // The image under a rounded mask, then the outline.
    drawPreviewImage(cr, l.frame, theme.rounding.normal);
    strokeInside(cr, l.frame, theme.rounding.normal, 1, theme.color("colOutlineVariant"));
}

void ImageConverterView::drawScrollBar(cairo_t* cr, const ImageConvLayout& l) {
    if (!l.scrollable) return;
    const bool hovered = pointerInside_ && hitTest(pointerX_, pointerY_).kind == HitKind::ScrollBar;
    if (!(scrollShown_ || hovered || scrollDragging_)) return;
    const double track = l.scrollBar.h - 4;
    const double ratio = slot_.h / l.contentHeight;
    const double range = l.contentHeight - slot_.h;
    const double y = l.scrollBar.y + 2 + track * (1 - ratio) * (range > 0 ? l.contentY / range : 0);
    fillRounded(cr, {l.scrollBar.x + 2, y, 6, track * ratio}, 3,
                withAlpha(scrollDragging_ ? kPaletteDark : kPaletteMid, 0.75));
}

void ImageConverterView::drawPopup(cairo_t* cr) {
    if (popup_ < 0) return;
    const ImageConvLayout l = layout();
    if (!l.upscaleLoaded) return;
    const Theme& theme = env_.theme;
    const Rect popup = popupRect(l);
    drawShadow(cr, popup, theme.rounding.normal, theme.color("colShadow"), 0.9 * theme.sizes.elevationMargin);
    fillRounded(cr, popup, theme.rounding.normal, theme.m3("m3surfaceContainerHigh"));
    const ComboModel model = comboModel(popup_);
    const Hit hover = pointerInside_ ? hitTest(pointerX_, pointerY_) : Hit{};
    const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.larger, 0);
    cairo_save(cr);
    cairo_rectangle(cr, popup.x + 8, popup.y + 8, popup.w - 16, popup.h - 16);  // ListView clip
    cairo_clip(cr);
    for (size_t i = 0; i < model.texts.size(); ++i) {
        const Rect item = popupItemRect(popup, i);
        const bool current = static_cast<int>(i) == model.current;
        const bool hovered = hover.kind == HitKind::PopupItem && hover.index == i;
        const bool down = hovered && pressed_.kind == HitKind::PopupItem && pressed_.index == i;
        Color bg;
        if (current) {
            bg = theme.color(down ? "colSecondaryContainerActive" : hovered ? "colSecondaryContainerHover"
                                                                            : "colSecondaryContainer");
        } else if (down || hovered) {
            bg = theme.color(down ? "colLayer3Active" : "colLayer3Hover");
        } else {
            bg = withAlpha(theme.color("colLayer3"), 0);
        }
        fillRounded(cr, item, theme.rounding.small, bg);
        const Color fg = theme.color(current ? "colOnSecondaryContainer" : "colOnLayer3");
        // ItemDelegate padding 12: icon item (19 tall) and the elided text.
        const double rowX = item.x + 12;
        const double rowY = item.y + 12;
        const double iconW = qtSymbolWidth(env_.measurer, model.icons[i], iconStyle);
        const double iconH = env_.measurer.lineHeight(iconStyle);
        drawText(cr, model.icons[i], iconStyle,
                 {rowX + qtCenterOffset(std::ceil(iconW - 1e-6), iconW), rowY + qtCenterOffset(19, iconH), iconW, iconH},
                 fg, HAlign::Left, false);
        const TextStyle style = styledText(theme, model.texts[i], theme.pixelSize.small);
        drawText(cr, model.texts[i], style, {rowX + 27, rowY, item.w - 24 - 27, 19}, fg, HAlign::Left, true);
    }
    cairo_restore(cr);
}

}  // namespace codenamemeep
