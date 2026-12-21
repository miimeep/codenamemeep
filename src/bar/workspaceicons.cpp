#include "bar/workspaceicons.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace codenamemeep {

int workspaceIconSize(double buttonWidth) {
    return static_cast<int>(std::floor(buttonWidth * 0.69 / 2 + 0.5)) * 2;
}

cairo_surface_t* colorizeWorkspaceIcon(cairo_surface_t* source, int pixels, const Color& tint, double amount) {
    const double w = cairo_image_surface_get_width(source);
    const double h = cairo_image_surface_get_height(source);
    if (w <= 0 || h <= 0 || pixels <= 0) return nullptr;
    cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixels, pixels);
    cairo_t* cr = cairo_create(out);
    cairo_arc(cr, pixels / 2.0, pixels / 2.0, pixels / 2.0, 0, 2 * std::numbers::pi);
    cairo_clip(cr);
    const double scale = std::min(pixels / w, pixels / h);
    cairo_translate(cr, (pixels - w * scale) / 2, (pixels - h * scale) / 2);
    cairo_scale(cr, scale, scale);
    cairo_set_source_surface(cr, source, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_flush(out);

    // multieffect.frag: mix(rgb, luma * colour, colorization * colour.a), premultiplied.
    const double mix = std::clamp(amount * tint.a, 0.0, 1.0);
    unsigned char* data = cairo_image_surface_get_data(out);
    const int stride = cairo_image_surface_get_stride(out);
    for (int y = 0; y < pixels; ++y) {
        auto* row = reinterpret_cast<uint32_t*>(data + static_cast<ptrdiff_t>(y) * stride);
        for (int x = 0; x < pixels; ++x) {
            const uint32_t p = row[x];
            const uint32_t a = p >> 24;
            if (a == 0) continue;
            const double r = (p >> 16) & 0xff;
            const double g = (p >> 8) & 0xff;
            const double b = p & 0xff;
            const double gray = 0.299 * r + 0.587 * g + 0.114 * b;
            const auto channel = [&](double from, double to) {
                return std::min(a, static_cast<uint32_t>(std::lround(from * (1 - mix) + gray * to * mix)));
            };
            row[x] = a << 24 | channel(r, tint.r) << 16 | channel(g, tint.g) << 8 | channel(b, tint.b);
        }
    }
    cairo_surface_mark_dirty(out);
    return out;
}

void WorkspaceIcons::setTint(const Color& color, double amount) {
    if (amount == amount_ && color.r == tint_.r && color.g == tint_.g && color.b == tint_.b && color.a == tint_.a) return;
    clear();
    tint_ = color;
    amount_ = amount;
}

void WorkspaceIcons::setCapacity(size_t capacity) {
    capacity_ = std::max<size_t>(1, capacity);
    trim();
}

cairo_surface_t* WorkspaceIcons::get(const std::string& windowClass, int pixels, bool load) {
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        if (it->pixels != pixels || it->windowClass != windowClass) continue;
        entries_.splice(entries_.begin(), entries_, it);
        return it->surface;
    }
    if (!load) return nullptr;
    // A class without any picture is remembered too: no lookup on every frame.
    Entry entry{windowClass, pixels, nullptr};
    if (cairo_surface_t* source = loader_(windowClass, pixels)) {
        entry.surface = colorizeWorkspaceIcon(source, pixels, tint_, amount_);
        cairo_surface_destroy(source);
    }
    entries_.push_front(std::move(entry));
    trim();
    return entries_.front().surface;
}

void WorkspaceIcons::trim() {
    while (entries_.size() > capacity_) {
        if (entries_.back().surface) cairo_surface_destroy(entries_.back().surface);
        entries_.pop_back();
    }
}

void WorkspaceIcons::clear() {
    for (Entry& e : entries_) {
        if (e.surface) cairo_surface_destroy(e.surface);
    }
    entries_.clear();
}

}  // namespace codenamemeep
