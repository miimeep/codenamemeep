// OverlayTaskbar and the StyledOverlayWidget frame.
#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>

#include "overlay/overlay.h"
#include "sidebar/convwidgets.h"
#include "overlay/util.h"

namespace codenamemeep {

namespace {

enum FrameFx : unsigned { kFxButton };  // a: button

// The taskbar's and title bar's RippleButton. `toggled` also changes over
// IPC and from other buttons, so the colour is followed all the time.
void drawRippleButton(cairo_t* cr, Effects& fx, FxKey key, const Rect& rect, double radius, const Theme& theme,
                      bool toggled, bool hovered, bool down, double x, double y) {
    const Color color = toggled   ? theme.color(hovered ? "colSecondaryContainerHover" : "colSecondaryContainer")
                        : hovered ? theme.color("colLayer1Hover")
                                  : Color::transparentize(theme.color("colLayer1Hover"), 1);
    fillRounded(cr, rect, radius, fx.color(key, color, theme.animation.elementMoveFast));
    fx.ripple(cr, key, rect, radius, theme.color(toggled ? "colSecondaryContainerActive" : "colLayer1Active"), down,
              x, y, theme);
}

}  // namespace

void Overlay::drawPart(cairo_t* cr, const std::string& key) {
    layoutAll();
    if (key == "taskbar") {
        drawTaskbar(cr, Clock::now());
        return;
    }
    if (OverlayWidget* w = widget(key)) drawWidget(cr, *w);
}

void Overlay::drawPartContent(cairo_t* cr, const std::string& key) {
    layoutAll();
    if (OverlayWidget* w = widget(key)) drawWidget(cr, *w, true);
}

void Overlay::drawTaskbar(cairo_t* cr, Clock::time_point now) {
    const Theme& theme = env_.theme;
    taskbarFx_.begin(now);
    const double opacity = std::clamp(taskbar_.value(now), 0.0, 1.0);
    if (opacity < 1) cairo_push_group(cr);
    const TaskbarLayout l = taskbarLayout();
    fillRounded(cr, l.rect, theme.rounding.large, theme.m3("m3surfaceContainer"));
    strokeInside(cr, l.rect, theme.rounding.large, 1, theme.color("colOutlineVariant"));

    const std::vector<std::string> open = openList();
    const auto& infos = overlayAvailableWidgets();
    for (size_t i = 0; i < infos.size(); ++i) {
        const bool toggled = std::find(open.begin(), open.end(), infos[i].identifier) != open.end();
        const bool hovered = hoverTaskbarButton_ == static_cast<int>(i);
        const bool down = pressKind_ == PressKind::TaskbarButton && pressIndex_ == static_cast<int>(i)
                       && pressButton_ == kOverlayLeftButton;
        drawRippleButton(cr, taskbarFx_, fxKey(kFxButton, i), l.buttons[i], l.buttonRadius, theme, toggled, hovered,
                         down, pressX_, pressY_);
        drawText(cr, infos[i].symbol, materialSymbol(theme, 24, 0), l.buttonIcons[i],
                 theme.color(toggled ? "colOnSecondaryContainer" : "colOnSurfaceVariant"), HAlign::Left, false);
    }
    const Color separator = theme.color("colOutlineVariant");
    setColor(cr, separator);
    cairo_rectangle(cr, l.separator1.x, l.separator1.y, l.separator1.w, l.separator1.h);
    cairo_fill(cr);
    const TextStyle timeStyle{theme.fontFamily.numbers, 22, theme.variableAxes.numbers};
    drawText(cr, time_, timeStyle, l.time, theme.color("colOnSurface"), HAlign::Left, false);
    if (l.battery) {
        setColor(cr, separator);
        cairo_rectangle(cr, l.separator2.x, l.separator2.y, l.separator2.w, l.separator2.h);
        cairo_fill(cr);
        const Color text = (batteryLow_ && !batteryCharging_) ? theme.color("colError") : theme.color("colOnSurface");
        drawText(cr, batteryCharging_ ? "bolt" : "battery_android_full", materialSymbol(theme, 24, 1), l.batteryIcon,
                 text, HAlign::Left, false);
        const std::string percent =
            std::to_string(static_cast<long long>(std::floor(batteryPercentage_ * 100 + 0.5))) + "%";
        drawText(cr, percent, {theme.fontFamily.numbers, 18, theme.variableAxes.numbers}, l.batteryText, text,
                 HAlign::Left, false);
    }
    if (opacity < 1) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, opacity);
    }
    taskbarFx_.end();
}

