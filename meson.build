project('viewnior', 'c', 'cpp',
  version: '2.2',
  license: 'GPL-3.0-or-later',
  meson_version: '>= 0.62.0',
  default_options: [
    'buildtype=debugoptimized',
    'c_std=gnu11',
    'cpp_std=c++17',
    'warning_level=2',
    'b_ndebug=if-release',
  ]
)

app_id = 'io.github.gabriel_p.Viewnior'

add_project_arguments('-Wno-unused-parameter', language: ['c', 'cpp'])
# Exiv2 0.27 has std::auto_ptr in its headers
add_project_arguments('-Wno-deprecated-declarations', language: 'cpp')
add_project_arguments('-Wno-missing-field-initializers', language: 'c')

prefix = get_option('prefix')
datadir = get_option('datadir')

gnome = import('gnome')
i18n = import('i18n')

viewnior_deps = [
  dependency('gtk4', version: '>= 4.12'),
  dependency('gdk-pixbuf-2.0', version: '>= 2.40'),
  dependency('exiv2', version: '>= 0.27'),
  dependency('libwebp', version: '>= 1.0'),
  dependency('libwebpdemux', version: '>= 1.0'),
  dependency('libwebpmux', version: '>= 1.0'),
  meson.get_compiler('c').find_library('m', required: false),
]

conf = configuration_data()
conf.set_quoted('VERSION', meson.project_version())
conf.set_quoted('PACKAGE', 'viewnior')
conf.set_quoted('PACKAGE_STRING', 'viewnior ' + meson.project_version())
conf.set_quoted('GETTEXT_PACKAGE', 'viewnior')
conf.set_quoted('PACKAGE_LOCALE_DIR', prefix / get_option('localedir'))
conf.set_quoted('APP_ID', app_id)
conf.set_quoted('RESOURCE_PATH', '/' + app_id.replace('.', '/'))
configure_file(output: 'config.h', configuration: conf)

viewnior_include_dirs = include_directories('.')

subdir('po')
subdir('data')
subdir('man')
subdir('src')
subdir('tests')

gnome.post_install(
  gtk_update_icon_cache: true,
  update_desktop_database: true
)
