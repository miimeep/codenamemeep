// modules/settings/BarConfig.qml. Module 20 ports its "Tray" section (two
// ConfigSwitches); the page's other sections come with the remaining pages
// (Module 23b).
#pragma once

#include <string>
#include <vector>

#include "settings/settings.h"

namespace codenamemeep {

// ConfigSwitch: a 40 px RippleButton row with an icon, a label and a StyledSwitch.
struct SettingsSwitchRow {
    Rect rect;
    Rect icon;
    Rect text;
    Rect toggle;  // StyledSwitch, 39 x 24
    std::string symbol;
    std::string label;
    std::string key;  // the Config.options path
    bool fallback = false;
};

struct SettingsSection {
    std::string symbol;
    std::string title;
    Rect headerIcon;
    Rect headerText;
    std::vector<SettingsSwitchRow> rows;
};

class BarPage : public SettingsPage {
public:
    BarPage(const SettingsEnv& env, SettingsHost& host);

    bool forceWidth() const override { return true; }
    // Laid out at the column's position (window coordinates), for tests.
    const std::vector<SettingsSection>& sections();

protected:
    double layoutColumn(double x, double y, double width) override;
    void drawColumn(cairo_t* cr, int scale) override;
    void columnHover(double x, double y) override;
    void columnPress(double x, double y, uint32_t button) override;
    void columnRelease(double x, double y, uint32_t button) override;

private:
    struct Target {
        int section = -1;
        int row = -1;
    };
    Target targetAt(double x, double y) const;
    bool checked(const SettingsSwitchRow& row) const;

    std::vector<SettingsSection> sections_;
    Target hovered_;
    Target pressed_;
    double pressX_ = -1;
    double pressY_ = -1;
};

// StyledSwitch at `r` (its height sets the scale); `down` follows the row.
void drawSettingsSwitch(cairo_t* cr, Effects& fx, FxKey key, const Rect& r, bool checked, bool down, const Theme& theme);

}  // namespace codenamemeep
