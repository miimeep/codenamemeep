// Minimal process helpers standing in for Quickshell's Process /
// execDetached. No shell is involved unless argv itself runs one.
#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <poll.h>
#include <sys/types.h>

namespace codenamemeep {

// Quickshell.execDetached: double-forked, new session, no zombie left behind.
// `workingDirectory`: chdir there first when not empty (Quickshell's execDetached).
bool spawnDetached(const std::vector<std::string>& argv, const std::string& workingDirectory = {});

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

// Quickshell `Process` for jobs that can be cancelled as a whole: the child
// leads its own process group (so `bash -c 'a | b'` and its pipeline die
// together), stdin/stderr are /dev/null, stdout is optionally collected
// (StdioCollector), and the exit is observed through a pidfd in the main
// poll loop -- no SIGCHLD handler, no polling. Destroying a running process
// terminates its group.
class ChildProcess {
public:
    static constexpr size_t kMaxOutput = 4 * 1024 * 1024;

    ChildProcess() = default;
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;
    ~ChildProcess();

    // Returns false if nothing could be started (fork/pipe failure). A
    // missing program still starts and exits with 127, like a shell.
    // `environment`: NAME=value entries added to the daemon's own.
    bool start(const std::vector<std::string>& argv, bool captureStdout = false,
               const std::vector<std::string>& environment = {});
    // SIGTERM to the whole process group; the exit still arrives via dispatch().
    void terminate();
    // Kills the group and reaps it now, dropping its output, so start() works
    // at once. For output nobody wants any more.
    void cancel();
    bool running() const { return pid_ > 0; }
    pid_t pid() const { return pid_; }

    void appendPollFds(std::vector<pollfd>& fds) const;
    // Handles the fds appended by appendPollFds (starting at `index`, which
    // is advanced past them). Returns true once the child has exited and its
    // output is complete; exitCode() and output() are then valid.
    bool dispatch(const std::vector<pollfd>& fds, size_t& index);

    int exitCode() const { return exitCode_; }
    std::string takeOutput();

    // StdioCollector.onDataChanged without the growing buffer: when set,
    // captured stdout is handed over as it arrives instead of collected.
    std::function<void(std::string_view)> onOutput;

private:
    void reap(bool block);
    void closeFds();

    pid_t pid_ = -1;
    int pidFd_ = -1;
    int outFd_ = -1;
    bool exited_ = false;
    int exitCode_ = -1;
    std::string output_;
};

}  // namespace codenamemeep
