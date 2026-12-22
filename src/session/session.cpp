#include "session/session.h"

#include <algorithm>
#include <cmath>

#include <pango/pangocairo.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace codenamemeep {

namespace {

constexpr double kButton = 120;  // SessionActionButton.size
constexpr double kGap = 15;      // contentColumn and grid spacing
constexpr int kColumns = 4;

}  // namespace

SessionView::SessionView(const Theme& theme, const Translation& tr, const TextMeasurer& measurer, Env env)
    : theme_(theme), tr_(tr), measurer_(measurer), env_(std::move(env)) {
    buttons_ = {
        {SessionAction::Lock, "lock", tr_.tr("Lock"), {}},
        {SessionAction::Sleep, "dark_mode", tr_.tr("Sleep"), {}},
        {SessionAction::Logout, "logout", tr_.tr("Logout"), {}},
        {SessionAction::TaskManager, "browse_activity", tr_.tr("Task Manager"), {}},
        {SessionAction::Hibernate, "downloading", tr_.tr("Hibernate"), {}},
        {SessionAction::Shutdown, "power_settings_new", tr_.tr("Shutdown"), {}},
        {SessionAction::Reboot, "restart_alt", tr_.tr("Reboot"), {}},
        {SessionAction::FirmwareReboot, "settings_applications", tr_.tr("Reboot to firmware settings"), {}},
    };
}

void SessionView::setWarnings(bool download, bool packageManager) {
    warnDownload_ = download;
    warnPackages_ = packageManager;
    setSize(width_, height_);
}

void SessionView::setSize(double width, double height) {
    width_ = width;
    height_ = height;
    const TextStyle titleStyle{theme_.fontFamily.title, static_cast<double>(theme_.pixelSize.title),
                               theme_.variableAxes.title};
    const std::string instructions = tr_.tr("Arrow keys to navigate, Enter to select\nEsc or click anywhere to cancel");
    const TextStyle normal = styledText(theme_, instructions, theme_.pixelSize.normal);
    const TextSize titleSize = measurer_.measure(tr_.tr("Session"), titleStyle);
    const TextSize instructionSize = measurer_.measureWrapped(instructions, normal, 10000);
    const TextStyle labelStyle = styledText(theme_, "x", theme_.pixelSize.small);
    const double labelHeight = std::ceil(measurer_.lineHeight(labelStyle)) + 20;

    const double gridWidth = kButton * kColumns + kGap * (kColumns - 1);
    const double gridHeight = kButton * 2 + kGap;
    const double contentHeight = titleSize.height + instructionSize.height + kGap + gridHeight + kGap + labelHeight;
    const double top = std::round((height - contentHeight) / 2);
    const double cx = width / 2;
    title_ = {cx - titleSize.width / 2, top, titleSize.width, titleSize.height};
    instructions_ = {cx - instructionSize.width / 2, title_.y + title_.h, instructionSize.width, instructionSize.height};
    const double gridTop = instructions_.y + instructions_.h + kGap;
    const double gridLeft = std::round(cx - gridWidth / 2);
    for (size_t i = 0; i < buttons_.size(); ++i) {
        const auto col = static_cast<double>(i % kColumns);
        const auto row = static_cast<double>(i / kColumns);
        buttons_[i].rect = {gridLeft + col * (kButton + kGap), gridTop + row * (kButton + kGap), kButton, kButton};
    }
    const std::string& text = buttons_[static_cast<size_t>(focused_)].text;
    const double labelWidth = std::ceil(measurer_.naturalWidth(text, styledText(theme_, text, theme_.pixelSize.small))) + 30;
    subtitle_ = {std::round(cx - labelWidth / 2), gridTop + gridHeight + kGap, labelWidth, labelHeight};

    warnings_.clear();
    double y = subtitle_.y + subtitle_.h + 10;
    auto warn = [&](const std::string& message) {
        const double w = std::ceil(measurer_.naturalWidth(message, styledText(theme_, message, theme_.pixelSize.small))) + 30;
        warnings_.push_back({message, {std::round(cx - w / 2), y, w, labelHeight}});
        y += labelHeight + 10;
    };
    if (warnDownload_) warn(tr_.tr("There might be a download in progress. Check your Downloads folder."));
    if (warnPackages_) warn(tr_.tr("Your package manager is running"));
    needsDraw = true;
}

