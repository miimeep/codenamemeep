// ImageConverter.qml's visual half: the middle slot of the Converter page.
//
// Geometry follows the QtQuick item tree (checked against an offscreen
// Quickshell dump): a Flickable whose ColumnLayout (x/y 8, spacing 10) holds
// the format label, the Convert/Upscale/Resize SelectionGroupButtons, then
// per mode
//   convert  drop zone (100) + "Convert to:" Flow (+ the GIF delay slider)
//   resize   fill drop area, or the X/Y/Lock/Resize/Cancel column beside a
//            stretched preview of the chosen size
//   upscale  fill drop area, or the Model/Size/Format combo boxes, TTA
//            switch and Upscale/cancel buttons beside a rounded preview.
// Without a fillHeight item the column hands spare height to every cell in
// proportion to its preferred height (as in AudioConverter); when the
// content is taller than the slot (GIF delay row, wrapped status text) the
// Flickable scrolls, with the Basic-style ScrollBar.
//
// Memory: the page owns at most one decoded preview, made at its on-screen
// size and freed with the sidebar window or when the image goes away.
// JPEG/PNG/WebP decode in process (scaled decodes); other formats (GIF,
// BMP, TIFF, AVIF) and very large PNGs go through a short-lived ffmpeg
// child that writes a preview-sized PNG to a pipe.
#pragma once

#include <cairo.h>
#include <poll.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "bar/process.h"
#include "foundation/theme.h"
#include "services/imageconvert.h"
#include "ui/paint.h"
#include "ui/textedit.h"
#include "ui/types.h"

namespace codenamemeep {

// A SelectionGroupButton's items: its rect, the MaterialSymbol box and the
// StyledText box (RowLayout cells grow in proportion to their content).
struct GroupButtonGeometry {
    Rect rect;
    Rect iconBox;
    Rect textBox;
    std::string value;
    std::string text;
    std::string icon;
    bool leftmost = false;
    bool rightmost = false;
};

// Fills icon/text boxes for a SelectionGroupButton at `rect` (padding 12/8,
// 19 px icon, 4 px spacing, TextMetrics("Abc") content height).
void layoutGroupButton(const TextMeasurer& m, const Theme& theme, GroupButtonGeometry& b);
// The button's implicit width.
double groupButtonImplicitWidth(const TextMeasurer& m, const Theme& theme, const std::string& icon,
                                const std::string& text);
// Flow { spacing: 2 } of SelectionGroupButtons at `width`, from (0, 0).
// Returns the Flow's height; leftmost/rightmost follow the rows.
double layoutGroupFlow(const TextMeasurer& m, const Theme& theme, std::vector<GroupButtonGeometry>& buttons,
                       double width);

struct ImageConvLayout {
    Rect slot;               // the Flickable viewport
    double contentY = 0;     // Flickable.contentY (already applied below)
    double contentHeight = 0;
    Rect column;             // the ColumnLayout
    Rect formatLabel;
    GroupButtonGeometry modes[3];  // Convert, Upscale, Resize

    // Convert mode.
    bool convert = false;
    Rect dropZone;
    Rect convertLabel;
    Rect flow;
    std::vector<GroupButtonGeometry> formats;
    bool delayRow = false;
    Rect delayLabel;
    Rect slider;
    Rect delayValue;

    // Resize / upscale drop area (before an image is loaded).
    bool dropArea = false;

    // Resize, loaded.
    bool resizeLoaded = false;
    Rect xLabel, xField, xPx, yLabel, yField, yPx;
    Rect lockItem;
    Rect resizeButton, cancelButton;
    Rect statusRow;          // resize and upscale
    Rect previewRect;        // the stretched-preview Rectangle
    Rect previewText;
    Rect ratioBox;

    // Upscale, loaded.
    bool upscaleLoaded = false;
    Rect comboLabels[3];
    Rect combos[3];
    Rect ttaLabel, ttaText, ttaSwitch;
    Rect upscaleButton, upscaleCancel;
    Rect infoText;
    Rect frame;              // upscalePreviewFrame

    // The ScrollBar (Basic style) and whether it can scroll.
    Rect scrollBar;
    bool scrollable = false;
};

class ImageConverterView {
public:
    using Clock = std::chrono::steady_clock;

    struct Env {
        const Theme& theme;
        const TextMeasurer& measurer;
        ImageConverterService& service;
    };

    enum class HitKind {
        None, Mode, Format, DropZone, Slider, XField, YField, Lock, ResizeButton, CancelButton,
        Combo, Switch, UpscaleButton, UpscaleCancel, PopupItem, Popup, ScrollBar,
    };
    struct Hit {
        HitKind kind = HitKind::None;
        size_t index = 0;
        bool operator==(const Hit&) const = default;
    };

    static constexpr double kDropZoneHeight = 100;
    static constexpr double kComboItemHeight = 40;

