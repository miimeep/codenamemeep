#include "bar/traymenu.h"

#include <cairo.h>

#include <algorithm>
#include <cmath>

#include "overlay/util.h"       // cell, textHeight
#include "sidebar/converter.h"  // qtCenterOffset, qtSymbolWidth

namespace codenamemeep {

namespace {

constexpr unsigned kFxMenu = 0x5e;  // this view's own Effects keys
constexpr double kPi = 3.14159265358979323846;

TextStyle labelStyle(const Theme& theme, const std::string& text, double size) {
    return styledText(theme, text, size);
}

// The vertical place of an item of `h` in a 36 px row whose RowLayout is `rowH`
// tall: the RowLayout centred by anchors (alignWhenCentered), the item by the
// layout, which rounds a half pixel down the page.
double itemY(double rowY, double rowH, double h) {
    return rowY + qtCenterOffset(TrayMenuView::kRowHeight, rowH) + std::floor((rowH - h) / 2 + 0.5);
}

}  // namespace

TrayMenuView::TrayMenuView(Env env, Host host, std::string itemId, bool pinned)
    : env_(std::move(env)), host_(std::move(host)), itemId_(std::move(itemId)), pinned_(pinned) {
    rebuild();
}

double TrayMenuView::textWidth(const std::string& text, double size) const {
    // Text.implicitWidth rounded up; Pango's unhinted advances come out a few
    // hundredths above FreeType's ("Show &notifications": 118.02 vs Qt's 117.98).
    return std::ceil(env_.measurer.naturalWidth(text, labelStyle(env_.theme, text, size)) - 0.05);
}

double TrayMenuView::symbolWidth(const std::string& name, double size) const {
    return qtSymbolWidth(env_.measurer, name, materialSymbol(env_.theme, size, 0));
}

void TrayMenuView::setMenu(const DbusMenuEntry* root) {
    root_ = root;
    // Pages whose entry went away are popped.
    while (stack_.size() > 1) {
        const DbusMenuEntry* top = root_ ? findMenuEntry(*root_, stack_.back()) : nullptr;
        if (top && top->hasChildren()) break;
        stack_.pop_back();
    }
    rebuild();
}

TrayMenuPage TrayMenuView::buildPage(int32_t id, bool isSubMenu, bool showPin) const {
    const Theme& theme = env_.theme;
    TrayMenuPage page;
    page.id = id;
    page.isSubMenu = isSubMenu;
    const DbusMenuEntry* menu = root_ ? findMenuEntry(*root_, id) : nullptr;
    std::vector<const DbusMenuEntry*> entries;
    if (menu) {
        for (const DbusMenuEntry& child : menu->children) {
            if (child.visible) entries.push_back(&child);
        }
    }
    for (const DbusMenuEntry* e : entries) {
        if (!e->iconName.empty() || !e->iconData.empty()) page.iconColumn = true;
        if (e->toggle != MenuToggle::None) page.checkColumn = true;
    }
    const double pad = 2 * kHorizontalPadding;
    double y = 0;
    const auto add = [&](TrayMenuRow row, double top, double height, double bottom) {
        y += top;
        row.rect = {0, y, 0, height};
        y += height + bottom;
        page.implicitWidth = std::max(page.implicitWidth, row.implicitWidth);
        page.rows.push_back(row);
    };
    if (isSubMenu) {
        TrayMenuRow back;
        back.kind = TrayMenuRow::Kind::Back;
        back.implicitWidth = pad + symbolWidth("chevron_left", 20) + kSpacing
                             + textWidth(env_.tr("Back"), theme.pixelSize.small);
        add(back, 0, kRowHeight, 0);
    }
    if (showPin) {
        TrayMenuRow pin;
        pin.kind = TrayMenuRow::Kind::Pin;
        pin.implicitWidth = pad + symbolWidth("push_pin", 18) + kSpacing
                            + textWidth(env_.tr(pinned_ ? "Unpin" : "Pin"), theme.pixelSize.small);
        add(pin, 0, kRowHeight, 0);
    }
    if (showRule_ || isSubMenu || showPin) {
        TrayMenuRow rule;
        rule.kind = TrayMenuRow::Kind::Rule;
        add(rule, 4, 1, 4);
    }
    // The entry's RowLayout: [check column] [icon column] label [submenu chevron
    // Loader]; the Loader takes its spacing even when empty.
    double columns = 0;
    if (page.checkColumn) columns += kColumn + kSpacing;
    if (page.iconColumn) columns += kColumn + kSpacing;
    for (const DbusMenuEntry* e : entries) {
        TrayMenuRow row;
        row.kind = e->separator ? TrayMenuRow::Kind::Separator : TrayMenuRow::Kind::Entry;
        row.id = e->id;
        row.entry = e;
        const double label = e->separator ? 0 : textWidth(e->text, theme.pixelSize.smallie);
        const double chevron = e->hasChildren() ? symbolWidth("chevron_right", 20) : 0;
        row.implicitWidth = pad + columns + label + kSpacing + chevron;
        if (e->separator) add(row, 4, 1, 4);
        else add(row, 0, kRowHeight, 0);
    }
    page.implicitHeight = y;
    return page;
}

void TrayMenuView::rebuild() {
    pages_.clear();
    const bool showPin = !itemId_.empty() && stack_.size() == 1;
    for (size_t i = 0; i < stack_.size(); ++i) pages_.push_back(buildPage(stack_[i], i > 0, showPin));
    // StackView fills the background: every row is the page's width.
    double width = 0;
    for (const TrayMenuPage& p : pages_) width = std::max(width, p.implicitWidth);
    for (TrayMenuPage& p : pages_) {
        for (TrayMenuRow& row : p.rows) row.rect.w = width;
    }
    hovered_ = -1;
}

double TrayMenuView::windowWidth() const {
    double w = 0;
    for (const TrayMenuPage& p : pages_) w = std::max(w, p.implicitWidth);
    return std::round(w + 2 * kPadding + 2 * env_.theme.sizes.elevationMargin);
}

double TrayMenuView::windowHeight() const {
    double h = 0;
    for (const TrayMenuPage& p : pages_) h = std::max(h, p.implicitHeight);
    return std::ceil(h + 2 * kPadding + 2 * env_.theme.sizes.elevationMargin);
}

Rect TrayMenuView::background() const {
    const double margin = env_.theme.sizes.elevationMargin;
    return {margin, margin, windowWidth() - 2 * margin, current().implicitHeight + 2 * kPadding};
}

double TrayMenuView::pageX() const {
    return env_.theme.sizes.elevationMargin + kPadding;
}

double TrayMenuView::pageY() const {
    return env_.theme.sizes.elevationMargin + kPadding;
}

int TrayMenuView::rowAt(double x, double y) const {
    const Rect bg = background();
    if (!bg.contains(x, y)) return -1;
    const double px = x - pageX();
    const double py = y - pageY();
    const std::vector<TrayMenuRow>& rows = current().rows;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].rect.contains(px, py)) return static_cast<int>(i);
    }
    return -1;
}

