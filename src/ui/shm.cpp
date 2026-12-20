#include "ui/shm.h"

#include <algorithm>

#include <sys/mman.h>
#include <unistd.h>

#include <wayland-client.h>

namespace codenamemeep {

namespace {

void destroyBuffer(ShmBuffer& buffer) {
    if (buffer.surface) cairo_surface_destroy(buffer.surface);
    if (buffer.buffer) wl_buffer_destroy(buffer.buffer);
    if (buffer.memory) munmap(buffer.memory, buffer.size);
    buffer = ShmBuffer{};
}

void bufferRelease(void* data, wl_buffer*) {
    static_cast<ShmBuffer*>(data)->busy = false;
}

const wl_buffer_listener kBufferListener = {bufferRelease};

}  // namespace

ShmBufferSet::~ShmBufferSet() {
    clear();
}

void ShmBufferSet::clear() {
    for (auto& buffer : buffers_) destroyBuffer(*buffer);
    buffers_.clear();
}

ShmBuffer* ShmBufferSet::acquire(wl_shm* shm, int width, int height) {
    for (auto& buffer : buffers_) {
        if (!buffer->busy && buffer->width == width && buffer->height == height) return buffer.get();
    }
    buffers_.erase(std::remove_if(buffers_.begin(), buffers_.end(),
                                  [](const std::unique_ptr<ShmBuffer>& b) {
                                      if (b->busy) return false;
                                      destroyBuffer(*b);
                                      return true;
                                  }),
                   buffers_.end());

    const int stride = cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, width);
    if (stride <= 0 || height <= 0) return nullptr;
    const size_t size = static_cast<size_t>(stride) * static_cast<size_t>(height);
    const int fd = memfd_create("codenamemeep-shm", MFD_CLOEXEC);
    if (fd < 0) return nullptr;
    if (ftruncate(fd, static_cast<off_t>(size)) != 0) {
        close(fd);
        return nullptr;
    }
    void* memory = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (memory == MAP_FAILED) {
        close(fd);
        return nullptr;
    }
    wl_shm_pool* pool = wl_shm_create_pool(shm, fd, static_cast<int32_t>(size));
    close(fd);
    auto buffer = std::make_unique<ShmBuffer>();
    buffer->buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    buffer->surface = cairo_image_surface_create_for_data(static_cast<unsigned char*>(memory), CAIRO_FORMAT_ARGB32,
                                                          width, height, stride);
    buffer->memory = memory;
    buffer->size = size;
    buffer->width = width;
    buffer->height = height;
    wl_buffer_add_listener(buffer->buffer, &kBufferListener, buffer.get());
    buffers_.push_back(std::move(buffer));
    return buffers_.back().get();
}

}  // namespace codenamemeep
