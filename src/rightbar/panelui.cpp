#include "rightbar/panelui.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include <pango/pangocairo.h>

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

void PanelUi::drawToolTip() {
    const TextStyle style = toolTipTextStyle(theme);
    const bool markup = tip_->text.find("<b>") != std::string::npos || tip_->text.find("<i>") != std::string::npos;
    std::vector<std::string> lines(1);
    for (size_t i = 0; i < tip_->text.size(); ++i) {
        if (tip_->text[i] == '\n') {
            lines.emplace_back();
        } else if (markup && tip_->text.compare(i, 4, "<br>") == 0) {
            lines.emplace_back();
            i += 3;
        } else {
            lines.back() += tip_->text[i];
        }
    }
    // Rich text: positions are not rounded, and bold is the same glyphs drawn
    // twice (the font's weight axis is pinned).
    struct Rich {
        PangoLayout* layout = nullptr;
        int boldFrom = -1;
        int boldTo = -1;
    };
    const auto rich = [&](std::string line) {
        Rich out;
        if (const size_t at = line.find("<b>"); at != std::string::npos) {
            line.erase(at, 3);
            const size_t end = line.find("</b>", at);
            if (end != std::string::npos) line.erase(end, 4);
            out.boldFrom = static_cast<int>(at);
            out.boldTo = static_cast<int>(std::min(end, line.size()));
        }
        out.layout = makeWrappedLayout(cr, line, style, 10000, true);
        pango_context_set_round_glyph_positions(pango_layout_get_context(out.layout), FALSE);
        pango_layout_context_changed(out.layout);
        return out;
    };
    double w = 0;
    for (const std::string& line : lines) {
        double width = 0;
        if (markup) {
            const Rich r = rich(line);
            int units = 0;
            pango_layout_get_size(r.layout, &units, nullptr);
            width = static_cast<double>(units) / PANGO_SCALE;
            g_object_unref(r.layout);
        } else {
            width = measurer.naturalWidth(line, style);
        }
        w = std::max(w, std::ceil(width));
    }
    const double h = codenamemeep::textHeight(measurer, style);
    const double textH = h * static_cast<double>(lines.size());
    ToolTipGeometry g = layoutToolTip(w, textH, tip_->anchor, window);
    // No room above: below the item instead.
    if (tip_->anchor.y - textH - 20 - 3 < window.y + 6) g.background.y = tip_->anchor.bottom() + 3 + 5;
    const Rect box{std::round(g.background.x), std::round(g.background.y), g.background.w, g.background.h};
    const Color color = theme.color("colOnTooltip");
    fillRounded(cr, box, theme.rounding.verysmall, theme.color("colTooltip"));
    for (size_t i = 0; i < lines.size(); ++i) {
        const Rect at{box.x + 10, box.y + 5 + h * static_cast<double>(i), w, h};
        if (!markup) {
            drawText(cr, lines[i], style, at, color, HAlign::Left, false);
            continue;
        }
        const Rich r = rich(lines[i]);
        int height = 0;
        pango_layout_get_pixel_size(r.layout, nullptr, &height);
        const double top = std::round(at.y + (at.h - height) / 2);
        setColor(cr, color);
        cairo_move_to(cr, at.x, top);
        pango_cairo_show_layout(cr, r.layout);
        if (r.boldTo > r.boldFrom) {
            PangoRectangle from;
            PangoRectangle to;
            pango_layout_index_to_pos(r.layout, r.boldFrom, &from);
            pango_layout_index_to_pos(r.layout, r.boldTo, &to);
            cairo_save(cr);
            cairo_rectangle(cr, at.x + pango_units_to_double(from.x), at.y, pango_units_to_double(to.x - from.x), at.h);
            cairo_clip(cr);
            cairo_move_to(cr, at.x + 0.5, top);
            pango_cairo_show_layout(cr, r.layout);
            cairo_restore(cr);
        }
        g_object_unref(r.layout);
    }
}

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
    if (tip_) drawToolTip();
    cr = nullptr;
    // What moved under a resting pointer.
    const FxKey before = hover_;
    syncHover();
    if (hover_ != before || retouch_) dirty = true;
    retouch_ = false;
    tapped_ = 0;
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

