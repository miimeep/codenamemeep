#include "sidebar/imageconv.h"

#include <pango/pangocairo.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif

#include <algorithm>
#include <cmath>
#include <sstream>

#include <linux/input-event-codes.h>

#include "sidebar/converter.h"
#include "ui/image.h"

namespace codenamemeep {

namespace {

using Mode = ImageConverterService::Mode;
using Status = ConvertStatus;

constexpr double kButtonContentHeight = 17;  // TextMetrics("Abc"), rounded up by the RowLayout
constexpr double kButtonHPadding = 12;
constexpr double kButtonVPadding = 8;
constexpr double kButtonHeight = kButtonContentHeight + 2 * kButtonVPadding;
constexpr double kColumnSpacing = 10;
constexpr double kSliderHeight = 45;        // Basic Slider: XS track + 6 px padding
constexpr double kPillHeight = 36;
constexpr double kFieldWidth = 52;
constexpr double kFieldHeight = 24;
constexpr double kComboHeight = 34;
constexpr double kComboLabelWidth = 46;
constexpr double kSwitchWidth = 32;          // 52 * 0.6 and 32 * 0.6, as the RowLayout rounds them
constexpr double kSwitchHeight = 20;
constexpr double kIndicatorSize = 18;
constexpr double kResizeColumnFixed = 190;   // X, Y, Lock, Resize, Cancel rows + 5 gaps of 10
constexpr double kUpscaleColumnFixed = 194;  // 3 combos, TTA, buttons + 6 gaps of 6
constexpr int kBlinkMs = 500;
constexpr int kBlinkStopMs = 10000;
constexpr int kScrollBarHideMs = 450 + 200;  // PauseAnimation + fade
// Flickable wheel step (as the Anime list): v = maximumFlickVelocity / 4.
constexpr double kWheelStep = 875.0 * 875.0 / (2 * 1500.0);
// Above this many pixels a PNG preview goes through ffmpeg: cairo decodes a
// PNG at full size, and a large transient bitmap would raise the heap's
// high-water mark for as long as the sidebar stays open.
constexpr long long kInProcessPngPixels = 1024LL * 1024;

// Return the decoder's freed transient buffers (the file read, a full-size
// PNG) to the system right away.
void trimHeap() {
#ifdef __GLIBC__
    malloc_trim(0);
#endif
}

double roundEdge(double v) {
    return std::floor(v + 0.5);
}

double ceilWidth(double w) {
    return std::ceil(w - 1e-6);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Number of lines of `text` wrapped at `width` (WrapAtWordBoundaryOrAnywhere).
int wrappedLines(const TextMeasurer& m, const std::string& text, const TextStyle& style, double width) {
    PangoLayout* layout = makeWrappedLayout(m.context(), text, style, std::max(1.0, width));
    const int lines = pango_layout_get_line_count(layout);
    g_object_unref(layout);
    return std::max(1, lines);
}

// The size a status row (MaterialLoadingIndicator + wrapped StyledText) asks for.
double statusRowHeight(const TextMeasurer& m, const Theme& theme, const ImageConverterService& s, double width) {
    if (s.status() == Status::Idle) return 0;
    const bool converting = s.status() == Status::Converting;
    const TextStyle style = styledText(theme, s.statusMessage(), theme.pixelSize.small);
    const double textW = width - (converting ? kIndicatorSize + 8 : 0);
    const double textH = wrappedLines(m, s.statusMessage(), style, textW) * m.lineHeight(style);
    return std::max(converting ? kIndicatorSize : 0.0, textH);
}

}  // namespace

// ------------------------------------------------------------------ group buttons

double groupButtonImplicitWidth(const TextMeasurer& m, const Theme& theme, const std::string& icon,
                                const std::string& text) {
    const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.larger, 0);
    const TextStyle textStyle = styledText(theme, text, theme.pixelSize.small);
    return kButtonHPadding * 2 + ceilWidth(qtSymbolWidth(m, icon, iconStyle)) + 4 +
           ceilWidth(m.naturalWidth(text, textStyle));
}

void layoutGroupButton(const TextMeasurer& m, const Theme& theme, GroupButtonGeometry& b) {
    const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.larger, 0);
    const TextStyle textStyle = styledText(theme, b.text, theme.pixelSize.small);
    const double iconW = qtSymbolWidth(m, b.icon, iconStyle);
    const double textW = m.naturalWidth(b.text, textStyle);
    const double iconCell = ceilWidth(iconW);
    const double textCell = ceilWidth(textW);
    // contentItem RowLayout at the padding; cells grow in proportion to
    // their preferred widths, items keep theirs and sit at the cell start.
    const double rowX = b.rect.x + kButtonHPadding;
    const double rowY = b.rect.y + kButtonVPadding;
    const double rowW = b.rect.w - 2 * kButtonHPadding;
    const double factor = std::max(1.0, (rowW - 4) / (iconCell + textCell));
    const double textX = rowX + roundEdge(iconCell * factor + 4);
    const double iconH = m.lineHeight(iconStyle);
    const double textH = m.lineHeight(textStyle);
    const double iconItemY = rowY + roundEdge(kButtonContentHeight / 2);
    b.iconBox = {rowX + qtCenterOffset(iconCell, iconW), iconItemY + qtCenterOffset(0, iconH), iconW, iconH};
    b.textBox = {textX + qtCenterOffset(textCell, textW), rowY + qtCenterOffset(kButtonContentHeight, textH), textW,
                 textH};
}

