-- codenamemeep: standalone Hyprland config (Lua, Hyprland 0.57+).
-- Adapted from the ii rice's hyprland/*.lua (end-4's dots-hyprland, GPL-3.0)
-- with every shell bind pointed at codenamemeep; it needs no ii files.
--
-- install.sh copies this folder to ~/.config/hypr/codenamemeep/ and makes
-- ~/.config/hypr/hyprland.lua `require("codenamemeep")`. Your own changes go
-- in ~/.config/hypr/codenamemeep/user.lua (loaded last, never overwritten).
-- colors.lua is rewritten by matugen whenever the wallpaper changes.

-- This file's folder (normally ~/.config/hypr/codenamemeep/); the folder
-- that holds it is Hyprland's config dir.
local here = debug.getinfo(1, "S").source:match("^@(.*/)") or (os.getenv("HOME") .. "/.config/hypr/codenamemeep/")
local hyprDir = here:gsub("codenamemeep/$", "")
local function exists(path)
    local f = io.open(path, "r")
    if f then f:close() return true end
    return false
end

-- Paths and apps (variables.lua is written by install.sh).
CNM = "codenamemeep"
CNM_DATA = os.getenv("HOME") .. "/.local/share/codenamemeep"
if exists(here .. "variables.lua") then require("codenamemeep.variables") end
CNM_SCRIPTS = CNM_DATA .. "/scripts"

require("codenamemeep.env")
require("codenamemeep.general")
require("codenamemeep.rules")
require("codenamemeep.colors")
require("codenamemeep.keybinds")
require("codenamemeep.execs")
if exists(here .. "shellOverrides.lua") then require("codenamemeep.shellOverrides") end
if exists(here .. "user.lua") then require("codenamemeep.user") end
-- nwg-displays writes these next to hyprland.lua
if exists(hyprDir .. "monitors.lua") then require("monitors") end
if exists(hyprDir .. "workspaces.lua") then require("workspaces") end
