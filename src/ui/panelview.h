// A view hosted on a layer surface by main.cpp's generic panel host: the
// dock, the background widgets and the waffle family's panels. The view
// lays out, draws and takes input in surface coordinates; the host owns the
// wl_surface, its buffers and the layer-shell state, which it reads from
// layer() every frame and applies when it changes. Views are made when their
// panel is shown and dropped when it goes, so nothing stays allocated for a
// panel that is not on screen.
#pragma once

#include <cairo/cairo.h>
#include <poll.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#include "ui/keyboard.h"
#include "ui/types.h"

namespace codenamemeep {

struct PanelLayer {
    enum class Layer { Background, Bottom, Top, Overlay };
    Layer layer = Layer::Top;
    // ZWLR_LAYER_SURFACE_V1_ANCHOR_* bits.
    uint32_t anchor = 0;
    int width = 0;   // 0: stretched between the anchored edges
    int height = 0;
    int marginTop = 0, marginRight = 0, marginBottom = 0, marginLeft = 0;
    int exclusiveZone = 0;  // -1: ignore other zones
    enum class Keyboard { None, Exclusive, OnDemand };
    Keyboard keyboard = Keyboard::None;
    // Where the surface takes pointer input; empty with inputEverywhere
    // false means nowhere (clicks pass through).
    bool inputEverywhere = true;
    std::vector<Rect> input;
    // A Hyprland focus grab while shown (a click elsewhere calls focusLost()).
    bool focusGrab = false;
    bool operator==(const PanelLayer&) const = default;
};

// A window snapshot a view wants (the host captures it with
// hyprland_toplevel_export, one at a time).
struct PreviewRequest {
    std::string address;
    int width = 0;  // device pixels
    int height = 0;
};

class PanelView {
public:
    using Clock = std::chrono::steady_clock;
    virtual ~PanelView() = default;

    virtual PanelLayer layer() const = 0;
    // The configured surface size (logical pixels).
    virtual void setSize(double width, double height) = 0;
    // Draws the whole surface (cleared to transparent first by the host).
    virtual void draw(cairo_t* cr, Clock::time_point now) = 0;
    // Milliseconds until the view wants another frame (0: animating, -1: idle).
    virtual int timeoutMs(Clock::time_point now) const {
        (void)now;
        return -1;
    }

    virtual void pointerMotion(double x, double y) { (void)x, (void)y; }
    virtual void pointerLeave() {}
    // `button`: BTN_LEFT, BTN_RIGHT, BTN_MIDDLE (linux/input-event-codes.h).
    virtual void press(double x, double y, uint32_t button) { (void)x, (void)y, (void)button; }
    virtual void release(double x, double y, uint32_t button) { (void)x, (void)y, (void)button; }
    // Wheel: positive dy is down. `steps`: detents (0 for a touchpad).
    virtual void scroll(double dx, double dy, double steps) { (void)dx, (void)dy, (void)steps; }
    virtual bool key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) {
        (void)keysym, (void)utf8, (void)mods;
        return false;
    }
    virtual void focusLost() {}
    // The compositor closed the surface, or the host is dropping it.
    virtual void closed() {}

    // Window previews: the next one to capture (empty address: none), and
    // the result (owned by the view from then on; nullptr: it failed).
    virtual PreviewRequest wantedPreview() const { return {}; }
    virtual void setPreview(const std::string& address, cairo_surface_t* surface) {
        (void)address;
        if (surface) cairo_surface_destroy(surface);
    }

    // Children or sockets the view reads (the start menu's search).
    virtual void appendPollFds(std::vector<pollfd>& fds) const { (void)fds; }
    virtual void dispatch(const std::vector<pollfd>& fds, size_t index, Clock::time_point now) {
        (void)fds, (void)index, (void)now;
    }

    bool needsDraw = true;
};

}  // namespace codenamemeep
