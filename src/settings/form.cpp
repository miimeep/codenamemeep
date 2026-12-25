#include "settings/form.h"

#include <cairo.h>
#include <pango/pangocairo.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cmath>

#include "overlay/util.h"       // cell, textHeight, drawToolTip
#include "sidebar/converter.h"  // qtCenterOffset, qtSymbolWidth
#include "sidebar/convwidgets.h"  // drawXsSlider

namespace codenamemeep {

namespace {

constexpr double kSectionSpacing = 30;  // ContentPage's ColumnLayout
constexpr double kHeaderSpacing = 6;    // ContentSection
constexpr double kSectionContentSpacing = 4;
constexpr double kSubsectionTop = 4;  // ContentSubsection: Layout.topMargin
constexpr double kSubsectionSpacing = 2;
constexpr double kSwitchRowHeight = 40;  // the switch's 24 + 2 * 8
constexpr double kButtonPadding = 8;     // Basic Button horizontalPadding (6 + 2)
constexpr double kSwitchWidth = 39;      // StyledSwitch: 52 x 32 at 0.75
constexpr double kSwitchHeight = 24;
constexpr double kSpinHeight = 35;  // StyledSpinBox.baseHeight
constexpr double kSpinMinText = 40;
constexpr double kSpinMargin = 8;  // ConfigSpinBox Layout.left/rightMargin
constexpr double kRowSpacing = 4;  // ConfigRow
constexpr double kChipPadX = 12;   // SelectionGroupButton
constexpr double kChipPadY = 8;
constexpr double kFlowSpacing = 2;      // ConfigSelectionArray
constexpr double kTextAreaHeight = 56;  // MaterialTextArea background implicitHeight
constexpr double kTextAreaPadX = 16;    // Material.textFieldHorizontalPadding
constexpr double kTextAreaPadY = 8;     // Material.textFieldVerticalPadding
constexpr double kFloatScale = 0.8;     // FloatingPlaceholderText, as measured
constexpr double kPlaceholderHeight = 18;  // placeholder.largestHeight, as measured
constexpr double kHintButtonHeight = 35;  // RippleButtonWithIcon
constexpr double kHintButtonPad = 10;
constexpr double kLayoutSpacing = 5;  // RowLayout's default spacing
constexpr int kRepeatDelayMs = 300;   // QQuickSpinBox autoRepeat
constexpr int kRepeatIntervalMs = 100;

bool isContainer(FormItem::Kind k) {
    return k == FormItem::Kind::Section || k == FormItem::Kind::Subsection || k == FormItem::Kind::Row ||
           k == FormItem::Kind::PlainRow;
}

// The RippleButton's own font has no variable axes, so Qt applies optical
// sizing (opsz = the pixel size): wider and heavier than StyledText.
TextStyle buttonTextStyle(const Theme& theme, const std::string& text) {
    TextStyle style = styledText(theme, text, theme.pixelSize.small);
    style.variations = "opsz=" + std::to_string(static_cast<int>(style.pixelSize));
    return style;
}

}  // namespace

// JavaScript's ==, for the values options hold: false == 0, "1" == 1.
bool looseEquals(const json& a, const json& b) {
    const auto number = [](const json& v, double& out) {
        if (v.is_number()) out = v.get<double>();
        else if (v.is_boolean()) out = v.get<bool>() ? 1 : 0;
        else if (v.is_string()) {
            const std::string& s = v.get_ref<const std::string&>();
            char* end = nullptr;
            out = std::strtod(s.c_str(), &end);
            if (s.empty() || end != s.c_str() + s.size()) return false;
        } else {
            return false;
        }
        return true;
    };
    if (a.is_string() && b.is_string()) return a == b;
    if (a.is_null() || b.is_null()) return a.is_null() && b.is_null();
    double x = 0;
    double y = 0;
    return number(a, x) && number(b, y) && x == y;
}

namespace {

std::string numberText(double v) {
    const double r = std::round(v);
    if (std::abs(v - r) < 1e-9) return std::to_string(static_cast<long long>(r));
    char buf[64];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// QtQuick Text with WordWrap: line i's baseline at i * the (ceiled) line
// height, so n lines are n * lineHeight tall (Pango's own spacing differs
// by a pixel over a few lines).
double qtWrappedHeight(const TextMeasurer& m, const std::string& text, const TextStyle& style, double width) {
    const double one = m.measureWrapped("Abc", style, 1e6, false, true).height;
    const double all = m.measureWrapped(text, style, width, false, true).height;
    const double lines = one > 0 ? std::max(1.0, std::round(all / one)) : 1;
    return lines * m.lineHeight(style);
}

void drawWrappedOnQtBaselines(cairo_t* cr, const TextMeasurer& m, const std::string& text, const TextStyle& style,
                              const Rect& box, const Color& color) {
    PangoLayout* layout = makeWrappedLayout(cr, text, style, box.w);
    pango_layout_set_wrap(layout, PANGO_WRAP_WORD);
    setColor(cr, color);
    const double ascent = m.ascent(style);
    const double step = m.lineHeight(style);
    PangoLayoutIter* iter = pango_layout_get_iter(layout);
    int i = 0;
    do {
        PangoLayoutLine* line = pango_layout_iter_get_line_readonly(iter);
        PangoRectangle logical;
        pango_layout_iter_get_line_extents(iter, nullptr, &logical);
        cairo_move_to(cr, box.x + logical.x / static_cast<double>(PANGO_SCALE), std::round(box.y + ascent + i * step));
        pango_cairo_show_layout_line(cr, line);
        ++i;
    } while (pango_layout_iter_next_line(iter));
    pango_layout_iter_free(iter);
    g_object_unref(layout);
}

}  // namespace

// ------------------------------------------------------------------ builders

void drawSettingsSwitch(cairo_t* cr, Effects& fx, FxKey key, const Rect& r, bool checked, bool down, const Theme& theme) {
    const double scale = r.h / 32;
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    const Color track = fx.color(key, theme.color(checked ? "colPrimary" : "colSurfaceContainerHighest"), fast);
    const Color border = fx.color(key + 1, checked ? theme.color("colPrimary") : theme.m3("m3outline"), fast);
    fillRounded(cr, r, r.h / 2, track);
    strokeInside(cr, r, r.h / 2, 2 * scale, border);
    const double size = fx.value(key + 2, (down ? 28 : checked ? 24 : 16) * scale, theme.animation.elementMoveSmall);
    const double margin = fx.value(key + 3, (checked ? (down ? 22 : 24) : (down ? 2 : 8)) * scale, theme.animation.elementMoveSmall);
    fillRounded(cr, {r.x + margin, r.y + (r.h - size) / 2, size, size}, size / 2,
                fx.color(key + 4, checked ? theme.m3("m3onPrimary") : theme.m3("m3outline"), fast));
}

FormItem formSection(std::string icon, std::string title, std::vector<FormItem> children) {
    FormItem item;
    item.kind = FormItem::Kind::Section;
    item.icon = std::move(icon);
    item.text = std::move(title);
    item.children = std::move(children);
    return item;
}

FormItem formSubsection(std::string title, std::vector<FormItem> children, std::string tooltip) {
    FormItem item;
    item.kind = FormItem::Kind::Subsection;
    item.text = std::move(title);
    item.tooltip = std::move(tooltip);
    item.children = std::move(children);
    return item;
}

FormItem formSwitch(std::string icon, std::string text, std::string key, std::string tooltip) {
    FormItem item;
    item.kind = FormItem::Kind::Switch;
    item.icon = std::move(icon);
    item.text = std::move(text);
    item.key = std::move(key);
    item.tooltip = std::move(tooltip);
    return item;
}

FormItem formSpin(std::string icon, std::string text, std::string key, double from, double to, double step,
                  double factor) {
    FormItem item;
    item.kind = FormItem::Kind::Spin;
    item.icon = std::move(icon);
    item.text = std::move(text);
    item.key = std::move(key);
    item.from = from;
    item.to = to;
    item.step = step;
    item.factor = factor;
    return item;
}

FormItem formSelection(std::string key, std::vector<FormOption> options) {
    FormItem item;
    item.kind = FormItem::Kind::Selection;
    item.key = std::move(key);
    item.options = std::move(options);
    return item;
}

FormItem formTextArea(std::string placeholder, std::string key, bool wrap) {
    FormItem item;
    item.kind = FormItem::Kind::TextArea;
    item.placeholder = std::move(placeholder);
    item.key = std::move(key);
    item.wrap = wrap;
    return item;
}

FormItem formRow(bool uniform, std::vector<FormItem> children) {
    FormItem item;
    item.kind = FormItem::Kind::Row;
    item.uniform = uniform;
    item.children = std::move(children);
    return item;
}

FormItem formPlainRow(std::vector<FormItem> children) {
    FormItem item;
    item.kind = FormItem::Kind::PlainRow;
    item.children = std::move(children);
    return item;
}

FormItem formHint(std::string text) {
    FormItem item;
    item.kind = FormItem::Kind::Hint;
    item.text = std::move(text);
    return item;
}

FormItem formNotice(std::string icon, std::string text) {
    FormItem item;
    item.kind = FormItem::Kind::Notice;
    item.icon = std::move(icon);
    item.text = std::move(text);
    return item;
}

FormItem formLabel(std::string text) {
    FormItem item;
    item.kind = FormItem::Kind::Label;
    item.text = std::move(text);
    return item;
}

FormItem formColumn(std::vector<FormItem> children) {
    FormItem item;
    item.kind = FormItem::Kind::Column;
    item.children = std::move(children);
    return item;
}

FormItem formSpacer() {
    FormItem item;
    item.kind = FormItem::Kind::Spacer;
    return item;
}

FormItem formComboBox(std::string icon, std::string key, std::vector<FormOption> options) {
    FormItem item;
    item.kind = FormItem::Kind::ComboBox;
    item.buttonIcon = std::move(icon);
    item.key = std::move(key);
    item.options = std::move(options);
    return item;
}

FormItem formSlider(std::string icon, std::string text, std::string key, double from, double to,
                    std::vector<double> stops) {
    FormItem item;
    item.kind = FormItem::Kind::Slider;
    item.icon = std::move(icon);
    item.text = std::move(text);
    item.key = std::move(key);
    item.from = from;
    item.to = to;
    item.stops = std::move(stops);
    return item;
}

FormItem formButton(std::string icon, std::string text, std::function<void()> action, std::string tooltip) {
    FormItem item;
    item.kind = FormItem::Kind::Button;
    item.buttonIcon = std::move(icon);
    item.buttonText = std::move(text);
    item.action = std::move(action);
    item.tooltip = std::move(tooltip);
    item.fillWidth = false;
    return item;
}

FormItem formCustom(std::shared_ptr<FormCustom> custom) {
    FormItem item;
    item.kind = FormItem::Kind::Custom;
    item.custom = std::move(custom);
    return item;
}

FormItem when(FormItem item, FormPredicate enabled) {
    item.enabled = std::move(enabled);
    return item;
}

FormItem showIf(FormItem item, FormPredicate visible) {
    item.visible = std::move(visible);
    return item;
}

FormItem notFilling(FormItem item) {
    item.fillWidth = false;
    return item;
}

// ------------------------------------------------------------------ page

FormPage::FormPage(const SettingsEnv& env, SettingsHost& host, std::vector<FormItem> items)
    : SettingsPage(env, host), items_(std::move(items)) {
    collectEditors(items_);
    syncEditors();
}

void FormPage::collectEditors(std::vector<FormItem>& items) {
    for (FormItem& item : items) {
        if (item.kind == FormItem::Kind::TextArea || item.kind == FormItem::Kind::Spin) {
            auto editor = std::make_unique<Editor>();
            editor->item = &item;
            editor->edit.requestPaste = [this] {
                if (host_.requestPaste) host_.requestPaste();
            };
            item.focusIndex = static_cast<int>(editors_.size());
            editors_.push_back(std::move(editor));
        }
        collectEditors(item.children);
    }
}

// The editors show the option's value whenever they are not being typed into.
void FormPage::syncEditors() {
    for (size_t i = 0; i < editors_.size(); ++i) {
        if (static_cast<int>(i) == focused_) continue;
        Editor& e = *editors_[i];
        std::string text;
        if (e.item->kind == FormItem::Kind::Spin) {
            text = numberText(spinValue(*e.item));
        } else {
            const json v = value(*e.item);
            text = v.is_string() ? v.get<std::string>() : std::string();
        }
        if (text != e.edit.text()) e.edit.setText(text);
    }
}

// A MaterialSymbol (or a nerd font glyph it falls back to) at the left of
// its box, on Qt's baseline: the box is the symbol's own implicit size.
void FormPage::drawIcon(cairo_t* cr, const std::string& name, double size, double fill, const Rect& box,
                        const Color& color) const {
    drawTextOnQtBaseline(cr, env_.measurer, name, materialSymbol(env_.theme, size, fill), box, color);
}

TextStyle FormPage::labelStyle(const std::string& text) const {
    return styledText(env_.theme, text, env_.theme.pixelSize.small);
}

double FormPage::spinValue(const FormItem& item) const {
    // SpinBox.value is an int clamped to from..to.
    const json raw = value(item);
    const double v = std::round((raw.is_number() ? raw.get<double>() : item.from) * item.factor);
    return std::clamp(v, item.from, item.to);
}

void FormPage::write(const std::string& key, const json& value) {
    if (host_.setValue) host_.setValue(key, value);
}

json FormPage::value(const FormItem& item) const {
    if (item.current) return item.current(env_.config);
    const json* v = env_.config.find(item.key);
    return v ? *v : json();
}

void FormPage::store(const FormItem& item, const json& v) {
    if (item.select) {
        item.select(v, [this](const std::string& k, const json& x) { write(k, x); });
    } else {
        write(item.key, v);
    }
}

void FormPage::setItems(std::vector<FormItem> items) {
    combo_ = nullptr;
    comboClosing_ = false;
    hovered_ = {};
    pressed_ = {};
    focused_ = -1;
    done_.clear();
    repeatAt_.reset();
    editors_.clear();
    items_ = std::move(items);
    collectEditors(items_);
    syncEditors();
}

const std::vector<FormItem>& FormPage::items() {
    maxContentY();
    return items_;
}

double FormPage::implicitWidth(const FormItem& item) const {
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    switch (item.kind) {
        case FormItem::Kind::Switch: {
            double w = 2 * kButtonPadding + cell(m.naturalWidth(item.text, buttonTextStyle(theme, item.text))) + 10 +
                       kSwitchWidth;
            if (!item.icon.empty()) w += cell(qtSymbolWidth(m, item.icon, materialSymbol(theme, theme.pixelSize.larger, 0))) + 10;
            return w;
        }
        case FormItem::Kind::Spin: {
            const std::string value = numberText(spinValue(item));
            const double box = std::max(kSpinMinText, cell(m.naturalWidth(value, styledText(theme, value, theme.pixelSize.small)))) +
                               2 * kSpinHeight;
            double w = cell(m.naturalWidth(item.text, labelStyle(item.text))) + 10 + box;
            // A tooltip's MouseArea (anchors.fill) is still a cell of the RowLayout:
            // another 10 px of spacing after the box.
            if (!item.tooltip.empty()) w += 10;
            if (!item.icon.empty()) w += cell(qtSymbolWidth(m, item.icon, materialSymbol(theme, theme.pixelSize.larger, 0))) + 10;
            return w;
        }
        case FormItem::Kind::Row:
        case FormItem::Kind::PlainRow: {
            double w = 0;
            int n = 0;
            for (const FormItem& child : item.children) {
                if (child.visible && !child.visible(env_.config)) continue;
                double cw = implicitWidth(child);
                if (item.kind == FormItem::Kind::Row && child.kind == FormItem::Kind::Spin) cw += 2 * kSpinMargin;
                w += cw;
                ++n;
            }
            if (item.kind == FormItem::Kind::Row && n > 1) w += kRowSpacing * (n - 1);
            return w;
        }
        case FormItem::Kind::Selection: {
            // A Flow with no width of its own lays its buttons out in one line.
            const TextStyle symbol = materialSymbol(theme, theme.pixelSize.larger, 0);
            double w = 0;
            for (const FormOption& opt : item.options) {
                double cw = opt.label.empty() ? 0 : cell(m.naturalWidth(opt.label, labelStyle(opt.label)));
                if (!opt.icon.empty()) cw += cell(qtSymbolWidth(m, opt.icon, symbol)) + (opt.label.empty() ? 0 : 4);
                w += cw + 2 * kChipPadX;
            }
            if (item.options.size() > 1) w += kFlowSpacing * (item.options.size() - 1);
            return w;
        }
        case FormItem::Kind::Subsection:
        case FormItem::Kind::Column: {
            double w = 0;
            if (item.kind == FormItem::Kind::Subsection) {
                if (!item.text.empty()) w = 2 + cell(m.naturalWidth(item.text, labelStyle(item.text)));
                if (!item.tooltip.empty()) {
                    w += (item.text.empty() ? 0 : kLayoutSpacing) +
                         cell(qtSymbolWidth(m, "info", materialSymbol(theme, theme.pixelSize.large, 0)));
                }
            }
            for (const FormItem& child : item.children) {
                if (child.visible && !child.visible(env_.config)) continue;
                double cw = implicitWidth(child);
                if (child.kind == FormItem::Kind::Spin || child.kind == FormItem::Kind::Slider) cw += 2 * kSpinMargin;
                w = std::max(w, cw);
            }
            return w;
        }
        case FormItem::Kind::Label:
            return 2 + cell(m.naturalWidth(item.text, labelStyle(item.text)));
        case FormItem::Kind::Button: {
            const TextStyle symbol = materialSymbol(theme, theme.pixelSize.larger, 1);
            const std::string& icon = item.buttonIcon;
            const std::string& text = item.buttonText;
            double w = 2 * kHintButtonPad + cell(qtSymbolWidth(m, icon, symbol));
            if (!text.empty()) w += kLayoutSpacing + cell(m.naturalWidth(text, labelStyle(text)));
            return w;
        }
        default:
            return 0;
    }
}

double FormPage::layoutChildren(std::vector<FormItem>& items, double x, double y, double width, double spacing,
                                bool active) {
    double top = y;
    bool any = false;
    for (FormItem& item : items) {
        item.shown = !item.visible || item.visible(env_.config);
        if (!item.shown) continue;
        if (any) top += spacing;
        if (item.kind == FormItem::Kind::Spin || item.kind == FormItem::Kind::Slider) {
            top += layoutItem(item, x + kSpinMargin, top, width - 2 * kSpinMargin, active);  // Layout margins
        } else {
            top += layoutItem(item, x, top, width, active);
        }
        any = true;
    }
    return top - y;
}

void FormPage::layoutRow(FormItem& row, double x, double y, double width, bool active, double& height) {
    std::vector<FormItem*> kids;
    for (FormItem& child : row.children) {
        child.shown = !child.visible || child.visible(env_.config);
        if (child.shown) kids.push_back(&child);
    }
    height = 0;
    if (kids.empty()) return;
    std::vector<double> widths;
    if (row.kind == FormItem::Kind::PlainRow) {
        for (FormItem* k : kids) widths.push_back(implicitWidth(*k));
    } else if (row.uniform) {
        // uniformCellSizes: every cell as wide as the others.
        const double w = (width - kRowSpacing * (kids.size() - 1)) / kids.size();
        widths.assign(kids.size(), w);
    } else {
        // Fill items grow from their implicit widths by equal shares.
        double total = kRowSpacing * (kids.size() - 1);
        int fill = 0;
        for (FormItem* k : kids) {
            double w = k->kind == FormItem::Kind::TextArea || k->kind == FormItem::Kind::ComboBox ? 0 : implicitWidth(*k);
            if (k->kind == FormItem::Kind::Spin || k->kind == FormItem::Kind::Slider) w += 2 * kSpinMargin;
            widths.push_back(w);
            total += w;
            if (k->fillWidth) ++fill;
        }
        // Qt's grid engine grows them in proportion to their preferred
        // (implicit) widths; equally when those are all zero.
        const double extra = width - total;
        double preferred = 0;
        for (size_t i = 0; i < kids.size(); ++i) {
            if (kids[i]->fillWidth) preferred += widths[i];
        }
        for (size_t i = 0; i < kids.size(); ++i) {
            if (!kids[i]->fillWidth || fill == 0) continue;
            widths[i] += preferred > 0 ? extra * widths[i] / preferred : extra / fill;
        }
    }
    double cx = x;
    std::vector<double> heights(kids.size());
    for (size_t i = 0; i < kids.size(); ++i) {
        double w = widths[i];
        double ix = cx;
        // Layout margins (ConfigSpinBox) only count inside a RowLayout.
        if (row.kind == FormItem::Kind::Row &&
            (kids[i]->kind == FormItem::Kind::Spin || kids[i]->kind == FormItem::Kind::Slider)) {
            ix += kSpinMargin;
            w -= 2 * kSpinMargin;
        }
        const double h = layoutItem(*kids[i], ix, y, w, active);
        heights[i] = h;  // with its top margin (a subsection's), as the layout cell
        kids[i]->rect.x = ix;
        height = std::max(height, h);
        cx += widths[i] + (row.kind == FormItem::Kind::Row ? kRowSpacing : 0);
    }
    // RowLayout centres its children vertically (AlignVCenter by default).
    for (size_t i = 0; i < kids.size(); ++i) {
        FormItem* k = kids[i];
        const double dy = qtCenterOffset(height, heights[i]);
        if (dy == 0) continue;
        const double ix = k->rect.x;
        layoutItem(*k, ix, y + dy, k->rect.w, active);
    }
}

// Returns the item's height.
double FormPage::layoutItem(FormItem& item, double x, double y, double width, bool parentActive) {
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    item.active = parentActive && (!item.enabled || item.enabled(env_.config));
    item.rect = {x, y, width, 0};
    switch (item.kind) {
        case FormItem::Kind::Section: {
            // Header RowLayout: OptionalMaterialSymbol (hugeass) and the larger title.
            const TextStyle titleStyle = styledText(theme, item.text, theme.pixelSize.larger);
            const double headerH = textHeight(m, titleStyle);
            const TextStyle symbol = materialSymbol(theme, theme.pixelSize.hugeass, 0);
            const double symbolW = qtSymbolWidth(m, item.icon, symbol);
            const double symbolH = textHeight(m, symbol);
            item.icon1 = {x, y + qtCenterOffset(headerH, symbolH), symbolW, symbolH};
            item.label = {x + cell(symbolW) + kHeaderSpacing, y, m.naturalWidth(item.text, titleStyle), headerH};
            const double content =
                layoutChildren(item.children, x, y + headerH + kHeaderSpacing, width, kSectionContentSpacing, item.active);
            item.rect.h = headerH + kHeaderSpacing + content;
            break;
        }
        case FormItem::Kind::Subsection: {
            double top = y + kSubsectionTop;
            const TextStyle style = labelStyle(item.text);
            const double labelH = item.text.empty() ? 0 : textHeight(m, style);
            const TextStyle info = materialSymbol(theme, theme.pixelSize.large, 0);
            const double infoH = item.tooltip.empty() ? 0 : textHeight(m, info);
            const double rowH = std::max(labelH, infoH);
            const double labelW = item.text.empty() ? 0 : cell(m.naturalWidth(item.text, style));
            item.label = {x + 2, top + qtCenterOffset(rowH, labelH), labelW, labelH};
            if (!item.tooltip.empty()) {
                const double iw = qtSymbolWidth(m, "info", info);
                const double ix = item.text.empty() ? x : x + 2 + labelW + kLayoutSpacing;
                item.icon1 = {ix, top + qtCenterOffset(rowH, infoH), iw, infoH};
            } else {
                item.icon1 = {};
            }
            top += rowH + kSubsectionSpacing;
            top += layoutChildren(item.children, x, top, width, kSubsectionSpacing, item.active);
            item.rect = {x, y + kSubsectionTop, width, top - y - kSubsectionTop};
            return top - y;
        }
        case FormItem::Kind::Switch: {
            item.rect.h = kSwitchRowHeight;
            double cx = x + kButtonPadding;
            if (!item.icon.empty()) {
                const TextStyle symbol = materialSymbol(theme, theme.pixelSize.larger, 0);
                const double sw = qtSymbolWidth(m, item.icon, symbol);
                const double sh = textHeight(m, symbol);
                item.icon1 = {cx, y + qtCenterOffset(kSwitchRowHeight, sh), sw, sh};
                cx += cell(sw) + 10;
            } else {
                item.icon1 = {};
            }
            // The contentItem RowLayout: 6 px button padding above and below, its
            // children centred in the 28 px left.
            const double textH = textHeight(m, buttonTextStyle(theme, "Abc"));
            item.control = {x + width - kButtonPadding - kSwitchWidth, y + qtCenterOffset(kSwitchRowHeight, kSwitchHeight),
                            kSwitchWidth, kSwitchHeight};
            item.label = {cx, y + 6 + qtCenterOffset(kSwitchRowHeight - 12, textH), item.control.x - 10 - cx, textH};
            break;
        }
        case FormItem::Kind::Spin: {
            item.rect.h = kSpinHeight;
            double cx = x;
            const TextStyle style = labelStyle(item.text);
            const double textH = textHeight(m, style);
            if (!item.icon.empty()) {
                const TextStyle symbol = materialSymbol(theme, theme.pixelSize.larger, 0);
                const double sw = qtSymbolWidth(m, item.icon, symbol);
                const double sh = textHeight(m, symbol);
                item.icon1 = {cx, y + qtCenterOffset(kSpinHeight, sh), sw, sh};
                cx += cell(sw) + 10;
            } else {
                item.icon1 = {};
            }
            const std::string value = numberText(spinValue(item));
            const double textW = std::max(kSpinMinText, cell(m.naturalWidth(value, styledText(theme, value, theme.pixelSize.small))));
            const double boxW = textW + 2 * kSpinHeight;
            const double trailing = item.tooltip.empty() ? 0 : 10;  // the MouseArea's cell (see implicitWidth)
            item.control = {x + width - trailing - boxW, y, boxW, kSpinHeight};
            item.label = {cx, y + qtCenterOffset(kSpinHeight, textH), item.control.x - 10 - cx, textH};
            break;
        }
        case FormItem::Kind::Selection: {
            // Flow: buttons left to right, wrapping; each line's ends are rounded.
            const TextStyle symbol = materialSymbol(theme, theme.pixelSize.larger, 0);
            // The content height is TextMetrics("Abc") in the default font (10 pt).
            const double contentH = m.lineHeight(styledText(theme, "Abc", 40.0 / 3));
            const double h = contentH + 2 * kChipPadY;
            item.cells.clear();
            item.ends.clear();
            double cx = x;
            double cy = y;
            for (const FormOption& opt : item.options) {
                double w = cell(m.naturalWidth(opt.label, labelStyle(opt.label)));
                if (opt.label.empty()) w = 0;
                if (!opt.icon.empty()) w += cell(qtSymbolWidth(m, opt.icon, symbol)) + (opt.label.empty() ? 0 : 4);
                w += 2 * kChipPadX;
                if (cx > x && cx + w > x + width) {
                    cx = x;
                    cy += h + kFlowSpacing;
                }
                item.cells.push_back({cx, cy, w, h});
                cx += w + kFlowSpacing;
            }
            for (size_t i = 0; i < item.cells.size(); ++i) {
                const bool left = i == 0 || item.cells[i - 1].y != item.cells[i].y;
                const bool right = i + 1 == item.cells.size() || item.cells[i + 1].y != item.cells[i].y;
                item.ends.emplace_back(left, right);
            }
            item.rect.h = item.cells.empty() ? 0 : item.cells.back().bottom() - y;
            break;
        }
        case FormItem::Kind::TextArea: {
            const TextStyle style = labelStyle("Abc");
            const double lineH = textHeight(m, style);
            const Editor& e = *editors_[static_cast<size_t>(item.focusIndex)];
            const bool floating = !item.placeholder.empty() && (focused_ == item.focusIndex || !e.edit.text().empty());
            // topPadding: verticalPadding + placeholder.largestHeight while the
            // placeholder floats; otherwise the line sits in the middle.
            const double top = floating ? kTextAreaPadY + kPlaceholderHeight : (kTextAreaHeight - lineH) / 2;
            double contentH = lineH;
            if (item.wrap && !e.edit.text().empty()) {
                contentH = m.measureWrapped(e.edit.text(), style, width - 2 * kTextAreaPadX).height;
                contentH = std::max(lineH, std::round(contentH / lineH) * lineH);
            }
            item.rect.h = std::max(kTextAreaHeight, top + contentH + kTextAreaPadY);
            item.control = item.rect;
            item.control.h = item.rect.h;
            item.label = {x + kTextAreaPadX, y + top, width - 2 * kTextAreaPadX, contentH};
            break;
        }
        case FormItem::Kind::Row:
        case FormItem::Kind::PlainRow: {
            double h = 0;
            // A ConfigRow with Layout.fillWidth: false keeps its implicit width.
            const double w = item.kind == FormItem::Kind::Row && !item.fillWidth ? std::min(width, implicitWidth(item)) : width;
            layoutRow(item, x, y, w, item.active, h);
            item.rect.w = w;
            item.rect.h = h;
            break;
        }
        case FormItem::Kind::Hint: {
            const TextStyle style = styledText(theme, item.text, theme.pixelSize.smallie);
            const double textH = textHeight(m, style);
            double h = textH;
            if (!item.buttonText.empty()) {
                const TextStyle symbol = materialSymbol(theme, theme.pixelSize.larger, 1);
                const double sw = qtSymbolWidth(m, item.buttonIcon, symbol);
                const double tw = cell(m.naturalWidth(item.buttonText, labelStyle(item.buttonText)));
                const double bw = 2 * kHintButtonPad + cell(sw) + kLayoutSpacing + tw;
                h = std::max(h, kHintButtonHeight);
                item.control = {x + width - bw, y + qtCenterOffset(h, kHintButtonHeight), bw, kHintButtonHeight};
            } else {
                item.control = {};
            }
            item.label = {x + 10, y + qtCenterOffset(h, textH), m.naturalWidth(item.text, style), textH};
            item.rect.h = h;
            break;
        }
        case FormItem::Kind::Notice: {
            // NoticeBox: 8 px margins, the symbol (huge) on top-left, the wrapped text.
            const TextStyle symbol = materialSymbol(theme, theme.pixelSize.huge, 0);
            const double sw = qtSymbolWidth(m, item.icon.empty() ? "info" : item.icon, symbol);
            const double sh = textHeight(m, symbol);
            const double textX = x + 8 + cell(sw) + 8;
            const double textW = x + width - 8 - textX;
            const double th = qtWrappedHeight(m, item.text, labelStyle(item.text), textW);
            item.icon1 = {x + 8, y + 8, sw, sh};
            item.label = {textX, y + 8, textW, th};
            double inner = th;
            if (!item.children.empty()) {
                // buttonRow: a RowLayout under the text, 4 px apart.
                FormItem row = formRow(false, {});
                double rowH = 0;
                std::vector<FormItem> kids = std::move(item.children);
                row.children = std::move(kids);
                layoutRow(row, textX, y + 8 + th + 4, textW, item.active, rowH);
                item.children = std::move(row.children);
                inner = th + 4 + rowH;
            }
            item.rect.h = std::max(sh, inner) + 16;
            break;
        }
        case FormItem::Kind::Label: {
            const TextStyle style = labelStyle(item.text);
            item.label = {x + 2, y, m.naturalWidth(item.text, style), textHeight(m, style)};
            item.rect.h = item.label.h;
            break;
        }
        case FormItem::Kind::Column:
            item.rect.h = layoutChildren(item.children, x, y, width, kLayoutSpacing, item.active);
            break;
        case FormItem::Kind::Spacer:
            break;
        case FormItem::Kind::ComboBox: {
            // StyledComboBox: 40 px, the icon and text 16 px in, the arrow 16 px from the right.
            item.rect.h = 40;
            const TextStyle symbol = materialSymbol(theme, theme.pixelSize.larger, 0);
            const double sh = textHeight(m, symbol);
            double cx = x + 16;
            if (!item.buttonIcon.empty()) {
                const double sw = qtSymbolWidth(m, item.buttonIcon, symbol);
                item.icon1 = {cx, y + qtCenterOffset(40, sh), sw, sh};
                cx += cell(sw) + 8;
            }
            const double th = textHeight(m, labelStyle("Abc"));
            const double aw = qtSymbolWidth(m, "keyboard_arrow_down", symbol);
            item.control = {x + width - aw - 16, y + std::round(20 - sh / 2), aw, sh};
            item.label = {cx, y + qtCenterOffset(40, th), x + width - 16 - cx, th};
            break;
        }
        case FormItem::Kind::Slider: {
            // ConfigSlider: icon, a 120 px label, then the XS slider filling the row.
            const TextStyle style = labelStyle(item.text);
            const double th = textHeight(m, style);
            const double h = std::max(kXsSliderHeight, th);
            double cx = x;
            if (!item.icon.empty()) {
                const TextStyle symbol = materialSymbol(theme, theme.pixelSize.larger, 0);
                const double sw = qtSymbolWidth(m, item.icon, symbol);
                const double sh = textHeight(m, symbol);
                item.icon1 = {cx, y + qtCenterOffset(h, sh), sw, sh};
                cx += cell(sw) + 10;
            }
            item.label = {cx, y + qtCenterOffset(h, th), 120, th};
            cx += 120 + 10;
            item.control = {cx, y + qtCenterOffset(h, kXsSliderHeight), x + width - cx, kXsSliderHeight};
            item.rect.h = h;
            break;
        }
        case FormItem::Kind::Button: {
            item.rect.h = kHintButtonHeight;
            item.control = item.rect;
            const bool fill = item.fillWidth;
            if (!fill) item.control.w = item.rect.w = implicitWidth(item);
            break;
        }
        case FormItem::Kind::Custom: {
            const FormContext ctx = context(item);
            item.rect.h = item.custom->layout(item, x, y, width, ctx);
            break;
        }
    }
    return item.rect.h;
}

double FormPage::layoutColumn(double x, double y, double width) {
    // ContentPage: sections 30 apart. A child wider than the column (a Row of
    // fixed-width items) widens the whole layout past it, as in the QML.
    std::function<double(const std::vector<FormItem>&)> widest = [&](const std::vector<FormItem>& items) {
        double w = 0;
        for (const FormItem& item : items) {
            if (item.visible && !item.visible(env_.config)) continue;
            if (item.kind == FormItem::Kind::PlainRow) w = std::max(w, implicitWidth(item));
            else if (isContainer(item.kind)) w = std::max(w, widest(item.children));
        }
        return w;
    };
    const double w = std::max(width, widest(items_));
    return layoutChildren(items_, x, y, w, kSectionSpacing, true);
}

// ------------------------------------------------------------------ drawing

void FormPage::drawColumn(cairo_t* cr, int) {
    syncEditors();
    for (const FormItem& item : items_) {
        if (item.shown) drawItem(cr, item);
    }
}

void FormPage::drawItem(cairo_t* cr, const FormItem& item) {
    // Scrolled out of view: nothing to draw, for it or anything inside it. The
    // margin covers what reaches past an item's box (ripples, shadows).
    double clipLeft = 0, clipTop = 0, clipRight = 0, clipBottom = 0;
    cairo_clip_extents(cr, &clipLeft, &clipTop, &clipRight, &clipBottom);
    constexpr double kOverdraw = 48;
    if (item.rect.bottom() + kOverdraw < clipTop || item.rect.y - kOverdraw > clipBottom) return;
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    const Color onSecondary = theme.color("colOnSecondaryContainer");
    const double dim = item.active ? 1 : 0.4;
    const FxKey key = fxKey(2, static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&item) & 0xffffff), 0);
    const bool isHovered = hovered_.item == &item && item.active;
    const bool isPressed = pressed_.item == &item;
    // A disabled control is drawn into a layer and faded as one. A layer is as
    // large as the clip, so none for an enabled one, and clipped to the item.
    const auto beginFade = [&] {
        cairo_save(cr);
        if (dim >= 1) return;
        cairo_rectangle(cr, item.rect.x - kOverdraw, item.rect.y - kOverdraw, item.rect.w + 2 * kOverdraw,
                        item.rect.h + 2 * kOverdraw);
        cairo_clip(cr);
        cairo_push_group(cr);
    };
    const auto endFade = [&] {
        if (dim < 1) {
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, dim);
        }
        cairo_restore(cr);
    };
    switch (item.kind) {
        case FormItem::Kind::Section:
            drawTextOnQtBaseline(cr, m, item.icon, materialSymbol(theme, theme.pixelSize.hugeass, 0), item.icon1, onSecondary);
            drawTextOnQtBaseline(cr, m, item.text, styledText(theme, item.text, theme.pixelSize.larger), item.label,
                                 onSecondary);
            break;
        case FormItem::Kind::Subsection:
        case FormItem::Kind::Label:
            if (!item.text.empty()) {
                drawTextOnQtBaseline(cr, m, item.text, labelStyle(item.text), item.label, theme.color("colSubtext"));
            }
            if (item.kind == FormItem::Kind::Subsection && !item.tooltip.empty()) {
                drawIcon(cr, "info", theme.pixelSize.large, 0, item.icon1, theme.color("colSubtext"));
            }
            break;
        case FormItem::Kind::Switch: {
            const Color hover = theme.color("colLayer1Hover");
            fx_.rippleButton(cr, key, item.rect, theme.rounding.small, withAlpha(hover, 0),
                             isHovered ? hover : withAlpha(hover, 0), theme.color("colLayer1Active"),
                             isPressed && pressed_.part == 0, pressX_, pressY_, theme);
            if (!item.icon.empty()) {
                drawIcon(cr, item.icon, theme.pixelSize.larger, 0, item.icon1, withAlpha(onSecondary, dim));
            }
            drawTextOnQtBaseline(cr, m, item.text, buttonTextStyle(theme, item.text), item.label,
                                 withAlpha(onSecondary, dim));
            const json v = value(item);
            const bool checked = v.is_boolean() ? v.get<bool>() : (v.is_number() && v.get<double>() != 0);
            beginFade();
            drawSettingsSwitch(cr, fx_, key + 1, item.control, checked, isPressed && pressed_.part == 0, theme);
            endFade();  // StyledSwitch: opacity 0.4 when disabled
            break;
        }
        case FormItem::Kind::Spin: {
            if (!item.icon.empty()) {
                drawIcon(cr, item.icon, theme.pixelSize.larger, 0, item.icon1, withAlpha(onSecondary, dim));
            }
            drawTextOnQtBaseline(cr, m, item.text, labelStyle(item.text), item.label, withAlpha(onSecondary, dim));
            beginFade();
            const Rect& b = item.control;
            const double radius = theme.rounding.small;
            const double inner = theme.rounding.unsharpen;
            fillRounded(cr, b, radius, theme.color("colLayer2"));
            const Color layer2 = theme.color("colLayer2");
            const auto indicator = [&](int part, const Rect& r, CornerRadii radii, const char* symbol) {
                const bool down = isPressed && pressed_.part == part;
                const bool hov = isHovered && hovered_.part == part;
                const Color c = fx_.color(key + 2 + part,
                                          down  ? theme.color("colLayer2Active")
                                          : hov ? theme.color("colLayer2Hover")
                                                : withAlpha(layer2, 0),
                                          theme.animation.elementMoveFast);
                fillRounded(cr, r, radii, c);
                drawSymbol(cr, symbol, theme, 20, r, theme.color("colOnLayer2"));
            };
            indicator(0, {b.x, b.y, kSpinHeight, kSpinHeight}, CornerRadii{radius, inner, inner, radius}, "remove");
            indicator(1, {b.right() - kSpinHeight, b.y, kSpinHeight, kSpinHeight}, CornerRadii{inner, radius, radius, inner},
                      "add");
            const Editor& e = *editors_[static_cast<size_t>(item.focusIndex)];
            const std::string& text = e.edit.text();
            TextStyle numbers = styledText(theme, "0", theme.pixelSize.small);
            const double tw = m.naturalWidth(text, numbers);
            const double th = textHeight(m, numbers);
            const Rect tr{b.x + kSpinHeight + std::round((b.w - 2 * kSpinHeight - tw) / 2), b.y + qtCenterOffset(b.h, th),
                          tw + 1, th};
            drawTextOnQtBaseline(cr, m, text, numbers, tr, theme.color("colOnLayer2"));
            if (focused_ == item.focusIndex && e.edit.cursorVisible(Clock::now())) {
                PangoLayout* layout = makeLayout(cr, text, numbers);
                PangoRectangle strong;
                pango_layout_get_cursor_pos(layout, static_cast<int>(e.edit.cursor()), &strong, nullptr);
                g_object_unref(layout);
                cairo_rectangle(cr, std::round(tr.x + strong.x / static_cast<double>(PANGO_SCALE)), tr.y, 1, th);
                setColor(cr, theme.color("colOnLayer2"));
                cairo_fill(cr);
            }
            endFade();  // StyledSpinBox: opacity 0.4 when disabled
            break;
        }
        case FormItem::Kind::Selection: {
            const json current = value(item);
            const TextStyle symbol = materialSymbol(theme, theme.pixelSize.larger, 0);
            for (size_t i = 0; i < item.options.size(); ++i) {
                const FormOption& opt = item.options[i];
                const Rect& r = item.cells[i];
                const bool toggled = looseEquals(current, opt.value);
                const bool hov = isHovered && hovered_.part == static_cast<int>(i);
                const bool down = isPressed && pressed_.part == static_cast<int>(i);
                const FxKey k = key + 8 + i * 4;
                const Color bg = toggled ? (down ? theme.color("colPrimaryActive")
                                           : hov ? theme.color("colPrimaryHover")
                                                 : theme.color("colPrimary"))
                                         : (down ? theme.color("colSecondaryContainerActive")
                                            : hov ? theme.color("colSecondaryContainerHover")
                                                  : theme.color("colSecondaryContainer"));
                const AnimationSpec& fast = theme.animation.elementMoveFast;
                const double full = r.h / 2;
                const double small = theme.rounding.unsharpenmore;
                const double lr = fx_.value(k + 1, toggled || item.ends[i].first ? full : small, fast);
                const double rr = fx_.value(k + 2, toggled || item.ends[i].second ? full : small, fast);
                fillRounded(cr, r, CornerRadii{lr, rr, rr, lr}, fx_.color(k, bg, fast));
                const Color fg = toggled ? theme.color("colOnPrimary") : onSecondary;
                const double contentH = r.h - 2 * kChipPadY;
                double cx = r.x + kChipPadX;
                if (!opt.icon.empty()) {
                    const double sw = qtSymbolWidth(m, opt.icon, symbol);
                    const double sh = textHeight(m, symbol);
                    drawIcon(cr, opt.icon, theme.pixelSize.larger, 0, {cx, r.y + kChipPadY + qtCenterOffset(contentH, sh), sw, sh},
                             fg);
                    cx += cell(sw) + (opt.label.empty() ? 0 : 4);
                }
                if (!opt.label.empty()) {
                    const TextStyle style = labelStyle(opt.label);
                    const double tw = cell(m.naturalWidth(opt.label, style));
                    const double th = textHeight(m, style);
                    drawTextOnQtBaseline(cr, m, opt.label, style, {cx, r.y + kChipPadY + qtCenterOffset(contentH, th), tw, th},
                                         fg);
                }
            }
            break;
        }
        case FormItem::Kind::TextArea: {
            const Editor& e = *editors_[static_cast<size_t>(item.focusIndex)];
            const bool focused = focused_ == item.focusIndex;
            cairo_save(cr);
            const Rect& b = item.control;
            fillRounded(cr, b, CornerRadii{4, 4, 0, 0}, theme.m3("m3surface"));
            const Color line = fx_.color(key, focused     ? theme.m3("m3primary")
                                              : isHovered ? theme.m3("m3outline")
                                                          : theme.m3("m3outlineVariant"),
                                         theme.animation.elementMoveFast);
            cairo_rectangle(cr, b.x, b.bottom() - 1, b.w, 1);
            setColor(cr, line);
            cairo_fill(cr);
            const TextStyle style = labelStyle("Abc");
            const double lineH = textHeight(m, style);
            const bool floating = focused || !e.edit.text().empty();
            if (!item.placeholder.empty()) {
                // FloatingPlaceholderText: hint colour, the accent while focused.
                const Color pc = focused ? theme.m3("m3primary") : theme.m3("m3outline");
                if (floating) {
                    TextStyle small = style;
                    small.pixelSize = style.pixelSize * kFloatScale;
                    const double sh = textHeight(m, small);
                    drawTextOnQtBaseline(cr, m, item.placeholder, small,
                                         {b.x + kTextAreaPadX, b.y + kTextAreaPadY, b.w - 2 * kTextAreaPadX, sh}, pc);
                } else {
                    drawTextOnQtBaseline(cr, m, item.placeholder, labelStyle(item.placeholder),
                                         {b.x + kTextAreaPadX, b.y + (kTextAreaHeight - lineH) / 2, b.w - 2 * kTextAreaPadX, lineH},
                                         pc);
                }
            }
            const Color fg = item.active ? theme.m3("m3onSurface") : withAlpha(theme.m3("m3onSurface"), 0.38);
            if (!e.edit.text().empty() || focused) {
                cairo_save(cr);
                cairo_rectangle(cr, b.x, b.y, b.w, b.h);
                cairo_clip(cr);
                PangoLayout* layout = item.wrap ? makeWrappedLayout(cr, e.edit.text(), style, item.label.w)
                                                : makeLayout(cr, e.edit.text(), style);
                const double baseline = std::round(item.label.y + m.ascent(style));
                const double pangoBaseline = pango_layout_get_baseline(layout) / static_cast<double>(PANGO_SCALE);
                cairo_move_to(cr, item.label.x, baseline - pangoBaseline);
                setColor(cr, fg);
                pango_cairo_show_layout(cr, layout);
                if (focused && e.edit.cursorVisible(Clock::now())) {
                    PangoRectangle strong;
                    pango_layout_get_cursor_pos(layout, static_cast<int>(e.edit.cursor()), &strong, nullptr);
                    const double lineIndex = std::floor(strong.y / static_cast<double>(PANGO_SCALE) / lineH + 0.01);
                    cairo_rectangle(cr, std::round(item.label.x + strong.x / static_cast<double>(PANGO_SCALE)),
                                    item.label.y + lineIndex * lineH, 2, lineH);
                    setColor(cr, theme.m3("m3primary"));
                    cairo_fill(cr);
                }
                g_object_unref(layout);
                cairo_restore(cr);
            }
            cursorDrawn_ = focused && e.edit.cursorVisible(Clock::now());
            cairo_restore(cr);  // a disabled TextArea only greys its text (Material.hintTextColor)
            break;
        }
        case FormItem::Kind::Row:
        case FormItem::Kind::PlainRow:
            for (const FormItem& child : item.children) {
                if (child.shown) drawItem(cr, child);
            }
            break;
        case FormItem::Kind::Hint: {
            drawTextOnQtBaseline(cr, m, item.text, styledText(theme, item.text, theme.pixelSize.smallie), item.label,
                                 theme.color("colSubtext"));
            if (!item.buttonText.empty()) {
                const Rect& b = item.control;
                const Color hover = theme.color("colLayer1Hover");
                fx_.rippleButton(cr, key, b, b.h / 2, theme.color("colLayer2"), isHovered ? hover : theme.color("colLayer2"),
                                 theme.color("colLayer1Active"), isPressed, pressX_, pressY_, theme);
                const TextStyle symbol = materialSymbol(theme, theme.pixelSize.larger, 1);
                const double sw = qtSymbolWidth(m, item.buttonIcon, symbol);
                const double sh = textHeight(m, symbol);
                drawIcon(cr, item.buttonIcon, theme.pixelSize.larger, 1, {b.x + kHintButtonPad, b.y + qtCenterOffset(b.h, sh), sw, sh},
                         onSecondary);
                const TextStyle style = labelStyle(item.buttonText);
                const double th = textHeight(m, style);
                drawTextOnQtBaseline(cr, m, item.buttonText, style,
                                     {b.x + kHintButtonPad + cell(sw) + kLayoutSpacing, b.y + qtCenterOffset(b.h, th),
                                      m.naturalWidth(item.buttonText, style), th},
                                     onSecondary);
            }
            break;
        }
        case FormItem::Kind::Notice: {
            fillRounded(cr, item.rect, theme.rounding.normal, theme.color("colPrimaryContainer"));
            const Color fg = theme.color("colOnPrimaryContainer");
            drawTextOnQtBaseline(cr, m, item.icon.empty() ? "info" : item.icon, materialSymbol(theme, theme.pixelSize.huge, 0),
                                 item.icon1, fg);
            drawWrappedOnQtBaselines(cr, m, item.text, labelStyle(item.text), item.label, fg);
            for (const FormItem& child : item.children) {
                if (child.shown) drawItem(cr, child);
            }
            break;
        }
        case FormItem::Kind::Column:
            for (const FormItem& child : item.children) {
                if (child.shown) drawItem(cr, child);
            }
            break;
        case FormItem::Kind::Spacer:
            break;
        case FormItem::Kind::ComboBox: {
            const bool open = combo_ == &item && !comboClosing_;
            const Color bg = isPressed && !open ? theme.color("colSecondaryContainerActive")
                             : isHovered        ? theme.color("colSecondaryContainerHover")
                                                : theme.color("colSecondaryContainer");
            fillRounded(cr, item.rect, item.rect.h / 2, fx_.color(key, bg, theme.animation.elementMoveFast));
            if (!item.buttonIcon.empty()) drawIcon(cr, item.buttonIcon, theme.pixelSize.larger, 0, item.icon1, onSecondary);
            const json current = value(item);
            std::string text = item.options.empty() ? std::string() : item.options[0].label;
            for (const FormOption& opt : item.options) {
                if (current == opt.value) text = opt.label;
            }
            drawTextOnQtBaseline(cr, m, text, labelStyle(text), item.label, onSecondary);
            // The arrow turns while the popup is open (elementMoveFast).
            const double turn = fx_.value(key + 1, open ? 180 : 0, theme.animation.elementMoveFast);
            drawSymbol(cr, "keyboard_arrow_down", theme, theme.pixelSize.larger, item.control, onSecondary, turn);
            break;
        }
        case FormItem::Kind::Slider: {
            if (!item.icon.empty()) drawIcon(cr, item.icon, theme.pixelSize.larger, 0, item.icon1, onSecondary);
            drawTextOnQtBaseline(cr, m, item.text, labelStyle(item.text), item.label, onSecondary);
            const double span = item.to - item.from;
            const double pos = span != 0 ? std::clamp((sliderValue(item) - item.from) / span, 0.0, 1.0) : 0;
            std::vector<double> stops;
            for (double v : item.stops) stops.push_back(span != 0 ? (v - item.from) / span : 0);
            drawXsSlider(cr, theme, item.control, pos, isPressed, stops);
            break;
        }
        case FormItem::Kind::Button: {
            const Rect& b = item.control;
            const double radius = item.radius >= 0 ? item.radius : theme.rounding.small;
            const Color rest = item.notice ? withAlpha(theme.color("colPrimaryContainer"), 0) : theme.color("colLayer2");
            const Color hover = item.notice ? theme.color("colPrimaryContainerHover") : theme.color("colLayer1Hover");
            const Color ripple = item.notice ? theme.color("colPrimaryContainerActive") : theme.color("colLayer1Active");
            beginFade();
            fx_.rippleButton(cr, key, b, radius, rest, isHovered ? hover : rest, ripple, isPressed, pressX_, pressY_, theme);
            bool done = false;
            for (const auto& d : done_) done = done || d.first == &item;
            const std::string& icon = done && !item.doneIcon.empty() ? item.doneIcon : item.buttonIcon;
            const std::string& text = done && !item.doneText.empty() ? item.doneText : item.buttonText;
            const TextStyle symbol = materialSymbol(theme, theme.pixelSize.larger, 1);
            const double sw = qtSymbolWidth(m, icon, symbol);
            const double sh = textHeight(m, symbol);
            drawIcon(cr, icon, theme.pixelSize.larger, 1, {b.x + kHintButtonPad, b.y + qtCenterOffset(b.h, sh), sw, sh},
                     onSecondary);
            if (!text.empty()) {
                const TextStyle style = labelStyle(text);
                const double th = textHeight(m, style);
                drawTextOnQtBaseline(cr, m, text, style,
                                     {b.x + kHintButtonPad + cell(sw) + kLayoutSpacing, b.y + qtCenterOffset(b.h, th),
                                      m.naturalWidth(text, style), th},
                                     onSecondary);
            }
            endFade();  // RippleButton: opacity 0.4 when disabled
            break;
        }
        case FormItem::Kind::Custom: {
            FormContext ctx = context(item);
            item.custom->draw(cr, item, ctx);
            break;
        }
    }
    if (item.kind == FormItem::Kind::Section || item.kind == FormItem::Kind::Subsection) {
        for (const FormItem& child : item.children) {
            if (child.shown) drawItem(cr, child);
        }
    }
}

