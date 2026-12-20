project('codenamemeep', ['c', 'cpp'],
  version: '0.1.0',
  default_options: ['cpp_std=c++20', 'warning_level=2'],
)

fs = import('fs')

wayland_client = dependency('wayland-client')
cairo = dependency('cairo')
pangocairo = dependency('pangocairo')
harfbuzz = dependency('harfbuzz')
nlohmann_json = dependency('nlohmann_json')
scanner = find_program('wayland-scanner')

xdg_xml = '/usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml'
layer_xml = meson.project_source_root() / 'protocols/wlr-layer-shell-unstable-v1.xml'

generated = []
foreach xml : [xdg_xml, layer_xml]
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

bar_sources = files(
  'src/bar/hyprland.cpp',
  'src/bar/layout.cpp',
  'src/bar/process.cpp',
  'src/bar/render.cpp',
  'src/bar/svgicon.cpp',
  'src/bar/system.cpp',
)

bar_lib = static_library('bar',
  bar_sources,
  dependencies: [foundation_dep, cairo, pangocairo, harfbuzz],
  include_directories: include_directories('src'),
)

bar_dep = declare_dependency(
  link_with: bar_lib,
  include_directories: include_directories('src'),
  dependencies: [foundation_dep, cairo, pangocairo, harfbuzz],
)

executable('codenamemeep',
  'src/main.cpp',
  generated,
  dependencies: [wayland_client, bar_dep],
)

foundation_test = executable('foundation-test',
  'tests/foundation_test.cpp',
  dependencies: [foundation_dep],
)
test('foundation', foundation_test)

bar_test = executable('bar-test',
  'tests/bar_test.cpp',
  dependencies: [bar_dep],
)
test('bar', bar_test)

install_data(
  'data/config.default.json',
  'data/states.default.json',
  install_dir: join_paths(get_option('datadir'), 'codenamemeep'),
)
install_data('data/translations/en_US.json',
  install_dir: join_paths(get_option('datadir'), 'codenamemeep', 'translations'),
)

install_subdir('assets/icons',
  install_dir: join_paths(get_option('datadir'), 'codenamemeep'),
)
