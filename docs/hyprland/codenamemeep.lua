-- codenamemeep: drop-in Hyprland (0.57, Lua config) file for the end-4 "ii"
-- rice. It makes the existing shell binds work with codenamemeep instead of qs.
--
-- Opt-in: nothing here runs until you enable it.
--   1. cp docs/hyprland/codenamemeep.lua ~/.config/hypr/custom/codenamemeep.lua
--   2. add this line at the end of ~/.config/hypr/custom/keybinds.lua:
--          require("custom.codenamemeep")
--   3. hyprctl reload
-- It must load after hyprland/keybinds.lua (custom/keybinds.lua already does),
-- because it replaces some of those binds (hl.unbind, then hl.bind again).
-- To undo: delete the require line and reload.
--
-- What it changes:
--   * Super key: removes the `qs ... TEST_ALIVE || pkill fuzzel || fuzzel`
--     *press* binds on SUPER + SUPER_L/R. With qs gone that check always
--     failed, so fuzzel opened the moment Super went down, even for Super+3.
--     The global `quickshell:searchToggleRelease` binds stay; codenamemeep
--     handles them like Overview.qml does: the overview/search opens on
--     release, and only if no key, click or scroll was used while Super was
--     held (the searchToggleReleaseInterrupt hook in custom/keybinds.lua).
--   * Fallbacks: every `qsIsAlive || fallback` bind now runs its fallback only
--     when no client has registered the matching quickshell:NAME shortcut
--     (asked via `hyprctl -j globalshortcuts`). So the fallback still works for
--     features codenamemeep has not ported (AI, ...), and stops
--     on its own once a later module registers the shortcut.
--   * Super+I opens the codenamemeep Settings window; brightness keys use
--     `codenamemeep brightness ...`; Ctrl+Super+R restarts codenamemeep.
--   * Starts codenamemeep when Hyprland starts.
--
-- What it cannot change from here (needs your decision, see the end of file):
--   * hyprland/execs.lua (managed by dots-hyprland) still starts `qs -c $qsConfig`.
--     codenamemeep then registers no shortcuts until qs exits, so the two never
--     fight over a name; but both bars would show. Comment out that one line
--     if you want codenamemeep alone.
--   * The two `wl-paste --watch` cliphist hooks in execs.lua end with a
--     `qs ... ipc call cliphistService update`. `cliphist store` has already run
--     by then, so with qs gone that call just fails; history keeps working.
--   * hypridle's lock_cmd tries `quickshell:lock`, then hyprlock if no qs runs.
--     codenamemeep registers `lock`, so that reaches its lock screen. The same
--     lock_cmd still starts hyprlock beside it if installed; whichever locks
--     first wins. `codenamemeep lock` as lock_cmd avoids the race.

local CNM = "codenamemeep" -- or the full path, e.g. ~/Documents/codenamemeep/build/codenamemeep

local qsScripts = "$HOME/.config/quickshell/$qsConfig/scripts"
local hyprScripts = "$HOME/.config/hypr/hyprland/scripts"

-- Succeeds when some client (codenamemeep, qs, ...) registered quickshell:NAME,
-- i.e. when the global bind on the same keys is going to be handled.
local function handled(name)
    return "hyprctl -j globalshortcuts | grep -q '\"quickshell:" .. name .. "\"'"
end

-- Replaces every bind on `keys` with the global bind plus, if given, a fallback
-- that runs only when nobody handles that global. The braces keep the
-- fallback's own && and || together.
local function rebind(keys, name, fallback, opts, globalOpts)
    hl.unbind(keys)
    hl.bind(keys, hl.dsp.global("quickshell:" .. name), globalOpts or opts)
    if fallback then
        hl.bind(keys, hl.dsp.exec_cmd(handled(name) .. " || { " .. fallback .. "; }"), opts)
    end
end

--##! Super key: search on release only
rebind("SUPER + SUPER_L", "searchToggleRelease", nil, nil, { description = "Shell: Toggle search" })
rebind("SUPER + SUPER_R", "searchToggleRelease", nil)

--##! Shell fallbacks, now keyed on the shortcut being handled
rebind("CTRL + ALT + Delete", "sessionToggle", "pkill wlogout || wlogout -p layer-shell", nil,
    { description = "Shell: Toggle session menu" })
