// The right sidebar's dialogs (WindowDialog.qml in SidebarRightContent.qml's
// ToggleDialogs): Wi-Fi, Bluetooth, eye protection and the volume mixer. One
// is shown at a time; what it needs is made when it opens and freed when its
// closing animation ends.
#pragma once

#include <chrono>
#include <memory>
#include <optional>
#include <string>

#include "overlay/mixerview.h"
#include "rightbar/env.h"
#include "rightbar/lineedit.h"
#include "rightbar/panelui.h"
#include "rightbar/quickpanel.h"
#include "ui/anim.h"

namespace codenamemeep {

class RightDialogs {
public:
    using Clock = std::chrono::steady_clock;

    RightDialogs(PanelUi& ui, RightEnv& env);
    ~RightDialogs() { password_.clear(); }

    void open(RightDialog kind);
    void dismiss();
    bool shown() const { return show_; }                       // takes the keys
    bool visible() const { return kind_ != RightDialog::None; }  // also while it closes
    RightDialog kind() const { return kind_; }

    // Over the whole sidebar `card`.
    void draw(const Rect& card, double radius);
    // Returns whether the dialog used the key.
    bool key(uint32_t keysym, const std::string& text, KeyModifiers mods);
    void paste(const std::string& text) { password_.paste(text); }
    void tick(Clock::time_point now);
    int timeoutMs(Clock::time_point now) const;
    void audioChanged();
    // A shown dialog whose only moving part is its progress bar.
    std::optional<Rect> progressRect() const { return progressRect_; }
    void drawProgressOnly();

    void setMixer(MixerData data);  // tests

private:
    struct Frame {
        Rect box;    // the dialog
        double x;    // its content
        double w;
        double bottom;  // y of the button row
    };

    double contentHeight() const;  // the dialog's implicit height, where opening starts
    double sectionHeight() const;
    void drawTitle(const Frame& f, const std::string& title);
    void drawSeparator(double x, double y, double w);
    void drawButtons(const Frame& f, const char* detailsApp);
    void drawProgress(double x, double y, double w);
    // A DialogListItem's background, height animation and clip; returns its height.
    double beginItem(FxKey id, double y, const Frame& f, double height, bool active, bool enabled, std::function<void()> click);
    void endItem();

    void drawWifi(const Frame& f);
    void drawBluetooth(const Frame& f);
    void drawNightLight(const Frame& f);
    void drawVolume(const Frame& f);
    void drawPopup(const Rect& combo);
    void drawPasswordField(const Rect& r);
    void switchRow(size_t index, double x, double y, double w, const char* icon, const std::string& text, bool checked,
                   const std::string& tooltip, std::function<void(bool)> changed);
    void connectWithPassword();

    PanelUi& ui_;
    RightEnv& env_;
    RightDialog kind_ = RightDialog::None;
    bool show_ = false;
    bool move_ = false;  // show_ changed: animate from the next frame on
    Tween height_;
    Tween y_;
    Clock::time_point progressStart_{};
    bool progress_ = false;
    std::optional<Rect> progressRect_;
    ScrollState scroll_;

    LineEdit password_;
    std::string passwordSsid_;
    bool cursorDrawn_ = false;

    std::vector<std::string> expanded_;  // Bluetooth devices, by path

    MixerData mixer_;
    std::unique_ptr<MixerIcons> icons_;
    bool popup_ = false;
    int dragged_ = -1;  // the stream whose slider is held
    double draggedValue_ = 0;
    int sentPercent_ = -1;
};

}  // namespace codenamemeep