void TrayMenuView::push(int32_t id) {
    stack_.push_back(id);
    ++pageSerial_;
    if (host_.submenuOpened) host_.submenuOpened(id);
    rebuild();
}

void TrayMenuView::pop() {
    if (stack_.size() <= 1) return;
    const int32_t id = stack_.back();
    stack_.pop_back();
    ++pageSerial_;
    if (host_.submenuClosed) host_.submenuClosed(id);
    rebuild();
}

bool TrayMenuView::motion(double x, double y) {
    const int row = rowAt(x, y);
    if (row == hovered_) return false;
    hovered_ = row;
    return true;
}

void TrayMenuView::leave() {
    hovered_ = -1;
}

bool TrayMenuView::press(double x, double y, uint32_t button) {
    constexpr uint32_t kLeft = 0x110;
    constexpr uint32_t kRight = 0x111;
    constexpr uint32_t kBack = 0x116;
    if (button == kRight || button == kBack) {
        // The window's MouseArea: Back and right presses pop a submenu.
        if (stack_.size() > 1) {
            pop();
            return true;
        }
        return false;
    }
    if (button != kLeft) return false;
    const int row = rowAt(x, y);
    if (row < 0) return false;
    const TrayMenuRow& r = current().rows[static_cast<size_t>(row)];
    if (r.kind == TrayMenuRow::Kind::Back) {
        pop();  // downAction
        return true;
    }
    if (r.kind == TrayMenuRow::Kind::Rule || r.kind == TrayMenuRow::Kind::Separator) return false;
    pressed_ = row;
    pressX_ = x;
    pressY_ = y;
    return true;
}

