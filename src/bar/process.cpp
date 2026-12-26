#include "bar/process.h"

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <sstream>

#include <fcntl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

namespace codenamemeep {

namespace {

std::vector<char*> toArgv(const std::vector<std::string>& argv) {
    std::vector<char*> out;
    out.reserve(argv.size() + 1);
    for (const auto& arg : argv) out.push_back(const_cast<char*>(arg.c_str()));
    out.push_back(nullptr);
    return out;
}

// Runs in the child after fork(): restore default signal state, since the
// daemon blocks SIGINT/SIGTERM for its signalfd.
void resetChildSignals() {
    sigset_t empty;
    sigemptyset(&empty);
    sigprocmask(SIG_SETMASK, &empty, nullptr);
    signal(SIGPIPE, SIG_DFL);
}

void redirectNull(int target, int flags) {
    const int fd = open("/dev/null", flags | O_CLOEXEC);
    if (fd >= 0) {
        dup2(fd, target);
        close(fd);
    }
}

}  // namespace

bool spawnDetached(const std::vector<std::string>& argv, const std::string& workingDirectory) {
    if (argv.empty()) return false;
    auto args = toArgv(argv);
    const pid_t child = fork();
    if (child < 0) return false;
    if (child == 0) {
        resetChildSignals();
        setsid();
        if (fork() != 0) _exit(0);
        redirectNull(STDIN_FILENO, O_RDONLY);
        if (!workingDirectory.empty() && chdir(workingDirectory.c_str()) != 0) {
            // QProcess::startDetached fails then; the program is not run.
            _exit(127);
        }
        execvp(args[0], args.data());
        _exit(127);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    return true;
}

std::string runCapture(const std::vector<std::string>& argv) {
    if (argv.empty()) return {};
    int pipeFds[2];
    if (pipe2(pipeFds, O_CLOEXEC) != 0) return {};
    auto args = toArgv(argv);
    const pid_t child = fork();
    if (child < 0) {
        close(pipeFds[0]);
        close(pipeFds[1]);
        return {};
    }
    if (child == 0) {
        resetChildSignals();
        dup2(pipeFds[1], STDOUT_FILENO);
        redirectNull(STDIN_FILENO, O_RDONLY);
        redirectNull(STDERR_FILENO, O_WRONLY);
        setenv("LANG", "C", 1);
        setenv("LC_ALL", "C", 1);
        execvp(args[0], args.data());
        _exit(127);
    }
    close(pipeFds[1]);
    std::string out;
    char buf[4096];
    ssize_t n;
    while ((n = read(pipeFds[0], buf, sizeof buf)) != 0) {
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        out.append(buf, static_cast<size_t>(n));
    }
    close(pipeFds[0]);
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    return out;
}

bool commandExists(const std::string& name) {
    const char* path = std::getenv("PATH");
    if (!path) return false;
    std::stringstream dirs(path);
    std::string dir;
    while (std::getline(dirs, dir, ':')) {
        if (dir.empty()) continue;
        const std::filesystem::path candidate = std::filesystem::path(dir) / name;
        if (access(candidate.c_str(), X_OK) == 0) return true;
    }
    return false;
}

StreamProcess::~StreamProcess() {
    stop();
}

bool StreamProcess::start(const std::vector<std::string>& argv) {
    stop();
    if (argv.empty() || !commandExists(argv.front())) return false;
    int pipeFds[2];
    if (pipe2(pipeFds, O_CLOEXEC) != 0) return false;
    auto args = toArgv(argv);
    const pid_t child = fork();
    if (child < 0) {
        close(pipeFds[0]);
        close(pipeFds[1]);
        return false;
    }
    if (child == 0) {
        resetChildSignals();
        dup2(pipeFds[1], STDOUT_FILENO);
        redirectNull(STDIN_FILENO, O_RDONLY);
        redirectNull(STDERR_FILENO, O_WRONLY);
        setenv("LANG", "C", 1);
        setenv("LC_ALL", "C", 1);
        execvp(args[0], args.data());
        _exit(127);
    }
    close(pipeFds[1]);
    const int flags = fcntl(pipeFds[0], F_GETFL);
    if (flags >= 0) fcntl(pipeFds[0], F_SETFL, flags | O_NONBLOCK);
    pid_ = child;
    fd_ = pipeFds[0];
    return true;
}

void StreamProcess::stop() {
    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
    if (pid_ > 0) {
        kill(pid_, SIGTERM);
        int status = 0;
        while (waitpid(pid_, &status, 0) < 0 && errno == EINTR) {}
        pid_ = -1;
    }
}

bool StreamProcess::readAvailable(std::string& out) {
    if (fd_ < 0) return false;
    char buf[4096];
    for (;;) {
        const ssize_t n = read(fd_, buf, sizeof buf);
        if (n > 0) {
            out.append(buf, static_cast<size_t>(n));
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return true;
        if (n < 0 && errno == EINTR) continue;
        stop();  // EOF or error: the child exited
        return false;
    }
}

ChildProcess::~ChildProcess() {
    // Close first: a child blocked writing to an undrained pipe never exits,
    // and the blocking reap would hang the whole shell.
    closeFds();
    if (pid_ > 0) {
        terminate();
        reap(true);
    }
}

void ChildProcess::cancel() {
    closeFds();
    if (pid_ > 0 && !exited_) {
        kill(-pid_, SIGKILL);
        reap(true);
    }
    pid_ = -1;
    output_.clear();
}

bool ChildProcess::start(const std::vector<std::string>& argv, bool captureStdout,
                         const std::vector<std::string>& environment) {
    if (pid_ > 0 || argv.empty()) return false;
    int pipeFds[2] = {-1, -1};
    if (captureStdout && pipe2(pipeFds, O_CLOEXEC) != 0) return false;
    auto args = toArgv(argv);
    auto variables = toArgv(environment);
    const pid_t child = fork();
    if (child < 0) {
        if (captureStdout) {
            close(pipeFds[0]);
            close(pipeFds[1]);
        }
        return false;
    }
    if (child == 0) {
        resetChildSignals();
        setpgid(0, 0);
        redirectNull(STDIN_FILENO, O_RDONLY);
        if (captureStdout) dup2(pipeFds[1], STDOUT_FILENO);
        else redirectNull(STDOUT_FILENO, O_WRONLY);
        redirectNull(STDERR_FILENO, O_WRONLY);
        for (char* entry : variables) {
            if (entry) putenv(entry);
        }
        execvp(args[0], args.data());
        _exit(127);
    }
    setpgid(child, child);  // also from the parent, so terminate() cannot race the exec
    pid_ = child;
    exited_ = false;
    exitCode_ = -1;
    output_.clear();
    pidFd_ = static_cast<int>(syscall(SYS_pidfd_open, child, 0));
    if (captureStdout) {
        close(pipeFds[1]);
        const int flags = fcntl(pipeFds[0], F_GETFL);
        if (flags >= 0) fcntl(pipeFds[0], F_SETFL, flags | O_NONBLOCK);
        outFd_ = pipeFds[0];
    }
    return true;
}

void ChildProcess::terminate() {
    if (pid_ > 0 && !exited_) kill(-pid_, SIGTERM);
}

void ChildProcess::appendPollFds(std::vector<pollfd>& fds) const {
    // Fixed two slots so indices stay aligned; -1 entries are ignored by poll().
    fds.push_back({pid_ > 0 && !exited_ ? pidFd_ : -1, POLLIN, 0});
    fds.push_back({outFd_, POLLIN, 0});
}

bool ChildProcess::dispatch(const std::vector<pollfd>& fds, size_t& index) {
    const pollfd pidPoll = fds[index];
    const pollfd outPoll = fds[index + 1];
    index += 2;
    if (pid_ <= 0) return false;
    if (outFd_ >= 0 && outPoll.fd == outFd_ && (outPoll.revents & (POLLIN | POLLHUP | POLLERR))) {
        char buf[8192];
        for (;;) {
            const ssize_t n = read(outFd_, buf, sizeof buf);
            if (n > 0) {
                if (onOutput) onOutput(std::string_view(buf, static_cast<size_t>(n)));
                else if (output_.size() < kMaxOutput) output_.append(buf, static_cast<size_t>(n));
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            close(outFd_);  // EOF
            outFd_ = -1;
            break;
        }
    }
    if (!exited_) {
        if (pidFd_ >= 0) {
            if (pidPoll.fd == pidFd_ && (pidPoll.revents & (POLLIN | POLLHUP | POLLERR))) reap(false);
        } else {
            reap(false);  // no pidfd (pre-5.3 kernel): checked whenever the loop wakes
        }
    }
    if (!exited_ || outFd_ >= 0) return false;
    closeFds();
    pid_ = -1;
    return true;
}

void ChildProcess::reap(bool block) {
    int status = 0;
    pid_t r;
    while ((r = waitpid(pid_, &status, block ? 0 : WNOHANG)) < 0 && errno == EINTR) {}
    if (r != pid_) return;
    exited_ = true;
    exitCode_ = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
    if (block) pid_ = -1;
}

void ChildProcess::closeFds() {
    if (pidFd_ >= 0) close(pidFd_);
    pidFd_ = -1;
    if (outFd_ >= 0) close(outFd_);
    outFd_ = -1;
}

std::string ChildProcess::takeOutput() {
    std::string out = std::move(output_);
    output_ = {};
    return out;
}

}  // namespace codenamemeep
