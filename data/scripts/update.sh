#!/usr/bin/env bash
# Settings -> About's update buttons.
#   update.sh check SOURCE_DIR [PREFIX]               prints "available" or "current"
#   update.sh apply SOURCE_DIR PREFIX STATUS_FILE     pull and reinstall, unattended:
#       every installer question is answered yes; progress goes to STATUS_FILE as
#       "PERCENT running|done|failed PID", output to the log below
#   update.sh system                                  update the whole system (in a terminal)
# Everything is in functions and the last line exits, so bash has read the
# whole file before `meson install` replaces it.
set -uo pipefail

bold() { printf '\033[1m%s\033[0m\n' "$*"; }
info() { printf '  %s\n' "$*"; }
fail() { printf '\033[31m%s\033[0m\n' "$*" >&2; return 1; }
have() { command -v "$1" >/dev/null 2>&1; }
run() { printf '  $ %s\n' "$*"; "$@"; }
pause() {
    printf '\n'
    read -r -p "Press Enter to close this window. " _ || true
}

# /etc/os-release, never sourced.
osr() {
    local line value file=${CODENAMEMEEP_OS_RELEASE:-/etc/os-release}
    [ -r "$file" ] || return 0
    while IFS= read -r line; do
        [ "${line%%=*}" = "$1" ] || continue
        value=${line#*=}
        value=${value#[\"\']}
        printf '%s' "${value%[\"\']}"
        return 0
    done <"$file"
}

update_system() {
    local family=other sudo=sudo
    case " $(osr ID) $(osr ID_LIKE) " in
        *" gentoo "*) family=gentoo ;;
        *" arch "*) family=arch ;;
    esac
    have sudo || { have doas && sudo=doas; }
    bold "Updating $(osr PRETTY_NAME)"
    case $family in
        arch)
            # The AUR helpers ask for sudo themselves and must not run as root.
            if have paru; then run paru -Syu
            elif have yay; then run yay -Syu
            else run "$sudo" pacman -Syu
            fi ;;
        gentoo)
            run "$sudo" emerge --sync && run "$sudo" emerge -uDUq @world ;;
        *)
            fail "Only Arch and Gentoo (and systems based on them) are known here; use your package manager." ;;
    esac
}

STATE_DIR=${XDG_STATE_HOME:-$HOME/.local/state}/codenamemeep
export GIT_TERMINAL_PROMPT=0  # nobody is there to type a password for git

checkout() {  # checkout SOURCE_DIR
    [ -e "$1/.git" ] && [ -f "$1/meson.build" ] && have git ||
        { fail "The source checkout is not at $1 any more. Clone it again and run ./install.sh."; return 1; }
}

check_shell() {  # check_shell SOURCE_DIR [PREFIX]
    local src=$1 bin=${2:-$HOME/.local}/bin/codenamemeep behind head stale=0
    checkout "$src" || return 1
    git -C "$src" fetch --quiet || return 1
    behind=$(git -C "$src" rev-list --count 'HEAD..@{u}') || return 1
    head=$(git -C "$src" rev-parse HEAD) || return 1
    # Pulled or committed but never installed. Without install.sh's note, go by the binary's age.
    if [ -f "$STATE_DIR/installed-commit" ]; then
        [ "$(cat "$STATE_DIR/installed-commit")" = "$head" ] || stale=1
    elif [ -x "$bin" ]; then
        [ "$(stat -c %Y "$bin")" -ge "$(git -C "$src" log -1 --format=%ct)" ] || stale=1
    fi
    if [ "$behind" -gt 0 ] || [ $stale = 1 ]; then echo available; else echo current; fi
}

PERCENT=0
STATUS=
status() {  # status PERCENT STATE: never goes backwards
    [ "$1" -gt "$PERCENT" ] && PERCENT=$1
    printf '%s %s %s\n' "$PERCENT" "$2" "$$" >"$STATUS.tmp" && mv -f -- "$STATUS.tmp" "$STATUS"
}

# install.sh's output -> the log, and its section titles and ninja's [n/m] -> percent.
follow() {
    local line step
    while IFS= read -r line; do
        printf '%s\n' "$line"
        step=0
        case $line in
            *$'\e[1mPackages'*) step=12 ;;
            *$'\e[1mNetworkManager'*) step=18 ;;
            *$'\e[1mFonts'*) step=22 ;;
            *$'\e[1mCursor'*) step=26 ;;
            *$'\e[1mPython venv'*) step=30 ;;
            *$'\e[1mReal-ESRGAN'*) step=34 ;;
            *$'\e[1mBuild and install'*) step=38 ;;
            *'$ meson install'*) step=88 ;;
            *$'\e[1mNotification daemon'*) step=91 ;;
            *$'\e[1mWallpaper colours'*) step=92 ;;
            *$'\e[1mii app configs'*) step=94 ;;
            *$'\e[1mHyprland config'*) step=96 ;;
            *$'\e[1mLock screen'*) step=97 ;;
            *$'\e[1meza icons'*) step=98 ;;
            *$'\e[1mDone.'*) step=99 ;;
            *)
                if [[ $line =~ ^\[([0-9]+)/([0-9]+)\] ]] && [ "${BASH_REMATCH[2]}" -ge 5 ]; then
                    step=$((40 + 45 * BASH_REMATCH[1] / BASH_REMATCH[2]))
                fi ;;
        esac
        [ $step -eq 0 ] || status "$step" running
    done
}

apply_shell() {  # apply_shell SOURCE_DIR PREFIX STATUS_FILE
    local src=$1 prefix=${2:-$HOME/.local} bin
    STATUS=$3
    mkdir -p "$(dirname "$STATUS")" "$STATE_DIR"
    if have flock; then
        exec 9>"${XDG_RUNTIME_DIR:-/tmp}/codenamemeep-update.lock"
        flock -n 9 || return 1  # the running one keeps reporting
    fi
    exec >"$STATE_DIR/update.log" 2>&1 </dev/null
    status 2 running
    checkout "$src" || { status 2 failed; return 1; }
    run git -C "$src" pull --ff-only || { status 2 failed; return 1; }
    status 10 running
    export SUDO_ASKPASS="$src/data/scripts/askpass.sh"
    "$src/install.sh" --all --prefix "$prefix" 2>&1 9>&- | follow
    if [ "${PIPESTATUS[0]}" != 0 ]; then
        read -r PERCENT _ <"$STATUS"  # follow ran in the pipe's subshell
        status 0 failed; return 1
    fi
    status 100 done
    unset SUDO_ASKPASS
    bin="$prefix/bin/codenamemeep"
    sleep 3  # long enough to read the finished bar; the restart closes Settings
    if "$bin" ping >/dev/null 2>&1; then run "$bin" restart 9>&-; fi
}

main() {
    case ${1:-} in
        system) trap pause EXIT
                update_system || { fail "The update did not finish."; return 1; } ;;
        check) [ $# -ge 2 ] && check_shell "$2" "${3:-}" ;;
        apply) [ $# -ge 4 ] && apply_shell "$2" "$3" "$4" ;;
        *) fail "usage: update.sh check|apply SOURCE_DIR ... | update.sh system"; return 2 ;;
    esac
}

main "$@"; exit $?
