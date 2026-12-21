#include "osd/osd.h"

#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>

namespace codenamemeep {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kIconBox = 30;
constexpr double kLeftPadding = 10;
constexpr double kVerticalPadding = 9;
constexpr double kRightPadding = 20;
constexpr double kRowSpacing = 10;
constexpr double kColumnSpacing = 5;
constexpr double kTrack = 4;  // valueBarHeight and valueBarGap
constexpr double kMessagePadding = 10;
constexpr double kMessageSpacing = 5;  // RowLayout's default
constexpr double kHardMaxVolume = 2.0;

enum Fx : unsigned { kProgress, kIconSize, kRotation };

// Qt rounds the ascent of the 15 px main font down where Pango rounds up.
Rect qtLine(Rect box) {
    box.y -= 1;
    return box;
}

// MaterialSymbol.qml centred in `box`, where Qt puts it: outlines are not
// hinted (Font.PreferNoHinting) and the line is the font's own 1.2 em with the
// baseline at 1.1 em, not Pango's rounded metrics. While turning, the
// baseline is not snapped to whole pixels either.
void drawSymbol(cairo_t* cr, const char* name, const Theme& theme, double size, const Rect& box, const Color& color,
                double degrees = 0) {
    cairo_save(cr);
    cairo_font_options_t* options = cairo_font_options_create();
    cairo_font_options_set_hint_style(options, CAIRO_HINT_STYLE_NONE);
    cairo_set_font_options(cr, options);
    cairo_font_options_destroy(options);
    cairo_translate(cr, box.cx(), box.cy());
    cairo_rotate(cr, degrees * kPi / 180);
    double baseline = size * 1.1 - std::ceil(size * 1.2 - 1e-6) / 2;
    if (degrees == 0) baseline = std::round(box.cy() + baseline) - box.cy();
    PangoLayout* layout = makeLayout(cr, name, materialSymbol(theme, size, 0));
    setColor(cr, color);
    cairo_move_to(cr, -size / 2, baseline - pango_layout_get_baseline(layout) / static_cast<double>(PANGO_SCALE));
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
    cairo_restore(cr);
}

}  // namespace

// ---------------------------------------------------------------- state

void OsdState::trigger(Clock::time_point now, int timeoutMs) {
    open_ = true;
    deadline_ = now + std::chrono::milliseconds(std::max(0, timeoutMs));
}

void OsdState::changed(OsdIndicator indicator, Clock::time_point now, int timeoutMs) {
    if (indicator != OsdIndicator::Volume) message_.clear();
    indicator_ = indicator;
    trigger(now, timeoutMs);
}

void OsdState::protectionTriggered(const std::string& reason, Clock::time_point now, int timeoutMs) {
    message_ = reason;
    indicator_ = OsdIndicator::Volume;
    trigger(now, timeoutMs);
}

void OsdState::tick(Clock::time_point now) {
    if (!deadline_ || now < *deadline_) return;
    deadline_.reset();
    open_ = false;
    message_.clear();
}

VolumeProtection::Verdict VolumeProtection::volumeChanged(double volume, bool enabled, double maxAllowed,
                                                          double maxAllowedIncrease) {
    Verdict verdict;
    if (!enabled) return verdict;
    if (!ready_) {
        ready_ = true;
        last_ = volume;
        return verdict;
    }
    if (volume - last_ > maxAllowedIncrease / 100) {
        verdict = {"Illegal increment", last_};
    } else if (volume > maxAllowed / 100 || volume > kHardMaxVolume) {
        verdict = {"Exceeded max allowed", std::min(last_, maxAllowed / 100)};
    }
    last_ = verdict.restore.value_or(volume);
    return verdict;
}

// ---------------------------------------------------------------- view

void OsdView::update(OsdIndicator indicator, const OsdValues& values, const std::string& message) {
    if (indicator == indicator_ && values == values_ && message == message_) return;
    indicator_ = indicator;
    values_ = values;
    message_ = message;
    dirty_ = true;
}

