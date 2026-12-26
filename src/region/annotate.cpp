#include "region/annotate.h"

#include <pango/pangocairo.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cmath>

namespace codenamemeep {

namespace {

constexpr double kButton = 36, kButtonGap = 2, kSeparator = 14, kBarPad = 8, kHandle = 5, kGrab = 10, kMinimum = 6;
constexpr double kWidths[Annotator::kSizes] = {3, 5, 8};
constexpr double kFonts[Annotator::kSizes] = {20, 30, 44};
constexpr double kRadii[Annotator::kSizes] = {12, 16, 22};  // the numbered marker
const Color kPalette[Annotator::kColors] = {{0.94, 0.27, 0.27}, {0.98, 0.80, 0.08}, {0.13, 0.77, 0.37},
                                            {0.23, 0.51, 0.96}, {1, 1, 1},          {0.07, 0.07, 0.07}};
constexpr const char* kIcons[Annotator::kButtonCount] = {
    "arrow_selector_tool", "north_east", "pen_size_2", "rectangle", "circle", "brush", "title",
    "counter_1",           "grid_on",    "undo",       "redo",      "content_copy", "save", "close"};
constexpr const char* kNames[Annotator::kButtonCount] = {
    "Select the area", "Arrow",    "Line",          "Rectangle",     "Ellipse",       "Brush",
    "Text  (Enter to finish)",     "Numbered marker", "Pixelate",    "Undo  (Ctrl+Z)", "Redo  (Ctrl+Y)",
    "Copy  (Enter)",   "Save  (Ctrl+S)", "Close  (Esc)"};

double luma(const Color& c) { return 0.299 * c.r + 0.587 * c.g + 0.114 * c.b; }

PangoLayout* boldLayout(cairo_t* cr, const std::string& text, double pixels) {
    PangoLayout* layout = pango_cairo_create_layout(cr);
    PangoFontDescription* font = pango_font_description_from_string("Sans Bold");
    pango_font_description_set_absolute_size(font, pixels * PANGO_SCALE);
    pango_layout_set_font_description(layout, font);
    pango_font_description_free(font);
    pango_layout_set_text(layout, text.c_str(), -1);
    return layout;
}

}  // namespace

Annotator::Annotator(cairo_surface_t* frame, double width, double height, Rect selection)
    : frame_(frame), width_(width), height_(height), selection_(selection) {}

// ---------------------------------------------------------------- layout

Annotator::Layout Annotator::layout() const {
    Layout l;
    const Rect& s = selection_;
    const double w = 2 * kBarPad + kButtonCount * kButton + (kButtonCount - 1) * kButtonGap + 2 * kSeparator;
    const double h = kButton + 2 * kBarPad;
    const double x = std::clamp(s.cx() - w / 2, 8.0, std::max(8.0, width_ - w - 8));
    double y = s.bottom() + 12;
    const bool below = y + h <= height_ - 8;
    if (!below) y = s.y - 12 - h;
    if (y < 8) y = std::max(8.0, s.bottom() - h - 12);
    l.bar = {x, y, w, h};
    double bx = x + kBarPad;
    for (int i = 0; i < kButtonCount; ++i) {
        if (i == kUndo || i == kCopy) bx += kSeparator;
        l.buttons[i] = {bx, y + kBarPad, kButton, kButton};
        bx += kButton + kButtonGap;
    }
    if (tool_ == Tool::Select || tool_ == Tool::Pixelate) return l;
    constexpr double dot = 24, gap = 6, styleH = 40;
    const double styleW = 2 * 12 + (kColors + kSizes) * dot + (kColors + kSizes - 2) * gap + 18;
    const double sx = std::clamp(s.cx() - styleW / 2, 8.0, std::max(8.0, width_ - styleW - 8));
    double sy = below ? y + h + 8 : y - 8 - styleH;
    if (sy + styleH > height_ - 8) sy = y - 8 - styleH;
    if (sy < 8) sy = y + h + 8;
    l.hasStyle = true;
    l.style = {sx, sy, styleW, styleH};
    double dx = sx + 12;
    for (int i = 0; i < kColors + kSizes; ++i) {
        if (i == kColors) dx += 18 - gap;
        l.dots[i] = {dx, sy + (styleH - dot) / 2, dot, dot};
        dx += dot + gap;
    }
    return l;
}

int Annotator::buttonAt(double x, double y) const {
    const Layout l = layout();
    for (int i = 0; i < kButtonCount; ++i) {
        if (l.buttons[i].contains(x, y)) return i;
    }
    return -1;
}

int Annotator::styleAt(double x, double y) const {
    const Layout l = layout();
    if (!l.hasStyle) return -1;
    for (int i = 0; i < kColors + kSizes; ++i) {
        if (l.dots[i].contains(x, y)) return i;
    }
    return -1;
}

std::pair<double, double> Annotator::handle(int index) const {
    static constexpr int dx[8] = {0, 1, 2, 2, 2, 1, 0, 0}, dy[8] = {0, 0, 0, 1, 2, 2, 2, 1};
    const Rect& s = selection_;
    return {s.x + s.w * dx[index] / 2, s.y + s.h * dy[index] / 2};
}

int Annotator::handleAt(double x, double y) const {
    if (tool_ != Tool::Select) return -1;
    for (int i = 0; i < 8; ++i) {
        const auto [hx, hy] = handle(i);
        if (std::abs(x - hx) <= kGrab && std::abs(y - hy) <= kGrab) return i;
    }
    return -1;
}

// ---------------------------------------------------------------- editing

void Annotator::commitText() {
    if (editing_ >= 0 && editing_ < static_cast<int>(items_.size()) && items_[static_cast<size_t>(editing_)].text.empty()) {
        items_.erase(items_.begin() + editing_);
    }
    editing_ = -1;
}

void Annotator::undo() {
    commitText();
    if (drag_ == Drag::Draw) drag_ = Drag::None;  // the item under the drag goes
    if (items_.empty()) return;
    redo_.push_back(std::move(items_.back()));
    items_.pop_back();
}

void Annotator::redo() {
    commitText();
    if (drag_ == Drag::Draw) drag_ = Drag::None;
    if (redo_.empty()) return;
    items_.push_back(std::move(redo_.back()));
    redo_.pop_back();
}

void Annotator::pixelate(Item& a) const {
    const double iw = cairo_image_surface_get_width(frame_), ih = cairo_image_surface_get_height(frame_);
    const double kx = iw / width_, ky = ih / height_;
    const double l = std::min(a.x0, a.x1), t = std::min(a.y0, a.y1), r = std::max(a.x0, a.x1), b = std::max(a.y0, a.y1);
    const int ix = std::clamp(static_cast<int>(std::floor(l * kx)), 0, static_cast<int>(iw) - 1);
    const int iy = std::clamp(static_cast<int>(std::floor(t * ky)), 0, static_cast<int>(ih) - 1);
    const int pw = std::clamp(static_cast<int>(std::ceil((r - l) * kx)), 1, static_cast<int>(iw) - ix);
    const int ph = std::clamp(static_cast<int>(std::ceil((b - t) * ky)), 1, static_cast<int>(ih) - iy);
    a.block = std::max(6, static_cast<int>(std::lround(std::min(pw, ph) / 14.0)));
    cairo_surface_t* small = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (pw + a.block - 1) / a.block,
                                                        (ph + a.block - 1) / a.block);
    cairo_t* cr = cairo_create(small);
    cairo_scale(cr, 1.0 / a.block, 1.0 / a.block);
    cairo_set_source_surface(cr, frame_, -ix, -iy);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
    cairo_paint(cr);
    cairo_destroy(cr);
    a.mosaic = std::shared_ptr<cairo_surface_t>(small, cairo_surface_destroy);
    a.pixelsW = pw;
    a.pixelsH = ph;
}