rebind("CTRL + SUPER + T", "wallpaperSelectorToggle", qsScripts .. "/colors/switchwall.sh", nil,
    { description = "Shell: Change wallpaper" })
rebind("SUPER + V", "overviewClipboardToggle",
    "pkill fuzzel || cliphist list | fuzzel --match-mode fzf --dmenu | cliphist decode | wl-copy", nil,
    { description = "Utilities: Clipboard history >> clipboard" })
rebind("SUPER + Period", "overviewEmojiToggle", "pkill fuzzel || " .. hyprScripts .. "/fuzzel-emoji.sh copy", nil,
    { description = "Utilities: Emoji >> clipboard" })
rebind("SUPER + SHIFT + S", "regionScreenshot",
    "pidof slurp || hyprshot --freeze --clipboard-only --mode region --silent", nil,
    { description = "Utilities: Screen snip" })
rebind("SUPER + SHIFT + A", "regionSearch", "pidof slurp || " .. hyprScripts .. "/snip_to_search.sh", nil,
    { description = "Utilities: Google Lens" })
rebind("SUPER + SHIFT + X", "regionOcr",
    "pidof slurp || grim -g \"$(slurp $SLURP_ARGS)\" \"/tmp/ocr_image.png\" && tesseract \"/tmp/ocr_image.png\" stdout -l $(tesseract --list-langs | awk 'NR>1{print $1}' | tr '\\\\n' '+' | sed 's/\\\\+$/\\\\n/') | wl-copy && rm \"/tmp/ocr_image.png\"",
    nil, { description = "Utilities: Character recognition >> clipboard" })
rebind("SUPER + SHIFT + R", "regionRecord", qsScripts .. "/videos/record.sh", { locked = true },
    { locked = true, description = "Utilities: Record region (no sound)" })
rebind("SUPER + ALT + R", "regionRecord", qsScripts .. "/videos/record.sh", { locked = true })

--##! codenamemeep IPC instead of `qs ipc call`
hl.unbind("XF86MonBrightnessUp")
hl.bind("XF86MonBrightnessUp", hl.dsp.exec_cmd(CNM .. " brightness increment || brightnessctl s 5%+"),
    { locked = true, repeating = true })
hl.unbind("XF86MonBrightnessDown")
hl.bind("XF86MonBrightnessDown", hl.dsp.exec_cmd(CNM .. " brightness decrement || brightnessctl s 5%-"),
    { locked = true, repeating = true })

hl.unbind("SUPER + I")
hl.bind("SUPER + I", hl.dsp.exec_cmd(CNM .. " settings open || " .. (settingsApp or "systemsettings")),
    { description = "App: Settings app" })

-- Restart: ask the daemon to quit, wait (max 1 s) for its socket to go, start it again.
hl.unbind("CTRL + SUPER + R")
hl.bind("CTRL + SUPER + R", hl.dsp.exec_cmd(CNM .. " quit; for i in 1 2 3 4 5 6 7 8 9 10; do "
    .. CNM .. " ping >/dev/null 2>&1 || break; sleep 0.1; done; " .. CNM),
    { description = "Shell: Restart widgets" })

--##! File choosers float (the converter's kdialog/zenity, the portals' dialogs)
for _, class in ipairs({ "^(org\\.kde\\.kdialog|kdialog|zenity)$",
                         "^(xdg-desktop-portal-gtk|org\\.freedesktop\\.impl\\.portal\\.desktop\\.kde|xdg-desktop-portal-gnome)$" }) do
    hl.window_rule({match = {class = class}, float = true})
    hl.window_rule({match = {class = class}, center = true})
end

--##! Autostart
hl.on("hyprland.start", function()
    hl.exec_cmd(CNM)
end)

-- codenamemeep addition (not in ii): ignore maximize requests from apps, as
-- Hyprland's own example config does. kitty asks to be maximized right after
-- its window appears (depending on timing), so a new terminal covered the
-- window beside it until Super+D or a drag. Super+D still maximizes.
hl.window_rule({ name = "suppress-maximize-events", match = { class = ".*" }, suppress_event = "maximize" })

