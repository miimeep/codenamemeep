#!/usr/bin/env bash
# The launcher's "install " search: packages.sh arch|gentoo paru|yay|- QUERY
# Prints up to 50 "name<TAB>repo<TAB>installed(0|1)" lines, best match first.
#
# The list-then-fzf pipeline of portage-search-tv (`psearch print | fzf`),
# https://github.com/tonybanters/portage-search-tv, extended to every configured
# repository and overlay, and to pacman's repositories and the AUR. Ebuild
# names are read from the tree itself: many overlays ship no md5-cache.
# The list is cached; nothing stays running. Exit 3: fzf is missing.
set -u
family=$1 helper=$2 query=$3
command -v fzf >/dev/null 2>&1 || exit 3
unset FZF_DEFAULT_OPTS FZF_DEFAULT_OPTS_FILE

cache=${XDG_CACHE_HOME:-$HOME/.cache}/codenamemeep
mkdir -p "$cache" || exit 1
list=$cache/packages-$family-$helper.tsv
pacman_db=${CNM_PACMAN_DB:-/var/lib/pacman}
vdb=${CNM_VDB:-/var/db/pkg}
emerge_log=${CNM_EMERGE_LOG:-/var/log/emerge.log}
aur_url=https://aur.archlinux.org/packages.gz
tmp=$list.$$
trap 'rm -f -- "$tmp" "$tmp".*' EXIT

older_than_a_day() { [ ! -e "$1" ] || [ -n "$(find "$1" -maxdepth 0 -mmin +1440 2>/dev/null)" ]; }

# name<TAB>location of every repository portage knows.
gentoo_repos() {
    portageq repositories_configuration / 2>/dev/null | awk '
        /^\[.*\]$/ { name = substr($0, 2, length($0) - 2); next }
        /^location[ \t]*=/ && name != "DEFAULT" { sub(/^location[ \t]*=[ \t]*/, ""); print name "\t" $0 }'
}

build_arch() {
    # Every repository in pacman.conf, in its order.
    LC_ALL=C pacman -Sl 2>/dev/null |
        awk '{ print $2 "\t" $1 "\t" (/\[installed/ ? 1 : 0) }' >"$tmp"
    [ "$helper" = - ] && return
    local aur=$cache/aur-names
    if older_than_a_day "$aur"; then
        if curl -fsSL --proto '=https' --proto-redir '=https' --max-time 20 "$aur_url" 2>/dev/null |
            gzip -dc >"$tmp.aur" 2>/dev/null && [ -s "$tmp.aur" ]; then
            mv -f -- "$tmp.aur" "$aur"
        else
            touch -- "$aur" # offline: keep what there is, try again tomorrow
        fi
    fi
    LC_ALL=C pacman -Qmq 2>/dev/null >"$tmp.foreign"
    awk 'FILENAME == ARGV[1] { have[$0] = 1; next }
         /^[A-Za-z0-9@_+][A-Za-z0-9@._+-]*$/ { print $0 "\taur\t" ($0 in have ? 1 : 0) }' \
        "$tmp.foreign" "$aur" >>"$tmp"
}

build_gentoo() {
    local repo location
    # Installed atoms: category/name, the version cut off.
    find "$vdb" -mindepth 2 -maxdepth 2 -type d -printf '%P\n' 2>/dev/null |
        sed -E 's/-[0-9][^-]*(-r[0-9]+)?$//' >"$tmp.installed"
    while IFS=$'\t' read -r repo location; do
        find -L "$location" -mindepth 3 -maxdepth 3 -name '*.ebuild' -printf '%P\n' 2>/dev/null |
            awk -F/ -v repo="$repo" '{ print $1 "/" $2 "\t" repo }' | sort -u
    done < <(gentoo_repos) >"$tmp.all"
    awk -F'\t' 'FILENAME == ARGV[1] { have[$0] = 1; next }
        { print $1 "\t" $2 "\t" ($1 in have ? 1 : 0) }' "$tmp.installed" "$tmp.all" >"$tmp"
}

stale() {
    older_than_a_day "$list" && return 0
    case $family in
        arch) [ "$pacman_db/sync" -nt "$list" ] || [ "$pacman_db/local" -nt "$list" ] ;;
        gentoo) [ "$emerge_log" -nt "$list" ] ;;
    esac
}

if stale; then
    case $family in
        arch) build_arch ;;
        gentoo) build_gentoo ;;
        *) exit 2 ;;
    esac
    [ -s "$tmp" ] || exit 1
    if [ "$family" = arch ]; then
        # Shortest names first, keeping repository order: what equal scores fall
        # back to. (fzf's own length tiebreak would count the repository too.)
        awk -F'\t' '{ print length($1) "\t" $0 }' "$tmp" | sort -s -n -k1,1 | cut -f2- >"$tmp.sorted"
        mv -f -- "$tmp.sorted" "$tmp"
    fi
    mv -f -- "$tmp" "$list"
fi

order=(--tiebreak=index)
[ "$family" = gentoo ] && order=(--scheme=path) # category/name, as portage-search-tv
fzf -i --filter="$query" --delimiter=$'\t' --nth=1 "${order[@]}" <"$list" | head -n 50
exit 0
