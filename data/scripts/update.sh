#!/usr/bin/env bash
# Settings -> About's update buttons, run in a terminal so the output, sudo's
# password prompt and any question stay visible.
#   update.sh shell SOURCE_DIR [PREFIX]   pull, build and install codenamemeep
#   update.sh system                      update the whole system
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

restart_daemon() {  # restart_daemon BINARY
    local bin=$1 reply
    if ! "$bin" ping >/dev/null 2>&1; then
        info "codenamemeep is not running; it starts with your next Hyprland session."
        return 0
    fi
    read -r -p "Restart codenamemeep now to use the new version? [Y/n] " reply || return 0
    case $reply in
        [Nn]*) info "Not restarted. Later: $bin restart"; return 0 ;;
    esac
    run "$bin" restart
}

update_shell() {  # update_shell SOURCE_DIR [PREFIX]
    local src=$1 prefix=${2:-} build before after bin
    [ -e "$src/.git" ] && [ -f "$src/meson.build" ] ||
        { fail "The source checkout is not at $src any more. Clone it again and run ./install.sh."; return 1; }
    local tool
    for tool in git meson ninja; do
        have "$tool" || { fail "$tool is not installed."; return 1; }
    done
    if have flock; then
        exec 9>"${XDG_RUNTIME_DIR:-/tmp}/codenamemeep-update.lock"
        flock -n 9 || { fail "Another codenamemeep update is running."; return 1; }
    fi

    bold "Fetching changes in $src"
    before=$(git -C "$src" rev-parse HEAD) || return 1
    run git -C "$src" pull --ff-only ||
        { fail "git could not fast-forward (no network, local commits or edited files?). Nothing was changed."; return 1; }
    after=$(git -C "$src" rev-parse HEAD) || return 1
    if [ "$before" = "$after" ]; then
        info "Already up to date; rebuilding in case the installed copy is older."
    else
        git -C "$src" --no-pager log --oneline --no-decorate -n 20 "$before..$after"
    fi

    bold "Building and installing"
    build="$src/build-install"  # install.sh's build directory
    if [ -d "$build/meson-private" ]; then
        run meson setup --reconfigure "$build" "$src" ${prefix:+--prefix "$prefix"} --buildtype release || return 1
    else
        prefix=${prefix:-$HOME/.local}
        run meson setup "$build" "$src" --prefix "$prefix" --buildtype release || return 1
    fi
    run ninja -C "$build" || { fail "The build failed; the installed version is unchanged."; return 1; }
    run meson install -C "$build" --no-rebuild || return 1

    bold "Updated."
    info "Your settings and config files were not touched."
    if [ "$before" != "$after" ] && ! git -C "$src" diff --quiet "$before" "$after" -- data/hypr data/dots install.sh; then
        info "This update also changes the Hyprland or app configs or the installer."
        info "To apply those (it asks first and keeps backups): $src/install.sh"
    fi
    bin="${prefix:-$HOME/.local}/bin/codenamemeep"
    [ -x "$bin" ] || bin=$(command -v codenamemeep) || return 0
    restart_daemon "$bin"
}

main() {
    trap pause EXIT
    case ${1:-} in
        system) update_system || { fail "The update did not finish."; return 1; } ;;
        shell) [ $# -ge 2 ] || { fail "usage: update.sh shell SOURCE_DIR [PREFIX]"; return 2; }
               update_shell "$2" "${3:-}" ;;
        *) fail "usage: update.sh shell SOURCE_DIR [PREFIX] | update.sh system"; return 2 ;;
    esac
}

main "$@"; exit $?