Annotator::Result Annotator::click(int button) {
    if (button == kCopy || button == kSave) {
        commitText();
        return button == kCopy ? Result::Copy : Result::Save;
    }
    if (button == kClose) return Result::Close;
    if (button == kUndo) undo();
    else if (button == kRedo) redo();
    else {
        commitText();
        tool_ = static_cast<Tool>(button);
    }
    return Result::None;
}

void Annotator::press(double x, double y) {
    pointerX_ = x;
    pointerY_ = y;
    // The bars act on the release (release()).
    hover_ = buttonAt(x, y);
    if (hover_ >= 0) return;
    const Layout l = layout();
    const int style = styleAt(x, y);
    if (style >= 0) {
        if (style < kColors) color_ = style;
        else size_ = style - kColors;
        if (editing_ >= 0) {
            items_[static_cast<size_t>(editing_)].color = color_;
            items_[static_cast<size_t>(editing_)].size = size_;
        }
        return;
    }
    // The bars' own background takes the press.
    if (l.bar.contains(x, y) || (l.hasStyle && l.style.contains(x, y))) return;
    if (tool_ != Tool::Select) {
        commitText();
        if (!selection_.contains(x, y)) return;
        Item a;
        a.type = tool_;
        a.color = color_;
        a.size = size_;
        a.x0 = a.x1 = x;
        a.y0 = a.y1 = y;
        if (tool_ == Tool::Brush) a.points.emplace_back(x, y);
        if (tool_ == Tool::Number) {
            a.number = 1;
            for (const Item& o : items_) a.number += o.type == Tool::Number;
        }
        items_.push_back(std::move(a));
        redo_.clear();
        if (tool_ == Tool::Text) editing_ = static_cast<int>(items_.size()) - 1;
        else if (tool_ != Tool::Number) drag_ = Drag::Draw;
        return;
    }
    start_ = selection_;
    handle_ = handleAt(x, y);
    if (handle_ >= 0) {
        drag_ = Drag::Resize;
    } else if (selection_.contains(x, y)) {
        drag_ = Drag::Move;
        anchorX_ = x - selection_.x;
        anchorY_ = y - selection_.y;
    } else {
        drag_ = Drag::Create;
        anchorX_ = x;
        anchorY_ = y;
    }
}

