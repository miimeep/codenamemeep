// Drawing for the Converter page (see converter.h). Colours, radii and text
// follow AudioConverter.qml and SelectionGroupButton/GroupButton.qml; the
// QML colour/radius Behaviors are not animated.
#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>

#include "sidebar/converter.h"
#include "sidebar/convwidgets.h"
#include "ui/loading.h"

namespace codenamemeep {

namespace {

using Status = AudioConverterService::Status;

std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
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
    video_->draw(cr);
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
    DropZoneLook look;
    look.status = status;
    look.idleIcon = "music_note";
    look.spinnerElapsedMs = std::chrono::duration<double, std::milli>(Clock::now() - audio.convertingSince()).count();
    const std::string format = upper(audio.selectedFormat());
    switch (status) {
        case Status::Idle:
            look.text = "Click or drop audio file(s) here\nto convert to " + (format.empty() ? "" : "." + format);
            break;
        case Status::Hover:
            look.text = "Release to convert to ." + format;
            break;
        default:
            look.text = audio.statusMessage();
            break;
    }
    drawConverterDropZone(cr, theme, env_.measurer, l.dropZone, look);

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
