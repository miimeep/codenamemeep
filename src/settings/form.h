// The shared Settings page widgets (modules/common/widgets): ContentSection,
// ContentSubsection, ConfigSwitch, ConfigSpinBox, ConfigSelectionArray,
// ConfigRow, MaterialTextArea and the few one-off rows the *Config.qml pages
// use. A page is a tree of FormItems bound to Config.options keys; FormPage
// lays it out as the QML layouts do, draws it and writes the options back
// through the host, as each widget's on...Changed handler does.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "rightbar/lineedit.h"
#include "settings/settings.h"

namespace codenamemeep {

struct FormOption {
    std::string icon;
    std::string label;  // displayName (already translated)
    json value;
};

using FormPredicate = std::function<bool(const SettingsStore&)>;

struct FormItem {
    enum class Kind {
        Section,     // ContentSection (icon, text = title)
        Subsection,  // ContentSubsection (text = title, tooltip = the info symbol's)
        Switch,      // ConfigSwitch
        Spin,        // ConfigSpinBox
        Selection,   // ConfigSelectionArray
        TextArea,    // MaterialTextArea
        Row,         // ConfigRow (RowLayout, spacing 4; `uniform` cells)
        PlainRow,    // Row: children at their implicit widths, no spacing
        Hint,        // a StyledText line (smallie, subtext) and an optional button on its right
        Notice,      // NoticeBox
        Label,       // ContentSubsectionLabel
    };
    Kind kind = Kind::Section;
    std::string icon;
    std::string text;
    std::string tooltip;
    std::string key;  // Config.options path
    std::string placeholder;
    double from = 0;
    double to = 100;
    double step = 1;
    double factor = 1;  // Spin: the box shows key * factor and writes value / factor
    bool uniform = false;
    bool wrap = true;  // TextArea: TextEdit.Wrap (else NoWrap)
    bool fillWidth = true;
    std::vector<FormOption> options;
    // Selection: `currentValue` and the write of onSelected, when they are not the key itself.
    std::function<json(const SettingsStore&)> current;
    std::function<void(const json&, const std::function<void(const std::string&, const json&)>&)> select;
    // Hint: the RippleButtonWithIcon on the right (materialIcon, mainText) and its action.
    std::string buttonIcon;
    std::string buttonText;
    std::string buttonTooltip;
    std::function<std::string(const SettingsStore&)> url;
    FormPredicate enabled;  // also disables the children
    FormPredicate visible;
    std::vector<FormItem> children;

    // Layout, in window coordinates (FormPage fills these in).
    bool shown = true;
    bool active = true;
    Rect rect;
    Rect icon1;       // the symbol (Switch/Spin/Section/Subsection info)
    Rect label;       // the text
    Rect control;     // switch, spin box, text area background, hint button
    std::vector<Rect> cells;              // Selection buttons
    std::vector<std::pair<bool, bool>> ends;  // Selection: leftmost/rightmost on their line
    int focusIndex = -1;  // TextArea / Spin: index into FormPage's editors
};

// JavaScript's == for option values (false == 0, "1" == 1).
bool looseEquals(const json& a, const json& b);

// Builders, so pages read like their QML.
FormItem formSection(std::string icon, std::string title, std::vector<FormItem> children);
FormItem formSubsection(std::string title, std::vector<FormItem> children, std::string tooltip = {});
FormItem formSwitch(std::string icon, std::string text, std::string key, std::string tooltip = {});
FormItem formSpin(std::string icon, std::string text, std::string key, double from, double to, double step,
                  double factor = 1);
FormItem formSelection(std::string key, std::vector<FormOption> options);
FormItem formTextArea(std::string placeholder, std::string key, bool wrap = true);
FormItem formRow(bool uniform, std::vector<FormItem> children);
FormItem formPlainRow(std::vector<FormItem> children);
FormItem formHint(std::string text);
FormItem formNotice(std::string icon, std::string text);
FormItem formLabel(std::string text);
FormItem when(FormItem item, FormPredicate enabled);
FormItem showIf(FormItem item, FormPredicate visible);
FormItem notFilling(FormItem item);

class FormPage : public SettingsPage {
public:
    FormPage(const SettingsEnv& env, SettingsHost& host, std::vector<FormItem> items);

    bool forceWidth() const override { return true; }
    const std::vector<FormItem>& items();  // laid out at the current viewport (tests)

    bool key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) override;
    void paste(const std::string& text) override;
    int timeoutMs(Clock::time_point now) const override;
    bool tick(Clock::time_point now) override;
    bool textFocused() const override;

    // For tests: the item under a point and the focused editor's text.
    const FormItem* itemAt(double x, double y) const;
    std::string editorText() const;

protected:
    double layoutColumn(double x, double y, double width) override;
    void drawColumn(cairo_t* cr, int scale) override;
    void drawOverlay(cairo_t* cr) override;
    void columnHover(double x, double y) override;
    void columnPress(double x, double y, uint32_t button) override;
    void columnRelease(double x, double y, uint32_t button) override;

private:
    struct Hit {
        FormItem* item = nullptr;
        int part = -1;  // Selection: option; Spin: 0 down, 1 up, 2 text; Hint: 0 button
        bool operator==(const Hit& o) const { return item == o.item && part == o.part; }
    };
    struct Editor {
        LineEdit edit;
        FormItem* item = nullptr;
    };

    double implicitWidth(const FormItem& item) const;
    double layoutItem(FormItem& item, double x, double y, double width, bool active);
    double layoutChildren(std::vector<FormItem>& items, double x, double y, double width, double spacing, bool active);
    void layoutRow(FormItem& row, double x, double y, double width, bool active, double& height);
    void drawItem(cairo_t* cr, const FormItem& item);
    Hit hitAt(double x, double y);
    Hit hitIn(std::vector<FormItem>& items, double x, double y);
    void collectEditors(std::vector<FormItem>& items);
    void focusEditor(int index, double x);
    void syncEditors();
    void stepSpin(FormItem& item, int direction);
    void write(const std::string& key, const json& value);
    double spinValue(const FormItem& item) const;
    TextStyle labelStyle(const std::string& text) const;
    void drawIcon(cairo_t* cr, const std::string& name, double size, double fill, const Rect& box, const Color& color) const;

    std::vector<FormItem> items_;
    std::vector<std::unique_ptr<Editor>> editors_;
    int focused_ = -1;
    Hit hovered_;
    Hit pressed_;
    double pressX_ = -1;
    double pressY_ = -1;
    // SpinBox autoRepeat: after 300 ms, every 100 ms while an indicator is held.
    std::optional<Clock::time_point> repeatAt_;
    mutable bool cursorDrawn_ = false;
};

}  // namespace codenamemeep
