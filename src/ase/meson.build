
glsrcs = [
  'src/gl/glplatform.cpp',
  'src/gl/glprogram.cpp',
  'src/gl/glshader.cpp',
  'src/gl/glbuffer.cpp',
  'src/gl/glvertexbuffer.cpp',
  'src/gl/glindexbuffer.cpp',
  'src/gl/gluniformbuffer.cpp',
  'src/gl/gltexture.cpp',
  'src/gl/glerror.cpp',
  'src/gl/gltype.cpp',
  'src/gl/glblendmode.cpp',
  'src/gl/glrendercontext.cpp',
  'src/gl/glpipeline.cpp',
  'src/gl/globjectmanager.cpp',
  'src/gl/glrenderstate.cpp',
  'src/gl/gldispatchedcontext.cpp',
  'src/gl/gluniformset.cpp',
  'src/gl/glrenderbuffer.cpp',
  'src/gl/glrenderqueue.cpp'
  ]

dummysrcs = [
  'src/dummy/dummyplatform.cpp',
  'src/dummy/dummyrendercontext.cpp',
  'src/dummy/dummywindow.cpp',
  'src/dummy/dummyframebuffer.cpp',
  'src/dummy/dummyprogram.cpp',
  'src/dummy/dummyshader.cpp',
  'src/dummy/dummyuniformbuffer.cpp',
  'src/dummy/dummytexture.cpp',
  'src/dummy/dummypipeline.cpp',
  'src/dummy/dummyuniformset.cpp',
  'src/dummy/dummyrenderbuffer.cpp',
  'src/dummy/dummyrenderqueue.cpp',
  ]

if target_machine.system() == 'linux'
  gldep = dependency('gl')
  x11dep = dependency('x11')
  xextdep = dependency('xext')
  xcursordep = dependency('xcursor', required : false)
  system_deps = [gldep, x11dep, xextdep, xcursordep]
  system_cpp_args = xcursordep.found() ? ['-DASE_HAVE_XCURSOR'] : []
  system_link_args = []
  system_incs = ['src/glx']
  system_src = [
    'src/glx/glxplatform.cpp',
    'src/glx/glxrendercontext.cpp',
    'src/glx/glxwindow.cpp',
    'src/glx/glxcontext.cpp',
    'src/glx/glxdispatchedcontext.cpp',
    'src/glx/glxframebuffer.cpp',
    glsrcs
    ]
elif target_machine.system() == 'windows'
  glheaders = subproject('glheaders')
  gldep = dependency('gl')
  glheadersdep = glheaders.get_variable('glheaders_dep')

  system_deps = [glheadersdep, gldep]
  system_cpp_args = []
  system_link_args = ['shcore.lib', 'winmm.lib']
  system_incs = []
  system_src = [
    'src/windows/wglplatform.cpp',
    'src/windows/wglrendercontext.cpp',
    'src/windows/wglwindow.cpp',
    'src/windows/wgldispatchedcontext.cpp',
    'src/windows/wglframebuffer.cpp',
    glsrcs
    ]
else
  system_deps = []
  system_cpp_args = []
  system_link_args = []
  system_incs = []
  system_src = [
    'src/dummy/dummydefaultplatform.cpp',
    ]
endif

threadsdep = dependency('threads')
asedep = [libeigendep, threadsdep, tracydep, libbtldep]

incdir = include_directories(
  'src',
  'include',
  'include/ase',
  'src/gl',
  system_incs
  )

libasesrc = [
  'src/cursor.cpp',
  'src/genericwindow.cpp',
  'src/offscreenwindow.cpp',
  'src/platform.cpp',
  'src/window.cpp',
  'src/windowbase.cpp',
  'src/rendercontext.cpp',
  'src/renderable.cpp',
  'src/vertexspec.cpp',
  'src/namedvertexspec.cpp',
  'src/vertexbuffer.cpp',
  'src/indexbuffer.cpp',
  'src/mesh.cpp',
  'src/dispatcher.cpp',
  'src/uniformbuffer.cpp',
  'src/shader.cpp',
  'src/shaderinterface.cpp',
  'src/shaderlanguage.cpp',
  'src/program.cpp',
  'src/commandbuffer.cpp',
  'src/readback.cpp',
  'src/drawcommand.cpp',
  'src/texture.cpp',
  'src/attachmentframebuffer.cpp',
  'src/framebuffer.cpp',
  'src/framebufferimpl.cpp',
  'src/pipeline.cpp',
  'src/pipelinedesc.cpp',
  'src/scissorrect.cpp',
  'src/pointerbuttonevent.cpp',
  'src/keyevent.cpp',
  'src/textevent.cpp',
  'src/keycode.cpp',
  'src/uniformset.cpp',
  'src/uniformblock.cpp',
  'src/uniformvalues.cpp',
  'src/uniformring.cpp',
  'src/renderbuffer.cpp',
  'src/renderqueue.cpp',
  'src/platformbase.cpp',
  'src/fence.cpp',
  'src/basicfence.cpp'
  ]

libase = library('ase',
  [system_src, dummysrcs, libasesrc],
  dependencies: [system_deps, asedep],
  cpp_args: ['-DASE_EXPORT_SYMBOLS', system_cpp_args],
  link_args: system_link_args,
  gnu_symbol_visibility: 'hidden',
  include_directories: incdir
  )

libasedep = declare_dependency(
  link_with: libase,
  dependencies: asedep,
  include_directories: include_directories('include')
  )

asetest = executable('asetest',
  'test/commandbuffertest.cpp',
  'test/dispatchertest.cpp',
  'test/drawsorttest.cpp',
  'test/fencetest.cpp',
  'test/framebufferobjectcachetest.cpp',
  'test/framebuffertest.cpp',
  'test/genericwindowtest.cpp',
  'test/pipelinetest.cpp',
  'test/rendercontexttest.cpp',
  'test/shaderinterfacetest.cpp',
  'test/texturetest.cpp',
  'test/uniformtest.cpp',
  dependencies: [gtestdep, libasedep],
  include_directories: include_directories('src'),
  )

# Needs a real GL context, which CI lacks: built, not a test().
if target_machine.system() in ['linux', 'windows']
  executable('asegltest',
    'test/glframebufferobjecttest.cpp',
    dependencies: [gtestdep, libasedep, system_deps],
    include_directories: incdir,
    )
endif

test('ase', asetest, timeout: 1200,
  args: ['--gtest_output=xml:' + meson.current_build_dir() / 'test_detail.xml'],
  workdir: meson.project_source_root())