    ImageConverterView(Env env, std::function<void()> redraw);
    ~ImageConverterView();
    ImageConverterView(const ImageConverterView&) = delete;
    ImageConverterView& operator=(const ImageConverterView&) = delete;

    void setSlot(const Rect& slot, int scale);
    ImageConvLayout layout() const;
    void draw(cairo_t* cr);
    // The ComboBox popup, drawn above the rest of the page.
    void drawPopup(cairo_t* cr);

    // Pointer, in page coordinates. pointerButton() returns whether the
    // press landed in the converter (an open popup or the slot).
    void pointerMotion(double x, double y);
    void pointerLeave();
    bool pointerButton(double x, double y, uint32_t button, bool pressed);
    void scroll(double dx, double dy, bool wheel);
    // A focused size field takes the keys; returns false when the key is
    // left to the sidebar.
    bool key(uint32_t keysym, const std::string& utf8, KeyModifiers mods);
    // The window lost keyboard focus or the page goes away: the size field
    // loses activeFocus (onEditingFinished).
    void setWindowFocused(bool focused);

    // DropArea (convert drop zone / resize and upscale drop areas).
    bool dragMotion(double x, double y, bool hasUriList);
    void dragLeave();
    bool dragInside() const { return dragInside_; }
    void drop(const std::vector<std::string>& urls);

    bool animating() const;
    int timeoutMs(Clock::time_point now) const;
    void tick(Clock::time_point now);

    // The preview decoder child.
    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t index);

    Hit hitTest(double x, double y) const;
    bool popupOpen() const { return popup_ >= 0; }
    int focusedField() const { return focusedField_; }  // 0 none, 'x' or 'y'
    double contentY() const { return contentY_; }
    bool hasPreview() const { return preview_ != nullptr; }
    std::string summary() const;

    // Tests and IPC.
    void openPopup(int combo);
    void focusField(char axis);

private:
    struct ComboModel {
        std::vector<std::string> texts;
        std::vector<std::string> icons;
        int current = 0;
    };
    ComboModel comboModel(int combo) const;
    void activateCombo(int combo, int index);
    Rect popupRect(const ImageConvLayout& l) const;
    Rect popupItemRect(const Rect& popup, size_t index) const;

    void setFocusedField(int axis);
    void clickAt(const Hit& hit);
    void setSliderFromX(double x, const Rect& slider);
    void scrollTo(double y);
    void showScrollBar();
    void redraw();
    void resetBlink();

    // Preview decoding.
    void ensurePreview(const ImageConvLayout& l);
    void dropPreview();

    void drawConvert(cairo_t* cr, const ImageConvLayout& l);
    void drawDropArea(cairo_t* cr, const Rect& area, bool convertZone);
    void drawResize(cairo_t* cr, const ImageConvLayout& l);
    void drawUpscale(cairo_t* cr, const ImageConvLayout& l);
    void drawStatusRow(cairo_t* cr, const Rect& row);
    void drawGroupButton(cairo_t* cr, const GroupButtonGeometry& b, bool toggled, bool hovered, bool down);
    void drawPillButton(cairo_t* cr, const Rect& r, const char* icon, const std::string& text, bool secondary,
                        bool enabled, HitKind kind);
    void drawField(cairo_t* cr, const Rect& field, char axis);
    void drawSlider(cairo_t* cr, const Rect& slider);
    void drawSliderTooltip(cairo_t* cr, const Rect& slider);
    void drawCombo(cairo_t* cr, const Rect& r, int combo);
    void drawSwitch(cairo_t* cr, const Rect& r);
    void drawScrollBar(cairo_t* cr, const ImageConvLayout& l);
    void drawPreviewImage(cairo_t* cr, const Rect& box, double radius);

    Env env_;
    std::function<void()> redraw_;
    Rect slot_;
    int scale_ = 1;
    double contentY_ = 0;

    bool pointerInside_ = false;
    double pointerX_ = -1;
    double pointerY_ = -1;
    Hit pressed_;
    bool sliderDragging_ = false;
    bool scrollDragging_ = false;
    double scrollGrab_ = 0;
    Clock::time_point scrollShownAt_{};
    bool scrollShown_ = false;
    bool dragInside_ = false;

    int popup_ = -1;  // open ComboBox popup
    int focusedField_ = 0;
    bool windowFocused_ = true;
    size_t cursor_ = 0;          // caret in the focused field
    std::string cursorText_;     // the field text the caret belongs to
    Clock::time_point blinkStart_{};
    bool cursorVisible_ = true;

    cairo_surface_t* preview_ = nullptr;
    std::string previewPath_;    // what preview_ (or the decoder) shows
    int previewW_ = 0;
    int previewH_ = 0;
    bool previewFailed_ = false;
    ChildProcess decoder_;
};

}  // namespace codenamemeep