// StyledToolTip: shown while the item (or a subsection's info symbol) is hovered.
void FormPage::drawOverlay(cairo_t* cr) {
    if (combo_) drawCombo(cr);
    // The slider's value tooltip while it is held (usePercentTooltip: false).
    if (pressed_.item && pressed_.item->kind == FormItem::Kind::Slider) {
        const FormItem& item = *pressed_.item;
        const double span = item.to - item.from;
        const double pos = span != 0 ? std::clamp((sliderValue(item) - item.from) / span, 0.0, 1.0) : 0;
        drawXsSliderTooltip(cr, env_.theme, item.control, pos, numberText(std::round(sliderValue(item))));
        return;
    }
    if (!hovered_.item || combo_) return;
    const FormItem& item = *hovered_.item;
    std::string text = item.tooltip;
    Rect anchor = item.rect;
    if (item.kind == FormItem::Kind::Subsection) anchor = item.icon1;
    if (item.kind == FormItem::Kind::Hint) {
        text = item.buttonTooltip;
        anchor = item.control;
    }
    if (item.kind == FormItem::Kind::Custom) {
        text = item.custom->tooltip(item, hovered_.part);
    }
    if (text.empty()) return;
    drawToolTip(cr, env_.theme, text, anchor, popupBounds());
}

