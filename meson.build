project('codenamemeep', ['c', 'cpp'],
  version: '0.1.0',
  default_options: ['cpp_std=c++20', 'warning_level=2'],
)

fs = import('fs')

wayland_client = dependency('wayland-client')
cairo = dependency('cairo')
pangocairo = dependency('pangocairo')
pangoft2 = dependency('pangoft2')
fontconfig = dependency('fontconfig')
harfbuzz = dependency('harfbuzz')
xkbcommon = dependency('xkbcommon')
nlohmann_json = dependency('nlohmann_json')

# Hardening: the binary reads untrusted replies and images, and is the lock screen's PAM helper.
cxx = meson.get_compiler('cpp')
add_project_arguments(cxx.get_supported_arguments('-fstack-protector-strong', '-fstack-clash-protection', '-fcf-protection=full'),
  language: ['c', 'cpp'])
add_project_link_arguments(cxx.get_supported_link_arguments('-Wl,-z,relro', '-Wl,-z,now'), language: ['c', 'cpp'])
if get_option('optimization') not in ['0', 'g']
  add_project_arguments('-U_FORTIFY_SOURCE', '-D_FORTIFY_SOURCE=3', language: ['c', 'cpp'])
endif
scanner = find_program('wayland-scanner')

# Protocol XML only (build time); no runtime libraries.
wayland_protocols_dir = dependency('wayland-protocols').get_variable(pkgconfig: 'pkgdatadir')
hyprland_protocols_dir = dependency('hyprland-protocols').get_variable(pkgconfig: 'pkgdatadir')
xdg_xml = wayland_protocols_dir / 'stable/xdg-shell/xdg-shell.xml'
layer_xml = meson.project_source_root() / 'protocols/wlr-layer-shell-unstable-v1.xml'
# The on-screen keyboard's keys (wlroots, MIT; Hyprland implements it).
virtual_keyboard_xml = meson.project_source_root() / 'protocols/virtual-keyboard-unstable-v1.xml'
focus_grab_xml = hyprland_protocols_dir / 'protocols/hyprland-focus-grab-v1.xml'
global_shortcuts_xml = hyprland_protocols_dir / 'protocols/hyprland-global-shortcuts-v1.xml'
toplevel_export_xml = hyprland_protocols_dir / 'protocols/hyprland-toplevel-export-v1.xml'
cursor_shape_xml = wayland_protocols_dir / 'staging/cursor-shape/cursor-shape-v1.xml'