void Overlay::drawWidget(cairo_t* cr, OverlayWidget& w, bool contentOnly) {
    const Theme& theme = env_.theme;
    const OverlayFrame& f = w.frame;
    const OverlayWidget::Traits t = w.traits();
    const double radius = theme.rounding.windowRounding;
    const double opacity = widgetOpacity(w);
    // A content-only repaint keeps the title bar, whose buttons are at rest.
    const Clock::time_point now = Clock::now();
    if (!contentOnly) w.frameFx.begin(now);
    w.contentFx.begin(now);

    cairo_save(cr);
    if (contentOnly) {
        // Everything outside the content area is already in the buffer.
        cairo_rectangle(cr, f.content.x, f.content.y, f.content.w, f.content.h);
        cairo_clip(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
        cairo_paint(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    }
    if (opacity < 1) cairo_push_group(cr);
    if (open_) {
        // layer.effect: OpacityMask with the border's rounded rect.
        cairo_new_path(cr);
        roundedRect(cr, f.border, radius);
        cairo_clip(cr);
        if (t.fancyBorders) fillRounded(cr, f.border, radius, theme.color("colLayer1Base"));
    }

    // Title bar (opacity 0 while closed).
    if (open_ && !contentOnly) {
        if (!t.fancyBorders) {
            setColor(cr, theme.color("colLayer1Base"));
            cairo_rectangle(cr, f.titleBar.x, f.titleBar.y, f.titleBar.w, f.titleBar.h);
            cairo_fill(cr);
        }
        const OverlayWidgetInfo* info = overlayWidgetInfo(w.identifier());
        const Color fg = theme.m3("m3onBackground");
        drawText(cr, info ? info->symbol : "widgets", materialSymbol(theme, 20, 0), f.icon, fg, HAlign::Left, false);
        const std::string title = w.title();
        drawText(cr, title, styledText(theme, title, theme.pixelSize.small), f.title, fg, HAlign::Left, true);
        if (f.sliderShown) {
            drawText(cr, "opacity", materialSymbol(theme, 18, 0), f.sliderIcon, fg, HAlign::Left, false);
            const bool pressed = pressKind_ == PressKind::Slider && pressWidget_ == w.identifier();
            drawXsSlider(cr, theme, f.slider, w.contentOpacity(), pressed, {1.0});
        }
        for (size_t i = 0; i < f.buttons.size(); ++i) {
            const OverlayFrame::Button& b = f.buttons[i];
            const bool hovered = hoverWidget_ == w.identifier() && hoverTitleButton_ == static_cast<int>(i)
                              && (pressKind_ == PressKind::None || pressIndex_ == static_cast<int>(i));
            const bool down = pressKind_ == PressKind::Widget && pressWidget_ == w.identifier()
                           && pressIndex_ == static_cast<int>(i);
            drawRippleButton(cr, w.frameFx, fxKey(kFxButton, static_cast<size_t>(b.kind)), b.rect, b.rect.h / 2,
                             theme, b.toggled, hovered, down, pressX_, pressY_);
            drawText(cr, b.icon, materialSymbol(theme, 20, b.toggled ? 1 : 0), b.iconBox,
                     b.toggled ? theme.color("colOnSecondaryContainer") : theme.color("colOnSurface"), HAlign::Left,
                     false);
        }
    }

    // contentContainer, with contentOpacity.
    const double contentOpacity = std::clamp(w.contentOpacity(), 0.0, 1.0);
    if (contentOpacity > 0) {
        cairo_save(cr);
        if (contentOpacity < 1) cairo_push_group(cr);
        w.drawContent(cr, f, open_);
        if (contentOpacity < 1) {
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, contentOpacity);
        }
        cairo_restore(cr);
    }

    if (open_ && !contentOnly) strokeInside(cr, f.border, radius, 1, theme.color("colOutlineVariant"));

    if (opacity < 1) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, opacity);
    }
    cairo_restore(cr);

    // The slider's percent tooltip is a popup: not clipped by the widget.
    if (!contentOnly && open_ && f.sliderShown && pressKind_ == PressKind::Slider && pressWidget_ == w.identifier()) {
        const double value = std::clamp(w.contentOpacity(), 0.0, 1.0);
        const std::string text = std::to_string(static_cast<long long>(std::floor(value * 100 + 0.5))) + "%";
        drawXsSliderTooltip(cr, theme, f.slider, value, text);
    }
    if (!contentOnly && w.popupRect()) w.drawPopup(cr);
    if (!contentOnly) {
        if (const std::optional<OverlayToolTip> tip = toolTipFor(w)) {
            drawToolTip(cr, theme, tip->text, tip->anchor, {0, 0, screenW_, screenH_});
        }
    }
    if (!contentOnly) w.frameFx.end();
    w.contentFx.end();
}

}  // namespace codenamemeep
