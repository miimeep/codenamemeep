#include "sidebar/converter.h"

#include <algorithm>
#include <cmath>
#include <sstream>

#include <linux/input-event-codes.h>

namespace codenamemeep {

namespace {

// QQuickAnchors with alignWhenCentered: an odd integral size centres on
// (size + 1) / 2, and the offset is rounded (qRound).
double qtHalf(double size) {
    const long whole = static_cast<long>(size);
    return (whole % 2) ? (size + 1) / 2 : size / 2;
}

}  // namespace

// MaterialSymbol implicitWidth: Qt reports the glyph advance one 26.6 unit
// under the em (18.984375 at 19 px, 31.984375 at 32 px), which decides the
// centring of the icon.
double qtSymbolWidth(const TextMeasurer& m, const std::string& icon, const TextStyle& style) {
    return std::max(0.0, m.naturalWidth(icon, style) - 1.0 / 64);
}

namespace {

double roundEdge(double v) {
    return std::floor(v + 0.5);
}

}  // namespace

double qtCenterOffset(double parent, double item) {
    return std::round(qtHalf(parent) - qtHalf(item));
}

std::vector<double> distributeColumn(const std::vector<double>& heights, double top, double height, double spacing) {
    std::vector<double> ys;
    ys.reserve(heights.size());
    double total = 0;
    for (double h : heights) total += h;
    const double spacingTotal = spacing * static_cast<double>(heights.empty() ? 0 : heights.size() - 1);
    const double available = height - spacingTotal;
    const double factor = (total > 0 && available > total) ? available / total : 1.0;
    double y = 0;
    for (double h : heights) {
        const double cellTop = roundEdge(y);
        const double cellBottom = roundEdge(y + h * factor);
        ys.push_back(top + cellTop + std::floor((cellBottom - cellTop - h) / 2 + 0.5));
        y += h * factor + spacing;
    }
    return ys;
}

ConverterTab::ConverterTab(Env env, Host host) : env_(env), host_(std::move(host)) {
    image_ = std::make_unique<ImageConverterView>(ImageConverterView::Env{env_.theme, env_.measurer, env_.image},
                                                  [this] { redraw(); });
    editor_ = std::make_unique<ImageConverterView>(
        ImageConverterView::Env{env_.theme, env_.measurer, env_.editor, true}, [this] { redraw(); });
    // The editor has no Convert mode.
    if (env_.editor.mode() == ImageConverterService::Mode::Convert) {
        env_.editor.setMode(ImageConverterService::Mode::Upscale);
    }
    video_ = std::make_unique<VideoCompressorView>(VideoCompressorView::Env{env_.theme, env_.measurer, env_.video},
                                                   [this] { redraw(); });
}

ConverterTab::~ConverterTab() = default;

void ConverterTab::setPage(const Rect& page, int scale) {
    page_ = page;
    scale_ = scale;
    const ConverterLayout l = layout();
    image_->setSlot(l.convert, scale);
    editor_->setSlot(l.slots[1], scale);
    video_->setSlot(l.slots[2], scale);
}

void ConverterTab::setSubTab(SubTab tab) {
    if (tab == subTab_) return;
    // The hidden side forgets the pointer and any drag over it.
    if (dragInside_) env_.audio.dragExited();
    dragInside_ = false;
    image_->dragLeave();
    image_->pointerLeave();
    subTab_ = tab;
    setPage(page_, scale_);
    if (tab == SubTab::Images && pointerInside_) image_->pointerMotion(pointerX_, pointerY_);
    redraw();
}

void ConverterTab::redraw() {
    if (host_.redraw) host_.redraw();
}

ConverterLayout ConverterTab::layout() const {
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    ConverterLayout l;
    l.page = page_;

    // Converter.qml: ColumnLayout { margins: 4; spacing: 4 } of three
    // fillHeight slots and two 1 px lines. Edges are rounded in page coordinates.
    const double inner = page_.h - 8;
    const double slot = (inner - 2 - 4 * 4) / 3;
    double y = 4;
    for (int i = 0; i < 3; ++i) {
        const double top = roundEdge(y);
        const double bottom = roundEdge(y + slot);
        l.slots[i] = {page_.x + 4, page_.y + top, page_.w - 8, bottom - top};
        y += slot + 4;
        if (i < 2) {
            l.lines[i] = {page_.x + 4, page_.y + roundEdge(y), page_.w - 8, 1};
            y += 1 + 4;
        }
    }

    // The Images | Audio buttons across the top of the Convert slot.
    const Rect& first = l.slots[0];
    const double tabsW = first.w - 16;
    const double half = roundEdge((tabsW - kFlowSpacing) / 2);
    for (int i = 0; i < 2; ++i) {
        ConverterFormatButton& b = l.subTabs[i];
        b.rect = {first.x + 8 + (i ? half + kFlowSpacing : 0), first.y + 4, i ? tabsW - half - kFlowSpacing : half,
                  kGroupButtonHeight};
        b.text = i ? "Audio" : "Images";
        b.icon = i ? "music_note" : "image";
        b.leftmost = i == 0;
        b.rightmost = i == 1;
        layoutGroupButton(m, theme, b);
    }
    const double contentY = l.subTabs[0].rect.bottom();
    l.convert = {first.x, contentY, first.w, std::max(0.0, first.bottom() - contentY)};

    // AudioConverter.qml: ColumnLayout { margins: 4; spacing: 8 }.
    const Rect& audio = l.convert;
    const Rect column{audio.x + 4, audio.y + 4, audio.w - 8, audio.h - 8};
    const TextStyle labelStyle = styledText(theme, "", theme.pixelSize.smaller);
    const TextStyle smallStyle = styledText(theme, "", theme.pixelSize.small);
    const double labelH = m.lineHeight(labelStyle);
    const double convertH = m.lineHeight(smallStyle);

    // Flow { spacing: 2 } of SelectionGroupButtons.
    const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.larger, 0);
    const double iconH = m.lineHeight(iconStyle);
    const double textH = m.lineHeight(smallStyle);
    const std::vector<AudioFormat>& formats = env_.audio.formatOptions();
    double fx = 0;
    double fy = 0;
    double flowH = 0;
    const double buttonH = kButtonContentHeight + 2 * kButtonVPadding;
    for (size_t i = 0; i < formats.size(); ++i) {
        const AudioFormat& f = formats[i];
        const double iconW = qtSymbolWidth(m, f.icon, iconStyle);
        const double textW = m.naturalWidth(f.displayName, smallStyle);
        const double iconCell = std::ceil(iconW - 1e-6);
        const double textCell = std::ceil(textW - 1e-6);
        const double w = kButtonHPadding * 2 + iconCell + 4 + textCell;
        if (fx > 0 && fx + w > column.w) {
            fx = 0;
            fy += buttonH + kFlowSpacing;
        }
        ConverterFormatButton b;
        b.rect = {fx, fy, w, buttonH};
        // RowLayout at the padding: the Loader's zero-height item sits on the
        // row's centre line and the symbol centres on it; the text item is
        // the full row height with the StyledText centred in it.
        const double rowX = fx + kButtonHPadding;
        const double rowY = fy + kButtonVPadding;
        const double iconItemY = rowY + std::floor(kButtonContentHeight / 2 + 0.5);
        b.iconBox = {rowX + qtCenterOffset(iconCell, iconW), iconItemY + qtCenterOffset(0, iconH), iconW, iconH};
        const double textItemX = rowX + iconCell + 4;
        b.textBox = {textItemX + qtCenterOffset(textCell, textW), rowY + qtCenterOffset(kButtonContentHeight, textH),
                     textW, textH};
        b.value = f.value;
        b.text = f.displayName;
        b.icon = f.icon;
        l.buttons.push_back(b);
        fx += w + kFlowSpacing;
        flowH = fy + buttonH;
    }
    // onYChanged: leftmost/rightmost follow the Flow's rows.
    for (size_t i = 0; i < l.buttons.size(); ++i) {
        l.buttons[i].leftmost = i == 0 || l.buttons[i - 1].rect.y != l.buttons[i].rect.y;
        l.buttons[i].rightmost = i + 1 == l.buttons.size() || l.buttons[i + 1].rect.y != l.buttons[i].rect.y;
    }

