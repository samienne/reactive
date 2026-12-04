if is_variable('libsynthanimdep')
  animviewsrc = files(
    '../r3shot/crowd.cpp',
    'debugmarks.cpp',
    'ghosts.cpp',
    'glue.cpp',
    'scene.cpp',
    'trajfile.cpp',
    )
  animviewinc = include_directories('.', '../r3shot')

  executable('animview',
    'main.cpp',
    animviewsrc,
    include_directories: animviewinc,
    dependencies: [libr3uidep, libsynthanimdep],
    )

  animviewtest = executable('animviewtest',
    'test/debugmarkstest.cpp',
    'test/ghoststest.cpp',
    'test/gluetest.cpp',
    'test/scenetest.cpp',
    'test/trajfiletest.cpp',
    animviewsrc,
    include_directories: animviewinc,
    dependencies: [libr3dep, libsynthanimdep, gtestdep],
    )

  test('animview', animviewtest, timeout: 1200,
    args: ['--gtest_output=xml:' + meson.current_build_dir() / 'test_detail.xml'],
    workdir: meson.project_source_root())
endif
