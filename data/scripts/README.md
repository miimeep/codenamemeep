# Bundled helper scripts

Copies of the scripts the ii rice keeps in its Quickshell config's `scripts/`
(end-4's dots-hyprland, GPL-3.0), installed to
`share/codenamemeep/scripts` so codenamemeep doesn't need the rice. Changes
from upstream are listed at the top of `colors/switchwall.sh`; the others are
the same apart from: no Quickshell config dir (`applycolor.sh`, the random
wallpaper scripts), plain `python3` shebangs (the venv is optional), and the
venv path in `images/find-regions-venv.sh`.

| Script | Used by |
|---|---|
| `colors/switchwall.sh` (+ `applycolor.sh`, `generate_colors_material.py`, `scheme_for_image.py`, `terminal/`, `code/`) | wallpaper and colours: Settings → Quick, light/dark toggles, launcher `>wall`, Ctrl+Super+T |
| `colors/random/*` | Settings → Quick random wallpaper buttons |
| `videos/record.sh` | recorder widget, record keybinds |
| `hyprland/hyprconfigurator.py` | quick toggles that change Hyprland options (game mode, ...) |
| `musicRecognition/recognize-music.sh` | the song recognition toggle (songrec) |
| `images/find-regions-venv.sh`, `find_regions.py` | the region selector's window/region detection (needs the venv) |