    const std::vector<double> ys =
        distributeColumn({labelH, kDropZoneHeight, convertH, flowH}, column.y, column.h, 8);
    l.formatLabel = {column.x, ys[0], column.w, labelH};
    l.dropZone = {column.x, ys[1], column.w, kDropZoneHeight};
    const double convertW = std::ceil(m.naturalWidth("Convert to:", smallStyle) - 1e-6);
    l.convertLabel = {column.x, ys[2], convertW, convertH};
    l.flow = {column.x, ys[3], column.w, flowH};
    for (ConverterFormatButton& b : l.buttons) {
        for (Rect* r : {&b.rect, &b.iconBox, &b.textBox}) {
            r->x += l.flow.x;
            r->y += l.flow.y;
        }
    }

    // Drop zone content: the 32 px symbol 14 px above centre, the text
    // (width - 24) 22 px below.
    const TextStyle dropIconStyle = materialSymbol(theme, 32, 0);
    const double dropIconW = qtSymbolWidth(m, "music_note", dropIconStyle);
    const double dropIconH = m.lineHeight(dropIconStyle);
    l.dropIcon = {l.dropZone.x + qtCenterOffset(l.dropZone.w, dropIconW),
                  l.dropZone.y + qtCenterOffset(l.dropZone.h, dropIconH) - 14, dropIconW, dropIconH};
    l.dropText = {l.dropZone.x + qtCenterOffset(l.dropZone.w, l.dropZone.w - 24), l.dropZone.y, l.dropZone.w - 24, 0};
    return l;
}

