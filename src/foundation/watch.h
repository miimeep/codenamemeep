// FileView.watchChanges for a few files, on one inotify descriptor in the
// main poll loop. The directories are watched, because switchwall.sh and
// matugen replace the files (mv) instead of writing into them.
#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace codenamemeep {

class FileWatcher {
public:
    using Clock = std::chrono::steady_clock;

    FileWatcher() = default;
    ~FileWatcher();
    FileWatcher(const FileWatcher&) = delete;
    FileWatcher& operator=(const FileWatcher&) = delete;

    // Calls `changed` once, `delay` after the last change to `file`.
    void add(const std::filesystem::path& file, std::chrono::milliseconds delay, std::function<void()> changed);
    // Watches directories that did not exist before.
    void retry();

    int fd() const { return fd_; }
    void readEvents(Clock::time_point now);
    void tick(Clock::time_point now);
    int timeoutMs(Clock::time_point now) const;  // -1: nothing pending

private:
    struct Entry {
        std::string directory;
        std::string name;
        std::chrono::milliseconds delay;
        std::function<void()> changed;
        int watch = -1;
        bool pending = false;
        Clock::time_point due{};
    };
    int fd_ = -1;
    std::vector<Entry> entries_;
};

}  // namespace codenamemeep
