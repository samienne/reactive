libr3src = [
  'src/batching.cpp',
  'src/boxes.cpp',
  'src/content.cpp',
  'src/driver.cpp',
  'src/drawlist.cpp',
  'src/forwardpass.cpp',
  'src/ground.cpp',
  'src/marks.cpp',
  'src/material.cpp',
  'src/mesh.cpp',
  'src/playback.cpp',
  'src/provider.cpp',
  'src/renderer.cpp',
  'src/shadow.cpp',
  'src/skeleton.cpp',
  'src/snapshot.cpp',
  'src/track.cpp',
  'src/view.cpp',
  ]

libr3 = library(
  'r3',
  libr3src,
  include_directories: include_directories('include', 'src'),
  dependencies: [libasedep, libbqdep],
  cpp_args: ['-DR3_EXPORT_SYMBOLS'],
  gnu_symbol_visibility: 'hidden'
  )

libr3dep = declare_dependency(
  link_with: libr3,
  dependencies: [libasedep, libbqdep],
  include_directories: include_directories('include')
  )

r3test = executable('r3test',
  'test/batchingtest.cpp',
  'test/batchtest.cpp',
  'test/contenttest.cpp',
  'test/drawlisttest.cpp',
  'test/markstest.cpp',
  'test/ownedcachetest.cpp',
  'test/playbacktest.cpp',
  'test/shadowtest.cpp',
  'test/skeletontest.cpp',
  'test/snapshottest.cpp',
  'test/sourcetest.cpp',
  'test/tracktest.cpp',
  'test/viewtest.cpp',
  files('src/batching.cpp'),
  include_directories: include_directories('src'),
  dependencies: [libr3dep, gtestdep],
  )

test('r3', r3test, timeout: 1200,
  args: ['--gtest_output=xml:' + meson.current_build_dir() / 'test_detail.xml'],
  workdir: meson.project_source_root())
