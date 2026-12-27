// modules/settings/About.qml: two ContentSections ("Distro" from
// SystemInfo, "Dotfiles" for miipium/codenamemeep), each an 80 px logo beside a
// title and a link, over a Flow of RippleButtonWithIcon link buttons. A third,
// "Updates", has only buttons (not in the rice).
#pragma once

#include <cairo.h>

#include <memory>
#include <string>
#include <vector>

#include "settings/settings.h"

namespace codenamemeep {

struct AboutButton {
    Rect rect;
    Rect icon;
    Rect text;
    std::string symbol;
    std::string label;
    bool fill = true;
    std::string url{};
    std::string update{};  // "check", "yes", "no" or "system"
    bool below = false;    // on its own row under the note
};

struct AboutSection {
    std::string title;
    std::string symbol;
    Rect headerIcon;
    Rect headerText;
    Rect logo;  // IconImage, 80 x 80
    Rect name;
    Rect link;
    std::string nameText;
    std::string linkText;
    std::vector<AboutButton> buttons;
    Rect note;  // a line under the buttons
    std::string noteText;
    Rect bar;            // the update's progress bar (empty: none)
    Rect barText;        // its percentage
    int percent = -1;    // -1: no bar
    double height = 0;
};

// "Update System": update.sh in the configured terminal (apps.terminal), where
// sudo can ask for the password.
std::vector<std::string> systemUpdateCommand(const SettingsEnv& env);
// update.sh "check" (captured) or "apply" (detached, reports to env.updateStatus).
std::vector<std::string> shellUpdateCommand(const SettingsEnv& env, const std::string& mode);

class AboutPage : public SettingsPage {
public:
    AboutPage(const SettingsEnv& env, SettingsHost& host);
    ~AboutPage() override;

    bool forceWidth() const override { return true; }
    // Laid out at the column's position (window coordinates), for tests.
    const std::vector<AboutSection>& sections();

    // The codenamemeep update, from "Check for updates" to the finished bar.
    enum class Update { Idle, Checking, Current, CheckFailed, Available, Declined, Updating, Done, Failed };
    Update updateState() const { return update_; }
    int timeoutMs(Clock::time_point now) const override;
    bool tick(Clock::time_point now) override;

protected:
    double layoutColumn(double x, double y, double width) override;
    void drawColumn(cairo_t* cr, int scale) override;
    void columnHover(double x, double y) override;
    void columnPress(double x, double y, uint32_t button) override;
    void columnRelease(double x, double y, uint32_t button) override;

private:
    struct Target {
        int section = -1;
        int button = -1;  // -1: the link
    };
    Target targetAt(double x, double y) const;
    void setUpdate(Update state, int percent = 0);
    void updateClicked(const std::string& action);
    bool readStatus();  // true when the state or percentage changed
    void build(double width);
    cairo_surface_t* logo(size_t section, int scale);

    // Relative to the column's top-left; offset by layoutColumn.
    std::vector<AboutSection> relative_;
    std::vector<AboutSection> placed_;
    double builtWidth_ = -1;
    double columnHeight_ = 0;

    // IconImage sources, decoded lazily at the drawn scale; freed with the page.
    std::vector<std::filesystem::path> logoFiles_;
    std::vector<cairo_surface_t*> logos_;
    std::vector<int> logoScales_;

    Target hovered_;
    Target pressed_;
    double pressX_ = -1;
    double pressY_ = -1;

    Update update_ = Update::Idle;
    int percent_ = 0;
    Clock::time_point pollAt_{};
    Clock::time_point startedAt_{};
    // The check's callback outlives a page switch; it looks here first.
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace codenamemeep
