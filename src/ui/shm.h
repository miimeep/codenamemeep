// wl_shm buffers backed by memfd, reused across frames. A surface keeps at
// most the buffers the compositor still holds plus one being drawn.
#pragma once

#include <cairo/cairo.h>

#include <memory>
#include <vector>

struct wl_buffer;
struct wl_shm;

namespace codenamemeep {

struct ShmBuffer {
    wl_buffer* buffer = nullptr;
    cairo_surface_t* surface = nullptr;
    void* memory = nullptr;
    size_t size = 0;
    int width = 0;
    int height = 0;
    bool busy = false;  // attached and not yet released by the compositor
    unsigned generation = 0;  // owner's tag for what the pixels hold (partial redraws)
};

class ShmBufferSet {
public:
    ShmBufferSet() = default;
    ~ShmBufferSet();
    ShmBufferSet(const ShmBufferSet&) = delete;
    ShmBufferSet& operator=(const ShmBufferSet&) = delete;

    // An idle buffer of this size, allocating one if needed. Idle buffers of
    // another size are freed first.
    ShmBuffer* acquire(wl_shm* shm, int width, int height);
    void clear();
    size_t count() const { return buffers_.size(); }
    auto begin() const { return buffers_.begin(); }
    auto end() const { return buffers_.end(); }

private:
    std::vector<std::unique_ptr<ShmBuffer>> buffers_;
};

}  // namespace codenamemeep
