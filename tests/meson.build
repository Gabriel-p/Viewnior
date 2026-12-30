test_image = executable(
  'test-image',
  'test-image.c',
  '../src/vnr-image.c',
  '../src/vnr-file.c',
  '../src/vnr-webp.c',
  '../src/uni-exiv2.cpp',
  '../src/uni-texture.c',
  include_directories: [viewnior_include_dirs, include_directories('../src')],
  dependencies: viewnior_deps
)
test('image', test_image)
