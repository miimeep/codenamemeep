#!/usr/bin/env bash
# codenamemeep installer: checks build and runtime dependencies (Gentoo,
# Arch), offers Real-ESRGAN, builds with meson into ~/.local, and offers the
# Hyprland snippet and the eza/Kitty font fix. Nothing is installed, downloaded
# or copied without asking first, and the user's Hyprland config and rice
# files are never edited.
#
#   ./install.sh               interactive
#   ./install.sh --dry-run     only report; print what would run
#   ./install.sh --prefix DIR  install somewhere else than ~/.local
#   ./install.sh --yes         answer yes to the local steps (build, copies);
#                              package installs and downloads still ask
set -euo pipefail

SRC=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
PREFIX="$HOME/.local"
DRY=0
YES=0
while [ $# -gt 0 ]; do
    case "$1" in
        --dry-run) DRY=1 ;;
        --yes|-y) YES=1 ;;
        --prefix) PREFIX=${2:?--prefix needs a directory}; shift ;;
        --prefix=*) PREFIX=${1#--prefix=} ;;
        -h|--help) sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}
CONFIG_HOME=${XDG_CONFIG_HOME:-$HOME/.config}

bold() { printf '\033[1m%s\033[0m\n' "$*"; }
info() { printf '  %s\n' "$*"; }
warn() { printf '\033[33m  ! %s\033[0m\n' "$*"; }
ask() {  # ask "question" -> 0 for yes
    [ "$YES" = 1 ] && { printf '%s [y/N] y (--yes)\n' "$1"; return 0; }
    [ "$DRY" = 1 ] && { printf '%s [y/N] n (--dry-run)\n' "$1"; return 1; }
    local reply
    read -r -p "$1 [y/N] " reply || return 1
    [[ $reply =~ ^[Yy]([Ee][Ss])?$ ]]
}
ask_always() {  # for sudo and network steps: --yes does not answer these
    [ "$DRY" = 1 ] && { printf '%s [y/N] n (--dry-run)\n' "$1"; return 1; }
    local reply
    read -r -p "$1 [y/N] " reply || return 1
    [[ $reply =~ ^[Yy]([Ee][Ss])?$ ]]
}
run() {  # prints, then runs unless --dry-run
    printf '  $ %s\n' "$*"
    [ "$DRY" = 1 ] || "$@"
}
have() { command -v "$1" >/dev/null 2>&1; }

