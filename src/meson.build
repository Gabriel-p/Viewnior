viewnior_sources = files(
  'main.c',
  'uni-exiv2.cpp',
  'uni-image-view.c',
  'uni-nav.c',
  'uni-texture.c',
  'vnr-crop.c',
  'vnr-file.c',
  'vnr-image.c',
  'vnr-message-area.c',
  'vnr-prefs.c',
  'vnr-properties-dialog.c',
  'vnr-webp.c',
  'vnr-window.c',
)

executable(
  'viewnior',
  viewnior_sources, viewnior_resources,
  include_directories: viewnior_include_dirs,
  dependencies: viewnior_deps,
  install: true
)