--[[ Status of every quickshell: global shortcut in the ii rice
     (as of Module 22). "ported" = codenamemeep registers it; the binds above
     and in hyprland/keybinds.lua work unchanged.
--   barToggle                     ported   Super+J
--   barOpen                       ported
--   barClose                      ported
--   sidebarLeftToggle             ported   Super+A / Super+B / Super+O
--   sidebarLeftOpen               ported
--   sidebarLeftClose              ported
--   sidebarLeftToggleDetach       ported   Super+Alt+A
--   overlayToggle                 ported   Super+G
--   workspaceNumber               ported   hold Super: workspace numbers
--   searchToggleRelease           ported   Super tap: overview/search on release
--   searchToggleReleaseInterrupt  ported   custom/keybinds.lua key/mouse hook
--   searchToggle                  ported   (not bound by default)
--   brightnessIncrease            ported   (not bound; the keys use IPC above)
--   brightnessDecrease            ported   (not bound; the keys use IPC above)
--   settingsToggle                ported   Super+Escape (custom/keybinds.lua; the rice never handled it)
--   mediaControlsToggle           ported   Super+M
--   mediaControlsOpen             ported
--   mediaControlsClose            ported
--   osdVolumeTrigger              ported   (not bound by default)
--   osdVolumeHide                 ported   (not bound by default)
--   osdTrigger                    not planned  waffle family's OSD; the ii one is osdVolumeTrigger
--   sidebarRightToggle            ported   Super+N
--   sidebarRightOpen              ported
--   sidebarRightClose             ported
--   regionScreenshot              ported   Super+Shift+S (native region selector)
--   regionRecord                  ported   Super+Shift+R, Super+Alt+R (again: stops the recording)
--   regionRecordWithSound         ported   (not bound by default)
--   regionSearch                  ported   Super+Shift+A (Google Lens upload, as ScreenshotAction.qml)
--   regionOcr                     ported   Super+Shift+X (tesseract, as ScreenshotAction.qml)
--   screenTranslate               not planned  translator path (out of scope)
--   overviewWorkspacesToggle      ported   Super+Tab, 4-finger swipe
--   overviewWorkspacesClose       ported
--   overviewClipboardToggle       ported   Super+V (the cliphist + fuzzel fallback runs only without it)
--   overviewEmojiToggle           ported   Super+Period (fuzzel-emoji fallback only without it)
--   sessionToggle                 ported   Ctrl+Alt+Del (wlogout while codenamemeep is not running)
--   sessionOpen                   ported
--   sessionClose                  ported
--   lock                          ported   the lock screen (`codenamemeep lock`)
--   lockFocus                     not planned
--   cheatsheetToggle              ported   Super+/ (keybinds page; no periodic table)
--   cheatsheetOpen                ported
--   cheatsheetClose               ported
--   oskToggle                     ported   Super+K (types through zwp_virtual_keyboard_v1, no ydotool)
--   oskOpen                       ported
--   oskClose                      ported
--   wallpaperSelectorToggle       ported   Ctrl+Super+T (switchwall.sh while codenamemeep is not running)
--   wallpaperSelectorRandom       ported   Ctrl+Super+Alt+T
--   toggleLightDark               not planned  Ctrl+Super+Shift+D
--   panelFamilyCycle              ported   Ctrl+Super+P (ii <-> the Windows-like waffle family)
     Other qs uses left in hyprland/*.lua: Shift+Super+Alt+/ (welcome.qml) and
     settingsApp's own first choice still start `qs -p`; they only run if you
     press them (Super+I tries codenamemeep first).
]]

-- What the Settings app sets (keyboard, cursor, displays, keybinds): the
-- daemon writes ~/.config/hypr/codenamemeep/settings.lua; loaded here last.
do
    local f = io.open(os.getenv("HOME") .. "/.config/hypr/codenamemeep/settings.lua", "r")
    if f then
        f:close()
        local ok, err = pcall(require, "codenamemeep.settings")
        if not ok then print("codenamemeep/settings.lua: " .. tostring(err)) end
    end
end

-- The Settings window floats, as the rice's own Settings app does.
hl.window_rule({ match = { title = "^(codenamemeep Settings)$" }, float = true })
