// modules/settings/About.qml: two ContentSections ("Distro" from
// SystemInfo, "Dotfiles" for miipium/codenamemeep), each an 80 px logo beside a
// title and a link, over a Flow of RippleButtonWithIcon link buttons. A third,
// "Updates", has only buttons (not in the rice).
#pragma once

#include <cairo.h>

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
    std::string update{};  // "shell" or "system": runs data/scripts/update.sh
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
    double height = 0;
};

// The command an update button runs: update.sh in the configured terminal
// (apps.terminal), where sudo can ask for the password.
std::vector<std::string> updateCommand(const SettingsEnv& env, const std::string& what);

class AboutPage : public SettingsPage {
public:
    AboutPage(const SettingsEnv& env, SettingsHost& host);
    ~AboutPage() override;

    bool forceWidth() const override { return true; }
    // Laid out at the column's position (window coordinates), for tests.
    const std::vector<AboutSection>& sections();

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
};

}  // namespace codenamemeep
