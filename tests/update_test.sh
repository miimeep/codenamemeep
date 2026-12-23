#!/bin/bash
# data/scripts/update.sh with fake package managers, git, meson and ninja:
# nothing real is run. PATH holds only the fakes and a few plain tools.
set -u
root=${1:?source root}
script="$root/data/scripts/update.sh"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
fail=0
check() { if ! eval "$1"; then echo "FAILED: $1"; fail=1; fi; }

mkdir -p "$tmp/tools" "$tmp/src/.git" "$tmp/prefix/bin"
for t in bash sh cat chmod; do ln -s "$(command -v $t)" "$tmp/tools/$t"; done
fake() {  # fake NAME [DIR]: logs its arguments
    printf '#!/bin/sh\necho "%s $*" >>"$LOG"\nexit ${FAKE_%s_STATUS:-0}\n' "$1" "$1" >"${2:-$tmp/tools}/$1"
    chmod +x "${2:-$tmp/tools}/$1"
}
export LOG="$tmp/log" HOME="$tmp/home" XDG_RUNTIME_DIR="$tmp"
os() { printf '%b' "$1" >"$tmp/os-release"; export CODENAMEMEEP_OS_RELEASE="$tmp/os-release"; }
update() { : >"$LOG"; printf '\n\n' | PATH="$tmp/tools" bash "$script" "$@" >"$tmp/out" 2>&1; }

fake sudo; fake pacman; fake emerge
os 'ID=arch\n'
update system
check '[ "$(cat "$LOG")" = "sudo pacman -Syu" ]'
fake yay; update system
check '[ "$(cat "$LOG")" = "yay -Syu" ]'
fake paru; update system
check '[ "$(cat "$LOG")" = "paru -Syu" ]'
os 'ID=cachyos\nID_LIKE="arch"\n'
update system
check '[ "$(cat "$LOG")" = "paru -Syu" ]'
os 'ID=gentoo\n'
update system
check '[ "$(cat "$LOG")" = "sudo emerge --sync
sudo emerge -uDUq @world" ]'
# A failed sync stops before the world update.
FAKE_sudo_STATUS=1 update system
check '[ $? -ne 0 ]'
check '[ "$(cat "$LOG")" = "sudo emerge --sync" ]'
os 'ID=nixos\n'
update system
check '[ $? -ne 0 ] && [ ! -s "$LOG" ]'

# codenamemeep itself.
fake git; fake meson; fake ninja; fake codenamemeep "$tmp/prefix/bin"
: >"$tmp/src/meson.build"
update shell "$tmp/src" "$tmp/prefix"
check '[ $? -eq 0 ]'
check 'grep -q "^git -C $tmp/src pull --ff-only$" "$LOG"'
check 'grep -q "^meson setup $tmp/src/build-install $tmp/src --prefix $tmp/prefix --buildtype release$" "$LOG"'
check 'grep -q "^ninja -C $tmp/src/build-install$" "$LOG"'
check 'grep -q "^meson install -C $tmp/src/build-install --no-rebuild$" "$LOG"'
check 'grep -q "^codenamemeep restart$" "$LOG"'
# A failed build installs and restarts nothing.
FAKE_ninja_STATUS=1 update shell "$tmp/src" "$tmp/prefix"
check '[ $? -ne 0 ]'
check '! grep -qE "meson install|codenamemeep restart" "$LOG"'
# A failed pull builds nothing.
FAKE_git_STATUS=1 update shell "$tmp/src" "$tmp/prefix"
check '[ $? -ne 0 ] && ! grep -q "^meson" "$LOG"'
update shell "$tmp/nowhere"
check '[ $? -ne 0 ] && [ ! -s "$LOG" ]'
exit $fail
