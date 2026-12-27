# codenamemeep

A native Wayland shell for Hyprland that replaces the Quickshell "ii" rice
(end-4's illogical-impulse with the `dot-changes` customisations). It is one
C++20 daemon: layer-shell surfaces drawn with Cairo and Pango, sd-bus for
D-Bus, and a single `poll()` loop. It has no QML engine, no background threads
and no polling timers. Surfaces are created when opened and freed when closed,
and an idle shell uses no CPU.

The look and behaviour follow the rice's QML pixel for pixel; `PLAN.md`
records every module with the quirks found while matching it. The AI,
Gemini and Translator parts of the rice are left out on purpose, and a test
(`no-ai-no-qs`) keeps it that way.

## What is ported

| Area | Status |
|---|---|
| Bar (workspaces with app icons, clock, battery, resources, media, utility buttons, tray with menus, weather) | done |
| Left sidebar: Anime (booru) tab, audio/image/video converters | done |
| Right sidebar: quick toggles, Wi-Fi/Bluetooth dialogs, notifications, calendar, to-do, Pomodoro/stopwatch | done |
| Overlay (floating image, crosshair, widgets), OSD, media controls popup | done |
| Notification server and popups | done |
| Wallpaper, night light, idle inhibitor, brightness | done |
| Search launcher (apps, math, commands, web, clipboard, emoji) and workspace overview | done |
| Super key: tap opens the overview on release; Super+key never does | done (Hyprland config) |
| Clipboard history with image thumbnails (Super+V) | done |
| Region selector (screenshot, OCR, Lens, record) | done |
| Settings app: the rice's eight pages, plus Displays and Keybinds, keyboard layouts, cursor and a custom accent colour | done |
| Bar: click the keyboard layout to switch layouts | done |
| Bar hover popups (battery, resources, clock) | done |
| Cheatsheet (keybinds), on-screen keyboard, session screen | done (Super+/, Super+K, Ctrl+Alt+Del) |
| Dock (pinned apps, window previews, auto-hide/pin), background clock and weather widgets | done |
| Windows-like "waffle" panel family: taskbar, Start menu, action centre, notification centre (Ctrl+Super+P) | done |
| Lock screen (`codenamemeep lock`: blurred wallpaper, clock, password and power toolbars, PAM, fingerprint) | done |
| Wallpaper selector (Ctrl+Super+T; random from its folder: Ctrl+Super+Alt+T) | done |

## Build

Dependencies: meson, ninja, a C++20 compiler, wayland and wayland-protocols,
hyprland-protocols, cairo, pango, harfbuzz, xkbcommon, glib, libjpeg, libwebp,
libpng, giflib, nlohmann-json, and libelogind or libsystemd (sd-bus).

```sh
meson setup build
ninja -C build
meson test -C build --print-errorlogs
```

The tests compare layouts with the rice's fonts (Google Sans Flex, Material
Symbols, ...) installed, as on the target systems.

## Install

On a fresh Arch or Gentoo system with only Hyprland (0.57+, Lua config):

```sh
./install.sh                        # asks before every step
./install.sh --dry-run              # only reports
./install.sh --yes --download       # no questions except sudo
./install.sh --skip=venv,esrgan     # leave out optional steps
```

What it does, each step asked first:

1. **Packages**: checks build and runtime dependencies and installs the
   missing ones with `pacman` (plus `paru`/`yay` for AUR-only ones) or
   `emerge`. The list includes matugen, the freedesktop sound theme,
   JetBrains Mono Nerd Font, cliphist, grim/slurp, hypridle, hyprsunset,
   hyprpicker, tesseract, songrec and wf-recorder. Anything run as root
   always asks, even with `--yes`. Without an AUR helper, matugen comes from
   its GitHub release into `~/.local/bin`.