FormContext FormPage::context(const FormItem& item) {
    const FxKey key = fxKey(3, static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&item) & 0xffffff), 0);
    return FormContext{env_,
                       host_,
                       fx_,
                       key,
                       hovered_.item == &item ? hovered_.part : -1,
                       pressed_.item == &item ? pressed_.part : -1,
                       pressX_,
                       pressY_};
}

double FormPage::sliderValue(const FormItem& item) const {
    return std::clamp(env_.config.getDouble(item.key, item.from), std::min(item.from, item.to),
                      std::max(item.from, item.to));
}

void FormPage::setSliderAt(FormItem& item, double x) {
    const double pos = xsSliderPositionAt(item.control, x);
    write(item.key, item.from + pos * (item.to - item.from));  // onValueChanged, continuous (stepSize 0)
}

// The popup: under the box (4 px), as wide, at most 300 tall, 8 px padding,
// 40 px rows 2 apart.
void FormPage::layoutCombo() {
    if (!combo_) return;
    const Rect& b = combo_->rect;
    const double content = combo_->options.size() * 42.0 - 2;
    const double h = std::min(content + 16, 300.0);
    comboPopup_ = {b.x, b.bottom() + 4, b.w, h};
    comboScroll_ = std::clamp(comboScroll_, 0.0, std::max(0.0, content - (h - 16)));
}