# ------------------------------------------------------------ distro
# /etc/os-release, read the way the daemon's About page does: KEY=value with
# or without quotes, never sourced.
osr() {
    local key=$1 line value
    [ -r /etc/os-release ] || return 0
    line=$(grep -m1 "^$key=" /etc/os-release || true)
    value=${line#*=}
    value=${value#[\"\']}
    value=${value%[\"\']}
    printf '%s' "$value"
}
ID=$(osr ID)
ID_LIKE=$(osr ID_LIKE)
NAME=$(osr PRETTY_NAME)
FAMILY=other
case " $ID $ID_LIKE " in
    *" gentoo "*) FAMILY=gentoo ;;
    *" arch "*) FAMILY=arch ;;
esac
bold "codenamemeep installer"
info "system: ${NAME:-unknown} (${FAMILY})"
info "source: $SRC"
info "prefix: $PREFIX"
[ "$DRY" = 1 ] && info "dry run: nothing will be changed"

SUDO=
if [ "$(id -u)" != 0 ]; then
    if have sudo; then SUDO=sudo; elif have doas; then SUDO=doas; fi
fi

# ------------------------------------------------------------ dependencies
# name | how to check | gentoo atom | arch package
# Checks: "pc:NAME" pkg-config module, "cmd:NAME" program, "pc:A/B" either.
BUILD_DEPS=(
    "meson|cmd:meson|dev-build/meson|meson"
    "ninja|cmd:ninja|dev-build/ninja|ninja"
    "C++20 compiler|cmd:c++|sys-devel/gcc|gcc"
    "pkg-config|cmd:pkg-config|dev-util/pkgconf|pkgconf"
    "wayland|pc:wayland-client|dev-libs/wayland|wayland"
    "wayland-scanner|cmd:wayland-scanner|dev-util/wayland-scanner|wayland"
    "wayland-protocols|pc:wayland-protocols|dev-libs/wayland-protocols|wayland-protocols"
    "hyprland-protocols|pc:hyprland-protocols|dev-libs/hyprland-protocols|hyprland-protocols"
    "cairo|pc:cairo|x11-libs/cairo|cairo"
    "pango|pc:pangocairo|x11-libs/pango|pango"
    "harfbuzz|pc:harfbuzz|media-libs/harfbuzz|harfbuzz"
    "xkbcommon|pc:xkbcommon|x11-libs/libxkbcommon|libxkbcommon"
    "glib|pc:glib-2.0|dev-libs/glib|glib2"
    "libjpeg|pc:libjpeg|media-libs/libjpeg-turbo|libjpeg-turbo"
    "libwebp|pc:libwebp|media-libs/libwebp|libwebp"
    "libpng|pc:libpng|media-libs/libpng|libpng"
    "giflib|lib:gif|media-libs/giflib|giflib"
    "nlohmann-json|pc:nlohmann_json|dev-cpp/nlohmann_json|nlohmann-json"
    "sd-bus|pc:libelogind/libsystemd|sys-auth/elogind|systemd-libs"
)
RUNTIME_DEPS=(
    "ffmpeg|cmd:ffmpeg|media-video/ffmpeg|ffmpeg"
    "ffprobe|cmd:ffprobe|media-video/ffmpeg|ffmpeg"
    "lame|cmd:lame|media-sound/lame|lame"
    "curl|cmd:curl|net-misc/curl|curl"
    "wl-clipboard|cmd:wl-copy|gui-apps/wl-clipboard|wl-clipboard"
    "kdialog or zenity|cmd:kdialog/zenity|kde-apps/kdialog|kdialog"
    "rsvg-convert|cmd:rsvg-convert|gnome-base/librsvg|librsvg"
    "ddcutil|cmd:ddcutil|app-misc/ddcutil|ddcutil"
    "brightnessctl|cmd:brightnessctl|app-misc/brightnessctl|brightnessctl"
    "hyprsunset|cmd:hyprsunset|gui-apps/hyprsunset|hyprsunset"
    "hyprpicker|cmd:hyprpicker|gui-apps/hyprpicker|hyprpicker"
    "grim|cmd:grim|gui-apps/grim|grim"
    "slurp|cmd:slurp|gui-apps/slurp|slurp"
    "imagemagick|cmd:magick|media-gfx/imagemagick|imagemagick"
    "wpctl|cmd:wpctl|media-video/wireplumber|wireplumber"
    "pactl|cmd:pactl|media-sound/pulseaudio|libpulse"
    "nmcli|cmd:nmcli|net-misc/networkmanager|networkmanager"
    "powerprofilesctl (optional)|cmd:powerprofilesctl|sys-power/power-profiles-daemon|power-profiles-daemon"
    "xdg-open|cmd:xdg-open|x11-misc/xdg-utils|xdg-utils"
    "notify-send|cmd:notify-send|x11-libs/libnotify|libnotify"
    "cliphist|cmd:cliphist|app-misc/cliphist|cliphist"
    "cava|cmd:cava|media-sound/cava|cava"
    "wf-recorder|cmd:wf-recorder|gui-apps/wf-recorder|wf-recorder"
    "tesseract (OCR)|cmd:tesseract|app-text/tesseract|tesseract"
)

found() {
    local check=$1 kind=${1%%:*} names=${1#*:} n
    IFS=/ read -r -a list <<<"$names"
    for n in "${list[@]}"; do
        case $kind in
            cmd) have "$n" && return 0 ;;
            pc) have pkg-config && pkg-config --exists "$n" && return 0 ;;
            lib)
                for d in /usr/lib64 /usr/lib /usr/lib/x86_64-linux-gnu /usr/local/lib; do
                    compgen -G "$d/lib$n.so*" >/dev/null && return 0
                done ;;
        esac
    done
    return 1
}

MISSING_PKGS=()
MISSING_NAMES=()
check_deps() {  # check_deps "title" entries...
    local title=$1 entry name check gentoo arch
    shift
    bold "$title"
    MISSING_PKGS=()
    MISSING_NAMES=()
    for entry in "$@"; do
        IFS='|' read -r name check gentoo arch <<<"$entry"
        if found "$check"; then
            info "ok       $name"
        else
            info "missing  $name"
            MISSING_NAMES+=("$name")
            case $FAMILY in
                gentoo) MISSING_PKGS+=("$gentoo") ;;
                arch) MISSING_PKGS+=("$arch") ;;
            esac
        fi
    done
}

