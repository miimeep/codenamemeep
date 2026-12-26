#include "lock/auth.h"

#include <fcntl.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <signal.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>

namespace codenamemeep {

namespace {

constexpr size_t kMaxPassword = 4096;

struct Secret {
    char data[kMaxPassword + 1] = {};
    size_t size = 0;
    ~Secret() { explicit_bzero(data, sizeof data); }
};

int converse(int count, const pam_message** messages, pam_response** responses, void* data) {
    if (count <= 0 || count > PAM_MAX_NUM_MSG) return PAM_CONV_ERR;
    auto* replies = static_cast<pam_response*>(std::calloc(static_cast<size_t>(count), sizeof(pam_response)));
    if (!replies) return PAM_BUF_ERR;
    const auto* secret = static_cast<const Secret*>(data);
    for (int i = 0; i < count; ++i) {
        if (messages[i]->msg_style != PAM_PROMPT_ECHO_OFF && messages[i]->msg_style != PAM_PROMPT_ECHO_ON) continue;
        replies[i].resp = strdup(secret ? secret->data : "");
    }
    *responses = replies;
    return PAM_SUCCESS;
}

std::string userName() {
    const passwd* pw = getpwuid(getuid());
    return pw ? pw->pw_name : "";
}

// LockScreen.qml's unlockKeyring() (scripts/keyring/unlock.sh), when the login
// keyring is locked. Detached: the unlock does not wait for it.
void unlockKeyring(const Secret& secret) {
    int fds[2];
    if (pipe(fds) != 0) return;
    const pid_t middle = fork();
    if (middle == 0) {
        setsid();
        if (fork() != 0) _exit(0);
        close(fds[1]);
        dup2(fds[0], STDIN_FILENO);
        close(fds[0]);
        const int null = open("/dev/null", O_WRONLY);
        if (null >= 0) dup2(null, STDOUT_FILENO);
        execlp("bash", "bash", "-c",
               "command -v gnome-keyring-daemon >/dev/null || exit 0\n"
               "[ \"$(busctl --user get-property org.freedesktop.secrets /org/freedesktop/secrets/collection/login "
               "org.freedesktop.Secret.Collection Locked 2>/dev/null)\" = 'b false' ] && exit 0\n"
               "killall -q -u \"$(whoami)\" gnome-keyring-daemon\n"
               "exec gnome-keyring-daemon --daemonize --login",
               static_cast<char*>(nullptr));
        _exit(127);
    }
    close(fds[0]);
    if (middle > 0) {
        (void)!write(fds[1], secret.data, secret.size);
        waitpid(middle, nullptr, 0);
    }
    close(fds[1]);
}

}  // namespace

int lockAuthMain(int argc, char** argv) {
    const rlimit noCore{0, 0};
    setrlimit(RLIMIT_CORE, &noCore);
    signal(SIGPIPE, SIG_IGN);
    if (argc < 3) return kAuthFailed;
    const std::string mode = argv[2];
    const std::string user = userName();
    if (user.empty()) return kAuthFailed;

    Secret secret;
    const bool fingerprint = mode == "fingerprint";
    if (!fingerprint) {
        ssize_t n;
        while (secret.size < kMaxPassword
               && (n = read(STDIN_FILENO, secret.data + secret.size, kMaxPassword - secret.size)) > 0) {
            secret.size += static_cast<size_t>(n);
        }
    }

    const pam_conv conv{converse, fingerprint ? nullptr : &secret};
    pam_handle_t* pam = nullptr;
    int result;
    if (fingerprint) {
        if (argc < 4) return kAuthFailed;
        result = pam_start_confdir("fprintd.conf", user.c_str(), &conv, argv[3], &pam);
    } else {
        // Our own service when one is installed, else hyprlock's, else login's.
        struct stat st{};
        const char* service = stat("/etc/pam.d/codenamemeep", &st) == 0 ? "codenamemeep"
                              : stat("/etc/pam.d/hyprlock", &st) == 0   ? "hyprlock"
                                                                        : "login";
        result = pam_start(service, user.c_str(), &conv, &pam);
    }
    if (result != PAM_SUCCESS) return kAuthFailed;
    result = pam_authenticate(pam, 0);
    pam_end(pam, result);
    if (result == PAM_SUCCESS) {
        if (mode == "password" && argc > 3 && strcmp(argv[3], "--keyring") == 0) unlockKeyring(secret);
        return kAuthOk;
    }
    return fingerprint && result == PAM_AUTHINFO_UNAVAIL ? kAuthUnavailable : kAuthFailed;
}

bool AuthProcess::start(const std::string& arg1, const std::string& arg2, const std::string& input) {
    if (running()) return false;
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) return false;
    const pid_t pid = fork();
    if (pid == 0) {
        dup2(fds[0], STDIN_FILENO);  // dup2 clears close-on-exec
        execl("/proc/self/exe", "codenamemeep", kLockAuthArg, arg1.c_str(), arg2.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    close(fds[0]);
    if (pid < 0) {
        close(fds[1]);
        return false;
    }
    // At most kMaxPassword bytes: fits the pipe's buffer, so this cannot block.
    if (!input.empty()) (void)!write(fds[1], input.data(), input.size());
    close(fds[1]);
    pid_ = pid;
    pidFd_ = static_cast<int>(syscall(SYS_pidfd_open, pid, 0));
    if (pidFd_ < 0) {
        abort();
        return false;
    }
    return true;
}

std::optional<int> AuthProcess::finish() {
    if (!running()) return std::nullopt;
    int status = 0;
    if (waitpid(pid_, &status, WNOHANG) != pid_) return std::nullopt;
    pid_ = -1;
    close(pidFd_);
    pidFd_ = -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : kAuthFailed;
}

void AuthProcess::abort() {
    if (pid_ > 0) {
        kill(pid_, SIGKILL);
        waitpid(pid_, nullptr, 0);
    }
    if (pidFd_ >= 0) close(pidFd_);
    pid_ = -1;
    pidFd_ = -1;
}

}  // namespace codenamemeep
