// Thumbnails for cliphist's image entries: `cliphist decode <id>` in a
// short-lived child, the picture decoded straight down to the size it is
// shown at. A byte-bounded LRU that lives as long as its LauncherSearch
// (while the overview or Start is open), so nothing is kept when idle.
#pragma once

#include <cairo/cairo.h>

#include <deque>
#include <list>
#include <memory>
#include <string>
#include <vector>

#include <poll.h>

#include "bar/process.h"
#include "ui/types.h"

namespace codenamemeep {

struct ClipImage {
    std::string id;      // cliphist's entry number
    std::string size;    // "12 KiB"
    std::string format;  // "png"
    int width = 0;
    int height = 0;

    // The metadata, for the secondary line: "PNG · 800×600 · 12 KiB".
    std::string label() const;
    // The box it is shown in: fitted into maxW x maxH, never enlarged.
    void fit(double maxW, double maxH, double& outW, double& outH) const;
};

// `12<TAB>[[ binary data 12 KiB png 800x600 ]]`; false for anything else.
bool parseClipImage(const std::string& entry, ClipImage& out);

// The thumbnail stretched over `box`, its corners rounded.
void drawThumbnail(cairo_t* cr, cairo_surface_t* picture, const Rect& box, double radius);

class ClipThumbnails {
public:
    static constexpr size_t kMaxBytes = 6 * 1024 * 1024;  // decoded pixels
    static constexpr size_t kMaxEntries = 64;             // failures too
    static constexpr size_t kMaxJobs = 2;
    static constexpr size_t kMaxQueued = 24;

    ClipThumbnails() = default;
    ClipThumbnails(const ClipThumbnails&) = delete;
    ClipThumbnails& operator=(const ClipThumbnails&) = delete;
    ~ClipThumbnails();

    // The thumbnail fitting maxW x maxH device pixels, or nullptr while it is
    // decoded (or when it cannot be). Owned by the cache: draw it at once.
    cairo_surface_t* get(const std::string& id, int maxW, int maxH);

    void appendPollFds(std::vector<pollfd>& fds) const;
    // true when a thumbnail arrived (or failed): draw again.
    bool dispatch(const std::vector<pollfd>& fds, size_t& index);

    size_t cached() const { return entries_.size(); }  // tests
    size_t bytes() const { return bytes_; }
    bool busy() const { return !jobs_.empty(); }

private:
    struct Entry {
        std::string key;
        cairo_surface_t* surface = nullptr;  // nullptr: it failed
        size_t bytes = 0;
    };
    struct Job {
        std::string key;
        std::string id;
        int maxW = 0;
        int maxH = 0;
        std::vector<unsigned char> data;
        bool tooBig = false;
        std::unique_ptr<ChildProcess> process;
    };
    struct Wanted {
        std::string key;
        std::string id;
        int maxW = 0;
        int maxH = 0;
    };
    void startQueued();
    void store(const std::string& key, cairo_surface_t* surface);

    std::list<Entry> entries_;  // most recently used first
    size_t bytes_ = 0;
    std::deque<Wanted> queue_;
    std::vector<std::unique_ptr<Job>> jobs_;
    mutable size_t polled_ = 0;
};

}  // namespace codenamemeep
