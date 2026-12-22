#include "bar/iconcache.h"

#include "bar/trayview.h"

namespace codenamemeep {

cairo_surface_t* IconCache::get(const std::string& name, int pixels, Color tint) {
    std::string key = name + '@' + std::to_string(pixels);
    if (tint.a > 0) key += '#' + tint.hex() + std::to_string(static_cast<int>(tint.a * 255));
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        if (it->key != key) continue;
        entries_.splice(entries_.begin(), entries_, it);
        return entries_.front().surface;
    }
    cairo_surface_t* surface = loader_ ? loader_(name, pixels) : nullptr;
    if (surface && cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        surface = nullptr;
    }
    if (surface && tint.a > 0) {
        // A private ARGB32 copy to colour.
        const int w = cairo_image_surface_get_width(surface);
        const int h = cairo_image_surface_get_height(surface);
        cairo_surface_t* copy = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
        cairo_t* cr = cairo_create(copy);
        cairo_set_source_surface(cr, surface, 0, 0);
        cairo_paint(cr);
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        tintTrayIcon(copy, tint);
        surface = copy;
    }
    entries_.push_front({std::move(key), surface});
    while (entries_.size() > capacity_) {
        if (entries_.back().surface) cairo_surface_destroy(entries_.back().surface);
        entries_.pop_back();
    }
    return surface;
}

void IconCache::clear() {
    for (Entry& e : entries_) {
        if (e.surface) cairo_surface_destroy(e.surface);
    }
    entries_.clear();
}

}  // namespace codenamemeep
