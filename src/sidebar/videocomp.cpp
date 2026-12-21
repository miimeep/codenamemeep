#include "sidebar/videocomp.h"

#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cmath>
#include <sstream>

#include <linux/input-event-codes.h>

#include "sidebar/converter.h"
#include "ui/textedit.h"

namespace codenamemeep {

namespace {

using Status = ConvertStatus;

constexpr double kColumnSpacing = 8;
constexpr double kRowSpacing = 8;
constexpr int kBlinkMs = 500;
constexpr int kBlinkStopMs = 10000;

double roundEdge(double v) {
    return std::floor(v + 0.5);
}

double ceilWidth(double w) {
    return std::ceil(w - 1e-6);
}

}  // namespace

VideoCompressorView::VideoCompressorView(Env env, std::function<void()> redraw)
    : env_(env), redraw_(std::move(redraw)) {}

VideoCompressorView::~VideoCompressorView() {
    // The page goes away with the window: the TextInput loses focus first.
    loseFocus();
}

void VideoCompressorView::setSlot(const Rect& slot, int scale) {
    slot_ = slot;
    scale_ = scale;
}

void VideoCompressorView::redraw() {
    if (redraw_) redraw_();
}

VideoCompLayout VideoCompressorView::layout() const {
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    VideoCompLayout l;
    l.slot = slot_;
    l.column = {slot_.x + 4, slot_.y + 4, slot_.w - 8, slot_.h - 8};
    const Rect& c = l.column;

    const TextStyle smaller = styledText(theme, "", theme.pixelSize.smaller);
    const TextStyle small = styledText(theme, "", theme.pixelSize.small);
    const double labelH = m.lineHeight(smaller);
    const double smallH = m.lineHeight(small);

    // Presets on the left (Flow, fillWidth), Cancel on the right.
    l.cancel.icon = "close";
    l.cancel.text = "Cancel";
    l.cancel.leftmost = l.cancel.rightmost = true;
    const double cancelW = groupButtonImplicitWidth(m, theme, l.cancel.icon, l.cancel.text);
    const double flowW = std::max(0.0, c.w - kRowSpacing - cancelW);
    for (const VideoPreset& p : videoPresetOptions()) {
        GroupButtonGeometry b;
        b.value = p.value;
        b.text = p.displayName;
        b.icon = p.icon;
        l.presets.push_back(b);
    }
    const double flowH = layoutGroupFlow(m, theme, l.presets, flowW);
    const double presetRowH = std::max(flowH, kGroupButtonHeight);

    const std::vector<double> ys = distributeColumn(
        {labelH, kDropZoneHeight, smallH, kXsSliderHeight, smallH, presetRowH}, c.y, c.h, kColumnSpacing);
    l.formatLabel = {c.x, ys[0], c.w, labelH};
    l.dropZone = {c.x, ys[1], c.w, kDropZoneHeight};
    const double barW = l.dropZone.w - 48;
    l.progressBar = {l.dropZone.x + qtCenterOffset(l.dropZone.w, barW),
                     l.dropZone.y + qtCenterOffset(l.dropZone.h, 4) - 14, barW, 4};
    l.targetLabel = {c.x, ys[2], ceilWidth(m.naturalWidth("Target size:", small)), smallH};
    l.slider = {c.x, ys[3], std::max(0.0, c.w - kRowSpacing - kSizeSlotWidth), kXsSliderHeight};
    l.sizeSlot = {c.right() - kSizeSlotWidth, ys[3] + roundEdge((kXsSliderHeight - kSizeSlotHeight) / 2),
                  kSizeSlotWidth, kSizeSlotHeight};
    l.presetLabel = {c.x, ys[4], ceilWidth(m.naturalWidth("Preset:", small)), smallH};
    l.presetFlow = {c.x, ys[5] + roundEdge((presetRowH - flowH) / 2), flowW, flowH};
    for (GroupButtonGeometry& b : l.presets) {
        b.rect.x += l.presetFlow.x;
        b.rect.y += l.presetFlow.y;
        layoutGroupButton(m, theme, b);
    }
    l.cancel.rect = {c.right() - cancelW, ys[5] + roundEdge((presetRowH - kGroupButtonHeight) / 2), cancelW,
                     kGroupButtonHeight};
    layoutGroupButton(m, theme, l.cancel);
    return l;
}

VideoCompressorView::Hit VideoCompressorView::hitTest(double x, double y) const {
    if (!slot_.contains(x, y)) return {};
    const VideoCompLayout l = layout();
    const VideoCompressorService& s = env_.service;
    const bool converting = s.status() == Status::Converting;
    for (size_t i = 0; i < l.presets.size(); ++i) {
        if (l.presets[i].rect.contains(x, y)) return {HitKind::Preset, i};
    }
    // Cancel { enabled: dropStatus === "converting" }
    if (l.cancel.rect.contains(x, y)) return converting ? Hit{HitKind::Cancel, 0} : Hit{};
    if (l.slider.contains(x, y)) return {HitKind::Slider, 0};
    if (!s.sizeEditing() && l.sizeSlot.contains(x, y)) return {HitKind::SizeLabel, 0};
    // MouseArea { enabled: dropStatus !== "converting" }
    if (l.dropZone.contains(x, y) && !converting) return {HitKind::DropZone, 0};
    return {};
}

void VideoCompressorView::pointerMotion(double x, double y) {
    const Hit before = pointerInside_ ? hitTest(pointerX_, pointerY_) : Hit{};
    pointerInside_ = true;
    pointerX_ = x;
    pointerY_ = y;
    if (sliderDragging_) {
        env_.service.moveSlider(xsSliderPositionAt(layout().slider, x));
        return;
    }
    if (!(hitTest(x, y) == before)) redraw();
}

void VideoCompressorView::pointerLeave() {
    pointerInside_ = false;
    pointerX_ = pointerY_ = -1;
    redraw();
}

bool VideoCompressorView::pointerButton(double x, double y, uint32_t button, bool pressed) {
    if (button != BTN_LEFT) return false;
    VideoCompressorService& s = env_.service;
    if (pressed) {
        pressed_ = hitTest(x, y);
        if (pressed_.kind == HitKind::None) return slot_.contains(x, y);
        if (pressed_.kind == HitKind::Slider) {
            // Slider: the value jumps to the press point (moved()).
            sliderDragging_ = true;
            s.moveSlider(xsSliderPositionAt(layout().slider, x));
        }
        redraw();
        return true;
    }
    const Hit was = pressed_;
    pressed_ = {};
    if (sliderDragging_) {
        sliderDragging_ = false;
        const double position = xsSliderPositionAt(layout().slider, x);
        if (position != s.sliderPosition()) s.moveSlider(position);
        s.releaseSlider();
        redraw();
        return true;
    }
    if (was.kind == HitKind::None) return false;
    // onClicked: released over the item that took the press.
    if (hitTest(x, y) == was) clickAt(was);
    redraw();
    return true;
}

void VideoCompressorView::clickAt(const Hit& hit) {
    VideoCompressorService& s = env_.service;
    switch (hit.kind) {
        case HitKind::DropZone: s.openFileDialog(); break;
        case HitKind::SizeLabel: openSizeEditor(); break;
        case HitKind::Preset: {
            const std::vector<VideoPreset>& presets = videoPresetOptions();
            if (hit.index < presets.size()) s.selectPreset(presets[hit.index].value);
            break;
        }
        case HitKind::Cancel: s.cancel(); break;
        default: break;
    }
}

void VideoCompressorView::openSizeEditor() {
    // sizeEditText = formatSizeLabel(); sizeEditing = true;
    // forceActiveFocus(); cursorPosition = text.length
    env_.service.beginSizeEdit();
    cursor_ = env_.service.sizeEditText().size();
    resetBlink();
    redraw();
}

void VideoCompressorView::loseFocus() {
    if (env_.service.sizeEditing()) env_.service.commitSize();  // onEditingFinished
}

void VideoCompressorView::setWindowFocused(bool focused) {
    if (focused == windowFocused_) return;
    if (!focused) loseFocus();
    windowFocused_ = focused;
    if (focused) resetBlink();
}

void VideoCompressorView::resetBlink() {
    blinkStart_ = Clock::now();
    cursorVisible_ = true;
}

bool VideoCompressorView::key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) {
    VideoCompressorService& s = env_.service;
    if (!s.sizeEditing() || !windowFocused_) return false;
    switch (keysym) {
        case XKB_KEY_Return:
        case XKB_KEY_KP_Enter:
            s.commitSize();  // onAccepted
            redraw();
            return true;
        case XKB_KEY_Escape:
            s.cancelSize();  // Keys.onEscapePressed
            redraw();
            return true;
        case XKB_KEY_Tab:
        case XKB_KEY_ISO_Left_Tab:
            s.commitSize();  // focus moves to the next item: onEditingFinished
            redraw();
            return true;
        default:
            break;
    }
    TextEdit edit;
    const std::string current = s.sizeEditText();
    edit.setText(current);
    edit.setCursor(std::min(cursor_, current.size()));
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
    if (edit.text() != current) s.editSizeText(edit.text());  // onTextEdited
    resetBlink();
    redraw();
    return true;
}

