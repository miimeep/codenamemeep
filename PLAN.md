# codenamemeep — native port plan

Approved in Phase 2 on 2026-12-20. Fresh C++20 project: **no code is copied from
`end4pC`**. It is used strictly as a technical reference for Wayland/layer-shell,
Cairo, and IPC plumbing. Visuals, structure, and behavior come from the QML rice in
`/home/nun/Documents/dot-changes/` and `/home/nun/.config/quickshell/ii/`.

The one vendored file in `protocols/` is the standard `wlr-layer-shell-unstable-v1`
protocol XML from `wlr-protocols` (a protocol specification, not application code),
needed because the system does not ship the `wlr-protocols` package here.

## Rules

- All work stays in `/home/nun/Documents/codenamemeep/`.
- The three source directories are read-only; nothing there is modified, moved, or deleted.
- Local git only: no remote, no push. Ask before any future publication (and it must be private).
- Every module ends with `meson setup build` (once) / `ninja -C build` and, where
  applicable, `meson test -C build`. Fix all errors, then commit before the next module.

## Scaffold (module 0 — this commit)

- `git init` (local only), `.gitignore`, `PLAN.md`.
- Meson project with `wayland-scanner` generating xdg-shell + wlr-layer-shell protocol bindings.
- Minimal daemon: connect to Wayland, create a layer-shell surface, draw one Cairo frame,
  run a `poll()` loop over the Wayland fd, an IPC fd, and a signalfd.
- Unix-socket IPC at `$XDG_RUNTIME_DIR/codenamemeep.sock` with `ping`, `quit`, `version`, `help`.
- Verify `meson setup build && ninja -C build` succeeds with no errors/warnings, then commit.

## Porting modules (in order)

1. **Foundation — config, theme, persistent state, i18n. DONE.** JSON config matching
   `modules/common/Config.qml`; Material colors and `Appearance`; `Persistent.qml` state;
   `translations/en_US.json`. Exclude every AI/Gemini/Translator code path from the rice
   (`Ai.qml`, `AiChat.qml`, `Translator.qml`, `services/ai/`, `scripts/ai`, `defaults/ai`);
   data keys/strings present verbatim in the rice's JSON are retained for exact matching,
   with no AI service implemented.

   Implemented in `src/foundation/` (`paths`, `store`, `color`, `theme`, `config`,
   `persistent`, `i18n`), bundled under `data/`, exposed via daemon IPC (`config get/set/
   save/reload`, `state get/set/save/reload`, `theme ROLE|colors|reload`, `tr TEXT`,
   `foundation`) and the local `foundation-check` CLI command. `Config.qml`'s
   `setNestedValue` coercion, deep-merged defaults, 50/100 ms debounced writes, XDG paths,
   `ColorUtils.qml` formulas, `MaterialThemeLoader.qml` snake_case role mapping plus
   `darkmode` derivation, and `Translation.qml` primary/generated fallback with `/*keep*/`
   handling are covered by `tests/foundation_test.cpp`.

   Verification: `meson setup --reconfigure build && ninja -C build` completed with zero
   errors/warnings; `meson test -C build --print-errorlogs` passed (1/1);
   `version`, `help`, and `foundation-check` ran successfully. Stopped for user review
   before Module 2; committed locally at the end of Module 1.
2. **Bar/daemon base. DONE.** Port of `modules/ii/bar/{Bar,BarContent,BarGroup,Workspaces,
   ClockWidget,UtilButtons,CircleUtilButton,BatteryIndicator,Resources,Resource,Media,
   LeftSidebarButton,ActiveWindow,HyprlandXkbIndicator}.qml` (no bar files in `dot-changes/`;
   its `Config.qml` bar section is identical to `ii/`). All sizes, colors and fonts come from the
   Module 1 `Theme`/`Config`; no hardcoded styling.

   - `src/bar/layout`: pure geometry, injected text metrics. Hug/float/plain corner styles,
     top/bottom, auto-hide (hover strip, `showWhenPressingSuper` delay), dead-pixel margins,
     shortened forms, borderless, exclusive zone (Quickshell switches to `ExclusionMode.Normal`
     when `exclusiveZone` is bound, so the real zone is 40/45/0, as `hyprctl monitors` confirms).
     Hit testing follows the QML MouseArea stacking (clock/battery/resources swallow presses).
   - `src/bar/render`: Cairo/Pango drawing, clipped circular/linear progress with
     icon/text cut-outs, merged occupied-workspace pills, Colorizer'd active number, StateOverlay
     layers, RoundCorner decorators, float shadow. Pango auto-`opsz` is pinned to each font's
     default instance (HarfBuzz) so text widths match Qt.
   - `src/bar/svgicon`: small SVG subset rasterizer for the `*-symbolic` icons (coverage only,
     as `CustomIcon` colorizes); 15/16 icons pixel-identical to librsvg. Icons copied (minus
     AI-vendor ones) to `assets/icons/`.
   - `src/bar/hyprland`: request socket JSON (`j/monitors|workspaces|clients|activewindow|
     devices`), event socket with partial-line framing and reconnect; WorkspaceModel (groups,
     fake workspace, special workspace), ActiveWindow, HyprlandXkb `base.lst` lookup; dispatches
     use the Lua syntax (`hl.dsp.focus({workspace = N})`), verified against Hyprland 0.57.
   - `src/bar/system`: battery (sysfs, laptop batteries only), ResourceUsage (/proc), Network
     (nmcli queries triggered by a NETLINK_ROUTE socket), Bluetooth (sysfs/rfkill), audio mute
     and volume (`wpctl`, refreshed by `pactl subscribe`), distro icon from `/etc/os-release`
     (quote-agnostic, as the dot-changes fix; since Module 11 from `src/foundation/sysinfo`).
   - Daemon: one bar per allowed output (`wl_output` v4 names for `bar.screenList`), surfaces
     destroyed/recreated with `barOpen`/`screenLocked` (LazyLoader), memfd buffers reused with
     release tracking, frame-callback throttling, input region = hover mask. IPC: `bar
     toggle|open|close|state|superdown|superup`. Clicks/scroll: sidebars, workspace focus,
     overview, util buttons (same commands as the QML), volume scroll.
   - Module 1 fixes found while matching the live bar: `Directories.state` is
     `$XDG_STATE_HOME/quickshell` (colors/states paths were missing `quickshell`, so the theme
     silently used defaults); `Theme::variableAxes` added; the daemon only saves config/state
     on exit when dirty.
   - Measured against the running QML bar (grim, same monitor): clock, util buttons, resource
     rings, workspace pills and title width within 1 px. Found that the workspace group's
     `padding: workspacesWidget.widgetPadding` resolves to 0 (undeclared property).
   - Memory: idle daemon 38.8 MB RSS (6.8 MB anonymous; the rest mostly shared font/library
     pages) + `pactl subscribe` 5 MB, vs. 583 MB for `qs -c ii`.

   Deferred (need D-Bus or later modules): SysTray,
   notification unread count (done in Module 17), power-profiles via D-Bus (uses
   `powerprofilesctl` if present), brightness scroll (done in Module 10), bar
   popups/tooltips, workspace app icons (done in Module 18), weather (`bar.weather.enable`),
   animations (done in Module 13), vertical bar, OSK layout write-back.

   Verification: `meson setup --reconfigure build && ninja -C build` with zero warnings;
   `meson test -C build --print-errorlogs` passes (foundation, bar).

3. **Left sidebar host. DONE.** Port of `SidebarLeft.qml`, `SidebarLeftContent.qml` and
   `common/widgets/SecondaryTab{Bar,Button}.qml` (the `dot-changes/` arch and gentoo copies
   and the live `ii/` files are identical). Sizes, colors and fonts come from the Module 1
   `Theme`.

   - `src/sidebar/left`: pure geometry, hit testing and key mapping.
     - Background inset `hyprlandGapsOut` on top and left, `sidebarWidth - gapsOut -
       elevationMargin` wide, radius `screenRounding - gapsOut + 1`, `colLayer0Border` border,
       and the shadow.
     - Content uses 10 px padding and spacing. The tab bar is 42 px with Basic-style
       1 px spacing between tabs; each tab background is inset 3 px.
     - The indicator uses `width / count` with 8 px padding, is 3 px tall with rounded top
       corners, and sits on a 1 px `colOutlineVariant` line. The page backdrop is
       `colLayer1` at `rounding.normal`.
   - `src/sidebar/left_render`: Cairo drawing. Hover tint is `colOnSurface` at 5% on
     unchecked tabs; checked tabs use `colPrimary` with a filled icon.
   - Window (`main.cpp`):
     - layer-shell TOP, namespace `quickshell:sidebarLeft` (your Hyprland "slide left" and
       blur rules apply), anchored top/left/bottom, no output (the compositor picks the
       focused one).
     - Keyboard is OnDemand; the input mask is the background; scale comes from
       `wl_surface.enter`.
     - Exclusive zone is `pin ? sidebarWidth : 0`.
   - Behavior:
     - Esc closes; Ctrl+O extends; Ctrl+D detaches; Ctrl+P pins, including the
       cursor-dodge workaround via `j/cursorpos` and `hl.dsp.cursor.move`, restored 10 ms
       later.
     - Ctrl+PageUp/PageDown and the tab-bar wheel switch tabs without wrapping; tabs
       switch on press.
   - Detached `FloatingWindow`: an xdg toplevel. It handles only Ctrl+D plus the tab keys;
     closing it closes the sidebar, and `extend` resets on detach and reattach.
   - `GlobalFocusGrab` via `hyprland_focus_grab_v1`:
     - The sidebar is dismissable, and the bars join the grab while the sidebar has
       keyboard focus.
     - `cleared` closes the sidebar unless `fileDialogActive`, and a file dialog removes
       the grab.
     - While `editingCustomSize` is set, the overlay turns any press inside the sidebar
       into a commit. The flag's owner (VideoCompressor) arrives in Module 8.
   - IPC: `sidebarLeft toggle|open|close` (the QML IpcHandler), `sidebarLeft detach` (the
     `sidebarLeftToggleDetach` shortcut; Module 12 registers the global shortcut too), and
     `sidebarLeft state`. The bar's left-side click opens and closes it.
   - Shared code moved to `src/ui/`: `types` (Rect, text styles, key modifiers), `paint`
     (rounded rects, per-corner radii, borders, shadow, Pango text with the pinned opsz,
     `TextMeasurer`), `shm` (memfd buffer sets), `keyboard` (xkbcommon).
   - Verified live on Hyprland:
     - Pixel edges match the QML sidebar within 1 px: background, border, tab
       icons/text, indicator rows 94–96, line, page top.
     - Every key path was driven with `wtype`.
     - Hover, tab click, wheel, bar toggle and click-outside dismiss were driven with a
       scratch virtual-pointer client.
     - Detach and reattach checked against `hyprctl clients`; pin reserved
       `[750,40,0,0]` and the cursor returned to its original position.
   - Memory (RSS, daemon alone):
     - Closed: 33.3 MB (5.9 MB anonymous). No sidebar surface, buffer, `wl_keyboard` or
       xkb keymap exists while closed.
     - Open: 36.0 MB (one 470×1000 shm buffer, about 1.9 MB). Open and extended: 37.3 MB.
     - After closing: 34.4 MB. The buffer and keymap are freed; anonymous memory
       plateaus at about 6.7 MB over 150 open/close cycles (heap high-water mark, no
       growth).
     - Tradeoff: the layer surface's width follows `extend` (470 px, or 760 px when
       extended) instead of always being 760 px wide like the QML PanelWindow. This saves
       about 1.1 MB per buffer at the same visible result.
   - Deferred:
     - Tab pages (Anime: Modules 4–5; Converter: Modules 6–8) and SwipeView drag.
     - Animations (ripple, indicator slide, width Behavior): done in Module 13.
       Hyprland's layer animation covers open and close.
     - Pointing-hand cursor (cursor-shape-v1) and key repeat (needed only once text
       fields exist; will use timerfd).
     - Global shortcuts (done in Module 12).
     - The detached window uses app id and title `codenamemeep` instead of
       `org.quickshell`/`quickshell`; no rule matches either.

   Verification: `ninja -C build` with zero warnings; `meson test -C build
   --print-errorlogs` passes (foundation, bar, sidebar).

4. **Booru service. DONE.** Port of `services/Booru.qml` + `BooruResponseData.qml`, plus the
   input handling of `Anime.qml` (`handleInput` and its commands), which only drives this
   service. The `dot-changes/` arch and gentoo copies and the live `ii/` file are identical.

   - Providers: all 7 in the QML's `providerList` order. This plan originally listed 5;
     waifu.im and Alcy (`t.alcy.cc`, fixed tag list, line-based responses, `Qt.md5` ids via
     GLib) are in the source too.
     - `constructRequestUrl` per provider: the NSFW rating tag, Zerochan's unencoded colour,
       waifu.im's repeated `included_tags` with a limit of 30, Alcy's path tags,
       Gelbooru's `pid` and API suffix.
     - Tag-search templates, and every `mapFunc`/`tagMapFunc` with JavaScript semantics:
       `??` fallbacks, `/` number coercion, and the cases where the JS throws (non-string
       `source`, missing `post`/`items`, `.map` on an object), all of which become the fail
       message.
     - `getWorkingImageSource` for pixiv links.
   - Service:
     - `setProvider` (with the Zerochan note and the invalid-provider list),
       `setGelbooruApiKey` (persisted to `booru.gelbooruApiSuffix`), `clearResponses` and
       `addSystemMessage`.
     - `makeRequest`: responses are appended in completion order, `runningRequests`
       counts curl children, and only HTTP 200 succeeds.
     - `triggerTagSearch`: aborts the previous search; fixed tags are answered at once.
     - QML quirks kept: the mapping uses the provider current at completion, and Gelbooru's
       `is_nsfw` compares the unmapped rating.
   - Input (`handleInput`): `/mode /clear /next /safe /lewd /key`, `+`, and "Unknown
     command". The first all-digit word is the page, which `/next` re-applies (so `tag 7`
     followed by `+` asks for page 8; a stray numeric tag swaps in, as in the QML).
     `/mode` without an argument does nothing, matching the QML's thrown TypeError.
     NSFW state is `booru.allowNsfw`.
   - HTTP (`src/services/http`): one short-lived `curl` child per request, read from the
     main poll loop. Behaves like XHR:
     - follows redirects that stay on https
     - accepts compressed bodies
     - sends Qt's implicit `User-Agent: Mozilla/5.0`, except for Danbooru, which gets
       `networking.userAgent`, and Zerochan posts, where any non-empty username is
       truthy, including the default `[unset]`
     - QUrl-tolerant encoding (spaces, quotes, stray `%`)
     - safety limits not in the QML: `--max-time 120` and a 16 MB body cap.
   - IPC, until the Anime UI (Module 5): `booru input TEXT`, `booru tags QUERY`, `booru
     suggestions`, `booru state`.
   - Verified live (safe-mode requests):
     - yande.re, Konachan, Gelbooru and Alcy return 20 mapped posts each. Tag suggestions
       work for yande.re, Konachan and Alcy.
     - Six concurrent yande.re pages all succeeded; responses arrive in completion order.
     - Danbooru (Cloudflare 403 challenge), Zerochan (HTTP 500 with a JSON body) and
       waifu.im (connection fails) fail the same way through Qt's `XMLHttpRequest`
       (checked with a scratch `qs` probe), so the QML rice has the same failures today.
   - Memory (daemon RSS):

     | State | RSS |
     |---|---|
     | Before first use (service not created) | 31.7 MB (5.1 MB anonymous) |
     | During a request | 33.9 MB, plus the curl child at 11.7 MB while it runs |
     | After responses, and after `/clear` | 34.2 MB (6.1 MB anonymous) |

     The service is created on first use. Nothing runs between requests: no child process,
     thread or timer, and no zombies after a 10-request burst. Responses are plain structs
     (about 20 short strings per post), held until `/clear`, as in the QML.
     - Tradeoff: about 12 MB transient per in-flight request (a curl process) instead of
       linking libcurl, OpenSSL and nghttp2 into the daemon permanently.
   - Deferred to Module 5: the Anime tab UI, previews and downloads (`Directories.booru*`),
     the 210 ms tag-suggestion debounce and the fuzzy command/provider suggestions,
     Ctrl+Shift+O, and pull-to-load.

   Verification: `ninja -C build` with zero warnings; `meson test -C build
   --print-errorlogs` passes (foundation, bar, sidebar, booru).

5. **Anime tab. DONE.** Port of `Anime.qml`, `BooruResponse.qml`, `BooruImage.qml`,
   `MaterialLoadingIndicator.qml`/`MaterialShape.qml`, `DescriptionBox`, `ApiCommandButton`
   and the tab's `StyledToolTip`/`ScrollToBottomButton`. The `dot-changes/` and `ii/` files
   are identical. Wired to the Module 3 host (tab 0) and the Module 4 service.
   - Layout, built bottom-up like the QML:
     - Input box: `max(text + 5 + controls + 10, 45)`, 86 px empty. Text area is `w - 45`
       wide, padded 14/10/10/10. The 40×40 send button.
     - Controls row: provider indicator, bullet, NSFW switch (31.2×19.2), and the `/mode`
       `/clear` buttons. `/mode` is 5 px wider, because `ButtonGroup` counts its Repeater.
     - Suggestion flow (at most 10), then the description box (↑ ↓ or Tab), then the
       message list.
     - Placeholder: Bun shape, `bookmark_heart`, "Anime boorus".
     - Edge fades, scroll-to-bottom button, scrollbar on hover.
   - Cards:
     - Provider pill, "Page N", tag strip.
     - Markdown message as Qt `MarkdownText` lays it out, measured from Qt 6: one block
       per paragraph or list item, 7 px apart; list items hang 40 px in, with the disc
       one space-advance before the text.
     - Justified image rows: minimum height 190; radius 50 for a lone image, else 17.
     - "Next page" button.
     - Per-image ⋮ menu: Open file link / Go to source (domain) / Download.
     - Tag tooltip, wrapped at 50.
   - `MaterialLoadingIndicator`: the androidx `RoundedPolygon` port in `src/ui/shapes` for
     all nine shapes. Leaps every 800 ms while requests run; scales with pull distance
     while pulling.
   - Interactions:
     - Text input: `src/ui/textedit`, UTF-8 with word moves and line-aware Home/End.
     - Keyboard: xkb repeat; Tab, ↑/↓ and Enter pick suggestions; Shift+Enter inserts a
       newline. PageUp/PageDown scroll. Ctrl+V and Shift+Insert paste through
       `wl_data_device` (read in the poll loop, 64 KB cap). Ctrl+Shift+O clears.
     - Tag suggestions after the 210 ms debounce. `/` commands and `/mode` providers
       filter fuzzily: prefix, then substring, then subsequence.
     - Command buttons, tag buttons, NSFW switch.
     - Wheel: Qt's ~255 px flick per notch. Touchpad scrolls 1:1.
     - Drag with half-rate overshoot past the end. Releasing after more than 80 px
       loads `/next` (pull-to-load).
     - Image click: curl into `swappy`; videos open in mpv. Links use `xdg-open` and close
       the sidebar.
     - Downloads: curl into `Pictures/homework` (`🌶️` subfolder for NSFW), then
       `notify-send`.
   - Previews (`src/services/previews`, `src/ui/image`):
     - Download: `preview_url`, falling back to `sample_url`, through short-lived curl
       children. At most 6 at once, with `--max-time 120`, a 32 MB cap and the provider
       `Referer`. Each writes to a `.part` file, renamed on success.
     - Cache dir: `$XDG_CACHE_HOME/codenamemeep/media/boorus`, wiped once per daemon run.
     - Decode only what is on screen, at its on-screen pixel size: libjpeg DCT scaling to
       BGRA, libwebp scaled decode, and PNG through cairo (8192 px cap).
     - Decoded bitmaps sit in an LRU. Anything not drawn in a frame is evicted beyond a
       4 MB idle budget.
     - Everything decoded is dropped on tab switch, `/clear` and Ctrl+Shift+O. Closing the
       sidebar destroys the store, which also cancels downloads, then runs `malloc_trim`.
   - IPC: `anime state` (text, suggestions, geometry, decoded bytes, downloads, visible
     image rects), `anime text TEXT`, `anime send`.
   - Memory (daemon RSS, yande.re `hatsune_miku`, scrolled through about 20 previews):

     | State | RSS | Anonymous |
     |---|---|---|
     | Closed (fresh daemon) | 31.9 MB | 6.1 MB |
     | Open, empty tab | 35.4 MB | 6.7 MB |
     | Open, 20 results loaded (9 previews decoded, 3.7 MB) | 40.2 MB | 10.8 MB |
     | Closed again (response structs kept, as in the QML) | 34.2 MB | 6.7 MB |

     - Decoded previews peaked at about 5.9 MB while scrolling a whole page.
     - Eight open/scroll/close cycles plateau at 34.6 MB closed.
     - No zombies, a constant fd count, and no idle timers. The only other thread is
       Pango's own fontconfig loader.
     - For reference, the Quickshell process measured 474 MB RSS (330 MB anonymous) at
       the same time.
     - Tradeoffs: about 1.3 MB of libjpeg and libwebp code is mapped (shared). Each
       preview download is a transient curl process. Preview files stay on disk until the
       next daemon run.
   - Deviations and approximations:
     - No bounce or shape-morph animations: the loading indicator leaps between
       shapes instead of morphing. Ripples and hover fades: done in Module 13.
     - The wheel flick is applied at once, not animated.
     - No text selection or copy in messages.
     - The cursor stops blinking after 10 s idle.
     - A tag click puts the cursor at the end.
     - Hyprland's `keyword cursor:no_warps` from the QML has no equivalent and is dropped.
     - Preview cache is separate from Quickshell's.
     - Text sits about 1 px lower than Qt. Pango's hinted metrics round the ascent (15
       vs Qt's 14.48 at 15 px). The cause is shared with the bar and host, so it is left
       as a cross-module follow-up (`CAIRO_HINT_METRICS_OFF`).
     - Ctrl+Shift+O is covered by the unit test. It could not be sent live: wtype
       Ctrl+Shift chords did not reach the surface.

   Verification: `ninja -C build` with zero warnings; `meson test -C build
   --print-errorlogs` passes (foundation, bar, sidebar, booru, anime). Compared against
   live QML screenshots: the empty tab, command suggestions, the controls row (within
   1–2 px), and the Gelbooru failure card.
