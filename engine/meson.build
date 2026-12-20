ublock_dir = get_option('ublock_dir')
if ublock_dir == ''
  error('Set ublock_dir to official full uBlock Origin.')
endif
engine_resource = gnome.compile_resources('gnosis-engine-resources',
  'data/engine.gresource.xml', c_name: 'gnosis_engine', source_dir: 'data')
engine_includes = include_directories('.', 'select')
integration_dir = developer_mode ? meson.current_source_dir() / 'data/native-integration' : pkgdatadir / 'native-integration'
scanner = find_program('wayland-scanner')
protocol_dir = dependency('wayland-protocols').get_variable(pkgconfig: 'pkgdatadir')
compositor_protocols = []
foreach item : [
  ['staging/color-management/color-management-v1.xml', 'color-management-v1-protocol.h', 'server-header'],
  ['staging/cursor-shape/cursor-shape-v1.xml', 'cursor-shape-v1-protocol.h', 'server-header'],
  ['stable/xdg-shell/xdg-shell.xml', 'xdg-shell-protocol.h', 'server-header'],
  ['unstable/xdg-decoration/xdg-decoration-unstable-v1.xml', 'xdg-decoration-unstable-v1-protocol.h', 'server-header'],
  ['unstable/pointer-constraints/pointer-constraints-unstable-v1.xml', 'pointer-constraints-unstable-v1-protocol.h', 'server-header'],
  ['unstable/pointer-constraints/pointer-constraints-unstable-v1.xml', 'pointer-constraints-client.h', 'client-header'],
  ['unstable/pointer-constraints/pointer-constraints-unstable-v1.xml', 'pointer-constraints-code.c', 'private-code'],
  ['unstable/relative-pointer/relative-pointer-unstable-v1.xml', 'relative-pointer-client.h', 'client-header'],
  ['unstable/relative-pointer/relative-pointer-unstable-v1.xml', 'relative-pointer-code.c', 'private-code'],
]
  compositor_protocols += custom_target(item[1], input: protocol_dir / item[0], output: item[1], command: [scanner, item[2], '@INPUT@', '@OUTPUT@'])
endforeach
compositor_deps = [gtk_dep, json_glib_dep, libxml_dep, dependency('gio-unix-2.0'), dependency('wlroots-0.19'), dependency('wayland-server'), dependency('wayland-client'), dependency('xkbcommon'), dependency('libdrm'), dependency('glesv2'), dependency('pixman-1')]
compositor_lib = static_library('gnosis-compositor', ['brave/compositor.c', 'brave/wayland-source.c', 'brave/outer-pointer.c', 'brave/clipboard-bridge.c', 'brave/profile.c', compositor_protocols],
  dependencies: compositor_deps, c_args: ['-Wno-declaration-after-statement'], pic: true)
compositor_dep = declare_dependency(link_with: compositor_lib, dependencies: compositor_deps)
if get_option('unit_tests').enabled()
  session_preferences_test = executable('brave-session-preferences-test',
    ['tests/brave-session-preferences-test.c', 'brave/profile.c'],
    c_args: ['-Wno-declaration-after-statement'], dependencies: [glib_dep, json_glib_dep], include_directories: include_directories('.'))
  test('Brave backend session preferences', session_preferences_test)
  edge_swipe_test = executable('edge-swipe-test', 'tests/edge-swipe-test.c',
    include_directories: include_directories('brave'),
    dependencies: meson.get_compiler('c').find_library('m'), c_args: ['-UNDEBUG', '-Wno-declaration-after-statement'])
  test('Touch edge navigation', edge_swipe_test)
  wayland_source_test = executable('wayland-source-test',
    ['brave/wayland-source.c', 'tests/wayland-source-test.c'],
    c_args: ['-Wno-declaration-after-statement'],
    include_directories: include_directories('brave'),
    dependencies: [dependency('glib-2.0'), dependency('wayland-server')])
  test('Nested Wayland idle dispatch', wayland_source_test)
  foreach name : ['web-app-config', 'loopback']
    check = executable(name + '-test', 'tests/' + name + '-test.c',
      include_directories: include_directories('.'), dependencies: dependency('gio-2.0'))
    test(name, check)
  endforeach