bool TrayMenuView::release(double, double, uint32_t button) {
    if (button != 0x110 || pressed_ < 0) return false;
    const auto index = static_cast<size_t>(pressed_);
    pressed_ = -1;
    if (index >= current().rows.size()) return true;
    const TrayMenuRow r = current().rows[index];
    // releaseAction: on release, wherever the pointer is.
    if (r.kind == TrayMenuRow::Kind::Pin) {
        if (host_.togglePin) host_.togglePin();
    } else if (r.kind == TrayMenuRow::Kind::Entry && r.entry) {
        if (r.entry->hasChildren()) {
            push(r.id);
        } else {
            if (host_.triggered) host_.triggered(r.id);
            if (host_.close) host_.close();
        }
    }
    return true;
}

void TrayMenuView::draw(cairo_t* cr, Effects& fx) {
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    const Color text = theme.m3("m3onBackground");
    const Color hover = theme.color("colLayer1Hover");
    const double radius = theme.rounding.windowRounding;
    const double buttonRadius = radius - kPadding;
    const AnimationSpec& fast = theme.animation.elementMoveFast;

    // popupBackground: fades in once; its height follows the shown page (elementResize).
    const Rect rest = background();
    const double height = fx.value(fxKey(kFxMenu, 1), rest.h, theme.animation.elementResize);
    const Rect bg{rest.x, rest.y, rest.w, height};
    const double opacity = fx.value(fxKey(kFxMenu, 2), 0.0, 1.0, fast);
    cairo_push_group(cr);
    drawShadow(cr, bg, radius, theme.color("colShadow"), 0.9 * theme.sizes.elevationMargin);
    fillRounded(cr, bg, radius, theme.color("colLayer0"));
    strokeRoundedBorder(cr, bg, radius, theme.color("colLayer0Border"));

    cairo_save(cr);
    cairo_rectangle(cr, bg.x, bg.y, bg.w, bg.h);  // clip: true
    cairo_clip(cr);
    const TrayMenuPage& page = current();
    // SubMenu { opacity: shown ? 1 : 0 }: the page shown fades in.
    const double pageOpacity = fx.value(fxKey(kFxMenu, 3, pageSerial_), 0.0, 1.0, fast);
    cairo_push_group(cr);
    const double ox = pageX();
    const double oy = pageY();
    const TextStyle small = labelStyle(theme, "Abc", theme.pixelSize.small);
    const TextStyle smallie = labelStyle(theme, "Abc", theme.pixelSize.smallie);
    const double smallH = textHeight(m, small);
    const double smallieH = textHeight(m, smallie);
    const auto symbolH = [&](double size) { return textHeight(m, materialSymbol(theme, size, 0)); };
    for (size_t i = 0; i < page.rows.size(); ++i) {
        const TrayMenuRow& row = page.rows[i];
        const Rect r{ox + row.rect.x, oy + row.rect.y, row.rect.w, row.rect.h};
        const FxKey key = fxKey(kFxMenu, 4 + i, pageSerial_);
        switch (row.kind) {
        case TrayMenuRow::Kind::Rule:
            cairo_rectangle(cr, r.x, r.y, r.w, r.h);
            setColor(cr, theme.color("colSubtext"));
            cairo_fill(cr);
            continue;
        case TrayMenuRow::Kind::Separator:
            fillRounded(cr, r, buttonRadius, theme.m3("m3outlineVariant"));
            continue;
        default:
            break;
        }
        fx.rippleButton(cr, key, r, buttonRadius, withAlpha(hover, 0),
                        static_cast<int>(i) == hovered_ ? hover : withAlpha(hover, 0), theme.color("colLayer1Active"),
                        static_cast<int>(i) == pressed_, pressX_, pressY_, theme);
        double x = r.x + kHorizontalPadding;
        if (row.kind == TrayMenuRow::Kind::Back || row.kind == TrayMenuRow::Kind::Pin) {
            const bool back = row.kind == TrayMenuRow::Kind::Back;
            const double size = back ? 20 : 18;
            const std::string symbol = back ? "chevron_left" : "push_pin";
            const std::string label = env_.tr(back ? "Back" : pinned_ ? "Unpin" : "Pin");
            const double sw = symbolWidth(symbol, size);
            const double sh = symbolH(size);
            const double rowH = std::max(sh, smallH);
            drawSymbol(cr, symbol, theme, size, {x, itemY(r.y, rowH, sh), sw, sh}, text);
            x += sw + kSpacing;
            drawTextOnQtBaseline(cr, m, label, labelStyle(theme, label, theme.pixelSize.small),
                                 {x, itemY(r.y, rowH, smallH), r.right() - kHorizontalPadding - x, smallH}, text);
            continue;
        }
        const DbusMenuEntry& e = *row.entry;
        const double chevronH = e.hasChildren() ? symbolH(20) : 0;
        const double rowH = std::max({kColumn * ((page.checkColumn || page.iconColumn) ? 1.0 : 0.0), smallieH, chevronH});
        if (page.checkColumn) {
            const Rect box{x, itemY(r.y, rowH, kColumn), kColumn, kColumn};
            if (e.toggle == MenuToggle::RadioButton) {
                // StyledRadioButton (disabled): a 2 px ring, a 10 px dot when checked.
                const Color ring = e.checked() ? theme.color("colPrimary") : theme.m3("m3onSurfaceVariant");
                cairo_new_path(cr);
                cairo_arc(cr, box.cx(), box.cy(), kColumn / 2 - 1, 0, 2 * kPi);
                cairo_set_line_width(cr, 2);
                setColor(cr, ring);
                cairo_stroke(cr);
                if (e.checked()) fillRounded(cr, {box.cx() - 5, box.cy() - 5, 10, 10}, 5, theme.color("colPrimary"));
            } else if (e.toggle == MenuToggle::CheckBox && e.toggleState != 0) {
                drawSymbol(cr, e.partial() ? "check_indeterminate_small" : "check", theme, 20, box, text);
            }
            x += kColumn + kSpacing;
        }
        if (page.iconColumn) {
            const Rect box{x, itemY(r.y, rowH, kColumn), kColumn, kColumn};
            if (env_.icon) {
                if (cairo_surface_t* image = env_.icon(e, static_cast<int>(kColumn))) {
                    const double iw = cairo_image_surface_get_width(image);
                    const double ih = cairo_image_surface_get_height(image);
                    if (iw > 0 && ih > 0) {
                        const double fit = std::min(box.w / iw, box.h / ih);
                        cairo_save(cr);
                        cairo_translate(cr, box.x + (box.w - iw * fit) / 2, box.y + (box.h - ih * fit) / 2);
                        cairo_scale(cr, fit, fit);
                        cairo_set_source_surface(cr, image, 0, 0);
                        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
                        cairo_paint(cr);
                        cairo_restore(cr);
                    }
                }
            }
            x += kColumn + kSpacing;
        }
        const double chevronW = e.hasChildren() ? symbolWidth("chevron_right", 20) : 0;
        const double labelRight = r.right() - kHorizontalPadding - kSpacing - chevronW;
        drawTextOnQtBaseline(cr, m, e.text, labelStyle(theme, e.text, theme.pixelSize.smallie),
                             {x, itemY(r.y, rowH, smallieH), labelRight - x, smallieH}, text);
        if (e.hasChildren()) {
            drawSymbol(cr, "chevron_right", theme, 20,
                       {r.right() - kHorizontalPadding - chevronW, itemY(r.y, rowH, chevronH), chevronW, chevronH}, text);
        }
    }
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, pageOpacity);
    cairo_restore(cr);
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, opacity);
}

}  // namespace codenamemeep
