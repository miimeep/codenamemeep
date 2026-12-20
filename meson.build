project('codenamemeep', ['c', 'cpp'],
  version: '0.1.0',
  default_options: ['cpp_std=c++20', 'warning_level=2'],
)

fs = import('fs')

wayland_client = dependency('wayland-client')
cairo = dependency('cairo')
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

executable('codenamemeep',
  'src/main.cpp',
  generated,
  dependencies: [wayland_client, cairo],
)
