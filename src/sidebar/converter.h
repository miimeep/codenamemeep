// The second sidebarLeft page, rearranged from Converter.qml. Top: "Convert",
// with Images (sidebar/imageconv) and Audio (AudioConverter.qml) sub-tabs.
// Middle: Upscale and Resize (sidebar/imageconv). Bottom: VideoCompressor.qml
// (sidebar/videocomp).
//
// Geometry follows the QtQuick layouts exactly (checked against the QML item
// tree): three fillHeight slots with zero implicit height split the page
// evenly, and the AudioConverter ColumnLayout, which has no fillHeight item,
// hands its spare height to every cell in proportion to the cell's
// preferred height, centring each item in its rounded cell.
#pragma once

#include <cairo.h>

#include <poll.h>

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "foundation/theme.h"
#include "services/audioconvert.h"
#include "services/imageconvert.h"
#include "services/videocompress.h"
#include "sidebar/convwidgets.h"
#include "sidebar/imageconv.h"
#include "sidebar/videocomp.h"
#include "ui/paint.h"
#include "ui/types.h"

namespace codenamemeep {

// anchors.centerIn with alignWhenCentered: the offset of an item of size
// `item` centred in `parent` (an odd integral size centres on (size+1)/2,
// and the result is qRound-ed).
double qtCenterOffset(double parent, double item);
// MaterialSymbol's implicitWidth as Qt reports it.
double qtSymbolWidth(const TextMeasurer& m, const std::string& icon, const TextStyle& style);

// QQuickLayout spare-space distribution for a column with no fillHeight
// item: `heights` are the preferred heights, `top`/`height` the layout's
// box. Returns each item's y (rounded cell edges, item centred, half up).
std::vector<double> distributeColumn(const std::vector<double>& heights, double top, double height, double spacing);

using ConverterFormatButton = GroupButtonGeometry;

struct ConverterLayout {
    Rect page;
    Rect slots[3];  // Convert, Upscale/Resize, Video
    ConverterFormatButton subTabs[2];  // Images, Audio
    Rect convert;                      // the sub-tab's content, under the buttons
    Rect lines[2];  // the 1 px colOutlineVariant separators
    // AudioConverter
    Rect formatLabel;
    Rect dropZone;
    Rect dropIcon;
    Rect dropText;  // width; height is the wrapped text's
    Rect convertLabel;
    Rect flow;
    std::vector<ConverterFormatButton> buttons;
};

class ConverterTab {
public:
    using Clock = std::chrono::steady_clock;

    struct Env {
        const Theme& theme;
        const TextMeasurer& measurer;
        AudioConverterService& audio;
        ImageConverterService& image;
        VideoCompressorService& video;
        ImageConverterService& editor;  // Upscale/Resize, apart from `image`'s queue
    };
    struct Host {
        std::function<void()> redraw;
    };

    // SelectionGroupButton: content height is TextMetrics("Abc") in the
    // application font (16.25 px), rounded up by the RowLayout; 8 px padding.
    static constexpr double kButtonContentHeight = 17;
    static constexpr double kButtonHPadding = 12;
    static constexpr double kButtonVPadding = 8;
    static constexpr double kFlowSpacing = 2;
    static constexpr double kDropZoneHeight = 100;

    ConverterTab(Env env, Host host);
    ~ConverterTab();

    void setPage(const Rect& page, int scale);
    ConverterLayout layout() const;
    void draw(cairo_t* cr, Clock::time_point now = Clock::now());

    void pointerMotion(double x, double y);
    void pointerLeave();
    void pointerButton(double x, double y, uint32_t button, bool pressed);
    // Wheel/touchpad over the page: the ImageConverter Flickable.
    void scroll(double dx, double dy, bool wheel);
    // A focused size field (image X/Y, video target size) takes the keys;
    // false leaves them to the sidebar.
    bool key(uint32_t keysym, const std::string& utf8, KeyModifiers mods);
    void setWindowFocused(bool focused);
    // Focus left the page (another tab took it): open edits are committed.
    void loseFocus();

    // DropArea { keys: ["text/uri-list"] }. Returns whether the drag is
    // accepted at (x, y).
    bool dragMotion(double x, double y, bool hasUriList);
    void dragLeave();
    // The drop happened over a DropArea; its data follows with drop().
    void dropBegin();
    // onDropped: `urls` from the text/uri-list payload.
    void drop(const std::vector<std::string>& urls);

    // A loading indicator turns, or a colour moves.
    bool animating() const;
    // Caret blink and ScrollBar fade.
    int timeoutMs(Clock::time_point now) const;
    void tick(Clock::time_point now);
    // The ImageConverter preview decoder.
    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t index);
    ImageConverterView& image() { return *image_; }    // the Images sub-tab
    ImageConverterView& editor() { return *editor_; }  // Upscale and Resize
    enum class SubTab { Images, Audio };
    SubTab subTab() const { return subTab_; }
    void setSubTab(SubTab tab);
    VideoCompressorView& video() { return *video_; }

    enum class HitKind { None, DropZone, FormatButton, SubTab };
    struct Hit {
        HitKind kind = HitKind::None;
        size_t index = 0;
        bool operator==(const Hit&) const = default;
    };
    Hit hitTest(double x, double y) const;
    std::string summary() const;

private:
    void drawAudio(cairo_t* cr, const ConverterLayout& l);
    void redraw();

    Env env_;
    Host host_;
    Rect page_;
    int scale_ = 1;
    Effects fx_;  // the AudioConverter's; the other two have their own
    bool pointerInside_ = false;
    double pointerX_ = -1;
    double pointerY_ = -1;
    Hit pressed_;   // GroupButton.down / the MouseArea's press
    bool dragInside_ = false;
    enum class DropTarget { None, Audio, Image, Editor, Video };
    DropTarget dropTarget_ = DropTarget::None;
    enum class PressOwner { Page, Image, Editor, Video };
    PressOwner pressOwner_ = PressOwner::Page;  // who gets the release
    SubTab subTab_ = SubTab::Images;
    std::unique_ptr<ImageConverterView> image_;
    std::unique_ptr<ImageConverterView> editor_;
    std::unique_ptr<VideoCompressorView> video_;
};

}  // namespace codenamemeep
