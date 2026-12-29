subdir('icons')

viewnior_resources = gnome.compile_resources(
  'viewnior-resources',
  'viewnior.gresource.xml',
  c_name: 'viewnior'
)

install_data(
  'viewnior.metainfo.xml',
  rename: app_id + '.metainfo.xml',
  install_dir: datadir / 'metainfo'
)

desktop = i18n.merge_file(
  input: 'viewnior.desktop.in',
  output: app_id + '.desktop',
  type: 'desktop',
  po_dir: '../po',
  install: true,
  install_dir: datadir / 'applications'
)

desktop_file_validate = find_program('desktop-file-validate', required: false)
if desktop_file_validate.found()
  test(
    'validate-desktop',
    desktop_file_validate,
    args: [desktop]
  )
endif
