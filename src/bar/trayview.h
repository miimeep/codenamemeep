// The tray's pictures and popups (SysTray.qml, SysTrayItem.qml, StyledPopup.qml,
// PopupToolTip.qml): no Wayland here, so the geometry and drawing are testable.
#pragma once

#include <cairo/cairo.h>

#include <cstdint>
#include <functional>
#include <list>
#include <string>
#include <vector>

#include "foundation/color.h"
#include "foundation/theme.h"
#include "services/tray.h"
#include "ui/effects.h"
#include "ui/types.h"

namespace codenamemeep {

// SysTrayItem's IconImage, and the Desaturate (0.8) + ColorOverlay
// (colOnLayer0 at 10 %) it is drawn through when `tray.monochromeIcons`.
class TrayIcons {
public:
    // The item's picture at `pixels` (a new surface; nullptr: nothing to show).
    using Loader = std::function<cairo_surface_t*(const TrayItem& item, int pixels)>;

    explicit TrayIcons(Loader loader) : loader_(std::move(loader)) {}
    ~TrayIcons() { clear(); }
    TrayIcons(const TrayIcons&) = delete;
    TrayIcons& operator=(const TrayIcons&) = delete;

    // `tint` empty (alpha 0): the icon as is.
    cairo_surface_t* get(const TrayItem& item, int pixels, const Color& tint);
    void clear();
    size_t size() const { return entries_.size(); }
    // At most this many pictures, the least recently used go first.
    static constexpr size_t kCapacity = 24;

private:
    struct Entry {
        std::string key;
        uint64_t serial = 0;
        int pixels = 0;
        Color tint;
        cairo_surface_t* surface = nullptr;  // nullptr: the item shows nothing
    };
    Loader loader_;
    std::list<Entry> entries_;  // most recently used first
};

// Desaturate { desaturation: 0.8 } then ColorOverlay { color } on an ARGB32 surface.
void tintTrayIcon(cairo_surface_t* surface, const Color& overlay);
// An IconPixmap as a surface of `pixels` square (smoothly scaled, as
// QImage::scaled with Qt::SmoothTransformation).
cairo_surface_t* trayPixmapSurface(const TrayPixmap& pixmap, int pixels);

inline constexpr double kTrayItemSize = 20;       // SysTrayItem implicit size
inline constexpr double kTrayColumnSpacing = 15;  // SysTray's GridLayout
inline constexpr double kTrayPopupSpacing = 10;   // the overflow grid
inline constexpr double kTrayPopupMargin = 10;    // StyledPopup's popupBackground.margin

// StyledPopup around the overflow grid (columns: ceil(sqrt(n))). `background`
// is in the window, which has elevationMargin around it.
struct TrayPopupLayout {
    double windowWidth = 0;
    double windowHeight = 0;
    Rect background;
    std::vector<Rect> cells;  // in the window
};
TrayPopupLayout layoutTrayPopup(size_t count, double elevationMargin);

// The SysTrayItem picture centred in its cell.
void drawTrayItem(cairo_t* cr, TrayIcons& icons, const TrayItem& item, const Rect& cell, const Color& tint, int scale);

// The overflow popup: shadow, background (m3surfaceContainer, rounding.small,
// colLayer0Border) and the unpinned icons.
void drawTrayPopup(cairo_t* cr, const Theme& theme, const TrayPopupLayout& layout, TrayIcons& icons,
                   const std::vector<const TrayItem*>& items, const Color& tint, int scale);

// PopupToolTip: a window of the content plus 10/5 margins; StyledToolTipContent
// (colTooltip, rounding.verysmall, 10/5 padding, smaller text) grows out of its
// bottom centre with elementMoveFast.
struct TrayToolTipLayout {
    double windowWidth = 0;
    double windowHeight = 0;
    Rect background;  // fully grown
    Rect text;
};
TrayToolTipLayout layoutTrayToolTip(double textWidth, double textHeight);
TextStyle trayToolTipStyle(const Theme& theme);
// `fx` holds the growth; returns while it runs (between fx.begin/end).
void drawTrayToolTip(cairo_t* cr, const Theme& theme, const TrayToolTipLayout& layout, const std::string& text,
                     Effects& fx);

}  // namespace codenamemeep