6. **Converter container + AudioConverter. DONE.** Port of `Converter.qml`,
   `AudioConverter.qml` and `SelectionGroupButton`/`GroupButton` (the `dot-changes/` arch and
   gentoo copies and the live `ii/` files are identical). Sidebar tab 1 on the Module 3 host.
   - Reference: an isolated offscreen Quickshell instance with scratch XDG dirs, a stubbed
     `qs.services` and only the Converter component, which dumped the QML item tree. The
     live `qs` was not touched.
   - Layout (`src/sidebar/converter`), equal to the QML item tree at page heights 957, 958,
     959 and 1000:
     - Three fillHeight slots with zero implicit height, split evenly with fractional edges
       rounded. The Image and Video slots stay empty until Modules 7 and 8.
     - 1 px `colOutlineVariant` lines between the slots.
     - The AudioConverter column gives its spare height to each cell in proportion to the
       cell's preferred height, rounds the cell edges, and centres each item half-up.
     - `anchors.centerIn` rule: an odd integral size centres on `(size+1)/2`, and the
       offset is `qRound`ed.
     - Format buttons in a 2 px Flow: 33 px tall, padding 12/8, content height 17
       (`TextMetrics("Abc")`), cell widths rounded up. Radius is 16.5 when toggled or at a
       row end, 6 otherwise.
   - Shared text metrics, also used by Module 5:
     - `TextMeasurer::naturalWidth` and `lineHeight` use unhinted design metrics, as Qt
       does: 12 px lines are 15 (Pango's hinted 16 was off by one), and widths agree within
       0.05 px.
     - MaterialSymbol widths are one 26.6 unit under the em, as Qt reports them.
     - The loading indicator moved to `src/ui/loading` and is shared with the Anime tab.
   - Service (`src/services/audioconvert`): the QML root's state, which outlives the
     closed sidebar like the QML content does.
     - Created the first time the tab is shown. The lame check is a PATH lookup, and
       `ffmpeg -hide_banner -encoders` runs once as a child process.
     - Status: idle, hover, converting, done or error, with the QML messages. Done and
       error go back to idle after 3.5 s.
     - The queue converts files one at a time. Output is `<name>_converted.<ext>` next to
       the input. MP3 uses `bash -c 'ffmpeg … -f wav - | lame - "$1"'`; the other formats
       call ffmpeg directly.
     - Accepted extensions and URL decoding as in the QML.
   - `ChildProcess` (`src/bar/process`):
     - The child leads its own process group, with stdin and stderr on `/dev/null` and
       stdout optionally captured.
     - Its exit is watched through a pidfd in the poll loop: no SIGCHLD handler and no
       polling.
     - Terminating it, or destroying it, ends the whole group, including the ffmpeg and
       lame grandchildren.
   - FileDialog: `kdialog --getopenfilename --multiple --separate-output`, the same KDE
     dialog Qt shows with `QT_QPA_PLATFORMTHEME=kde`; `zenity` if kdialog is missing.
     - The name filter is in KDE's `patterns|label` form.
     - `fileDialogActive` follows the child, so the focus grab is released and an outside
       click does not close the sidebar.
     - A cancelled dialog changes nothing.
   - Drag and drop through `wl_data_device` (DropArea with `keys: ["text/uri-list"]`):
     - The offer is accepted with the copy action only over the drop zone.
     - On drop, the URI list is read through a pipe in the poll loop (256 KB cap), then
       the offer is finished.
     - A drag that arrives before the page's first frame creates the page.
   - IPC: `converter state`, `converter format FMT`, `converter drop URL…`, `converter
     dialog`.
   - Deviations from the QML:
     - **Drag over a running queue:** the QML lets a drag hover overwrite `dropStatus`, so
       the indicator falls to idle mid-queue and a drop could start a second converter
       that overwrites the first queue. Here the indicator comes back after the hover, and
       a drop while busy says "Already converting, please wait...".
     - **Encoder probes:** the QML runs `which lame` and the ffmpeg probe in parallel, so
       MP3 can disappear if ffmpeg finishes first. Here the lame check is done first.
     - **Quitting:** quitting ends the conversion's whole process group; Quickshell leaves
       ffmpeg orphaned.
     - **Animations:** button colours and radii are animated since Module 13; the
       other Behaviors are not. The pointing-hand cursor is still deferred (as in
       Module 3).
   - Verified live (scratch config and state):
     - Screenshots and pixel extents of the idle and converting states match the QML
       within 1 px; text still sits 1 px low, the known Module 5 follow-up.
     - Queue runs: a 2-file MP3 queue, OGG, OPUS and WAV, a broken file ("Failed:
       broken.mp3") and an unsupported file. A conversion kept running with the sidebar
       closed.
     - Group termination checked on quit.
     - kdialog opened from a drop-zone click. Typing into KDE's dialog with `wtype` was
       unreliable, so the accept path was driven by a scratch stub `kdialog` on PATH.
     - Drag and drop with a scratch Wayland drag source: hover state, `target
       text/uri-list`, drop, `dnd_finished`, conversion. Non-audio URIs are filtered out.
   - Memory (daemon RSS; the conversion runs as transient children):

     | State | RSS | Anonymous |
     |---|---|---|
     | Closed (fresh daemon, converter unused) | 32.7 MB | 5.2 MB |
     | Open on the Converter tab | 37.8 MB | 7.1 MB |
     | During a FLAC→MP3 conversion | 37.9 MB, plus bash 5.7 / ffmpeg 39.0 / lame 7.6 MB while it runs | 7.1 MB |
     | Sidebar closed after the conversion | 36.1 MB | 7.1 MB |
     | After 6 more open/close cycles | 36.3 MB | 7.3 MB |

     - The page is freed with the window. The service holds a few strings and no
       processes when idle.
     - No zombies and a constant fd count. Frames are drawn only while the indicator is
       visible.
     - The extra RSS after the first open is shared Pango and font maps (Material
       Symbols) plus the heap high-water mark.
     - Tradeoff: about 52 MB transient per running conversion (bash, ffmpeg, lame), the
       same processes the QML runs.

   Verification: `ninja -C build` with zero warnings; `meson test -C build
   --print-errorlogs` passes (foundation, bar, sidebar, booru, anime, converter).
7. **ImageConverter. DONE.** Port of `ImageConverter.qml` (the `dot-changes/` arch and
   gentoo copies and the live `ii/` file are identical), in the Converter tab's middle slot.
   - Reference: the isolated offscreen Quickshell instance from Module 6, now with the live
     `shell.qml` pragmas (Basic style, so the Slider is 45 px). It dumped the item tree for
     each mode and state (idle, loaded, done, converting, GIF selected, popup open). The
     live `qs` was not touched.
   - Layout (`src/sidebar/imageconv`), equal to the dumps within 0.1 px:
     - Modes Convert / Upscale / Resize. The buttons grow in proportion to their implicit
       widths (134/133/118), and the format Flow is reused from Module 6.
     - Convert: drop zone, "Convert to:" with 8 formats, and the Delay slider (Basic
       Slider, 12 px track, tooltip while pressed) when GIF is selected. Only this case
       overflows the slot: it scrolls with the wheel (Basic ScrollBar, fades after 650 ms).
     - Resize: the full-size picker before a file is loaded. Once loaded:
       - Stacked X / Y fields with "px" and Lock, then the Resize N images and Cancel
         buttons and the status row.
       - The preview on the right shows the target ratio stretched into the fitted box,
         and is recomputed on every commit.
       - Fields: a caret, cursor keys, Home/End, Backspace and Delete. Return or focus
         loss commits through the QML's `parseInt` rules, and Lock keeps the ratio.
     - Upscale: Model / Size / Format combos with their popup (Basic ComboBox and Popup
       geometry, 40 px items), the TTA switch, Upscale and Cancel, and the
       "W × H → W' × H'" info.
       - x4plus forces ×4.
       - The preview is clipped with radius 17 and gets a `colOutlineVariant` border.
     - Column spare-space rules are as in Module 6. Fill items water-fill (the upscale
       spacer and the status row).
   - Text metrics, shared with Modules 5 and 6: Qt's `implicitWidth` adds the last
     glyph's negative right bearing in whole pixels (`ceil(ink right) − round(advance)`).
     "px" is 17.22 and not 16.22. `TextMeasurer::naturalWidth` now does the same, and all
     earlier tests still pass.
   - Service (`src/services/imageconvert`): the QML root's state machine, outliving the
     closed sidebar like the QML content.
     - One `ChildProcess` per QML Process (converter, gifSplitter, pdfMaker, gifMaker,
       dimProbe, resizer, upscaler), with the QML's argv: `ffmpeg -y -i`, `convert` for
       PDF merge and GIF make (`-delay D -loop 0`), ffprobe `csv=p=0:s=x`, the
       `bash -c` ffmpeg scale, and
       `scripts/realesrgan/realesrgan-ncnn-vulkan -i -o -m -n -s -f -t 0 -j 1:2:2 [-x]`.
       - The Real-ESRGAN dir resolves to `$XDG_CONFIG_HOME/quickshell/ii/scripts/realesrgan`
         (Quickshell.shellPath). The probe is a stat/access check when Upscale is
         selected.
     - Mixed-drop queue ordering: GIFs dropped while a non-GIF format is selected are
       split first (each into a sibling `<name>/` folder as `<name>_%04d.<ext>`, with
       `-fps_mode vfr`). The non-GIF files are converted after them.
     - Frame format fallback: frames for WebP/AVIF/GIF/PDF are written as PNG, and the
       message starts with "Frames extracted as PNG —".
     - Messages, counters and the 3.5 s done/error reset match the QML.
   - `FileDialogProcess` (`src/services/filedialog`), split out of Module 6's audio service
     and shared by both: kdialog with the KDE filter form, or zenity.
   - Preview decode: JPEG and WebP (decoded scaled), and PNG up to 1 MP, are decoded in
     the daemon. Larger PNGs and BMP/TIFF/AVIF/GIF go through a short-lived `ffmpeg … -f
     image2pipe -c:v png -` child, read through the poll loop.
     - Only one surface is kept, sized to the on-screen box × scale, and it is freed with
       the page.
     - `malloc_trim` runs after each decode. Without it, one 1920×1080 PNG left the heap
       about 9 MB higher while the sidebar stayed open.
   - IPC: `imgconv state | mode M | format F | drop URL… | dialog | resize | cancel |
     upscale | upscale-cancel | lock | x N | y N | commit x|y | model M | scale N |
     uformat F | tta | delay N | popup N | focus x|y`.
   - Deviations from the QML (race guards and simplifications):
     - **Drops while busy and drag hover:** handled as in Module 6. A drop while busy
       says "Already converting, please wait..." and does not start a second queue
       that overwrites the first. A drag hover over a running job keeps the converting
       indicator.
     - **Double clicks:** Resize is ignored while a resize is already running. Upscale
       is ignored until a cancelled upscaler has actually exited, because the QML would
       start a second one whose exit would clobber the new state.
     - **`setsid`:** dropped from the GIF splitter, since `ChildProcess` already leads
       its own process group. Cancel and quit end the whole group, Real-ESRGAN included.
     - **Animations:** button colours and radii are animated since Module 13. None
       for the opacity Behaviors and popup enter/exit, and no drag-to-flick scrolling. The pointing-hand cursor is still
       deferred.
     - **Fields:** no text selection or clipboard paste. Tab moves between X and Y.
     - **GIF previews:** first frame only. The QML's AnimatedImage plays the GIF.
   - Verified live (scratch daemon with scratch XDG dirs. The live `qs` was not touched;
     its pid did not change):
     - Screenshots of convert idle, resize loaded, upscale with popup open, upscaling, and
       the scrolled GIF row look like the QML renders.
     - Convert queue (BMP/TIFF/PNG → WebP), GIF split (5 frames into `anim/`) followed by
       the queued WebP, PDF merge, GIF make with delay 35 (checked with `identify`).
     - AVIF failed with "Failed: sq.webp": this machine's ffmpeg cannot encode AVIF, and
       the QML runs the same command.
     - Resize: typed into the X field with the scratch sidebar holding keyboard focus,
       committed, locked, and ran 2 images (960×540 and 960×1440). Also 640 px via IPC.
     - Real-ESRGAN x4plus-anime: a 160×240 input became a 640×960 output. Cancel
       mid-run ("Cancelled") and quit mid-run both ended the upscaler.
     - File dialog via a scratch stub `kdialog` on PATH: argv and filter checked, the
       focus grab was released while it was open, and both picks were converted.
     - Drag and drop with the scratch drag source: hover, drop, `dnd_finished`. A `.txt`
       in the list was filtered out.
   - Memory (daemon RSS; the encoders run as transient children):

     | State | RSS | Anonymous |
     |---|---|---|
     | Closed (fresh daemon) | 34.8 MB | 6.1 MB |
     | Open on the Converter tab | 39.4 MB | 7.4 MB |
     | During a 3-file convert queue | 39.5 MB, plus ffmpeg (transient) | 7.4 MB |
     | Resize mode with a 1920×1080 preview | 40.1 MB | 7.6 MB |
     | During a Real-ESRGAN upscale | 41.6 MB, plus realesrgan-ncnn-vulkan ≈ 190–310 MB while it runs | 8.1 MB |
     | Sidebar closed afterwards | 38.3–39.6 MB | 7.6–7.9 MB |
     | After 6 more open/close cycles | 39.8 MB | 8.2 MB |

     - No zombies, and 9 fds when idle.
     - Tradeoff: the in-process decode of small images saves a subprocess per preview, at
       the cost of a bounded transient buffer that is trimmed right after. Real-ESRGAN's
       Vulkan footprint is the same process the QML runs, and it exists only during the
       upscale.

   Verification: `ninja -C build` with zero warnings; `meson test -C build
   --print-errorlogs` passes (foundation, bar, sidebar, booru, anime, converter, imageconv).
8. **VideoCompressor. DONE.** Port of `VideoCompressor.qml` (the `dot-changes/` arch and
   gentoo copies and the live `ii/` file are identical), in the Converter tab's last slot.
   - Reference: the same offscreen Quickshell instance as Modules 6 and 7. It dumped the
     item tree for idle, pass-1 spinner, pass-2 progress, error, and the open size editor.
     QtTest mouse events drove the Slider. A real encode was also run through the
     unmodified QML. The live `qs` was not touched.
   - Layout (`src/sidebar/videocomp`), equal to the dumps:
     - ColumnLayout (margins 4, spacing 8): the "MP4 · H.264 + AAC" label, the 100 px drop
       zone, "Target size:", then the XS slider (fillWidth, 341 px) beside a 60x24 size
       label or field.
     - Then "Preset:", and a Flow of Fast / Medium / Slow (76/104/80) on the left with
       Cancel (95, 50 % until converting) on the right.
     - Column spare-height rules are as in Module 6.
     - The drop zone has three content states: the icon, the 48 px loading indicator
       (pass 1), or the StyledProgressBar (`dropZone.width - 48` wide, 4 px gap and stop
       point) with "Compressing… NN%".
   - Shared widgets (`src/sidebar/convwidgets`), now used by all three converters:
     - SelectionGroupButton layout and drawing, with item opacity applied as one group.
     - The XS StyledSlider with its stop dots, and its tooltip.
     - The status-coloured drop zone.
     - The audio and image converters were moved onto them with no change in output;
       their tests pass unchanged.
   - Service (`src/services/videocompress`): the QML root's state, outliving the closed
     sidebar like the QML item. An encode keeps running, and Cancel still works through
     IPC, with the sidebar closed.
     - Probe: `ffprobe -v error -show_entries format=duration -of csv=p=0`, read with JS
       `parseFloat` rules.
     - Bitrate: `floor(MB·8192/duration − 128)`. Under 100 kbit/s the job stops with
       "Target size too small — this video needs at least N MB." (N from the QML formula,
       printed the way JS prints numbers).
     - Encode: the QML's `bash -c` two-pass libx264 command, byte for byte, with the
       `/tmp/vidcomp-passlog` pass log and `-progress pipe:1 -nostats` on pass 2. The
       output is `<name>_compressed.mp4`.
     - Queue messages are those of the QML: "Compressing d / t...", "Saved: …",
       "N videos compressed", "Failed: …", "Cancelled", "Could not read video duration.",
       "No supported video files dropped.".
     - A drop in the done state is refused with "Already converting, please wait...", as
       the QML does.
     - Size editor: Number() parsing as in JS (hex/octal/binary, exponents, Infinity),
       and the label uses `String(Math.round(x·100)/100)` with JS number formatting.
       Return, focus loss, Tab, another tab or closing the sidebar commit. Esc
       discards and is not passed on to the sidebar.
     - The sidebar-wide click-away overlay (Module 3's `editingCustomSize` region): any
       press in the sidebar while editing only commits, and the press goes no further.
     - Slider: reproduces Qt Quick Controls as measured with QtTest. The first press or
       drag drops the `value: targetSizeMB` binding for good. The handle and tooltip then
       show the pointer's value (step 1) while the target snaps to the nearest size
       option. A typed size no longer moves the handle (e.g. handle at 297, target 300).
   - `ChildProcess::onOutput` streams stdout as it arrives. The progress parser keeps
     only the unfinished line (4 KB cap); the QML's StdioCollector keeps the whole
     stream.
   - IPC: `vidconv state | drop URL… | dialog | preset P | slider POS | edit | text T |
     commit | escape | size N | cancel`. The help text now lists the converter commands.
   - Deviations from the QML:
     - **Progress:** the QML never shows it. `onDataChanged: root.parseProgress(converterStdout.text)`
       names an id that does not exist ("ReferenceError: converterStdout is not defined"
       in the reference log), so the spinner shows for the whole encode. Its formula also
       treats ffmpeg's `out_time_ms` as milliseconds, but the value is microseconds
       (4000000 for 4 s), so once fixed it would jump straight to 100 %. Here the
       intended "option A" works: `out_time_us` ÷ duration, with the bar and percentage
       during pass 2 and the spinner during pass 1. This is a one-line switch if the
       live behaviour is wanted.
     - **Race guards (as in Modules 6 and 7):**
       - A drag hover over a running encode returns to the converting indicator.
       - A drop while busy does not start a second probe.
       - The reset timer does not drop the indicator to idle mid-encode.
     - **`setsid`:** dropped, since `ChildProcess` leads its own group. Cancel and quit
       end bash and both ffmpeg passes, as the QML's `kill -TERM -- -pid` does.
     - **Animations:** button colours are animated since Module 13. None for opacity,
       the progress value, the slider's SmoothedAnimation and the handle width. The pointing-hand cursor is still
       deferred.
     - **Size field:** no selection or paste (as in Module 7).
   - Verified live (scratch daemon with scratch XDG dirs. The live `qs` was not touched;
     its pid did not change):
     - Screenshots of idle, pass 1, pass 2 at 49 %, the open editor and the drag hover
       look like the QML renders.
     - 12 s 720p clip at 10 MB: 10,347,170 bytes, the same file size the QML reference
       produced. A two-file queue from the dialog stub, and a drop.
     - Error paths: a broken file, and a 0.1 MB target ("at least 0.4 MB").
     - Real slider drag (value 297, target 300, tooltip). A Slow preset click reached
       the argv (`-preset veryslow`).
     - Typed 7.5 in the field with `wtype`. The overlay commit was clicked on the tab
       bar and the tab did not change. Esc discarded the edit, and a second Esc closed
       the sidebar.
     - Cancel mid-encode: no ffmpeg left. A partial output stays, as in the QML.
     - Quit mid-encode: ffmpeg gone.
     - Dialog: kdialog filter checked, focus grab released while it was open.
     - DnD: hover, drop and `dnd_finished`; the `.txt` was filtered out.
     - The `/tmp/vidcomp-passlog*` files left by these runs were removed.
   - Memory (daemon RSS; the encoders run as transient children):

     | State | RSS | Anonymous |
     |---|---|---|
     | Closed (fresh daemon) | 32.7 MB | 5.2 MB |
     | Open on the Converter tab | 39.4 MB | 7.6 MB |
     | During pass 1 (60 s 1080p) | 40.0 MB, plus bash and ffmpeg while it runs | 8.0 MB |
     | During pass 2 (12 s 720p, progress shown) | 39.5 MB, plus ffmpeg ≈ 300 MB while it runs | 7.6 MB |
     | Sidebar closed while encoding / after | 38.4 MB | 7.6 MB |
     | After 6 more open/close cycles | 38.5 MB | 7.7 MB |

     - No zombies and 9 fds when idle.
     - While pass 2 runs, a redraw happens only when ffmpeg reports progress (about
       twice a second); the spinner animates only during pass 1.
     - Tradeoff: x264's footprint is the same process the QML runs, and it exists only
       during the encode.

   Verification: `ninja -C build` with zero warnings; `meson test -C build
   --print-errorlogs` passes (foundation, bar, sidebar, booru, anime, converter,
   imageconv, videocomp).
9. **Overlay base + FloatingImage. DONE.** Port of `Overlay.qml`, `OverlayContent.qml`,
   `OverlayContext.qml`, `OverlayTaskbar.qml`, `OverlayBackground.qml`,
   `StyledOverlayWidget.qml` (+ `widgetCanvas/{AbstractWidget,AbstractOverlayWidget,
   WidgetCanvas}.qml`), `floatingImage/FloatingImage.qml` and
   `utils/ImageDownloaderProcess.qml`. The `dot-changes/` copies of `FloatingImage.qml`
   and `StyledOverlayWidget.qml` are identical to `ii/`.
   - **Scope (user decision):** the MangoHud FPS limiter (`fpsLimiter`) is left out.
     - Its taskbar button is not shown.
     - Its identifier and its `Persistent.states.overlay.fpsLimiter` entry are kept
       untouched: toggling another widget only filters or pushes that identifier.
     - The other five widgets are Module 9b.
   - **`src/overlay/overlay`** (Wayland-free; all coordinates are overlay coordinates):
     - Widgets follow `Persistent.states.overlay.open`, in list order. A pushed widget
       is drawn on top, and a widget being dragged is raised (`z: 2`).
     - A widget object exists only while visible (overlay open, or pinned) and is freed
       with its decoder and job otherwise.
     - **StyledOverlayWidget frame:** resizeMargin 8, padding 6, windowRounding 18,
       contentRadius 12.
       - Title RowLayout: symbol 20 (margins 6/4), elided title (15 px), the opacity
         Row (18 px symbol, 4 px gap, 90 px XS slider; shown only while open), then
         center, clickability (only when pinned and shown), keep and close.
       - TitlebarButtons are 30 px; toggled ones are filled, colSecondaryContainer.
       - Content has margins of padding when fancyBorders, with topMargin -1, and
         implicit size max(persistent, minimum).
       - While open: colLayer1Base fill (fancyBorders), the colOutlineVariant border and
         the rounded clip (the OpacityMask). While closed, the title bar is hidden (its
         height still counts) and clickthrough widgets fade to `clickthroughOpacity`,
         except the widgets that set `opacity: 1`.
     - **Input**, the QML handlers one by one:
       - The root MouseArea (left only) resizes from the 8 px margin ring. An edge-only
         press picks the other axis by the half it is in. The minimum size and the
         negative-direction origin limit apply.
       - The DragHandler (left/right) drags past Qt's 10 px threshold. It steals the
         grab from a title button, and it is disabled while closed.
       - savePosition runs on release, writing rounded x/y/width/height as integers.
       - RippleButtons click on release inside; the taskbar's altAction (requestCenter)
         runs on the right-button press.
       - The slider keeps its own grab. Its percent tooltip is drawn above the handle,
         and the part grows to make room for it.
       - A WidgetCanvas click closes the overlay, and so does a click on the taskbar
         background, which takes no input. Esc closes as well.
       - `center()` uses the QML formula, with Math.round half up.
     - **Taskbar:** padding 8, radius 23, 1 px colOutlineVariant border.
       - Six 44 px buttons (radius `23 - (60 - 44)/2` = 15).
       - Separator (10/10 margins), then `DateTime.time` (numbers font, 22 px, margins
         8/6).
       - Separator and battery (bolt or battery_android_full at 24 px filled, 18 px
         percentage, colError when low and not charging), shown only when a battery
         exists.
     - Keyboard: Exclusive while open; OnDemand while a pinned, non-clickthrough widget
       exists; otherwise None.
     - `mask`: the whole surface while open; the clickable widgets' contentItems
       otherwise.
     - Text metrics for layout are cached (64 entries), so layout on every pointer
       motion makes no Pango calls.
   - **FloatingImage** (`src/overlay/floatingimage`):
     - The ImageDownloaderProcess argv is used verbatim:
       `bash -c "mkdir -p …; [ -f F ] || curl -sSL URL [-H 'User-Agent: …'] -o F && file F"`,
       with shellSingleQuoteEscape and `networking.userAgent`. It is a short-lived job
       watched by pidfd; the `(\d+)\s*x\s*(\d+)` match in `file`'s output gives the size.
     - The URL target is `tempImages/md5(url)`, a download-once cache. A local path is
       trimmed, `~/` is expanded and `file://` stripped.
     - Config changes reload the image; a change to `scale` only applies while the size
       is unset (initSizeIfUnset).
     - contentOpacity is `Persistent…floatingImage.opacity` (via the slider).
     - The background is transparent while pinned.
     - Wheel zoom: `root.width/height × 1.1` (÷ on scroll down), clamped to
       [minimum, 0.95 × screen]. It uses the whole widget size, as the QML does.
     - AnimatedImage `sourceSize` = item size × dpr, which stretches frames to fill the
       item (measured in the QML reference); reproduced as is.
   - **GIF playback** (`src/ui/gif`, giflib): `GifStream` decodes frames from the file
     as they are shown, onto one source-size canvas.
     - Disposal none/background/previous, transparency and interlace are handled.
     - It loops by reopening the file.
     - Delays of 0 or 1 hundredths play at 100 ms.
     - Checked pixel-for-pixel against ImageMagick's coalesced frames on the user's
       228-frame GIF.
     - Other formats are decoded once at the displayed size (`decodeImageFile`).
   - **Host (`main.cpp`):**
     - The layer surface: namespace `quickshell:overlay`, overlay layer, every edge,
       exclusive zone -1, no output set. It is created while `open || pinned` and
       destroyed (with `malloc_trim`) otherwise.
     - The root surface carries only the scrim, as a 1x1 shm buffer stretched by
       `wp_viewport` (colScrim while open and `darkenScreen`, transparent otherwise).
     - The taskbar and each widget are desync subsurfaces with their own buffers, so a
       pinned widget costs its own area, not 8 MB of full-screen buffer.
     - While open, the subsurfaces take no input and the root takes everything. While
       closed, a clickable widget's subsurface gets its content region; pointer
       coordinates are offset by the subsurface position.
     - Animation frames repaint only the content area of a buffer whose surrounding
       frame is current, and damage just that area.
     - HyprlandFocusGrab: active after `elementMoveFast` (200 ms) once opened. When it
       is cleared, the overlay closes.
     - Directories.qml's startup `rm -rf tempImages` is reproduced. The directory is
       namespaced to `/tmp/codenamemeep/media/images`, like the other caches.
     - IPC: `overlay toggle|open|close|state|widget ID|center ID`.
   - **Deviations / deferred:**
     - No animation for the x/y Behaviors (center, release). The 1.08→1 opening zoom,
       scrim and taskbar fades and ripples: done in Module 13.
     - Cursor shapes (resize diagonals, open/closed hand) are deferred, as in earlier
       modules.
     - Title button hover tooltips ("Center", "Pin", …) were deferred; added in 9b.
     - The `overlayToggle` GlobalShortcut was deferred; Module 12 registers it. IPC
       `overlay toggle` works as before.
     - Pinned widgets show from daemon start. The QML only registers a pin once the
       Loader has run, so after a restart it shows pinned widgets only after the
       overlay was opened once.
   - Verified live (scratch daemon with scratch XDG dirs, never the live `qs`; pid 2537
     unchanged):
     - Geometry matches the offscreen QML item tree. FloatingImage: frame 340×232,
       content 1014,364 312×154, title 102 px wide. Crosshair-trait frame: 266×157.
     - Taskbar: the time reads "9:16 am" for `h:mm ap`.
     - Drag (left and right button), corner and edge resize, slider and tooltip, pin,
       clickability, title close, taskbar toggle (`fpsLimiter` kept), right-click
       center, wheel zoom open and closed, canvas click, Esc.
     - Pinned + closed: transparent background, no title, 50 % content opacity; input
       only on the content when clickable (OnDemand keyboard).
     - Remote download of the tenor GIF (4.7 MB, once) and the user's local 308×308 GIF.
   - Memory (daemon RSS, debug build; FloatingImage showing the user's 228-frame GIF):

     | State | RSS | Anonymous |
     |---|---|---|
     | Overlay closed (fresh daemon; nothing pinned, no surface) | 30.2 MB | 6.1 MB |
     | Open, FloatingImage playing | 33.7 MB | 7.3 MB |
     | Closed again | 32.5 MB | 6.9 MB |
     | Closed with FloatingImage pinned (playing) | 33.1 MB | 7.3 MB |
     | Unpinned, closed | 32.0 MB | 6.9 MB |
     | After 6 more open/close cycles | 32.3 MB | 7.1 MB |

     - Closed and unpinned: no surface, no widget objects, no timers, 0 CPU.
     - Tradeoff: GIF frames are decoded and scaled in software. A visible 25 fps
       308×308 GIF costs about 13 % of one core (release build), only while it is
       visible. Partial repaints cut that from 16 %.
     - Before the fixes, pointer motion over the open overlay re-laid out text; the
       layout cache and a sync() fix brought idle-open CPU to 0.

   Verification: `ninja -C build` with zero warnings (fresh `build-check` too);
   `meson test -C build --print-errorlogs` passes (foundation, bar, sidebar, booru,
   anime, converter, imageconv, videocomp, overlay).
9b. **Overlay widgets.** — DONE. `crosshair/{Crosshair,CrosshairContent}.qml`,
    `recorder/Recorder.qml`, `resources/Resources.qml`, `notes/{Notes,NotesContent}.qml`
    and `volumeMixer/VolumeMixer.qml` (with sidebarRight's `VolumeDialogContent` and
    `VolumeMixerEntry`). `fpsLimiter` is excluded (user decision); its `states.json`
    entry is kept untouched.
    - **Shared** (`src/overlay/util`):
      - StyledToolTip: text at pixelSize.smaller, padding 10/5 twice, 3 px above the
        anchor, kept 6 px inside the screen; colTooltip / colOnTooltip, radius
        verysmall.
      - SecondaryTabBar: 42 px; tabs (W − (n−1)) / n wide with spacing 1, background
        inset 3 at radius 17, a 22 px icon + 5 + text; the 3 px colPrimary indicator at
        idx·W/n + 8 and the 1 px colOutlineVariant line. Tabs switch on press; a wheel
        step moves to the next or previous tab.
      - The title buttons now show their tooltips ("Center", "Clickable when pinned",
        "Pin", "Close"), which Module 9 had deferred.
      - A widget can open a popup outside its frame (the combo box), drawn above the
        widget and taking input where it is. Widgets hear about presses elsewhere,
        which closes the popup or drops the notes editor's focus.
    - **Crosshair** (`src/overlay/crosshair`):
      - `crosshair.code` is parsed over defaultCode: ToInt32 ints, `"1"` bools, the
        colour as `#` plus 6 hex digits, then the unbind-axes fixups.
      - CrosshairContent is centred in the content. Rects: x = W/2 + offset − border +
        pixelCorrection, rotated 90° per index; drawn as dot, inner lines, outer lines.
      - Drawing is non-antialiased and pixel-snapped, as the QML.
      - Always clickthrough, fixed opacity, not resizable, no fancy borders.
      - Checked against the dump: dot 958,538 4×4, inner line 963,538 12×4 with border 1.
    - **Recorder** (`src/overlay/recorder`):
      - Four 66 px BigRecorderButtons (radius 33, colLayer3 / Hover / Active, 28 px
        icons) and the "Open recordings folder" button (202×36, padding 8/6).
      - The column is centred: 294×112 at +28,+9.
      - Commands: `qs -p <shell> ipc call region screenshot`, `bash -c "grim - | wl-copy"`,
        `qs -p <shell> ipc call region recordWithSound`,
        `<shell>/scripts/videos/record.sh --fullscreen --sound`, and
        `xdg-open file://<screenRecord.savePath>`. Each closes the overlay first.
      - The button names show as tooltips.
    - **Resources** (`src/overlay/resources`, `src/bar/system`):
      - CPU/RAM/Swap tabs; `tabIndex` is persisted.
      - Summary (margins 8, spacing 12): the percent in the numbers font at huge,
        `toFixed(1)`, then "of X" at smallie in colSubtext, 2 px below.
      - The Graph: radius small on colSecondaryContainer, colPrimary line (2 px) with a
        50 % fill, right-aligned over `resources.historyLength` points.
      - `ResourceHistory` is filled by the daemon's existing resource tick (no new timer).
        `maxCpuString` comes from cpufreq's `cpuinfo_max_freq` instead of running
        `lscpu`.
      - `jsToFixed` follows JS exactly (16.25 → "16.3", 1.005 → "1.00", NaN).
      - Fixed: CPU usage reads only the first 7 `/proc/stat` fields, as the QML regex
        does.
    - **Notes** (`src/overlay/notes`):
      - Loads and atomically saves `Directories.notesPath`
        (`~/.local/state/quickshell/user/notes.txt`, created if missing).
        Saving is debounced 500 ms; the status label shows "Saved    " / "Saving...".
      - TextArea: padding left 28, other sides 24.
        - Line spacing follows QFontMetrics: unhinted ascent and descent, each rounded
          (14 + 4, plus 1 leading = 19 px).
        - The width rule iterates as the QML does: max(placeholder + 52, widest
          wrapped line + 52). It never grows while editing.
      - Editing:
        - Keys: arrows, word moves, Home/End, Page Up/Down, Backspace/Delete (word
          with Ctrl), Enter, Tab, Ctrl+A/C/X/V, undo/redo (Ctrl+Z, Shift+Z, Y; merged,
          200 steps), Shift+Insert / Shift+Delete / Ctrl+Insert.
        - Mouse: click, double-click word, triple-click paragraph, drag selection.
        - Wheel: 255 px per notch.
        - Scroll bars: shown on hover or drag, hidden 650 ms later.
      - Copy buttons (content_copy → check for 700 ms) appear on `- ` bullet lines,
        except a line the caret or selection touches. Clicking one copies the bullet
        through `wl-copy`; paste reads the clipboard through the daemon.
    - **Volume mixer** (`src/overlay/volumemixer`, `src/overlay/appicons`):
      - Output/Input tabs (persisted `tabIndex`), page padding 12.
      - List: margins −22/−16/−23 with ListView margins 14/12/20; rows of 60 px with
        spacing 4.
      - Combo box: 40 px, bottom margin 6.
      - Entry:
        - A 36 px app icon. Muted: desaturated, 40 % opacity, with a 22 px
          volume_off / mic_off over it.
        - A click on the icon toggles mute; the tooltip reads "Click to mute" /
          "Click to unmute".
        - "app • media" at 15 px in colSubtext, elided.
        - The StyledSlider S (track 18, radius 6, handle 33), with the percent
          tooltip while dragging.
      - "No applications" placeholder: the Cookie7Sided MaterialShape (added to
        `src/ui/shapes`) with "widgets" at 56 px, and the title font at larger in
        m3outline.
      - StyledComboBox: colSecondaryContainer states; the arrow turns while open.
        Popup: 4 px below, padding 8, m3surfaceContainerHigh with shadow, 40 px items,
        spacing 2, at most 300 px tall.
      - Data comes from `pactl -f json list` + `pactl -f json info`:
        - When it runs: on open, and when the daemon's existing `pactl subscribe`
          stream reports a change (the same 50 ms debounce as the bar). Nothing runs
          while the widget is closed.
        - Names: Audio.appNodeDisplayName (application.name → node.description →
          node.name) and friendlyDeviceName (node.nick → description → "Unknown").
        - Monitor sources are left out (they are not Pipewire nodes).
      - Writes go through detached `pactl` commands:
        - `set-sink-input-volume` / `set-source-output-volume` with the raw value, once
          per percent step while dragging.
        - `set-*-mute` for the mute toggle.
        - `set-default-sink` / `set-default-source` from the combo box.
      - Icons, as AppSearch.guessIcon / iconExists / Quickshell.iconPath:
        - Lookup order: desktop entry by id, the rice's substitutions and regex
          substitutions, the exact / lowercase / reverse-domain / kebab / underscore
          guesses, then the heuristic lookup (StartupWMClass, name, id suffix).
        - Theme lookup follows the icon theme spec: kdeglobals' theme
          (breeze-plus-dark), its Inherits, hicolor, then pixmaps.
        - PNGs load through cairo. SVGs are rasterised once by a short-lived
          `rsvg-convert` into `/tmp/codenamemeep-icons`.
        - The resolver and the icon surfaces exist only while the widget does.
    - **Deviations:**
      - No animations: popup and placeholder fades, the combo arrow turn, the 150 ms
        desaturate, SwipeView slides, scroll easing. SwipeView pages change by tab or
        wheel, not by a horizontal drag.
      - guessIcon's Fuzzy steps (fuzzysort over desktop entries) are skipped. A stream
        that only they would match falls back to application-x-executable.
      - The combo popup clips past 300 px instead of scrolling.
      - Notes:
        - A pending save is flushed when the widget closes (the QML drops it).
        - The cursor blink stops after 10 s idle.
        - The clipboard goes through `wl-copy` and the daemon's paste reader.
      - The recorder's region actions call the rice's region selector over `qs -p`
        IPC, exactly as the QML does. They need the Quickshell instance until the
        selector is ported.
      - Pango measures text up to about 0.25 px wider than Qt per string. The
        recorder's folder button can come out 203 px instead of 202.
    - Verified (scratch daemon and the offscreen QML reference only; the live `qs`
      pid 2537 was never touched):
      - Frames match the QML: crosshair 266×157, recorder 378×193 (content 350×130),
        resources 378×263, notes 452×371, volume mixer 378×663.
      - Side-by-side crops against the reference: recorder, crosshair, resources, notes
        (line pitch 19), both volume mixer pages. The reference ran on the real
        Pipewire read-only, with Helium and the gsr streams.
      - Rendered offscreen: the muted state, the "No applications" placeholder and the
        open combo popup.
      - Input was tested in unit tests, not by clicking the desktop.
      - CPU: open with all five widgets, 10 ms per 5 s (the resource sample); closed,
        0.
    - Memory (daemon RSS, debug build; crosshair, recorder, resources, notes and the
      volume mixer with one live stream):

      | State | RSS | Anonymous |
      |---|---|---|
      | Overlay closed (fresh daemon, nothing pinned) | 30.7 MB | 6.1 MB |
      | Open, all five widgets | 38.1 MB | 8.6 MB |
      | Closed again | 34.7 MB | 7.8 MB |
      | After 6 more open/close cycles | 34.9 MB | 8.0 MB |

      - Closed: no surface, no widget objects, no icon resolver or icon surfaces, no
        notes layouts, no pactl calls.
      - The RSS kept after the first open is mostly shared font maps (Material
        Symbols, the title and numbers fonts) plus the glibc heap high-water mark. It
        stays flat over cycles.
      - Tradeoff: the mixer's pactl refresh is synchronous (about 10 ms). Reading it
        through a child job would need a second fd state machine; the call is rare and
        only runs while the mixer is open.

    Verification: `ninja -C build` with zero warnings (clean rebuild, `build-rel`
    too); `meson test -C build --print-errorlogs` passes 10 suites, including the new
    `overlay-widgets` (crosshair parse and rects, recorder layout and commands,
    resources layout / toFixed / history, notes bullets / save debounce / undo / flush,
    pactl parsing, mixer layout and input, icon theme lookup, Cookie7Sided).
10. **Night light + idle inhibitor.** — DONE. `services/Hyprsunset.qml` (the
    dot-changes kill/restart version), `services/Idle.qml` (the live config's mapped 1×1
    window), and `services/Brightness.qml` with the bar's left-side brightness scroll
    deferred from Module 2.
    - **Hyprsunset** (`src/services/nightlight`):
      - Inputs: `light.night.{automatic,from,to,colorTemperature}`.
        `from`/`to` are read as `Number(split(":")[i])`, so a NaN part counts as 0.
      - Startup follows the QML order: the clock's initial value, `load()` while Config
        is not ready (automatic off: `killall hyprsunset`), then the loaded config.
        `fetchProc` (`hyprctl hyprsunset temperature`) runs as a pidfd job:
        "Couldn't…" or empty means off, anything but `6500` means on.
      - Re-evaluated on every clock-minute change. inBetween is inclusive and wraps
        midnight. `onShouldBeOnChanged` and the first evaluation each call
        ensureState, so commands can repeat, as in the QML.
      - Manual override: `toggleTemperature` records the time. The override is
        dropped once the schedule's next `from` or `to` edge has passed.
        Changing `automatic` clears it and re-evaluates.
      - Commands (detached), verbatim:
        - On: `bash -c "pidof hyprsunset || hyprsunset"`, then
          `bash -c "hyprctl hyprsunset temperature N"`.
        - Off: `bash -c "killall hyprsunset 2>/dev/null"` (the auto-off fix).
        - Gamma: clamped to 25–100, then start + `hyprctl hyprsunset gamma G`.
        - A temperature change while on: `hyprctl hyprsunset temperature N`.
    - **Brightness** (`src/services/brightness`):
      - At startup and whenever the outputs change: `ddcutil detect --brief`, parsed
        in `\n\n` chunks (DRM connector without the card prefix, I2C bus). Then each
        monitor is initialised in turn, either with
        `ddcutil -b BUS getvcp 10 --brief` or with
        `sh -c 'echo "a b c $(brightnessctl g) $(brightnessctl m)"'`.
      - Writes:
        - DDC: `ddcutil -b BUS setvcp 10 max(floor(v·max),1)`, 300 ms after the last
          change.
        - Other monitors: `brightnessctl --class backlight s N% --quiet`, written
          at once (0 % is written as `1`).
        - One shared set process; a new run stops the previous one, like
          `Process.exec`.
      - increase/decrease act on Hyprland's focused monitor in 0.05 steps. While the
        gamma is below 100, increase raises the gamma first. At 0 %, or with no
        matching monitor, decrease lowers the gamma by 5.
      - Anti-flashbang (`light.antiFlashbang.enable` in dark mode; off in the user's
        config):
        - Hyprland `activewindowv2`/`windowtitlev2` events debounce 30 ms,
          `workspacev2` 500 ms.
        - Then `grim -o SCREEN - | magick … "%[fx:mean*100]"` per screen, and the
          fitted curve gives the multiplier.
        - The screenshot dir is namespaced to
          `/tmp/codenamemeep/brightness/antiflashbang`.
      - Every process is a short-lived pidfd job; nothing runs while idle.
    - **Idle** (`src/services/idle`, `main.cpp`):
      - Keep-awake defaults to on. On the same Hyprland instance it is restored from
        `states.json` `idle.inhibit`; after a Hyprland restart the default is
        written back.
      - `zwp_idle_inhibit_manager_v1` inhibitor on a mapped 1×1 transparent layer
        surface: top layer, namespace `quickshell`, anchored right+bottom, exclusive
        zone 0, no keyboard, empty input region.
      - Verified live: it sits at 1919,1079 on DP-2, identical to the live qs's
        inhibitor window.
    - **Bar:**
      - Left-side scroll (left side and left sidebar button regions): up increases
        and down decreases the brightness.
      - ScrollHint on both sides while the side is hovered. It is a column of three
        14 px colSubtext symbols (line pitch 17, spacing −5; 14×41, checked against
        the reference): `light_mode`, or `wb_twilight` while the gamma is below 100,
        and `volume_up` on the right.
    - **IPC:**
      - `brightness increment|decrement`, as in Brightness.qml's IpcHandler; plus
        `brightness state`.
      - Stand-ins for the right sidebar's quick toggles and night light dialog,
        which are not part of this port: `nightlight state|toggle|on|off|gamma N`
        and `idle state|toggle|on|off`.
    - **Deviations:**
      - The brightness/gamma OSD came with Module 16. `onMovedAway` →
        `osdBrightnessOpen` has no effect in the QML either.
      - The ScrollHint reveal animates since Module 13. Its 500 ms "Scroll to change …" tooltip
        waits with the other bar tooltips.
      - Non-DDC brightness skips the 200 ms Behavior animation and writes the
        final value once.
      - The value read at init is not written back (the QML writes the same value
        back once at startup).
      - The colorTemperature handler's `Hyprland.dispatch("hyprctl hyprsunset …")`
        is left out: it is not a dispatcher, and the execDetached next to it is
        kept.
      - Re-evaluation also runs when only the hour changes (a resume at the same
        minute past another hour). The QML only watches the minute.
      - Without `ddcutil`, monitors still initialise through brightnessctl. In the
        QML, a missing ddcutil never reaches the init chain.
      - A non-numeric init line is ignored rather than stored as NaN.
      - The inhibitor window exists only while inhibiting. QML keeps its window
        and toggles only the inhibitor.
      - The `brightnessIncrease/Decrease` GlobalShortcuts were deferred; Module 12
        registers them. The lock screen's `toggleInhibit(true)` waits for a lock
        screen port.
    - Verified live (scratch daemon with a scratch PATH of logging stand-ins for
      `hyprctl`, `killall`, `pidof`, `hyprsunset`, `ddcutil` and `brightnessctl`):
      - The real hyprsunset, monitor brightness and gamma were never touched, and
        the live `qs` (pid 2537) was not interacted with.
      - Logged sequences:
        - Startup: kill, fetch, detect, `getvcp`.
        - Two increments: one `setvcp 10 80` after the debounce.
        - Decrement to 0, then gamma 95 and 90; increments raise the gamma back
          to 100 first.
        - Toggle on/off; a temperature change while on.
        - `automatic` on with an all-day window (enable), then off (kill).
        - Idle off/on cycles (the surface is destroyed and mapped again;
          `idle.inhibit` is persisted).
      - The ScrollHint was rendered offscreen and compared with the QML reference.
    - Memory (daemon RSS, debug build, same scratch config):

      | State | RSS | Anonymous |
      |---|---|---|
      | Module 9b binary, idle | 29.8 MB | 6.07 MB |
      | Module 10, idle (keep-awake on: 1×1 surface + inhibitor) | 30.5 MB | 6.08 MB |
      | Night light on, brightness and gamma changed | 30.5 MB | 6.08 MB |
      | Keep-awake off (no surface) | 30.5 MB | 6.08 MB |
      | After 6 keep-awake on/off cycles | 30.5 MB | 6.08 MB |

      - The +0.7 MB is shared pages (the new code and protocol); anonymous memory
        grows by about 12 kB.
      - The inhibitor costs one 4-byte shm buffer.
      - No new threads, timers or polling: only the minute clock that already
        exists, the 300 ms DDC debounce, and the anti-flashbang debounce when
        enabled.
      - Idle CPU is unchanged.

    Verification: `ninja -C build` with zero warnings; `meson test -C build
    --print-errorlogs` passes 11 suites, including the new `lighting` (clock parsing,
    startup / automatic / manual-override / wrap schedules and their exact commands,
    gamma clamping, ddcutil detect and init parsing, DDC debounce, brightnessctl
    writes, the gamma hand-off, anti-flashbang scheduling and multiplier, idle
    persistence).
11. **SystemInfo + About + Gentoo.** — DONE. `services/SystemInfo.qml` and
    `modules/settings/About.qml` (the dot-changes arch and gentoo copies and the live
    `ii/` files are identical), inside a port of the Settings app window
    (`settings.qml`), which About only exists in. By the user's decision the window and
    all eight rail entries are ported now. Only the About page has a body: the other
    seven show the empty content pane. Interface comes in Module 23, the other six in
    Module 23b (the Bar page's Tray section comes early, in Module 20).
    - **SystemInfo** (`src/foundation/sysinfo`, read once at startup like the QML's
      1 ms Timer):
      - Fields: distroName (PRETTY_NAME, else NAME minus its first "Linux"), distroId,
        distroIcon (the ID switch plus the nyarch check), the five URLs, logo (LOGO,
        else distroIcon), username (`getpwuid(geteuid())` instead of a `whoami`
        process), desktopEnvironment and windowingSystem (from `XDG_CURRENT_DESKTOP`
        and `WAYLAND_DISPLAY`).
      - Quote-agnostic: values may be bare, `"double"` (with shell escapes) or
        `'single'` quoted. The user's Gentoo file uses single quotes.
      - The bar's distro icon now comes from this service: `parseOsReleaseId` and
        `distroIconName` moved here from `src/bar/system`.
      - `gentoo-symbolic.svg` in `assets/icons/` is the dot-changes file
        (byte-identical); the bar and About resolve icons from the project's
        `assets/icons/`.
    - **Settings window** (`src/settings/settings`, Wayland-free; the host is a
      `SettingsSurface` in `main.cpp`):
      - An `xdg_toplevel` titled "illogical-impulse Settings", so the user's Hyprland
        float rule matches. 1100×750, minimum 750×500. It exists only while open.
      - Title bar (`windows.showTitlebar` / `centerTitle`): "Settings" in the title
        font, and a 35 px close button that clicks on release.
      - Navigation rail, expanded while `width > 900` until the expand button breaks
        that binding:
        - Expand button (40 px, `menu_open`/`menu`, rotates to −180°), acts on press.
        - "Config file" FAB (56 px, radius 16, Revealer label). Left press opens
          `config.json` with `xdg-open`. Right press copies the path with `wl-copy`
          and shows `check`/"Path copied" for 1.5 s. Tooltip while hovered.
        - Eight 56 px page buttons (`toast` rotated 180°), selected on press. The
          moving colSecondaryContainer highlight (expressiveFastSpatial, 350 ms). The
          toggled button has no background of its own (`showToggledHighlight:
          false`); its symbol is filled and DemiBold.
      - Content pane: m3surfaceContainerLow, radius `windowRounding − 8`. Page switch:
        100 ms fade out, swap (the old page is destroyed), 200 ms fade in while
        sliding up 20 px. A switch during a switch completes the first, like
        `switchAnim.complete()`.
      - Keys: Ctrl+PageDown/PageUp (clamped) and Ctrl+Tab (wraps), with
        `modifiers === ControlModifier` semantics, so Shift blocks them.
      - Animations are Tweens on the steady clock (`src/ui/anim`, QEasingCurve
        BezierSpline). They draw only while running, paced by frame callbacks.
    - **About page** (`src/settings/about`), a ContentPage (600 px centred column,
      20 px top margin, 100 px bottom padding, wheel scrolling and StyledScrollBar):
      - "Distro": `assets/icons/<logo>.svg` at 80 px, distroName (22 px), homeUrl as a
        Markdown link. Documentation, Help & Support, Report a Bug and Privacy Policy
        buttons open the os-release URLs (none for an empty URL).
      - "Dotfiles": `Quickshell.iconPath("illogical-impulse")`, the rice's links.
      - Link colour: the Qt palette's Link role from kdeglobals
        `[Colors:View] ForegroundLink` (the user's `#8fc9fc`; Breeze `#2980b9` when
        absent).
      - Logos are rasterised with `rsvg-convert` into the shared icon cache, decoded at
        the drawn scale, and freed with the page.
      - The icon resolver gained the freedesktop fallback lookup in the icon base
        directories (`~/.icons`, `$XDG_DATA_DIRS/icons`) before `pixmaps`. That is
        where `illogical-impulse.svg` lives; the volume mixer benefits too.
    - Geometry checked against an offscreen dump of the qs Settings app (1100×750 on
      About, 850×500 collapsed on Bar): title, close and expand buttons, FAB, tab
      symbols and labels in both rail states, the highlight, the content pane, and
      every About element. Qt quirks reproduced:
      - Button contentItem height is the button minus the Basic style's 6 px padding.
      - Section titles draw at wght 450: `font.weight: Medium` loses to StyledText's
        variableAxes.
      - Markdown text is 1 px taller than plain text.
    - **IPC:** `settings open [PAGE]` stands in for `qs -p settings.qml` (PAGE is a rail
      key such as `about`, or an index). Also `settings page PAGE`,
      `settings toggle|close|state`, and `sysinfo`.
    - **Deviations:**
      - Hover and press colours changed at once; animated since Module 13.
      - The rail's expand/collapse runs every transition on one elementMoveFast
        progress. The QML's itemBackground width uses elementMove.
      - No Flickable mouse-drag flicking, no keyboard focus chain (Tab between
        controls), and no pointer cursor shapes.
      - The window's app id is `codenamemeep`; qs used `org.quickshell`. The float
        rule matches the title, which is unchanged.
    - Verified live with a scratch daemon (bar disabled through `bar.screenList`).
      It was launched with `hl.dsp.exec_cmd(…, { workspace = "98 silent" })`, so the
      window mapped on a hidden workspace (floating, 1100×750) and focus stayed in
      the user's browser. Page switches, 18 open/close cycles, no log output. The live
      `qs` (pid 2537) was not touched.
    - Memory (daemon RSS, debug build, scratch config with no bar):

      | State | RSS | Anonymous |
      |---|---|---|
      | Module 10 binary, idle | 12.5 MB | 1.34 MB |
      | Module 11, idle before opening | 12.8 MB | 1.34 MB |
      | Settings open on About | 36.7 MB | 7.92 MB |
      | Open on an empty page | 36.7 MB | 7.92 MB |
      | Closed | 33.2 MB | 7.63 MB |
      | Closed after 10 more open/close cycles | 33.4 MB | 7.85 MB |

      - The +0.3 MB at idle is the larger binary's mapped code; anonymous memory is
        identical.
      - With the bar disabled, nothing had drawn text before the window opened, so
        about 20 MB of the open/closed numbers is the one-time font stack load
        (fontconfig, Pango, the mapped fonts). The bar pays that at startup in
        normal use; earlier modules measured it in their ~30 MB baselines.
      - While open, the window costs about 3.5 MB: one 1100×750 shm buffer and the
        page. It is returned on close.
      - The second thread, `[pango] fontcon`, is Pango's fontconfig loader. It
        starts at the first text layout, which the bar always does, so it is not
        new.
      - CPU: 0 ticks over 5 s while open and idle, and 0 while closed.

    Verification: `ninja -C build` (clean) with zero warnings; `meson test -C build
    --print-errorlogs` passes 12 suites, including the new `settings` suite:
    os-release parsing (quotes, escapes, fallbacks, icon mapping, session), page
    lookup, expanded and collapsed geometry against the reference, About geometry,
    page-switch timing, keys, FAB/close/expand actions, About buttons and links,
    scrolling at the minimum size, and a render.
### Daily-driver roadmap (audit of 2026-12-21)

The user now runs codenamemeep in place of `qs`. These modules close the gaps that
audit found, in order. The order puts reachability first (keybinds), then what is
visible all day (wallpaper, notifications, media, OSD), then the larger panels.

Every module below follows the memory rule:
- Surfaces are created on demand and destroyed with their buffers when hidden.
- Caches are bounded, and decoded images are freed as soon as they leave the screen.
- All I/O (Wayland, D-Bus, child processes, inotify, timers) is an fd or a deadline in
  the single `poll()` loop: no threads, no polling loops.
- No AI/Gemini/Translator paths. `regionSearch` (Google Lens) and `screenTranslate`
  stay out.
- Each module ends as the others did: offscreen QML reference first, verify, update
  this file, commit locally, stop for review.

Audit findings that several modules rely on:
- **Hyprland** (0.57, Lua config, read-only):
  - Shell binds are `hl.dsp.global("quickshell:NAME")`, delivered through the
    `hyprland-global-shortcuts-v1` protocol (in `/usr/share/hyprland-protocols`). If
    the daemon registers the same `quickshell:NAME` shortcuts, the existing binds
    work unchanged.
  - The fallback binds are `exec_cmd(qsIsAlive .. " || …")` with
    `qsIsAlive = "qs -c ii ipc call TEST_ALIVE"`. With `qs` gone, they always run
    their fallback.
  - `hl.unbind(key)` exists, so a drop-in file can replace a bind.
  - `hyprctl dispatch` takes Lua expressions (`hl.dsp.…`); the legacy
    `dispatch global x:y` form fails.
- **The Super-key bug:** `keybinds.lua` binds `SUPER + SUPER_L/R` (a *press* bind) to
  `qsIsAlive .. " || pkill fuzzel || fuzzel"`. With `qs` dead, fuzzel launches the
  moment Super goes down, before any combo. The `quickshell:searchToggleRelease`
  release bind and the dot-changes `input.keyboard.key` interrupt hook
  (`quickshell:searchToggleReleaseInterrupt`) are the intended path, and nothing
  answers them now.
- **Autostart** (`execs.lua`): `qs -c $qsConfig`. Both `wl-paste --watch` cliphist
  hooks end in `qs … ipc call cliphistService update`; that fails harmlessly after
  `cliphist store`. `settingsApp` (`Super+I`) runs `qs -p …/settings.qml`.
- **Lock:** hypridle's `lock_cmd` is
  `hyprctl dispatch global quickshell:lock & pidof qs quickshell hyprlock || hyprlock`.
  Without `qs`, hyprlock locks, so the daemon must not register `lock` until a lock
  screen is ported.
- **D-Bus:**
  - sd-bus is available on both distros: libelogind 257 here
    (`-I/usr/include/elogind`, `#include <systemd/sd-bus.h>`), libsystemd on Arch.
    It is fd-based (`sd_bus_get_fd`, `sd_bus_get_events`, `sd_bus_get_timeout`), so
    it fits `poll()` with no thread. libdbus-1, GIO and sdbus-c++ are also installed
    but not needed.
  - `org.freedesktop.Notifications` is owned by **swaync**, D-Bus-activated
    (`/usr/share/dbus-1/services/org.erikreider.swaync.service`) when nobody holds the
    name. That is the unstyled popup the user sees.
  - `org.kde.StatusNotifierWatcher` was owned by `qs` (the tray; not in this roadmap).
  - The browser exposes `org.mpris.MediaPlayer2.chromium.instance*`;
    `org.mpris.MediaPlayer2.playerctld` is activatable.
- **qs dependencies inside codenamemeep:**
  - `qs -p … ipc call region screenshot` from the bar's screenshot util button
    (`main.cpp` `runUtilButton`) and from the recorder widget (`recorder.cpp`, cases 0
    and 2: screenshot and record-with-sound).
  - Rice scripts it borrows: `scripts/videos/record.sh`, `scripts/colors/switchwall.sh`,
    and `scripts/realesrgan/realesrgan-ncnn-vulkan` (with `models/`, currently
    present).

12. **Global shortcuts, keybind snippet and the Super-key fix.** DONE. Everything
    already ported is now reachable from the keyboard.
    - `src/services/shortcuts.{h,cpp}` (pure, unit tested) and main.cpp:
      - Binds `hyprland_global_shortcuts_manager_v1` (protocol from
        hyprland-protocols) and registers 15 `quickshell:NAME` shortcuts with the QML
        descriptions. Each maps its pressed/released events to the IPC command
        that already implements the QML handler, so a bind and
        `codenamemeep <command>` behave identically:
        - `barToggle|Open|Close` and `sidebarLeftToggle|Open|Close`
        - `sidebarLeftToggleDetach`, `overlayToggle`
        - `workspaceNumber`: press is `bar superdown`, release is `bar superup`
          (the IPC stand-in is now driven by the real key).
        - `brightnessIncrease|Decrease`
        - `settingsToggle` opens the Module 11 window. The rice never handled it, but
          the dot-changes Super+Escape bind dispatches it, so that bind now works.
        - `searchToggle`, `searchToggleRelease`, `searchToggleReleaseInterrupt`
      - Later modules register theirs (sidebarRight, mediaControls, osdVolume,
        region*).
      - Never registered: `lock`, `lockFocus` (hyprlock fallback), AI/translator
        shortcuts.
    - Conflict safety. Registering a taken `app_id:id` is a protocol error that
      ends the client's Wayland connection, so:
      - Before registering, the daemon reads the taken names from Hyprland's socket
        (`j/globalshortcuts`, no process spawned) and skips them, logging each.
        If that reply isn't a JSON array, it registers nothing (and says so).
      - While any live `qs`/`quickshell` process exists (a `/proc` comm scan,
        zombies skipped, at most 8), it registers nothing. It holds a pidfd per
        process in `poll()` and re-checks once the last one exits. So a qs
        registering after us can never hit the error. Running qs is never
        signalled or touched.
      - Registration happens 1.5 s after startup and 1.5 s after the last qs
        exits. That catches a qs started alongside the daemon (both in
        `hyprland.start`) or restarted by Ctrl+Super+R.
      - Limitation: starting qs by hand *while* the daemon holds the names still
        makes that qs hit the error. Run one shell at a time.
    - Super tap, as Overview.qml/GlobalStates (`SuperTapState`):
      - `searchToggleRelease` press arms; its release toggles the search unless
        `searchToggleReleaseInterrupt` (the dot-changes key/mouse/scroll hook)
        disarmed it, in which case the release only re-arms.
      - The overview isn't ported, so "toggle search" runs the rice's fallback,
        `pkill fuzzel || fuzzel`. Override with `$CODENAMEMEEP_LAUNCHER`.
    - IPC:
      - `shortcuts state`: app id, status, launcher, armed flag, registered,
        taken, waited-for pids.
      - `shortcuts register`: retry now; no duplicates.
      - `shortcuts press|release NAME`: runs a handler exactly as the compositor
        event would, which tests the release path `hyprctl dispatch` can't send.
      - `$CODENAMEMEEP_SHORTCUT_APPID` changes the app id, used to test with
        `cnmtest` next to a running qs.
    - `docs/hyprland/codenamemeep.lua`: a drop-in, opt-in file. Copy it to
      `custom/` and add `require("custom.codenamemeep")` at the end of
      `custom/keybinds.lua`. The live config was not edited.
      - Super fix: `hl.unbind("SUPER + SUPER_L/R")`, then rebind only the
        `searchToggleRelease` global. This drops the `qsIsAlive || pkill fuzzel || fuzzel`
        *press* exec, which opened fuzzel as soon as Super went down once qs was
        dead.
      - Every `qsIsAlive || fallback` bind is rebuilt as global plus
        `hyprctl -j globalshortcuts | grep -q '"quickshell:NAME"' || { fallback; }`.
        The fallback runs only when no client handles that shortcut, so the
        unported features keep working and the fallback retires itself when a
        module registers the name. Covered: session/wlogout,
        switchwall, clipboard, emoji, hyprshot, Lens, OCR, record.sh.
        - The braces also fix an upstream precedence bug: the OCR fallback's
          `&& tesseract` ran even when the shell handled the key.
      - Brightness keys: `codenamemeep brightness increment|decrement ||
        brightnessctl`.
      - Super+I: `codenamemeep settings open || $settingsApp`.
      - Ctrl+Super+R restarts codenamemeep. Hyprland start runs `codenamemeep`
        (`CNM` variable for a full path).
      - A status table of all 48 `quickshell:*` shortcuts in the rice: 15 ported,
        12 planned with their module, 21 not planned with their fallback.
      - Documented but not changeable from a drop-in:
        - `hyprland/execs.lua` still autostarts `qs -c $qsConfig`. The daemon then
          waits, so they never collide. Commenting that line out is the user's call.
        - The cliphist hooks' trailing `qs ipc call` fails harmlessly after
          `cliphist store`.
        - hypridle's lock falls back to hyprlock.
    - Verification:
      - Build: 0 warnings (clean rebuild). 13 suites pass; new `shortcuts` covers:
        - the table and handler mapping, and names that must stay unregistered
        - parsing and conflict planning, including the retry case
        - the tap, interrupt and re-arm sequences
        - the `/proc` scan (self, prefix names, zombies, bound)
        - the env overrides
        - that every registered name is marked ported in the snippet, and that its
          code (not comments) never runs `qs`/TEST_ALIVE
      - Snippet:
        - `luac -p`.
        - `Hyprland --verify-config` on a scratch copy of the user's keybind files
          plus the snippet: "config ok". A negative control proved it reports bad
          dispatchers.
        - A nested Hyprland on that scratch config, opened silently on workspace
          98 and killed after reading `hyprctl binds -j`. The Super pair became
          one global each; the four `SUPER_L/R` workspaceNumber binds survived;
          every rewritten key has exactly one global and one exec; no `qs` binds
          remain.
        - The 13 generated shell commands, extracted with a Lua stub of `hl`, pass
          `sh -n`.
        - The `grep` predicate returns 0 for a qs-held name and 1 for an unknown
          one.
      - Live, scratch daemon with the bar disabled; the user's qs (pid 416889) was
        never signalled:
        - Default app id with qs running: status "waiting for qs to exit", nothing
          registered, Hyprland's list unchanged.
        - App id `cnmtest`: 15 names registered and visible in Hyprland.
          `hyprctl dispatch hl.dsp.global("cnmtest:barToggle")` flipped `barOpen`
          both ways; `workspaceNumber` set superHeld.
        - With a logging launcher: tap 1 launch; Super+key 0; Super+2 keys 0;
          tap again; `searchToggle`; 3 in total.
        - On quit every `cnmtest:` name was freed.
        - In a private PID namespace (`unshare -Urpf --mount-proc`) with a fake
          `qs`: wait, then pidfd exit, then the 1.5 s grace, then registration
          against the real list, skipping the 14 names the real qs holds.
          `settingsToggle` registered, no protocol error, freed on quit. This run
          found the zombie bug fixed above.
    - Memory (scratch daemon, bar disabled, as in Module 11):

      | State | RSS | Anonymous |
      |---|---|---|
      | Module 11 idle | 12.8 MB | 1.34 MB |
      | Module 12 idle, waiting for qs | 12.9 MB | 1.34 MB |
      | Module 12 idle, 15 shortcuts registered | 13.3 MB | 1.35 MB |

      - That's 8 KB of anonymous memory for 15 proxies, plus code pages touched
        by the test dispatches.
      - 0 CPU ticks over 5 s idle, 1 thread.
      - New fds only while waiting for qs (one pidfd each, at most 8); none once
        registered. No timers except the one-shot grace deadline.
13. **Animation core and first retrofits.** DONE.
    - **Core** (`src/ui/anim`, new `src/ui/effects`):
      - `Tween` gained Qt's OutSine and InOutQuad next to BezierSpline.
        `TabIndexPair` is AnimatedTabIndexPair.qml.
      - `Effects` holds a window's hover fades and ripples, keyed per control. An
        entry exists only while its control is drawn and away from rest, so the
        store is bounded by what is on screen.
      - Each draw takes `now` once and asks for another frame only if something
        still runs then. No timer: the pace is `wl_surface_frame`. The settings
        window's 16 ms poll timeout is gone too.
    - **Curves and durations, from the QML:**

      | What | QML | Value |
      |---|---|---|
      | Workspace active and hover pills, tab indicators | AnimatedTabIndexPair | 100/300 ms OutSine |
      | Occupied pills, special-workspace dimming | elementMoveSmall | 350 ms |
      | Special pill length, ScrollHint reveal | elementMoveEnter | 400 ms |
      | Anime ↔ Converter | SwipeView, spacing 10 | 250 ms InOutQuad |
      | Sidebar `extend` width | elementMove | 500 ms |
      | Button colour and radius, tab icon fill | elementMoveFast | 200 ms |
      | Ripple | RippleButton.qml | 1200 ms out, 2400 ms fade, standardDecel |
      | Overlay opening zoom 1.08→1 | elementMoveEnter | 400 ms |
      | Overlay scrim and taskbar | elementMoveFast | 200 ms |

      - This entry used to say `elementMoveFast` for the active pill; the source
        says OutSine. The SwipeView curve was checked against an offscreen Qt
        SwipeView (61.60 px at 64 ms of 470).
    - **Sidebar and bar open/close:** the QML has no slide of its own. Hyprland's
      layer rules slide `quickshell:sidebarLeft` and `quickshell:bar`, and the
      daemon uses those namespaces, so it gets the same slide. A second one here
      would double it. `quickshell:overlay` is `no_anim`: its zoom and fade are ours.
    - **No off-screen surfaces:** both sidebar pages are drawn clipped into the
      one buffer while sliding. The overlay zoom is a temporary `wp_viewport` per
      part, with no redraw per step.
    - **Fixed while testing:** after the zoom, Hyprland left a strip of the scaled
      edge beside a part (8 of 10 opens). Parts now repaint once when the viewport
      goes (0 of 10).
    - **Deviations:**
      - Not animated yet: GroupButton's click bounce, ScrollToBottom, the bar's
        muted-icon Revealers, popup fades and the combo arrow, overlay x/y
        Behaviors, the converters' preview, progress and slider Behaviors.
      - The special workspace's blur is only an opacity change (a real blur since Module 18).
      - The icon FILL axis crossfades outline and filled glyphs instead of making
        a font instance per step.
      - A press shorter than one frame may show no ripple.
    - **Tests:** new `anim` suite: curves, `Effects` bounds, sidebar motion, and a
      bar whose settled frame is byte-identical to a still one. 14 suites pass.
    - **Live** (nested Hyprland on a headless 60 Hz output, `WAYLAND_DEBUG`): 20
      frame requests for a workspace switch, 13 for a hover, 1 every 2 s idle with the
      bar (resource readings), as before.
    - **Memory** (debug build, kB):

      | State | RSS | Anonymous |
      |---|---|---|
      | Idle, bar disabled, nothing opened | 13,116 | 1,344 |
      | Idle, bar shown, sidebar opened once | 32,840 | 7,188 |
      | Animating (workspace switches and hover) | 32,840 | 7,992 |
      | Idle again, after 25 and after 100 transitions | 32,840 | 7,188 |
      | Module 12, same script, idle before / after 100 | 32,872 / 32,740 | 7,304 / 7,172 |

      - Sidebar: 7,852 anonymous after 8 page slides, 7,868 after 50 and after 6
        width changes; 7,312 once closed.
      - CPU at rest: 0 ticks in 5 s with the bar disabled, also after the overlay
        or sidebar closed; 1–2 ticks with the bar (its resource readings).
    - **CPU while animating:** every frame repaints the whole bar, about 4.4 ms at
      1920 px (release build; mostly Cairo and Pango). 100 workspace+hover changes
      cost 3.9 s of CPU, against 1.3 s in Module 12 (debug build), which drew one
      frame each. A higher refresh rate costs more. Follow-up: repaint only the
      moving section.
14. **Wallpaper.** DONE. `modules/ii/background/Background.qml` + `StyledImage.qml`.
    - **Surface:** one per output, `quickshell:background`, Bottom layer, all
      edges, exclusive zone -1, no input. It exists only while there is a picture.
    - **Picture** (`src/services/wallpaper`):
      - `background.wallpaperPath`, scaled to cover and centred, times
        `parallax.workspaceZoom`. EXIF orientation is ignored, as in the QML.
      - A video shows nothing: the QML's image has opacity 0 then, and mpvpaper
        shows below. (This entry used to say the thumbnail is drawn.)
      - Missing or unreadable file: fades out, and the surface goes.
    - **Decoding** (`src/ui/cover`): a helper process (`/proc/self/exe
      --decode-wallpaper`) scales row by row into a memfd of the output's native
      size. JPEG, PNG and WebP natively; other formats through `magick`.
      - No full-size bitmap, except for interlaced PNG and libwebp's own buffers;
        those end with the helper. Peak 19–28 MB, 24–232 ms (release build,
        1920×1080 target; the slowest is a 21 MB PNG).
      - The daemon never maps the pixels. It drops the buffer as soon as the
        compositor releases it, so the only copy is the compositor's texture.
    - **Fade:** elementMoveEnter (400 ms). The old picture fades while the new one
      loads, then the new one fades in from there, as measured in Qt.
      `wp_alpha_modifier_v1` does it, paced by frame callbacks, with no repaint.
      Hyprland needs damage on each step, or it stops answering the callbacks.
    - **hideWhenFullscreen:** alpha 0 while the output's active workspace has a
      fullscreen window. The QML unmaps the window; that would need a new decode here.
    - **Switching:** `config.json` was not watched before, despite what this entry
      said. `src/foundation/watch` is one inotify fd in `poll()` for `config.json`
      (50 ms delay) and `colors.json` (100 ms), so a `switchwall.sh` run updates
      picture and colours, and any outside config edit applies live. A broken
      config file leaves the current values alone.
    - IPC: `wallpaper state`.
    - **Deviations / follow-ups** (all off in the user's config):
      - No workspace/sidebar parallax movement, clock or weather widgets, or lock
        blur.
      - Work safety's wallpaper hiding is **not** implemented (it needs the
        network name). `workSafety.enable.wallpaper` has no effect yet.
      - AVIF needs an ImageMagick with AVIF support (this machine's has none).
      - Without `wp_alpha_modifier_v1`: no fade and no hiding.
    - **Tests:** new `wallpaper` suite (15 suites pass). Live in a nested Hyprland:
      all formats, scale 1.5 and 2, rotation, fullscreen, monitor added and removed
      (also while loading). The result matches Qt's render without any shift.
    - **Memory** (debug build, bar disabled, kB):

      | State | RSS | Anonymous |
      |---|---|---|
      | No wallpaper | 13,184 | 1,340 |
      | With wallpaper (1920×1080) | 13,188 | 1,344 |
      | After 1 switch | 13,188 | 1,344 |
      | After 19 switches, then 16 rapid ones | 13,192 | 1,348 |

      - 0–1 CPU ticks per 5 s idle, 1 thread, no helper or memfd left over.
      - The compositor holds the texture (about 8 MB per 1920×1080 output).
15. **D-Bus core and MPRIS** (`services/MprisController.qml`, `modules/ii/bar/Media.qml`). **Done.**
    - `src/services/dbus`: one sd-bus user-bus connection (Meson: `libelogind`, else
      `libsystemd`), opened with the first bar or `mpris` command. Its fd, events and
      timeout are in the main `poll()`. No thread, no polling.
      - Calls never auto-start a service, so `playerctld` is not launched by us.
      - If the bus goes away, the players are dropped and the daemon runs on. It does
        not reconnect.
    - `src/services/mpris`: three match rules (`NameOwnerChanged` for the
      `org.mpris.MediaPlayer2` names, `PropertiesChanged`, `Seeked`).
      - Active player as in MprisController: the last one whose state changed, else
        the first. `isRealPlayer` and `media.filterDuplicatePlayers` only filter the
        list for the popup (15b), as in the QML; `mpris state` marks the duplicates.
      - **Position is not polled.** This entry used to say it was read at
        `resources.updateInterval`; Quickshell only computes it locally. It is asked
        for on a state change, again 100 ms later, and on a new track; `Seeked` sets
        it. The bar's resource refresh (same interval) moves the circle.
    - Bar Media widget: cleaned title • artist, circular progress with
      `pause`/`music_note`. Middle click plays or pauses, Back goes to the previous
      track, Forward or Right to the next, Left toggles the popup (15b).
    - Swap is forced visible only without a player; CPU also when the title is empty.
    - Centred text that is cut off is now really centred, as in Qt (`drawText`, so
      this applies everywhere).
    - IPC: `mpris playPause|previous|next|pauseAll|state`.
    - **Deviations:**
      - Long titles can be cut one letter earlier than in Qt (Pango rounds glyph widths).
      - CJK text uses Pango's fallback font, which can differ from Qt's (all modules).
      - HTML tags in a title are shown as text; Qt would interpret them.
      - Resources appear and disappear without the QML's slide.
    - **Tests:** new `mpris` suite on a private `dbus-daemon` with mock players (16
      suites pass). Live in a nested Hyprland against the QML widget with the same
      mock player: same texts and same active player in all 11 steps. All five mouse
      buttons and the IPC commands checked.
    - **Memory** (debug build, bar shown, median of 4 runs, kB; runs vary by up to
      about 1,000):

      | State | RSS | Anonymous |
      |---|---|---|
      | Before (Module 14) | 33,978 | 6,878 |
      | No player | 35,058 | 6,936 |
      | Playing | 35,108 | 6,836 |
      | Player closed | 35,108 | 6,836 |

      - The extra RSS is mostly shared library pages; private memory grew by
        about 0.2 MB.
      - 0 D-Bus reads in 6 s of playback; 1–3 CPU ticks per 6 s, as before.
      - Strings are cut at 1,024 bytes, at most 32 players, no art URLs kept.
15b. **Media controls popup** (`modules/ii/mediaControls/{MediaControls,PlayerControl}.qml`). **Done.**
    - `src/media/mediacontrols`: a `quickshell:mediaControls` top layer on the focused
      output, placed as in the QML (also for bottom and vertical bars). One 440×160
      card per player, duplicates merged as in the QML, or the "No active player" box.
      The object and its surface exist only while the popup is open.
      - Opened by left click on the bar's media widget, IPC `mediaControls
        toggle|open|close|state`, and the `mediaControlsToggle|Open|Close` shortcuts.
      - Previous, play/pause and next act on press; seeking by press or drag, only if
        the player allows it. A card talks to its own player, not the active one.
      - The position comes from Module 15's local state, refreshed at
        `resources.updateInterval` like the QML's Timer. Nothing is polled.
      - `cava` (own copy of the QML's config in `data/cava/`) runs only while open; its
        pipe is in the main `poll()`.
    - `src/media/coverart`: a helper process decodes the cover and returns the 114 px
      thumbnail, the blurred backdrop at a quarter of its size, and the average colour
      (about 70 KB in all). The blur is Qt's MultiEffect filter chain. The full-size
      picture is never in the daemon.
      - `http(s)` covers are downloaded with curl (60 s and 32 MB limits) to
        `$XDG_CACHE_HOME/codenamemeep/media/coverart`: the 32 newest, cleared at start.
    - One focus grab is now shared by the sidebar and the popup (GlobalFocusGrab): a
      click outside closes both, a click on the bar neither.
    - `drawShadow` now follows Qt's measured shadow. The old one was up to twice as
      dark. This changes every shadow (bar, sidebar, overlay popups).
    - **Deviations:**
      - No pointing-hand cursor (still deferred).
      - The seek bar's wave is always 4 px thick. The QML draws it about 1 px thick if
        the popup was opened at position 0, a Qt Canvas quirk.
      - After a track without a cover, the next cover colours the card again; in the
        QML the binding is lost and the colour stays.
      - Embedded `data:` covers are not shown (nor in the QML).
      - The visualizer's 7 px blur is left out; its fill is 15% opaque.
      - Letter spacing differs by up to 1–2 px per line (all modules).
    - **Tests:** new `mediacontrols` suite and more in `mpris` (17 suites pass). Live in a
      nested Hyprland with mock players, compared with the QML popup in 16 states:
      same geometry, sampled colours within about 2 of 255. Also checked: buttons,
      drag, dismissal, http/missing/broken covers, closing during a download, a player
      quitting.
    - **Memory** (debug build, bar shown, one player with a cover, median of 4, kB):

      | State | RSS | Anonymous |
      |---|---|---|
      | Module 15 | 45,528 | 7,066 |
      | Before opening | 45,652 | 7,060 |
      | Open with cover | 46,524 | 7,210 |
      | Closed | 46,324 | 7,392 |
      | Closed after 10 more opens (1 run) | 45,848 | 6,604 |

      - Module 15's own build, measured again here, also shows about 10 MB more RSS than
        in its table above. The cause was not looked into; compare within this table.
      - Up to about 0.3 MB of private memory can stay after closing (allocator and font
        caches). It does not grow with more opens.
      - `cava` is a separate process and not in the table.
      - 0 position reads while open. A frame takes 0.27 ms to draw; the daemon used
        about 12–14% of a core at the CPU's idle clock while playing, and 1 tick per 4 s
        once closed. The QML's wave also never rests, so the popup repaints while open.
16. **On-screen display** (`modules/ii/onScreenDisplay`). **Done.**
    - `src/osd/osd`: `OsdState` (a few bytes and one deadline), `OsdView` (animations and
      text metrics, exists only with the window) and `VolumeProtection`.
    - `quickshell:onScreenDisplay` overlay layer on the focused output, 200×116 at the
      bar's edge (40 px margin, ignores exclusive zones), 180×48 pill. It moves along when
      another monitor gets the focus. The surface is created on a trigger and destroyed
      with its buffers when the OSD hides.
    - Triggers, all from existing services, no new polling:
      - Volume/mute: the `pactl subscribe` refresh and the bar's scroll. A changed default
        sink is not a volume change (`pactl get-default-sink`, asked only when the volume
        or the server changed).
      - Brightness: a new value on a ready monitor. Gamma: every `setGamma` attempt.
    - Hiding: `osd.timeout` (restarted by each trigger), the pointer entering the surface
      (also the empty part where the message goes), and moving more than 20 px or off the
      bar's right side after scrolling there.
    - QML quirks kept: `hide` leaves the timer running, so it can close an OSD toggled
      open right after; `toggle` alone starts no timer; `trigger` shows the last
      indicator; the text shows more than 100 while the bar is full.
    - Volume protection (`audio.protection`, off by default): "Illegal increment" and
      "Exceeded max allowed", with the old volume restored.
    - IPC `osdVolume trigger|hide|toggle|state`; global shortcuts `osdVolumeTrigger` and
      `osdVolumeHide`. `osdTrigger` belongs to the waffle family and is not ported.
    - Symbols are drawn unhinted on Qt's baseline (1.1 em in a 1.2 em line). Only the OSD
      does this so far; other modules' icons can sit up to 1 px off.
    - **Also fixed:** the bar's Wi-Fi signal query let `nmcli` rescan and wait, which froze
      the whole daemon for up to 10 s at startup or on a network change. It now uses
      `--rescan no`. The first audio event of a burst is handled at once, not after 50 ms.
    - **Deviations:**
      - Volume changes below 1% do not show the OSD (`wpctl` prints two decimals).
      - With the protection on, several quick steps can be read as one jump and refused.
      - Text is grey-antialiased, and letter spacing differs by up to 1–2 px per line.
    - **Tests:** new `osd` suite, more in `shortcuts` (18 suites pass, clean build without
      warnings). Live against the QML with a private PipeWire: the same open/close sequence
      in the scripted scenarios, mostly within 20 ms (at most about 80); same geometry and
      colours; the brightness icon matches at all 20 levels.
    - **Memory** (debug build, bar shown, median, kB):

      | State | RSS | Anonymous |
      |---|---|---|
      | Module 15b | 47,670 | 6,932 |
      | Before the first OSD | 47,466 | 6,934 |
      | Visible | 47,476 | 6,616 |
      | Hidden | 47,178 | 6,408 |
      | Hidden after 10 more (3 runs) | 47,264 | 6,416 |
      | Hidden after 30 quick ones (3 runs) | 47,380 | 6,412 |

      - 6 runs unless noted; runs vary by up to about 1,300.
      - After hiding: no surface, the same 13 fds, 0 CPU ticks in 3 s. Held open: 1 tick
        in 3 s.
17. **Notification server** (`services/Notifications.qml`). **Done.**
    - `src/services/notifications`: `org.freedesktop.Notifications` on the Module 15 bus,
      with the QML's capabilities, ids, replacing (content only), transient notifications,
      close reasons and actions, as probed from the QML on a private bus.
    - One deadline per popup and one `poll()` timeout for the nearest; no timers, no
      threads. `silent`, `unread`, and no popups while the right sidebar is open.
    - The name is requested once without queueing. If another daemon (a running `qs`,
      swaync) holds it, that is logged and left alone, and the history file is neither read
      nor written. It is taken over 2 s after the name is freed. Switch-over: stop the QML
      shell, or `pkill swaync`; while the daemon holds the name, swaync is not activated.
    - History in `Directories.notificationsPath`, the QML's format and file.
    - Bounds the QML does not have: 200 notifications, 8 KiB body, 1 KiB other texts,
      16 actions. Pictures sent over the bus are scaled to 96 px and kept as files
      (`~/.cache/codenamemeep/notifications`), deleted with their notification. A sender's
      own path is never deleted (tested with `..` in it).
    - Bar: `NotificationUnreadCount` with the count or the dot.
    - IPC `notifications state|toggleSilent|discardAll|timeoutAll|markAllRead`, standing in
      for the right sidebar's list until Module 19c.
    - **Known:** a click on the bar's right side already toggles the sidebar state, though
      the sidebar itself comes in Module 19. Until a second click, no popups are shown.
    - **Tests:** new `notifications` suite on a private `dbus-daemon` (skipped if absent).
17b. **Notification popups** (`modules/ii/notificationPopup/NotificationPopup.qml`
    plus `common/widgets/Notification{ListView,Group,Item,AppIcon,ActionButton,
    GroupExpandButton}.qml`). **Done.**
    - `src/notifications/popup` and `text`. `quickshell:notificationPopup`, overlay layer,
      410 px wide, created with the first popup and destroyed with its buffers, icons and
      icon theme index with the last. Only rows with cards are written and damaged, so the
      rest of the full-height buffer takes up no memory.
    - Groups by app, expanding, body markup with links and pictures, action row with
      scrolling and its edge fade, copy, swipe and middle-click dismissal, right-click to
      expand, hovering stops the timers and leaving ends the group's popups.
    - Output: `notifications.monitor` if enabled, else the focused one. If that output goes
      away, the popups continue on another.
    - **Font caches:** text drawn at a new scale or angle on each frame leaves a font per
      frame in Pango's and cairo's caches. Before this was fixed, 12 pop-ins left
      42.6 MB anonymous (6.7 MB now). Cards that scale are now drawn once at full size and
      the picture is scaled; `drawSymbol` does the same for icons that turn, also in the
      OSD. The bar's special-workspace label had the same problem (fixed in Module 18).
    - **Deviations:**
      - Two QML layout glitches are not copied: cards overlapping when notifications come
        within 500 ms of each other, and spare space left after dismissing an item.
      - Text is grey-antialiased and can differ by 1-2 px per line; pop-ins run up to
        about 40 ms ahead of the QML's.
    - **Tests:** new `notificationpopup` suite (20 suites pass, clean build without
      warnings). Live against the QML with the same scripts: static cards, expanded cards
      and 11 filmed animations.
    - **Memory** (debug build, bar shown, median of 3 runs, kB):

      | State | RSS | Anonymous |
      |---|---|---|
      | Before the first notification | 47,980 | 6,956 |
      | One popup | 49,588 | 6,636 |
      | Dismissed | 47,796 | 6,504 |
      | Six popups with icons and pictures | 50,872 | 7,292 |
      | Dismissed | 48,724 | 6,840 |
      | After 12 more with pictures | 48,704 | 6,816 |
      | After a burst of 150 | 49,084 | 7,212 |
      | History cleared | 49,084 | 7,212 |

      - Afterwards: no surface, the same 13 fds, 0 CPU ticks in 4 s.
18. **Workspace app icons** (`Workspaces.qml` App icons layer,
    `WorkspaceModel.biggestWindow`, `HyprlandData.biggestWindowForWorkspace`). **Done.**
    - The biggest window per workspace from the existing clients snapshot.
      `AppSearch.guessIcon(class)` and `Quickshell.iconPath(…, "image-missing")` use
      the existing `AppIconResolver`.
    - Icon size `roundToEven(buttonWidth × 0.69)`, shrunk to 0.55 with a −4 corner
      margin while Super is held, round mask. Colorizer: `colOnSecondaryContainer`
      in dark mode (`colOnPrimary` in light) at 0.8 for `monochromeIcons` (the
      user's setting), otherwise 0.5.
    - Honour `showAppIcons` and `alwaysShowNumbers`. Opacity/scale animations come
      from Module 13.
    - Memory: decoded icons in a small LRU keyed by (icon, size), capped at about
      2× `workspaces.shown` entries per bar and freed with the last bar. The icon theme
      index exists only while a new class is looked up (about 10-50 ms, once per class).
    - `src/bar/workspaceicons` (LRU, colouring, mask) and `src/overlay/fuzzysort` (the
      rice's fuzzy search, which `guessIcon` falls back on).
    - `guessIcon` compared with the QML's over 1,143 window classes: 440 differed
      before, 4 now (one tie for "libreoffice": calc there, math here). This also fixed
      wrong ids for symlinked and Flatpak desktop files (from Module 9b), so the volume
      mixer and notifications find more icons too.
    - SVG icons take the colours of `kdeglobals`, as KDE's icon engine does, also in the
      volume mixer and notifications. Converted SVGs on disk are pruned beyond 512 files.
      A changed `kdeglobals` is noticed with the next Hyprland event.
    - Icons that are not found show Quickshell's magenta/black placeholder: the QML's
      `image-missing` fallback does not take effect with the user's icon theme.
    - The special workspace's blur is now MultiEffect's (`src/ui/blur`, shared with the
      cover art). `ui` is always compiled with -O2: at -O0 the blur took 7 ms a frame, 1.7 ms now.
    - **Fixed:** the scaled special-workspace label left fonts in the caches: ten toggles
      added 8 MB, about 0.4 MB now.
    - **Deviations:**
      - A closing window's icon fades out as it is; the QML crossfades to its fallback.
      - On scaled outputs the placeholder is not half size, and the blur is computed at
        scale 1, so the workspaces are a little softer while it starts and ends.
    - **Tests:** 20 suites pass, clean build without warnings. Live against the QML: static
      icons, Super held, `monochromeIcons` off, `alwaysShowNumbers`, `showAppIcons` off,
      scale 2, and six filmed animations. Light mode was not compared live.
    - **Memory** (median of 3 runs, kB):

      | State | RSS | Anonymous |
      |---|---|---|
      | Bar, no windows | 47,796 | 6,948 |
      | Eight workspaces with icons | 48,884 | 7,388 |
      | After 28 other apps opened and closed | 48,568 | 7,028 |
      | After holding Super 15 times | 48,596 | 7,100 |
      | After 10 special-workspace toggles | 49,020 | 7,408 |
      | All windows closed | 49,020 | 7,408 |
      | Bar closed (after 5 more close/open cycles) | 48,544 | 7,408 |

      - 96 different apps one after another: 48,148 kB after 24, 48,608 kB after 96.
      - Idle: at most 1 CPU tick in 3 s, the same 13 fds.
19. **Right sidebar host and quick toggles** (`SidebarRight.qml`,
    `SidebarRightContent.qml`, `quickToggles/`).
    - The panel, created on `sidebarRightToggle` (`Super+N`), the bar's right-side
      click and the clickless corner (`sidebar.cornerOpen`, enabled in the user's
      config). Destroyed on close, ignoring `keepRightSidebarLoaded`, per the memory
      rule.
    - Header (`Up %1` uptime, edit toggles, `hyprctl reload`, Settings opens the
      Module 11 window instead of `qs -p settings.qml`, Session).
    - Android quick panel (`sidebar.quickToggles.style: android`, 5 columns). The
      user's list, in order: network(2), bluetooth(2), idleInhibitor,
      notifications (DND, Module 17), audio, mic, colorPicker, cloudflareWarp.
      Night light, anti-flashbang and the rest are available too (Module 10
      services). Edit mode: LMB enable, RMB size, scroll to swap, persisted to
      config.
    - QuickSliders (off in the user's config; config-gated).
    - **Done.** `src/rightbar/`: `panelui` (zones, tooltips and small controls, added
      while drawing), `toggleservice` (children behind EasyEffects, WARP, power profile,
      game mode, anti-flashbang and SongRec), `quickpanel` (Android and classic panels,
      sliders), `right` (host and header). `src/services/bluez` talks to BlueZ on the
      system bus and `src/services/wifi` runs nmcli; both only while the sidebar is open.
    - Compared side by side with the QML in the nested rig: the same geometry to the
      pixel (header, both rows, press bounce, edit mode, tooltips). What differs is text
      hinting.
    - Corner: `quickshell:screenCorners` input surfaces (one transparent pixel each) for
      `sidebar.cornerOpen` click, scroll, `clickless` and `clicklessCornerEnd`. The
      drawn round corners stay a later item.
    - Differences: holding a toggle in edit mode only resizes it (in the QML the release
      then also removes it); `clicklessCornerEnd` fires once per visit instead of on every
      motion; WARP registration is tried once per run; the Session button does nothing
      until the session screen exists; toggles do not fade in on opening (the QML's were
      already loaded).
19b. **Right sidebar dialogs:** Wi-Fi (nmcli), Bluetooth (bluetoothctl or BlueZ over
    D-Bus), Night light (Module 10 schedule, temperature, gamma), Volume (mixer and
    device selector, reusing the Module 9b mixer code). Each is loaded on show and
    freed on hide (the QML `ToggleDialog` loader).
    - **Done.** `src/rightbar/dialogs` (the four dialogs, 350 px, slide and height
      animation as `WindowDialog`) and `lineedit` (the password field's editing, with
      paste). The mixer's stream rows, placeholder, combo box and icons moved to
      `src/overlay/mixerview`, shared with the overlay's mixer. A dialog's state
      (mixer data, icons, the password text, which devices are expanded) is made when it
      opens and freed when its closing animation ends. The password is wiped before
      it is freed and goes to nmcli through the environment.
    - Opening Wi-Fi turns the radio on and rescans; opening Bluetooth powers the adapter
      and starts discovery, closing stops it. Outside the dialog, Esc or Done closes it
      and leaves the sidebar open.
    - Compared with the QML in the nested rig: the same positions to the pixel except
      text hinting (the ConfigSwitch labels use the button's own font, no variable axes,
      drawn here at weight 470). The open and close animations follow the same curve
      frame by frame. The tooltip's rich text is drawn with unrounded positions, and
      bold is the same glyphs drawn twice, as Qt does with the pinned weight axis.
    - The indeterminate progress bar (scanning, discovering) repaints only its 4 px
      strip over the last frame: 3 CPU ticks in 2 s instead of 81.
    - Differences: no text selection in the password field; clicking on empty dialog
      space takes the focus from the field (the QML keeps it there unless the list
      takes the click); the list does not flick when dragged with the mouse.
    - Memory (kB RSS / anon, bar closed, one app stream playing): before 42,904 / 6,124;
      dialog open 49,312 / 9,112; closed after 1 cycle 45,348 / 7,044, after 4
      46,272 / 7,556, after 8 46,340 / 7,624, after 12 46,360 / 7,644 (font and icon
      caches made once); fds 14 closed, 16 open; idle 5 s: 1 CPU tick.
19c. **Right sidebar notification list** (`CenterWidgetGroup.qml`,
    `notifications/NotificationList.qml`, status buttons), on Module 17 data. Opening
    it clears `unread`.
    - **Done.** The Module 17 `NotificationPopup` gained a list mode (`popup: false`):
      every group, `colLayer2` cards without shadow, no timeouts on hover. The sidebar
      makes one when it opens, masks it to the rounded list area, and frees it (with
      its pictures and the icon resolver, when no popup window holds it) when it
      closes. Its picture decoders are polled with the rest of the loop. Then the
      Ghostish "Nothing" placeholder (new shape in `ui/shapes`, fading, sliding and
      turning in) and the status row (silent toggle, "%1 notifications", clear all).
    - Compared with the QML in the nested rig: cards, groups, expanded groups, drag
      to dismiss, scrolling, placeholder, status row and the expand button's tooltip
      (drawn over the sidebar, outside the list's mask, as the QML popup is) match to
      the pixel. Colours over the stacked translucent layers come out 1-2 units darker.
    - Differences: when many notifications arrive in one burst, the QML list briefly
      lays a group out 4 px short (its ListView estimates the content height); after a
      group is dismissed, the QML dims the second message of a collapsed group again,
      which the shared popup code does not; no scroll bar flash while wheeling.
    - Memory (kB RSS / anon, bar closed, 12 notifications in history): before 43,520 /
      6,276; open 48,484 / 8,132; closed after 1 cycle 45,532 / 7,084, after 5 45,572 /
      7,124, after 10 45,552 / 7,104, after 20 45,592 / 7,144; fds 14 closed, 16 open;
      idle 5 s: 0 CPU ticks.
19d. **Calendar** (`BottomWidgetGroup.qml` tab 0, `calendar/`): the collapsed row
    (`%1 • %2 tasks`) and the collapse state from `Persistent.states.sidebar.
    bottomGroup`, plus the tab rail.
    - **Done.** `rightbar/bottom.{h,cpp}`: `BottomGroup` (the card, its height
      animation, the collapsed row, the rail with its moving highlight, TabSwitchAnim)
      and `CalendarTab`; `services/todo.{h,cpp}` reads `user/todo.json` when the
      sidebar opens, for the "%2 tasks" count. Collapse and tab go to the states file.
    - The calendar keeps `calendar_layout.js`'s month lengths, including
      `getPrevMonthDays` giving July 30 days (August's grid starts a day early, as
      in the QML). The month header's width follows its text at 650 px/s; the
      wheel turns one month per event; the month button jumps back.
    - QML quirks kept: the first collapse or expand in the shell's life cross-fades
      the two rows (both opacity bindings still hold), later ones fade out and then
      in (setCollapsed() broke them); TabSwitchAnim always goes up and in from below
      (`root.currentTab` is undefined, so `down` stays true). Ctrl+PageUp/Down and
      PageUp/Down are not ported: the group and the calendar never get the focus.
    - Compared in the nested rig: calendar, hover, next month, wheel, the "Jump to
      current month" tooltip, back, collapse and expand frame by frame, tab switch:
      to the pixel, apart from single digits sitting up to 0.7 px apart (Qt centres
      them without rounding).
    - Memory (kB RSS / anon, bar closed): before 43,144 / 6,132; open 49,692 /
      8,984; closed after 1 cycle 46,568 / 7,804, after 5 47,140 / 8,248, after 10
      47,148 / 8,256, after 20 47,180 / 8,288 (each cycle turns months; every fourth
      one collapses and expands, every fifth switches tabs); fds 14 closed, 16 open;
      idle 5 s: 0 CPU ticks closed, 4 open (a button's ripple fades for 2.4 s after
      a click, as in the QML).
19e. **To-do and Pomodoro/Stopwatch** (`todo/`, `pomodoro/`, `services/Todo.qml`
    (`user/todo.json`), `services/TimerService.qml` with `Persistent.states.timer`).
    Timers are deadlines in the loop, ticking only while running and visible.
    - **Done.** `services/timer.{h,cpp}`: `TimerService` keeps the Pomodoro and the
      stopwatch in the states file as the QML does (`timer.pomodoro.*`,
      `timer.stopwatch.*`), with the times from `time.pomodoro.*`. A running Pomodoro
      is a deadline in the loop. When it fires, the phase changes, `notify-send
      Pomodoro … -a Shell` runs, the `sounds.pomodoro` sound plays (ffplay), and the
      cycle moves on. This happens with the sidebar closed too.
      `rightbar/todotab.cpp` (Unfinished/Done pages with the swipe, the task cards,
      the placeholder, the FAB and the "Add task" dialog) and `rightbar/timertab.cpp`
      (Pomodoro circle and buttons, stopwatch with laps) are the group's tabs 1 and 2.
    - Drawing: a running timer redraws only what changes. The circle redraws when
      the second changes or the arc has moved ⅛ px, and the elapsed row redraws when
      the hundredths change (paced by frame callbacks, with no timer of its own).
      A partial frame copies in only what changed since the reused buffer's own
      frame, not the whole 2 MB buffer.
      Buttons whose enabled state follows the time (Reset, a second in; Lap, once
      the stopwatch leaves 0) get one full frame when it changes.
    - QML quirks kept: the stopwatch start is an `int` (Date.now()/10 wraps at 32
      bits; the elapsed time still comes out right); the "Add task" text is cleared
      only once the dialog has faded out. Not ported: dragging the SwipeView (wheel
      and clicks switch pages) and the keys of the unfocused pages.
    - Compared in the nested rig against the QML: To Do and Done, adding through the
      dialog, checking off and deleting, Pomodoro idle, running, paused and its
      Focus→Break change with the notification (3 s focus time in scratch config),
      stopwatch running, paused and with laps: to the pixel. The one exception is the
      dialog's typed text, which is about 2 px wider over 8 characters (the QML
      TextField uses NativeRendering).
    - Memory (kB RSS / anon, bar closed): before 43,256 / 6,140; open 49,912 /
      8,988; closed after 1 cycle 47,668 / 8,372, after 5 48,320 / 8,832, after 10
      48,360 / 8,872, after 20 48,364 / 8,876 (cycles alternate To Do pages and the
      stopwatch with a lap; fds 14 closed, 16 open). CPU ticks per 5 s: 0 closed and
      idle; Pomodoro running and visible 2; stopwatch running and visible 42 (a
      frame per vsync, as its 10 ms Timer in the QML); running with the sidebar
      closed or another tab shown: 0.
20. **System tray** (`modules/ii/bar/SysTray.qml`, `SysTrayItem.qml`,
    `SysTrayMenu.qml`, `SysTrayMenuEntry.qml`, `services/TrayService.qml`; config
    `tray.*`). Added ahead of the region selector at the user's request.
    - StatusNotifierWatcher and host on the daemon's sd-bus connection, in the
      poll() loop: take `org.kde.StatusNotifierWatcher` when it is free, else
      register as a host with whoever holds it (qs today) and read its items; take
      the name over when the holder goes. Items: `org.kde.StatusNotifierItem`
      properties (Id, Title, Status, IconName/IconPixmap/IconThemePath,
      AttentionIcon*, ToolTip, Menu, ItemIsMenu) and their New* signals.
    - Bar: in the right RTL row, 5 px left of the right sidebar button, hidden in
      the shortened centre form. Pinned icons (20 px, tinted when
      `tray.monochromeIcons`), the "•" separator, and the overflow button
      (`expand_more`, rotates 180°) whose StyledPopup grid holds the unpinned ones.
      `tray.filterPassive` hides Passive items.
    - Collapsed vs pinned: TrayService's rule. `tray.pinnedItems` lists ids;
      `tray.invertPinnedItems` ("Make icons pinned by default") turns that list
      from "pinned" into "kept in the overflow menu". Settings gets the Bar page's
      Tray section ("Make icons pinned by default", "Tint icons") now; the rest of
      the Bar page stays in Module 23b.
    - Left click: Activate(x, y). Tooltip: TrayService.getTooltipForItem.
    - Memory: the overflow popup and any menu are surfaces made on open and
      destroyed on close; decoded icons in a small LRU keyed by (item, size),
      pixmaps scaled to 20 px on arrival, nothing kept for items that left.
    - Done (Module 20): `services/tray.{h,cpp}` (watcher, host, items; at most 64,
      text capped at 1 KiB, pixmaps over 1024 px or with a wrong byte count dropped,
      only those nearest 20 and 40 px kept), `bar/trayview.{h,cpp}` (icons, the
      popup, the tooltip), the bar's layout, hit testing and drawing,
      `settings/barpage.{h,cpp}`, and the `tray state` / `tray overflow` IPC
      commands for scripts.
    - Measured against Quickshell in the rig (fake items on the private bus): items
      by id ignoring case; Passive items hidden; left press sends Activate(0, 0); a
      named icon that the theme lacks shows Quickshell's black and magenta
      placeholder even when pixmaps exist; the overflow grid has ceil(sqrt(n))
      columns; the press on the chevron toggles, a click elsewhere (focus grab)
      closes, a click on a popup icon activates it and leaves the popup open; the
      tooltip is an xdg_popup centred under the icon, shown at once on hover. The
      tint is Qt5Compat Desaturate, which averages r, g and b (no luma weights),
      then the ColorOverlay. Widths follow Qt: Text implicitWidth is its unhinted
      width rounded up, and the GridLayout's cell rounds the whole row up.
    - Result: bar row, chevron (closed and open), separator, pinned icon, popup
      background and icons, and tooltip match to the pixel in position; colours
      within 14 levels. The rotated chevron's glyph differs slightly in antialiasing
      (Qt draws a rotated native-rendered glyph as a path). Both values of
      `tray.invertPinnedItems` and `tray.monochromeIcons` compared.
    - Settings: the Bar page shows only its Tray section for now. ContentSection
      headers draw their glyphs on Qt's baselines (design ascent, rounded): plain
      `drawText` centring put them 1 px low, on About too (fixed there as well).
    - Host mode checked with qs holding the watcher: items listed, a new item
      appears, and the daemon takes the name when qs quits. Found on the way: an
      async call with a slot but no reply handler crashed sd-bus on the reply.
    - Memory (kB RSS / anon): before 40,484 / 6,476; popup open 41,048 / 6,856;
      after 1 open/close cycle (popup, two popup tooltips, the bar tooltip) 41,028 /
      6,896, after 5 41,040 / 6,908, after 10 and 20 the same (fds 14 throughout).
      CPU ticks per 5 s idle with ten items: 0.
    - The utility buttons left of the tray
      sit 1 px off the QML on both axes; that predates this module (same at the
      previous commit) and is left for the parity pass.
    20b. **Tray menus**: com.canonical.dbusmenu (GetLayout, AboutToShow, Event,
      LayoutUpdated, ItemsPropertiesUpdated) shown as SysTrayMenu: Pin/Unpin entry,
      separator, entries with icon, check and radio columns, submenus on a stack
      with Back, opened on right click, closed by the focus grab.
    - Done (Module 20b): `services/dbusmenu.{h,cpp}` (one proxy per open menu: at
      most 512 entries, 8 levels, 256-byte labels, 512 KiB icon PNGs) and
      `bar/traymenu.{h,cpp}` (pages, drawing, input; no Wayland). The window is an
      xdg_popup on the bar, or on the overflow popup for its icons, made on right
      click and destroyed on close with its proxy and entry icons (at most 64).
      It is re-placed with xdg_popup.reposition when its implicit size changes.
    - Bus traffic as Quickshell's, checked line by line in the rig: open sends
      AboutToShow(0), GetLayout(0, -1), Event(0, "opened"); a submenu
      Event(id, "opened"/"closed") with no refetch; an entry Event(id, "clicked")
      then Event(0, "closed"); LayoutUpdated refetches; ItemsPropertiesUpdated
      patches. Labels lose their "_" mnemonics ("&" stays). Invisible entries are
      left out; disabled ones look and act as enabled ones (the QML ignores
      `enabled`).
    - Behaviour as the QML: right press toggles the item's menu (another item's
      closes first); a click elsewhere clears the focus grab and closes the menu
      and the overflow; an entry closes the menu on release wherever the pointer
      is; a right press inside a submenu goes back; Back acts on press; Pin/Unpin
      edits `tray.pinnedItems` and the menu closes as the item moves. QML quirk
      kept: a menu that closes on its own turns the focus grab off (releaseFocus),
      so an overflow popup left open no longer closes on an outside click; its
      chevron still does.
    - Geometry matched to the pixel (rows, rule, separators, check, radio, icon and
      submenu columns, Back page, the background's 214 px width in the rig). Found
      on the way: RowLayout centres an item rounding a half pixel down the page
      (unlike anchors), and Qt puts a line's baseline at round(top + ascent).
      Remaining differences are glyph antialiasing and the icon theme's variant for
      a named entry icon.
    - Memory (kB RSS / anon): before 40,804 / 6,484; menu open 42,576 / 7,500;
      after 1 cycle (a menu with its submenu, an entry or an outside click, a menu
      from the overflow popup) 42,512 / 7,556, after 5 and 10 42,496 / 7,540, after
      20 42,516 / 7,560; fds 14 throughout. CPU idle with a menu open or after
      closing: as the rig's baseline without one (1-3 ticks per 5 s from the rig's
      clock and fake services).
21. **Workspace overview and search launcher, and the Super key** (`modules/ii/
    overview/`: Overview, OverviewWidget, OverviewWindow, SearchWidget, SearchBar,
    SearchItem; `services/AppSearch.qml`, `LauncherSearch.qml`, `LauncherApps.qml`).
    - Diagnosis (read-only, before this module): see "Super key and the launcher"
      below.
    - 21. Search launcher: the overview panel's search bar and results. App search
      (fuzzy, the existing fuzzysort port), math (`=`), shell command (`$`), web
      search (`?`, `search.engineBaseUrl`, excluded sites), actions (`/`), app
      prefix (`>`); `nonAppResultDelay`. Clipboard (`;`, cliphist) and emoji (`:`)
      prefixes, as `overviewClipboardToggle` and `overviewEmojiToggle`. No AI or
      translator results.
    - Done (Module 21): `overview/apps.{h,cpp}` (desktop entries: Exec parsing as
      Quickshell's, ids, Name[locale], NoDisplay/Hidden, first data dir wins; at
      most 4096 files of 256 KiB), `overview/launcher.{h,cpp}` (LauncherSearch:
      apps, actions incl. user scripts, `=` qalc, `$`, `?`, `;` cliphist, `:`
      emojis from fuzzel-emoji.sh, default rows), `overview/searchview.{h,cpp}`
      (SearchWidget/SearchBar/SearchItem: shape morph, field with select-all,
      widths, list with the 15-then-all debounce, highlights, favicons, action
      buttons, Lens and music buttons), `overview/overview.{h,cpp}` (the Column,
      bounded icon cache, favicon downloads), `services/songrec.{h,cpp}`
      (recognize-music.sh plus the Shazam/YouTube notification), the
      `quickshell:overview` layer in main.cpp (focus grab dismissable, input region
      = the Column), IPC `search state|toggle|open|close|workspacesToggle|
      toggleReleaseInterrupt|clipboardToggle|emojiToggle|type TEXT`, and the
      `overviewWorkspacesToggle/Close`, `overviewClipboardToggle`,
      `overviewEmojiToggle` shortcuts. The fuzzel fallback
      (`$CODENAMEMEEP_LAUNCHER`) is gone: a Super tap opens the overview.
    - Behaviour checked against the QML in the rig: typing, Escape (closes even
      with text), click outside, reopen (old text selected, query empty, collapsed
      width), Ctrl+A/BackSpace, Tab, every prefix. Down moves the focus into the
      list (current = 1, as onFocusChanged); Return then runs the current item,
      from the field it runs the first; Up at the top returns to the field; typing
      while the list has focus goes back to the field. Result order checked with
      the rice's fuzzysort.js under qml6 (ties: the shorter name first).
    - Geometry: bar, shape, field, buttons, separator, rows, verbs, labels, icons
      to the pixel except: long names are up to ~3% narrower (Pango vs Qt's
      NativeRendering advances; 5 px over "PulseAudio Volume Control"); rows with
      a type label and a proportional name sit 1 px high and emoji rows are 46 px
      apart instead of 45 in the live QML, although the same SearchItem measured
      by qs in the rig is 46 with the column where this one puts it. Colour emoji
      icons are drawn at 16 px (Pango scales the strike by the font's height, Qt
      by the pixel size) to get Qt's 19 px glyphs.
    - QML differences kept on purpose: Cliphist lists on demand (the QML only
      refreshes when the clipboard changes while qs runs, so `;` started empty in
      the rig); the `>` app order is directory order (the QML's comes from a
      QHash); Network.networkName is not tracked, so the workSafety network
      keywords never match.
    - Memory (kB RSS / anon): before 41,736 / 6,228; open 44,552 / 6,668; with
      app results and icons 46,328 / 7,460; closed after 1 cycle 45,792 / 8,360,
      after 15 cycles (co, ;, :smile, >, =2+3 each) 48,844 / 9,424, after 30
      48,768 / 9,348; fds 14, 2 threads throughout. Found on the way: pixmap icons
      were kept at their file size (VSCodium's and CLion's 1024 px PNGs: +35 MB);
      they are now scaled to the drawn size and the heap trimmed after loading.
      CPU ticks: 0 closed; 5 per 3 s open and idle (the text cursor's blink).
    - 21b. Workspace overview: the workspace grid with window previews
      (hyprland-toplevel-export, frames captured on open and freed on close), drag
      to move windows, click to focus, `overviewWorkspacesToggle` (Super+Tab).
      - Done (`src/overview/workspaces.{h,cpp}`, previews in main.cpp). The grid
        (2 x 5, scale 0.18, 345.6 x 187.2 workspaces on 1920 x 1080 with the
        40 px bar) sits under the search bar; it is hidden while text is typed
        and the surface is resized to the column (set_size, drawing waits for the
        configure). Window rects, corner radii, z order, the 0.4 opacity of other
        monitors' windows, the icon size, the hover/press overlays, the tooltip,
        the focus indicator and its Behaviors follow OverviewWidget.qml.
        Click focuses and closes, middle-click closes the window, a drag of 10 px
        moves it to another workspace (`follow = false`) or, if floating, within
        its own. Rig check against qs with three test windows (`rg*` shots):
        geometry matches; drag and middle-click give the same clients as qs.
      - Difference: the QML's ScreencopyView is live; here each window is
        captured once (one capture in flight, shm, scaled at once to the drawn
        size, the full frame freed) and again only when Hyprland reports it
        moved, resized or changed workspace. Captures start/stop `screencast`
        events, which are now ignored for the refresh (without that the overview
        re-captured in a loop: 58 CPU ticks per 3 s, now 10 with the cursor).
      - hyprland-toplevel-export-v1 names the wlr foreign-toplevel handle only for
        its version 2 request, which is never sent; main.cpp defines a name-only
        `zwlr_foreign_toplevel_handle_v1_interface` instead of another protocol.
      - Memory (kB RSS / anon, three windows): before 43,328 / 7,292; open with
        previews 48,216 / 7,380; searching 47,952 / 8,324; closed 46,968 / 8,776;
        after 20 open/hover/close cycles 47,148 / 8,896, after 40 (with typing)
        47,268 / 9,016. fds 14, 2 threads. CPU closed: 1 tick per 4 s.
    - 21c. Super key: tap opens the overview on release, Super+key runs only the
      keybind. `searchToggleRelease` toggles the ported overview instead of
      spawning `$CODENAMEMEEP_LAUNCHER`; check the interrupt hook in
      `custom/keybinds.lua` and the snippet's unbind of the `qsIsAlive || fuzzel`
      press binds, and update `docs/hyprland/codenamemeep.lua`. Test in the
      nested rig: tap, hold, Super+number, Super+click, Super+scroll.
      - Done. No code change was needed past Module 21 (`searchToggleRelease`
        arms on press, toggles `overviewOpen` on release unless
        `searchToggleReleaseInterrupt` came in between, exactly Overview.qml).
        Rig test with the rice's own Super binds and interrupt hook copied from
        hyprland/keybinds.lua and custom/keybinds.lua (prefix renamed to the
        rig's `cnmtest:`), with and without the snippet: tap opens, tap again
        closes, a 1.5 s hold opens on release (the QML has no hold timeout
        either), Super+2 switches workspace without opening, Super+click and
        Super+scroll do not open. Without the snippet the `qsIsAlive || fuzzel`
        press bind fired on every Super press; with it, never.
      - Memory: unchanged (no new code).
    - Memory: the overview surface, previews and search results exist only while
      it is open; the app list is read from .desktop files on open, not kept.
22. **Native region selector** (`modules/ii/regionSelector`: screenshot, record,
    record with sound, circle/rect selection, options toolbar).
    - Replaces the three `qs -p … ipc call region …` calls, so codenamemeep has no
      runtime dependency on `qs`. Register `regionScreenshot` and `regionRecord` and
      answer IPC `region screenshot|record|recordWithSound`.
    - A full-screen overlay layer exists only during selection. The frozen frame is
      captured with `grim` and freed when the selection ends.
    - `search` (Google Lens) and `ocr` are not ported (search is the Lens/web flow;
      OCR optional later).
    - Done (`src/region/region.{h,cpp}`, windows in main.cpp). All five actions are
      ported after all (screenshot, search, ocr, record, recordWithSound): they
      differ only in ScreenshotAction's command, which is built byte for byte as
      the QML builds it (unit-tested), so search and OCR came at no cost. IPC
      `region screenshot|search|ocr|record|recordWithSound|state|close` and the
      five `region*` global shortcuts; the overview's Lens button, the left
      sidebar's snip button, the quick panel's Screen snip toggle and the overlay
      recorder widget now call `codenamemeep region ...` (/proc/self/exe) instead
      of `qs ipc call region ...`.
    - Per screen: `grim -o NAME` into /tmp/codenamemeep/media/screenshot/image-NAME
      (and `pidof wf-recorder` for a recording), then an overlay layer
      (`quickshell:regionSelector`, all anchors, exclusive -1, keyboard on demand)
      showing that frame, the darkening, the dashed border with its size label, aim
      lines, window/layer/content target regions (find_regions.py as in the QML),
      the cursor guide (description folding after 1 s), the Rect/Circle toolbar
      sliding in, and the close FAB. Click takes the targeted region with the
      selection padding; circle mode takes the stroke's bounds; right button
      annotates (swappy/satty). Crosshair cursor (cursor-shape-v1; the other
      surfaces now ask for the default arrow on enter, as Qt does).
    - Recording phase: the selector stays as a click-through breathing border.
      The QML redraws it each frame; here the surface shrinks to the border's
      own rectangle and the breathing is the surface alpha (wp_alpha_modifier),
      so nothing is repainted. A second record request stops the recording.
    - QML quirks kept: a click on nothing still runs the command with a 0x0
      crop after dismissing (magick reads it as "to the edge");
      `contentRegionOpacity` is declared `bool`, so content regions are opaque;
      window regions are compared with the layers in global coordinates (wrong
      on a second monitor, as in the QML); a request while open does nothing
      unless it is a recording. Not ported: the label icons (showLabel is off).
    - Rig check against qs (`RegionSelection` with a scratch screenshotDir; only
      Copy and the looks were run under qs, since its record/search would run
      the real record.sh or upload): the same clipboard image for a drag
      (480x240) and a circle (246x256); guide, size label, aim lines, toolbar
      and circle stroke at the same pixels. Found on the way: the guide text
      sits 6 px left of its Row slot (anchored to its Loader's right edge with
      rightMargin 6), and Row children are centred with Qt's rounding. Left: the
      Rect tab's `activity_zone` glyph is measured 2 px wider than Qt does, so
      that tab is 2 px wider (Circle matches).
    - Memory (kB RSS / anon): before 49,864 / 7,456; open 66,884 / 15,948 (the
      frame and one full-screen buffer); closed 50,520 / 7,684; after 20 more
      open/close cycles 50,660 / 7,824, after 10 copies 50,580 / 7,744;
      recording 51,448 / 8,016 (66,644 before the surface shrank); after it
      ends 50,712 / 7,876. fds 12, 2 threads. CPU: 0-3 ticks per 3 s open and
      idle, 9 while recording (alpha commits only), 2 closed (the bar clock).
23. **Settings: Interface page, translations, desktop scripts** (the former
    Module 12). `InterfaceConfig.qml` toggles as the Interface page body in the
    Module 11 window, `en_US.json` strings, eza/Kitty fix docs. The keybind work
    moved to Module 12.
    - Done. `src/settings/form.{h,cpp}`: the shared widgets as a tree of FormItems
      bound to option keys (ContentSection, ContentSubsection with its info
      tooltip, ConfigSwitch, ConfigSpinBox with typing and 300/100 ms auto-repeat,
      ConfigSelectionArray as a wrapping Flow with per-line rounded ends,
      MaterialTextArea with the floating placeholder, ConfigRow uniform or not,
      plain Row, the hint line with its RippleButtonWithIcon, NoticeBox), written
      back through `SettingsHost::setValue` as each on...Changed does.
      `src/settings/interfacepage.cpp` is InterfaceConfig.qml section by section
      (identical in dot-changes arch/gentoo and the live ii/). `en_US.json` was
      already bundled byte-identical (Module 1); the eza/Kitty fix is
      `docs/desktop/eza-kitty-font-fix.md` (user config, offered by install.sh).
    - Checked against `qs -p settings.qml` in the rig, scrolled to the same
      places: every row, chip, spin box, text area and header at the same pixel
      rows and right edges. Found on the way:
      - The "Corner open" Row (switch + spin box) is 608 px wide, so the whole
        ColumnLayout lays out at 608, not 600: every row is 8 px wider than
        `baseWidth`. The 608 includes 10 px for the spin box's tooltip MouseArea,
        which, though anchored, is still a cell of the ConfigSpinBox RowLayout:
        that box sits 10 px in from its row's right end.
      - Button text (RippleButton's font: no variable axes) is drawn by Qt with
        optical sizing, opsz = pixel size. The earlier `wght=470` stand-in (Bar
        page Tray rows, right-sidebar dialog switches) is now `opsz=15`; widths
        match to the pixel (256 px for "Force hover open at absolute corner").
      - The settings Flickable's wheel is a decelerating flick: one notch 72 px,
        notches while moving add up (QML 240/545 px for 2/3 quick notches, here
        262/569). It was a fixed 255 px step; now frame-paced and stops itself.
      - `false == 0` (JS `==`) in selections: the overview order chips show the
        left/top choice for a `false` option.
      - Tooltips are drawn over the whole window, not clipped to the page.
    - Differences left: the floating placeholder label is ~5 px wider than Qt's
      (Qt draws it scaled with subpixel AA); tooltips appear without the
      grow/fade animation (as the FAB's already did); text areas edit one line
      (Return is not a newline); a spin box does not write its clamped value
      back on load as QML's onValueChanged does.
    - Memory (kB RSS / anon): before 48,308 / 6,392; Interface open 82,392 /
      24,956; scrolled 82,796 / 25,296; closed 57,668 / 10,212; 20/40/60 cycles
      57,572 / 57,628 / 57,644 RSS (anon 10,312 / 10,368 / 10,384): flat. Closing
      the window now clears Pango's fontsets (the page's nerd font glyphs load
      fallback fonts): ~4 MB less after close (it was 64,360 / 12,124). CPU: 1
      tick per 3 s open and idle (cursor-less), 0-2 closed.
23b. **Remaining Settings pages.** The bodies of Quick, General, Bar, Background,
    Services and Advanced (`modules/settings/*Config.qml`), after Module 23 fills
    Interface. Port them in small batches, one or two pages per turn, each verified
    against the offscreen reference and the memory rule. Add the shared
    ContentSection/ConfigSwitch/ConfigSpinBox/… widgets as pages need them.
    - Done. `src/settings/pages.cpp` builds Quick, General, Bar, Background,
      Services and Advanced on the Module 23 form engine; the old hand-laid
      `BarPage` is gone (its switch drawer moved into form.cpp). New form kinds:
      StyledComboBox (40 px pill, rotating arrow, 300 px max popup with 40 px
      rows 2 apart, fade, Escape/press-outside close, wheel scroll), ConfigSlider
      (the XS StyledSlider from the converter, 120 px label, value tooltip while
      held), RippleButtonWithIcon (with a 1.5 s "done" state for Copy path),
      ColumnLayout, a fill spacer, NoticeBox button rows, and a page-owned custom
      item (Quick's 340 x 200 wallpaper preview decoded once at the shown size,
      Konachan/osu!/Choose file/Light/Dark buttons with keycaps).
    - Page actions go through `SettingsHost::run` (execDetached): switchwall.sh
      (Light/Dark, palette, Choose file), the random wallpaper scripts, and the
      hyprlock.conf `$TIME`/`$TIME12` sed when the time format changes, all on
      the rice's scripts in `~/.config/quickshell/ii`. The language list scans
      the bundled and generated translation dirs (all 14 ii translations are
      now installed).
    - Left out, per dot-changes `ai-removal.txt`: General's "Generate
      translation with Gemini" and AI policy, Services' AI system prompt,
      Background's "Auto styling with Gemini" (and Interface's translator
      toggle). The QML reference for the comparison was a scratch copy of ii with
      the same items removed.
    - Checked against `qs -p settings.qml`: Quick, Bar and Services match row
      for row; General, Background and Advanced within 1 px. Fixed on the way:
      - Qt's RowLayout grows fill items in proportion to their implicit widths
        (not equal shares): "Bar style" sat 3 px left.
      - Vertical centring in a row counts a subsection's 4 px top margin.
      - Wrapped StyledText lines are `lineHeight` apart on Qt baselines (the
        NoticeBox was 1 px taller).
      - A ConfigRow with `Layout.fillWidth: false` (Battery's suspend "at") keeps
        its implicit width.
    - Differences left: the random-wallpaper buttons don't show "Be patient..."
      while the script runs; the combo popup has no keyboard navigation (Escape
      closes it).
    - Memory (kB RSS / anon): before 48,492 / 6,404; Quick open (wallpaper
      preview) 68,284 / 16,616; after visiting all six pages 77,492 / 23,432;
      closed 55,712 / 9,224; after 10/20/30 rounds of opening all six pages
      55,964 / 56,032 / 56,072 (anon 9,476 / 9,544 / 9,584): flat. CPU 1 tick per
      3 s open and idle, 2 closed.
24. **Installer (`install.sh`).**
    - Detect the distro from `/etc/os-release` (the Module 11 parser rules) and the
      package manager: Gentoo `emerge`, Arch `pacman`. Anything else gets a list of
      what is missing.
    - Check build deps and offer to install them: meson, ninja, a C++20 compiler,
      wayland, wayland-protocols, hyprland-protocols, wayland-scanner, cairo, pango,
      harfbuzz, xkbcommon, libjpeg, libwebp, giflib, nlohmann-json,
      libelogind/libsystemd.
    - Check runtime deps and offer to install them: ffmpeg, ffprobe, lame, curl,
      wl-clipboard, kdialog or zenity, rsvg-convert, ddcutil, brightnessctl,
      hyprsunset, hyprpicker, grim, slurp, imagemagick, pactl/wpctl, nmcli,
      powerprofilesctl (optional), xdg-utils, fuzzel (launcher fallback),
      mpvpaper (video wallpapers).
      - Gentoo: map to atoms and print the `emerge` command; ask before running it
        with sudo/doas.
      - Arch: the same with `pacman -S --needed`.
    - Real-ESRGAN-ncnn-vulkan (https://github.com/xinntao/Real-ESRGAN-ncnn-vulkan):
      detect it in the path the daemon expects (`scripts/realesrgan/` of the rice
      dir today; make it configurable in this module, defaulting to the
      codenamemeep data dir). Offer to download the upstream release zip (binary
      plus `realesrgan-x4plus` and `realesrgan-x4plus-anime` models), with checksum
      shown, or to build from source (ncnn, Vulkan SDK). Nothing is downloaded
      without consent.
    - Build with meson, install to `~/.local`, and offer (never force) to copy
      the Module 12 snippet `docs/hyprland/codenamemeep.lua` into
      `~/.config/hypr/custom/` and print the one `require` line to add.
    - No edits to the user's Hyprland config or rice files.
    - Done. `install.sh` (`--dry-run`, `--yes`, `--prefix`). Reads os-release
      without sourcing it; checks 19 build deps (pkg-config modules, commands,
      libgif) and 24 runtime tools, prints the `emerge --ask --noreplace` /
      `pacman -S --needed` line for what is missing and runs it with sudo/doas
      only on an explicit yes (`--yes` never answers sudo or network questions).
      Real-ESRGAN: finds the latest Linux zip through the GitHub API, shows the
      sha256, asks again, then puts the binary and the two x4plus models in
      `$XDG_DATA_HOME/codenamemeep/realesrgan`. The daemon now looks in
      `$CODENAMEMEEP_REALESRGAN_DIR`, that dir, then the rice's
      `scripts/realesrgan` (`Paths::realesrganDir`). Builds release into
      `build-install/`, runs the tests (failures only warn: they need the rice
      fonts) and `meson install`s (the executable gained `install: true`; it
      was never installed before). Offers to copy the Hyprland snippet to
      `~/.config/hypr/custom/` (backing up an older copy) and prints the
      `require` line; offers the eza theme.yml and Kitty `symbol_map` with a
      .bak. Never edits keybinds/execs, never runs hyprctl or qs. Uninstall:
      `ninja -C build-install uninstall`. Tested end to end with a scratch HOME.
25. **Parity, tests, docs.** `meson test -C build`, confirm no AI paths and no `qs`
    invocations remain (grep in CI), and a README documenting modules, build,
    switch-over (snippet, swaync) and memory figures. Final commit.
    - Done. `tests/no_ai_no_qs.sh` runs in `meson test` (`no-ai-no-qs`): no
      `qs`/`quickshell` argv or `qs ipc|-c|-p` command strings and no AI backend
      names or endpoints in `src/` (comments and the rice's `policies.ai` key,
      read for the bar's left button as Bar.qml does, are allowed). README.md:
      what is ported, build, install/uninstall, the switch-over steps, memory.
    - Dirty-region bar repaints: not done, on purpose. The bar only redraws on
      events (minute clock, workspaces, tray, media) and each redraw is one
      small Cairo pass. Damaging only the changed part needs either a copy of
      the last frame to diff against (~300 KB per bar, against the idle RAM
      goal) or per-widget repaint in the renderer. Revisit only if profiling
      shows the bar redraw matters.
    - Settings → About: the dotfiles row reads "miipium" and links to
      https://github.com/miimeep/codenamemeep (its other buttons still point to
      end-4's docs and issues). Its logo is `data/miipium.png`: the
      repo-root `image-135.png` cropped to a centred square and downscaled to
      160 px (80 px at scale 2; 100 KB decoded), installed to
      `share/codenamemeep/`. It isn't in `assets/icons`, which must stay all SVG.

26. **Self-sufficient install (no ii rice).** Done. A fresh Arch/Gentoo
    system with only Hyprland gets everything from the repo:
    - Audit of what used the rice. `riceShellDir()` (configHome/quickshell/ii)
      fed every script call: switchwall.sh, random walls, record.sh,
      hyprconfigurator.py, recognize-music.sh, find-regions-venv.sh. There
      was also the Real-ESRGAN fallback (the rice's scripts/realesrgan), the
      matugen config/templates in ~/.config/matugen, the venv at
      `$ILLOGICAL_IMPULSE_VIRTUAL_ENV`, the rice's fonts, and the whole
      Hyprland config (binds, execs, rules, animations, the Super
      interrupt). The theme already had built-in m3 defaults; sounds use
      the freedesktop theme.
    - `data/scripts/`: real copies of those scripts. Changes: no Quickshell
      config dir; the venv is optional (`$CODENAMEMEEP_VENV`, else
      `$ILLOGICAL_IMPULSE_VIRTUAL_ENV`, else `~/.local/state/codenamemeep/venv`);
      the Gemini categoriser is removed; the KDE wrapper is guarded; zenity is
      used when kdialog is missing; the bundled matugen config is used when
      the user has none. `riceShellDir()` now returns `dataDir()`.
    - `data/matugen/config.toml.in` + templates: colors.json, Hyprland border
      colours, accent and wallpaper path. GTK/KDE/fuzzel are left alone.
      switchwall.sh fills in `@DATADIR@` at run time, so the source tree
      works too.
    - `data/wallpapers/default.jpg`: an original gradient made with PIL, 2560x1440, 86 KB.
      `data/colors.default.json` is matugen's output for it. The daemon falls
      back to both when the config's wallpaper is unset or missing, or when
      the generated colors.json doesn't exist yet.
    - `data/hypr/`: standalone Hyprland config. init.lua requires env,
      general, rules, colors, keybinds, execs, shellOverrides, then user.lua.
      general/rules are the rice's files verbatim, keybinds are the rice's
      with shell keys sent to the `quickshell:*` globals, and the Super-tap
      fix and interrupt hook are built in. execs autostarts codenamemeep and
      cliphist. hyprconfigurator writes `codenamemeep/shellOverrides.lua`
      when the ii file doesn't exist.
    - install.sh rewritten:
      - packages, including AUR via paru/yay, then a matugen binary fallback;
      - font downloads; the venv; Real-ESRGAN (copy from the rice or
        download); the build;
      - first colours via matugen;
      - Hyprland wiring in four modes (none / own config already / ii / a
        foreign config), with `.bak-<date>` copies;
      - `--download` and `--skip=`; sudo always asks.
    - Verified:
      - An empty scratch HOME (no ii, no hypr): install ran, built, downloaded
        Google Sans Flex, generated colours and wrote the config.
      - Nested Hyprland with that config: 0 config errors and 184 binds; the
        bar, wallpaper and screen corners were up, with matugen border
        colours. Global shortcuts waited for the host's qs, as designed.
      - Rerun, ii and foreign-config modes each in their own scratch HOME.
    - `no-ai-no-qs` now also scans data/scripts and data/hypr, including
      for rice paths.

27. **Real-hardware bug pass (first Arch laptop run).** Done. Fifteen reports,
    each traced to its cause:
    1. *Bar hover popups showed nothing:* never ported. Now there is
       `bar/hoverpopup` (BatteryPopup, ResourcesPopup and ClockWidgetPopup
       content, layout and drawing). It is a `quickshell:popup` overlay surface
       with an empty input region, shown while the pointer is on the battery,
       resources or clock. Content is rebuilt at most once a second, and the
       surface is redrawn only when the text changes. `BatteryInfo` gained the
       charge state, rate (W), time to full/empty and health from sysfs
       (`energy_*`/`power_now`, or `charge_*`/`current_now` × `voltage_now`).
       Weather has no popup, because the bar's weather module isn't ported.
    2. *Clipboard:* listing worked, but picking an entry did nothing when it
       contained `%` or `\`. The entry was printf's format string, so
       `cliphist decode` got a mangled ID line. Superpaste had the same bug.
       Both now use `printf '%s\n'`. The overview test drives the launcher
       with a fake `cliphist` on PATH.
    3. *Math:* `qalc` was missing from install.sh's packages (libqalculate).
    4. *On-screen keyboard:* never ported. `osk/osk` is OskContent/OskKey with
       the rice's three layouts converted to `data/osk/layouts.json`. Keys go
       through `zwp_virtual_keyboard_v1` (wlroots protocol, MIT) with an xkb
       keymap built from Hyprland's `input:kb_*`, not ydotool. Behaviour:
       - Shift: one tap shifts the next key; a second tap within 300 ms is caps.
       - Other modkeys toggle; pin reserves an exclusive zone.
       - Every key held down is released when the keyboard closes.
       - IPC `osk toggle|open|close`; shortcuts `oskToggle/Open/Close`; Super+K.
    5. *kitty black, Dolphin white:*
       - The standalone env had no `QT_QPA_PLATFORMTHEME`, so Qt fell back to
         Fusion. env.lua now sets `kde` when plasma-integration's platform
         theme is installed, or `qt6ct` when only that is.
       - Nothing wrote KDE colours. New matugen templates: `kde.colors` →
         `~/.local/share/color-schemes/Codenamemeep.colors`; `qtct-colors.conf`;
         `kitty-theme.conf` (M3 neutrals, the rice's base hues).
       - `scripts/colors/apply-kde-colors.sh`, without Python, swaps
         kdeglobals' `[Colors:*]`/`[ColorEffects:*]`/`[WM]` groups for the
         scheme's and keeps every other key. It sets `ColorScheme`, plus
         `widgetStyle` (Darkly or Breeze) only when none is set. It points
         qt5ct/qt6ct's `color_scheme_path` at the palette and sends
         KGlobalSettings `notifyChange`. Reruns are byte-identical (test
         `kde-colors`).
       - switchwall.sh runs it whenever the rice's kde-material-you-colors
         isn't available, and sends `SIGUSR1` to kitty when the venv's
         applycolor.sh didn't.
       - install.sh's new "App theming" step: makes the files from the current
         wallpaper (also for installs whose colors.json is kept), adds the
         `include` line to kitty.conf, applies kdeglobals/qtct, and offers
         adw-gtk3. New packages: plasma-integration, breeze, adw-gtk-theme.
       - `found()` now splits `file:` alternatives on spaces; the old `/`
         split made every file check (the sound theme) report missing.
    6. *Network list empty / "could not find plugin kcm_networkmanagement":*
       - The `apps.*` commands are KDE System Settings modules that exist only
         with Plasma's packages. `services/apps` wraps a `kcmshell5/6
         kcm_*` command: if `kcmshell6 --list` lacks the module, it falls back
         to nm-connection-editor or `$terminal nmtui`; blueman-manager,
         blueberry or bluetoothctl; pavucontrol(-qt); else a notification.
       - The Wi-Fi parser checked out against real nmcli output. When the list
         is empty because nmcli is missing (127) or NetworkManager isn't running,
         the dialog now says which.
    7. *Bluetooth icon on while off:* the bar read sysfs/rfkill only, and
       `bluetoothctl power off` leaves the radio unblocked. The `Bluez`
       service now stays connected while an adapter exists, and its Powered
       property (plus connected devices) decides the icon. It used to live
       only while the right sidebar was open; closing the sidebar now only
       stops discovery.
    8. *Battery rectangle:* the fill (unsharpen corners) is now clipped to the
       track's pill, as ClippedProgressBar's roundingMask does.
    9. *Power button:* `openSession` was a no-op. `session/session` is
       SessionScreen: a 4×2 grid, arrow keys and Enter, the focused button's
       label, download and package-manager warnings, and loginctl/systemctl
       actions as in the QML. IPC `session …`; Ctrl+Alt+Del.
    10. *NSFW switch all gray:* `colSurfaceContainerHighest` is translucent
        (solveOverlayColor), and the outline was filled under it. Now the
        border is a stroke, as in the Settings switch.
    11. *Real-ESRGAN:*
        - install.sh copied only `realesrgan-x4plus*`, so the default model
          (realesr-animevideov3) was missing.
        - "latest release" could pick a zip without models.
        - Now a pinned v0.2.5.0 zip with all models is used, an install counts
          only when complete, and there is a Vulkan loader check.
        - `Paths::findRealEsrgan()` finds the install dir, the rice's copy, or
          a packaged binary on PATH with share/ models (AUR).
    12. *Super+/:* the cheatsheet was never ported. `cheatsheet/cheatsheet` is
        the Keybinds page (`hyprctl binds -j`, categories by
        `Category: text`, `<Number>`/`<Direction>` folding, flowing columns,
        sideways scroll). Periodic table tab: not ported.
    13. *Unthemed notifications:* the shell's popups were themed; another
        server held the name. Plasma's (also mako/dunst/swaync's) D-Bus
        activation file starts it on the first notification sent before
        codenamemeep is up. install.sh now writes a user activation file
        (it takes precedence) that runs `scripts/notifications/activate.sh`:
        codenamemeep under Hyprland, the system's own server elsewhere. The
        daemon logs which process holds the name.
    14. *About:* os-release `LOGO` (e.g. `archlinux-logo`) is an icon-theme
        name, not one of the rice's `*-symbolic.svg`. It's now looked up in
        hicolor/pixmaps, then the distro's symbolic icon, then linux. The
        miipium picture is clipped to a circle.
    15. *Floating file picker:* kdialog's title is "Open", which no rule
        matched. Both pickers now get `--title "Open File"`, and both configs
        float and centre kdialog/zenity and the portals' dialogs by class.
    - Tests: `shell` (popups, battery sysfs, OSK layouts and shift logic,
      session keys, cheatsheet grouping, kcm fallback, Real-ESRGAN lookup;
      `SHELL_TEST_PNG=dir` writes pictures of the new surfaces) and
      `kde-colors`. 27 tests in total.
    - Needs after updating: rerun install.sh (theming, notification
      activation, Real-ESRGAN, packages) and `hyprctl reload` for the new
      binds, rules and env. `QT_QPA_PLATFORMTHEME` reaches apps only after
      logging in again.

28. **The ii rice's exact app configs.** Done. This replaces Module 27 item 5's
    approximation: the hand-written kitty/kde/qtct matugen templates and
    apply-kde-colors.sh are removed.
    - `data/dots/config/`: kitty (kitty.conf, search.py, scroll_mark.py),
      kdeglobals, dolphinrc, darklyrc, Kvantum (MaterialAdw, Colloid),
      kde-material-you-colors/config.conf and
      xdg-desktop-portal/hyprland-portals.conf. Also
      `matugen/templates/kde/kde-material-you-colors-wrapper.sh` and the
      gtk-3.0/gtk-4.0 templates. All are byte-identical to dots-hyprland
      `bebf66da89cd`; test `dots` checks `SHA256SUMS`.
    - `data/dots/requirements.txt`: the rice's uv pins minus google-auth,
      cryptography, pyasn1 and pyasn1-modules. Verified: `uv venv -p 3.12`
      and `uv pip install -r` install everything, including the source
      builds of dbus-python and pygobject.
    - The flow is now the rice's:
      - matugen writes colors.json, color.txt and the GTK css.
      - generate_colors_material.py and applycolor.sh write kitty-theme.conf
        (kitty.conf includes it) and send kitty SIGUSR1.
      - The wrapper runs kde-material-you-colors. It writes
        MaterialYouDark/Light schemes, applies them with
        plasma-apply-colorscheme (kdeglobals) and sets breeze-plus icons.
      - switchwall.sh uses the user's wrapper, else the bundled one, with
        `ILLOGICAL_IMPULSE_VIRTUAL_ENV` set to the venv.
      - Verified in a scratch HOME on a private bus: kdeglobals changed to
        MaterialYouDark with breeze-plus-dark.
    - env.lua as the rice's: `QT_QPA_PLATFORMTHEME=kde`,
      `XDG_MENU_PREFIX=plasma-` (without it Dolphin's "Open with" lists are
      empty), and `ILLOGICAL_IMPULSE_VIRTUAL_ENV`.
    - Dark mode: the wrapper picks light unless `color-scheme` is
      `prefer-dark`, and a fresh system reports `default`. install.sh sets
      prefer-dark unless the user chose light, as the rice's 2.setups.sh
      does, plus adw-gtk3-dark and the GTK font. With
      hyprland-portals.conf (`default = hyprland;gtk`), apps that follow the
      system read color-scheme through xdg-desktop-portal-gtk. No
      `GTK_THEME` is set anywhere, so nothing forces light.
    - install.sh "ii app configs" step:
      - Copies the files that differ, after a `.bak-<date>` backup. Extra
        user files stay, unlike the rice's `rsync --delete`.
      - kitty.conf counts as matching despite the eza step's symbol_map
        block.
      - Reruns change nothing.
      - Makes the first colours when the venv has kde-material-you-colors.
    - New packages (the rice's illogical-impulse-{fonts-themes,kde,portal}):
      kitty, fish, uv, plasma-integration, darkly(-bin), breeze,
      breeze-plus, adw-gtk-theme, dolphin, systemsettings/kde-cli-tools,
      plasma-workspace (plasma-apply-colorscheme), plasma-nm, bluedevil,
      xdg-desktop-portal-{gtk,kde,hyprland}. plasma-nm and bluedevil also make
      the sidebar's Details buttons open the real KCMs.
    - Licence: GPL-3.0 text in `data/dots/LICENSE`, attribution in
      `data/dots/README.md`. The repo had no licence file, though
      data/scripts and data/hypr were already GPL-3.0 rice material.

29. **Laptop follow-up: clipboard, emoji, network, cursor, search resize, fish.** Done.
    - Clipboard history: the panel, cliphist and the copy all worked (checked
      in a nested Hyprland with Super+V). Nothing recorded history after
      install.sh, though: execs.lua starts the `wl-paste --watch cliphist
      store` watchers only on "hyprland.start", and install.sh ends with
      `hyprctl reload`, so they first ran at the next login. The daemon
      itself now checks /proc 3 s after it starts
      (`cliphistWatcherRunning`). If no watcher runs, from execs.lua or the
      ii rice's bash -c form, it starts both.
    - Emoji search: the list came only from the ii rice's
      `~/.config/hypr/hyprland/scripts/fuzzel-emoji.sh`, so a standalone
      install searched nothing. The file is now bundled verbatim
      (`data/dots/fuzzel-emoji.sh`) as the fallback. A colour emoji font is
      a dependency: Twemoji as ii (ttf-twemoji); see item 32.
    - NetworkManager: new install.sh step. It enables and starts the service
      on systemd or OpenRC, and warns about networkd/iwd/dhcpcd/wpa_supplicant
      fighting it.
    - Cursor: ii runs `hyprctl setcursor Bibata-Modern-Classic 24` (kept in
      execs.lua) and ships Bibata 2.0.6 as a package, which install.sh never
      installed. install.sh now downloads that release (sha256 pinned) into
      ~/.local/share/icons when no copy exists, and sets gsettings
      cursor-theme/size. env.lua sets XCURSOR_* and HYPRCURSOR_*.
    - Search stretch: typing the first letter changed the overview surface
      from the grid's size to the search size. Hyprland animates a layer
      surface's resize and scales the old buffer into the moving box, so the
      grid was squashed for a few frames before the results appeared. The
      layer rule no_anim covers only open and close. The surface now keeps
      one size (the larger of both); only the drawing and the input region
      change. Checked frame by frame in the nested session.
    - fish: dots-hyprland's config.fish, auto-Hypr.fish, fish_variables and
      starship.toml, verbatim, in the "ii app configs" step with the files'
      upstream modes. starship and eza became dependencies. kdeglobals,
      dolphinrc and fish_variables are rewritten by their apps, so once
      installed (`~/.local/state/codenamemeep/dots-installed`) reruns leave
      them alone.

30. **Wi-Fi password connect.** Done. The QML's way, `nmcli connection
    modify SSID wifi-sec.psk PW` and then `nmcli dev wifi connect SSID`,
    needs a saved profile. On a new network the modify failed, its exit code
    was ignored, and the retry without a password failed with "Secrets were
    required". The field had already been cleared and simply reopened.
    - Now one `nmcli dev wifi connect SSID password PW`. NetworkManager saves
      the password in the profile it makes or updates. SSID and password go
      through the environment as single literal arguments.
    - nmcli's stderr is captured. Its last "Error: ..." line shows under the
      password field, wrapped to at most three lines. The first try without
      a password only opens the field.
    - The field keeps its text, and shows "Connecting..." while nmcli runs.
    - Test: a fake nmcli records its arguments. Odd SSIDs and passwords
      arrive intact, and the error is shown.
    - The rightbar tests now use a fixed uptime file. The real one timed a
      redraw to the next real minute, which made testTimerTab fail now and
      then.

31. **New terminals covering other windows.** Done. kitty sends
    `xdg_toplevel.set_maximized()` about 25 ms after its window appears; the
    exact moment depends on timing, as WAYLAND_DEBUG showed in a nested
    Hyprland. Hyprland honours the request, so the new terminal filled the
    workspace over the window it should tile beside, until Super+D or a drag.
    ii's rules don't stop this. rules.lua and the ii-mode overlay now add
    Hyprland's stock `suppress_event = "maximize"` rule for all classes.
    Checked over a plain, a maximized and a fullscreen window (3 runs each):
    the terminal tiles. Super+D (a dispatcher, not a client request) still
    maximizes.

32. **Twemoji instead of Noto Color Emoji.** Done.
    - install.sh requires Twemoji: media-fonts/twemoji on Gentoo, ttf-twemoji
      on Arch.
    - The daemon calls `preferTwemoji()` (ui/paint.cpp) at startup. It
      loads two fontconfig rules into its own process: Twemoji goes before
      Noto Color Emoji in every fallback list, and at the end of lists
      without an emoji font. Emoji then render in Twemoji even where the
      system prefers Noto, and the UI fonts keep their digits, '#' and '*'.
    - Test emoji-font: under a config that puts Noto first, emoji come out
      in Twemoji and Google Sans Flex / JetBrains Mono NF text is
      unchanged. It is skipped (77) without both fonts.

33. **Switching an ii machine to the standalone config.** Done. Before, on ii's
    hyprland.lua install.sh only offered the overlay. It now asks first
    whether to switch to the standalone config. hyprland.lua is backed up;
    ii's hyprland/ and custom/ stay; qs no longer starts, since ii's
    execs.lua isn't loaded.
    - The user's own side of the ii config carries over:
      - user.lua loads custom/{env,execs,general,rules,keybinds}.lua and
        hyprland-gui.lua in ii's order, each in pcall.
      - custom/variables.lua (app choices) goes in a new apps.lua, which
        init.lua loads before the keybinds. The keybinds keep any app
        already set (`browser = browser or ...`).
    - init.lua skips a bind that repeats the same keys and the same
      quickshell: global. Otherwise a carried-over Super+Esc settingsToggle
      would fire twice and cancel itself out. Other binds on the same keys
      stay (Super+click: drag and the search interrupt).
    - Checked on a copy of a real ii config in a nested Hyprland: no config
      errors. Layout us,ru, no_hardware_cursors, rounding and the browser
      choice all apply; custom execs run; qs doesn't start; Super+Esc is
      bound once.

34. **Polish and feature pass.** Done.
    - Bluetooth: the shell's toggles save `bluetooth.enabled` in states.json;
      when an adapter first shows up, the daemon sets it to that (off when
      nothing is saved), once per adapter and run. `bluetoothRestore()` is the
      rule. `CODENAMEMEEP_BLUETOOTH_RESTORE=0` turns this off, for test rigs
      on the real system bus. Toggles made outside the shell (bluetoothctl,
      blueman) are not saved.
    - De-branding: the config is `~/.config/codenamemeep/config.json`, copied
      once from the rice's `illogical-impulse/config.json`, which stays as it
      was. The bundled scripts read the new file and fall back to the old.
      The window title is "codenamemeep Settings" (float rule updated, also in
      the overlay snippet). About links to the project (docs, issues, source,
      changes). Interface's Lock screen section configured ii's Quickshell
      lock screen, which codenamemeep doesn't have, so it is replaced by a
      note about Hyprlock.
    - Hyprland settings (`foundation/hyprsettings`): the config's "hyprland"
      key (input.kbLayout/kbVariant/kbOptions/layoutSwitch, cursor.theme/size,
      monitors[], binds[]) is rendered into
      `~/.config/hypr/codenamemeep/settings.lua`, which init.lua loads last,
      in pcall. Each value is checked first (names, modes, positions, keys,
      actions; strings quoted for Lua), so nothing typed can break the file
      or run code. Layouts xkb doesn't know (base.lst) are left out. The
      daemon writes the file 800 ms after the last change, atomically and
      only if the content differs, then reloads Hyprland: `reload
      config-only` unless a monitor line changed. The cursor is applied at
      once (`setcursor`, GTK's gsettings). Checked with `Hyprland
      --verify-config`, which catches unknown fields and dispatchers.
    - Settings: Displays (page 7) edits a draft of mode, scale, rotation,
      position (next to another display, or X/Y) and on/off per monitor,
      with a preview. Apply writes it; unless Keep is pressed within 15 s,
      or if the page goes first, the previous rules come back. "Use
      Hyprland's own" drops codenamemeep's rules. Keybinds (page 8) has the
      layout-switch keys (other xkb options kept), adding (keys, action:
      command, shell shortcut or window action, description) and removing
      your own binds, and a searchable list of every bind Hyprland has.
      General gets keyboard layouts and variants, checked against base.lst;
      editing one seeds the other from Hyprland's current lists. Interface
      gets cursor theme and size. Quick gets Accent colour: Custom lists
      matugen's candidates for the wallpaper (`--show-source-colors`, run in
      the background); the pick is saved with its wallpaper, and
      switchwall.sh passes its index to matugen and its colour to the
      terminal colours while that wallpaper stays. The rail closes up (down
      to 48 px a button) to fit ten pages.
    - Bar: a left click on the layout code opens a menu with the layouts
      (radio, from base.lst names; `switchxkblayout all N`, else the main
      keyboard by name) and links to the two Settings pages. It is a local
      menu in the tray menu's popup, so nothing new stays allocated while
      it's closed. A right click still opens the sidebar.
    - Tests: hyprsettings (rendering, hostile input through `luac -p`,
      readers, xkb names, the Bluetooth rule); settings (accent, keyboard,
      cursor, Displays apply/revert/keep, Keybinds add/remove, page order
      and rail); bar/tray (the layout hit and the local menu).

35. **Dock, weather, background widgets and the waffle family.** Done.
    - A generic panel host in `main.cpp` (`PanelView`, `src/ui/panelview.h`):
      a layer surface per view, created when shown and destroyed (buffers,
      grabs, `malloc_trim`) when hidden; its layer, anchors, size, input
      region, keyboard mode and focus grab follow `view->layer()` each frame.
    - Dock (`src/dock`): ii's layout and reveal rules (pinned, hover region,
      nothing focused, preview shown), `dock.*` options, window previews
      through the toplevel-export capture the overview uses.
    - Weather (`src/services/weather.cpp`): wttr.in through curl, a timer per
      `bar.weather.fetchInterval`, active only while a bar or widget shows it.
    - Background widgets (`src/background`): the clock (cookie and digital
      styles, dial/hands/date options, quote) and weather widgets on the
      bottom layer, each only as big as its content; `free` placement drags
      and saves; the other placements run `least_busy_region.py` once per
      wallpaper/screen/strategy.
    - Waffle (`src/waffle`): taskbar (`waffles.bar.*`, tasks with previews and
      menus, tray, system and clock buttons), Start (pinned grid, category
      folders, search through `LauncherSearch` with categories and a preview
      pane, power menu), action centre (`waffles.actionCenter.toggles` on the
      right sidebar's toggle models, brightness/volume, media pane) and
      notification centre (grouped notifications, calendar, focus timer).
      Each view owns its `Effects`; `WaffleKit` holds the shared Looks and the
      Fluent icon cache only while a waffle panel exists.
    - Ctrl+Super+P → `panelFamilyCycle` → IPC `panelFamily cycle`: saves
      `panelFamily`; the old family's surfaces are destroyed on the next loop
      pass. In waffle mode searchToggle opens Start, sidebarLeft is the action
      centre, sidebarRight the notification centre, mediaControls the action
      centre; workspacesToggle still opens ii's overview (task view).
    - Not ported: the action centre's stacked pages (Wi-Fi, Bluetooth, mixer,
      night light): their buttons run `apps.network`, `apps.bluetooth`,
      `apps.volumeMixer` or toggle automatic night light. Waffle tray items
      have no right-click menus. The updates button is skipped.
    - Tests: `panels` (weather parsing, taskbar apps, dock layer, clock hands,
      region JSON, cookie shapes, waffle icons and toggle looks, calendar,
      taskbar/Start/action centre/notification centre layout and input).

Not planned (as of this audit): lock screen (hyprlock fallback), wallpaper
selector (switchwall.sh still works), polkit agent, the cheatsheet's
periodic table. Each can become a module on request.

36. **Clipboard thumbnails and update buttons.** Done.
    - `overview/clipthumbs`: image entries are decoded by `cliphist decode ID`
      children (two at a time) straight to the drawn size; a 6 MiB LRU that
      lives with the search, so nothing is kept once it closes. Shown in the
      overview's rows and in the waffle Start menu; work safety's blur applies.
    - Settings → About → Updates runs `data/scripts/update.sh` in the
      terminal; `codenamemeep restart` re-executes the installed binary.

37. **Game mode for real games.** Done. Beyond the QML's game mode:
    - It also sets `general:gaps_workspaces = 0`, drops the special workspace's
      `gaps_out`, and unbinds Super+Q, so a slip while switching cannot close
      the game. Super+Shift+Alt+Q (force kill) stays. These go into
      `shellOverrides.lua` as whole lines (`hyprconfigurator.py --add-line` /
      `--remove-line`), and leave with game mode.
    - The daemon's own animations follow Hyprland's `animations:enabled`, read
      on connect and on `configreloaded`: Tweens, hover fades and ripples, page
      and popup fades, the media wave and the recording border's breathing.
      Spinners and progress bars keep moving.

38. **Lock screen.** Done. end-4's `modules/ii/lock` (LockSurface, PasswordChars,
    LockContext) with Background.qml's locked wallpaper and clock, on
    ext-session-lock-v1. `codenamemeep lock` is a process of its own (src/lock/):
    a shell crash or update cannot touch a locked session, a parent restarts
    the screen if it dies, and PAM runs in a helper that gets the password over
    a pipe; only its exit 0 unlocks. PAM service: /etc/pam.d/codenamemeep,
    else hyprlock's, else `login`. Not ported: the windows sliding away before
    locking (locking is immediate), button ripples, the Fcitx tray icon.
    Unlike the QML, the 10 s password clear leaves the fingerprint reader on.

39. **Drawing on a snip.** Done. Right button in the region selector opens a
    drawing tool over the frozen frame (src/region/annotate.cpp), ported from
    end4pC's capture editor (GPL-3.0): arrow, line, rectangle, ellipse, brush,
    text, numbered marker, pixelate, undo/redo, copy, save. It replaces swappy
    (satty is still used with regionSelector.annotation.useSatty). Unlike
    end4pC, moving the area leaves the drawing on the picture, and a right
    click only closes while nothing is drawn. Its OCR, Lens and QR buttons are
    not ported.

40. **Converter page rearranged.** Done. Top: Convert, with Images (default)
    and Audio sub-tabs; middle: Upscale and Resize; bottom: video. Differs
    from the QML's audio / image / video slots. Upscale/Resize have their own
    ImageConverterService, so their mode and queue are apart from the
    converter's. The sub-tab is remembered while the daemon runs.

41. **Converter page speed.** Done. Release build, 470x1040 sidebar, ms
    before -> after: page frame 4.7 -> 2.3 (Images), 4.3 -> 1.9 (Audio);
    pointer move 1.6 -> 0.15; sidebar chrome 2.6 -> 0.6; sub-tab switch
    5.0 -> 2.0. Causes: text re-measured on every layout() (now remembered in
    TextMeasurer, 512 entries, dropped on sidebar close), a rounded clip over
    the page (now a rectangle), the drop shadow redrawn each frame
    (ShadowCache), and previews over 1 MP decoded inside draw() (now ffmpeg;
    33 ms for a 12 MP JPEG). Idle: no continuous frames.

## Super key and the launcher (diagnosis, before Module 20)

Read-only look at `~/.config/hypr/` (Lua config) and `dot-changes/`:
- Nothing binds or runs `rofi`: no Hyprland file, rice file, `dot-changes` file,
  autostart or user unit names it (`/usr/bin/rofi` is installed but unused). The
  launcher that opens on Super is fuzzel (`~/.config/fuzzel/fuzzel.ini`), which
  looks much like rofi.
- `hyprland/keybinds.lua:14-15` bind `SUPER + SUPER_L/R` on *press* to
  `qs -c $qsConfig ipc call TEST_ALIVE || pkill fuzzel || fuzzel`. While qs answers
  that call nothing opens; whenever it does not (qs gone, starting, or busy), fuzzel
  opens the moment Super goes down, so Super+3 or Super+drag opens it too.
- Lines 12-13 bind the same keys to the `quickshell:searchToggleRelease` global,
  and `custom/keybinds.lua` sends `searchToggleReleaseInterrupt` when another key,
  a button or the wheel is used while Super is held (the Lua API has no
  `binditn` catchall outside submaps).
- `docs/hyprland/codenamemeep.lua` is not installed: there is no
  `~/.config/hypr/custom/codenamemeep.lua` and no `require("custom.codenamemeep")`,
  so its unbind of those press binds is not active, and Hyprland does not start
  codenamemeep. Nothing conflicts today, but nothing of it applies either.
- codenamemeep's own `searchToggleRelease` (registered only when qs is not running)
  opens on release, after the interrupt check, and runs `$CODENAMEMEEP_LAUNCHER`,
  default `pkill fuzzel || fuzzel` (`services/shortcuts.h`). That is the second
  way fuzzel appears until Module 21 replaces it with the overview.
- Fix (Module 21c): the ported overview on release, and the snippet (opt-in, user
  installs it) removing the press binds. No live config is edited by codenamemeep.

## Deferred / decision points

- D-Bus: `libsystemd` is not installed here, but libelogind 257 provides the same
  sd-bus API (`-I/usr/include/elogind`). Module 15 uses sd-bus from whichever of
  libsystemd/libelogind meson finds. Polkit stays unplanned; the tray is Module 20.
- The `waffle` panel family is not part of the custom delta; its equivalent styling can
  be added after the `ii` family behavior is complete.
- Idle-RAM goal (set during Module 2): stay far below Quickshell. Lazily create and free
  hidden surfaces, avoid heavy dependencies, keep caches bounded, and drive everything from
  fds in the single poll() loop. Call out memory tradeoffs at visual milestones. Current
  tradeoff: `pactl subscribe` (5 MB) for event-driven mute state instead of polling `wpctl`.
  Popup-like surfaces (sidebar, later overlays) are created on open and destroyed on
  close together with their buffers; `wl_keyboard` and the xkb keymap are only bound
  while such a surface exists.
42. **Audit fixes.** Done. Deviations: temporary media and the antiflashbang
    shader live under `$XDG_RUNTIME_DIR/codenamemeep`, not `/tmp` (older items
    above that name `/tmp/codenamemeep` are superseded); booru links must be
    http(s); the installer pins matugen 4.2.0 and Real-ESRGAN by sha256. Left
    open: blocking `runCapture` calls (nmcli, pidof, pactl) with no timeout,
    the Wi-Fi password in nmcli's argv, unhashed font and pip downloads.
43. **Check for updates.** Done. About's "Update codenamemeep" (item 36) is now
    "Check for updates": `update.sh check`, then Yes/No, then `update.sh apply`
    detached (it outlives the window) running `install.sh --all`, with progress
    read back from `$XDG_RUNTIME_DIR/codenamemeep/update-status`.
44. **Two power profiles, laptops only.** Done. Replaces the QML's three-way
    cycle: `services/power` detects the laptop and its GPUs from /sys, the
    daemon sets the profile and launch environment and writes the GPU part of
    settings.lua.
45. **Balanced profile.** Done. A third state between the two: `balanced` with no
    GPU forced, as the machine behaves without the shell. The toggle cycles
    Balanced, Energy Saver, Performance.
46. **"install " search.** Done. Not in the QML. `scripts/packages.sh` follows
    portage-search-tv's list-into-`fzf` pipeline for Arch and Gentoo;
    `services/packages` builds the install command.
47. **Wallpaper selector.** Done. `selector/` ports the QML panel as a panel
    view; thumbnails come from the wallpaper decode helper, only for cells on
    screen, instead of the thumbnail scripts. "/" with no search is not typed,
    and Left and Right always move the grid.
