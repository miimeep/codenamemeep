// The input side of the right sidebar's widgets: while a widget draws, it adds
// the zones that react to the pointer (MouseArea, RippleButton, GroupButton),
// and events go to the zones of the last frame. Also the few controls every
// part of the sidebar uses. Freed with the sidebar.
#pragma once

#include <cairo/cairo.h>

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "foundation/i18n.h"
#include "foundation/theme.h"
#include "ui/effects.h"
#include "ui/paint.h"
#include "ui/types.h"

namespace codenamemeep {

struct Zone {
    FxKey id = 0;
    Rect rect;
    std::function<void()> press;   // left button down (downAction)
    std::function<void()> click;   // left button up, still inside
    std::function<void()> alt;     // right button down
    std::function<void()> hold;    // onPressAndHold; there is no click after it
    std::function<void(double x, double y)> drag;  // left button down and moving
    std::function<void(double steps, bool detents)> wheel;
    std::string tooltip;  // StyledToolTip while hovered; <b> and <i> are allowed
    FxKey parent = 0;     // the button this zone lies on: it stays hovered
};

// A list that scrolls by itself (Flickable): where it is going, and where the
// scroll bar was grabbed.
struct ScrollState {
    double target = 0;
    double grab = 0;
};

struct ButtonLook {
    Color rest, hover, ripple;
    double radius = 0;
    bool enabled = true;
};

class PanelUi {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr int kHoldMs = 800;  // QStyleHints::mousePressAndHoldInterval

    PanelUi(const Theme& theme, const Translation& translation) : theme(theme), translation(translation) {}

    // A frame: everything drawn between them has its zones replaced.
    void begin(cairo_t* cr, const Rect& window, Clock::time_point now);
    void end();
    bool animating() const { return fx.running(); }

    // Zones added later lie on top. Inside a clip only the visible part counts.
    void add(Zone zone);
    // A zone that takes everything under it (a scrim, a popup).
    void block(FxKey id, const Rect& rect, std::function<void()> press = {});
    void pushClip(const Rect& rect, double radius = 0);
    void popClip();

    bool hovered(FxKey id) const { return id && (hover_ == id || hoverParent_ == id); }
    bool down(FxKey id) const { return id && pressed_ == id; }
    double pressX() const { return pressX_; }
    double pressY() const { return pressY_; }

    // RippleButton's background (its opacity while disabled is up to the caller).
    void button(Zone zone, const ButtonLook& look);
    // DialogButton: 36 px tall, 14 px padding. Returns nothing; see dialogButtonWidth.
    double dialogButtonWidth(const std::string& text) const;
    void dialogButton(FxKey id, const Rect& rect, const std::string& text, std::function<void()> click,
                      bool enabled = true, const ButtonLook* look = nullptr, const Color* textColor = nullptr);
    // StyledSlider of `track` height; `moved` gets 0..1.
    void slider(FxKey id, const Rect& rect, double position, double track, const std::vector<double>& stops,
                const std::function<std::string(double)>& tooltip, std::function<void(double)> moved,
                const std::vector<double>& dividers = {});
    void text(const std::string& text, double size, const Rect& box, const Color& color, HAlign align = HAlign::Left,
              bool elide = true);
    // StyledSwitch (39 x 24); `held`: the row it belongs to is pressed.
    void toggle(FxKey id, const Rect& rect, bool checked, bool held);
    // StyledListView's wheel handling: call it before drawing the items, which
    // go up by the returned amount, and scrollBar() after them.
    double scroll(FxKey id, ScrollState& state, const Rect& view, double contentHeight);
    void scrollBar(FxKey id, ScrollState& state, const Rect& view, double contentHeight, double offset);
    double textWidth(const std::string& text, double size) const;
    double textHeight(double size) const;
    std::string tr(std::string_view key) const { return translation.tr(key); }
    std::string tr(std::string_view key, const std::string& arg) const;

    // Events. They report whether a redraw is needed; anything handled asks for one.
    void motion(double x, double y);
    void leave();
    void press(double x, double y, uint32_t button);
    void release(double x, double y, uint32_t button);
    void wheel(double steps, bool detents);
    void tick(Clock::time_point now);
    int timeoutMs(Clock::time_point now) const;

    const Zone* zone(FxKey id) const;
    FxKey at(double x, double y) const;  // the top zone there
    const std::vector<Zone>& zones() const { return zones_; }
    double pointerX() const { return x_; }
    double pointerY() const { return y_; }

    const Theme& theme;
    const Translation& translation;
    TextMeasurer measurer;
    Effects fx;
    cairo_t* cr = nullptr;
    Rect window;
    Clock::time_point now{};
    bool dirty = true;
    bool active = true;  // the window has the keyboard

private:
    const Zone* top(double x, double y) const;
    void syncHover();
    void drawToolTip();

    std::vector<Zone> zones_;
    std::vector<Zone> building_;
    std::vector<Rect> clips_;
    struct Tip {
        std::string text;
        Rect anchor;
    };
    std::optional<Tip> tip_;
    bool inside_ = false;
    double x_ = -1;
    double y_ = -1;
    double pressX_ = 0;
    double pressY_ = 0;
    FxKey hover_ = 0;
    FxKey hoverParent_ = 0;
    FxKey pressed_ = 0;
    FxKey tapped_ = 0;  // pressed since the last frame
    bool retouch_ = false;
    std::optional<Clock::time_point> holdAt_;
};

// RowLayout of a ButtonGroup: `preferred` widths fitted into `total`. Only the
// buttons next to the last pressed one (`clickIndex`) grow and shrink.
std::vector<double> buttonGroupWidths(const std::vector<double>& preferred, int clickIndex, double total);

}  // namespace codenamemeep
