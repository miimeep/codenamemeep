-- Environment (from ii's hyprland/env.lua).
local home = os.getenv("HOME")
hl.env("ELECTRON_OZONE_PLATFORM_HINT", "auto")
local xdg_data_dirs_old = os.getenv("XDG_DATA_DIRS") or ""
hl.env("XDG_DATA_DIRS", home .. "/.local/share/flatpak/exports/share:/var/lib/flatpak/exports/share:/usr/local/share:/usr/share:" .. xdg_data_dirs_old)
hl.env("QT_QPA_PLATFORM", "wayland;xcb")
-- Qt apps take the wallpaper colours from kdeglobals through KDE's platform
-- theme (plasma-integration), or from qt6ct's palette when only that is
-- installed (scripts/colors/apply-kde-colors.sh writes both). Without either,
-- Qt draws its plain Fusion palette (white Dolphin).
local function exists(path)
    local f = io.open(path, "r")
    if f then f:close() end
    return f ~= nil
end
local function anyExists(paths)
    for _, p in ipairs(paths) do
        if exists(p) then return true end
    end
    return false
end
if anyExists({ "/usr/lib/qt6/plugins/platformthemes/KDEPlasmaPlatformTheme6.so",
               "/usr/lib64/qt6/plugins/platformthemes/KDEPlasmaPlatformTheme6.so" }) then
    hl.env("QT_QPA_PLATFORMTHEME", "kde")
elseif anyExists({ "/usr/bin/qt6ct", "/usr/local/bin/qt6ct" }) then
    hl.env("QT_QPA_PLATFORMTHEME", "qt6ct")
end
-- The Python venv the colour and region scripts use (made by install.sh; optional).
hl.env("CODENAMEMEEP_VENV", home .. "/.local/state/codenamemeep/venv")