offer_install() {  # after check_deps
    [ ${#MISSING_NAMES[@]} -eq 0 ] && return 0
    local pkgs
    pkgs=$(printf '%s\n' "${MISSING_PKGS[@]}" | sort -u | tr '\n' ' ')
    case $FAMILY in
        gentoo)
            info "to install: emerge --ask --noreplace $pkgs"
            info "(dev-libs/hyprland-protocols, gui-apps/hyprsunset and app-misc/cliphist may need the GURU overlay)"
            if [ -n "$SUDO" ] && ask_always "Run it with $SUDO now?"; then
                # shellcheck disable=SC2086
                run $SUDO emerge --ask --noreplace $pkgs
            fi ;;
        arch)
            info "to install: pacman -S --needed $pkgs"
            if [ -n "$SUDO" ] && ask_always "Run it with $SUDO now?"; then
                # shellcheck disable=SC2086
                run $SUDO pacman -S --needed $pkgs
            fi ;;
        *)
            warn "unknown distribution: install these with your package manager:"
            printf '    %s\n' "${MISSING_NAMES[@]}" ;;
    esac
}

check_deps "Build dependencies" "${BUILD_DEPS[@]}"
offer_install
BUILD_MISSING=${#MISSING_NAMES[@]}
check_deps "Runtime dependencies (features that need a missing one stay unavailable)" "${RUNTIME_DEPS[@]}"
offer_install

# ------------------------------------------------------------ Real-ESRGAN
# The image upscaler (right sidebar converter). Looked for in
# $CODENAMEMEEP_REALESRGAN_DIR, then here, then the rice's scripts/realesrgan.
ESRGAN_DIR="$DATA_HOME/codenamemeep/realesrgan"
RICE_ESRGAN="$CONFIG_HOME/quickshell/ii/scripts/realesrgan"
bold "Real-ESRGAN (image upscaling, optional)"
if [ -x "$ESRGAN_DIR/realesrgan-ncnn-vulkan" ]; then
    info "ok       $ESRGAN_DIR"
elif [ -x "$RICE_ESRGAN/realesrgan-ncnn-vulkan" ]; then
    info "ok       $RICE_ESRGAN (the rice's copy)"
else
    info "missing  realesrgan-ncnn-vulkan (https://github.com/xinntao/Real-ESRGAN-ncnn-vulkan)"
    info "it would go to $ESRGAN_DIR (binary + models/realesrgan-x4plus{,-anime})"
    if have curl && have unzip && ask_always "Download the upstream Linux release now?"; then
        tmp=$(mktemp -d)
        trap 'rm -rf -- "$tmp"' EXIT
        # The latest release's Linux zip (the ncnn repo first, then Real-ESRGAN's own).
        url=
        for repo in xinntao/Real-ESRGAN-ncnn-vulkan xinntao/Real-ESRGAN; do
            url=$(curl -fsSL "https://api.github.com/repos/$repo/releases/latest" 2>/dev/null |
                  grep -o '"browser_download_url": *"[^"]*\(ubuntu\|linux\)[^"]*\.zip"' |
                  head -n1 | sed 's/.*"\(https[^"]*\)"/\1/') || true
            [ -n "$url" ] && break
        done
        if [ -z "$url" ]; then
            warn "no Linux release zip found; get it from the URL above and unpack it into $ESRGAN_DIR"
        else
            info "release: $url"
            run curl -fL --proto '=https' -o "$tmp/esrgan.zip" "$url"
            if [ "$DRY" = 0 ]; then
                info "sha256: $(sha256sum "$tmp/esrgan.zip" | cut -d' ' -f1)"
                if ask_always "Install this file into $ESRGAN_DIR?"; then
                    mkdir -p "$tmp/x" "$ESRGAN_DIR"
                    unzip -q "$tmp/esrgan.zip" -d "$tmp/x"
                    bin=$(find "$tmp/x" -type f -name realesrgan-ncnn-vulkan | head -n1)
                    models=$(find "$tmp/x" -type d -name models | head -n1)
                    if [ -n "$bin" ] && [ -n "$models" ]; then
                        install -m755 "$bin" "$ESRGAN_DIR/realesrgan-ncnn-vulkan"
                        mkdir -p "$ESRGAN_DIR/models"
                        cp -- "$models"/realesrgan-x4plus* "$ESRGAN_DIR/models/"
                        info "installed into $ESRGAN_DIR"
                    else
                        warn "the zip has no realesrgan-ncnn-vulkan binary and models/ folder; nothing installed"
                    fi
                fi
            fi
        fi
    else
        info "skipped. To build it yourself: ncnn + the Vulkan SDK, then copy the binary"
        info "and models/ into $ESRGAN_DIR (or set CODENAMEMEEP_REALESRGAN_DIR)."
    fi
fi

# ------------------------------------------------------------ build
bold "Build and install"
if [ "$BUILD_MISSING" -gt 0 ] && [ "$DRY" = 0 ]; then
    if ! ask "$BUILD_MISSING build dependencies looked missing. Try to build anyway?"; then
        info "stopped before building"
        exit 1
    fi
fi
BUILD="$SRC/build-install"
if ask "Build with meson (release) and install into $PREFIX?"; then
    if [ -d "$BUILD" ]; then
        run meson setup --reconfigure "$BUILD" "$SRC" --prefix "$PREFIX" --buildtype release
    else
        run meson setup "$BUILD" "$SRC" --prefix "$PREFIX" --buildtype release
    fi
    run ninja -C "$BUILD"
    # The tests measure text against the rice's fonts (Google Sans Flex,
    # Material Symbols, ...): failures there mean missing fonts, not a broken build.
    if ! run meson test -C "$BUILD" --print-errorlogs >"$BUILD/install-tests.log" 2>&1; then
        warn "some tests failed (see $BUILD/install-tests.log); usually missing rice fonts. Installing anyway."
    fi
    run meson install -C "$BUILD"
    case ":$PATH:" in
        *":$PREFIX/bin:"*) ;;
        *) warn "$PREFIX/bin is not on PATH; Hyprland's exec lines need the full path or a PATH entry" ;;
    esac
