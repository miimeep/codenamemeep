#include "foundation/watch.h"

#include <algorithm>
#include <cerrno>

#include <sys/inotify.h>
#include <unistd.h>

namespace codenamemeep {

FileWatcher::~FileWatcher() {
    if (fd_ >= 0) close(fd_);
}

void FileWatcher::add(const std::filesystem::path& file, std::chrono::milliseconds delay,
                      std::function<void()> changed) {
    if (fd_ < 0) fd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    entries_.push_back({file.parent_path().string(), file.filename().string(), delay, std::move(changed)});
    retry();
}

void FileWatcher::retry() {
    if (fd_ < 0) return;
    for (Entry& entry : entries_) {
        if (entry.watch < 0) {
            entry.watch = inotify_add_watch(fd_, entry.directory.c_str(), IN_CLOSE_WRITE | IN_MOVED_TO | IN_ONLYDIR);
        }
    }
}

void FileWatcher::readEvents(Clock::time_point now) {
    alignas(inotify_event) char buffer[4096];
    for (;;) {
        const ssize_t n = read(fd_, buffer, sizeof buffer);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return;
        for (ssize_t at = 0; at < n;) {
            const auto* event = reinterpret_cast<const inotify_event*>(buffer + at);
            at += static_cast<ssize_t>(sizeof(inotify_event) + event->len);
            for (Entry& entry : entries_) {
                // A full queue may have lost our file: check everything.
                const bool lost = (event->mask & IN_Q_OVERFLOW) != 0;
                if (!lost && entry.watch != event->wd) continue;
                if ((event->mask & IN_IGNORED) != 0) {  // the directory went away
                    entry.watch = -1;
                    continue;
                }
                if (!lost && (event->len == 0 || entry.name != event->name)) continue;
                entry.pending = true;
                entry.due = now + entry.delay;
            }
        }
    }
}

void FileWatcher::tick(Clock::time_point now) {
    for (Entry& entry : entries_) {
        if (!entry.pending || now < entry.due) continue;
        entry.pending = false;
        entry.changed();
    }
}

int FileWatcher::timeoutMs(Clock::time_point now) const {
    int timeout = -1;
    for (const Entry& entry : entries_) {
        if (!entry.pending) continue;
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(entry.due - now).count();
        const int ms = static_cast<int>(std::max<long long>(0, left));
        if (timeout < 0 || ms < timeout) timeout = ms;
    }
    return timeout;
}

}  // namespace codenamemeep