ConverterTab::Hit ConverterTab::hitTest(double x, double y) const {
    const ConverterLayout l = layout();
    for (size_t i = 0; i < 2; ++i) {
        if (l.subTabs[i].rect.contains(x, y)) return {HitKind::SubTab, i};
    }
    if (subTab_ != SubTab::Audio) return {};
    for (size_t i = 0; i < l.buttons.size(); ++i) {
        if (l.buttons[i].rect.contains(x, y)) return {HitKind::FormatButton, i};
    }
    // MouseArea { enabled: dropStatus !== "converting" }
    if (l.dropZone.contains(x, y) && env_.audio.status() != AudioConverterService::Status::Converting) {
        return {HitKind::DropZone, 0};
    }
    return {};
}

void ConverterTab::pointerMotion(double x, double y) {
    if (subTab_ == SubTab::Images) image_->pointerMotion(x, y);
    editor_->pointerMotion(x, y);
    video_->pointerMotion(x, y);
    const Hit before = pointerInside_ ? hitTest(pointerX_, pointerY_) : Hit{};
    pointerInside_ = true;
    pointerX_ = x;
    pointerY_ = y;
    if (!(hitTest(x, y) == before)) redraw();
}

void ConverterTab::pointerLeave() {
    image_->pointerLeave();
    editor_->pointerLeave();
    video_->pointerLeave();
    pointerInside_ = false;
    pointerX_ = pointerY_ = -1;
    redraw();
}

