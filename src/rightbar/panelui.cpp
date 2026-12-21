#include "rightbar/panelui.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "overlay/util.h"
#include "sidebar/convwidgets.h"

namespace codenamemeep {

namespace {

constexpr uint32_t kLeft = 0x110;
constexpr uint32_t kRight = 0x111;

Rect intersect(const Rect& a, const Rect& b) {
    const double x = std::max(a.x, b.x);
    const double y = std::max(a.y, b.y);
    return {x, y, std::max(0.0, std::min(a.right(), b.right()) - x), std::max(0.0, std::min(a.bottom(), b.bottom()) - y)};
}

}  // namespace

void PanelUi::begin(cairo_t* target, const Rect& bounds, Clock::time_point at) {
    cr = target;
    window = bounds;
    now = at;
    dirty = false;
    building_.clear();
    clips_.clear();
    tip_.reset();
    fx.begin(at);
}

void PanelUi::end() {
    fx.end();
    zones_.swap(building_);
    building_.clear();
    if (tip_) {
        const TextStyle style = toolTipTextStyle(theme);
        std::vector<std::string> lines(1);
        double w = 0;
        for (char c : tip_->text) {
            if (c == '\n') lines.emplace_back();
            else lines.back() += c;
        }
        for (const std::string& line : lines) w = std::max(w, std::ceil(measurer.naturalWidth(line, style)));
        const double h = codenamemeep::textHeight(measurer, style);
        const double textH = h * static_cast<double>(lines.size());
        ToolTipGeometry g = layoutToolTip(w, textH, tip_->anchor, window);
        // No room above: below the item instead.
        if (tip_->anchor.y - textH - 20 - 3 < window.y + 6) g.background.y = tip_->anchor.bottom() + 3 + 5;
        const Rect box{std::round(g.background.x), std::round(g.background.y), g.background.w, g.background.h};
        fillRounded(cr, box, theme.rounding.verysmall, theme.color("colTooltip"));
        for (size_t i = 0; i < lines.size(); ++i) {
            drawText(cr, lines[i], style, {box.x + 10, box.y + 5 + h * static_cast<double>(i), w, h},
                     theme.color("colOnTooltip"), HAlign::Left, false);
        }
    }
    cr = nullptr;
    // What moved under a resting pointer.
    const FxKey before = hover_;
    syncHover();
    if (hover_ != before) dirty = true;
}

void PanelUi::add(Zone zone) {
    if (!clips_.empty()) zone.rect = intersect(zone.rect, clips_.back());
    if (zone.rect.w <= 0 || zone.rect.h <= 0) return;
    if (!zone.tooltip.empty() && hovered(zone.id)) tip_ = Tip{zone.tooltip, zone.rect};
    building_.push_back(std::move(zone));
}

void PanelUi::block(FxKey id, const Rect& rect, std::function<void()> press) {
    Zone zone;
    zone.id = id;
    zone.rect = rect;
    zone.alt = press;
    zone.press = std::move(press);
    zone.wheel = [](double, bool) {};
    tip_.reset();
    add(std::move(zone));
}

void PanelUi::pushClip(const Rect& rect, double radius) {
    cairo_save(cr);
    cairo_new_path(cr);
    roundedRect(cr, rect, radius);
    cairo_clip(cr);
    clips_.push_back(clips_.empty() ? rect : intersect(rect, clips_.back()));
}

void PanelUi::popClip() {
    cairo_restore(cr);
    clips_.pop_back();
}

const Zone* PanelUi::zone(FxKey id) const {
    const auto it = std::find_if(zones_.begin(), zones_.end(), [id](const Zone& z) { return z.id == id; });
    return it == zones_.end() ? nullptr : &*it;
}

const Zone* PanelUi::top(double x, double y) const {
    const auto it = std::find_if(zones_.rbegin(), zones_.rend(), [&](const Zone& z) { return z.rect.contains(x, y); });
    return it == zones_.rend() ? nullptr : &*it;
}

void PanelUi::syncHover() {
    const Zone* z = inside_ ? top(x_, y_) : nullptr;
    hover_ = z ? z->id : 0;
    hoverParent_ = z ? z->parent : 0;
}

void PanelUi::motion(double x, double y) {
    inside_ = true;
    x_ = x;
    y_ = y;
    const FxKey before = hover_;
    syncHover();
    if (hover_ != before) dirty = true;
    if (!pressed_) return;
    const Zone* z = zone(pressed_);
    if (z && z->drag) {
        const auto drag = z->drag;
        drag(x, y);
        dirty = true;
    }
}

void PanelUi::leave() {
    inside_ = false;
    pressed_ = 0;
    holdAt_.reset();
    syncHover();
    dirty = true;
}

void PanelUi::press(double x, double y, uint32_t button) {
    motion(x, y);
    const Zone* z = top(x, y);
    if (!z) return;
    dirty = true;
    if (button == kRight) {
        if (const auto alt = z->alt) alt();
        return;
    }
    if (button != kLeft) return;
    pressed_ = z->id;
    pressX_ = x;
    pressY_ = y;
    holdAt_.reset();
    if (z->hold) holdAt_ = Clock::now() + std::chrono::milliseconds(kHoldMs);
    const auto press = z->press;  // the call may replace the zones
    const auto drag = z->drag;
    if (press) press();
    if (drag) drag(x, y);
}

void PanelUi::release(double x, double y, uint32_t button) {
    if (button != kLeft || !pressed_) return;
    const FxKey id = pressed_;
    pressed_ = 0;
    holdAt_.reset();
    dirty = true;
    const Zone* z = zone(id);
    if (z && z->rect.contains(x, y)) {
        if (const auto click = z->click) click();
    }
}

void PanelUi::wheel(double steps, bool detents) {
    if (!inside_ || steps == 0) return;
    for (auto it = zones_.rbegin(); it != zones_.rend(); ++it) {
        if (!it->wheel || !it->rect.contains(x_, y_)) continue;
        const auto turned = it->wheel;
        turned(steps, detents);
        dirty = true;
        return;
    }
}

void PanelUi::tick(Clock::time_point at) {
    if (!holdAt_ || at < *holdAt_) return;
    holdAt_.reset();
    const Zone* z = zone(pressed_);
    pressed_ = 0;
    dirty = true;
    if (z) {
        const auto hold = z->hold;
        if (hold) hold();
    }
}

int PanelUi::timeoutMs(Clock::time_point at) const {
    if (!holdAt_) return -1;
    return static_cast<int>(std::max<long long>(
        0, std::chrono::duration_cast<std::chrono::milliseconds>(*holdAt_ - at).count() + 1));
}

void PanelUi::button(Zone zone, const ButtonLook& look) {
    const bool on = look.enabled;
    const Rect rect = zone.rect;
    const FxKey id = zone.id;
    const Color target = !on ? withAlpha(look.rest, 0) : hovered(id) ? look.hover : look.rest;
    fx.rippleButton(cr, id, rect, look.radius, on ? look.rest : withAlpha(look.rest, 0), target, look.ripple, on && down(id),
                    pressX_, pressY_, theme);
    if (on) add(std::move(zone));
}

double PanelUi::dialogButtonWidth(const std::string& label) const {
    return std::ceil(textWidth(label, theme.pixelSize.small)) + 28;
}

void PanelUi::dialogButton(FxKey id, const Rect& rect, const std::string& label, std::function<void()> click, bool enabled,
                           const ButtonLook* look, const Color* textColor) {
    ButtonLook own{withAlpha(theme.color("colLayer3"), 0), theme.color("colLayer3Hover"), theme.color("colLayer3Active"),
                   rect.h / 2, enabled};
    if (look) own = *look;
    own.radius = rect.h / 2;
    own.enabled = enabled;
    Zone zone;
    zone.id = id;
    zone.rect = rect;
    zone.click = std::move(click);
    button(std::move(zone), own);
    Color color = textColor ? *textColor : enabled ? theme.color("colPrimary") : theme.m3("m3outline");
    if (!enabled) color.a *= 0.4;
    text(label, theme.pixelSize.small, rect, color, HAlign::Center, false);
}

void PanelUi::slider(FxKey id, const Rect& rect, double position, double track, const std::vector<double>& stops,
                     const std::function<std::string(double)>& tooltip, std::function<void(double)> moved,
                     const std::vector<double>& dividers) {
    const bool pressed = down(id);
    if (pressed) position = xsSliderPositionAt(rect, x_);
    drawXsSlider(cr, theme, rect, position, pressed, stops, track, dividers);
    if (pressed && tooltip) {
        const double handle = rect.x + 4 + std::clamp(position, 0.0, 1.0) * (rect.w - 8);
        tip_ = Tip{tooltip(position), {handle - 0.75, rect.cy() - 16.5, 1.5, 33}};
    }
    Zone zone;
    zone.id = id;
    zone.rect = rect;
    zone.drag = [rect, moved = std::move(moved)](double x, double) { moved(xsSliderPositionAt(rect, x)); };
    add(std::move(zone));
}

void PanelUi::text(const std::string& value, double size, const Rect& box, const Color& color, HAlign align, bool elide) {
    drawText(cr, value, styledText(theme, value, size), box, color, align, elide);
}

double PanelUi::textWidth(const std::string& value, double size) const {
    return measurer.naturalWidth(value, styledText(theme, value, size));
}

double PanelUi::textHeight(double size) const {
    return codenamemeep::textHeight(measurer, styledText(theme, "x", size));
}

std::string PanelUi::tr(std::string_view key, const std::string& arg) const {
    std::string out = translation.tr(key);
    if (const size_t at = out.find("%1"); at != std::string::npos) out.replace(at, 2, arg);
    return out;
}

std::vector<double> buttonGroupWidths(const std::vector<double>& preferred, int clickIndex, double total) {
    std::vector<double> widths = preferred;
    double flexible = 0;
    for (size_t i = 0; i < widths.size(); ++i) {
        if (std::abs(static_cast<int>(i) - clickIndex) <= 1) flexible += widths[i];
    }
    const double spare = total - std::accumulate(widths.begin(), widths.end(), 0.0);
    if (flexible <= 0 || spare == 0) return widths;
    if (spare > 0) {
        for (size_t i = 0; i < widths.size(); ++i) {
            if (std::abs(static_cast<int>(i) - clickIndex) <= 1) widths[i] += spare * widths[i] / flexible;
        }
        return widths;
    }
    // QGridLayoutRowData below the preferred size: larger items give up more.
    const double available = std::max(0.0, flexible + spare);
    std::vector<double> factors(widths.size(), 0.0);
    double sum = 0;
    for (size_t i = 0; i < widths.size(); ++i) {
        if (std::abs(static_cast<int>(i) - clickIndex) > 1) continue;
        factors[i] = widths[i] * std::pow(available / flexible, widths[i] / flexible);
        sum += factors[i];
    }
    for (size_t i = 0; i < widths.size(); ++i) {
        if (factors[i] > 0) widths[i] = available * factors[i] / sum;
    }
    return widths;
}

}  // namespace codenamemeep
