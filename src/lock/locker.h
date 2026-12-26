// `codenamemeep lock`: the lock screen as its own process on
// ext-session-lock-v1, so that a crash, restart or update of the shell cannot
// touch a locked session. A small parent holds the one-instance lock and
// starts the screen again if it dies while locked (Hyprland keeps the session
// locked meanwhile; misc.allow_session_lock_restore lets the new one in).
#pragma once

namespace codenamemeep {

inline constexpr const char* kLockArg = "lock";
int lockMain();

}  // namespace codenamemeep
