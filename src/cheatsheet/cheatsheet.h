// Cheatsheet.qml with its Keybinds page (CheatsheetKeybinds.qml,
// CheatsheetKeybindsCategory.qml, KeyboardKey.qml): Hyprland's binds that
// have a description, grouped by the "Category: " prefix, in columns that
// flow top to bottom and scroll sideways. The Elements (periodic table) page
// is not ported.
#pragma once

#include <cairo/cairo.h>

#include <functional>
#include <string>
#include <vector>

#include "foundation/i18n.h"
#include "foundation/store.h"
#include "foundation/theme.h"
#include "ui/paint.h"
#include "ui/types.h"

namespace codenamemeep {

struct HyprBind {
    int modmask = 0;
    std::string key;
    std::string description;
};

// `hyprctl binds -j` (socket `j/binds`).
std::vector<HyprBind> parseBindsJson(const std::string& text);
// HyprlandKeybinds.keybindCategories: description prefixes in first-seen order.
std::vector<std::string> bindCategories(const std::vector<HyprBind>& binds);

struct CheatsheetOptions {
    std::string superKey;  // cheatsheet.superKey
    bool splitButtons = false;
    double keySize = 12;
    double commentSize = 12;
};
CheatsheetOptions cheatsheetOptions(const SettingsStore& config);

struct CheatLine {
    std::vector<std::string> mods;  // KeyboardKey texts before the "+"
    std::string key;                // "" when blacklisted (SUPER_L / SUPER_R)
    std::string comment;
};
struct CheatCategory {
    std::string title;
    std::vector<CheatLine> lines;
};
// The categories as shown (empty ones dropped, "Uncategorized" last).
std::vector<CheatCategory> cheatsheetCategories(const std::vector<HyprBind>& binds, const CheatsheetOptions& options);

class CheatsheetView {
public:
    struct Env {
        std::function<void()> hide;
    };
    CheatsheetView(const Theme& theme, const Translation& tr, const TextMeasurer& measurer,
                   std::vector<CheatCategory> categories, CheatsheetOptions options, Env env);

    void setSize(double width, double height);
    Rect background() const { return background_; }
    void draw(cairo_t* cr) const;
    void pointerMotion(double x, double y);
    void pointerLeave();
    void press(double x, double y);
    void release(double x, double y);
    void scroll(double delta);  // wheel: the Flickable only moves sideways
    bool key(uint32_t keysym);

    bool needsDraw = true;

private:
    struct Placed {
        size_t category = 0;
        Rect rect;
        double bindWidth = 0;  // maxBindWidth
    };
    double keyWidth(const std::string& text) const;
    double keyHeight() const;
    void drawKey(cairo_t* cr, const std::string& text, double x, double centerY) const;

    const Theme& theme_;
    const Translation& tr_;
    const TextMeasurer& measurer_;
    std::vector<CheatCategory> categories_;
    CheatsheetOptions options_;
    Env env_;
    Rect background_;
    Rect toolbar_;
    Rect tab_;
    Rect content_;   // the page's clip (inside its rounding.small margin)
    Rect close_;
    std::vector<Placed> placed_;
    double contentWidth_ = 0;
    double scrollX_ = 0;
    bool closeHovered_ = false;
    bool closePressed_ = false;
    bool pressedOutside_ = false;
};

}  // namespace codenamemeep
