// The region selector (modules/ii/regionSelector): RegionSelection.qml's
// selection phase over a frozen frame (rectangle or circle, click to take a
// window/layer/content region), its cursor guide and options toolbar, the
// recording phase's breathing border, and ScreenshotAction's commands.
//
// This file knows nothing about Wayland or processes: the host captures the
// frame (grim), runs the commands the view hands back and owns the surface.
#pragma once

#include <cairo/cairo.h>

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "region/annotate.h"
#include "rightbar/panelui.h"
#include "ui/anim.h"

namespace codenamemeep {

class SettingsStore;

enum class SnipAction { Copy, Edit, Search, CharRecognition, Record, RecordWithSound };
enum class SelectionMode { RectCorners, Circle };

// Config.options.regionSelector, .screenSnip and .search.imageSearch.
struct RegionConfig {
    bool windows = true;
    bool layers = false;
    bool content = true;
    bool showLabel = false;
    double opacity = 0.3;
    // `property bool contentRegionOpacity` in RegionSelection.qml: any
    // non-zero number becomes true, which as an opacity is 1.
    double contentOpacity = 1;
    double selectionPadding = 5;
    bool showAimLines = true;
    double circleStroke = 6;
    double circlePadding = 10;
    bool useSatty = false;
    std::string savePath;
    bool useCircleSelection = false;
    std::string imageSearchBase = "https://lens.google.com/uploadbyurl?url=";

    static RegionConfig read(const SettingsStore& config);
};

// { at: [x, y], size: [w, h] } in the monitor's logical coordinates.
struct RegionBox {
    double x = 0;
    double y = 0;
    double w = 0;
    double h = 0;
    std::string label;  // window class, layer namespace

    bool contains(double px, double py) const { return x <= px && px <= x + w && y <= py && py <= y + h; }
    bool sameRect(const RegionBox& o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
};

struct RegionTargets {
    std::vector<RegionBox> windows;  // of the active workspace, floating first
    std::vector<RegionBox> layers;   // top layers other than bars and docks
};

double intersectionOverUnion(const RegionBox& a, const RegionBox& b);
// RegionSelection.qml's windowRegions and layerRegions for `monitorName`
// from `hyprctl -j monitors|clients|layers`.
RegionTargets parseRegionTargets(const std::string& monitors, const std::string& clients, const std::string& layers,
                                 const std::string& monitorName);
// find_regions.py output: [{"at": [x, y], "size": [w, h]}, ...] (at most 256).
std::vector<RegionBox> parseImageRegions(const std::string& json);
// RegionFunctions.filterImageRegions.
std::vector<RegionBox> filterImageRegions(std::vector<RegionBox> regions, const std::vector<RegionBox>& windows,
                                          double threshold = 0.1);

// ScreenshotAction.getCommand: device-pixel region of `screenshotPath`.
std::vector<std::string> snipCommand(double x, double y, double width, double height, const std::string& screenshotPath,
                                     SnipAction action, const RegionConfig& config, const std::string& recordScript);

class RegionView {
public:
    using Clock = std::chrono::steady_clock;
    struct Env {
        std::function<void()> dismiss;
        std::function<void(std::vector<std::string>)> run;  // Quickshell.execDetached
        std::function<std::string(const std::string&)> guessIcon;
        std::function<cairo_surface_t*(const std::string& icon, int px)> icon;
        // Drawing on the snip starts here: the other screens' selectors close.
        std::function<void()> annotating;
    };

    // `openedAt` starts the cursor guide's description timer (the QML
    // component is made when the selector opens, before the frame is ready).
    RegionView(PanelUi& ui, RegionConfig config, SnipAction action, SelectionMode mode, double width, double height,
               double scale, std::string screenshotPath, std::string recordScript, Env env,
               Clock::time_point openedAt);

    void setTargets(RegionTargets targets);
    void setImageRegions(std::vector<RegionBox> regions);
    bool recording() const { return post_; }
    SnipAction action() const { return action_; }
    SelectionMode mode() const { return mode_; }

    // `frame`: the frozen screen (any size; drawn over the whole view).
    void draw(cairo_surface_t* frame, Clock::time_point now);
    // Something moves (the toolbar, the guide, target regions, the tab
    // indicator). The recording phase's breathing is not drawn: the host
    // applies postOpacity() to the surface (wp_alpha_modifier) instead.
    bool animating(Clock::time_point now) const;
    // Until the cursor guide's description hides (-1: no wait).
    int timeoutMs(Clock::time_point now) const;
    // DashedBorder's opacity in the recording phase: 0.9 -> 0.3 -> 0.9 over
    // 2400 ms (InOutQuad), forever.
    double postOpacity(Clock::time_point now) const;

    void motion(double x, double y);
    void leave();
    void press(double x, double y, uint32_t button);
    void release(double x, double y, uint32_t button);
    void wheel(double steps, bool detents);
    bool key(uint32_t keysym, const std::string& utf8 = {}, const KeyModifiers& mods = {});  // Escape dismisses
    // The right button's drawing tool, once a region is taken.
    const Annotator* annotator() const { return annotator_ ? &*annotator_ : nullptr; }

    // The selection's state, for tests.
    Rect region() const { return {regionX_, regionY_, regionW_, regionH_}; }
    const RegionBox* targeted() const { return targetValid_ ? &target_ : nullptr; }
    Rect toolbarRect(Clock::time_point now) const;

private:
    void updateTargeted(double x, double y);
    void snip();
    void finishAnnotation(Annotator::Result result);
    void setMode(SelectionMode mode);
    void syncRegionToDrag();
    void drawRect(Clock::time_point now);
    void drawCircle();
    void drawTargets(Clock::time_point now);
    void drawTarget(const RegionBox& box, unsigned kind, size_t index, bool icon, double opacity,
                    const Color& border, const Color& fill, double radius);
    void drawGuide(Clock::time_point now);
    void drawToolbar(Clock::time_point now);
    double tabWidth(int index) const;

    PanelUi& ui_;
    RegionConfig config_;
    SnipAction action_;
    SelectionMode mode_;
    double width_;
    double height_;
    double scale_;
    std::string screenshotPath_;
    std::string recordScript_;
    Env env_;
    Clock::time_point openedAt_;
    std::optional<Clock::time_point> shownAt_;  // first frame drawn: the toolbar slides in

    RegionTargets targets_;
    std::vector<RegionBox> imageRegions_;
    RegionBox target_;
    bool targetValid_ = false;

    bool post_ = false;  // Phase.Post: recording, only the breathing border
    Clock::time_point postAt_{};
    bool dragging_ = false;
    double startX_ = 0, startY_ = 0, dragX_ = 0, dragY_ = 0;
    bool draggedAway_ = false;
    double regionX_ = 0, regionY_ = 0, regionW_ = 0, regionH_ = 0;
    std::vector<std::pair<double, double>> points_;
    uint32_t button_ = 0;
    double mouseX_ = 0, mouseY_ = 0;
    bool selectionPressed_ = false;  // the press went to the selection, not a control
    bool controlPressed_ = false;
    std::optional<Annotator> annotator_;
    cairo_surface_t* frame_ = nullptr;  // the last one drawn (the host's)
    TabIndexPair tabLow_, tabHigh_;
    Tween toolbarSlide_, toolbarFade_;
    bool toolbarStarted_ = false;
};

}  // namespace codenamemeep
