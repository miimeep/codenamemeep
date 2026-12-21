// The app icons of Workspaces.qml's `appsGrid`: small pictures by window class,
// already coloured and cut round as its Colorizer does, so drawing one is a
// plain paint. One cache serves every bar and is freed with the last of them.
#pragma once

#include <cairo/cairo.h>

#include <cstdint>
#include <functional>
#include <list>
#include <string>

#include "foundation/color.h"

namespace codenamemeep {

class WorkspaceIcons {
public:
    // The icon for a window class at `pixels` (a new surface, or nullptr).
    using Loader = std::function<cairo_surface_t*(const std::string& windowClass, int pixels)>;

    explicit WorkspaceIcons(Loader loader) : loader_(std::move(loader)) {}
    ~WorkspaceIcons() { clear(); }
    WorkspaceIcons(const WorkspaceIcons&) = delete;
    WorkspaceIcons& operator=(const WorkspaceIcons&) = delete;

    // Colorizer { colorizationColor; colorization }. A change drops the pictures.
    void setTint(const Color& color, double amount);
    // At most this many pictures are kept, the least recently used go first.
    void setCapacity(size_t capacity);
    // `load` false: only what is there already (for icons on their way out).
    cairo_surface_t* get(const std::string& windowClass, int pixels, bool load = true);
    void clear();
    size_t size() const { return entries_.size(); }

private:
    struct Entry {
        std::string windowClass;
        int pixels = 0;
        cairo_surface_t* surface = nullptr;
    };
    void trim();

    Loader loader_;
    std::list<Entry> entries_;  // most recently used first
    size_t capacity_ = 20;
    Color tint_{};
    double amount_ = 0;
};

// Workspaces.qml roundToEven(workspaceButtonWidth * 0.69)
int workspaceIconSize(double buttonWidth);
// `source` scaled to fit `pixels`, coloured as Qt's MultiEffect colorization
// does, and cut to a circle.
cairo_surface_t* colorizeWorkspaceIcon(cairo_surface_t* source, int pixels, const Color& tint, double amount);

}  // namespace codenamemeep