void FormPage::drawCombo(cairo_t* cr) {
    layoutCombo();
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    // enter/exit: opacity over elementMoveFast.
    const int fade = animationMs(theme.animation.elementMoveFast.duration);
    const double t = fade > 0 ? std::clamp(std::chrono::duration<double, std::milli>(Clock::now() - comboChanged_).count() / fade,
                                           0.0, 1.0)
                              : 1.0;
    const double opacity = comboClosing_ ? 1 - t : t;
    cairo_save(cr);
    if (opacity < 1) cairo_push_group(cr);
    drawShadow(cr, comboPopup_, theme.rounding.normal, theme.color("colShadow"), 0.9 * theme.sizes.elevationMargin);
    fillRounded(cr, comboPopup_, theme.rounding.normal, theme.m3("m3surfaceContainerHigh"));
    cairo_save(cr);
    cairo_rectangle(cr, comboPopup_.x + 8, comboPopup_.y + 8, comboPopup_.w - 16, comboPopup_.h - 16);
    cairo_clip(cr);
    const json selected = value(*combo_);
    int current = 0;
    for (size_t i = 0; i < combo_->options.size(); ++i) {
        if (selected == combo_->options[i].value) current = static_cast<int>(i);
    }
    for (size_t i = 0; i < combo_->options.size(); ++i) {
        const Rect row{comboPopup_.x + 8, comboPopup_.y + 8 + i * 42.0 - comboScroll_, comboPopup_.w - 16, 40};
        if (row.bottom() < comboPopup_.y || row.y > comboPopup_.bottom()) continue;
        const bool isCurrent = static_cast<int>(i) == current;
        const bool hov = comboHovered_ == static_cast<int>(i);
        const bool down = comboPressed_ == static_cast<int>(i);
        const Color bg = isCurrent ? (down  ? theme.color("colSecondaryContainerActive")
                                      : hov ? theme.color("colSecondaryContainerHover")
                                            : theme.color("colSecondaryContainer"))
                                   : (down  ? theme.color("colLayer3Active")
                                      : hov ? theme.color("colLayer3Hover")
                                            : withAlpha(theme.color("colLayer3"), 0));
        fillRounded(cr, row, theme.rounding.small, bg);
        const Color fg = isCurrent ? theme.color("colOnSecondaryContainer") : theme.color("colOnLayer3");
        const std::string& text = combo_->options[i].label;
        const TextStyle style = labelStyle(text);
        // The delegate's contentItem: anchors margins are ignored (no anchors.fill), so
        // the text starts at the ItemDelegate's padding.
        const double th = textHeight(m, style);
        drawTextOnQtBaseline(cr, m, text, style, {row.x + 12, row.y + qtCenterOffset(row.h, th), row.w - 24, th}, fg);
    }
    cairo_restore(cr);
    if (opacity < 1) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, opacity);
    }
    cairo_restore(cr);
}