double layoutGroupFlow(const TextMeasurer& m, const Theme& theme, std::vector<GroupButtonGeometry>& buttons,
                       double width) {
    double fx = 0;
    double fy = 0;
    double height = 0;
    for (GroupButtonGeometry& b : buttons) {
        const double w = groupButtonImplicitWidth(m, theme, b.icon, b.text);
        if (fx > 0 && fx + w > width) {
            fx = 0;
            fy += kButtonHeight + 2;
        }
        b.rect = {fx, fy, w, kButtonHeight};
        layoutGroupButton(m, theme, b);
        fx += w + 2;
        height = fy + kButtonHeight;
    }
    // onYChanged: leftmost/rightmost follow the Flow's rows.
    for (size_t i = 0; i < buttons.size(); ++i) {
        buttons[i].leftmost = i == 0 || buttons[i - 1].rect.y != buttons[i].rect.y;
        buttons[i].rightmost = i + 1 == buttons.size() || buttons[i + 1].rect.y != buttons[i].rect.y;
    }
    return height;
}

// ------------------------------------------------------------------ view

ImageConverterView::ImageConverterView(Env env, std::function<void()> redraw)
    : env_(env), redraw_(std::move(redraw)) {}

ImageConverterView::~ImageConverterView() {
    // The size field loses activeFocus with the window.
    setWindowFocused(false);
    dropPreview();
}

void ImageConverterView::setSlot(const Rect& slot, int scale) {
    slot_ = slot;
    scale_ = scale;
}

void ImageConverterView::redraw() {
    if (redraw_) redraw_();
}

