// todo/TodoWidget.qml, TaskList.qml and TodoItemActionButton.qml.
#include <algorithm>
#include <cmath>

#include <pango/pangocairo.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "overlay/util.h"
#include "rightbar/bottom.h"
#include "rightbar/lineedit.h"
#include "sidebar/converter.h"

namespace codenamemeep {

namespace {

constexpr double kPageGap = 10;      // SwipeView's Layout.topMargin and spacing
constexpr double kItemSpacing = 5;   // todoListItemSpacing
constexpr double kItemPadding = 8;   // todoListItemPadding
constexpr double kActionSize = 30;   // TodoItemActionButton
constexpr double kFabSize = 56;      // FloatingActionButton.baseSize
constexpr double kFabMargins = 14;
constexpr double kDialogMargins = 20;
constexpr double kDialogPadding = 16;
constexpr int kSwipeMs = 250;        // SwipeView's highlightMoveDuration

// Sub-ids of kRightTodo.
enum : unsigned { kTab, kList, kListBar, kDone, kDelete, kPlaceholder, kFab, kOverlay, kScrim, kField, kCancel, kAdd };

class TodoTab : public BottomTab {
public:
    TodoTab(PanelUi& ui, RightEnv& env, Todo& todo) : ui_(ui), env_(env), todo_(todo) {
        field_.requestPaste = [this] {
            if (env_.requestPaste) env_.requestPaste();
        };
        field_.accepted = [this] { addTask(); };
        swipe_.jump(0);
    }

    void draw(const Rect& area) override;
    bool animating() const override { return swipe_.running(ui_.now); }
    int timeoutMs(Clock::time_point now) const override {
        return showDialog_ && ui_.active ? field_.timeoutMs(now) : -1;
    }
    void tick(Clock::time_point now) override {
        if (showDialog_ && ui_.active && field_.focused() && field_.cursorVisible(now) != cursorDrawn_) ui_.dirty = true;
    }
    bool key(uint32_t keysym, const std::string& text, KeyModifiers mods) override;
    void paste(const std::string& text) override {
        if (showDialog_ && field_.focused()) field_.paste(text);
    }

private:
    struct Task {
        size_t index;  // originalIndex
        const TodoItem* item;
    };
    std::vector<Task> tasks(bool done) const {
        std::vector<Task> out;
        for (size_t i = 0; i < todo_.list().size(); ++i) {
            if (todo_.list()[i].done == done) out.push_back({i, &todo_.list()[i]});
        }
        return out;
    }
    void setTab(int index) {
        index = std::clamp(index, 0, 1);
        if (index == tab_) return;
        tab_ = index;
        swipe_.animateTo(tab_, kSwipeMs, Easing::InOutQuad, ui_.now);
        ui_.dirty = true;
    }
    void addTask() {
        if (field_.text().empty()) return;
        todo_.addTask(field_.text());
        field_.clear();
        showDialog_ = false;
        setTab(0);  // Show unfinished tasks
    }
    void drawList(int page, const Rect& view);
    void drawDialog(const Rect& area);
    void drawField(const Rect& r);

    PanelUi& ui_;
    RightEnv& env_;
    Todo& todo_;
    int tab_ = 0;
    Tween swipe_;
    TabIndexPair indicator_;
    ScrollState scroll_[2];
    bool showDialog_ = false;
    LineEdit field_;
    bool cursorDrawn_ = false;
};

void TodoTab::draw(const Rect& area) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;

    // SecondaryTabBar
    static const std::vector<SecondaryTab> kTabs = {{"checklist", "Unfinished"}, {"check_circle", "Done"}};
    std::vector<SecondaryTab> labels = kTabs;
    for (auto& t : labels) t.text = ui_.tr(t.text);
    SecondaryTabLayout bar = layoutSecondaryTabBar(theme, ui_.measurer, {area.x, area.y, area.w, kSecondaryTabBarHeight},
                                                   labels);
    for (auto& b : bar.buttons) {  // in a ColumnLayout here, the row sits a pixel higher
        b.icon.y -= 1;
        b.text.y -= 1;
    }
    int hovered = -1;
    int pressed = -1;
    for (size_t i = 0; i < bar.buttons.size(); ++i) {
        const FxKey id = fxKey(kRightTodo, kTab, i);
        if (ui_.hovered(id)) hovered = static_cast<int>(i);
        if (ui_.down(id)) pressed = static_cast<int>(i);
    }
    drawSecondaryTabBar(cr, theme, bar, labels, tab_, hovered, pressed, ui_.fx, indicator_, ui_.pressX(), ui_.pressY());
    for (size_t i = 0; i < bar.buttons.size(); ++i) {
        Zone zone;
        zone.id = fxKey(kRightTodo, kTab, i);
        zone.rect = bar.buttons[i].rect;
        zone.press = [this, i] { setTab(static_cast<int>(i)); };
        zone.wheel = [this](double steps, bool) { setTab(secondaryTabWheel(tab_, 2, steps)); };
        ui_.add(std::move(zone));
    }