void SessionView::draw(cairo_t* cr) const {
    // color: m3background, transparentized 0.05 (dark) / 0.12 (light)
    Color bg = theme_.m3("m3background");
    bg = withAlpha(bg, theme_.m3colors.darkmode ? 0.95 : 0.88);
    setColor(cr, bg);
    cairo_paint(cr);

    const Color onLayer0 = theme_.color("colOnLayer0");
    const TextStyle titleStyle{theme_.fontFamily.title, static_cast<double>(theme_.pixelSize.title),
                               theme_.variableAxes.title};
    drawText(cr, tr_.tr("Session"), titleStyle, title_, onLayer0, HAlign::Center, false);
    const std::string instructions = tr_.tr("Arrow keys to navigate, Enter to select\nEsc or click anywhere to cancel");
    PangoLayout* layout = makeWrappedLayout(cr, instructions, styledText(theme_, instructions, theme_.pixelSize.normal),
                                            instructions_.w);
    pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);
    cairo_move_to(cr, instructions_.x, instructions_.y);
    setColor(cr, onLayer0);
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);

    for (size_t i = 0; i < buttons_.size(); ++i) {
        const Button& b = buttons_[i];
        const int index = static_cast<int>(i);
        const bool focus = focused_ == index;
        const bool down = pressed_ == index || (keyboardDown_ && focus);
        const bool hover = hovered_ == index;
        Color fill = keyboardDown_ && focus ? theme_.color("colSecondaryContainerActive")
                   : down                   ? theme_.color("colPrimaryActive")
                   : hover                  ? theme_.color("colPrimary")
                   : focus                  ? theme_.color("colPrimary")
                                            : theme_.color("colSecondaryContainer");
        const double radius = focus || down ? kButton / 2 : theme_.rounding.verylarge;
        fillRounded(cr, b.rect, radius, fill);
        const Color fg = down || focus || hover ? theme_.m3("m3onPrimary") : onLayer0;
        drawSymbol(cr, b.icon, theme_, 45, b.rect, fg);
    }

    auto label = [&](const std::string& text, const Rect& r, const Color& back, const Color& fore) {
        fillRounded(cr, r, theme_.rounding.normal, back);
        drawText(cr, text, styledText(theme_, text, theme_.pixelSize.small), r, fore, HAlign::Center, false);
    };
    label(buttons_[static_cast<size_t>(focused_)].text, subtitle_, theme_.color("colTooltip"),
          theme_.color("colOnTooltip"));
    for (const auto& [text, rect] : warnings_) {
        label(text, rect, theme_.m3("m3errorContainer"), theme_.m3("m3onErrorContainer"));
    }
}

int SessionView::buttonAt(double x, double y) const {
    for (size_t i = 0; i < buttons_.size(); ++i) {
        if (buttons_[i].rect.contains(x, y)) return static_cast<int>(i);
    }
    return -1;
}

void SessionView::pointerMotion(double x, double y) {
    const int h = buttonAt(x, y);
    if (h != hovered_) needsDraw = true;
    hovered_ = h;
}

void SessionView::pointerLeave() {
    if (hovered_ >= 0) needsDraw = true;
    hovered_ = -1;
}

void SessionView::press(double x, double y) {
    pressed_ = buttonAt(x, y);
    needsDraw = true;
}

void SessionView::release(double x, double y) {
    const int at = buttonAt(x, y);
    const int was = std::exchange(pressed_, -1);
    needsDraw = true;
    if (was >= 0 && was == at) {
        activate(at);
    } else if (was < 0 && at < 0 && env_.hide) {
        env_.hide();  // sessionMouseArea.onClicked
    }
}

void SessionView::activate(int index) {
    if (index < 0 || static_cast<size_t>(index) >= buttons_.size()) return;
    if (env_.run) env_.run(buttons_[static_cast<size_t>(index)].action);
    if (env_.hide) env_.hide();
}

bool SessionView::key(uint32_t sym) {
    const int col = focused_ % kColumns;
    const int row = focused_ / kColumns;
    int next = focused_;
    switch (sym) {
    case XKB_KEY_Escape:
        if (env_.hide) env_.hide();
        return true;
    case XKB_KEY_Return:
    case XKB_KEY_KP_Enter:
        activate(focused_);
        return true;
    case XKB_KEY_Left: next = col > 0 ? focused_ - 1 : focused_; break;
    case XKB_KEY_Right: next = col < kColumns - 1 ? focused_ + 1 : focused_; break;
    case XKB_KEY_Up: next = row > 0 ? focused_ - kColumns : focused_; break;
    case XKB_KEY_Down: next = row < 1 ? focused_ + kColumns : focused_; break;
    default: return false;
    }
    if (next != focused_) {
        focused_ = next;
        setSize(width_, height_);  // the subtitle follows the focus
    }
    return true;
}

}  // namespace codenamemeep