endif
engine = static_library('gnosis-engine',
  ['brave/browser.cpp', 'brave/debug-adapters.cpp', 'ephy-engine-download.cpp', 'ephy-engine-authentication.cpp', 'ephy-engine-client-certificate.cpp', 'ephy-engine-extensions.cpp', 'ephy-engine-permission.cpp', 'ephy-engine-session.cpp', 'ephy-engine-response.cpp', 'ephy-engine-settings.cpp', 'ephy-engine-origin.cpp', 'ephy-engine-favicon.c', 'ephy-engine-view.cpp', 'ephy-engine-scheme.cpp', 'ephy-engine-print.cpp', 'select/browser.cpp',
   'select/policy.cpp', 'select/extensions.cpp'],
  include_directories: engine_includes,
  dependencies: [gtk_dep, libadwaita_dep, json_glib_dep, libsoup_dep, dependency('epoxy'), dependency('x11'), dependency('libqrencode'), compositor_dep],
  cpp_args: ['-DGNOSIS_UBLOCK_DIR="' + ublock_dir + '"',
    '-DGNOSIS_KEEPASSXC_DIR="' + get_option('keepassxc_dir') + '"',
    '-DGNOSIS_NATIVE_INTEGRATION_DIR="' + integration_dir + '"'],
  pic: true)
ephyengine_dep = declare_dependency(link_with: engine, include_directories: include_directories('.'), dependencies: [json_glib_dep])
install_subdir('data/native-integration', install_dir: pkgdatadir)
if get_option('unit_tests').enabled()
  test('Native extension popup owner', find_program('node'),
    args: [files('tests/popup-owner-test.js'), files('data/native-integration/popup-owner.js')])
  test('Brave navigation target adapter', find_program('node'),
    args: [files('tests/native-navigation-target-test.js'), files('data/native-integration/navigation-target.js')])
  test('KeePassXC shared associations', find_program('node'),
    args: [files('tests/keepassxc-pairing-test.js'), files('data/keepassxc/pairing.js')])
  pairing_store_test = executable('brave-keepassxc-pairing-store-test',
    ['tests/keepassxc-pairing-store-test.c', 'brave/profile.c'],
    include_directories: include_directories('.'), dependencies: [dependency('gio-2.0'), json_glib_dep], c_args: ['-UNDEBUG', '-Wno-declaration-after-statement'])
  test('KeePassXC association store', pairing_store_test)
  debug_adapters_test = executable('brave-debug-adapters-test',
    ['tests/brave-debug-adapters-test.cpp', 'brave/debug-adapters.cpp'],
    dependencies: [gtk_dep, json_glib_dep], include_directories: include_directories('.'))
  foreach mode : ['defaults', 'overrides', 'invalid']
    test('Brave debug adapters ' + mode, debug_adapters_test, args: [mode])
  endforeach
  private_profile_test = executable('brave-private-profile-test', 'tests/private-profile-test.cpp',
    dependencies: [glib_dep], include_directories: include_directories('.'), cpp_args: ['-UNDEBUG'])
  test('Brave private profile ownership', private_profile_test)
  bundled_extension_test = executable('brave-bundled-extension-test', 'tests/bundled-extension-test.cpp',
    dependencies: [glib_dep, json_glib_dep], include_directories: include_directories('.'), cpp_args: ['-UNDEBUG'])
  test('Brave bundled extension updates', bundled_extension_test)
  gtk_selection_test = executable('gtk-x11-selection-clear-test', 'tests/gtk-x11-selection-clear-test.cpp',
    dependencies: [gtk_dep, dependency('x11'), meson.get_compiler('cpp').find_library('dl')])
  test('GTK X11 stale selection ownership', find_program('python3'),
    args: [files('tools/check-native.py'), gtk_selection_test], timeout: 40, is_parallel: false)
  diagnostic_test = executable('diagnostic-process-test', 'tests/diagnostic-process-test.cpp')
  test('Diagnostic process failures', diagnostic_test)
  permission_test = executable('extension-permissions-test', 'tests/extension-permissions-test.cpp',
    dependencies: glib_dep, include_directories: include_directories('select'))
  test('Extension host permissions', permission_test)
  origin_test = executable('engine-origin-test', ['tests/origin-test.cpp', 'ephy-engine-origin.cpp'],
    dependencies: glib_dep, include_directories: engine_includes)
  test('Engine origins', origin_test)
  favicon_test = executable('engine-favicon-test', ['tests/favicon-test.c', 'ephy-engine-favicon.c'],
    dependencies: gtk_dep, include_directories: include_directories('.'))
  test('Engine favicon cache', favicon_test)
endif
