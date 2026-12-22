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

-- The same shell shortcut bound twice on the same keys (codenamemeep's bind
-- and, say, a carried-over ii custom/keybinds.lua line) would fire twice, and
-- a toggle would cancel itself out. The second such bind is skipped; other
-- binds on the same keys (Super+click: drag and search interrupt) all stay.
do
    local names = setmetatable({}, { __mode = "k" })
    local bound = {}
    local global, bind, unbind = hl.dsp.global, hl.bind, hl.unbind
    local function norm(keys) return (tostring(keys):lower():gsub("%s+", "")) end
    hl.dsp.global = function(name, ...)
        local d = global(name, ...)
        names[d] = name
        return d
    end
    hl.bind = function(keys, d, ...)
        local name = names[d]
        if name then
            local key = norm(keys) .. "|" .. name
            if bound[key] then return end
            bound[key] = true
        end
        return bind(keys, d, ...)
    end
    hl.unbind = function(keys, ...)
        local prefix = norm(keys) .. "|"
        for k in pairs(bound) do
            if k:sub(1, #prefix) == prefix then bound[k] = nil end
        end
        return unbind(keys, ...)
    end
end

require("codenamemeep.env")
require("codenamemeep.general")
require("codenamemeep.rules")
require("codenamemeep.colors")
-- Your app choices (terminal, browser, ...), before the binds use them.
if exists(here .. "apps.lua") then require("codenamemeep.apps") end
require("codenamemeep.keybinds")
require("codenamemeep.execs")
if exists(here .. "shellOverrides.lua") then require("codenamemeep.shellOverrides") end
if exists(here .. "user.lua") then require("codenamemeep.user") end
-- nwg-displays writes these next to hyprland.lua
if exists(hyprDir .. "monitors.lua") then require("monitors") end
if exists(hyprDir .. "workspaces.lua") then require("workspaces") end
-- What the Settings app sets (keyboard, cursor, displays, keybinds), written
-- by the daemon: last, so it wins for what it sets.
if exists(here .. "settings.lua") then
    local ok, err = pcall(require, "codenamemeep.settings")
    if not ok then print("codenamemeep/settings.lua: " .. tostring(err)) end
end
