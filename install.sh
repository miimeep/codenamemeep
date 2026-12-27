#!/usr/bin/env bash
# codenamemeep installer. On a fresh Arch or Gentoo system with only Hyprland
# it installs everything the shell needs and wires Hyprland to start it:
#   packages (build, runtime, matugen, sound theme), the rice's fonts,
#   an optional Python venv, optional Real-ESRGAN, a meson build into ~/.local,
#   first wallpaper colours, and ~/.config/hypr (backed up first).
# It doesn't need the ii rice; where ii's Hyprland config is in use it can
# switch that config over to codenamemeep instead.
#
#   ./install.sh                 interactive: asks before every step
#   ./install.sh --dry-run       only report; print what would run
#   ./install.sh --yes           yes to the local steps (build, copies, Hyprland
#                                config with backups); sudo and downloads still ask
#   ./install.sh --download      also yes to downloads (fonts, matugen binary,
#                                Python venv, Real-ESRGAN); sudo still asks
#   ./install.sh --all           yes to everything, sudo steps included (the
#                                Settings app's updater; sudo may ask for a password)
#   ./install.sh --skip=LIST     skip steps: packages,network,fonts,cursor,venv,
#                                esrgan,build,colors,theming,hypr,lock,eza (comma
#                                separated)
#   ./install.sh --prefix DIR    install somewhere else than ~/.local
set -euo pipefail

SRC=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
PREFIX="$HOME/.local"
DRY=0
YES=0
DOWNLOAD=0
ALL=0
SKIP=","
while [ $# -gt 0 ]; do
    case "$1" in
        --dry-run) DRY=1 ;;
        --yes|-y) YES=1 ;;
        --download) DOWNLOAD=1 ;;
        --all) ALL=1; YES=1; DOWNLOAD=1 ;;
        --skip=*) SKIP=",${1#--skip=}," ;;
        --prefix) PREFIX=${2:?--prefix needs a directory}; shift ;;
        --prefix=*) PREFIX=${1#--prefix=} ;;
        -h|--help) sed -n '2,21p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done
skipped() { [[ $SKIP == *",$1,"* ]]; }

DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}
CONFIG_HOME=${XDG_CONFIG_HOME:-$HOME/.config}
STATE_HOME=${XDG_STATE_HOME:-$HOME/.local/state}
SHARE="$PREFIX/share/codenamemeep"
BIN="$PREFIX/bin/codenamemeep"
HYPR="$CONFIG_HOME/hypr"
STAMP=$(date +%Y%m%d-%H%M%S)

bold() { printf '\033[1m%s\033[0m\n' "$*"; }
info() { printf '  %s\n' "$*"; }
warn() { printf '\033[33m  ! %s\033[0m\n' "$*"; }
prompt() {  # prompt "question" auto -> 0 for yes; auto=1 answers yes without asking
    if [ "$DRY" = 1 ]; then printf '%s [y/N] n (--dry-run)\n' "$1"; return 1; fi
    if [ "$2" = 1 ]; then printf '%s [y/N] y (auto)\n' "$1"; return 0; fi
    local reply
    read -r -p "$1 [y/N] " reply || return 1
    [[ $reply =~ ^[Yy]([Ee][Ss])?$ ]]
}
ask() { prompt "$1" "$YES"; }               # local steps
ask_net() { prompt "$1" "$DOWNLOAD"; }      # downloads
ask_sudo() { prompt "$1" "$ALL"; }          # anything run as root: asks unless --all
run() {  # prints, then runs unless --dry-run
    printf '  $ %s\n' "$*"
    [ "$DRY" = 1 ] || "$@"
}
have() { command -v "$1" >/dev/null 2>&1; }
backup() {  # backup FILE: copies it to FILE.bak-STAMP (once per run)
    [ -e "$1" ] || return 0
    run cp -a -- "$1" "$1.bak-$STAMP"
}
TMP=$(mktemp -d)
trap 'rm -rf -- "$TMP"' EXIT

# ------------------------------------------------------------ distro
# /etc/os-release, read the way the daemon's About page does: never sourced.
osr() {
    local line value
    [ -r /etc/os-release ] || return 0
    line=$(grep -m1 "^$1=" /etc/os-release || true)
    value=${line#*=}; value=${value#[\"\']}; value=${value%[\"\']}
    printf '%s' "$value"
}
FAMILY=other
case " $(osr ID) $(osr ID_LIKE) " in
    *" gentoo "*) FAMILY=gentoo ;;
    *" arch "*) FAMILY=arch ;;
esac
bold "codenamemeep installer"
info "system: $(osr PRETTY_NAME) ($FAMILY)"
info "source: $SRC"
info "prefix: $PREFIX"
[ "$DRY" = 1 ] && info "dry run: nothing will be changed"
if have Hyprland; then
    info "Hyprland: $(Hyprland --version 2>/dev/null | head -n1 | cut -d' ' -f1-2)"
else
    warn "Hyprland is not installed; codenamemeep runs on Hyprland (0.57+, Lua config)"
fi
SUDO=
if [ "$(id -u)" != 0 ]; then
    if have sudo; then SUDO=sudo; elif have doas; then SUDO=doas; fi
fi
# --all: the package managers must not ask either, and with no terminal sudo
# gets the password from SUDO_ASKPASS.
NOCONFIRM=()
EMERGE_ASK=(--ask)
AUR_SUDO=()
if [ "$ALL" = 1 ]; then
    NOCONFIRM=(--noconfirm)
    EMERGE_ASK=()
    if [ "$SUDO" = sudo ] && [ ! -t 0 ] && [ -n "${SUDO_ASKPASS:-}" ]; then
        SUDO="sudo -A"
        AUR_SUDO=(--sudoflags=-A)
    fi
fi

