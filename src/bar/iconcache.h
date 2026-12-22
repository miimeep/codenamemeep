// App icons for the dock and the waffle panels: decoded pictures by name and
// size, kept while the panel that asked for them exists (it owns the cache)
// and bounded in count. A miss is remembered too, so a missing icon is not
// looked up on every frame.
#pragma once

#include <cairo/cairo.h>

#include <functional>
#include <list>
#include <string>

#include "foundation/color.h"

namespace codenamemeep {

class IconCache {
public:
    // A new surface for `name` at `pixels`, or nullptr.
    using Loader = std::function<cairo_surface_t*(const std::string& name, int pixels)>;
    explicit IconCache(Loader loader, size_t capacity = 48) : loader_(std::move(loader)), capacity_(capacity) {}
    ~IconCache() { clear(); }
    IconCache(const IconCache&) = delete;
    IconCache& operator=(const IconCache&) = delete;

    // `tint`: Desaturate 0.8 + ColorOverlay (dock.monochromeIcons); alpha 0
    // for the icon as it is.
    cairo_surface_t* get(const std::string& name, int pixels, Color tint = {0, 0, 0, 0});
    void clear();
    size_t size() const { return entries_.size(); }

private:
    struct Entry {
        std::string key;
        cairo_surface_t* surface = nullptr;
    };
    Loader loader_;
    size_t capacity_;
    std::list<Entry> entries_;  // most recently used first
};

}  // namespace codenamemeep
