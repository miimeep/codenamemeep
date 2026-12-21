#include "bar/trayview.h"

#include <algorithm>
#include <cmath>

namespace codenamemeep {

namespace {

enum TrayFx : unsigned { kFxToolTipGrow };

}  // namespace

// ---------------------------------------------------------------- icons

cairo_surface_t* TrayIcons::get(const TrayItem& item, int pixels, const Color& tint) {
    const std::string key = item.key();
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        if (it->key != key || it->pixels != pixels) continue;
        if (it->serial == item.iconSerial && it->tint.r == tint.r && it->tint.g == tint.g && it->tint.b == tint.b
            && it->tint.a == tint.a) {
            entries_.splice(entries_.begin(), entries_, it);
            return entries_.front().surface;
        }
        if (it->surface) cairo_surface_destroy(it->surface);
        entries_.erase(it);  // an older picture of the same item
        break;
    }
    Entry entry;
    entry.key = key;
    entry.serial = item.iconSerial;
    entry.pixels = pixels;
    entry.tint = tint;
    entry.surface = loader_ ? loader_(item, pixels) : nullptr;
    if (entry.surface && tint.a > 0) tintTrayIcon(entry.surface, tint);
    entries_.push_front(entry);
    while (entries_.size() > kCapacity) {
        if (entries_.back().surface) cairo_surface_destroy(entries_.back().surface);
        entries_.pop_back();
    }
    return entries_.front().surface;
}

void TrayIcons::clear() {
    for (Entry& e : entries_) {
        if (e.surface) cairo_surface_destroy(e.surface);
    }
    entries_.clear();
}

void tintTrayIcon(cairo_surface_t* surface, const Color& overlay) {
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS
        || cairo_image_surface_get_format(surface) != CAIRO_FORMAT_ARGB32) {
        return;
    }
    cairo_surface_flush(surface);
    unsigned char* data = cairo_image_surface_get_data(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    const int w = cairo_image_surface_get_width(surface);
    const int h = cairo_image_surface_get_height(surface);
    // Premultiplied throughout: both effects are linear in the colour.
    const double k = overlay.a;
    for (int y = 0; y < h; ++y) {
        auto* row = reinterpret_cast<uint32_t*>(data + static_cast<ptrdiff_t>(y) * stride);
        for (int x = 0; x < w; ++x) {
            const uint32_t p = row[x];
            const double a = static_cast<double>(p >> 24) / 255;
            if (a <= 0) continue;
            double r = static_cast<double>((p >> 16) & 0xff) / 255;
            double g = static_cast<double>((p >> 8) & 0xff) / 255;
            double b = static_cast<double>(p & 0xff) / 255;
            // Qt5Compat Desaturate: mix(rgba, vec3((r + g + b) / 3), desaturation)
            const double gray = (r + g + b) / 3;
            r += (gray - r) * 0.8;
            g += (gray - g) * 0.8;
            b += (gray - b) * 0.8;
            // ColorOverlay: mix(rgb / a, color.rgb, color.a) * a
            r += (overlay.r * a - r) * k;
            g += (overlay.g * a - g) * k;
            b += (overlay.b * a - b) * k;
            const auto byte = [](double v) {
                return static_cast<uint32_t>(std::clamp(std::lround(v * 255), 0L, 255L));
            };
            row[x] = (p & 0xff000000u) | (byte(r) << 16) | (byte(g) << 8) | byte(b);
        }
    }
    cairo_surface_mark_dirty(surface);
}

cairo_surface_t* trayPixmapSurface(const TrayPixmap& pixmap, int pixels) {
    if (pixmap.width <= 0 || pixmap.height <= 0 || pixels <= 0) return nullptr;
    if (pixmap.argb.size() != static_cast<size_t>(pixmap.width) * static_cast<size_t>(pixmap.height) * 4) return nullptr;
    cairo_surface_t* source = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixmap.width, pixmap.height);
    if (cairo_surface_status(source) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(source);
        return nullptr;
    }
    unsigned char* data = cairo_image_surface_get_data(source);
    const int stride = cairo_image_surface_get_stride(source);
    for (int y = 0; y < pixmap.height; ++y) {
        auto* row = reinterpret_cast<uint32_t*>(data + static_cast<ptrdiff_t>(y) * stride);
        for (int x = 0; x < pixmap.width; ++x) {
            const uint8_t* p = &pixmap.argb[(static_cast<size_t>(y) * static_cast<size_t>(pixmap.width)
                                             + static_cast<size_t>(x)) * 4];
            const uint32_t a = p[0];
            const auto pre = [a](uint32_t c) { return (c * a + 127) / 255; };
            row[x] = (a << 24) | (pre(p[1]) << 16) | (pre(p[2]) << 8) | pre(p[3]);
        }
    }
    cairo_surface_mark_dirty(source);
    if (pixmap.width == pixels && pixmap.height == pixels) return source;
    cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixels, pixels);
    cairo_t* cr = cairo_create(out);
    cairo_scale(cr, static_cast<double>(pixels) / pixmap.width, static_cast<double>(pixels) / pixmap.height);
    cairo_set_source_surface(cr, source, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(source);
    return out;
}

// ---------------------------------------------------------------- drawing