# ------------------------------------------------------------ packages
# name | check | gentoo atom | arch package
# check: cmd:NAME (program), pc:NAME (pkg-config), lib:NAME (libNAME.so),
#        file:PATH; "a/b" = either.
DEPS=(
    # build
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
    # theme and the bundled scripts
    "matugen (wallpaper colours)|cmd:matugen|x11-misc/matugen|matugen"
    "jq|cmd:jq|app-misc/jq|jq"
    "bc|cmd:bc|sys-devel/bc|bc"
    "python3|cmd:python3|dev-lang/python|python"
    "xdg-user-dirs|cmd:xdg-user-dir|x11-misc/xdg-user-dirs|xdg-user-dirs"
    "file picker (zenity or kdialog)|cmd:zenity/kdialog|gnome-extra/zenity|zenity"
    # The ii rice's app setup (dots-hyprland's illogical-impulse-{fonts-themes,kde,portal}
    # packages): kitty with fish, Qt/KDE apps through the KDE platform theme
    # with Darkly and Breeze icons, Dolphin, the KCMs the sidebar's Details
    # buttons open, and the portals hyprland-portals.conf names.
    "kitty|cmd:kitty|x11-terms/kitty|kitty"
    "fish (kitty.conf's shell)|cmd:fish|app-shells/fish|fish"
    "starship (the fish prompt, ii's config.fish)|cmd:starship|app-shells/starship|starship"
    "eza (ls in ii's config.fish)|cmd:eza|sys-apps/eza|eza"
    "uv (the Python venv, as ii makes it)|cmd:uv|dev-python/uv|uv"
    "KDE platform theme for Qt apps|file:/usr/lib/qt6/plugins/platformthemes/KDEPlasmaPlatformTheme6.so /usr/lib64/qt6/plugins/platformthemes/KDEPlasmaPlatformTheme6.so|kde-plasma/plasma-integration|plasma-integration"
    "Darkly Qt style|file:/usr/lib/qt6/plugins/styles/darkly6.so /usr/lib64/qt6/plugins/styles/darkly6.so|x11-themes/darkly|darkly-bin"
    "Breeze|file:/usr/lib/qt6/plugins/styles/breeze6.so /usr/lib64/qt6/plugins/styles/breeze6.so|kde-plasma/breeze|breeze"
    "Breeze Plus icons|file:/usr/share/icons/breeze-plus-dark $HOME/.local/share/icons/breeze-plus-dark|kde-plasma/breeze-plus|breeze-plus"
    "adw-gtk3 GTK theme|file:/usr/share/themes/adw-gtk3-dark $HOME/.local/share/themes/adw-gtk3-dark|x11-themes/adw-gtk3|adw-gtk-theme"
    "plasma-apply-colorscheme (kde-material-you-colors applies with it)|cmd:plasma-apply-colorscheme|kde-plasma/plasma-workspace|plasma-workspace"
    "Dolphin|cmd:dolphin|kde-apps/dolphin|dolphin"
    "System Settings and kcmshell6|cmd:kcmshell6|kde-plasma/kde-cli-tools|systemsettings kde-cli-tools"
    "network KCM (plasma-nm)|file:/usr/lib/qt6/plugins/plasma/kcms/systemsettings_qwidgets/kcm_networkmanagement.so /usr/lib64/qt6/plugins/plasma/kcms/systemsettings_qwidgets/kcm_networkmanagement.so /usr/lib/qt6/plugins/plasma/kcms/systemsettings/kcm_networkmanagement.so /usr/lib64/qt6/plugins/plasma/kcms/systemsettings/kcm_networkmanagement.so|kde-plasma/plasma-nm|plasma-nm"
    "Bluetooth KCM (bluedevil)|file:/usr/lib/qt6/plugins/plasma/kcms/systemsettings/kcm_bluetooth.so /usr/lib64/qt6/plugins/plasma/kcms/systemsettings/kcm_bluetooth.so|kde-plasma/bluedevil|bluedevil"
    "xdg-desktop-portal-gtk (dark mode for apps that follow the system)|file:/usr/lib/xdg-desktop-portal-gtk /usr/libexec/xdg-desktop-portal-gtk|sys-apps/xdg-desktop-portal-gtk|xdg-desktop-portal-gtk"
    "xdg-desktop-portal-kde (file chooser)|file:/usr/lib/xdg-desktop-portal-kde /usr/libexec/xdg-desktop-portal-kde|kde-plasma/xdg-desktop-portal-kde|xdg-desktop-portal-kde"
    "xdg-desktop-portal-hyprland|file:/usr/lib/xdg-desktop-portal-hyprland /usr/libexec/xdg-desktop-portal-hyprland|gui-libs/xdg-desktop-portal-hyprland|xdg-desktop-portal-hyprland"
    "freedesktop sounds|file:/usr/share/sounds/freedesktop/stereo/complete.oga|x11-themes/sound-theme-freedesktop|sound-theme-freedesktop"
    "JetBrains Mono NF|font:JetBrains Mono NF|media-fonts/nerdfonts|ttf-jetbrains-mono-nerd"
    "Twemoji (the emoji font, as ii; preferred over Noto Color Emoji)|font:Twemoji|media-fonts/twemoji|ttf-twemoji"
    # runtime tools
    "ffmpeg|cmd:ffmpeg|media-video/ffmpeg|ffmpeg"
    "lame|cmd:lame|media-sound/lame|lame"
    "curl|cmd:curl|net-misc/curl|curl"
    "fzf (the launcher's \"install \" search)|cmd:fzf|app-shells/fzf|fzf"
    "wl-clipboard|cmd:wl-copy|gui-apps/wl-clipboard|wl-clipboard"
    "cliphist|cmd:cliphist|app-misc/cliphist|cliphist"
    "rsvg-convert|cmd:rsvg-convert|gnome-base/librsvg|librsvg"
    "ddcutil|cmd:ddcutil|app-misc/ddcutil|ddcutil"
    "brightnessctl|cmd:brightnessctl|app-misc/brightnessctl|brightnessctl"
    "hyprsunset|cmd:hyprsunset|gui-apps/hyprsunset|hyprsunset"
    "hyprpicker|cmd:hyprpicker|gui-apps/hyprpicker|hyprpicker"
    "hypridle|cmd:hypridle|gui-apps/hypridle|hypridle"
    "pam (the lock screen)|file:/usr/include/security/pam_appl.h|sys-libs/pam|pam"
    "grim|cmd:grim|gui-apps/grim|grim"
    "slurp|cmd:slurp|gui-apps/slurp|slurp"
    "imagemagick|cmd:magick|media-gfx/imagemagick|imagemagick"
    "wpctl|cmd:wpctl|media-video/wireplumber|wireplumber"
    "pactl|cmd:pactl|media-libs/libpulse|libpulse"
    "playerctl|cmd:playerctl|media-sound/playerctl|playerctl"
    "nmcli|cmd:nmcli|net-misc/networkmanager|networkmanager"
    "powerprofilesctl|cmd:powerprofilesctl|sys-power/power-profiles-daemon|power-profiles-daemon"
    "xdg-open|cmd:xdg-open|x11-misc/xdg-utils|xdg-utils"
    "notify-send|cmd:notify-send|x11-libs/libnotify|libnotify"
    "qalc|cmd:qalc|sci-libs/libqalculate|libqalculate"
    "unzip|cmd:unzip|app-arch/unzip|unzip"
    "gnome-keyring|cmd:gnome-keyring-daemon|gnome-base/gnome-keyring|gnome-keyring"
    "cava|cmd:cava|media-sound/cava|cava"
    "wf-recorder|cmd:wf-recorder|gui-apps/wf-recorder|wf-recorder"
    "tesseract (OCR)|cmd:tesseract|app-text/tesseract|tesseract tesseract-data-eng"
    "songrec (music recognition)|cmd:songrec|media-sound/songrec|songrec"
)

found() {
    local kind=${1%%:*} names=${1#*:} n d
    # Alternatives: "a/b", or space separated for file paths.
    if [ "$kind" = file ]; then read -r -a list <<<"$names"; else IFS=/ read -r -a list <<<"$names"; fi
    for n in "${list[@]}"; do
        case $kind in
            cmd) have "$n" && return 0 ;;
            pc) have pkg-config && pkg-config --exists "$n" && return 0 ;;
            file) [ -e "$n" ] && return 0 ;;
            font) have fc-list && fc-list "$n" family | grep -q . && return 0 ;;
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
check_deps() {
    local entry name check gentoo arch
    for entry in "${DEPS[@]}"; do
        IFS='|' read -r name check gentoo arch <<<"$entry"
        if found "$check"; then
            info "ok       $name"
        else
            info "missing  $name"
            MISSING_NAMES+=("$name")
            case $FAMILY in
                gentoo) MISSING_PKGS+=("$gentoo") ;;
                arch) MISSING_PKGS+=($arch) ;;
            esac
        fi
    done
}