// ------------------------------------------------------------------ input

FormPage::Hit FormPage::hitIn(std::vector<FormItem>& items, double x, double y) {
    for (FormItem& item : items) {
        if (!item.shown) continue;
        switch (item.kind) {
            case FormItem::Kind::Section:
            case FormItem::Kind::Row:
            case FormItem::Kind::PlainRow: {
                const Hit h = hitIn(item.children, x, y);
                if (h.item) return h;
                break;
            }
            case FormItem::Kind::Subsection: {
                if (!item.tooltip.empty() && item.icon1.contains(x, y)) return {&item, 0};
                const Hit h = hitIn(item.children, x, y);
                if (h.item) return h;
                break;
            }
            case FormItem::Kind::Switch:
                if (item.rect.contains(x, y)) return {&item, 0};
                break;
            case FormItem::Kind::Spin: {
                const Rect& b = item.control;
                if (!b.contains(x, y)) {
                    if (!item.tooltip.empty() && item.rect.contains(x, y)) return {&item, 3};  // tooltip only
                    break;
                }
                if (x < b.x + kSpinHeight) return {&item, 0};
                if (x >= b.right() - kSpinHeight) return {&item, 1};
                return {&item, 2};
            }
            case FormItem::Kind::Selection:
                for (size_t i = 0; i < item.cells.size(); ++i) {
                    if (item.cells[i].contains(x, y)) return {&item, static_cast<int>(i)};
                }
                break;
            case FormItem::Kind::TextArea:
                if (item.control.contains(x, y)) return {&item, 0};
                break;
            case FormItem::Kind::Hint:
                if (!item.buttonText.empty() && item.control.contains(x, y)) return {&item, 0};
                break;
            case FormItem::Kind::Column:
            case FormItem::Kind::Notice: {
                const Hit h = hitIn(item.children, x, y);
                if (h.item) return h;
                break;
            }
            case FormItem::Kind::ComboBox:
            case FormItem::Kind::Button:
                if (item.rect.contains(x, y)) return {&item, 0};
                break;
            case FormItem::Kind::Slider:
                if (item.control.contains(x, y)) return {&item, 0};
                break;
            case FormItem::Kind::Custom:
                if (item.rect.contains(x, y)) {
                    const int part = item.custom->hit(item, x, y);
                    if (part >= 0) return {&item, part};
                }
                break;
            default:
                break;
        }
    }
    return {};
}

