#!/usr/bin/env bash
# scripts/colors/apply-kde-colors.sh on a scratch config: the colour groups
# are replaced, everything else in kdeglobals and qt6ct.conf is kept, and a
# second run changes nothing.
set -euo pipefail
src=${1:?source root}
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

cat >"$tmp/scheme.colors" <<'S'
# comment
[General]
ColorScheme=Codenamemeep
Name=x

[Colors:View]
BackgroundNormal=#101010

[Colors:Header][Inactive]
BackgroundNormal=#202020

[WM]
activeBackground=#303030
S
printf '[ColorEffects:Disabled]\nColor=#0a0a0a\n' >"$tmp/qtct.conf"
mkdir -p "$tmp/config/qt6ct"
printf '[General]\nfont=Rubik,11\nColorScheme=Old\n\n[Colors:View]\nBackgroundNormal=#ffffff\n\n[Colors:Old]\nX=1\n\n[Icons]\nTheme=breeze-dark\n' >"$tmp/config/kdeglobals"
printf '[Appearance]\nstyle=Fusion\ncustom_palette=false\n\n[Fonts]\nfixed="Mono,10"\n' >"$tmp/config/qt6ct/qt6ct.conf"

run() { "$src/data/scripts/colors/apply-kde-colors.sh" --scheme "$tmp/scheme.colors" --qtct "$tmp/qtct.conf" \
        --config-home "$tmp/config" --no-notify; }
run
k="$tmp/config/kdeglobals"
grep -qx 'font=Rubik,11' "$k" || fail "font lost"
grep -qx 'Theme=breeze-dark' "$k" || fail "icons lost"
grep -qx 'ColorScheme=Codenamemeep' "$k" || fail "ColorScheme not set"
[ "$(grep -c '^ColorScheme=' "$k")" = 1 ] || fail "ColorScheme twice"
grep -q '#ffffff' "$k" && fail "old colour kept"
grep -q '^\[Colors:Old\]' "$k" && fail "old colour group kept"
grep -qx 'BackgroundNormal=#202020' "$k" || fail "Header][Inactive missing"
grep -qx 'activeBackground=#303030' "$k" || fail "WM missing"
grep -q '^# comment' "$k" && fail "scheme comment copied"
q="$tmp/config/qt6ct/qt6ct.conf"
grep -qx "color_scheme_path=$tmp/qtct.conf" "$q" || fail "qt6ct path"
grep -qx 'custom_palette=true' "$q" || fail "qt6ct custom_palette"
grep -qx 'style=Fusion' "$q" || fail "qt6ct style lost"
grep -qx 'fixed="Mono,10"' "$q" || fail "qt6ct font lost"
cp "$k" "$tmp/k1"; cp "$q" "$tmp/q1"
run
cmp -s "$k" "$tmp/k1" || fail "kdeglobals changed on the second run"
cmp -s "$q" "$tmp/q1" || fail "qt6ct.conf changed on the second run"
echo "kde-colors: all checks passed"
