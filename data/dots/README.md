# The ii rice's app configs (verbatim)

These files are unmodified copies from end-4's **dots-hyprland**
(<https://github.com/end-4/dots-hyprland>, commit `bebf66da89cd`), the
illogical-impulse ("ii") rice. They are licensed under the **GNU General Public
License v3.0**; the full text is in `LICENSE` next to this file. Copyright
belongs to their authors (end-4 and the dots-hyprland contributors, and the
upstream authors named below). codenamemeep doesn't change them. Anyone who
redistributes them must keep them under GPL-3.0, keep this notice and the
licence, and pass the source (these files) along.

| Here | Upstream path | Installed by `install.sh` to |
|---|---|---|
| `config/kitty/kitty.conf` | `dots/.config/kitty/kitty.conf` | `~/.config/kitty/kitty.conf` |
| `config/kitty/search.py` | `dots/.config/kitty/search.py` (from trygveaa/kitty-kitten-search, GPLv3) | `~/.config/kitty/search.py` |
| `config/kitty/scroll_mark.py` | `dots/.config/kitty/scroll_mark.py` | `~/.config/kitty/scroll_mark.py` |
| `config/fish/config.fish`, `auto-Hypr.fish`, `fish_variables` | `dots/.config/fish/` | `~/.config/fish/` (`fish_variables` only once: fish rewrites it) |
| `config/starship.toml` | `dots/.config/starship.toml` | `~/.config/starship.toml` (the prompt `config.fish` starts) |
| `fuzzel-emoji.sh` | `dots/.config/hypr/hyprland/scripts/fuzzel-emoji.sh` | read in place by the launcher's emoji search when `~/.config/hypr/hyprland/scripts/fuzzel-emoji.sh` (the rice's copy) is absent |
| `config/kdeglobals` | `dots/.config/kdeglobals` | `~/.config/kdeglobals` |
| `config/dolphinrc` | `dots/.config/dolphinrc` | `~/.config/dolphinrc` |
| `config/darklyrc` | `dots/.config/darklyrc` | `~/.config/darklyrc` |
| `config/Kvantum/` (MaterialAdw, Colloid by Vince Liuice, based on KvAdapta by Tsu Jan) | `dots/.config/Kvantum/` | `~/.config/Kvantum/` |
| `config/kde-material-you-colors/config.conf` | `dots/.config/kde-material-you-colors/config.conf` | `~/.config/kde-material-you-colors/config.conf` |
| `config/xdg-desktop-portal/hyprland-portals.conf` | `dots/.config/xdg-desktop-portal/hyprland-portals.conf` | `~/.config/xdg-desktop-portal/hyprland-portals.conf` |
| `../matugen/templates/kde/kde-material-you-colors-wrapper.sh` | `dots/.config/matugen/templates/kde/kde-material-you-colors-wrapper.sh` | run in place by `switchwall.sh` |
| `../matugen/templates/color.txt` | `dots/.config/matugen/templates/kde/color.txt` (identical) | matugen writes `~/.local/state/quickshell/user/generated/color.txt` |
| `../matugen/templates/gtk-3.0/gtk.css`, `gtk-4.0/gtk.css` | `dots/.config/matugen/templates/gtk-{3,4}.0/gtk.css` | matugen writes `~/.config/gtk-{3,4}.0/gtk.css` |
| `requirements.txt` | `sdata/uv/requirements.txt`, the same pins, **minus** `google-auth`, `cryptography`, `pyasn1`, `pyasn1-modules` (only the AI/Gemini parts use them) | the venv `~/.local/state/codenamemeep/venv` |

`requirements.txt` is the only file here that isn't byte-identical (lines
removed, a header added).

## How they are applied

- **install.sh, "ii app configs" step:**
  - Copies every file under `config/` that differs from the user's copy,
    with its upstream mode. Each existing file is first backed up as
    `FILE.bak-<date>`.
  - `kdeglobals`, `dolphinrc` and `fish/fish_variables` are rewritten by
    their apps at runtime, so after one install (recorded in
    `~/.local/state/codenamemeep/dots-installed`) reruns leave them alone.
  - Files the rice doesn't ship are left alone. The rice's installer instead
    syncs whole directories and overwrites.
  - Then does what the rice's `2.setups.sh` does: `color-scheme prefer-dark`
    unless the user chose light, `adw-gtk3-dark`, and the Google Sans Flex
    GTK font.
  - Makes the first colours: matugen, then `generate_colors_material.py` +
    `applycolor.sh` (kitty), then the kde-material-you-colors wrapper.
- **install.sh, venv step:** `uv venv -p 3.12` and `uv pip install -r
  requirements.txt`, as the rice does.
- **switchwall.sh, on every wallpaper change:**
  - matugen writes `colors.json`, `color.txt` and the GTK css.
  - `generate_colors_material.py` and `applycolor.sh` write
    `~/.local/state/quickshell/user/generated/terminal/kitty-theme.conf`,
    which kitty.conf includes, then send kitty `SIGUSR1`.
  - The wrapper runs `kde-material-you-colors`, which rewrites kdeglobals'
    colour scheme (MaterialYouDark/Light). It picks dark or light from
    `gsettings … color-scheme`.
- **Hyprland env (`data/hypr/env.lua`, as the rice's):** sets
  `QT_QPA_PLATFORMTHEME=kde`, `XDG_MENU_PREFIX=plasma-`, and
  `ILLOGICAL_IMPULSE_VIRTUAL_ENV`, which points at codenamemeep's venv.

- **Cursor:** not bundled. install.sh downloads the release the rice's
  `illogical-impulse-bibata-modern-classic-bin` package uses (Bibata
  Modern Classic 2.0.6 by ful1e5, GPL-3.0, checksum pinned) into
  `~/.local/share/icons` when no copy is installed. `execs.lua` runs the
  rice's `hyprctl setcursor Bibata-Modern-Classic 24`, and env.lua and
  gsettings give the same theme to apps that draw their own cursor.

Other GPL-3.0 material from the rice in this repository: `data/scripts/`
(see its README) and `data/hypr/general.lua`/`rules.lua` (verbatim, except one added rule), plus
`keybinds.lua` and `execs.lua` (adapted). The same licence applies to them.
