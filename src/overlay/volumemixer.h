// volumeMixer/VolumeMixer.qml: a SecondaryTabBar (Output, Input; the index
// is Persistent.states.overlay.volumeMixer.tabIndex) over the two
// VolumeDialogContent pages of sidebarRight/volumeMixer: the app streams
// (VolumeMixerEntry: icon / mute toggle, "app • media", an S slider) or the
// "No applications" PagePlaceholder, and the device StyledComboBox.
//
// Data: Quickshell's Pipewire nodes become one `pactl -f json list` plus
// `pactl -f json info` (synchronous, ~10 ms), run when the widget is built
// and when the daemon's pactl subscribe stream reports a change. Writes go
// through detached pactl commands. Nothing runs while the widget is closed.
#pragma once

#include <cairo.h>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "overlay/appicons.h"
#include "overlay/overlay.h"
#include "overlay/util.h"

namespace codenamemeep {

struct MixerStream {
    uint32_t index = 0;
    std::string iconName;     // application.icon-name
    std::string nodeName;     // node.name
    std::string displayName;  // Audio.appNodeDisplayName
    std::optional<std::string> mediaName;
    double volume = 0;        // the channels' mean, 1 = 100 %
    bool muted = false;
};

struct MixerDevice {
    std::string name;      // node.name
    std::string friendly;  // Audio.friendlyDeviceName
};

struct MixerData {
    // [0] Output (sinks, sink inputs), [1] Input (sources, source outputs).
    std::vector<MixerStream> streams[2];
    std::vector<MixerDevice> devices[2];
    std::string defaults[2];
    int currentDevice(int page) const;
};

// `list`: pactl -f json list; `info`: pactl -f json info. Monitor sources
// are not Pipewire nodes and are left out.
MixerData parseMixerData(const std::string& list, const std::string& info);
// The entry's StyledText: "app • media" or "app".
std::string mixerEntryText(const MixerStream& stream);

class VolumeMixerWidget : public OverlayWidget {
public:
    VolumeMixerWidget(OverlayEnv& env, OverlayHost& host);
    ~VolumeMixerWidget() override;

    double minimumWidth() const override { return 300; }
    double minimumHeight() const override { return 380; }
    void drawContent(cairo_t* cr, const OverlayFrame& frame, bool overlayOpen) override;
    void contentHover(double x, double y, bool inside) override;
    bool contentPress(double x, double y, uint32_t button) override;
    void contentMotion(double x, double y) override;
    void contentRelease(double x, double y, uint32_t button) override;
    void contentCancel() override;
    bool contentWheel(double x, double y, double steps, bool isWheel) override;
    void pressedElsewhere() override;
    void audioChanged() override;
    std::optional<Rect> popupRect() const override;
    void drawPopup(cairo_t* cr) override;
    std::optional<OverlayToolTip> contentToolTip() const override;

    struct Entry {
        Rect row;
        Rect icon;
        Rect text;
        Rect slider;
    };
    struct Layout {
        Rect background;
        SecondaryTabLayout tabs;
        Rect page;     // VolumeDialogContent
        Rect list;     // DialogSectionListView
        Rect combo;
        Rect scrollBar;
        std::vector<Entry> entries;
        double contentHeight = 0;  // the delegates
    };
    Layout layout(const OverlayFrame& frame) const;
    int tabIndex() const;
    void setTabIndex(int index);
    const MixerData& data() const { return data_; }
    void setData(MixerData data);  // tests
    bool popupOpen() const { return popupOpen_; }
    double scroll() const { return scroll_; }
    Rect popupItemRect(size_t index) const;

private:
    enum class Hit { None, Tab, Icon, Slider, Combo, PopupItem, Popup, ScrollBar };
    struct HitResult {
        Hit kind = Hit::None;
        int index = -1;
    };
    HitResult hitTest(double x, double y) const;
    std::vector<SecondaryTab> tabs() const;
    std::string tr(const char* text) const;
    void refresh();
    void run(const std::vector<std::string>& argv);  // Quickshell.execDetached
    void setScroll(double value);
    double maxScroll(const Layout& l) const;
    void dragSlider(double x);
    void dragScrollBar(double y);
    cairo_surface_t* iconFor(const MixerStream& stream);
    void drawEntry(cairo_t* cr, const Entry& e, const MixerStream& stream, int index);
    void drawPlaceholder(cairo_t* cr, const Rect& list);
    void drawCombo(cairo_t* cr, const Rect& combo);

    MixerData data_;
    double scroll_ = 0;  // contentY + topMargin
    bool popupOpen_ = false;
    bool pointerInside_ = false;
    double pointerX_ = 0;
    double pointerY_ = 0;
    HitResult pressed_;
    TabIndexPair tabIndicator_;
    double sliderValue_ = 0;  // while dragging
    int sentPercent_ = -1;
    double scrollGrab_ = 0;   // the handle offset under the pointer

    std::unique_ptr<AppIconResolver> icons_;  // built on the first entry
    std::map<std::string, cairo_surface_t*> iconSurfaces_;  // "<icon>|<node>": freed on refresh / close
};

}  // namespace codenamemeep
