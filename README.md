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
| Super key: tap opens the overview on release; Super+key never does | done (Hyprland snippet) |
| Region selector (screenshot, OCR, Lens, record) | done |
| Settings app: all eight pages | done |
| Cheatsheet, on-screen keyboard, session screen, lock screen, dock, wallpaper selector | not ported (the rice's fallbacks still run) |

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

```sh
./install.sh            # asks before every step
./install.sh --dry-run  # only reports
```

The installer checks the build and runtime dependencies on Gentoo and Arch
(and prints the `emerge`/`pacman` line; it runs it with sudo/doas only if you
say yes). It can also download Real-ESRGAN into
`~/.local/share/codenamemeep/realesrgan` (it shows the sha256 and asks first).
It then builds a release into `build-install/` and installs to `~/.local`:
`bin/codenamemeep` and `share/codenamemeep/`. Optionally it copies the Hyprland
snippet and applies the eza/Kitty font fix (`docs/desktop/`). It never edits
your Hyprland config, never runs `hyprctl`, and never touches `qs`.

Uninstall: `ninja -C build-install uninstall`. Then remove
`~/.local/share/codenamemeep/realesrgan` and the snippet, if you installed them.

The daemon reads and writes the same `~/.config/illogical-impulse/config.json`
and state files as the rice, and calls the rice's own scripts in
`~/.config/quickshell/ii/scripts` (switchwall.sh, recording, random walls). The
rice must stay installed.

## Switching over from Quickshell

1. Install (above) and make sure `~/.local/bin` is on Hyprland's PATH.
2. Copy the snippet (the installer offers this):
   `cp docs/hyprland/codenamemeep.lua ~/.config/hypr/custom/codenamemeep.lua`
3. Add this line at the end of `~/.config/hypr/custom/keybinds.lua`:
   `require("custom.codenamemeep")`
4. Stop Quickshell from starting: in `~/.config/hypr/hyprland/execs.lua`,
   comment out `hl.exec_cmd("qs -c $qsConfig")`. The snippet starts
   codenamemeep instead.
5. `hyprctl reload`, then either log out and back in, or run `pkill -x qs`
   followed by `codenamemeep &`.

To go back: remove the `require` line, uncomment the qs line and reload.
Binds for features not ported (cheatsheet, session menu, lock, ...) fall back
to the rice's own fallbacks automatically. The snippet's comments list every
bind and its status.

Control the running daemon from a shell or a bind with `codenamemeep help`
(for example `codenamemeep settings open bar` or `codenamemeep region screenshot`).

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
- `src/services`: D-Bus, MPRIS, tray, network, converters and similar.
- `docs/hyprland/codenamemeep.lua`: the opt-in Hyprland snippet.
- `PLAN.md`: the porting plan and per-module notes.