void ConverterTab::pointerButton(double x, double y, uint32_t button, bool pressed) {
    if (button != BTN_LEFT) return;
    if (pressed) {
        // An open ComboBox popup or the editor's slot takes the press, then
        // the sub-tab buttons, the Images sub-tab and the VideoCompressor.
        pressed_ = {};
        const Hit hit = hitTest(x, y);
        if (editor_->pointerButton(x, y, button, true)) {
            pressOwner_ = PressOwner::Editor;
        } else if (hit.kind != HitKind::SubTab && subTab_ == SubTab::Images &&
                   image_->pointerButton(x, y, button, true)) {
            pressOwner_ = PressOwner::Image;
            if (image_->hitTest(x, y).kind == ImageConverterView::HitKind::Format) editor_->focusField(0);
        } else if (hit.kind != HitKind::SubTab && video_->pointerButton(x, y, button, true)) {
            pressOwner_ = PressOwner::Video;
            // Its Controls (and the size label's forceActiveFocus) take focus
            // from the editor's size field.
            const VideoCompressorView::HitKind kind = video_->hitTest(x, y).kind;
            if (kind != VideoCompressorView::HitKind::DropZone && kind != VideoCompressorView::HitKind::None) {
                editor_->focusField(0);
            }
        } else {
            pressOwner_ = PressOwner::Page;
            pressed_ = hit;
            // A GroupButton takes focus from the editor's size field.
            if (hit.kind == HitKind::FormatButton || hit.kind == HitKind::SubTab) editor_->focusField(0);
        }
        redraw();
        return;
    }
    const PressOwner owner = pressOwner_;
    pressOwner_ = PressOwner::Page;
    if (owner == PressOwner::Image) {
        image_->pointerButton(x, y, button, false);
        redraw();
        return;
    }
    if (owner == PressOwner::Editor) {
        editor_->pointerButton(x, y, button, false);
        redraw();
        return;
    }
    if (owner == PressOwner::Video) {
        video_->pointerButton(x, y, button, false);
        redraw();
        return;
    }
    const Hit was = pressed_;
    pressed_ = {};
    // onClicked: released over the item that took the press.
    if (was.kind != HitKind::None && hitTest(x, y) == was) {
        if (was.kind == HitKind::SubTab) {
            setSubTab(was.index ? SubTab::Audio : SubTab::Images);
        } else if (was.kind == HitKind::DropZone) {
            env_.audio.openFileDialog();
        } else if (was.kind == HitKind::FormatButton) {
            const ConverterLayout l = layout();
            if (was.index < l.buttons.size()) env_.audio.selectFormat(l.buttons[was.index].value);
        }
    }
    redraw();
}

bool ConverterTab::dragMotion(double x, double y, bool hasUriList) {
    const bool inside = subTab_ == SubTab::Audio && hasUriList && layout().dropZone.contains(x, y);
    if (inside && !dragInside_) env_.audio.dragEntered();
    if (!inside && dragInside_) env_.audio.dragExited();
    dragInside_ = inside;
    const bool image = subTab_ == SubTab::Images && image_->dragMotion(x, y, hasUriList);
    const bool editor = editor_->dragMotion(x, y, hasUriList);
    const bool video = video_->dragMotion(x, y, hasUriList);
    return inside || image || editor || video;
}

void ConverterTab::dragLeave() {
    if (dragInside_) env_.audio.dragExited();
    dragInside_ = false;
    image_->dragLeave();
    editor_->dragLeave();
    video_->dragLeave();
}

void ConverterTab::dropBegin() {
    dropTarget_ = dragInside_             ? DropTarget::Audio
                  : image_->dragInside()  ? DropTarget::Image
                  : editor_->dragInside() ? DropTarget::Editor
                  : video_->dragInside()  ? DropTarget::Video
                                          : DropTarget::None;
    dragInside_ = false;
}

void ConverterTab::drop(const std::vector<std::string>& urls) {
    dragInside_ = false;
    DropTarget target = dropTarget_;
    dropTarget_ = DropTarget::None;
    // A drop with no drop zone under it goes to the sub-tab that shows.
    if (target == DropTarget::None) target = subTab_ == SubTab::Images ? DropTarget::Image : DropTarget::Audio;
    if (target == DropTarget::Image) {
        image_->drop(urls);
        return;
    }
    if (target == DropTarget::Editor) {
        editor_->drop(urls);
        return;
    }
    if (target == DropTarget::Video) {
        video_->drop(urls);
        return;
    }
    if (urls.empty()) env_.audio.dropFailed();
    else env_.audio.enqueueUrls(urls);
}

