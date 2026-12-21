#include "overlay/recorder.h"

#include <cmath>

#include "foundation/i18n.h"
#include "overlay/util.h"
#include "sidebar/converter.h"

namespace codenamemeep {

namespace {

constexpr double kBigButton = 66;
constexpr double kRowSpacing = 10;
constexpr double kColumnSpacing = 10;
constexpr double kFolderIconSize = 20;
constexpr double kFolderSpacing = 6;
// Basic Button padding: 6, horizontal 6 + 2.
constexpr double kButtonPaddingH = 8;
constexpr double kButtonPaddingV = 6;

struct BigButton {
    const char* symbol;
    const char* name;
};
constexpr BigButton kButtons[4] = {
    {"screenshot_region", "Screenshot region"},
    {"photo_camera", "Screenshot"},
    {"screen_record", "Record region"},
    {"capture", "Record screen"},
};

std::string folderText(const OverlayEnv& env) {
    return env.translation ? env.translation->tr("Open recordings folder") : "Open recordings folder";
}

}  // namespace

RecorderWidget::RecorderWidget(OverlayEnv& env, OverlayHost& host, std::string shellDir)
    : OverlayWidget(env, host, "recorder"), shellDir_(std::move(shellDir)) {}

RecorderWidget::Layout RecorderWidget::layout(const OverlayFrame& frame) const {
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    Layout l;
    l.background = frame.content;

    const std::string text = folderText(env_);
    const TextStyle iconStyle = materialSymbol(theme, kFolderIconSize, 0);
    const TextStyle textStyle = styledText(theme, text, theme.pixelSize.small);
    const double iconW = qtSymbolWidth(m, "animated_images", iconStyle);
    const double iconH = textHeight(m, iconStyle);
    const double textW = text.empty() ? 0 : m.naturalWidth(text, textStyle);
    const double textH = textHeight(m, textStyle);
    // Row { spacing: 6 }: a zero-width item takes no place.
    const double rowW = iconW + (textW > 0 ? kFolderSpacing + textW : 0);
    const double rowH = std::max(iconH, textW > 0 ? textH : 0.0);
    const double folderW = cell(rowW + kButtonPaddingH * 2);
    const double folderH = cell(rowH + kButtonPaddingV * 2);

    const double buttonsW = kBigButton * 4 + kRowSpacing * 3;
    const double columnW = std::max(buttonsW, folderW);
    const double columnH = kBigButton + kColumnSpacing + folderH;
    l.column = {l.background.x + qtCenterOffset(l.background.w, columnW),
                l.background.y + qtCenterOffset(l.background.h, columnH), columnW, columnH};

    const double rowX = l.column.x + jsRound((columnW - buttonsW) / 2);
    for (int i = 0; i < 4; ++i) {
        l.buttons[i] = {rowX + i * (kBigButton + kRowSpacing), l.column.y, kBigButton, kBigButton};
        // The contentItem fills the padded area; the text is centred in it.
        l.buttonIcons[i] = {l.buttons[i].x + kButtonPaddingH, l.buttons[i].y + kButtonPaddingV,
                            kBigButton - kButtonPaddingH * 2, kBigButton - kButtonPaddingV * 2};
    }
    l.folderButton = {l.column.x + jsRound((columnW - folderW) / 2), l.column.y + kBigButton + kColumnSpacing,
                      folderW, folderH};
    // contentItem: Row { anchors.centerIn: parent }
    const double rx = l.folderButton.x + qtCenterOffset(folderW, rowW);
    const double ry = l.folderButton.y + qtCenterOffset(folderH, rowH);
    l.folderIcon = {rx, ry + qtCenterOffset(rowH, iconH), iconW, iconH};
    l.folderText = {rx + iconW + kFolderSpacing, ry + qtCenterOffset(rowH, textH), textW, textH};
    return l;
}

std::vector<std::string> RecorderWidget::command(int index) const {
    switch (index) {
        case 0: return {"qs", "-p", shellDir_, "ipc", "call", "region", "screenshot"};
        case 1: return {"bash", "-c", "grim - | wl-copy"};
        case 2: return {"qs", "-p", shellDir_, "ipc", "call", "region", "recordWithSound"};
        case 3: return {shellDir_ + "/scripts/videos/record.sh", "--fullscreen", "--sound"};
        case 4: {
            // Qt.openUrlExternally(`file://${Config.options.screenRecord.savePath}`)
            return {"xdg-open", "file://" + env_.config.getString("screenRecord.savePath", "")};
        }
        default: return {};
    }
}

void RecorderWidget::activate(int index) {
    const std::vector<std::string> argv = command(index);
    if (argv.empty()) return;
    if (host_.closeOverlay) host_.closeOverlay();  // GlobalStates.overlayOpen = false
    if (env_.testSpawn) env_.testSpawn(argv);
    else if (host_.spawn) host_.spawn(argv);
}

int RecorderWidget::buttonAt(double x, double y) const {
    const Layout l = layout(frame);
    for (int i = 0; i < 4; ++i) {
        // RippleButton's MouseArea fills the button; the rounded look does not clip input.
        if (l.buttons[i].contains(x, y)) return i;
    }
    if (l.folderButton.contains(x, y)) return 4;
    return -1;
}

void RecorderWidget::contentHover(double x, double y, bool inside) {
    const int hovered = inside ? buttonAt(x, y) : -1;
    if (hovered != hovered_) {
        hovered_ = hovered;
        requestRedraw();
    }
}

bool RecorderWidget::contentPress(double x, double y, uint32_t button) {
    if (button != kOverlayLeftButton) return false;
    const int index = buttonAt(x, y);
    if (index < 0) return false;
    pressed_ = index;
    requestRedraw();
    return true;
}

void RecorderWidget::contentRelease(double x, double y, uint32_t button) {
    if (button != kOverlayLeftButton || pressed_ < 0) return;
    const int index = pressed_;
    pressed_ = -1;
    requestRedraw();
    if (buttonAt(x, y) == index) activate(index);
}

void RecorderWidget::contentCancel() {
    pressed_ = -1;
    hovered_ = -1;
    requestRedraw();
}

std::optional<OverlayToolTip> RecorderWidget::contentToolTip() const {
    if (hovered_ < 0 || hovered_ > 3) return std::nullopt;
    return OverlayToolTip{kButtons[hovered_].name, layout(frame).buttons[hovered_]};
}

void RecorderWidget::drawContent(cairo_t* cr, const OverlayFrame& frame, bool) {
    const Theme& theme = env_.theme;
    const Layout l = layout(frame);
    // OverlayBackground
    fillRounded(cr, l.background, theme.rounding.windowRounding - kOverlayPadding, theme.m3("m3surfaceContainer"));

    const auto drawButton = [&](int index, const Rect& rect) {
        const Color rest = theme.color("colLayer3");
        contentFx.rippleButton(cr, fxKey(0, static_cast<size_t>(index)), rect, rect.h / 2, rest,
                               hovered_ == index ? theme.color("colLayer3Hover") : rest,
                               theme.color("colLayer3Active"), pressed_ == index, pressX, pressY, theme);
    };
    const Color fg = theme.m3("m3onBackground");
    const TextStyle bigIcon = materialSymbol(theme, 28, 0);
    for (int i = 0; i < 4; ++i) {
        drawButton(i, l.buttons[i]);
        drawText(cr, kButtons[i].symbol, bigIcon, l.buttonIcons[i], fg, HAlign::Center, false);
    }
    drawButton(4, l.folderButton);
    drawText(cr, "animated_images", materialSymbol(theme, kFolderIconSize, 0), l.folderIcon, fg, HAlign::Left, false);
    const std::string text = folderText(env_);
    drawText(cr, text, styledText(theme, text, theme.pixelSize.small), l.folderText, fg, HAlign::Left, false);
}

}  // namespace codenamemeep