void Annotator::motion(double x, double y) {
    pointerX_ = x;
    pointerY_ = y;
    const double px = std::clamp(x, 0.0, width_), py = std::clamp(y, 0.0, height_);
    // The drawing stays on the picture: the area moves over it (so that a
    // pixelated patch cannot slide off what it hides).
    if (drag_ == Drag::Create) {
        selection_ = {std::min(anchorX_, px), std::min(anchorY_, py), std::abs(px - anchorX_), std::abs(py - anchorY_)};
    } else if (drag_ == Drag::Move) {
        selection_.x = std::clamp(px - anchorX_, 0.0, width_ - selection_.w);
        selection_.y = std::clamp(py - anchorY_, 0.0, height_ - selection_.h);
    } else if (drag_ == Drag::Resize) {
        double l = start_.x, t = start_.y, r = start_.right(), b = start_.bottom();
        if (handle_ == 0 || handle_ == 6 || handle_ == 7) l = px;
        if (handle_ >= 2 && handle_ <= 4) r = px;
        if (handle_ <= 2) t = py;
        if (handle_ >= 4 && handle_ <= 6) b = py;
        selection_ = {std::min(l, r), std::min(t, b), std::abs(r - l), std::abs(b - t)};
    } else if (drag_ == Drag::Draw && !items_.empty()) {
        Item& a = items_.back();
        a.x1 = std::clamp(x, selection_.x, selection_.right());
        a.y1 = std::clamp(y, selection_.y, selection_.bottom());
        if (a.type == Tool::Brush
            && (a.points.empty() || std::hypot(a.x1 - a.points.back().first, a.y1 - a.points.back().second) >= 1.5)) {
            a.points.emplace_back(a.x1, a.y1);
        }
    }
    hover_ = buttonAt(x, y);
    hoverStyle_ = styleAt(x, y);
}