bool ConverterTab::animating() const {
    const bool convert = subTab_ == SubTab::Images
                             ? image_->animating()
                             : env_.audio.status() == AudioConverterService::Status::Converting;
    return convert || editor_->animating() || video_->animating() || fx_.running();
}

void ConverterTab::scroll(double dx, double dy, bool wheel) {
    if (subTab_ == SubTab::Images) image_->scroll(dx, dy, wheel);
    editor_->scroll(dx, dy, wheel);
}

bool ConverterTab::key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) {
    return video_->key(keysym, utf8, mods) || editor_->key(keysym, utf8, mods);
}

void ConverterTab::setWindowFocused(bool focused) {
    editor_->setWindowFocused(focused);
    video_->setWindowFocused(focused);
}

void ConverterTab::loseFocus() {
    editor_->focusField(0);
    video_->loseFocus();
}

int ConverterTab::timeoutMs(Clock::time_point now) const {
    int timeout = -1;
    for (const int t : {subTab_ == SubTab::Images ? image_->timeoutMs(now) : -1, editor_->timeoutMs(now),
                        video_->timeoutMs(now)}) {
        if (t >= 0 && (timeout < 0 || t < timeout)) timeout = t;
    }
    return timeout;
}

void ConverterTab::tick(Clock::time_point now) {
    if (subTab_ == SubTab::Images) image_->tick(now);
    editor_->tick(now);
    video_->tick(now);
}

void ConverterTab::appendPollFds(std::vector<pollfd>& fds) const {
    editor_->appendPollFds(fds);
}

void ConverterTab::dispatch(const std::vector<pollfd>& fds, size_t index) {
    editor_->dispatch(fds, index);
}

std::string ConverterTab::summary() const {
    const ConverterLayout l = layout();
    const AudioConverterService& a = env_.audio;
    static const char* const kStatus[] = {"idle", "hover", "converting", "done", "error"};
    std::ostringstream out;
    out << "subtab=" << (subTab_ == SubTab::Images ? "images" : "audio") << "\n";
    out << "status=" << kStatus[static_cast<int>(a.status())] << "\n"
        << "message=" << a.statusMessage() << "\n"
        << "format=" << a.selectedFormat() << " formats=" << a.formatLabel() << " lame=" << a.hasLame() << "\n"
        << "queue total=" << a.queueTotal() << " done=" << a.queueDone() << " pending=" << a.queued()
        << " busy=" << a.busy() << " dialog=" << a.fileDialogActive() << "\n";
    const auto rect = [&out](const char* name, const Rect& r) {
        out << name << "=" << r.x << "," << r.y << " " << r.w << "x" << r.h << "\n";
    };
    rect("page", l.page);
    rect("convert", l.slots[0]);
    rect("imagesTab", l.subTabs[0].rect);
    rect("audioTab", l.subTabs[1].rect);
    rect("line1", l.lines[0]);
    rect("editor", l.slots[1]);
    rect("line2", l.lines[1]);
    rect("video", l.slots[2]);
    rect("formatLabel", l.formatLabel);
    rect("dropZone", l.dropZone);
    rect("convertLabel", l.convertLabel);
    rect("flow", l.flow);
    for (const ConverterFormatButton& b : l.buttons) {
        out << "button " << b.value << " " << b.rect.x << "," << b.rect.y << " " << b.rect.w << "x" << b.rect.h
            << (b.leftmost ? " leftmost" : "") << (b.rightmost ? " rightmost" : "") << "\n";
    }
    out << image_->summary();
    out << editor_->summary();
    out << video_->summary();
    return out.str();
}

}  // namespace codenamemeep