ImageConvLayout ImageConverterView::layout() const {
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    const ImageConverterService& s = env_.service;
    ImageConvLayout l;
    l.slot = slot_;
    l.scrollBar = {slot_.right() - 10, slot_.y, 10, slot_.h};

    const TextStyle smaller = styledText(theme, "", theme.pixelSize.smaller);
    const TextStyle small = styledText(theme, "", theme.pixelSize.small);
    const double labelH = m.lineHeight(smaller);
    const double smallH = m.lineHeight(small);
    const double colW = slot_.w - 16;
    const double viewH = slot_.h - 16;

    const Mode mode = s.mode();
    l.convert = mode == Mode::Convert;
    l.dropArea = mode != Mode::Convert && !s.imLoaded();
    l.resizeLoaded = mode == Mode::Resize && s.imLoaded();
    l.upscaleLoaded = mode == Mode::Upscale && s.imLoaded();

    // Format flow (convert mode).
    for (const ImageOption& o : imageFormatOptions()) {
        GroupButtonGeometry b;
        b.value = o.value;
        b.text = o.displayName;
        b.icon = o.icon;
        l.formats.push_back(b);
    }
    const double flowH = l.convert ? layoutGroupFlow(m, theme, l.formats, colW) : 0;
    l.delayRow = l.convert && s.selectedFormat() == "gif";
    const double convertColH = smallH + 8 + flowH + (l.delayRow ? 8 + kSliderHeight : 0);

    // Content box widths for the loaded modes.
    const double rowContentW = colW - 10;
    const double resizeLeftW = roundEdge(std::min(180.0, 160 * rowContentW / 330));
    const double upscaleLeftW = roundEdge(std::clamp(200 * rowContentW / 370, 185.0, 210.0));
    const double resizeStatusH = l.resizeLoaded ? statusRowHeight(m, theme, s, resizeLeftW) : 0;
    const double upscaleStatusH = l.upscaleLoaded ? statusRowHeight(m, theme, s, upscaleLeftW) : 0;

    // Implicit height of the ColumnLayout.
    double implicit = labelH + kColumnSpacing + kButtonHeight + kColumnSpacing;
    if (l.convert) implicit += kDropZoneHeight + kColumnSpacing + convertColH;
    else if (l.dropArea) implicit += kDropZoneHeight;  // Layout.minimumHeight
    else if (l.resizeLoaded) implicit += kResizeColumnFixed + resizeStatusH;
    else if (l.upscaleLoaded) implicit += std::max(kUpscaleColumnFixed + upscaleStatusH, labelH + 6);
    const double colH = std::max(implicit, viewH);
    l.contentHeight = colH + 16;
    l.scrollable = l.contentHeight > slot_.h;
    l.contentY = std::clamp(contentY_, 0.0, std::max(0.0, l.contentHeight - slot_.h));
    l.column = {slot_.x + 8, slot_.y + 8 - l.contentY, colW, colH};
    const double x0 = l.column.x;
    const double top = l.column.y;

    // Mode buttons: a RowLayout (spacing 8) of fillWidth buttons that grow in
    // proportion to their implicit widths.
    static const char* const kModeText[] = {"Convert", "Upscale", "Resize"};
    static const char* const kModeIcon[] = {"image", "zoom_in", "aspect_ratio"};
    double implicitTotal = 0;
    double implicitW[3];
    for (int i = 0; i < 3; ++i) {
        implicitW[i] = groupButtonImplicitWidth(m, theme, kModeIcon[i], kModeText[i]);
        implicitTotal += implicitW[i];
    }
    const double modeFactor = std::max(1.0, (colW - 16) / implicitTotal);

    double rowY = 0;
    double contentTop = 0;
    if (l.convert) {
        const std::vector<double> ys =
            distributeColumn({labelH, kButtonHeight, kDropZoneHeight, convertColH}, top, colH, kColumnSpacing);
        l.formatLabel = {x0, ys[0], colW, labelH};
        rowY = ys[1];
        l.dropZone = {x0, ys[2], colW, kDropZoneHeight};
        const double ctop = ys[3];
        l.convertLabel = {x0, ctop, ceilWidth(m.naturalWidth("Convert to:", small)), smallH};
        l.flow = {x0, ctop + smallH + 8, colW, flowH};
        for (GroupButtonGeometry& b : l.formats) {
            for (Rect* r : {&b.rect, &b.iconBox, &b.textBox}) {
                r->x += l.flow.x;
                r->y += l.flow.y;
            }
        }
        if (l.delayRow) {
            const double dy = l.flow.bottom() + 8;
            const double textY = dy + roundEdge((kSliderHeight - smallH) / 2);
            const double labelW = ceilWidth(m.naturalWidth("Delay:", small));
            l.delayLabel = {x0, textY, labelW, smallH};
            l.slider = {x0 + labelW + 8, dy, colW - labelW - 40 - 16, kSliderHeight};
            l.delayValue = {l.slider.right() + 8, textY, 40, smallH};
        }
    } else {
        l.formatLabel = {x0, top, colW, labelH};
        rowY = top + labelH + kColumnSpacing;
        contentTop = rowY + kButtonHeight + kColumnSpacing;
    }
    double cellStart = 0;
    for (int i = 0; i < 3; ++i) {
        const double cellEnd = cellStart + implicitW[i] * modeFactor;
        GroupButtonGeometry& b = l.modes[i];
        b.rect = {x0 + roundEdge(cellStart), rowY, roundEdge(cellEnd) - roundEdge(cellStart), kButtonHeight};
        b.text = kModeText[i];
        b.icon = kModeIcon[i];
        b.leftmost = i == 0;
        b.rightmost = i == 2;
        layoutGroupButton(m, theme, b);
        cellStart = cellEnd + 8;
    }
    if (l.convert) return l;

    const double H = colH - (contentTop - top);
    if (l.dropArea) {
        l.dropZone = {x0, contentTop, colW, H};
        return l;
    }

    if (l.resizeLoaded) {
        const double leftW = resizeLeftW;
        const double columnH = kResizeColumnFixed + resizeStatusH;
        const double y0 = contentTop + (H > columnH ? roundEdge((H - columnH) / 2) : 0);
        const double xW = ceilWidth(m.naturalWidth("X", small));
        const double yW = ceilWidth(m.naturalWidth("Y", small));
        const double pxW = ceilWidth(m.naturalWidth("px", small));
        const double labelOffset = roundEdge((kFieldHeight - smallH) / 2);
        l.xLabel = {x0, y0 + labelOffset, xW, smallH};
        l.xField = {x0 + xW + 6, y0, kFieldWidth, kFieldHeight};
        l.xPx = {l.xField.right() + 6, y0 + labelOffset, pxW, smallH};
        const double y1 = y0 + kFieldHeight + 10;
        l.yLabel = {x0, y1 + labelOffset, yW, smallH};
        l.yField = {x0 + yW + 6, y1, kFieldWidth, kFieldHeight};
        l.yPx = {l.yField.right() + 6, y1 + labelOffset, pxW, smallH};
        const TextStyle lockText = styledText(theme, "Lock", theme.pixelSize.smaller);
        const double lockW = ceilWidth(qtSymbolWidth(m, "check_box", materialSymbol(theme, 16, 0))) + 4 +
                             ceilWidth(m.naturalWidth("Lock", lockText));
        const double y2 = y1 + kFieldHeight + 10;
        l.lockItem = {x0 + roundEdge((leftW - lockW) / 2), y2, lockW, 20};
        l.resizeButton = {x0, y2 + 20 + 10, leftW, kPillHeight};
        l.cancelButton = {x0, l.resizeButton.bottom() + 10, leftW, kPillHeight};
        l.statusRow = {x0, l.cancelButton.bottom() + 10, leftW, resizeStatusH};

        l.previewRect = {x0 + leftW + 10, contentTop, colW - leftW - 10, H};
        l.previewText = {l.previewRect.x + 6, l.previewRect.y + 6, 0, labelH};
        const Rect stage{l.previewRect.x + 6, l.previewRect.y + 6, l.previewRect.w - 12, l.previewRect.h - 12};
        const double r = s.tmpY() > 0 ? static_cast<double>(s.tmpX()) / s.tmpY() : 1;
        const double w = std::min(stage.w, stage.h * r);
        const double h = std::min(stage.h, stage.w / r);
        l.ratioBox = {stage.x + qtCenterOffset(stage.w, w), stage.y + qtCenterOffset(stage.h, h), w, h};
        return l;
    }

    // Upscale, loaded.
    const double leftW = upscaleLeftW;
    for (int i = 0; i < 3; ++i) {
        const double y = contentTop + i * (kComboHeight + 6);
        l.comboLabels[i] = {x0, y + roundEdge((kComboHeight - smallH) / 2), kComboLabelWidth, smallH};
        l.combos[i] = {x0 + kComboLabelWidth + 8, y, leftW - kComboLabelWidth - 8, kComboHeight};
    }
    const double ttaY = contentTop + 3 * (kComboHeight + 6);
    l.ttaLabel = {x0, ttaY + roundEdge((kSwitchHeight - smallH) / 2), kComboLabelWidth, smallH};
    l.ttaSwitch = {x0 + leftW - kSwitchWidth, ttaY, kSwitchWidth, kSwitchHeight};
    l.ttaText = {x0 + kComboLabelWidth + 8, ttaY + roundEdge((kSwitchHeight - labelH) / 2),
                 leftW - kComboLabelWidth - kSwitchWidth - 16, labelH};
    // The spacer Item and the status RowLayout share the spare height,
    // evening out their sizes.
    const double spare = std::max(0.0, H - kUpscaleColumnFixed);
    const double statusH = std::max(upscaleStatusH, spare / 2);
    const double spacerH = std::max(0.0, spare - statusH);
    const double spacerY = ttaY + kSwitchHeight + 6;
    const double buttonsY = roundEdge(spacerY + spacerH) + 6;
    l.upscaleButton = {x0, buttonsY, leftW - kPillHeight - 8, kPillHeight};
    l.upscaleCancel = {x0 + leftW - kPillHeight, buttonsY, kPillHeight, kPillHeight};
    const double statusY = buttonsY + kPillHeight + 6;
    l.statusRow = {x0, statusY, leftW, roundEdge(contentTop + std::max(H, kUpscaleColumnFixed + upscaleStatusH)) -
                                            statusY};

    const double rx = x0 + leftW + 10;
    const double rw = colW - leftW - 10;
    l.infoText = {rx, contentTop, rw, labelH};
    const Rect stage{rx, contentTop + labelH + 6, rw, std::max(0.0, H - labelH - 6)};
    const double r = s.origY() > 0 ? static_cast<double>(s.origX()) / s.origY() : 1;
    const double fw = std::max(1.0, std::min(stage.w, stage.h * r));
    const double fh = std::max(1.0, std::min(stage.h, stage.w / r));
    l.frame = {stage.x + qtCenterOffset(stage.w, fw), stage.y + qtCenterOffset(stage.h, fh), fw, fh};
    return l;
}

