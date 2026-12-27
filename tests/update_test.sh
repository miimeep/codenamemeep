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

# codenamemeep itself: the check and the unattended update.
for t in mkdir mv dirname rm stat; do ln -s "$(command -v $t)" "$tmp/tools/$t"; done
printf '#!/bin/sh\n' >"$tmp/tools/sleep"; chmod +x "$tmp/tools/sleep"
cat >"$tmp/tools/git" <<'EOF'
#!/bin/sh
echo "git $*" >>"$LOG"
case "$*" in
    *rev-list*) echo "${FAKE_BEHIND:-0}" ;;
    *"rev-parse HEAD"*) echo abc ;;
    *"log -1"*) echo 0 ;;
    *pull*) exit ${FAKE_git_STATUS:-0} ;;
esac
EOF
chmod +x "$tmp/tools/git"
fake codenamemeep "$tmp/prefix/bin"
: >"$tmp/src/meson.build"
cat >"$tmp/src/install.sh" <<'EOF'
#!/bin/sh
echo "install.sh $*" >>"$LOG"
printf '\033[1mBuild and install\033[0m\n[5/10] Compiling\n'
read -r answer && echo "stdin was open" >>"$LOG"
exit ${FAKE_install_STATUS:-0}
EOF
chmod +x "$tmp/src/install.sh"

check_update() { update check "$tmp/src" "$tmp/prefix"; cat "$tmp/out"; }
check '[ "$(check_update)" = current ]'
check '[ "$(FAKE_BEHIND=2 check_update)" = available ]'
mkdir -p "$HOME/.local/state/codenamemeep"
echo old >"$HOME/.local/state/codenamemeep/installed-commit"  # checkout newer than the install
check '[ "$(check_update)" = available ]'
echo abc >"$HOME/.local/state/codenamemeep/installed-commit"
check '[ "$(check_update)" = current ]'

apply() { update apply "$tmp/src" "$tmp/prefix" "$tmp/run/status"; }
apply
check '[ $? -eq 0 ]'
check 'grep -q "^git -C $tmp/src pull --ff-only$" "$LOG"'
check 'grep -q "^install.sh --all --prefix $tmp/prefix$" "$LOG"'
check 'grep -q "^codenamemeep restart$" "$LOG" && ! grep -q "stdin was open" "$LOG"'
check 'read -r pct state _ <"$tmp/run/status" && [ "$pct $state" = "100 done" ]'
check '[ ! -s "$tmp/out" ] && grep -q "Compiling" "$HOME/.local/state/codenamemeep/update.log"'
# A failed install restarts nothing and says so; the bar stays where it got.
FAKE_install_STATUS=1 apply
check '[ $? -ne 0 ] && ! grep -q "codenamemeep restart" "$LOG"'
check 'read -r pct state _ <"$tmp/run/status" && [ "$pct $state" = "62 failed" ]'
# A failed pull installs nothing.
FAKE_git_STATUS=1 apply
check '[ $? -ne 0 ] && ! grep -q "^install.sh" "$LOG"'
update check "$tmp/nowhere"
check '[ $? -ne 0 ] && [ ! -s "$LOG" ]'
exit $fail