void Annotator::leave() {
    hover_ = hoverStyle_ = -1;
}

Annotator::Result Annotator::release(double x, double y) {
    const Drag drag = drag_;
    drag_ = Drag::None;
    if (drag == Drag::None) {
        const int button = buttonAt(x, y);
        // Pressed and released on the same button.
        return button >= 0 && button == hover_ ? click(button) : Result::None;
    }
    if (drag == Drag::Draw && !items_.empty()) {
        Item& a = items_.back();
        const bool tiny = std::abs(a.x1 - a.x0) < 3 && std::abs(a.y1 - a.y0) < 3;
        if (a.type != Tool::Brush && tiny) items_.pop_back();
        else if (a.type == Tool::Pixelate) pixelate(a);
    } else if (selection_.w < kMinimum || selection_.h < kMinimum) {
        selection_ = start_;
    }
    return Result::None;
}

Annotator::Result Annotator::key(uint32_t sym, const std::string& utf8, const KeyModifiers& mods) {
    const bool enter = sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter;
    const bool z = sym == XKB_KEY_z || sym == XKB_KEY_Z;
    if (editing_ >= 0) {
        std::string& text = items_[static_cast<size_t>(editing_)].text;
        if (sym == XKB_KEY_Escape || (enter && !mods.shift)) commitText();
        else if (enter) text += "\n";
        else if (sym == XKB_KEY_BackSpace) {
            // A whole UTF-8 character.
            while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80) text.pop_back();
            if (!text.empty()) text.pop_back();
        } else if (mods.ctrl && z) undo();
        else if (!mods.ctrl && !utf8.empty() && static_cast<unsigned char>(utf8[0]) >= 0x20 && utf8[0] != 0x7f
                 && text.size() < 400) {
            text += utf8;
        }
        return Result::None;
    }
    if (sym == XKB_KEY_Escape) return Result::Close;
    if (enter || (mods.ctrl && (sym == XKB_KEY_c || sym == XKB_KEY_C))) return Result::Copy;
    if (mods.ctrl && (sym == XKB_KEY_s || sym == XKB_KEY_S)) return Result::Save;
    if (mods.ctrl && z) mods.shift ? redo() : undo();
    else if (mods.ctrl && (sym == XKB_KEY_y || sym == XKB_KEY_Y)) redo();
    return Result::None;
}

Annotator::Cursor Annotator::cursor() const {
    static constexpr Cursor resize[8] = {Cursor::ResizeNwse, Cursor::ResizeNs,   Cursor::ResizeNesw, Cursor::ResizeEw,
                                         Cursor::ResizeNwse, Cursor::ResizeNs,   Cursor::ResizeNesw, Cursor::ResizeEw};
    if (drag_ == Drag::Resize) return resize[handle_];
    if (drag_ == Drag::Move) return Cursor::Move;
    if (drag_ == Drag::Create || drag_ == Drag::Draw) return Cursor::Crosshair;
    if (buttonAt(pointerX_, pointerY_) >= 0 || styleAt(pointerX_, pointerY_) >= 0) return Cursor::Pointer;
    const Layout l = layout();
    if (l.bar.contains(pointerX_, pointerY_) || (l.hasStyle && l.style.contains(pointerX_, pointerY_))) {
        return Cursor::Default;
    }
    const bool inside = selection_.contains(pointerX_, pointerY_);
    if (tool_ != Tool::Select) {
        if (!inside) return Cursor::Default;
        return tool_ == Tool::Text ? Cursor::Text : Cursor::Crosshair;
    }
    const int h = handleAt(pointerX_, pointerY_);
    if (h >= 0) return resize[h];
    return inside ? Cursor::Move : Cursor::Crosshair;
}

// ---------------------------------------------------------------- drawing