// ------------------------------------------------------------------ drag and drop

bool VideoCompressorView::dragMotion(double x, double y, bool hasUriList) {
    const bool inside = hasUriList && slot_.contains(x, y) && layout().dropZone.contains(x, y);
    if (inside && !dragInside_) env_.service.dragEntered();
    if (!inside && dragInside_) env_.service.dragExited();
    dragInside_ = inside;
    return inside;
}

void VideoCompressorView::dragLeave() {
    if (dragInside_) env_.service.dragExited();
    dragInside_ = false;
}

void VideoCompressorView::drop(const std::vector<std::string>& urls) {
    dragInside_ = false;
    if (urls.empty()) env_.service.dropFailed();
    else env_.service.enqueueUrls(urls);
}

// ------------------------------------------------------------------ timing

bool VideoCompressorView::animating() const {
    const VideoCompressorService& s = env_.service;
    return (s.status() == Status::Converting && s.progressFraction() <= 0) || fx_.running();
}

int VideoCompressorView::timeoutMs(Clock::time_point now) const {
    if (!env_.service.sizeEditing() || !windowFocused_) return -1;
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - blinkStart_).count();
    if (elapsed >= kBlinkStopMs) return -1;
    const auto next = blinkStart_ + std::chrono::milliseconds((elapsed / kBlinkMs + 1) * kBlinkMs);
    return static_cast<int>(std::max<long long>(0, std::chrono::ceil<std::chrono::milliseconds>(next - now).count()));
}