OsdLayout OsdView::layout() const {
    const auto lineHeight = [this](const TextStyle& style) { return std::ceil(measurer_.lineHeight(style)); };
    const double margin = theme_.sizes.elevationMargin;
    OsdLayout l;
    l.pill = {margin, margin, theme_.sizes.osdWidth, kIconBox + kVerticalPadding * 2};
    l.icon = {l.pill.x + kLeftPadding, l.pill.y + kVerticalPadding, kIconBox, kIconBox};
    const double x = l.icon.right() + kRowSpacing;
    const double w = l.pill.right() - kRightPadding - x;
    const double textH = lineHeight(styledText(theme_, "a", theme_.pixelSize.small));
    const double y = l.pill.y + std::round((l.pill.h - textH - kColumnSpacing - kTrack) / 2);
    l.name = {x + kTrack / 2, y, w - kTrack, textH};
    l.bar = {x, l.name.bottom() + kColumnSpacing, w, kTrack};

    // The message takes up its height while invisible too, and pointing at it hides the OSD.
    const TextStyle icon = materialSymbol(theme_, theme_.pixelSize.hugeass, 0);
    const TextStyle text = styledText(theme_, message_, theme_.pixelSize.small);
    const double iconW = std::ceil(measurer_.naturalWidth("dangerous", icon));
    const double textW = message_.empty() ? 0 : std::ceil(measurer_.naturalWidth(message_, text));
    const double rowH = std::max(lineHeight(icon), lineHeight(text));
    const double messageW = iconW + kMessageSpacing + textW + kMessagePadding * 2;
    const double indicatorH = l.pill.bottom() + margin;
    l.size = {std::max(l.pill.right() + margin, messageW), indicatorH + rowH + kMessagePadding * 2};
    l.message = {(l.size.width - messageW) / 2, indicatorH, messageW, rowH + kMessagePadding * 2};
    l.messageIcon = {l.message.x + kMessagePadding, l.message.y + kMessagePadding, iconW, rowH};
    l.messageText = {l.messageIcon.right() + kMessageSpacing, l.messageIcon.y, textW, rowH};
    return l;
}

void OsdView::draw(cairo_t* cr, Clock::time_point now) {
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_restore(cr);
    fx_.begin(now);
    dirty_ = false;

    double value = values_.volume;
    double from = 0;
    const char* icon = values_.muted ? "volume_off" : "volume_up";
    const char* name = "Volume";
    if (indicator_ == OsdIndicator::Brightness) {
        value = values_.brightness;
        icon = values_.temperatureActive ? "routine" : "light_mode";
        name = "Brightness";
    } else if (indicator_ == OsdIndicator::Gamma) {
        value = values_.gamma;
        from = 0.25;  // Hyprsunset.gammaLowerLimit
        icon = "wb_twilight";
        name = "Gamma";
    }
    // Each indicator is its own component: the keys differ, so switching does not animate.
    const auto which = static_cast<size_t>(indicator_);
    const AnimationSpec& enter = theme_.animation.elementMoveEnter;
    const auto animated = [&](Fx kind, double target) { return fx_.value(fxKey(kind, which), target, enter); };

    const OsdLayout l = layout();
    const double margin = theme_.sizes.elevationMargin;
    const Color text = theme_.color("colOnLayer0");
    drawShadow(cr, l.pill, l.pill.h / 2, theme_.color("colShadow"), margin * 0.9);
    fillRounded(cr, l.pill, l.pill.h / 2, theme_.color("colLayer0"));

    const bool turning = indicator_ == OsdIndicator::Brightness;  // rotateIcon and scaleIcon
    const double iconSize = std::round(animated(kIconSize, 20 + 10 * (turning ? value : 1)));
    const double rotation = animated(kRotation, turning ? 180 * value : 0);
    drawSymbol(cr, icon, theme_, iconSize, l.icon, text, rotation);

    const std::string label = translation_.tr(name);
    const std::string number = std::to_string(std::lround(value * 100));
    drawText(cr, label, styledText(theme_, label, theme_.pixelSize.small), qtLine(l.name), text, HAlign::Left, false);
    const TextStyle digits = styledText(theme_, number, theme_.pixelSize.small);
    const double numberW = std::ceil(measurer_.naturalWidth(number, digits));
    drawText(cr, number, digits, qtLine({l.name.right() - numberW, l.name.y, numberW, l.name.h}), text, HAlign::Left, false);

    // StyledProgressBar: the value is animated, then its position clamped.
    const double position = std::clamp((animated(kProgress, value) - from) / (1 - from), 0.0, 1.0);
    const Rect& bar = l.bar;
    const Color highlight = theme_.color("colPrimary");
    const double rest = (1 - position) * bar.w - kTrack;
    fillRounded(cr, {bar.x, bar.y, bar.w * position, kTrack}, kTrack / 2, highlight);
    if (rest > 0) fillRounded(cr, {bar.right() - rest, bar.y, rest, kTrack}, kTrack / 2, theme_.m3("m3secondaryContainer"));
    fillRounded(cr, {bar.right() - kTrack, bar.y, kTrack, kTrack}, kTrack / 2, highlight);

    if (!message_.empty()) {
        const double radius = theme_.rounding.normal;
        const Color onError = theme_.m3("m3onError");
        drawShadow(cr, l.message, radius, theme_.color("colShadow"), margin * 0.9);
        fillRounded(cr, l.message, radius, theme_.m3("m3error"));
        drawSymbol(cr, "dangerous", theme_, theme_.pixelSize.hugeass, l.messageIcon, onError);
        drawText(cr, message_, styledText(theme_, message_, theme_.pixelSize.small), l.messageText, onError,
                 HAlign::Left, false);
    }
    fx_.end();
}

}  // namespace codenamemeep