// ------------------------------------------------------------------ combo boxes

ImageConverterView::ComboModel ImageConverterView::comboModel(int combo) const {
    const ImageConverterService& s = env_.service;
    ComboModel model;
    if (combo == 0 || combo == 2) {
        const std::vector<ImageOption>& options = combo == 0 ? upscaleModelOptions() : upscaleFormatOptions();
        const std::string& value = combo == 0 ? s.upscaleModel() : s.upscaleFormat();
        for (size_t i = 0; i < options.size(); ++i) {
            model.texts.push_back(options[i].displayName);
            model.icons.push_back(options[i].icon);
            if (options[i].value == value) model.current = static_cast<int>(i);
        }
    } else {
        const std::vector<UpscaleScaleOption> options = s.upscaleScaleChoices();
        for (size_t i = 0; i < options.size(); ++i) {
            model.texts.push_back(options[i].displayName);
            model.icons.push_back(options[i].icon);
            if (options[i].value == s.upscaleScale()) model.current = static_cast<int>(i);
        }
    }
    return model;
}

void ImageConverterView::activateCombo(int combo, int index) {
    ImageConverterService& s = env_.service;
    if (index < 0) return;
    if (combo == 0 && static_cast<size_t>(index) < upscaleModelOptions().size()) {
        s.setUpscaleModel(upscaleModelOptions()[index].value);
    } else if (combo == 1) {
        const std::vector<UpscaleScaleOption> options = s.upscaleScaleChoices();
        if (static_cast<size_t>(index) < options.size()) s.setUpscaleScale(options[index].value);
    } else if (combo == 2 && static_cast<size_t>(index) < upscaleFormatOptions().size()) {
        s.setUpscaleFormat(upscaleFormatOptions()[index].value);
    }
}

Rect ImageConverterView::popupRect(const ImageConvLayout& l) const {
    if (popup_ < 0 || !l.upscaleLoaded) return {};
    const Rect& combo = l.combos[popup_];
    const size_t n = comboModel(popup_).texts.size();
    const double listH = n * kComboItemHeight + (n > 0 ? (n - 1) * 2.0 : 0.0);
    return {combo.x, combo.bottom() + 4, combo.w, std::min(listH + 16, 300.0)};
}

Rect ImageConverterView::popupItemRect(const Rect& popup, size_t index) const {
    return {popup.x + 8, popup.y + 8 + index * (kComboItemHeight + 2), popup.w - 16, kComboItemHeight};
}

void ImageConverterView::openPopup(int combo) {
    popup_ = (combo >= 0 && combo < 3 && layout().upscaleLoaded) ? combo : -1;
    redraw();
}

// ------------------------------------------------------------------ hit testing

