#!/usr/bin/env bash
# data/dots: the ii rice's app configs stay byte-identical to dots-hyprland
# (SHA256SUMS was made from upstream commit bebf66da89cd), the GPL-3.0 text
# and attribution are there, and the venv requirements are ii's without AI.
set -euo pipefail
src=${1:?source root}
fail() { echo "FAIL: $*" >&2; exit 1; }
cd "$src/data"
sha256sum --quiet -c dots/SHA256SUMS || fail "a bundled dots-hyprland file was changed"
grep -q "GNU GENERAL PUBLIC LICENSE" dots/LICENSE || fail "GPL-3.0 text missing"
grep -q "Version 3" dots/LICENSE || fail "not GPL version 3"
grep -q "bebf66da89cd" dots/README.md || fail "attribution lacks the upstream commit"
grep -qx "include ~/.local/state/quickshell/user/generated/terminal/kitty-theme.conf" dots/config/kitty/kitty.conf ||
    fail "kitty.conf lost its colour include"
[ -x matugen/templates/kde/kde-material-you-colors-wrapper.sh ] || fail "KDE wrapper not executable"
grep -qx "kde-material-you-colors==1.10.1" dots/requirements.txt || fail "kde-material-you-colors pin"
grep -qiE "^(google-auth|google-generativeai|openai)" dots/requirements.txt && fail "AI package in requirements"
grep -q "templates/gtk-3.0/gtk.css" matugen/config.toml.in || fail "GTK template not in the matugen config"
grep -q '"$DATA_DIR/matugen/templates/kde/kde-material-you-colors-wrapper.sh"' scripts/colors/switchwall.sh ||
    fail "switchwall.sh doesn't fall back to the bundled wrapper"
grep -q 'hl.env("QT_QPA_PLATFORMTHEME", "kde")' hypr/env.lua || fail "env.lua: QT_QPA_PLATFORMTHEME"
grep -q 'hl.env("XDG_MENU_PREFIX", "plasma-")' hypr/env.lua || fail "env.lua: XDG_MENU_PREFIX"
echo "dots: all checks passed"
