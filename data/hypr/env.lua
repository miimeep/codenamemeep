-- Environment (from ii's hyprland/env.lua).
local home = os.getenv("HOME")
hl.env("ELECTRON_OZONE_PLATFORM_HINT", "auto")
local xdg_data_dirs_old = os.getenv("XDG_DATA_DIRS") or ""
hl.env("XDG_DATA_DIRS", home .. "/.local/share/flatpak/exports/share:/var/lib/flatpak/exports/share:/usr/local/share:/usr/share:" .. xdg_data_dirs_old)
hl.env("QT_QPA_PLATFORM", "wayland;xcb")
hl.env("QT_QPA_PLATFORMTHEME", "kde")
hl.env("XDG_MENU_PREFIX", "plasma-")
-- The Python venv the colour and region scripts use (made by install.sh).
hl.env("CODENAMEMEEP_VENV", home .. "/.local/state/codenamemeep/venv")
-- The rice's scripts (the kde-material-you-colors wrapper) activate this one.
hl.env("ILLOGICAL_IMPULSE_VIRTUAL_ENV", home .. "/.local/state/codenamemeep/venv")
-- The rice's cursor (execs.lua runs `hyprctl setcursor` with the same); these
-- reach apps that draw their own cursor (XWayland, GTK3, older Qt).
hl.env("XCURSOR_THEME", "Bibata-Modern-Classic")
hl.env("XCURSOR_SIZE", "24")
hl.env("HYPRCURSOR_THEME", "Bibata-Modern-Classic")
hl.env("HYPRCURSOR_SIZE", "24")