FxKey PanelUi::at(double x, double y) const {
    const Zone* z = top(x, y);
    return z ? z->id : 0;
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
    tapped_ = z->id;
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
    // A click shorter than a frame still makes a ripple.
    const bool tapped = tapped_ == id;
    if (tapped) {
        tapped_ = 0;
        retouch_ = true;
    }
    fx.rippleButton(cr, id, rect, look.radius, on ? look.rest : withAlpha(look.rest, 0), target, look.ripple,
                    on && (down(id) || tapped),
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

void PanelUi::toggle(FxKey id, const Rect& r, bool checked, bool held) {
    const double scale = r.h / 32;
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    const FxKey part = (id & ~FxKey{0xffffff}) | 0xfffff0;  // below the row's own keys
    const Color track = fx.color(part, theme.color(checked ? "colPrimary" : "colSurfaceContainerHighest"), fast);
    const Color border = fx.color(part + 1, checked ? theme.color("colPrimary") : theme.m3("m3outline"), fast);
    fillRounded(cr, r, r.h / 2, track);
    strokeInside(cr, r, r.h / 2, 2 * scale, border);
    const double size = fx.value(part + 2, (held ? 28 : checked ? 24 : 16) * scale, theme.animation.elementMoveSmall);
    const double margin = fx.value(part + 3, (checked ? (held ? 22 : 24) : (held ? 2 : 8)) * scale, theme.animation.elementMoveSmall);
    fillRounded(cr, {r.x + margin, r.y + (r.h - size) / 2, size, size}, size / 2,
                fx.color(part + 4, checked ? theme.m3("m3onPrimary") : theme.m3("m3outline"), fast));
}

double PanelUi::scroll(FxKey id, ScrollState& state, const Rect& view, double contentHeight) {
    const double range = std::max(0.0, contentHeight - view.h);
    state.target = std::clamp(state.target, 0.0, range);
    if (range > 0) {
        Zone zone;
        zone.id = id;
        zone.rect = view;
        zone.wheel = [&state, range](double steps, bool detents) {
            state.target = std::clamp(state.target + (detents ? steps * 50 : steps), 0.0, range);
        };
        add(std::move(zone));
    }
    static const AnimationSpec kAtOnce{};
    return std::round(fx.value(id, 0.0, state.target, down(id + 1) ? kAtOnce : theme.animation.scroll));
}

void PanelUi::scrollBar(FxKey id, ScrollState& state, const Rect& view, double contentHeight, double offset) {
    if (contentHeight <= view.h) return;
    const FxKey bar = id + 1;
    const Rect area{view.right() - 8, view.y, 8, view.h};
    const double trackY = area.y + theme.rounding.normal;
    const double trackH = std::max(1.0, area.h - theme.rounding.normal * 2);
    const double handleH = trackH * view.h / contentHeight;
    const double handleY = trackY + trackH * offset / contentHeight;
    const double alpha = fx.value(bar, 0, hovered(bar) || down(bar) ? 0.5 : 0, theme.animation.elementMoveFast);
    if (alpha > 0) {
        fillRounded(cr, {area.x + 2, handleY, 4, handleH}, 2, withAlpha(theme.color("colOnSurfaceVariant"), alpha));
    }
    Zone zone;
    zone.id = bar;
    zone.rect = area;
    // On the handle: drag it; elsewhere it jumps so that it is centred.
    zone.press = [this, &state, handleY, handleH] {
        state.grab = pressY_ >= handleY && pressY_ <= handleY + handleH ? pressY_ - handleY : handleH / 2;
    };
    zone.drag = [&state, trackY, trackH, contentHeight, range = contentHeight - view.h](double, double y) {
        state.target = std::clamp((y - state.grab - trackY) / trackH * contentHeight, 0.0, range);
    };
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
