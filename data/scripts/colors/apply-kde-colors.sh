#!/usr/bin/env bash
# Applies the wallpaper colours matugen wrote (templates kde.colors and
# qtct-colors.conf) to Qt/KDE apps outside Plasma, without the
# kde-material-you-colors Python package:
#   * kdeglobals: the scheme's [Colors:*], [ColorEffects:*] and [WM] groups
#     replace the old ones and [General] ColorScheme names it; every other
#     setting (fonts, icons, shortcuts) stays. Read by the KDE platform theme
#     (QT_QPA_PLATFORMTHEME=kde, plasma-integration).
#   * qt5ct/qt6ct: their [Appearance] color_scheme_path points at the palette,
#     for QT_QPA_PLATFORMTHEME=qt6ct.
#   * running KDE apps are told to reload their palette (KGlobalSettings).
# Usage: apply-kde-colors.sh [--scheme FILE] [--qtct FILE] [--config-home DIR]
set -euo pipefail

CONFIG_HOME="${XDG_CONFIG_HOME:-$HOME/.config}"
SCHEME="${XDG_DATA_HOME:-$HOME/.local/share}/color-schemes/Codenamemeep.colors"
QTCT="${XDG_STATE_HOME:-$HOME/.local/state}/quickshell/user/generated/qtct-colors.conf"
NOTIFY=1
while [ $# -gt 0 ]; do
    case "$1" in
        --scheme) SCHEME=$2; shift ;;
        --qtct) QTCT=$2; shift ;;
        --config-home) CONFIG_HOME=$2; shift ;;
        --no-notify) NOTIFY=0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

# set_ini FILE GROUP KEY VALUE: sets one key, keeping everything else.
set_ini() {
    local file=$1 group=$2 key=$3 value=$4 tmp
    mkdir -p "$(dirname "$file")"
    [ -f "$file" ] || : >"$file"
    tmp=$(mktemp "$file.XXXXXX")
    # Blank lines are held back so a new key goes before a group's trailing gap.
    awk -v g="[$group]" -v k="$key" -v v="$value" '
        function flush() { if (in_group && !done) { print k "=" v; done = 1 } }
        function gap() { for (; blanks > 0; blanks--) print "" }
        /^[[:space:]]*$/ { blanks++; next }
        /^\[/ { flush(); gap(); in_group = ($0 == g); print; next }
        in_group && index($0, k "=") == 1 { gap(); if (!done) { print k "=" v; done = 1 } next }
        { gap(); print }
        END { flush(); gap(); if (!done) { print ""; print g; print k "=" v } }
    ' "$file" >"$tmp"
    mv -f -- "$tmp" "$file"
}

if [ -f "$SCHEME" ]; then
    kdeglobals="$CONFIG_HOME/kdeglobals"
    mkdir -p "$CONFIG_HOME"
    [ -f "$kdeglobals" ] || : >"$kdeglobals"
    # Keys outside the colour groups first, so the colour groups always end
    # the file and a second run writes the same bytes.
    set_ini "$kdeglobals" General ColorScheme Codenamemeep
    # A widget style that draws the palette well, unless one is chosen.
    if ! grep -q '^widgetStyle=' "$kdeglobals"; then
        for style in Darkly Breeze; do
            if compgen -G "/usr/lib*/qt6/plugins/styles/${style,,}6.so" >/dev/null ||
               compgen -G "/usr/lib*/qt6/plugins/styles/${style,,}.so" >/dev/null; then
                set_ini "$kdeglobals" KDE widgetStyle "$style"
                break
            fi
        done
    fi
    tmp=$(mktemp "$kdeglobals.XXXXXX")
    {
        # The old colour groups go; the rest is kept as it was.
        awk '/^\[/ { skip = ($0 ~ /^\[(Colors:|ColorEffects:|WM\])/) } !skip { print }' "$kdeglobals"
        echo
        awk '/^\[/ { skip = ($0 == "[General]") } !skip && !/^#/ { print }' "$SCHEME"
    } | cat -s >"$tmp"
    mv -f -- "$tmp" "$kdeglobals"
fi

if [ -f "$QTCT" ]; then
    for ct in qt5ct qt6ct; do
        # Only for the qtct that is installed or already configured.
        command -v "$ct" >/dev/null 2>&1 || [ -f "$CONFIG_HOME/$ct/$ct.conf" ] || continue
        set_ini "$CONFIG_HOME/$ct/$ct.conf" Appearance color_scheme_path "$QTCT"
        set_ini "$CONFIG_HOME/$ct/$ct.conf" Appearance custom_palette true
    done
fi

if [ "$NOTIFY" = 1 ] && command -v dbus-send >/dev/null 2>&1; then
    # KGlobalSettings::notifyChange(PaletteChanged, 0): open KDE apps repaint.
    dbus-send --session --type=signal /KGlobalSettings org.kde.KGlobalSettings.notifyChange int32:0 int32:0 || true
fi
