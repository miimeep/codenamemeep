// The quick toggles (quickToggles/AndroidQuickPanel.qml, ClassicQuickPanel.qml
// and their toggle models) and QuickSliders.qml.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "bar/svgicon.h"
#include "rightbar/env.h"
#include "rightbar/panelui.h"

namespace codenamemeep {

// QuickToggleModel.qml
struct QuickToggle {
    std::string name;
    std::string status;  // empty: On / Off
    std::string tooltip;
    std::string icon = "close";
    bool hasStatus = true;
    bool available = true;
    bool toggled = false;
    std::function<void()> action;  // mainAction
    std::function<void()> alt;     // the menu, or altAction
};

enum class RightDialog { None, Wifi, Bluetooth, NightLight, AudioOutput, AudioInput };

// availableToggleTypes
const std::vector<std::string>& quickToggleTypes();
struct QuickToggleSpec {
    std::string type;
    int size = 1;
    int index = -1;  // in the config's list; -1: unused
};
// toggleRowsForList
std::vector<std::vector<QuickToggleSpec>> quickToggleRows(const std::vector<QuickToggleSpec>& toggles, int columns);

// QuickToggleButton.qml: a 40 px GroupButton with a 22 px symbol, `extra` wider while pressed.
void drawQuickToggleButton(PanelUi& ui, FxKey id, const Rect& rect, const std::string& icon, bool toggled,
                           Zone zone, const std::function<void(const Rect&, const Color&)>& drawIcon = {});

class QuickPanel {
public:
    QuickPanel(PanelUi& ui, RightEnv& env, std::function<void(RightDialog)> openDialog);

    bool android() const;
    bool slidersShown() const;
    double slidersHeight() const;
    void drawSliders(const Rect& r);

    bool editMode = false;

    // Within a frame: the animated height.
    double height(double width);
    void draw(double x, double y, double width, double height);
    // Whether the config's toggles need state that must be read.
    std::vector<std::string> shownTypes() const;

    QuickToggle toggle(const std::string& type) const;

private:
    std::vector<QuickToggleSpec> used() const;
    std::vector<QuickToggleSpec> unused(const std::vector<QuickToggleSpec>& used) const;
    int columns() const;
    void drawRows(const std::vector<std::vector<QuickToggleSpec>>& rows, double x, double y, double cell, double opacity,
                  bool used);
    void drawAndroid(const QuickToggleSpec& spec, const Rect& rect, size_t row, size_t column, double opacity);
    void drawClassic(double x, double y);
    void edit(const QuickToggleSpec& spec, int change);  // 0 enable/disable, 2 size, -1/1 move
    double classicWidth() const;
    std::vector<std::string> classicTypes() const;

    PanelUi& ui_;
    RightEnv& env_;
    std::function<void(RightDialog)> openDialog_;
    std::map<size_t, int> clickIndex_;  // by row
    int classicClick_ = -1;
    SvgIcon warpIcon_;
    bool settled_ = false;  // the first frame has no opening fades
};

}  // namespace codenamemeep