void Annotator::paintItem(cairo_t* cr, const Item& a, bool editing) {
    const Color color = kPalette[a.color];
    cairo_save(cr);
    cairo_new_path(cr);
    setColor(cr, color);
    cairo_set_line_width(cr, kWidths[a.size]);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    switch (a.type) {
    case Tool::Select: break;
    case Tool::Arrow: {
        const double dx = a.x1 - a.x0, dy = a.y1 - a.y0, length = std::hypot(dx, dy);
        if (length < 1) break;
        const double head = std::min(length * 0.6, std::max(14.0, kWidths[a.size] * 4.2));
        const double angle = std::atan2(dy, dx), spread = 0.5;
        cairo_move_to(cr, a.x0, a.y0);
        cairo_line_to(cr, a.x1 - std::cos(angle) * head * 0.8, a.y1 - std::sin(angle) * head * 0.8);
        cairo_stroke(cr);
        cairo_move_to(cr, a.x1, a.y1);
        cairo_line_to(cr, a.x1 - std::cos(angle - spread) * head, a.y1 - std::sin(angle - spread) * head);
        cairo_line_to(cr, a.x1 - std::cos(angle + spread) * head, a.y1 - std::sin(angle + spread) * head);
        cairo_close_path(cr);
        cairo_fill(cr);
        break;
    }
    case Tool::Line:
        cairo_move_to(cr, a.x0, a.y0);
        cairo_line_to(cr, a.x1, a.y1);
        cairo_stroke(cr);
        break;
    case Tool::Rectangle:
        cairo_rectangle(cr, std::min(a.x0, a.x1), std::min(a.y0, a.y1), std::abs(a.x1 - a.x0), std::abs(a.y1 - a.y0));
        cairo_stroke(cr);
        break;
    case Tool::Ellipse: {
        const double rx = std::abs(a.x1 - a.x0) / 2, ry = std::abs(a.y1 - a.y0) / 2;
        if (rx < 0.5 || ry < 0.5) break;
        cairo_save(cr);
        cairo_translate(cr, (a.x0 + a.x1) / 2, (a.y0 + a.y1) / 2);
        cairo_scale(cr, rx, ry);
        cairo_arc(cr, 0, 0, 1, 0, 2 * M_PI);
        cairo_restore(cr);
        cairo_stroke(cr);
        break;
    }
    case Tool::Brush:
        if (a.points.empty()) break;
        cairo_move_to(cr, a.points[0].first, a.points[0].second);
        if (a.points.size() == 1) cairo_line_to(cr, a.points[0].first + 0.01, a.points[0].second);
        for (size_t i = 1; i < a.points.size(); ++i) cairo_line_to(cr, a.points[i].first, a.points[i].second);
        cairo_stroke(cr);
        break;
    case Tool::Text: {
        PangoLayout* layout = boldLayout(cr, a.text.empty() ? " " : a.text, kFonts[a.size]);
        cairo_move_to(cr, a.x0, a.y0);
        pango_cairo_layout_path(cr, layout);
        setColor(cr, withAlpha(luma(color) < 0.5 ? Color{1, 1, 1} : Color{0, 0, 0}, 0.55));
        cairo_set_line_width(cr, std::max(2.0, kFonts[a.size] / 9));
        cairo_stroke_preserve(cr);
        setColor(cr, color);
        cairo_fill(cr);
        if (editing) {
            PangoRectangle caret;
            pango_layout_get_cursor_pos(layout, static_cast<int>(a.text.size()), &caret, nullptr);
            cairo_rectangle(cr, a.x0 + caret.x / double(PANGO_SCALE) + 1, a.y0 + caret.y / double(PANGO_SCALE), 2,
                            caret.height / double(PANGO_SCALE));
            cairo_fill(cr);
        }
        g_object_unref(layout);
        break;
    }
    case Tool::Number: {
        const double radius = kRadii[a.size];
        cairo_arc(cr, a.x0, a.y0, radius, 0, 2 * M_PI);
        cairo_fill(cr);
        PangoLayout* layout = boldLayout(cr, std::to_string(a.number), radius * 1.15);
        int w = 0, h = 0;
        pango_layout_get_pixel_size(layout, &w, &h);
        setColor(cr, luma(color) > 0.55 ? Color{0.07, 0.07, 0.07} : Color{1, 1, 1});
        cairo_move_to(cr, a.x0 - w / 2.0, a.y0 - h / 2.0);
        pango_cairo_show_layout(cr, layout);
        g_object_unref(layout);
        break;
    }
    case Tool::Pixelate: {
        const double l = std::min(a.x0, a.x1), t = std::min(a.y0, a.y1), w = std::abs(a.x1 - a.x0), h = std::abs(a.y1 - a.y0);
        if (a.mosaic) {
            cairo_rectangle(cr, l, t, w, h);
            cairo_clip(cr);
            cairo_translate(cr, l, t);
            cairo_scale(cr, a.block * w / a.pixelsW, a.block * h / a.pixelsH);
            cairo_set_source_surface(cr, a.mosaic.get(), 0, 0);
            cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
            cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
            cairo_paint(cr);
        } else {
            const double dash[2] = {6, 4};
            cairo_set_dash(cr, dash, 2, 0);
            setColor(cr, {1, 1, 1, 0.9});
            cairo_set_line_width(cr, 1.5);
            cairo_rectangle(cr, l, t, w, h);
            cairo_stroke(cr);
        }
        break;
    }
    }
    cairo_restore(cr);
}

