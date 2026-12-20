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
2. **Bar/daemon base.** Minimal bar window layout, clock, workspaces, quick toggles —
   geometry and behavior from `ii/`, not from `end4pC`. One panel family first;
   additional bar styles later.
3. **Left sidebar host.** `SidebarLeft.qml` + `SidebarLeftContent.qml`: two tabs
   (Anime, Converter), Ctrl+PageUp/Down tab switching, file-dialog guard, custom-size
   overlay click-to-commit.
4. **Booru service.** `services/Booru.qml` + `BooruResponseData.qml`: yande.re,
   Konachan, Zerochan, Danbooru, Gelbooru; tag suggestions, pagination, NSFW state,
   `/key` API suffix persisted, HTTP via `curl` (no QML `XMLHttpRequest`).
5. **Anime tab.** `Anime.qml`, `BooruImage.qml`, `BooruResponse.qml`,
   `MaterialLoadingIndicator.qml`: `/mode /clear /next /safe /lewd /key` commands,
   `sample_url` previews, curl `Referer` hotlink fix, mpv video playback.
6. **Converter container + AudioConverter.** `Converter.qml`, `AudioConverter.qml`:
   ffmpeg/lame encoder detection, drag-and-drop, progress, cancelable process groups.
7. **ImageConverter.** Modes convert/resize; full-size picker; stacked X/Y/lock/resize/cancel
   controls; live ratio-stretch preview; GIF frame splitting into a sibling folder with
   format fallback notice; real-ESRGAN upscale hook; mixed-drop queue ordering.
8. **VideoCompressor.** `VideoCompressor.qml`: ffprobe duration, two-pass libx264,
   progress parsing, custom-size editor, process-group cancel, drag-and-drop.
9. **Overlay base + FloatingImage.** `StyledOverlayWidget.qml` (resizable, transparency
   slider) and `floatingImage/FloatingImage.qml` (local file vs URL, wheel zoom,
   persisted size/opacity, image downloader).
10. **Night light + idle inhibitor.** `Hyprsunset.qml` kill/restart + auto-off fix;
    `Idle.qml` with keep-awake **default-on** and the live-config 1×1 mapped surface
    (the 0×0 window silently failed).
11. **SystemInfo + About + Gentoo.** Quote-agnostic `/etc/os-release` parsing, icon
    resolved from the project's `assets/icons/`, `gentoo-symbolic.svg`.
12. **Settings, translations, desktop scripts.** `InterfaceConfig.qml` toggles,
    `en_US.json` strings, `keybinds.lua` (Super-catchall fix), eza/Kitty fix docs,
    installer file map.
13. **Parity, tests, docs.** `meson test -C build`, confirm no AI paths remain,
    README documenting modules and build, final commit.

## Deferred / decision points

- `libsystemd` is not installed in this environment. D-Bus-backed notifications, tray,
  and polkit are out of scope for the scaffold; add `systemd-libs` or a libdbus fallback
  when those modules are ported.
- The `waffle` panel family is not part of the custom delta; its equivalent styling can
  be added after the `ii` family behavior is complete.