generated = []
viewporter_xml = wayland_protocols_dir / 'stable/viewporter/viewporter.xml'
alpha_modifier_xml = wayland_protocols_dir / 'staging/alpha-modifier/alpha-modifier-v1.xml'
idle_inhibit_xml = wayland_protocols_dir / 'unstable/idle-inhibit/idle-inhibit-unstable-v1.xml'
session_lock_xml = wayland_protocols_dir / 'staging/ext-session-lock/ext-session-lock-v1.xml'
foreach xml : [xdg_xml, layer_xml, virtual_keyboard_xml, focus_grab_xml, global_shortcuts_xml, toplevel_export_xml, cursor_shape_xml, viewporter_xml, idle_inhibit_xml, alpha_modifier_xml, session_lock_xml]
  name = fs.stem(xml)
  generated += custom_target(name + '-header',
    input: xml,
    output: name + '-client-protocol.h',
    command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
  generated += custom_target(name + '-code',
    input: xml,
    output: name + '-protocol.c',
    command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'])
endforeach

foundation_args = [
  '-DCODENAMEME_SOURCE_ROOT="@0@"'.format(meson.project_source_root()),
  '-DCODENAMEME_DATADIR="@0@"'.format(
    join_paths(get_option('prefix'), get_option('datadir'), 'codenamemeep')),
]

foundation_sources = files(
  'src/foundation/paths.cpp',
  'src/foundation/store.cpp',
  'src/foundation/color.cpp',
  'src/foundation/theme.cpp',
  'src/foundation/config.cpp',
  'src/foundation/persistent.cpp',
  'src/foundation/i18n.cpp',
  'src/foundation/sysinfo.cpp',
  'src/foundation/watch.cpp',
  'src/foundation/hyprsettings.cpp',
)

foundation = static_library('foundation',
  foundation_sources,
  dependencies: [nlohmann_json],
  include_directories: include_directories('src'),
  cpp_args: foundation_args,
)

foundation_dep = declare_dependency(
  link_with: foundation,
  include_directories: include_directories('src'),
  dependencies: [nlohmann_json],
  compile_args: foundation_args,
)

# Preview decoding only (scaled decodes); PNG goes through cairo.
libjpeg = dependency('libjpeg')
libwebp = dependency('libwebp')
# Wallpaper decoding row by row (cairo's own PNG reader holds the full image).
libpng = dependency('libpng')
# GIF playback (FloatingImage's AnimatedImage); giflib ships no pkg-config file.
giflib = dependency('giflib', required: false)
if not giflib.found()
  giflib = meson.get_compiler('cpp').find_library('gif')
endif
ui_lib = static_library('ui',
  files('src/ui/types.cpp', 'src/ui/paint.cpp', 'src/ui/shapes.cpp',
  'src/ui/loading.cpp', 'src/ui/textedit.cpp', 'src/rightbar/lineedit.cpp', 'src/ui/image.cpp', 'src/ui/gif.cpp',
  'src/ui/anim.cpp', 'src/ui/effects.cpp', 'src/ui/cover.cpp', 'src/ui/blur.cpp'),
  dependencies: [foundation_dep, cairo, pangocairo, fontconfig, harfbuzz, libjpeg, libwebp, libpng, giflib],
  include_directories: include_directories('src'),
  # Its pixel loops (blur, image scaling) run within animation frames.
  override_options: ['optimization=2'],
)

ui_dep = declare_dependency(
  link_with: ui_lib,
  include_directories: include_directories('src'),
  dependencies: [foundation_dep, cairo, pangocairo, fontconfig, harfbuzz, libjpeg, libwebp, libpng, giflib],
)

glib = dependency('glib-2.0')
# sd-bus: elogind or systemd, whichever the system runs. Include it as
# <systemd/sd-bus.h>: that path exists with both (see services/dbus.h).
sdbus = dependency('libelogind', 'libsystemd')

services_lib = static_library('services',
  files('src/services/booru.cpp', 'src/services/http.cpp', 'src/services/previews.cpp', 'src/services/audioconvert.cpp', 'src/services/filedialog.cpp',
  'src/services/imageconvert.cpp', 'src/services/videocompress.cpp', 'src/bar/process.cpp',
  'src/services/nightlight.cpp', 'src/services/brightness.cpp', 'src/services/idle.cpp', 'src/services/power.cpp', 'src/services/packages.cpp',
  'src/services/shortcuts.cpp', 'src/services/wallpaper.cpp', 'src/services/apps.cpp', 'src/services/dbus.cpp', 'src/services/mpris.cpp',
  'src/services/notifications.cpp', 'src/services/bluez.cpp', 'src/services/wifi.cpp', 'src/services/todo.cpp', 'src/services/timer.cpp', 'src/services/tray.cpp', 'src/services/dbusmenu.cpp', 'src/services/songrec.cpp', 'src/services/weather.cpp',
  'src/bar/hyprland.cpp'),
  dependencies: [ui_dep, glib, sdbus],
  include_directories: include_directories('src'),
)

services_dep = declare_dependency(
  link_with: services_lib,
  include_directories: include_directories('src'),
  dependencies: [ui_dep, glib, sdbus],
)

bar_sources = files(
  'src/bar/layout.cpp',
  'src/bar/render.cpp',
  'src/bar/svgicon.cpp',
  'src/bar/system.cpp',
  'src/bar/workspaceicons.cpp',
  'src/bar/trayview.cpp', 'src/bar/traymenu.cpp', 'src/bar/hoverpopup.cpp', 'src/bar/iconcache.cpp',
)

bar_lib = static_library('bar',
  bar_sources,
  dependencies: [ui_dep, services_dep],
  include_directories: include_directories('src'),
)

bar_dep = declare_dependency(
  link_with: bar_lib,
  include_directories: include_directories('src'),
  dependencies: [ui_dep, services_dep],
)

sidebar_lib = static_library('sidebar',
  files('src/sidebar/left.cpp', 'src/sidebar/left_render.cpp', 'src/sidebar/anime.cpp',
        'src/sidebar/anime_render.cpp', 'src/sidebar/converter.cpp', 'src/sidebar/converter_render.cpp',
        'src/sidebar/convwidgets.cpp', 'src/sidebar/imageconv.cpp', 'src/sidebar/imageconv_render.cpp',
        'src/sidebar/videocomp.cpp', 'src/sidebar/videocomp_render.cpp'),
  dependencies: [ui_dep, services_dep, xkbcommon],
  include_directories: include_directories('src'),
)

sidebar_dep = declare_dependency(
  link_with: sidebar_lib,
  include_directories: include_directories('src'),
  dependencies: [ui_dep, services_dep, xkbcommon],
)

overlay_lib = static_library('overlay',
  files('src/overlay/overlay.cpp', 'src/overlay/overlay_render.cpp', 'src/overlay/floatingimage.cpp',
        'src/overlay/widgets.cpp', 'src/overlay/util.cpp', 'src/overlay/crosshair.cpp',
        'src/overlay/recorder.cpp', 'src/overlay/resources.cpp', 'src/overlay/notes.cpp',
        'src/overlay/volumemixer.cpp', 'src/overlay/mixerview.cpp', 'src/overlay/appicons.cpp', 'src/overlay/fuzzysort.cpp'),
  dependencies: [ui_dep, services_dep, bar_dep, sidebar_dep, xkbcommon],
  include_directories: include_directories('src'),
)

overlay_dep = declare_dependency(
  link_with: overlay_lib,
  include_directories: include_directories('src'),
  dependencies: [ui_dep, services_dep, bar_dep, sidebar_dep, xkbcommon],
)

media_lib = static_library('media',
  files('src/media/mediacontrols.cpp', 'src/media/coverart.cpp'),
  dependencies: [ui_dep, services_dep],
  include_directories: include_directories('src'),
)

media_dep = declare_dependency(
  link_with: media_lib,
  include_directories: include_directories('src'),
  dependencies: [ui_dep, services_dep],
)

osd_lib = static_library('osd',
  files('src/osd/osd.cpp'),
  dependencies: [ui_dep],
  include_directories: include_directories('src'),
)

osd_dep = declare_dependency(
  link_with: osd_lib,
  include_directories: include_directories('src'),
  dependencies: [ui_dep],
)

notifications_lib = static_library('notifications',
  files('src/notifications/popup.cpp', 'src/notifications/text.cpp'),
  dependencies: [ui_dep, services_dep, media_dep, overlay_dep],
  include_directories: include_directories('src'),
)

notifications_dep = declare_dependency(
  link_with: notifications_lib,
  include_directories: include_directories('src'),
  dependencies: [ui_dep, services_dep, media_dep, overlay_dep],
)

settings_lib = static_library('settings',
  files('src/settings/settings.cpp', 'src/settings/about.cpp', 'src/settings/form.cpp',
        'src/settings/interfacepage.cpp', 'src/settings/pages.cpp', 'src/settings/hyprpages.cpp'),
  dependencies: [ui_dep, overlay_dep, sidebar_dep, services_dep, xkbcommon],
  include_directories: include_directories('src'),
)

settings_dep = declare_dependency(
  link_with: settings_lib,
  include_directories: include_directories('src'),
  dependencies: [ui_dep, overlay_dep, xkbcommon],
)

rightbar_lib = static_library('rightbar',
  files('src/rightbar/panelui.cpp', 'src/rightbar/toggleservice.cpp', 'src/rightbar/quickpanel.cpp',
        'src/rightbar/right.cpp', 'src/rightbar/dialogs.cpp', 'src/rightbar/bottom.cpp', 'src/rightbar/todotab.cpp', 'src/rightbar/timertab.cpp'),
  dependencies: [ui_dep, services_dep, bar_dep, sidebar_dep, overlay_dep, notifications_dep, xkbcommon],
  include_directories: include_directories('src'),
)

rightbar_dep = declare_dependency(
  link_with: rightbar_lib,
  include_directories: include_directories('src'),
  dependencies: [ui_dep, services_dep, bar_dep, sidebar_dep, overlay_dep, notifications_dep, xkbcommon],
)

overview_lib = static_library('overview',
  files('src/overview/apps.cpp', 'src/overview/launcher.cpp', 'src/overview/clipthumbs.cpp', 'src/overview/searchview.cpp', 'src/overview/overview.cpp', 'src/overview/workspaces.cpp'),
  dependencies: [ui_dep, services_dep, sidebar_dep, overlay_dep, rightbar_dep, xkbcommon],
  include_directories: include_directories('src'),
)

overview_dep = declare_dependency(
  link_with: overview_lib,
  include_directories: include_directories('src'),
  dependencies: [ui_dep, services_dep, sidebar_dep, overlay_dep, rightbar_dep, xkbcommon],
)

region_lib = static_library('region',
  files('src/region/region.cpp', 'src/region/annotate.cpp'),
  dependencies: [ui_dep, sidebar_dep, overlay_dep, rightbar_dep, xkbcommon],
  include_directories: include_directories('src'),
)

region_dep = declare_dependency(
  link_with: region_lib,
  include_directories: include_directories('src'),
  dependencies: [ui_dep, sidebar_dep, overlay_dep, rightbar_dep, xkbcommon],
)

osk_lib = static_library('osk',
  files('src/osk/osk.cpp', 'src/session/session.cpp', 'src/cheatsheet/cheatsheet.cpp'),
  dependencies: [ui_dep, nlohmann_json],
  include_directories: include_directories('src'),
)
osk_dep = declare_dependency(
  link_with: osk_lib,
  include_directories: include_directories('src'),
  dependencies: [ui_dep, nlohmann_json],
)

# The dock, the background widgets and the waffle family: views on the
# generic panel host (ui/panelview.h).
panels_lib = static_library('panels',
  files('src/dock/dock.cpp', 'src/background/widgets.cpp', 'src/selector/selector.cpp', 'src/waffle/kit.cpp', 'src/waffle/taskbar.cpp', 'src/waffle/startmenu.cpp', 'src/waffle/actioncenter.cpp', 'src/waffle/notificationcenter.cpp'),
  dependencies: [ui_dep, services_dep, bar_dep, overview_dep, rightbar_dep, notifications_dep, nlohmann_json, xkbcommon],
  include_directories: include_directories('src'),
)

panels_dep = declare_dependency(
  link_with: panels_lib,
  include_directories: include_directories('src'),
  dependencies: [ui_dep, services_dep, bar_dep, overview_dep, rightbar_dep, notifications_dep, nlohmann_json, xkbcommon],
)

# The lock screen's drawing (LockSurface.qml); no Wayland, no PAM.
lock_lib = static_library('lock',
  files('src/lock/view.cpp'),
  dependencies: [ui_dep, panels_dep, xkbcommon],
  include_directories: include_directories('src'),
  override_options: ['optimization=2'],
)
lock_dep = declare_dependency(
  link_with: lock_lib,
  include_directories: include_directories('src'),
  dependencies: [ui_dep, panels_dep, xkbcommon],
)
pam = meson.get_compiler('cpp').find_library('pam')

executable('codenamemeep',
  'src/main.cpp',
  'src/ui/keyboard.cpp',
  'src/ui/shm.cpp',
  'src/lock/locker.cpp',
  'src/lock/auth.cpp',
  generated,
  cpp_args: foundation_args,
  dependencies: [wayland_client, pangoft2, region_dep, bar_dep, sidebar_dep, services_dep, overlay_dep, settings_dep, media_dep, osd_dep, notifications_dep, rightbar_dep, overview_dep, osk_dep, panels_dep, lock_dep, pam, xkbcommon],
  install: true,
)

foundation_test = executable('foundation-test',
  'tests/foundation_test.cpp',
  dependencies: [foundation_dep],
)
test('foundation', foundation_test)

lock_test = executable('lock-test',
  'tests/lock_test.cpp',
  dependencies: [lock_dep],
)
test('lock', lock_test)

bar_test = executable('bar-test',
  'tests/bar_test.cpp',
  dependencies: [bar_dep],
)
test('bar', bar_test)

tray_test = executable('tray-test',
  'tests/tray_test.cpp',
  dependencies: [bar_dep, sidebar_dep],  # traymenu uses qtCenterOffset/qtSymbolWidth
)
test('tray', tray_test)

sidebar_test = executable('sidebar-test',
  'tests/sidebar_test.cpp',
  dependencies: [bar_dep, sidebar_dep],
)
test('sidebar', sidebar_test)

install_data(
  'data/config.default.json',
  'data/states.default.json',
  'data/miipium.png',
  install_dir: join_paths(get_option('datadir'), 'codenamemeep'),
)
install_data(
  'data/translations/de_DE.json',
  'data/translations/en_US.json',
  'data/translations/es_MX.json',
  'data/translations/fr_FR.json',
  'data/translations/he_HE.json',
  'data/translations/id_ID.json',
  'data/translations/it_IT.json',
  'data/translations/ja_JP.json',
  'data/translations/pt_BR.json',
  'data/translations/ru_RU.json',
  'data/translations/tr_TR.json',
  'data/translations/uk_UA.json',
  'data/translations/vi_VN.json',
  'data/translations/zh_CN.json',
  install_dir: join_paths(get_option('datadir'), 'codenamemeep', 'translations'),
)

install_data('data/cava/raw_output_config.txt',
  install_dir: join_paths(get_option('datadir'), 'codenamemeep', 'cava'),
)

install_subdir('assets/icons',
  install_dir: join_paths(get_option('datadir'), 'codenamemeep'),
)
install_data('data/lock/pam/fprintd.conf',
  install_dir: join_paths(get_option('datadir'), 'codenamemeep', 'lock', 'pam'),
)
# What a fresh system needs without the ii rice: helper scripts, the matugen
# config, the default wallpaper and colours, and the standalone Hyprland config.
install_data('data/osk/layouts.json',
  install_dir: join_paths(get_option('datadir'), 'codenamemeep', 'osk'),
)
install_data('data/colors.default.json',
  install_dir: join_paths(get_option('datadir'), 'codenamemeep'),
)
foreach dir : ['scripts', 'matugen', 'wallpapers', 'hypr', 'dots']
  install_subdir('data/' + dir,
    install_dir: join_paths(get_option('datadir'), 'codenamemeep'),
  )
endforeach

booru_test = executable('booru-test',
  'tests/booru_test.cpp',
  dependencies: [services_dep],
)
test('booru', booru_test)
anime_test = executable('anime-test',
  'tests/anime_test.cpp',
  dependencies: [sidebar_dep, services_dep],
)
test('anime', anime_test)

converter_test = executable('converter-test',
  'tests/converter_test.cpp',
  dependencies: [sidebar_dep, services_dep],
)
test('converter', converter_test)

imageconv_test = executable('imageconv-test',
  'tests/imageconv_test.cpp',
  dependencies: [sidebar_dep, services_dep],
)
test('imageconv', imageconv_test)

videocomp_test = executable('videocomp-test',
  'tests/videocomp_test.cpp',
  dependencies: [sidebar_dep, services_dep],
)
test('videocomp', videocomp_test)

overlay_test = executable('overlay-test',
  'tests/overlay_test.cpp',
  dependencies: [overlay_dep],
)
test('overlay', overlay_test)

overlay_widgets_test = executable('overlay-widgets-test',
  'tests/overlay_widgets_test.cpp',
  dependencies: [overlay_dep],
)
test('overlay-widgets', overlay_widgets_test)

lighting_test = executable('lighting-test',
  'tests/lighting_test.cpp',
  dependencies: [services_dep],
)
test('lighting', lighting_test)

shortcuts_test = executable('shortcuts-test',
  'tests/shortcuts_test.cpp',
  dependencies: [services_dep],
  cpp_args: ['-DCODENAMEME_SOURCE_ROOT="@0@"'.format(meson.project_source_root())],
)
test('shortcuts', shortcuts_test)

settings_test = executable('settings-test',
  'tests/settings_test.cpp',
  dependencies: [settings_dep],
  cpp_args: foundation_args,
)
test('settings', settings_test)

hyprsettings_test = executable('hyprsettings-test',
  'tests/hyprsettings_test.cpp',
  dependencies: [services_dep],
)
test('hyprsettings', hyprsettings_test)

anim_test = executable('anim-test',
  'tests/anim_test.cpp',
  dependencies: [bar_dep, sidebar_dep],
  cpp_args: ['-DCODENAMEME_SOURCE_ROOT="@0@"'.format(meson.project_source_root())],
)
test('anim', anim_test)

wallpaper_test = executable('wallpaper-test',
  'tests/wallpaper_test.cpp',
  dependencies: [services_dep],
)
test('wallpaper', wallpaper_test)

mpris_test = executable('mpris-test',
  'tests/mpris_test.cpp',
  dependencies: [services_dep],
)
test('mpris', mpris_test)

mediacontrols_test = executable('mediacontrols-test',
  'tests/mediacontrols_test.cpp',
  dependencies: [media_dep],
)
test('mediacontrols', mediacontrols_test)

notifications_test = executable('notifications-test',
  'tests/notifications_test.cpp',
  dependencies: [services_dep],
)
test('notifications', notifications_test)

notificationpopup_test = executable('notificationpopup-test',
  'tests/notificationpopup_test.cpp',
  dependencies: [notifications_dep],
)
test('notificationpopup', notificationpopup_test)

osd_test = executable('osd-test',
  'tests/osd_test.cpp',
  dependencies: [osd_dep, services_dep],
)
test('osd', osd_test)

rightbar_test = executable('rightbar-test',
  'tests/rightbar_test.cpp',
  dependencies: [rightbar_dep],
  cpp_args: foundation_args,
)
test('rightbar', rightbar_test)

overview_test = executable('overview-test',
  'tests/overview_test.cpp',
  dependencies: [overview_dep],
)
test('overview', overview_test)

shell_test = executable('shell-test',
  'tests/shell_test.cpp',
  dependencies: [bar_dep, osk_dep, services_dep, xkbcommon],
  cpp_args: foundation_args,
)
test('shell', shell_test)
emoji_font_test = executable('emoji-font-test', 'tests/emoji_font_test.cpp', dependencies: [ui_dep, fontconfig])
test('emoji-font', emoji_font_test)
test('selector', executable('selector-test', 'tests/selector_test.cpp', dependencies: [panels_dep]))
test('power', executable('power-test', 'tests/power_test.cpp', dependencies: [services_dep]))
test('dots', find_program('bash'), args: [files('tests/dots_test.sh'), meson.project_source_root()])
test('update', find_program('bash'), args: [files('tests/update_test.sh'), meson.project_source_root()])

region_test = executable('region-test',
  'tests/region_test.cpp',
  dependencies: [region_dep],
)
test('region', region_test)
test('no-ai-no-qs', find_program('tests/no_ai_no_qs.sh'), args: [meson.project_source_root()])

panels_test = executable('panels-test',
  'tests/panels_test.cpp',
  dependencies: [panels_dep],
  cpp_args: foundation_args,
)
test('panels', panels_test)
