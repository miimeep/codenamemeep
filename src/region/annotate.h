// Drawing on a screen snip before it is copied or saved (right button in the
// region selector). A port of the capture editor of end4pC
// (github.com/pctrade/end4pC, src/parts/08b_capture.inc, GPL-3.0): select,
// arrow, line, rectangle, ellipse, brush, text, numbered marker and pixelate,
// with undo and redo. No Wayland and no processes; all coordinates are the
// screen's logical ones.
#pragma once

#include <cairo/cairo.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "foundation/i18n.h"
#include "foundation/theme.h"
#include "ui/paint.h"
#include "ui/types.h"

namespace codenamemeep {

class Annotator {
public:
    enum class Tool { Select, Arrow, Line, Rectangle, Ellipse, Brush, Text, Number, Pixelate };
    // Toolbar buttons; 0..8 are the tools.
    static constexpr int kUndo = 9, kRedo = 10, kCopy = 11, kSave = 12, kClose = 13, kButtonCount = 14;
    enum class Result { None, Copy, Save, Close };
    enum class Cursor { Default, Pointer, Crosshair, Text, Move, ResizeNs, ResizeEw, ResizeNwse, ResizeNesw };
    static constexpr int kColors = 6;
    static constexpr int kSizes = 3;

    struct Item {
        Tool type = Tool::Arrow;
        double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        std::vector<std::pair<double, double>> points;  // Brush
        int color = 0;
        int size = 1;
        std::string text;
        int number = 0;
        std::shared_ptr<cairo_surface_t> mosaic;  // Pixelate
        int block = 10;                           // its block, in picture pixels
        double pixelsW = 1, pixelsH = 1;          // the picture pixels it covers
    };

    // `frame`: the frozen screen, any size, covering width x height.
    Annotator(cairo_surface_t* frame, double width, double height, Rect selection);

    void draw(cairo_t* cr, const Theme& theme, const Translation& tr, const TextMeasurer& measurer) const;
    void motion(double x, double y);
    void leave();
    void press(double x, double y);
    Result release(double x, double y);
    Result key(uint32_t keysym, const std::string& utf8, const KeyModifiers& mods);
    // The right button: closes while there is nothing to lose.
    Result rightClick() const { return items_.empty() ? Result::Close : Result::None; }
    Cursor cursor() const;

    // The selection with the drawing on it, at the picture's resolution.
    bool writePng(const std::string& path);

    // State, for tests.
    Tool tool() const { return tool_; }
    Rect selection() const { return selection_; }
    const std::vector<Item>& items() const { return items_; }
    bool editingText() const { return editing_ >= 0; }

    // Layout, for drawing and hit testing.
    struct Layout {
        Rect bar;
        Rect buttons[kButtonCount];
        bool hasStyle = false;
        Rect style;
        Rect dots[kColors + kSizes];
    };
    Layout layout() const;

private:
    enum class Drag { None, Create, Move, Resize, Draw };
    int buttonAt(double x, double y) const;
    int styleAt(double x, double y) const;
    int handleAt(double x, double y) const;
    std::pair<double, double> handle(int index) const;
    void commitText();
    void undo();
    void redo();
    void pixelate(Item& item) const;
    static void paintItem(cairo_t* cr, const Item& item, bool editing);
    Result click(int button);

    cairo_surface_t* frame_;
    double width_, height_;
    Rect selection_;
    Tool tool_ = Tool::Arrow;
    int color_ = 0;
    int size_ = 1;
    std::vector<Item> items_;
    std::vector<Item> redo_;
    int editing_ = -1;  // the text being typed
    Drag drag_ = Drag::None;
    int handle_ = -1;
    Rect start_;
    double anchorX_ = 0, anchorY_ = 0;
    double pointerX_ = -1, pointerY_ = -1;
    int hover_ = -1;
    int hoverStyle_ = -1;
};

}  // namespace codenamemeep