ImageConverterView::Hit ImageConverterView::hitTest(double x, double y) const {
    const ImageConvLayout l = layout();
    if (popup_ >= 0) {
        const Rect popup = popupRect(l);
        if (popup.contains(x, y)) {
            const size_t n = comboModel(popup_).texts.size();
            for (size_t i = 0; i < n; ++i) {
                if (popupItemRect(popup, i).contains(x, y)) return {HitKind::PopupItem, i};
            }
            return {HitKind::Popup, 0};
        }
    }
    if (!slot_.contains(x, y)) return {};
    if (l.scrollable && l.scrollBar.contains(x, y)) return {HitKind::ScrollBar, 0};
    for (size_t i = 0; i < 3; ++i) {
        if (l.modes[i].rect.contains(x, y)) return {HitKind::Mode, i};
    }
    const ImageConverterService& s = env_.service;
    if (l.convert) {
        for (size_t i = 0; i < l.formats.size(); ++i) {
            if (l.formats[i].rect.contains(x, y)) return {HitKind::Format, i};
        }
        if (l.dropZone.contains(x, y)) return {HitKind::DropZone, 0};
        if (l.delayRow && l.slider.contains(x, y)) return {HitKind::Slider, 0};
    } else if (l.dropArea) {
        // The upscale MouseArea is enabled only with Real-ESRGAN and while idle.
        const bool enabled = s.mode() != Mode::Upscale ||
                             (s.upscaleProbePassed() && s.status() != Status::Converting);
        if (enabled && l.dropZone.contains(x, y)) return {HitKind::DropZone, 0};
    } else if (l.resizeLoaded) {
        if (l.xField.contains(x, y)) return {HitKind::XField, 0};
        if (l.yField.contains(x, y)) return {HitKind::YField, 0};
        if (l.lockItem.contains(x, y)) return {HitKind::Lock, 0};
        if (l.resizeButton.contains(x, y)) return {HitKind::ResizeButton, 0};
        if (l.cancelButton.contains(x, y)) return {HitKind::CancelButton, 0};
    } else if (l.upscaleLoaded) {
        for (size_t i = 0; i < 3; ++i) {
            if (l.combos[i].contains(x, y)) return {HitKind::Combo, i};
        }
        if (l.ttaSwitch.contains(x, y)) return {HitKind::Switch, 0};
        if (l.upscaleButton.contains(x, y)) return {HitKind::UpscaleButton, 0};
        if (l.upscaleCancel.contains(x, y)) return {HitKind::UpscaleCancel, 0};
    }
    return {};
}

// ------------------------------------------------------------------ focus

void ImageConverterView::setFocusedField(int axis) {
    if (axis == focusedField_) return;
    // onEditingFinished: if (root.mode === "resize") root.commitDim(axis)
    if (focusedField_ && windowFocused_ && env_.service.mode() == Mode::Resize) {
        env_.service.commitDim(static_cast<char>(focusedField_));
    }
    focusedField_ = axis;
    if (axis) {
        cursorText_ = env_.service.fieldText(static_cast<char>(axis));
        cursor_ = cursorText_.size();
        resetBlink();
    }
    redraw();
}

void ImageConverterView::focusField(char axis) {
    setFocusedField(axis);
}

void ImageConverterView::setWindowFocused(bool focused) {
    if (focused == windowFocused_) return;
    if (!focused && focusedField_ && env_.service.mode() == Mode::Resize && layout().resizeLoaded) {
        env_.service.commitDim(static_cast<char>(focusedField_));
    }
    windowFocused_ = focused;
    if (focused) resetBlink();
}

void ImageConverterView::resetBlink() {
    blinkStart_ = Clock::now();
    cursorVisible_ = true;
}

// ------------------------------------------------------------------ pointer

void ImageConverterView::pointerMotion(double x, double y) {
    const Hit before = pointerInside_ ? hitTest(pointerX_, pointerY_) : Hit{};
    pointerInside_ = true;
    pointerX_ = x;
    pointerY_ = y;
    if (sliderDragging_) {
        setSliderFromX(x, layout().slider);
        return;
    }
    if (scrollDragging_) {
        const ImageConvLayout l = layout();
        const double track = l.scrollBar.h - 4;
        const double ratio = slot_.h / l.contentHeight;
        const double handleY = y - scrollGrab_ - (l.scrollBar.y + 2);
        scrollTo(handleY / (track * (1 - ratio)) * (l.contentHeight - slot_.h));
        showScrollBar();
        return;
    }
    const Hit now = hitTest(x, y);
    if (now.kind == HitKind::ScrollBar || before.kind == HitKind::ScrollBar) showScrollBar();
    if (!(now == before)) redraw();
}

void ImageConverterView::pointerLeave() {
    pointerInside_ = false;
    pointerX_ = pointerY_ = -1;
    redraw();
}

void ImageConverterView::setSliderFromX(double x, const Rect& slider) {
    // Slider.position from the press point (leftPadding 4, handle 3 wide).
    const double handleW = 1.5;  // pressed
    const double available = slider.w - 8 - handleW;
    const double pos = std::clamp((x - slider.x - 4 - handleW / 2) / std::max(1.0, available), 0.0, 1.0);
    env_.service.moveDelaySlider(1 + pos * 99);  // onMoved
    redraw();
}