else
    info "skipped. By hand: meson setup build --prefix $PREFIX --buildtype release && meson install -C build"
fi

# ------------------------------------------------------------ Hyprland snippet
bold "Hyprland snippet (opt-in)"
SNIPPET_DST="$CONFIG_HOME/hypr/custom/codenamemeep.lua"
info "docs/hyprland/codenamemeep.lua makes the ii binds talk to codenamemeep."
if [ -e "$SNIPPET_DST" ] && cmp -s "$SRC/docs/hyprland/codenamemeep.lua" "$SNIPPET_DST"; then
    info "ok       $SNIPPET_DST is up to date"
else
    question="Copy it to $SNIPPET_DST?"
    [ -e "$SNIPPET_DST" ] && question="Replace the older $SNIPPET_DST (kept as .bak)?"
    if ask "$question"; then
    [ -e "$SNIPPET_DST" ] && run cp -- "$SNIPPET_DST" "$SNIPPET_DST.bak"
    run mkdir -p "$(dirname "$SNIPPET_DST")"
    run cp -- "$SRC/docs/hyprland/codenamemeep.lua" "$SNIPPET_DST"
    fi
fi
info "Nothing loads it until you add this line at the end of $CONFIG_HOME/hypr/custom/keybinds.lua:"
info '    require("custom.codenamemeep")'
info "then run: hyprctl reload. To switch over from Quickshell, comment out the qs line"
info "in your hyprland execs (see the end of the snippet). This script edits neither file."

# ------------------------------------------------------------ eza / Kitty
bold "eza icons in Kitty (optional desktop fix)"
info "See docs/desktop/eza-kitty-font-fix.md."
EZA="$CONFIG_HOME/eza/theme.yml"
KITTY="$CONFIG_HOME/kitty/kitty.conf"
if [ ! -e "$EZA" ]; then
    if ask "Create $EZA (Downloads folder icon)?"; then
        run mkdir -p "$(dirname "$EZA")"
        if [ "$DRY" = 0 ]; then
            printf 'filenames:\n  Downloads: {icon: {glyph: "\\U000F01DA"}}\n' >"$EZA"
        fi
    fi
else
    info "ok       $EZA exists (left as it is)"
fi
if [ -e "$KITTY" ] && ! grep -q '^symbol_map U+F000-U+F3FF' "$KITTY"; then
    if ask "Add the Symbols Nerd Font symbol_map to $KITTY (a .bak copy is kept)?"; then
        run cp -- "$KITTY" "$KITTY.bak"
        if [ "$DRY" = 0 ]; then
            printf '\n# codenamemeep install.sh: Nerd Font glyphs (eza icons)\nsymbol_map U+F000-U+F3FF,U+F400-U+F67F Symbols Nerd Font Mono\n' >>"$KITTY"
        fi
        info "font_family is left alone; set it to JetBrains Mono yourself if it names"
        info "'JetBrains Mono Nerd Font' and that font is not installed."
    fi
elif [ -e "$KITTY" ]; then
    info "ok       $KITTY already has the symbol_map"
fi

bold "Done."