FormPage::Hit FormPage::hitAt(double x, double y) {
    if (!viewport().contains(x, y)) return {};
    return hitIn(items_, x, y);
}

const FormItem* FormPage::itemAt(double x, double y) const {
    return const_cast<FormPage*>(this)->hitAt(x, y).item;
}

void FormPage::columnHover(double x, double y) {
    // Dragging a slider moves it (and its option) with the pointer.
    if (pressed_.item && pressed_.item->kind == FormItem::Kind::Slider) setSliderAt(*pressed_.item, x);
    if (combo_ && !comboClosing_) {
        layoutCombo();
        comboHovered_ = -1;
        const Rect inner{comboPopup_.x + 8, comboPopup_.y + 8, comboPopup_.w - 16, comboPopup_.h - 16};
        if (inner.contains(x, y)) {
            const double offset = y - inner.y + comboScroll_;
            const int row = static_cast<int>(offset / 42);
            if (offset - row * 42 < 40 && row < static_cast<int>(combo_->options.size())) comboHovered_ = row;
        }
        hovered_ = comboPopup_.contains(x, y) ? Hit{} : hitAt(x, y);
        return;
    }
    hovered_ = hitAt(x, y);
}

bool FormPage::columnWheel(double x, double y, double dy, bool discrete) {
    if (!combo_ || comboClosing_) return false;
    layoutCombo();
    if (!comboPopup_.contains(x, y)) return true;  // the page stays put under the popup
    comboScroll_ += discrete ? dy * 42 : dy;
    layoutCombo();
    columnHover(x, y);
    return true;
}