2. **NetworkManager**: enables and starts it if it isn't (`systemctl enable
   --now` on systemd, `rc-update add` + `rc-service start` on OpenRC), and
   warns about other network services that would fight it.
3. **Fonts** that distributions don't package: Google Sans Flex, Material
   Symbols Rounded, Readex Pro, Space Grotesk (and JetBrains Mono NF if still
   missing). They are downloaded from their upstream repos into
   `~/.local/share/fonts/codenamemeep`.
4. **Cursor**: the rice's Bibata-Modern-Classic 24. Without an installed
   copy it downloads the same 2.0.6 release (checksum pinned) into
   `~/.local/share/icons`, and sets it for GTK apps (gsettings). Hyprland
   gets it from `hyprctl setcursor` and the XCURSOR/HYPRCURSOR env.
5. **Python venv**: `~/.local/state/codenamemeep/venv`, made as the ii rice
   makes it (`uv venv -p 3.12`, its pinned requirements without the AI-only
   google-auth). It gives kitty colours (applycolor.sh), Qt/KDE colours
   (kde-material-you-colors), "auto" scheme detection and the region
   selector's window detection.
6. **Real-ESRGAN** (optional): copied from the ii rice if that exists, else
   downloaded (the ncnn build with all three models), into
   `~/.local/share/codenamemeep/realesrgan`. A packaged
   `realesrgan-ncnn-vulkan` on PATH (AUR) is used as it is.
7. **Build**: a release build in `build-install/`, installed into `~/.local`
   (`bin/codenamemeep`, `share/codenamemeep/`).
8. **Notification daemon**: a user D-Bus activation file, so a Plasma, mako,
   dunst or swaync server can't take the notification name before
   codenamemeep starts.
9. **Colours**: matugen colours from the bundled wallpaper, so the first
   login is already themed.
10. **ii app configs**: the rice's exact kitty, fish (+ starship.toml),
   kdeglobals, dolphinrc, darklyrc, Kvantum, kde-material-you-colors and
   portal configs
   (`data/dots/`, verbatim from dots-hyprland). Each differing file is
   backed up as `.bak-<date>` first. Then it sets dark mode, adw-gtk3-dark
   and the GTK font as the rice does, and makes the first kitty and Qt/KDE
   colours. switchwall.sh keeps them in sync on every wallpaper change.
11. **Hyprland**: copies the standalone config to
   `~/.config/hypr/codenamemeep/`. Then, depending on what is already there:
   - no `~/.config/hypr/hyprland.lua`: writes one that only does
     `require("codenamemeep")`. An old `hyprland.conf` is renamed to
     `.bak-<date>`.
   - your own `hyprland.lua`: offers to replace it (keeping
     `hyprland.lua.bak-<date>`) or to append `require("codenamemeep")`.
   - the ii rice's config: adds the overlay snippet (see below) and comments
     out its `qs` autostart, with backups.

   Every file it changes is first copied to `<file>.bak-<date>`. Log in to
   Hyprland, or let the installer run `hyprctl reload` when it runs inside
   Hyprland. codenamemeep then starts with its keybinds, theme, wallpaper and
   tray.

Uninstall: `ninja -C build-install uninstall`. Then restore the `.bak-<date>`
files and remove `~/.config/hypr/codenamemeep`,
`~/.local/share/fonts/codenamemeep` and `~/.local/state/codenamemeep`.

### What is bundled

Nothing from the ii rice is needed at run time:

- `data/scripts/`: the helper scripts the shell calls (`switchwall.sh` and
  its colour scripts, `record.sh`, random wallpapers, `hyprconfigurator.py`,
  song recognition, region detection). They are copied from the rice
  (end-4's dots-hyprland, GPL-3.0); the changes are listed in
  `data/scripts/README.md`.
- `data/matugen/`: the matugen config and templates for the shell's colours,
  Hyprland's border colours and the wallpaper path. It is used when
  `~/.config/matugen/config.toml` does not exist.
- `data/wallpapers/default.jpg`, `data/colors.default.json`: the wallpaper
  and colours used until you pick your own.
- `data/hypr/`: the standalone Hyprland config. It covers env, autostart,
  look and animations, layer rules for the `quickshell:*` surfaces, colours,
  and every keybind, including the Super-tap fix: Super alone opens search
  on release, while Super+key, Super+click and Super+scroll never do. Your
  own changes go in `~/.config/hypr/codenamemeep/user.lua`, which is loaded
  last and never overwritten.
- `assets/icons/fluent/`: Fluent UI System Icons (Microsoft, MIT) for the
  waffle panels, as bundled by the rice; the Start, Search and Task View
  icons are adapted from "Windows 11" by Joshua Oghenekaro Okwe (Figma,
  CC BY 4.0), see `assets/icons/fluent/README.md`.
- `data/scripts/images/least_busy_region.py`: places the background widgets
  on the calmest part of the wallpaper (copied from the rice; it runs in the
  rice's Python venv).
- `data/config.default.json`, `data/states.default.json`: the defaults used
  when `~/.config/codenamemeep/config.json` does not exist yet.

The shell's settings live in `~/.config/codenamemeep/config.json`. On first
start the daemon copies the rice's `~/.config/illogical-impulse/config.json`
there if it exists (the original is left alone), so you keep your settings.
State and colour files are still shared with the rice
(`~/.local/state/quickshell/...`).

The Settings app's keyboard, cursor, display and keybind options are written
to `~/.config/hypr/codenamemeep/settings.lua`, which `init.lua` loads after
everything else (`user.lua` included), and Hyprland reloads when they
change.

## Power profiles (laptops)

Three states, from the quick toggle, the bar button, Settings → General → Power
profile, or `codenamemeep power saver|balanced|performance|toggle|state`:

- **Energy Saver**: `power-saver`, and programs and the desktop use the
  integrated GPU. A screen on a port wired to the discrete GPU works only if it
  is plugged in at login.
- **Balanced**: `balanced`, and the system's usual GPU choice: integrated, with
  the discrete one for programs that ask for it. Nothing is forced.
- **Performance**: `performance`, and they use the discrete GPU.

The system profile and newly started programs follow at once. Open programs
keep their GPU, and Hyprland picks its own (`AQ_DRM_DEVICES`) at the next
login. Desktops don't show any of this.

## Installing packages (Arch, Gentoo)

Type `install ` and a package name into the launcher. Matching is `fzf`'s, over
every repository in `pacman.conf` plus the AUR (when `paru` or `yay` is
installed), or every portage repository and overlay. Each result shows its
repository; picking one opens your terminal on the install command, which asks
before doing anything. The package list is cached in `~/.cache/codenamemeep`
and rebuilt after package changes, or daily. The approach is
[portage-search-tv](https://github.com/tonybanters/portage-search-tv)'s.

## Updating

Settings → About → Updates has two buttons.

- **Check for updates**: fetches the checkout it was built from and, if there
  is something newer than the installed copy, asks whether to update. Yes runs
  `git pull --ff-only` and `install.sh --all` in the background with a progress
  bar, then restarts the daemon; the output goes to
  `~/.local/state/codenamemeep/update.log`. `--all` answers **every** installer
  question with yes, including package installs and replacing Hyprland, idle
  and app configs that differ (each is first kept as `FILE.bak-<date>`). If
  sudo needs a password, a dialog asks for it.
- **Update System**: opens your terminal (`apps.terminal`) and runs `paru -Syu`, `yay -Syu` or `sudo pacman -Syu` on Arch;
  `sudo emerge --sync && sudo emerge -uDUq @world` on Gentoo.

## Switching over from the ii rice

`install.sh` does this when it finds the rice's Hyprland config. By hand:

1. Install (above).
2. Copy the snippet:
   `cp docs/hyprland/codenamemeep.lua ~/.config/hypr/custom/codenamemeep.lua`
3. Add this line at the end of `~/.config/hypr/custom/keybinds.lua`:
   `require("custom.codenamemeep")`
4. Stop Quickshell from starting: in `~/.config/hypr/hyprland/execs.lua`,
   comment out `hl.exec_cmd("qs -c $qsConfig")`. The snippet starts
   codenamemeep instead.
5. `hyprctl reload`, then either log out and back in, or run `pkill -x qs`
   followed by `codenamemeep &`.

To go back: remove the `require` line, uncomment the qs line and reload.
Binds for features not ported (AI, ...) fall back
to the rice's own fallbacks automatically. The snippet's comments list every
bind and its status.

Control the running daemon from a shell or a bind with `codenamemeep help`
(for example `codenamemeep settings open bar` or `codenamemeep region screenshot`).

## Licence

`data/dots/`, `data/scripts/`, the GTK and KDE matugen templates and parts
of `data/hypr/` are copied or adapted from end-4's
[dots-hyprland](https://github.com/end-4/dots-hyprland), licensed under
GPL-3.0. They keep that licence; see `data/dots/LICENSE` and
`data/dots/README.md`. The rest of the repository has no licence file yet.

## Panel families

Like the rice, the shell has two looks. `panelFamily` in the config picks
one, and Ctrl+Super+P (`codenamemeep panelFamily cycle`, or Settings →
Interface → Panel style) switches between them. The choice is saved.

- `ii`: the bar, the sidebars, the overview and, when enabled, the dock and
  the background widgets.
- `waffle`: a Windows 11-like taskbar (bottom or top, centred or
  left-aligned apps), a Start menu with pinned apps, categories and search,
  an action centre (Super+A) with quick toggles, sliders and media
  controls, and a notification centre with a calendar and focus timer. The
  OSD, notification popups, session screen and overview are shared.

Only the active family's surfaces exist; the other one's are freed when you
switch, and the waffle popups exist only while open.

## Memory

RSS / anonymous memory in kB, measured in a nested Hyprland with the same
config:

| State | RSS | anon |
|---|---|---|
| Daemon idle (bar, wallpaper) | 48,300 | 6,400 |
| Region selector open → closed → after 20 cycles | 66,900 → 50,500 → 50,660 | 15,950 → 7,680 → 7,820 |
| Settings, all pages visited → closed → after 180 page opens | 77,500 → 55,700 → 56,070 | 23,430 → 9,220 → 9,580 |

Closing a surface returns its buffers, caches and Pango fontsets. Repeated
open/close cycles stay flat. The idle CPU is 0–2 scheduler ticks per 3 s.

## Layout

- `src/foundation`: config, state, theme, i18n and paths.
- `src/ui`: Cairo/Pango drawing, animation, images and text editing.
- `src/bar`, `src/sidebar`, `src/rightbar`, `src/overlay`, `src/notifications`, `src/overview`, `src/region` and `src/settings`: one per rice module.
- `src/dock`, `src/background`, `src/waffle`: the dock, the background widgets and the waffle family, as `PanelView`s on the daemon's generic layer-surface host.
- `src/services`: D-Bus, MPRIS, tray, network, converters and similar.
- `data/hypr/`: the standalone Hyprland config; `docs/hyprland/codenamemeep.lua`: the snippet for the ii rice's config.
- `data/scripts/`, `data/matugen/`, `data/wallpapers/`: bundled scripts, colour templates and the default wallpaper.
- `PLAN.md`: the porting plan and per-module notes.
