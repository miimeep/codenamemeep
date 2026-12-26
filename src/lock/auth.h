// PAM for the lock screen (LockContext.qml's two PamContexts), in a helper
// process: pam_authenticate blocks, and the daemon has no threads. The
// password goes over a pipe, never in argv or the environment. The helper's
// exit code is the whole answer, and only kAuthOk unlocks.
#pragma once

#include <sys/types.h>

#include <optional>
#include <string>

namespace codenamemeep {

// `codenamemeep --lock-auth password [--keyring]` (password on stdin)
// `codenamemeep --lock-auth fingerprint CONFDIR`
inline constexpr const char* kLockAuthArg = "--lock-auth";
int lockAuthMain(int argc, char** argv);

inline constexpr int kAuthOk = 0;
inline constexpr int kAuthFailed = 1;
inline constexpr int kAuthUnavailable = 2;  // a fingerprint timeout: try again

class AuthProcess {
public:
    AuthProcess() = default;
    AuthProcess(const AuthProcess&) = delete;
    AuthProcess& operator=(const AuthProcess&) = delete;
    ~AuthProcess() { abort(); }

    // Runs this binary with `args`, writing `input` to its stdin.
    bool start(const std::string& arg1, const std::string& arg2, const std::string& input);
    bool running() const { return pid_ > 0; }
    int fd() const { return pidFd_; }  // readable once it has exited
    // The exit code once it has exited (kAuthFailed for a crash).
    std::optional<int> finish();
    void abort();

private:
    pid_t pid_ = -1;
    int pidFd_ = -1;
};

}  // namespace codenamemeep