bool ImageConverterView::pointerButton(double x, double y, uint32_t button, bool pressed) {
    if (button != BTN_LEFT) return false;
    if (pressed) {
        Hit hit = hitTest(x, y);
        if (popup_ >= 0 && hit.kind != HitKind::PopupItem && hit.kind != HitKind::Popup) {
            // CloseOnPressOutsideParent; a press on the ComboBox itself closes it too.
            const bool ownCombo = hit.kind == HitKind::Combo && static_cast<int>(hit.index) == popup_;
            popup_ = -1;
            redraw();
            if (ownCombo) {
                pressed_ = {};
                return true;
            }
        }
        // Controls (Button, ComboBox, Switch, Slider) take focus on press;
        // MouseAreas leave it where it is.
        switch (hit.kind) {
            case HitKind::Mode:
            case HitKind::Format:
            case HitKind::Slider:
            case HitKind::ResizeButton:
            case HitKind::CancelButton:
            case HitKind::Combo:
            case HitKind::Switch:
            case HitKind::UpscaleButton:
            case HitKind::UpscaleCancel:
                setFocusedField(0);
                break;
            case HitKind::XField:
            case HitKind::YField: {
                const char axis = hit.kind == HitKind::XField ? 'x' : 'y';
                setFocusedField(axis);
                // Caret at the press point.
                const ImageConvLayout l = layout();
                const Rect field = axis == 'x' ? l.xField : l.yField;
                const std::string& text = env_.service.fieldText(axis);
                const TextStyle style = styledText(env_.theme, text, env_.theme.pixelSize.small);
                PangoLayout* pl = makeLayout(env_.measurer.context(), text, style);
                int index = 0;
                int trailing = 0;
                pango_layout_xy_to_index(pl, static_cast<int>((x - field.x - 6) * PANGO_SCALE), 0, &index,
                                         &trailing);
                const char* base = pango_layout_get_text(pl);
                const char* at = base + index;
                for (; trailing > 0 && *at; --trailing) at = g_utf8_next_char(at);
                cursor_ = static_cast<size_t>(at - base);
                cursorText_ = text;
                g_object_unref(pl);
                resetBlink();
                break;
            }
            default:
                break;
        }
        pressed_ = hit;
        if (hit.kind == HitKind::Slider) {
            sliderDragging_ = true;
            setSliderFromX(x, layout().slider);
        } else if (hit.kind == HitKind::ScrollBar) {
            const ImageConvLayout l = layout();
            const double track = l.scrollBar.h - 4;
            const double ratio = slot_.h / l.contentHeight;
            const double handleY = l.scrollBar.y + 2 + track * (1 - ratio) * (l.contentY / (l.contentHeight - slot_.h));
            const double handleH = track * ratio;
            if (y >= handleY && y < handleY + handleH) {
                scrollDragging_ = true;
                scrollGrab_ = y - handleY;
            } else {
                // A press on the track pages towards it.
                scrollTo(l.contentY + (y < handleY ? -slot_.h : slot_.h) * ratio);
            }
            showScrollBar();
        }
        redraw();
        return hit.kind != HitKind::None || slot_.contains(x, y);
    }
    const Hit was = pressed_;
    pressed_ = {};
    const bool wasSlider = sliderDragging_;
    sliderDragging_ = false;
    scrollDragging_ = false;
    if (wasSlider) {
        redraw();
        return true;
    }
    if (was.kind != HitKind::None && hitTest(x, y) == was) clickAt(was);
    redraw();
    return was.kind != HitKind::None;
}

void ImageConverterView::clickAt(const Hit& hit) {
    ImageConverterService& s = env_.service;
    switch (hit.kind) {
        case HitKind::Mode:
            s.setMode(hit.index == 0 ? Mode::Convert : hit.index == 1 ? Mode::Upscale : Mode::Resize);
            contentY_ = 0;
            break;
        case HitKind::Format: {
            const std::vector<ImageOption>& options = imageFormatOptions();
            if (hit.index < options.size()) s.selectFormat(options[hit.index].value);
            break;
        }
        case HitKind::DropZone:
            s.openFileDialog();
            break;
        case HitKind::Lock:
            s.toggleLock();
            break;
        case HitKind::ResizeButton:
            s.startResize();
            break;
        case HitKind::CancelButton:
            s.cancelResize();
            break;
        case HitKind::Combo:
            popup_ = popup_ == static_cast<int>(hit.index) ? -1 : static_cast<int>(hit.index);
            break;
        case HitKind::PopupItem:
            activateCombo(popup_, static_cast<int>(hit.index));
            popup_ = -1;
            break;
        case HitKind::Switch:
            s.setUpscaleTta(!s.upscaleTta());
            break;
        case HitKind::UpscaleButton:
            if (s.upscaleProbePassed() && !s.upscaleActive()) s.startUpscale();
            break;
        case HitKind::UpscaleCancel:
            if (s.upscaleActive()) s.cancelUpscale();
            break;
        default:
            break;
    }
}

void ImageConverterView::scrollTo(double y) {
    const ImageConvLayout l = layout();
    const double next = std::clamp(y, 0.0, std::max(0.0, l.contentHeight - slot_.h));
    if (next == contentY_) return;
    contentY_ = next;
    redraw();
}

void ImageConverterView::showScrollBar() {
    scrollShown_ = true;
    scrollShownAt_ = Clock::now();
    redraw();
}

void ImageConverterView::scroll(double, double dy, bool wheel) {
    if (dy == 0 || !slot_.contains(pointerX_, pointerY_)) return;
    const ImageConvLayout l = layout();
    if (!l.scrollable) return;
    scrollTo(l.contentY + (wheel ? dy * kWheelStep : dy));
    showScrollBar();
}

// ------------------------------------------------------------------ keys

