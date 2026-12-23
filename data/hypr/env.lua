-- Environment (from ii's hyprland/env.lua).
local home = os.getenv("HOME")
hl.env("ELECTRON_OZONE_PLATFORM_HINT", "auto")
-- Once: this file runs again at every reload, and the value would keep growing.
local xdg_data_dirs_old = os.getenv("XDG_DATA_DIRS") or ""
local flatpak_share = home .. "/.local/share/flatpak/exports/share"
if not (":" .. xdg_data_dirs_old .. ":"):find(":" .. flatpak_share .. ":", 1, true) then
    hl.env("XDG_DATA_DIRS", flatpak_share .. ":/var/lib/flatpak/exports/share:/usr/local/share:/usr/share:" .. xdg_data_dirs_old)
end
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
-- Cursor themes in ~/.local/share/icons: apps search XCURSOR_PATH, and the
-- default built into Gentoo's libXcursor leaves that folder out.
do
    local home = os.getenv("HOME") or ""
    local mine = home .. "/.local/share/icons"
    local path = os.getenv("XCURSOR_PATH") or ""
    if path == "" then
        path = home .. "/.icons:/usr/local/share/icons:/usr/share/icons:/usr/share/pixmaps:/usr/share/cursors/xorg-x11"
    end
    if home ~= "" and not (":" .. path .. ":"):find(":" .. mine .. ":", 1, true) then
        hl.env("XCURSOR_PATH", mine .. ":" .. path)
    end
end