void VideoCompressorView::tick(Clock::time_point now) {
    if (!env_.service.sizeEditing() || !windowFocused_) return;
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - blinkStart_).count();
    const bool visible = elapsed >= kBlinkStopMs || (elapsed / kBlinkMs) % 2 == 0;
    if (visible != cursorVisible_) {
        cursorVisible_ = visible;
        redraw();
    }
}

// ------------------------------------------------------------------ summary

std::string VideoCompressorView::summary() const {
    const VideoCompLayout l = layout();
    const VideoCompressorService& s = env_.service;
    static const char* const kStatus[] = {"idle", "hover", "converting", "done", "error"};
    std::ostringstream out;
    out << "video status=" << kStatus[static_cast<int>(s.status())] << " message=" << s.statusMessage() << "\n"
        << "video preset=" << s.selectedPreset() << " size=" << s.sizeLabel() << " slider=" << s.sliderValue()
        << " pos=" << s.sliderPosition() << " bound=" << s.sliderBound() << " editing=" << s.sizeEditing()
        << " edit=" << s.sizeEditText() << " cursor=" << cursor_ << "\n"
        << "video queue total=" << s.queueTotal() << " done=" << s.queueDone() << " pending=" << s.queued()
        << " busy=" << s.busy() << " encoding=" << s.encoding() << " progress=" << s.progressFraction()
        << " dialog=" << s.fileDialogActive() << "\n";
    const auto rect = [&out](const std::string& name, const Rect& r) {
        out << "video " << name << "=" << r.x << "," << r.y << " " << r.w << "x" << r.h << "\n";
    };
    rect("column", l.column);
    rect("formatLabel", l.formatLabel);
    rect("dropZone", l.dropZone);
    rect("progressBar", l.progressBar);
    rect("targetLabel", l.targetLabel);
    rect("slider", l.slider);
    rect("sizeSlot", l.sizeSlot);
    rect("presetLabel", l.presetLabel);
    rect("presetFlow", l.presetFlow);
    for (const GroupButtonGeometry& b : l.presets) rect("preset " + b.value, b.rect);
    rect("cancel", l.cancel.rect);
    return out.str();
}

}  // namespace codenamemeep
