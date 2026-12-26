// Drawing for the Converter page (see converter.h). Colours, radii and text
// follow AudioConverter.qml and SelectionGroupButton/GroupButton.qml; the
// colour/radius Behaviors run through Effects.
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

void ConverterTab::draw(cairo_t* cr, Clock::time_point now) {
    const ConverterLayout l = layout();
    cairo_save(cr);
    // SwipeView { clip: true }. A plain rectangle: everything is inset far
    // enough to stay off the page's round corners, and a rounded clip sends
    // every drawing operation below it through a mask.
    cairo_new_path(cr);
    cairo_rectangle(cr, l.page.x, l.page.y, l.page.w, l.page.h);
    cairo_clip(cr);
    const Color line = env_.theme.color("colOutlineVariant");
    for (const Rect& r : l.lines) fillRounded(cr, r, 0, line);
    fx_.begin(now);
    const Hit hover = pointerInside_ ? hitTest(pointerX_, pointerY_) : Hit{};
    for (size_t i = 0; i < 2; ++i) {
        drawGroupButton(cr, env_.theme, fx_, fxKey(2, i), l.subTabs[i], static_cast<size_t>(subTab_) == i,
                        hover.kind == HitKind::SubTab && hover.index == i,
                        pressed_.kind == HitKind::SubTab && pressed_.index == i);
    }
    if (subTab_ == SubTab::Audio) drawAudio(cr, l);
    fx_.end();
    if (subTab_ == SubTab::Images) {
        image_->draw(cr, now);
        image_->drawPopup(cr);  // ends the view's effects frame
    }
    editor_->draw(cr, now);
    video_->draw(cr, now);
    editor_->drawPopup(cr);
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
    drawConverterDropZone(cr, theme, fx_, fxKey(1), env_.measurer, l.dropZone, look);

    // "Convert to:"
    drawText(cr, "Convert to:", styledText(theme, "Convert to:", theme.pixelSize.small), l.convertLabel,
             withAlpha(onLayer1, 0.7), HAlign::Left, false);

    // Format buttons.
    const Hit hover = pointerInside_ ? hitTest(pointerX_, pointerY_) : Hit{};
    for (size_t i = 0; i < l.buttons.size(); ++i) {
        const bool down = pressed_.kind == HitKind::FormatButton && pressed_.index == i;
        const bool hovered = hover.kind == HitKind::FormatButton && hover.index == i;
        drawGroupButton(cr, theme, fx_, fxKey(0, i), l.buttons[i], audio.selectedFormat() == l.buttons[i].value,
                        hovered, down);
    }
}

}  // namespace codenamemeep