    // SwipeView { clip: true }: the pages side by side, 10 px apart.
    const Rect page{area.x, area.y + kSecondaryTabBarHeight + kPageGap, area.w,
                    std::max(0.0, area.h - kSecondaryTabBarHeight - kPageGap)};
    const double position = swipe_.value(ui_.now);
    ui_.pushClip(page);
    for (int i = 0; i < 2; ++i) {
        Rect r = page;
        r.x += std::round((i - position) * (page.w + kPageGap));
        if (r.x >= page.right() || r.right() <= page.x) continue;
        drawList(i, r);
    }
    ui_.popClip();

    // The + FAB with its shadow.
    const Rect fab{area.right() - kFabMargins - kFabSize, area.bottom() - kFabMargins - kFabSize, kFabSize, kFabSize};
    const double fabRadius = kFabSize / 14 * 4;
    drawShadow(cr, fab, fabRadius, theme.color("colShadow"), 0.6 * theme.sizes.elevationMargin);
    Zone fabZone;
    fabZone.id = fxKey(kRightTodo, kFab);
    fabZone.rect = fab;
    fabZone.click = [this] {
        showDialog_ = true;
        field_.focus(true);
    };
    ui_.button(std::move(fabZone), {theme.color("colPrimaryContainer"), theme.color("colPrimaryContainerHover"),
                                    theme.color("colPrimaryContainerActive"), fabRadius});
    const TextStyle fabIcon = materialSymbol(theme, 26, 0);
    const double iconW = qtSymbolWidth(ui_.measurer, "add", fabIcon);
    const double iconH = textHeight(ui_.measurer, fabIcon);
    drawText(cr, "add", fabIcon, {fab.x + (kFabSize - iconW) / 2, fab.y + qtCenterOffset(kFabSize, iconH), iconW, iconH},
             theme.color("colOnPrimaryContainer"), HAlign::Left, false);