bool ImageConverterView::key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) {
    if (!focusedField_ || !windowFocused_) return false;
    if (!layout().resizeLoaded) {
        focusedField_ = 0;  // the field became invisible: it lost activeFocus
        return false;
    }
    ImageConverterService& s = env_.service;
    const char axis = static_cast<char>(focusedField_);
    switch (keysym) {
        case XKB_KEY_Return:
        case XKB_KEY_KP_Enter:
            s.commitDim(axis);  // onAccepted (onEditingFinished commits the same text)
            cursorText_ = s.fieldText(axis);
            cursor_ = std::min(cursor_, cursorText_.size());
            resetBlink();
            redraw();
            return true;
        case XKB_KEY_Tab:
        case XKB_KEY_ISO_Left_Tab:
            setFocusedField(axis == 'x' ? 'y' : 'x');
            return true;
        default:
            break;
    }
    TextEdit edit;
    const std::string& current = s.fieldText(axis);
    if (current != cursorText_) cursor_ = current.size();  // text = …: caret to the end
    edit.setText(current);
    edit.setCursor(cursor_);
    bool handled = true;
    switch (keysym) {
        case XKB_KEY_BackSpace: mods.ctrl ? edit.deleteWordBackward() : edit.backspace(); break;
        case XKB_KEY_Delete:
        case XKB_KEY_KP_Delete: mods.ctrl ? edit.deleteWordForward() : edit.deleteForward(); break;
        case XKB_KEY_Left:
        case XKB_KEY_KP_Left: mods.ctrl ? edit.moveWordLeft() : edit.moveLeft(); break;
        case XKB_KEY_Right:
        case XKB_KEY_KP_Right: mods.ctrl ? edit.moveWordRight() : edit.moveRight(); break;
        case XKB_KEY_Home:
        case XKB_KEY_KP_Home: edit.setCursor(0); break;
        case XKB_KEY_End:
        case XKB_KEY_KP_End: edit.setCursor(edit.text().size()); break;
        default:
            if (!mods.ctrl && !mods.alt && !utf8.empty() && static_cast<unsigned char>(utf8[0]) >= 0x20 &&
                utf8[0] != 0x7f) {
                edit.insert(utf8);
            } else {
                handled = false;
            }
            break;
    }
    if (!handled) return false;
    cursor_ = edit.cursor();
    if (edit.text() != current) s.editField(axis, edit.text());  // onTextEdited
    cursorText_ = s.fieldText(axis);
    cursor_ = std::min(cursor_, cursorText_.size());
    resetBlink();
    redraw();
    return true;
}

// ------------------------------------------------------------------ drag and drop

bool ImageConverterView::dragMotion(double x, double y, bool hasUriList) {
    const ImageConvLayout l = layout();
    ImageConverterService& s = env_.service;
    // The upscale DropArea is enabled only when Real-ESRGAN was found.
    const bool enabled = (l.convert || l.dropArea) && (s.mode() != Mode::Upscale || s.upscaleProbePassed());
    const bool inside = hasUriList && enabled && slot_.contains(x, y) && l.dropZone.contains(x, y);
    if (inside && !dragInside_) s.dragEntered();
    if (!inside && dragInside_) s.dragExited();
    dragInside_ = inside;
    return inside;
}

void ImageConverterView::dragLeave() {
    if (dragInside_) env_.service.dragExited();
    dragInside_ = false;
}

void ImageConverterView::drop(const std::vector<std::string>& urls) {
    dragInside_ = false;
    if (urls.empty()) env_.service.dropFailed();
    else env_.service.enqueueUrls(urls);
}

// ------------------------------------------------------------------ timers

bool ImageConverterView::animating() const {
    return env_.service.status() == Status::Converting;
}

int ImageConverterView::timeoutMs(Clock::time_point now) const {
    int timeout = -1;
    const auto consider = [&](Clock::time_point due) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(due - now).count();
        const int value = static_cast<int>(std::max<long long>(0, ms) + 1);
        if (timeout < 0 || value < timeout) timeout = value;
    };
    if (focusedField_ && windowFocused_) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - blinkStart_).count();
        if (elapsed < kBlinkStopMs) consider(blinkStart_ + std::chrono::milliseconds((elapsed / kBlinkMs + 1) * kBlinkMs));
    }
    if (scrollShown_) consider(scrollShownAt_ + std::chrono::milliseconds(kScrollBarHideMs));
    return timeout;
}

void ImageConverterView::tick(Clock::time_point now) {
    if (focusedField_ && windowFocused_) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - blinkStart_).count();
        const bool visible = elapsed >= kBlinkStopMs || (elapsed / kBlinkMs) % 2 == 0;
        if (visible != cursorVisible_) {
            cursorVisible_ = visible;
            redraw();
        }
    }
    if (scrollShown_ && now >= scrollShownAt_ + std::chrono::milliseconds(kScrollBarHideMs)) {
        // ScrollBar.active: hovered or pressed keeps it shown.
        const bool hovered = pointerInside_ && hitTest(pointerX_, pointerY_).kind == HitKind::ScrollBar;
        if (hovered || scrollDragging_) {
            scrollShownAt_ = now;
        } else {
            scrollShown_ = false;
            redraw();
        }
    }
}

// ------------------------------------------------------------------ preview decoding

void ImageConverterView::dropPreview() {
    if (preview_) cairo_surface_destroy(preview_);
    preview_ = nullptr;
    previewPath_.clear();
    previewW_ = previewH_ = 0;
    previewFailed_ = false;
    if (decoder_.running()) decoder_.terminate();
}

