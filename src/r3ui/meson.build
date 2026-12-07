libr3ui = library(
  'r3ui',
  'src/view.cpp',
  include_directories: include_directories('include'),
  dependencies: [libbquidep, libr3dep],
  cpp_args: ['-DR3UI_EXPORT_SYMBOLS'],
  gnu_symbol_visibility: 'hidden'
  )

libr3uidep = declare_dependency(
  link_with: libr3ui,
  dependencies: [libbquidep, libr3dep],
  include_directories: include_directories('include')
  )