void FormPage::closeCombo() {
    if (!combo_ || comboClosing_) return;
    comboClosing_ = true;
    comboChanged_ = Clock::now();
    comboHovered_ = comboPressed_ = -1;
}

void FormPage::focusEditor(int index, double x) {
    if (focused_ == index) {
        if (index < 0) return;
    } else {
        if (focused_ >= 0) editors_[static_cast<size_t>(focused_)]->edit.focus(false);
        focused_ = -1;
        syncEditors();  // the old field shows its option again, the new one starts from it
        focused_ = index;
        if (index >= 0) editors_[static_cast<size_t>(index)]->edit.focus(true);
    }
    if (index < 0) return;
    // Place the cursor under the pointer (on the first line).
    Editor& e = *editors_[static_cast<size_t>(index)];
    const FormItem& item = *e.item;
    TextStyle style = labelStyle("Abc");
    double left = item.label.x;
    if (item.kind == FormItem::Kind::Spin) {
        const double tw = env_.measurer.naturalWidth(e.edit.text(), style);
        left = item.control.x + kSpinHeight + std::round((item.control.w - 2 * kSpinHeight - tw) / 2);
    }
    PangoLayout* layout = makeLayout(env_.measurer.context(), e.edit.text(), style);
    int index8 = 0;
    int trailing = 0;
    pango_layout_xy_to_index(layout, static_cast<int>((x - left) * PANGO_SCALE), 0, &index8, &trailing);
    g_object_unref(layout);
    size_t pos = static_cast<size_t>(index8);
    const std::string& text = e.edit.text();
    while (trailing-- > 0 && pos < text.size()) {
        ++pos;
        while (pos < text.size() && (static_cast<unsigned char>(text[pos]) & 0xC0) == 0x80) ++pos;
    }
    if (x - left >= env_.measurer.naturalWidth(text, style)) pos = text.size();
    e.edit.setCursor(pos);
}

