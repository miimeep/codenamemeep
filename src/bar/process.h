// Minimal process helpers standing in for Quickshell's Process /
// execDetached. No shell is involved unless argv itself runs one.
#pragma once

#include <string>
#include <vector>

#include <sys/types.h>

namespace codenamemeep {

// Quickshell.execDetached: double-forked, new session, no zombie left behind.
bool spawnDetached(const std::vector<std::string>& argv);

// Runs argv with LANG=C/LC_ALL=C and returns stdout (empty on failure).
std::string runCapture(const std::vector<std::string>& argv);

bool commandExists(const std::string& name);

// A long-running child whose stdout is read from the main poll loop.
class StreamProcess {
public:
    StreamProcess() = default;
    StreamProcess(const StreamProcess&) = delete;
    StreamProcess& operator=(const StreamProcess&) = delete;
    ~StreamProcess();

    bool start(const std::vector<std::string>& argv);
    void stop();
    int fd() const { return fd_; }
    bool running() const { return pid_ > 0; }
    // Reads what is available; returns false on EOF (the child is reaped).
    bool readAvailable(std::string& out);

private:
    pid_t pid_ = -1;
    int fd_ = -1;
};

}  // namespace codenamemeep
