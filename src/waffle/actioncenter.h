// WaffleActionCenter.qml / ActionCenterContent.qml: the waffle family's quick
// settings (GlobalStates.sidebarLeftOpen): the media pane while a player
// exists, then the toggles (3 x 2 a page), the brightness and volume sliders
// and the battery/settings footer. The toggles' models are the right
// sidebar's (QuickToggle); their menus open the apps.* tools, since the
// stacked pages (Wi-Fi, Bluetooth, mixer) are not ported.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "bar/system.h"
#include "rightbar/quickpanel.h"
#include "services/mpris.h"
#include "ui/anim.h"
#include "ui/panelview.h"
#include "waffle/kit.h"

namespace codenamemeep {

// ActionCenterTogglesDelegateChooser: the Fluent icon and whether the toggle has a menu.
struct WaffleToggleLook {
    std::string icon;
    bool hasMenu = false;
    bool nameIsStatus = false;  // network, bluetooth: the name is the status text
};
struct WaffleToggleState {
    NetworkInfo network;
    BluetoothInfo bluetooth;
    AudioInfo audio;
    bool nightLight = false;
    bool silent = false;
    bool osk = false;
    std::string powerProfile;
};
WaffleToggleLook waffleToggleLook(const std::string& type, const WaffleToggleState& state);

class ActionCenterView : public PanelView {
public:
    struct Env {
        std::function<std::vector<std::string>()> toggleTypes;  // waffles.actionCenter.toggles
        std::function<QuickToggle(const std::string& type)> toggle;
        std::function<WaffleToggleState()> state;
        std::function<double()> brightness;  // -1: none
        std::function<void(double)> setBrightness;
        std::function<AudioInfo()> audio;
        std::function<void(double)> setVolume;
        std::function<void()> toggleMute;
        std::function<void()> openMixer;
        std::function<BatteryInfo()> battery;
        std::function<const MprisPlayer*()> player;
        std::function<std::pair<std::string, std::string>(const MprisPlayer&)> playerApp;  // name, icon
        std::function<void(int)> media;  // -1 previous, 0 toggle, 1 next
        std::function<void()> openSettings;
        std::function<void()> close;
    };

    ActionCenterView(WaffleKit& kit, Env env);
    ~ActionCenterView() override { kit_.release(fx_); }

    void beginClose();
    bool done(Clock::time_point now) const { return closing_ && !slide_.running(now); }

    PanelLayer layer() const override;
    void setSize(double width, double height) override;
    void draw(cairo_t* cr, Clock::time_point now) override;
    int timeoutMs(Clock::time_point now) const override;
    void pointerMotion(double x, double y) override;
    void pointerLeave() override;
    void press(double x, double y, uint32_t button) override;
    void release(double x, double y, uint32_t button) override;
    void scroll(double dx, double dy, double steps) override;
    bool key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) override;
    void focusLost() override;

    static constexpr double kWidth = 360;  // the pane, with its border
    double contentHeight() const;
    int pages() const;

private:
    struct Target {
        enum class Kind { None, ToggleMain, ToggleMenu, Page, BrightnessSlider, VolumeSlider, Mute, Mixer, Settings,
                          Battery, MediaPrev, MediaPlay, MediaNext };
        Kind kind = Kind::None;
        int index = -1;
        Rect rect;
    };
    double mediaHeight() const;
    double mainHeight() const;
    void drawMedia(cairo_t* cr, const Rect& r, const MprisPlayer& player);
    void drawMain(cairo_t* cr, const Rect& r);
    const Target* targetAt(double x, double y) const;
    WButtonState stateOf(const Target& t) const;
    void dragSlider(const Target& t, double x);
    void activate(const Target& t, uint32_t button);

    WaffleKit& kit_;
    Effects fx_;  // this view's animations
    Env env_;
    double width_ = 0, height_ = 0;
    Tween slide_;
    bool closing_ = false;
    bool inside_ = false;
    double px_ = -1, py_ = -1;
    double downX_ = -1, downY_ = -1;
    uint32_t downButton_ = 0;
    bool pressed_ = false;
    Target::Kind dragKind_ = Target::Kind::None;
    Rect dragRect_;
    int page_ = 0;
    std::vector<Target> targets_;
};

}  // namespace codenamemeep