    drawDialog(area);
}

void TodoTab::drawList(int page, const Rect& view) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    const std::vector<Task> items = tasks(page == 1);
    const TextStyle style = styledText(theme, "x", theme.pixelSize.small);
    const double lineH = textHeight(ui_.measurer, style);
    const double textW = view.w - 20;
    std::vector<double> heights;
    double content = 0;
    for (const Task& t : items) {
        const TextSize size = ui_.measurer.measureWrapped(t.item->content, style, textW);
        const double lines = std::max(1.0, std::round(size.height / ui_.measurer.lineHeight(style)));
        const double h = kItemPadding + lines * lineH + 5 + kActionSize + kItemPadding;
        heights.push_back(h);
        content += h;
    }
    if (!items.empty()) content += kItemSpacing * static_cast<double>(items.size() - 1);
    const unsigned listId = static_cast<unsigned>(page);
    const double offset = ui_.scroll(fxKey(kRightTodo, kList, listId), scroll_[page], view, content);
    double y = view.y - offset;
    for (size_t i = 0; i < items.size(); ++i) {
        const Task& t = items[i];
        const Rect item{view.x, y, view.w, heights[i]};
        y += heights[i] + kItemSpacing;
        if (item.bottom() < view.y || item.y > view.bottom()) continue;
        fillRounded(cr, item, theme.rounding.small, theme.color("colLayer2"));
        // The text, wrapped, as QTextLayout sets its lines.
        PangoLayout* layout = makeWrappedLayout(cr, t.item->content, style, textW);
        PangoRectangle logical;
        pango_layout_line_get_pixel_extents(pango_layout_get_line_readonly(layout, 0), nullptr, &logical);
        const double top = std::round(item.y + kItemPadding - 1 + (lineH - logical.height) / 2.0);
        setColor(cr, theme.m3("m3onBackground"));
        for (int line = 0; line < pango_layout_get_line_count(layout); ++line) {
            cairo_move_to(cr, item.x + 10, top - logical.y + line * lineH);
            pango_cairo_show_layout_line(cr, pango_layout_get_line_readonly(layout, line));
        }
        g_object_unref(layout);
        // The two action buttons at the bottom right.
        const double by = item.bottom() - kItemPadding - kActionSize;
        const Rect remove{item.right() - 10 - kActionSize, by, kActionSize, kActionSize};
        const Rect done{remove.x - 5 - kActionSize, by, kActionSize, kActionSize};
        const ButtonLook look{withAlpha(theme.color("colLayer1Hover"), 0), theme.color("colLayer1Hover"),
                              theme.color("colLayer1Active"), static_cast<double>(theme.rounding.small)};
        const size_t index = t.index;
        const bool isDone = t.item->done;
        Zone doneZone;
        doneZone.id = fxKey(kRightTodo, kDone, i + 1000 * listId);
        doneZone.rect = done;
        doneZone.click = [this, index, isDone] {
            if (!isDone) todo_.markDone(index);
            else todo_.markUnfinished(index);
            ui_.dirty = true;
        };
        ui_.button(std::move(doneZone), look);
        Zone removeZone;
        removeZone.id = fxKey(kRightTodo, kDelete, i + 1000 * listId);
        removeZone.rect = remove;
        removeZone.click = [this, index] {
            todo_.deleteItem(index);
            ui_.dirty = true;
        };
        ui_.button(std::move(removeZone), look);
        const double icon = theme.pixelSize.larger;
        drawSymbol(cr, isDone ? "remove_done" : "check", theme, icon, done, theme.color("colOnLayer1"));
        drawSymbol(cr, "delete_forever", theme, icon, remove, theme.color("colOnLayer1"));
    }
    ui_.scrollBar(fxKey(kRightTodo, kListBar, listId), scroll_[page], view, content, offset);

    // The placeholder of an empty list.
    const double shown = ui_.fx.value(fxKey(kRightTodo, kPlaceholder, listId), items.empty() ? 1 : 0,
                                      theme.animation.elementMove);
    if (shown > 0) {
        const char* icon = page == 0 ? "check_circle" : "checklist";
        const std::string text = ui_.tr(page == 0 ? "Nothing here!" : "Finished tasks will go here");
        const TextStyle symbol = materialSymbol(theme, 55, 0);
        const double symbolH = textHeight(ui_.measurer, symbol);
        const double symbolW = qtSymbolWidth(ui_.measurer, icon, symbol);
        const double normal = theme.pixelSize.normal;
        const double textH = ui_.textHeight(normal);
        const double textW = std::ceil(ui_.textWidth(text, normal));
        const double columnH = symbolH + 5 + textH;
        const double top = view.y + qtCenterOffset(view.h, columnH);
        const Color color = withAlpha(theme.m3("m3outline"), shown);
        drawText(cr, icon, symbol, {view.x + qtCenterOffset(view.w, symbolW), top, symbolW, symbolH}, color, HAlign::Left,
                 false);
        ui_.text(text, normal, {view.x + qtCenterOffset(view.w, textW), top + symbolH + 5, textW, textH}, color,
                 HAlign::Center, false);
    }
}