void ImageConverterView::ensurePreview(const ImageConvLayout& l) {
    const ImageConverterService& s = env_.service;
    const std::string& path = s.previewSource();
    Rect box;
    if (l.resizeLoaded) box = {0, 0, l.previewRect.w - 12, l.previewRect.h - 12};
    else if (l.upscaleLoaded) box = l.frame;
    if (path.empty() || box.w < 1 || box.h < 1) {
        if (preview_ || decoder_.running() || !previewPath_.empty()) dropPreview();
        return;
    }
    // The image at its on-screen size (aspect kept; the resize preview
    // stretches it into the chosen ratio).
    int w = 0;
    int h = 0;
    fitImageSize(s.origX(), s.origY(), static_cast<int>(std::ceil(box.w * scale_)),
                 static_cast<int>(std::ceil(box.h * scale_)), w, h);
    if (path == previewPath_ && w == previewW_ && h == previewH_ && (preview_ || previewFailed_ || decoder_.running())) {
        return;
    }
    dropPreview();
    previewPath_ = path;
    previewW_ = w;
    previewH_ = h;
    const std::string ext = lower(lastDotSuffix(path));
    const bool inProcess = ext == "jpg" || ext == "jpeg" || ext == "webp" ||
                           (ext == "png" && static_cast<long long>(s.origX()) * s.origY() <= kInProcessPngPixels);
    if (inProcess) {
        preview_ = decodeImageFile(path, w, h);
        trimHeap();
        if (preview_) return;
    }
    // Everything else (and files the in-process decoders refuse): one frame
    // scaled by ffmpeg, PNG on stdout.
    decoder_.start({"ffmpeg", "-v", "error", "-nostdin", "-i", path, "-frames:v", "1", "-vf",
                    "scale=" + std::to_string(w) + ":" + std::to_string(h), "-f", "image2pipe", "-c:v", "png", "-"},
                   true);
}

void ImageConverterView::appendPollFds(std::vector<pollfd>& fds) const {
    decoder_.appendPollFds(fds);
}

void ImageConverterView::dispatch(const std::vector<pollfd>& fds, size_t index) {
    if (!decoder_.dispatch(fds, index)) return;
    {
        const int code = decoder_.exitCode();
        const std::string out = decoder_.takeOutput();
        if (code == 0 && !out.empty()) {
            const std::vector<unsigned char> bytes(out.begin(), out.end());
            preview_ = decodeImageBytes(bytes, previewW_, previewH_);
        }
    }
    trimHeap();
    previewFailed_ = preview_ == nullptr;
    redraw();
}

// ------------------------------------------------------------------ summary

std::string ImageConverterView::summary() const {
    const ImageConvLayout l = layout();
    const ImageConverterService& s = env_.service;
    static const char* const kStatus[] = {"idle", "hover", "converting", "done", "error"};
    static const char* const kMode[] = {"convert", "upscale", "resize"};
    std::ostringstream out;
    out << "image mode=" << kMode[static_cast<int>(s.mode())] << " status=" << kStatus[static_cast<int>(s.status())]
        << " message=" << s.statusMessage() << "\n"
        << "image format=" << s.selectedFormat() << " delay=" << s.gifDelay() << " loaded=" << s.imLoaded()
        << " orig=" << s.origX() << "x" << s.origY() << " target=" << s.targetX() << "x" << s.targetY()
        << " tmp=" << s.tmpX() << "x" << s.tmpY() << " lock=" << s.lockAspect() << " fields=" << s.fieldText('x')
        << "," << s.fieldText('y') << " focus=" << (focusedField_ ? static_cast<char>(focusedField_) : '-') << "\n"
        << "image upscale model=" << s.upscaleModel() << " scale=" << s.upscaleScale()
        << " format=" << s.upscaleFormat() << " tta=" << s.upscaleTta() << " probe=" << s.upscaleProbePassed()
        << " active=" << s.upscaleActive() << " busy=" << s.busy() << " dialog=" << s.fileDialogActive()
        << " popup=" << popup_ << " preview=" << (preview_ ? cairo_image_surface_get_width(preview_) : 0) << "x"
        << (preview_ ? cairo_image_surface_get_height(preview_) : 0) << "\n"
        << "image contentH=" << l.contentHeight << " contentY=" << l.contentY << " scrollable=" << l.scrollable << "\n";
    const auto rect = [&out](const char* name, const Rect& r) {
        out << "image " << name << "=" << r.x << "," << r.y << " " << r.w << "x" << r.h << "\n";
    };
    rect("label", l.formatLabel);
    for (const GroupButtonGeometry& b : l.modes) rect(b.text.c_str(), b.rect);
    if (l.convert || l.dropArea) rect("dropZone", l.dropZone);
    if (l.convert) {
        rect("convertLabel", l.convertLabel);
        rect("flow", l.flow);
        if (l.delayRow) rect("slider", l.slider);
    }
    if (l.resizeLoaded) {
        rect("xField", l.xField);
        rect("yField", l.yField);
        rect("lock", l.lockItem);
        rect("resize", l.resizeButton);
        rect("cancel", l.cancelButton);
        rect("status", l.statusRow);
        rect("preview", l.previewRect);
        rect("ratioBox", l.ratioBox);
    }
    if (l.upscaleLoaded) {
        for (int i = 0; i < 3; ++i) rect("combo", l.combos[i]);
        rect("switch", l.ttaSwitch);
        rect("upscale", l.upscaleButton);
        rect("upscaleCancel", l.upscaleCancel);
        rect("status", l.statusRow);
        rect("frame", l.frame);
        if (popup_ >= 0) rect("popup", popupRect(l));
    }
    return out.str();
}

}  // namespace codenamemeep