void FormPage::stepSpin(FormItem& item, int direction) {
    const double v = std::clamp(spinValue(item) + direction * item.step, item.from, item.to);
    if (v == spinValue(item)) return;
    store(item, item.factor == 1 ? json(static_cast<long long>(v)) : json(v / item.factor));
    if (focused_ == item.focusIndex) {
        Editor& e = *editors_[static_cast<size_t>(item.focusIndex)];
        e.edit.setText(numberText(v));
    }
}

void FormPage::columnPress(double x, double y, uint32_t button) {
    if (combo_ && !comboClosing_) {
        // The popup takes presses on its rows; a press elsewhere closes it.
        layoutCombo();
        if (comboPopup_.contains(x, y)) {
            if (button == kSettingsLeftButton) comboPressed_ = comboHovered_;
            return;
        }
        closeCombo();
        if (hitAt(x, y).item == combo_) return;  // a press on the box only closes
    }
    if (button != kSettingsLeftButton) return;
    pressed_ = hitAt(x, y);
    pressX_ = x;
    pressY_ = y;
    FormItem* item = pressed_.item;
    if (item && !item->active) {
        pressed_ = {};
        return;
    }
    if (item && item->kind == FormItem::Kind::TextArea) {
        focusEditor(item->focusIndex, x);
    } else if (item && item->kind == FormItem::Kind::Spin && pressed_.part == 2) {
        focusEditor(item->focusIndex, x);
    } else if (item && item->kind == FormItem::Kind::Spin && pressed_.part < 2) {
        // The indicators step on press and repeat while held.
        stepSpin(*item, pressed_.part == 1 ? 1 : -1);
        repeatAt_ = Clock::now() + std::chrono::milliseconds(kRepeatDelayMs);
    } else if (item && item->kind == FormItem::Kind::Slider) {
        setSliderAt(*item, x);  // Slider jumps to the press
    }
}

void FormPage::columnRelease(double x, double y, uint32_t button) {
    if (button != kSettingsLeftButton) return;
    if (combo_ && !comboClosing_ && comboPressed_ >= 0) {
        // onActivated: the option under the release.
        const int row = comboPressed_;
        columnHover(x, y);
        if (comboHovered_ == row) {
            store(*combo_, combo_->options[static_cast<size_t>(row)].value);
            closeCombo();
        }
        comboPressed_ = -1;
        return;
    }
    const Hit was = pressed_;
    pressed_ = {};
    repeatAt_.reset();
    if (!was.item || !(hitAt(x, y) == was)) return;
    FormItem& item = *was.item;
    switch (item.kind) {
        case FormItem::Kind::Switch:
        {
            const json v = value(item);
            store(item, !(v.is_boolean() ? v.get<bool>() : (v.is_number() && v.get<double>() != 0)));  // onClicked: checked = !checked
        }
            break;
        case FormItem::Kind::Selection: {
            const json& value = item.options[static_cast<size_t>(was.part)].value;
            if (item.select) {
                item.select(value, [this](const std::string& k, const json& v) { write(k, v); });
            } else {
                write(item.key, value);
            }
            break;
        }
        case FormItem::Kind::Hint:
            if (item.url && host_.openUrl) host_.openUrl(item.url(env_.config));
            break;
        case FormItem::Kind::ComboBox:
            combo_ = &item;
            comboClosing_ = false;
            comboChanged_ = Clock::now();
            comboScroll_ = 0;
            {
                // The list opens with the current item just in view (ListView.currentIndex).
                layoutCombo();
                const json selected = value(item);
                for (size_t i = 0; i < item.options.size(); ++i) {
                    if (selected == item.options[i].value) {
                        comboScroll_ = std::max(0.0, i * 42.0 + 40 - (comboPopup_.h - 16));
                    }
                }
            }
            layoutCombo();
            break;
        case FormItem::Kind::Button:
            if (item.action) item.action();
            if (!item.doneText.empty() || !item.doneIcon.empty()) {
                std::erase_if(done_, [&](const auto& d) { return d.first == &item; });
                done_.emplace_back(&item, Clock::now() + std::chrono::milliseconds(1500));
            }
            break;
        case FormItem::Kind::Custom: {
            FormContext ctx = context(item);
            item.custom->click(item, was.part, ctx);
            break;
        }
        default:
            break;
    }
}

bool FormPage::key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) {
    if (combo_ && !comboClosing_) {
        if (keysym != XKB_KEY_Escape) return false;
        closeCombo();  // closePolicy: CloseOnEscape
        return true;
    }
    if (focused_ < 0) return false;
    Editor& e = *editors_[static_cast<size_t>(focused_)];
    FormItem& item = *e.item;
    if (keysym == XKB_KEY_Escape) {
        focusEditor(-1, 0);
        return true;
    }
    if (item.kind == FormItem::Kind::Spin) {
        if (keysym == XKB_KEY_Up || keysym == XKB_KEY_Down) {
            stepSpin(item, keysym == XKB_KEY_Up ? 1 : -1);
            return true;
        }
        // IntValidator: digits (and a sign) only.
        if (!utf8.empty() && !mods.ctrl && utf8.find_first_not_of("0123456789-+") != std::string::npos) return true;
    }
    const std::string before = e.edit.text();
    if (!e.edit.key(keysym, utf8, mods)) return false;
    if (e.edit.text() != before) {
        if (item.kind == FormItem::Kind::Spin) {
            // onTextChanged: value = parseFloat(text), clamped to the range.
            char* end = nullptr;
            const double v = std::strtod(e.edit.text().c_str(), &end);
            if (end != e.edit.text().c_str()) {
                const double c = std::clamp(std::round(v), item.from, item.to);
                store(item, item.factor == 1 ? json(static_cast<long long>(c)) : json(c / item.factor));
            }
        } else {
            store(item, e.edit.text());  // onTextChanged
        }
    }
    return true;
}

void FormPage::paste(const std::string& text) {
    if (focused_ < 0) return;
    Editor& e = *editors_[static_cast<size_t>(focused_)];
    std::string clean = text;
    if (e.item->kind == FormItem::Kind::Spin) {
        clean.erase(std::remove_if(clean.begin(), clean.end(), [](char c) { return !(std::isdigit(static_cast<unsigned char>(c)) || c == '-'); }),
                    clean.end());
    }
    e.edit.paste(clean);
    if (e.item->kind == FormItem::Kind::TextArea) store(*e.item, e.edit.text());
}

bool FormPage::animating() const {
    if (SettingsPage::animating()) return true;
    // The popup's fade.
    return combo_ && std::chrono::duration<double, std::milli>(Clock::now() - comboChanged_).count() <
                         env_.theme.animation.elementMoveFast.duration + 20;
}

bool FormPage::textFocused() const {
    return focused_ >= 0 || (combo_ && !comboClosing_);  // the popup takes Escape
}

std::string FormPage::editorText() const {
    return focused_ >= 0 ? editors_[static_cast<size_t>(focused_)]->edit.text() : std::string();
}

int FormPage::timeoutMs(Clock::time_point now) const {
    int t = -1;
    const auto until = [&](Clock::time_point at) {
        const int r = static_cast<int>(std::max<long long>(
            0, std::chrono::duration_cast<std::chrono::milliseconds>(at - now).count()));
        t = t < 0 ? r : std::min(t, r);
    };
    for (const auto& d : done_) until(d.second);
    std::function<void(const std::vector<FormItem>&)> custom = [&](const std::vector<FormItem>& items) {
        for (const FormItem& item : items) {
            if (item.custom) {
                const int c = item.custom->timeoutMs(now);
                if (c >= 0) t = t < 0 ? c : std::min(t, c);
            }
            custom(item.children);
        }
    };
    custom(items_);
    if (focused_ >= 0) t = editors_[static_cast<size_t>(focused_)]->edit.timeoutMs(now);
    if (repeatAt_) {
        const int r = static_cast<int>(std::max<long long>(
            0, std::chrono::duration_cast<std::chrono::milliseconds>(*repeatAt_ - now).count()));
        t = t < 0 ? r : std::min(t, r);
    }
    return t;
}

bool FormPage::tick(Clock::time_point now) {
    bool redraw = false;
    if (std::erase_if(done_, [&](const auto& d) { return now >= d.second; }) > 0) redraw = true;
    std::function<void(std::vector<FormItem>&)> custom = [&](std::vector<FormItem>& items) {
        for (FormItem& item : items) {
            if (item.custom && item.custom->tick(now)) redraw = true;
            custom(item.children);
        }
    };
    custom(items_);
    if (combo_) {
        const double ms = std::chrono::duration<double, std::milli>(now - comboChanged_).count();
        if (ms < animationMs(env_.theme.animation.elementMoveFast.duration)) {
            redraw = true;
        } else if (comboClosing_) {
            combo_ = nullptr;
            comboClosing_ = false;
            redraw = true;
        }
    }
    if (focused_ >= 0 && editors_[static_cast<size_t>(focused_)]->edit.cursorVisible(now) != cursorDrawn_) redraw = true;
    if (repeatAt_ && now >= *repeatAt_ && pressed_.item && pressed_.item->kind == FormItem::Kind::Spin) {
        stepSpin(*pressed_.item, pressed_.part == 1 ? 1 : -1);
        repeatAt_ = now + std::chrono::milliseconds(kRepeatIntervalMs);
        redraw = true;
    }
    return redraw;
}

}  // namespace codenamemeep