void Annotator::draw(cairo_t* cr, const Theme& theme, const Translation& tr, const TextMeasurer& measurer) const {
    const Rect& s = selection_;
    const double fw = cairo_image_surface_get_width(frame_), fh = cairo_image_surface_get_height(frame_);
    const auto picture = [&] {
        cairo_save(cr);
        cairo_scale(cr, width_ / fw, height_ / fh);
        cairo_set_source_surface(cr, frame_, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
        cairo_paint(cr);
        cairo_restore(cr);
    };
    picture();
    cairo_new_path(cr);
    cairo_set_source_rgba(cr, 0, 0, 0, 0.52);
    cairo_paint(cr);
    cairo_save(cr);
    cairo_rectangle(cr, s.x, s.y, s.w, s.h);
    cairo_clip(cr);
    picture();
    for (size_t i = 0; i < items_.size(); ++i) paintItem(cr, items_[i], static_cast<int>(i) == editing_);
    cairo_restore(cr);

    const Color primary = theme.color("colPrimary");
    cairo_new_path(cr);
    cairo_rectangle(cr, s.x - 1, s.y - 1, s.w + 2, s.h + 2);
    setColor(cr, primary);
    cairo_set_line_width(cr, 2);
    cairo_stroke(cr);
    if (tool_ == Tool::Select) {
        for (int i = 0; i < 8; ++i) {
            const auto [hx, hy] = handle(i);
            cairo_new_path(cr);
            cairo_arc(cr, hx, hy, kHandle + 1.5, 0, 2 * M_PI);
            setColor(cr, theme.m3("m3surfaceContainer"));
            cairo_fill(cr);
            cairo_arc(cr, hx, hy, kHandle - 0.5, 0, 2 * M_PI);
            setColor(cr, primary);
            cairo_fill(cr);
        }
    }

    const Layout l = layout();
    const auto pill = [&](const Rect& r) {
        drawShadow(cr, r, r.h / 2, theme.color("colShadow"), 9);
        fillRounded(cr, r, r.h / 2, theme.m3("m3surfaceContainer"));
    };
    pill(l.bar);
    for (int i = 0; i < kButtonCount; ++i) {
        const Rect& r = l.buttons[i];
        const bool hot = hover_ == i, on = i < kUndo && i == static_cast<int>(tool_);
        const bool off = (i == kUndo && items_.empty()) || (i == kRedo && redo_.empty());
        if (i == kCopy) fillRounded(cr, r, r.w / 2, theme.color(hot ? "colPrimaryHover" : "colPrimary"));
        else if (on) fillRounded(cr, r, r.w / 2, theme.color("colSecondaryContainer"));
        else if (hot && !off) fillRounded(cr, r, r.w / 2, theme.color("colLayer1Hover"));
        const char* ink = i == kCopy ? "colOnPrimary" : on ? "colOnSecondaryContainer" : "colOnSurfaceVariant";
        drawSymbol(cr, kIcons[i], theme, 22, r, withAlpha(theme.color(ink), off ? 0.35 : 1), 0, on ? 1 : 0);
    }
    if (l.hasStyle) {
        pill(l.style);
        for (int i = 0; i < kColors + kSizes; ++i) {
            const Rect& r = l.dots[i];
            const bool hot = hoverStyle_ == i;
            cairo_new_path(cr);
            if (i < kColors) {
                cairo_arc(cr, r.cx(), r.cy(), r.w / 2 - (hot ? 1 : 2.5), 0, 2 * M_PI);
                setColor(cr, kPalette[i]);
                cairo_fill_preserve(cr);
                setColor(cr, withAlpha(theme.color("colSubtext"), 0.6));
                cairo_set_line_width(cr, 1);
                cairo_stroke(cr);
                if (i == color_) {
                    cairo_arc(cr, r.cx(), r.cy(), r.w / 2 + 0.5, 0, 2 * M_PI);
                    setColor(cr, primary);
                    cairo_set_line_width(cr, 2.5);
                    cairo_stroke(cr);
                }
            } else {
                const int k = i - kColors;
                if (k == size_ || hot) {
                    fillRounded(cr, r, r.w / 2, theme.color(k == size_ ? "colSecondaryContainer" : "colLayer1Hover"));
                }
                cairo_new_path(cr);
                cairo_arc(cr, r.cx(), r.cy(), 2.5 + k * 2.2, 0, 2 * M_PI);
                setColor(cr, theme.color("colOnSurfaceVariant"));
                cairo_fill(cr);
            }
        }
    }
    if (hover_ >= 0 && drag_ == Drag::None) {
        const std::string name = tr.tr(kNames[hover_]);
        const TextStyle style = styledText(theme, name, theme.pixelSize.smallie);
        const TextSize size = measurer.measure(name, style);
        const Rect& b = l.buttons[hover_];
        const double w = size.width + 20, h = size.height + 10;
        const double x = std::clamp(b.cx() - w / 2, 4.0, std::max(4.0, width_ - w - 4));
        const double y = l.bar.y - h - 6 >= 4 ? l.bar.y - h - 6 : l.bar.bottom() + 6;
        fillRounded(cr, {x, y, w, h}, theme.rounding.verysmall, theme.color("colOnLayer0"));
        drawText(cr, name, style, {x + 10, y, w - 20, h}, theme.color("colLayer0Base"), HAlign::Left, false);
    }
}

bool Annotator::writePng(const std::string& path) {
    commitText();
    const double iw = cairo_image_surface_get_width(frame_), ih = cairo_image_surface_get_height(frame_);
    const double kx = iw / width_, ky = ih / height_;
    const int x = std::clamp(static_cast<int>(std::lround(selection_.x * kx)), 0, static_cast<int>(iw) - 1);
    const int y = std::clamp(static_cast<int>(std::lround(selection_.y * ky)), 0, static_cast<int>(ih) - 1);
    const int w = std::clamp(static_cast<int>(std::lround(selection_.w * kx)), 1, static_cast<int>(iw) - x);
    const int h = std::clamp(static_cast<int>(std::lround(selection_.h * ky)), 1, static_cast<int>(ih) - y);
    cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(out);
    cairo_set_source_surface(cr, frame_, -x, -y);
    cairo_paint(cr);
    cairo_translate(cr, -x, -y);
    cairo_scale(cr, kx, ky);
    for (Item& a : items_) {
        // Copy or save mid-drag: the box has no mosaic yet and would leave the text readable.
        if (a.type == Tool::Pixelate && !a.mosaic) pixelate(a);
        paintItem(cr, a, false);
    }
    cairo_destroy(cr);
    const bool ok = cairo_surface_write_to_png(out, path.c_str()) == CAIRO_STATUS_SUCCESS;
    cairo_surface_destroy(out);
    return ok;
}

}  // namespace codenamemeep
