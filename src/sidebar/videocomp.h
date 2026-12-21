// VideoCompressor.qml's visual half: the bottom slot of the Converter page.
//
// Geometry follows the QtQuick item tree (checked against an offscreen
// Quickshell dump): a ColumnLayout (margins 4, spacing 8) of
//   "MP4 · H.264 + AAC"           smaller, centred, 40 %
//   drop zone (100)               icon / loading indicator / pass-2 progress bar
//   "Target size:"
//   RowLayout { StyledSlider (XS, fillWidth) + 60x24 size label or field }
//   "Preset:"
//   RowLayout { Flow of preset SelectionGroupButtons (fillWidth) + Cancel }
// With no fillHeight item the column hands its spare height to every cell
// in proportion to the cell's preferred height (as in AudioConverter).
//
// The page keeps no buffers of its own: everything it draws comes from the
// service, and it is freed with the sidebar window.
#pragma once

#include <cairo.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "foundation/theme.h"
#include "services/videocompress.h"
#include "sidebar/convwidgets.h"
#include "ui/paint.h"
#include "ui/types.h"

namespace codenamemeep {

struct VideoCompLayout {
    Rect slot;
    Rect column;
    Rect formatLabel;
    Rect dropZone;
    Rect progressBar;  // StyledProgressBar (valueBarWidth: dropZone.width - 48)
    Rect targetLabel;
    Rect slider;
    Rect sizeSlot;     // the 60x24 label / TextInput item
    Rect presetLabel;
    Rect presetFlow;
    std::vector<GroupButtonGeometry> presets;
    GroupButtonGeometry cancel;
};

class VideoCompressorView {
public:
    using Clock = std::chrono::steady_clock;

    struct Env {
        const Theme& theme;
        const TextMeasurer& measurer;
        VideoCompressorService& service;
    };

    enum class HitKind { None, DropZone, Slider, SizeLabel, Preset, Cancel };
    struct Hit {
        HitKind kind = HitKind::None;
        size_t index = 0;
        bool operator==(const Hit&) const = default;
    };

    static constexpr double kDropZoneHeight = 100;
    static constexpr double kSizeSlotWidth = 60;
    static constexpr double kSizeSlotHeight = 24;

    VideoCompressorView(Env env, std::function<void()> redraw);
    ~VideoCompressorView();
    VideoCompressorView(const VideoCompressorView&) = delete;
    VideoCompressorView& operator=(const VideoCompressorView&) = delete;

    void setSlot(const Rect& slot, int scale);
    VideoCompLayout layout() const;
    void draw(cairo_t* cr, Clock::time_point now = Clock::now());

    // Pointer, in page coordinates. pointerButton() returns whether the
    // press landed on one of the compressor's items.
    void pointerMotion(double x, double y);
    void pointerLeave();
    bool pointerButton(double x, double y, uint32_t button, bool pressed);
    // The size field takes the keys while it is open; false leaves the key
    // to the sidebar.
    bool key(uint32_t keysym, const std::string& utf8, KeyModifiers mods);
    // Losing the window's keyboard focus ends the edit (onEditingFinished).
    void setWindowFocused(bool focused);
    // Focus moved elsewhere (another tab, another field): commits an open edit.
    void loseFocus();

    bool dragMotion(double x, double y, bool hasUriList);
    void dragLeave();
    bool dragInside() const { return dragInside_; }
    void drop(const std::vector<std::string>& urls);

    // The loading indicator turns while pass 1 runs.
    bool animating() const;
    // Caret blink.
    int timeoutMs(Clock::time_point now) const;
    void tick(Clock::time_point now);

    Hit hitTest(double x, double y) const;
    bool sliderPressed() const { return sliderDragging_; }
    size_t cursor() const { return cursor_; }
    std::string summary() const;

    // Tests and IPC: the size label's onClicked.
    void openSizeEditor();

private:
    void redraw();
    void resetBlink();
    void clickAt(const Hit& hit);
    void drawSizeSlot(cairo_t* cr, const VideoCompLayout& l);

    Env env_;
    std::function<void()> redraw_;
    Rect slot_;
    int scale_ = 1;

    Effects fx_;
    bool pointerInside_ = false;
    double pointerX_ = -1;
    double pointerY_ = -1;
    Hit pressed_;
    bool sliderDragging_ = false;
    bool dragInside_ = false;

    bool windowFocused_ = true;
    size_t cursor_ = 0;  // caret in sizeEditText (bytes)
    Clock::time_point blinkStart_{};
    bool cursorVisible_ = true;
};

}  // namespace codenamemeep
