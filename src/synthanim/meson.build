threadsdep = dependency('threads')

libsynthanim = static_library('synthanim',
  'src/conditions.cpp',
  'src/cost.cpp',
  'src/dynamics.cpp',
  'src/episode.cpp',
  'src/model.cpp',
  'src/random.cpp',
  'src/rollout.cpp',
  'src/rolloutlog.cpp',
  'src/sampler.cpp',
  'src/search.cpp',
  'src/spline.cpp',
  'src/stability.cpp',
  'src/state.cpp',
  'src/terrain.cpp',
  'src/valuenet.cpp',
  include_directories: include_directories('include'),
  dependencies: [libeigendep, threadsdep],
  pic: true,
  )

libsynthanimdep = declare_dependency(
        link_with: libsynthanim,
        include_directories: include_directories('include'),
        dependencies: [libeigendep, threadsdep],
        )

synthanimtest = executable('synthanimtest',
  'test/allocationtest.cpp',
  'test/conditionstest.cpp',
  'test/contacttest.cpp',
  'test/dynamicstest.cpp',
  'test/episodetest.cpp',
  'test/modeltest.cpp',
  'test/searchtest.cpp',
  'test/stabilitytest.cpp',
  'test/testmodels.cpp',
  'test/valuenettest.cpp',
  dependencies: [libsynthanimdep, gtestdep],
  )

test('synthanim', synthanimtest, timeout: 1200,
  args: ['--gtest_output=xml:' + meson.current_build_dir() / 'test_detail.xml'],
  workdir: meson.project_source_root())