void drawTrayItem(cairo_t* cr, TrayIcons& icons, const TrayItem& item, const Rect& cell, const Color& tint,
                  int scale) {
    const int pixels = static_cast<int>(kTrayItemSize) * std::max(1, scale);
    cairo_surface_t* icon = icons.get(item, pixels, tint);
    if (!icon) return;
    const double x = cell.x + (cell.w - kTrayItemSize) / 2;
    const double y = cell.y + (cell.h - kTrayItemSize) / 2;
    cairo_save(cr);
    cairo_translate(cr, x, y);
    const double s = kTrayItemSize / cairo_image_surface_get_width(icon);
    cairo_scale(cr, s, s);
    cairo_set_source_surface(cr, icon, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
}

TrayPopupLayout layoutTrayPopup(size_t count, double elevationMargin) {
    TrayPopupLayout l;
    const size_t columns = std::max<size_t>(1, static_cast<size_t>(std::ceil(std::sqrt(static_cast<double>(count)))));
    const size_t rows = count == 0 ? 0 : (count + columns - 1) / columns;
    const size_t usedColumns = std::min(columns, count);
    const double gridW = usedColumns == 0 ? 0 : usedColumns * kTrayItemSize + (usedColumns - 1) * kTrayPopupSpacing;
    const double gridH = rows == 0 ? 0 : rows * kTrayItemSize + (rows - 1) * kTrayPopupSpacing;
    l.background = {elevationMargin, elevationMargin, gridW + kTrayPopupMargin * 2, gridH + kTrayPopupMargin * 2};
    l.windowWidth = l.background.w + elevationMargin * 2;
    l.windowHeight = l.background.h + elevationMargin * 2;
    for (size_t i = 0; i < count; ++i) {
        const double col = static_cast<double>(i % columns);
        const auto row = static_cast<double>(i / columns);  // whole rows
        l.cells.push_back({l.background.x + kTrayPopupMargin + col * (kTrayItemSize + kTrayPopupSpacing),
                           l.background.y + kTrayPopupMargin + row * (kTrayItemSize + kTrayPopupSpacing),
                           kTrayItemSize, kTrayItemSize});
    }
    return l;
}

void drawTrayPopup(cairo_t* cr, const Theme& theme, const TrayPopupLayout& l, TrayIcons& icons,
                   const std::vector<const TrayItem*>& items, const Color& tint, int scale) {
    const double radius = theme.rounding.small;
    drawShadow(cr, l.background, radius, theme.color("colShadow"), 0.9 * theme.sizes.elevationMargin);
    fillRounded(cr, l.background, radius, theme.m3("m3surfaceContainer"));
    const Rect& b = l.background;
    cairo_new_path(cr);
    roundedRect(cr, {b.x + 0.5, b.y + 0.5, b.w - 1, b.h - 1}, radius - 0.5);
    setColor(cr, theme.color("colLayer0Border"));
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    for (size_t i = 0; i < items.size() && i < l.cells.size(); ++i) {
        drawTrayItem(cr, icons, *items[i], l.cells[i], tint, scale);
    }
}

TextStyle trayToolTipStyle(const Theme& theme) {
    return TextStyle{theme.fontFamily.main, static_cast<double>(theme.pixelSize.smaller), theme.variableAxes.main};
}

TrayToolTipLayout layoutTrayToolTip(double textWidth, double textHeight) {
    TrayToolTipLayout l;
    const double contentW = textWidth + 2 * 10;
    const double contentH = textHeight + 2 * 5;
    l.windowWidth = std::ceil(contentW + 2 * 10);
    l.windowHeight = std::ceil(contentH + 2 * 5);
    // StyledToolTipContent is centred in the window (anchors.centerIn).
    const double cx = (l.windowWidth - contentW) / 2;
    const double cy = (l.windowHeight - contentH) / 2;
    l.background = {cx, cy, contentW, contentH};
    l.text = {cx + 10, cy + 5, textWidth, textHeight};
    return l;
}

void drawTrayToolTip(cairo_t* cr, const Theme& theme, const TrayToolTipLayout& l, const std::string& text,
                     Effects& fx) {
    // shown: false -> true on completion: implicitWidth/Height and opacity grow
    // from 0, the rectangle anchored at the content's bottom centre.
    const double p = fx.value(fxKey(kFxToolTipGrow), 0, 1, theme.animation.elementMoveFast);
    const Rect& full = l.background;
    const double w = full.w * p;
    const double h = full.h * p;
    const Rect bg{full.cx() - w / 2, full.bottom() - h, w, h};
    if (w <= 0 || h <= 0) return;
    cairo_save(cr);
    cairo_push_group(cr);
    fillRounded(cr, bg, theme.rounding.verysmall, theme.color("colTooltip"));
    cairo_rectangle(cr, bg.x, bg.y, bg.w, bg.h);  // clip: true
    cairo_clip(cr);
    // The text stays centred in the growing rectangle.
    const Rect textRect{bg.cx() - l.text.w / 2, bg.cy() - l.text.h / 2, l.text.w, l.text.h};
    drawText(cr, text, trayToolTipStyle(theme), textRect, theme.color("colOnTooltip"), HAlign::Left, false);
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, p);
    cairo_restore(cr);
}

}  // namespace codenamemeep