install_packages() {
    [ ${#MISSING_NAMES[@]} -eq 0 ] && return 0
    local pkgs repo=() aur=() p helper=
    mapfile -t pkgs < <(printf '%s\n' "${MISSING_PKGS[@]}" | sort -u)
    case $FAMILY in
        gentoo)
            info "to install: emerge --ask --noreplace ${pkgs[*]}"
            info "(hyprland-protocols, hyprsunset, hyprpicker and hypridle come from"
            info " ::guru or a Hyprland overlay; matugen, cliphist, songrec, brightnessctl"
            info " and nerdfonts from ::guru: eselect repository enable guru)"
            if [ -n "$SUDO" ] && ask_sudo "Run it with $SUDO now?"; then
                run $SUDO emerge "${EMERGE_ASK[@]}" --noreplace "${pkgs[@]}" || warn "emerge did not finish; continuing"
            fi ;;
        arch)
            for p in "${pkgs[@]}"; do
                if pacman -Si "$p" >/dev/null 2>&1; then repo+=("$p"); else aur+=("$p"); fi
            done
            if [ ${#repo[@]} -gt 0 ]; then
                info "from the Arch repos: pacman -S --needed ${repo[*]}"
                if [ -n "$SUDO" ] && ask_sudo "Run it with $SUDO now?"; then
                    run $SUDO pacman -S --needed "${NOCONFIRM[@]}" "${repo[@]}" || warn "pacman did not finish; continuing"
                fi
            fi
            if [ ${#aur[@]} -gt 0 ]; then
                have paru && helper=paru
                have yay && helper=yay
                info "from the AUR: ${aur[*]}"
                if [ -n "$helper" ] && ask_sudo "Install them with $helper now?"; then
                    run "$helper" -S --needed "${NOCONFIRM[@]}" "${AUR_SUDO[@]}" "${aur[@]}" || warn "$helper did not finish; continuing"
                elif [ -z "$helper" ]; then
                    info "(no AUR helper found; matugen is downloaded below if still missing)"
                fi
            fi ;;
        *)
            warn "unknown distribution: install these with your package manager:"
            printf '    %s\n' "${MISSING_NAMES[@]}" ;;
    esac
}

bold "Packages"
if skipped packages; then
    info "skipped (--skip=packages)"
else
    check_deps
    install_packages
fi

# matugen from its release when no package provided it.
if ! have matugen && ! [ -x "$PREFIX/bin/matugen" ] && ! skipped packages; then
    bold "matugen (wallpaper colours)"
    if [ "$(uname -m)" = x86_64 ] && have curl && ask_net "Download the matugen release binary into $PREFIX/bin?"; then
        url="https://github.com/InioX/matugen/releases/download/v4.2.0/matugen-4.2.0-x86_64.tar.gz"
        run curl -fL --proto '=https' -o "$TMP/matugen.tar.gz" "$url" || warn "could not download matugen"
        if [ "$DRY" = 0 ] && [ -f "$TMP/matugen.tar.gz" ]; then
            if [ "$(sha256sum "$TMP/matugen.tar.gz" | cut -d' ' -f1)" = "a2e3b50e49ed6439999ba3c252ed04fabd98ee4e9d12e5e5dff2e66370569751" ]; then
                tar -xzf "$TMP/matugen.tar.gz" -C "$TMP"
                m=$(find "$TMP" -type f -name matugen -perm -u+x | head -n1)
                if [ -n "$m" ]; then run install -Dm755 "$m" "$PREFIX/bin/matugen"; else warn "no matugen binary in the archive"; fi
            else
                warn "matugen download does not match its checksum; not installed"
            fi
        fi
    fi
fi

# ------------------------------------------------------------ fonts
# The rice's fonts that distributions don't package: from their upstream
# repos (Google Fonts, google/material-design-icons, end-4's Google Sans Flex
# build with the GRAD axis), into ~/.local/share/fonts/codenamemeep.
FONT_DIR="$DATA_HOME/fonts/codenamemeep"
FONTS=(
    "Google Sans Flex|https://raw.githubusercontent.com/end-4/google-sans-flex/main/GoogleSansFlex-VariableFont_GRAD%2CROND%2Copsz%2Cslnt%2Cwdth%2Cwght.ttf|GoogleSansFlex-VariableFont.ttf"
    "Material Symbols Rounded|https://raw.githubusercontent.com/google/material-design-icons/master/variablefont/MaterialSymbolsRounded%5BFILL%2CGRAD%2Copsz%2Cwght%5D.ttf|MaterialSymbolsRounded.ttf"
    "Readex Pro|https://raw.githubusercontent.com/google/fonts/main/ofl/readexpro/ReadexPro%5BHEXP%2Cwght%5D.ttf|ReadexPro.ttf"
    "Space Grotesk|https://raw.githubusercontent.com/google/fonts/main/ofl/spacegrotesk/SpaceGrotesk%5Bwght%5D.ttf|SpaceGrotesk.ttf"
)
# ------------------------------------------------------------ NetworkManager
# The sidebar's Wi-Fi/Ethernet toggles and lists talk to NetworkManager (nmcli);
# a fresh install often has it installed but not running.
bold "NetworkManager"
if skipped network; then
    info "skipped (--skip=network)"
elif ! have NetworkManager && ! [ -x /usr/bin/NetworkManager ] && ! [ -x /usr/sbin/NetworkManager ]; then
    info "NetworkManager is not installed (see Packages above: nmcli)"
elif [ -d /run/systemd/system ] && have systemctl; then
    nm_enabled=$(systemctl is-enabled NetworkManager.service 2>/dev/null || true)
    nm_active=$(systemctl is-active NetworkManager.service 2>/dev/null || true)
    if [ "$nm_enabled" = enabled ] && [ "$nm_active" = active ]; then
        info "ok       NetworkManager.service enabled and running"
    else
        info "NetworkManager.service: ${nm_enabled:-unknown}, ${nm_active:-unknown}"
        for other in systemd-networkd iwd dhcpcd wpa_supplicant; do
            [ "$(systemctl is-active "$other.service" 2>/dev/null || true)" = active ] &&
                warn "$other.service is running too; it may fight NetworkManager over the same interfaces"
        done
        if ask_sudo "Enable and start NetworkManager now (sudo systemctl enable --now NetworkManager)?"; then
            run $SUDO systemctl enable --now NetworkManager.service || warn "systemctl failed"
        fi
    fi
elif have rc-service && have rc-update; then
    nm_boot=0; nm_up=0
    rc-update show default 2>/dev/null | grep -qw NetworkManager && nm_boot=1
    rc-service NetworkManager status >/dev/null 2>&1 && nm_up=1
    if [ $nm_boot = 1 ] && [ $nm_up = 1 ]; then
        info "ok       NetworkManager in the default runlevel and started"
    else
        for other in dhcpcd iwd wpa_supplicant netifrc; do
            rc-service "$other" status >/dev/null 2>&1 &&
                warn "the $other service is running too; it may fight NetworkManager over the same interfaces"
        done
        if ask_sudo "Add NetworkManager to the default runlevel and start it (sudo rc-update add NetworkManager default; sudo rc-service NetworkManager start)?"; then
            [ $nm_boot = 1 ] || run $SUDO rc-update add NetworkManager default || warn "rc-update failed"
            [ $nm_up = 1 ] || run $SUDO rc-service NetworkManager start || warn "rc-service failed"
        fi
    fi
else
    info "unknown init system: start NetworkManager at boot yourself"
fi

NERD_URL="https://github.com/ryanoasis/nerd-fonts/releases/latest/download/JetBrainsMono.tar.xz"
bold "Fonts"
if skipped fonts; then
    info "skipped (--skip=fonts)"
else
    want=()
    for entry in "${FONTS[@]}"; do
        IFS='|' read -r family url file <<<"$entry"
        if found "font:$family"; then info "ok       $family"; else info "missing  $family"; want+=("$entry"); fi
    done
    nerd=0
    if found "font:JetBrains Mono NF"; then info "ok       JetBrains Mono NF"; else info "missing  JetBrains Mono NF"; nerd=1; fi
    if { [ ${#want[@]} -gt 0 ] || [ $nerd = 1 ]; } && have curl && ask_net "Download the missing fonts into $FONT_DIR?"; then
        [ "$DRY" = 1 ] || mkdir -p "$FONT_DIR"
        for entry in "${want[@]}"; do
            IFS='|' read -r family url file <<<"$entry"
            run curl -fL --proto '=https' -o "$FONT_DIR/$file" "$url" || warn "could not download $family"
        done
        if [ $nerd = 1 ]; then
            if run curl -fL --proto '=https' -o "$TMP/jbm.tar.xz" "$NERD_URL" && [ "$DRY" = 0 ]; then
                tar -xJf "$TMP/jbm.tar.xz" -C "$FONT_DIR" --wildcards 'JetBrainsMonoNerdFont-*.ttf' || warn "could not unpack JetBrains Mono NF"
            fi
        fi
        have fc-cache && run fc-cache -f "$FONT_DIR"
    fi
fi

# ------------------------------------------------------------ cursor
# The ii rice's cursor: Bibata-Modern-Classic 2.0.6 at size 24 (its
# illogical-impulse-bibata-modern-classic-bin package, upstream's release
# tarball; `hyprctl setcursor Bibata-Modern-Classic 24` in execs.lua). The
# same release is pinned here and unpacked into ~/.local/share/icons when no
# copy is installed. env.lua sets XCURSOR_*/HYPRCURSOR_* for apps that draw
# their own cursor (XWayland, GTK3); gsettings covers GTK apps.
CURSOR=Bibata-Modern-Classic
CURSOR_SIZE=24
CURSOR_URL="https://github.com/ful1e5/Bibata_Cursor/releases/download/v2.0.6/Bibata-Modern-Classic.tar.xz"
CURSOR_SHA256=4cfe5256374d7a465e05d6590dbc10745dc9d362bf955eaa2ac79b4070b0f3aa
cursor_dir() {
    local d
    for d in "$DATA_HOME/icons" "$HOME/.icons" /usr/local/share/icons /usr/share/icons; do
        [ -f "$d/$CURSOR/index.theme" ] && [ -d "$d/$CURSOR/cursors" ] && { printf '%s\n' "$d/$CURSOR"; return 0; }
    done
    return 1
}
bold "Cursor ($CURSOR $CURSOR_SIZE, as ii)"
if skipped cursor; then
    info "skipped (--skip=cursor)"
else
    if dir=$(cursor_dir); then
        info "ok       $dir"
    elif have curl && have tar && ask_net "Download $CURSOR 2.0.6 (the ii rice's cursor, GPL-3.0, ~2 MB) into $DATA_HOME/icons?"; then
        if run curl -fL --proto '=https' -o "$TMP/bibata.tar.xz" "$CURSOR_URL" && [ "$DRY" = 0 ]; then
            if [ "$(sha256sum "$TMP/bibata.tar.xz" | cut -d' ' -f1)" = "$CURSOR_SHA256" ]; then
                mkdir -p "$DATA_HOME/icons"
                tar -xJf "$TMP/bibata.tar.xz" -C "$DATA_HOME/icons" "$CURSOR/" && info "installed $DATA_HOME/icons/$CURSOR"
            else
                warn "checksum mismatch; nothing installed (expected $CURSOR_SHA256)"
            fi
        fi
    else
        info "missing  $CURSOR: install bibata-cursor-theme-bin (AUR) or rerun with --download"
    fi
    if have gsettings && cursor_dir >/dev/null; then
        if [ "$(gsettings get org.gnome.desktop.interface cursor-theme 2>/dev/null)" != "'$CURSOR'" ] ||
           [ "$(gsettings get org.gnome.desktop.interface cursor-size 2>/dev/null)" != "$CURSOR_SIZE" ]; then
            if ask "Use $CURSOR $CURSOR_SIZE for GTK apps too (gsettings cursor-theme/cursor-size)?"; then
                run gsettings set org.gnome.desktop.interface cursor-theme "$CURSOR"
                run gsettings set org.gnome.desktop.interface cursor-size "$CURSOR_SIZE"
            fi
        else
            info "ok       GTK cursor-theme $CURSOR $CURSOR_SIZE"
        fi
    fi
    if [ -n "${HYPRLAND_INSTANCE_SIGNATURE:-}" ] && have hyprctl && cursor_dir >/dev/null; then
        info "(applies to Hyprland at the next login, or now with: hyprctl setcursor $CURSOR $CURSOR_SIZE)"
    fi
fi

# ------------------------------------------------------------ Python venv
# The ii rice's venv, made the way its installer makes it: `uv venv -p 3.12`
# and its pinned requirements (data/dots/requirements.txt, without the AI-only
# google-auth). It gives terminal colours (applycolor.sh), Qt/KDE colours
# (kde-material-you-colors), "auto" scheme detection and the region
# selector's window detection. Without uv: python3 -m venv and pip.
VENV="$STATE_HOME/codenamemeep/venv"
REQS="$SRC/data/dots/requirements.txt"
venv_install() {
    if have uv; then
        run env UV_NO_MODIFY_PATH=1 VIRTUAL_ENV="$VENV" uv pip install --python "$VENV/bin/python" -r "$REQS"
    else
        run "$VENV/bin/pip" install --quiet -r "$REQS"
    fi
}
bold "Python venv (terminal and Qt/KDE colours)"
if skipped venv; then
    info "skipped (--skip=venv)"
elif [ -x "$VENV/bin/kde-material-you-colors" ]; then
    info "ok       $VENV"
elif [ -x "$VENV/bin/python" ]; then
    if ask_net "$VENV lacks kde-material-you-colors: install the ii rice's packages into it?"; then
        venv_install || warn "the packages did not install (see above); Qt/KDE colours stay off"
    fi
elif { have uv || have python3; } && ask_net "Create $VENV with the ii rice's Python packages (downloads ~150 MB)?"; then
    if have uv; then
        # ii pins Python 3.12 (https://github.com/python-pillow/Pillow/issues/8089); uv fetches it if needed.
        run env UV_NO_MODIFY_PATH=1 uv venv --prompt .venv "$VENV" -p 3.12
    else
        run python3 -m venv "$VENV"
    fi
    venv_install || warn "the packages did not install (see above); terminal and Qt/KDE colours stay off"
else
    info "skipped: terminal colours, Qt/KDE colours and window detection stay off"
fi

# ------------------------------------------------------------ Real-ESRGAN
# The image converter's upscaler. The daemon finds it in $ESRGAN_DIR, the ii
# rice's scripts/realesrgan, or a packaged realesrgan-ncnn-vulkan on PATH
# (AUR: realesrgan-ncnn-vulkan-bin), and needs all three models the sidebar
# offers: realesr-animevideov3, realesrgan-x4plus, realesrgan-x4plus-anime.
ESRGAN_DIR="$DATA_HOME/codenamemeep/realesrgan"
RICE_ESRGAN="$CONFIG_HOME/quickshell/ii/scripts/realesrgan"
# The last release with the Linux ncnn build and every model in one zip (the
# ncnn repo's own releases ship the binary without models).
ESRGAN_URL="https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesrgan-ncnn-vulkan-20220424-ubuntu.zip"
esrgan_complete() {  # esrgan_complete DIR: binary + models (.param/.bin pairs)
    [ -x "$1/realesrgan-ncnn-vulkan" ] && compgen -G "$1/models/realesr-animevideov3*.param" >/dev/null &&
        compgen -G "$1/models/realesrgan-x4plus-anime.param" >/dev/null
}
bold "Real-ESRGAN (image upscaling, optional)"
if skipped esrgan; then
    info "skipped (--skip=esrgan)"
elif esrgan_complete "$ESRGAN_DIR"; then
    info "ok       $ESRGAN_DIR"
elif have realesrgan-ncnn-vulkan; then
    info "ok       $(command -v realesrgan-ncnn-vulkan) (packaged)"
elif esrgan_complete "$RICE_ESRGAN" && ask "Copy the ii rice's Real-ESRGAN into $ESRGAN_DIR?"; then
    run mkdir -p "$ESRGAN_DIR"
    run cp -a -- "$RICE_ESRGAN/realesrgan-ncnn-vulkan" "$RICE_ESRGAN/models" "$ESRGAN_DIR/"
elif have curl && have unzip && ask_net "Download Real-ESRGAN (ncnn build with its models, ~45 MB) into $ESRGAN_DIR?"; then
    rm -rf "$TMP/x"
    if run curl -fL --proto '=https' -o "$TMP/esrgan.zip" "$ESRGAN_URL" && [ "$DRY" = 0 ]; then
        mkdir -p "$TMP/x"
        [ "$(sha256sum "$TMP/esrgan.zip" | cut -d' ' -f1)" = "e5aa6eb131234b87c0c51f82b89390f5e3e642b7b70f2b9bbe95b6a285a40c96" ] &&
        unzip -q "$TMP/esrgan.zip" -d "$TMP/x"
        bin=$(find "$TMP/x" -type f -name realesrgan-ncnn-vulkan | head -n1)
        models=$(find "$TMP/x" -type d -name models | head -n1)
        if [ -n "$bin" ] && [ -n "$models" ]; then
            mkdir -p "$ESRGAN_DIR/models"
            install -m755 "$bin" "$ESRGAN_DIR/realesrgan-ncnn-vulkan"
            cp -- "$models"/* "$ESRGAN_DIR/models/"
            if esrgan_complete "$ESRGAN_DIR"; then info "installed into $ESRGAN_DIR"; else warn "the zip lacks some models"; fi
        else
            warn "the zip failed its checksum or has no realesrgan-ncnn-vulkan and models/; nothing installed"
        fi
    fi
elif ! have unzip; then
    warn "unzip is missing; install it and rerun, or install realesrgan-ncnn-vulkan from your distribution"
else
    info "skipped (set CODENAMEMEEP_REALESRGAN_DIR to use a copy elsewhere)"
fi
# The ncnn build runs on Vulkan; without a loader it exits at once.
if ! skipped esrgan && ! found lib:vulkan; then
    warn "no Vulkan loader (libvulkan.so.1): install vulkan-icd-loader (Arch) / media-libs/vulkan-loader (Gentoo) and your GPU's Vulkan driver"
fi

# ------------------------------------------------------------ build
bold "Build and install"
BUILD="$SRC/build-install"
if skipped build; then
    info "skipped (--skip=build)"
elif ask "Build codenamemeep (release) and install it into $PREFIX?"; then
    if [ -d "$BUILD" ]; then
        run meson setup --reconfigure "$BUILD" "$SRC" --prefix "$PREFIX" --buildtype release
    else
        run meson setup "$BUILD" "$SRC" --prefix "$PREFIX" --buildtype release
    fi
    run ninja -C "$BUILD"
    # The tests measure text with the rice's fonts: failures there usually
    # mean a missing font, not a broken build.
    if ! run meson test -C "$BUILD" --print-errorlogs >"$BUILD/install-tests.log" 2>&1; then
        warn "some tests failed (see $BUILD/install-tests.log); usually missing fonts. Installing anyway."
    fi
    run meson install -C "$BUILD"
    # What Settings -> About's update check compares the checkout with.
    if [ "$DRY" = 0 ] && have git && [ -e "$SRC/.git" ]; then
        mkdir -p "$STATE_HOME/codenamemeep"
        git -C "$SRC" rev-parse HEAD >"$STATE_HOME/codenamemeep/installed-commit"
    fi
fi
[ -x "$BIN" ] || [ "$DRY" = 1 ] || warn "$BIN is not there yet; Hyprland will not find codenamemeep"

# ------------------------------------------------------------ notifications
# Plasma (and mako, dunst, swaync) install a D-Bus activation file for
# org.freedesktop.Notifications: the first notification sent before
# codenamemeep is up starts that server, and its unthemed popups stay for the
# session. A user activation file takes precedence and points at codenamemeep
# under Hyprland (other desktops still get their own server).
bold "Notification daemon"
NOTIFY_SERVICE="$DATA_HOME/dbus-1/services/org.freedesktop.Notifications.service"
NOTIFY_EXEC="$SHARE/scripts/notifications/activate.sh"
if [ -f "$NOTIFY_SERVICE" ] && grep -qF "Exec=$NOTIFY_EXEC" "$NOTIFY_SERVICE"; then
    info "ok       $NOTIFY_SERVICE"
elif ask "Route org.freedesktop.Notifications activation to codenamemeep ($NOTIFY_SERVICE)?"; then
    [ -f "$NOTIFY_SERVICE" ] && backup "$NOTIFY_SERVICE"
    run mkdir -p "$(dirname "$NOTIFY_SERVICE")"
    if [ "$DRY" = 0 ]; then
        printf '[D-BUS Service]\nName=org.freedesktop.Notifications\nExec=%s\n' "$NOTIFY_EXEC" >"$NOTIFY_SERVICE"
    fi
fi
if have busctl; then
    owner=$(busctl --user --no-pager status org.freedesktop.Notifications 2>/dev/null | sed -n 's/^Comm=//p' | head -n1) || true
    if [ -n "$owner" ] && [ "$owner" != codenamemeep ]; then
        warn "$owner holds org.freedesktop.Notifications now: codenamemeep's popups start once it exits (or after logging in again)"
    fi
fi

# ------------------------------------------------------------ first colours
# The wallpaper colours from the bundled default wallpaper, so the shell and
# Hyprland's borders match from the first login (switchwall.sh redoes this on
# every wallpaper change).
bold "Wallpaper colours"
COLORS="$STATE_HOME/quickshell/user/generated/colors.json"
MATUGEN=$(command -v matugen || echo "$PREFIX/bin/matugen")
if skipped colors; then
    info "skipped (--skip=colors)"
elif [ -e "$COLORS" ]; then
    info "ok       $COLORS (kept)"
elif [ -x "$MATUGEN" ] && [ -d "$SHARE/matugen" ]; then
    run mkdir -p "$STATE_HOME/quickshell/user/generated"
    if [ "$DRY" = 0 ]; then
        sed "s|@DATADIR@|$SHARE|g" "$SHARE/matugen/config.toml.in" >"$STATE_HOME/quickshell/user/generated/matugen.toml"
    fi
    run "$MATUGEN" -c "$STATE_HOME/quickshell/user/generated/matugen.toml" image "$SHARE/wallpapers/default.jpg" \
        --mode dark --type scheme-tonal-spot --source-color-index 0 >/dev/null || warn "matugen failed; the bundled colours are used"
elif [ ! -x "$MATUGEN" ]; then
    info "no matugen: the bundled default colours are used until it is installed"
else
    info "$SHARE is not installed yet (build step); the bundled colours are used"
fi

# ------------------------------------------------------------ ii app configs
# The rice's own kitty, KDE/Qt/Dolphin, Kvantum, kde-material-you-colors and
# portal configs, verbatim from dots-hyprland (GPL-3.0; data/dots/README.md).
# Its installer overwrites them; here every file that differs is backed up as
# FILE.bak-<date> first, and files the rice doesn't ship are left alone.
bold "ii app configs (kitty, fish, KDE/Qt/Dolphin, Kvantum, portals)"
DOTS="$SHARE/dots/config"
[ -d "$DOTS" ] || DOTS="$SRC/data/dots/config"  # before the build step has installed it
GEN="$STATE_HOME/quickshell/user/generated"
if skipped theming; then
    info "skipped (--skip=theming)"
else
    # The eza step below appends a symbol_map block to kitty.conf; that alone
    # doesn't make it differ.
    without_eza() { awk '/^# codenamemeep install.sh: Nerd Font glyphs/ { skip = 2 } skip > 0 { skip--; next } { print }' "$1" | sed -e :a -e '/^\n*$/{$d;N;ba' -e '}'; }
    # Apps rewrite these at runtime (kde-material-you-colors recolours
    # kdeglobals, Dolphin saves its state, fish its universal variables): once
    # installed, a rerun leaves them alone instead of offering the static copy.
    RUNTIME_DOTS=" kdeglobals dolphinrc fish/fish_variables "
    DOTS_DONE="$STATE_HOME/codenamemeep/dots-installed"
    changed=()
    while IFS= read -r -d '' file; do
        rel=${file#"$DOTS"/}
        if [[ $RUNTIME_DOTS == *" $rel "* ]] && [ -e "$CONFIG_HOME/$rel" ] && grep -qxF "$rel" "$DOTS_DONE" 2>/dev/null; then
            continue
        elif [ "$rel" = kitty/kitty.conf ] && [ -f "$CONFIG_HOME/$rel" ]; then
            cmp -s <(without_eza "$file") <(without_eza "$CONFIG_HOME/$rel") || changed+=("$rel")
        else
            cmp -s "$file" "$CONFIG_HOME/$rel" || changed+=("$rel")
        fi
    done < <(find "$DOTS" -type f -print0 | sort -z)
    if [ ${#changed[@]} -eq 0 ]; then
        info "ok       all match dots-hyprland"
    else
        for rel in "${changed[@]}"; do
            if [ -e "$CONFIG_HOME/$rel" ]; then info "differs  ~/.config/$rel"; else info "missing  ~/.config/$rel"; fi
        done
        if ask "Install these files from the ii rice (differing ones are backed up as .bak-$STAMP)?"; then
            for rel in "${changed[@]}"; do
                backup "$CONFIG_HOME/$rel"
                run install -D -m "$(stat -c %a "$DOTS/$rel")" "$DOTS/$rel" "$CONFIG_HOME/$rel"
                if [[ $RUNTIME_DOTS == *" $rel "* ]] && [ "$DRY" = 0 ] && ! grep -qxF "$rel" "$DOTS_DONE" 2>/dev/null; then
                    mkdir -p "$(dirname "$DOTS_DONE")"
                    printf '%s\n' "$rel" >>"$DOTS_DONE"
                fi
            done
        fi
    fi
    # matugen writes the rice's GTK colours here on every wallpaper change.
    for css in "$CONFIG_HOME/gtk-3.0/gtk.css" "$CONFIG_HOME/gtk-4.0/gtk.css"; do
        if [ -f "$css" ] && ! grep -q "generated with Matugen" "$css" && [ ! -e "$css.bak-$STAMP" ]; then
            info "$css is not matugen's: backed up, switchwall.sh will replace it"
            backup "$css"
        fi
    done
    # The rice's 2.setups.sh: dark by default (the KDE wrapper, the GTK theme
    # and apps that follow the system through the gtk portal all read
    # color-scheme, and a fresh system's 'default' counts as light), its GTK
    # font, Darkly. A colour scheme the user already chose is kept.
    if have gsettings; then
        scheme=$(gsettings get org.gnome.desktop.interface color-scheme 2>/dev/null || true)
        if [ "$scheme" = "'prefer-light'" ]; then
            info "ok       color-scheme prefer-light (kept)"
        elif [ "$scheme" != "'prefer-dark'" ] && ask "Set the system colour scheme to dark as the rice does (now: ${scheme:-unset})?"; then
            run gsettings set org.gnome.desktop.interface color-scheme prefer-dark
            scheme="'prefer-dark'"
        fi
        if [ "$scheme" = "'prefer-dark'" ] && compgen -G "/usr/share/themes/adw-gtk3*" >/dev/null &&
           [ "$(gsettings get org.gnome.desktop.interface gtk-theme 2>/dev/null)" != "'adw-gtk3-dark'" ] &&
           ask "Use adw-gtk3-dark for GTK apps (as switchwall.sh does in dark mode)?"; then
            run gsettings set org.gnome.desktop.interface gtk-theme adw-gtk3-dark
        fi
        if [ "$(gsettings get org.gnome.desktop.interface font-name 2>/dev/null)" != "'Google Sans Flex Medium 11 @opsz=11,wght=500'" ] &&
           ask "Use the rice's GTK font (Google Sans Flex Medium 11)?"; then
            run gsettings set org.gnome.desktop.interface font-name 'Google Sans Flex Medium 11 @opsz=11,wght=500'
        fi
    fi
    # First colours for kitty and Qt/KDE, the way switchwall.sh makes them:
    # matugen, the venv's terminal palette + applycolor.sh, kde-material-you-colors.
    wall=$(cat "$GEN/wallpaper/path.txt" 2>/dev/null || true)
    [ -f "$wall" ] || wall="$SHARE/wallpapers/default.jpg"
    if [ -x "$VENV/bin/kde-material-you-colors" ] && [ -x "$MATUGEN" ] && [ -d "$SHARE/scripts/colors" ] && [ -f "$wall" ] &&
       { [ ! -f "$GEN/terminal/kitty-theme.conf" ] || ! grep -q '^ColorScheme=MaterialYou' "$CONFIG_HOME/kdeglobals" 2>/dev/null; } &&
       ask "Colour kitty and Qt/KDE apps from the current wallpaper now?"; then
        mode=dark
        [ "$(gsettings get org.gnome.desktop.interface color-scheme 2>/dev/null)" = "'prefer-light'" ] && mode=light
        run mkdir -p "$GEN"
        if [ "$DRY" = 0 ]; then
            if [ ! -f "$CONFIG_HOME/matugen/config.toml" ]; then
                sed "s|@DATADIR@|$SHARE|g" "$SHARE/matugen/config.toml.in" >"$GEN/matugen.toml"
                "$MATUGEN" -c "$GEN/matugen.toml" image "$wall" --mode "$mode" --type scheme-tonal-spot \
                    --source-color-index 0 >/dev/null || warn "matugen failed"
            fi
            "$VENV/bin/python" "$SHARE/scripts/colors/generate_colors_material.py" --path "$wall" --mode dark \
                --scheme scheme-tonal-spot --termscheme "$SHARE/scripts/colors/terminal/scheme-base.json" \
                --blend_bg_fg --cache "$GEN/color.txt" >"$GEN/material_colors.scss" &&
                "$SHARE/scripts/colors/applycolor.sh" || warn "terminal colours failed"
            ILLOGICAL_IMPULSE_VIRTUAL_ENV="$VENV" "$SHARE/matugen/templates/kde/kde-material-you-colors-wrapper.sh" \
                --scheme-variant scheme-tonal-spot || warn "kde-material-you-colors failed"
        fi
    elif [ ! -x "$VENV/bin/kde-material-you-colors" ]; then
        info "kitty and Qt/KDE colours need the Python venv (step above); until then they use the rice's static kdeglobals"
    fi
fi

# ------------------------------------------------------------ Hyprland
# Modes:
#   fresh  no ~/.config/hypr/hyprland.lua: write one that loads codenamemeep
#          (an existing hyprland.conf is kept as .bak; Hyprland would read
#          hyprland.lua first anyway)
#   ii     the ii rice's config: add the codenamemeep overlay snippet and stop
#          its qs autostart
#   other  some other hyprland.lua: replace it (backup) or add a require line
bold "Hyprland config"
OWN="$HYPR/codenamemeep"
install_own_config() {
    # ~/.config/hypr/codenamemeep: the bundled files. colors.lua (matugen's
    # output), user.lua and shellOverrides.lua are the user's once they exist.
    run mkdir -p "$OWN"
    local f name
    for f in "$SHARE"/hypr/*.lua; do
        name=$(basename "$f")
        case $name in
            colors.lua|shellOverrides.lua) [ -e "$OWN/$name" ] && continue ;;
        esac
        if [ -e "$OWN/$name" ] && ! cmp -s "$f" "$OWN/$name"; then backup "$OWN/$name"; fi
        run cp -- "$f" "$OWN/$name"
    done
    if [ ! -e "$OWN/user.lua" ] && [ "$DRY" = 0 ]; then
        printf -- '-- Your own Hyprland settings: loaded after codenamemeep'"'"'s, never overwritten.\n-- Examples: hl.config({ input = { kb_layout = "us,de" } }), extra hl.bind(...) lines.\n' >"$OWN/user.lua"
    fi
    if [ "$DRY" = 0 ]; then
        cat >"$OWN/variables.lua" <<EOF
-- Written by install.sh: where codenamemeep is installed.
CNM = "$BIN"
CNM_DATA = "$SHARE"
EOF
    fi
    info "installed $OWN (user.lua is yours to edit)"
}

MAIN="$HYPR/hyprland.lua"
if skipped hypr; then
    info "skipped (--skip=hypr)"
elif [ ! -e "$MAIN" ]; then
    info "no $MAIN: a new one will load codenamemeep's config"
    [ -e "$HYPR/hyprland.conf" ] && info "($HYPR/hyprland.conf is kept as hyprland.conf.bak-$STAMP)"
    if ask "Write $MAIN and $OWN/?"; then
        install_own_config
        [ -e "$HYPR/hyprland.conf" ] && run mv -- "$HYPR/hyprland.conf" "$HYPR/hyprland.conf.bak-$STAMP"
        if [ "$DRY" = 0 ]; then
            cat >"$MAIN" <<'EOF'
-- Hyprland config written by codenamemeep's install.sh.
-- Everything lives in ~/.config/hypr/codenamemeep/; put your changes in
-- ~/.config/hypr/codenamemeep/user.lua.
require("codenamemeep")
EOF
        fi
        info "wrote $MAIN"
    fi
elif grep -q '^require("codenamemeep")' "$MAIN"; then
    info "$MAIN already loads codenamemeep"
    if ask "Update $OWN/ from this version (changed files are backed up; user.lua and colors.lua are kept)?"; then
        install_own_config
    fi
elif grep -q 'require("hyprland.lib")' "$MAIN" &&
    ask "The ii rice's Hyprland config is in use. Switch to codenamemeep's standalone config, as on a fresh install (hyprland.lua is kept as hyprland.lua.bak-$STAMP; ii's hyprland/ and custom/ folders stay, unused)?"; then
    install_own_config
    backup "$MAIN"
    if [ "$DRY" = 0 ]; then
        printf -- '-- Hyprland config written by codenamemeep'"'"'s install.sh; the ii rice'"'"'s one is
-- hyprland.lua.bak-%s. Your changes go in ~/.config/hypr/codenamemeep/user.lua.
require("codenamemeep")
' "$STAMP" >"$MAIN"
    fi
    info "wrote $MAIN (qs no longer starts: ii's execs.lua isn't loaded)"
    # What the rice loads from the user's side: custom/*.lua (keyboard layout,
    # autostart, own binds; plain hl.* calls) and hyprland-gui.lua (settings
    # saved by its GUI). user.lua loads them in the rice's order, each guarded
    # so one error can't break the config; custom/variables.lua (app choices)
    # goes to apps.lua, which init.lua loads before the keybinds use them.
    guarded() { printf 'do local ok, err = pcall(require, "%s"); if not ok then print("%s.lua: " .. tostring(err)) end end\n' "$1" "$1"; }
    has_code() { [ -f "$1" ] && grep -v '^[[:space:]]*--' "$1" | grep -q '[^[:space:]]'; }
    carry=()
    for name in env execs general rules keybinds; do has_code "$HYPR/custom/$name.lua" && carry+=("custom.$name"); done
    has_code "$HYPR/hyprland-gui.lua" && carry+=("hyprland-gui")
    if [ ${#carry[@]} -gt 0 ] && ! grep -q 'codenamemeep install.sh: carried over from the ii rice' "$OWN/user.lua" 2>/dev/null &&
       ask "Load your own settings from the ii config (${carry[*]}) in $OWN/user.lua?"; then
        backup "$OWN/user.lua"
        if [ "$DRY" = 0 ]; then
            { printf '\n-- codenamemeep install.sh: carried over from the ii rice\n'; for m in "${carry[@]}"; do guarded "$m"; done; } >>"$OWN/user.lua"
        fi
        info "user.lua loads ${carry[*]}"
    fi
    if has_code "$HYPR/custom/variables.lua" && [ ! -e "$OWN/apps.lua" ] &&
       ask "Use your app choices from custom/variables.lua (loaded by $OWN/apps.lua)?"; then
        if [ "$DRY" = 0 ]; then
            { printf -- '-- Your app choices (terminal, browser, ...): set before the keybinds use them.\n-- codenamemeep install.sh: carried over from the ii rice\n'; guarded custom.variables; } >"$OWN/apps.lua"
        fi
        info "wrote $OWN/apps.lua"
    fi
elif grep -q 'require("hyprland.lib")' "$MAIN"; then
    info "the ii rice's Hyprland config is in use: codenamemeep takes over from qs inside it"
    SNIP="$HYPR/custom/codenamemeep.lua"
    KEYS="$HYPR/custom/keybinds.lua"
    EXECS="$HYPR/hyprland/execs.lua"
    if ask "Copy the overlay snippet to $SNIP and require it from $KEYS (backups kept)?"; then
        backup "$SNIP"
        run mkdir -p "$HYPR/custom"
        run cp -- "$SRC/docs/hyprland/codenamemeep.lua" "$SNIP"
        if ! grep -q 'require("custom.codenamemeep")' "$KEYS" 2>/dev/null; then
            backup "$KEYS"
            [ "$DRY" = 1 ] || printf '\nrequire("custom.codenamemeep")  -- added by codenamemeep install.sh\n' >>"$KEYS"
        fi
    fi
    if grep -q '^ *hl.exec_cmd("qs -c \$qsConfig")' "$EXECS" 2>/dev/null &&
        ask "Stop Quickshell from starting (comment out its line in $EXECS, backup kept)?"; then
        backup "$EXECS"
        run sed -i 's|^\( *\)hl.exec_cmd("qs -c \$qsConfig")|\1-- hl.exec_cmd("qs -c $qsConfig")  -- codenamemeep starts instead|' "$EXECS"
    fi
else
    info "$MAIN is your own config"
    if ask "Replace it with codenamemeep's full config (yours is kept as hyprland.lua.bak-$STAMP)?"; then
        install_own_config
        backup "$MAIN"
        if [ "$DRY" = 0 ]; then
            printf -- '-- Hyprland config written by codenamemeep'"'"'s install.sh; the previous one is\n-- hyprland.lua.bak-%s. Your changes go in ~/.config/hypr/codenamemeep/user.lua.\nrequire("codenamemeep")\n' "$STAMP" >"$MAIN"
        fi
    elif ask "Add require(\"codenamemeep\") to the end of it instead (your binds and codenamemeep's both apply)?"; then
        install_own_config
        backup "$MAIN"
        [ "$DRY" = 1 ] || printf '\nrequire("codenamemeep")  -- added by codenamemeep install.sh\n' >>"$MAIN"
    fi
fi

# ------------------------------------------------------------ lock screen
# The lock screen is `codenamemeep lock`. hypridle runs it after 5 idle minutes,
# before suspending and for `loginctl lock-session`.
bold "Lock screen (idle and suspend)"
IDLE="$HYPR/hypridle.conf"
if skipped lock; then
    info "skipped (--skip=lock)"
elif grep -q 'require("hyprland.lib")' "$MAIN" 2>/dev/null; then
    info "the ii rice's hypridle.conf is in use: its lock shortcut now reaches codenamemeep"
elif [ -f "$IDLE" ] && grep -q 'codenamemeep lock' "$IDLE"; then
    info "ok: $IDLE"
elif [ ! -e "$IDLE" ] || ask "Replace $IDLE with codenamemeep's (backup kept)?"; then
    backup "$IDLE"
    run mkdir -p "$HYPR"
    run cp -- "$SRC/data/hypr/hypridle.conf" "$IDLE"
    info "wrote $IDLE"
    if [ "$DRY" = 0 ] && command -v hypridle >/dev/null && [ -n "${WAYLAND_DISPLAY:-}" ] &&
       ! pgrep -x hypridle >/dev/null && ask "Start hypridle now?"; then
        setsid -f hypridle >/dev/null 2>&1
    fi
fi

# ------------------------------------------------------------ eza / Kitty
bold "eza icons in Kitty (optional desktop fix)"
EZA="$CONFIG_HOME/eza/theme.yml"
KITTY="$CONFIG_HOME/kitty/kitty.conf"
if skipped eza; then
    info "skipped (--skip=eza)"
else
    info "See docs/desktop/eza-kitty-font-fix.md."
    if [ ! -e "$EZA" ] && have eza && ask "Create $EZA (Downloads folder icon)?"; then
        run mkdir -p "$(dirname "$EZA")"
        [ "$DRY" = 1 ] || printf 'filenames:\n  Downloads: {icon: {glyph: "\\U000F01DA"}}\n' >"$EZA"
    fi
    if [ -e "$KITTY" ] && ! grep -q '^symbol_map U+F000-U+F3FF' "$KITTY" &&
        ask "Add the Symbols Nerd Font symbol_map to $KITTY (backup kept)?"; then
        backup "$KITTY"
        [ "$DRY" = 1 ] || printf '\n# codenamemeep install.sh: Nerd Font glyphs (eza icons)\nsymbol_map U+F000-U+F3FF,U+F400-U+F67F Symbols Nerd Font Mono\n' >>"$KITTY"
    fi
fi

# ------------------------------------------------------------ start
bold "Done."
if [ -n "${HYPRLAND_INSTANCE_SIGNATURE:-}" ] && have hyprctl && [ -x "$BIN" ]; then
    if ask "Reload Hyprland and start codenamemeep now?"; then
        run hyprctl reload >/dev/null
        "$BIN" ping >/dev/null 2>&1 || { [ "$DRY" = 1 ] || (setsid "$BIN" >/dev/null 2>&1 &); }
    fi
else
    info "Log in to Hyprland (or run: hyprctl reload; $BIN &) to start codenamemeep."
fi
info "Uninstall: ninja -C build-install uninstall; restore the .bak-$STAMP files listed above."
