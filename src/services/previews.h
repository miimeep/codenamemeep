// Booru preview thumbnails: BooruImage.qml's `imageDownloader` (curl into
// Directories.booruPreviews) plus the decoded-bitmap side of StyledImage.
//
// Memory rules (PLAN.md): files live on disk, never in RAM. Decoded bitmaps
// are made only for previews being drawn, at their on-screen size, and kept
// in a small LRU budget; everything decoded is dropped on demand (tab switch,
// /clear, sidebar close). Downloads are short-lived curl children polled from
// the main loop, capped in count, time (120 s) and size.
#pragma once

#include <cairo/cairo.h>
#include <poll.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bar/process.h"

namespace codenamemeep {

// BooruImage.fileName: decodeURIComponent of the file URL's last segment.
std::string booruPreviewFileName(const std::string& fileUrl);

// The curl argv for one preview download into `tmp`; prints the status code.
std::vector<std::string> previewCurlArgv(const std::string& url, const std::string& referer,
                                         const std::string& userAgent, const std::string& tmp);

class PreviewStore {
public:
    static constexpr int kMaxConcurrent = 6;
    static constexpr size_t kMaxFileBytes = 32 * 1024 * 1024;
    // Decoded bitmaps not drawn in the last frame are evicted beyond this.
    static constexpr size_t kIdleDecodedBudget = 4 * 1024 * 1024;

    enum class State { Missing, Queued, Downloading, Ready, Failed };

    struct Source {
        std::vector<std::string> urls;  // tried in order (preview, then sample)
        std::string referer;           // Gelbooru: the provider base URL
        std::string userAgent;         // empty: curl's own (BooruImage's curl)
    };

    explicit PreviewStore(std::filesystem::path dir);
    ~PreviewStore();
    PreviewStore(const PreviewStore&) = delete;
    PreviewStore& operator=(const PreviewStore&) = delete;

    const std::filesystem::path& dir() const { return dir_; }

    // Makes sure `fileName` is (or will be) on disk. Cheap when known.
    State request(const std::string& fileName, const Source& source);
    State state(const std::string& fileName) const;

    // The bitmap of `fileName` fitted into w x h device pixels, decoding on a
    // miss. nullptr while not on disk or undecodable. Valid until the next
    // endFrame()/dropDecoded().
    cairo_surface_t* bitmap(const std::string& fileName, int w, int h);

    // Brackets one draw: bitmaps not used in it become evictable.
    void beginFrame();
    void endFrame();

    void dropDecoded();
    void cancelDownloads();
    size_t decodedBytes() const { return decodedBytes_; }
    size_t decodedCount() const { return decoded_.size(); }
    int activeDownloads() const { return static_cast<int>(active_.size()); }
    int queuedDownloads() const { return static_cast<int>(queue_.size()); }

    // A download finished (successfully or not).
    std::function<void()> onChanged;

    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t first);

private:
    struct Job {
        std::string fileName;
        Source source;
        size_t urlIndex = 0;
        std::unique_ptr<StreamProcess> process;
        std::string output;
    };
    struct Decoded {
        std::string key;
        cairo_surface_t* surface = nullptr;
        size_t bytes = 0;
        uint64_t frame = 0;
    };

    void pump();
    bool startJob(Job& job);
    void finishJob(Job& job);
    std::filesystem::path tmpPath(const std::string& fileName) const;
    void evict(size_t budget);

    std::filesystem::path dir_;
    std::map<std::string, State> states_;
    std::list<Job> queue_;
    std::list<Job> active_;
    std::list<Decoded> decoded_;  // most recently used first
    size_t decodedBytes_ = 0;
    uint64_t frame_ = 0;
    mutable size_t polled_ = 0;  // jobs whose fds the last appendPollFds() added
};

}  // namespace codenamemeep