void TodoTab::drawDialog(const Rect& area) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    const double opacity = ui_.fx.value(fxKey(kRightTodo, kOverlay), showDialog_ ? 1 : 0, fast);
    if (opacity <= 0) {
        // onVisibleChanged: the text goes when it is out of sight.
        if (!showDialog_ && (!field_.text().empty() || field_.focused())) {
            field_.clear();
            field_.focus(false);
        }
        return;
    }
    cairo_push_group(cr);
    fillRounded(cr, area, theme.rounding.small, theme.color("colScrim"));
    ui_.block(fxKey(kRightTodo, kScrim), area);

    const double x = area.x + kDialogMargins;
    const double w = area.w - 2 * kDialogMargins;
    const double larger = theme.pixelSize.larger;
    const double titleH = ui_.textHeight(larger);
    const TextStyle fieldStyle = styledText(theme, "x", theme.pixelSize.small);
    const double fieldH = textHeight(ui_.measurer, fieldStyle) + 20;
    const double h = kDialogPadding + titleH + 16 + fieldH + 16 + 36 + kDialogPadding;
    const double y = area.y + qtCenterOffset(area.h, h);
    const Rect box{x, y, w, h};
    fillRounded(cr, box, theme.rounding.normal, theme.m3("m3surfaceContainerHigh"));
    ui_.block(fxKey(kRightTodo, kOverlay), box);
    ui_.text(ui_.tr("Add task"), larger, {x + kDialogPadding, y + kDialogPadding - 1, w - 2 * kDialogPadding, titleH},
             theme.m3("m3onSurface"), HAlign::Left, false);
    drawField({x + kDialogPadding, y + kDialogPadding + titleH + 16, w - 2 * kDialogPadding, fieldH});

    const std::string add = ui_.tr("Add");
    const std::string cancel = ui_.tr("Cancel");
    const double buttonsY = box.bottom() - kDialogPadding - 36;
    const double addW = ui_.dialogButtonWidth(add);
    const double cancelW = ui_.dialogButtonWidth(cancel);
    const Rect addRect{box.right() - kDialogPadding - addW - 1, buttonsY, addW, 36};
    const Rect cancelRect{addRect.x - 5 - cancelW, buttonsY, cancelW, 36};
    ui_.dialogButton(fxKey(kRightTodo, kCancel), cancelRect, cancel, [this] { showDialog_ = false; });
    ui_.dialogButton(fxKey(kRightTodo, kAdd), addRect, add, [this] { addTask(); }, !field_.text().empty());
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, opacity);
}

void TodoTab::drawField(const Rect& r) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    const bool focused = field_.focused() && ui_.active;
    // background: border 2, radius verysmall.
    cairo_save(cr);
    cairo_new_path(cr);
    roundedRect(cr, {r.x + 1, r.y + 1, r.w - 2, r.h - 2}, theme.rounding.verysmall - 1);
    setColor(cr, focused ? theme.color("colPrimary") : theme.m3("m3outline"));
    cairo_set_line_width(cr, 2);
    cairo_stroke(cr);
    cairo_restore(cr);
    Zone zone;
    zone.id = fxKey(kRightTodo, kField);
    zone.rect = r;
    zone.press = [this] { field_.focus(true); };
    ui_.add(std::move(zone));

    const TextStyle style = styledText(theme, "x", theme.pixelSize.small);
    const double textH = textHeight(ui_.measurer, style);
    // Material's TextField keeps its own horizontal padding over `padding: 10`.
    const Rect inner{r.x + 14, r.y + 8, r.w - 28, textH};
    ui_.pushClip({r.x + 2, r.y + 2, r.w - 4, r.h - 4});
    if (field_.text().empty()) {
        ui_.text(ui_.tr("Task description"), theme.pixelSize.small, {inner.x, inner.y + 1, inner.w, inner.h},
                 theme.m3("m3outline"), HAlign::Left, false);
    } else {
        drawText(cr, field_.text(), style, inner, focused ? theme.m3("m3onSurface") : theme.m3("m3onSurfaceVariant"),
                 HAlign::Left, false);
    }
    cursorDrawn_ = focused && field_.cursorVisible(ui_.now);
    if (cursorDrawn_) {
        const double at = ui_.measurer.naturalWidth(field_.text().substr(0, field_.cursor()), style);
        fillRounded(cr, {std::round(inner.x + at), inner.y + 2, 1, textH}, 1, theme.color("colPrimary"));
    }
    ui_.popClip();
}

bool TodoTab::key(uint32_t keysym, const std::string& text, KeyModifiers mods) {
    if (!showDialog_) return false;
    if (keysym == XKB_KEY_Escape) {
        showDialog_ = false;
        ui_.dirty = true;
        return true;
    }
    if (!field_.focused()) return false;
    field_.key(keysym, text, mods);
    ui_.dirty = true;
    return true;
}

}  // namespace

std::unique_ptr<BottomTab> makeTodoTab(PanelUi& ui, RightEnv& env, Todo& todo) {
    return std::make_unique<TodoTab>(ui, env, todo);
}

}  // namespace codenamemeep
