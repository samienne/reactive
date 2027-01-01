# ase — agent notes

*Last verified against `a662f42` (2026-08-22); the pixel readback note against
`5a26b28f` (2026-11-22); the fence and backpressure notes against `f1595378`
(2026-11-22); the GL state cache note against `51acd0f9` (2026-12-03); the
OpenGL version note against `2a1b2956` (2026-11-28); the frame timeline and
pause note against `b2a9a4aa` (2026-11-28); the cull mode, instance count and
draw order notes against `882e35a7` (2026-12-27); the WGL pixel format note
against `1222acfa` (2026-12-26); the shader interface section against
`43658e69` (2026-11-12); the command buffer section against `a6d29e4d`
(2026-11-12); the pipeline state and target format notes against `ddd8c6ba`
(2026-11-12); the submission contract, clip-space, texture and format notes
against `ddd8c6ba`
(2026-11-12).*

The GPU + platform layer. Concepts are in `readme.md`; project-wide conventions
are in the top-level `docs/`.

## Layout

- `platform.h` — the platform-neutral abstraction (window, render context).
- `src/gl/` — the shared OpenGL implementation.
- `src/glx/`, `src/windows/` — the Linux (GLX) and Windows (WGL) bindings;
  `wglrendercontext`/`wglwindow` are the Windows rendering path.
- `src/dummy/` — the headless backend for tests.
- `test/` — the `asetest` unit tests.

## Notes

- The Windows GPU/rendering path lives under `src/windows/` and `src/gl/` — this
  is where to look for Windows rendering performance or context-selection issues
  (integrated-vs-discrete GPU, vsync).
- **The minimum is OpenGL 3.3 core profile on both GLX and WGL.** The shaders
  are `#version 330` and the backend relies on sync objects, VAOs and
  `glGetStringi`, so nothing may use compatibility-profile features. WGL asks
  for exactly 3.3 core (a driver may hand back 3.3 even when it supports more)
  and throws when the driver refuses, never falling back to a compatibility
  context. Every context in a share group is created with the same attributes,
  and WGL joins the group at creation (`hShareContext`) rather than through
  `wglShareLists`. GLX also asks for 3.3 core (its 4.0 attempt is switched off
  by `gl4Enabled_`), but **unfixed**, it still falls back to a legacy
  `glXCreateNewContext` context when that fails, on which the shaders cannot
  run.
- A backend owns its window's lifetime in the `WindowImpl` destructor —
  `GlxWindow` destroys its X window there and `WglWindow` its `HWND`. Leaving
  that out does not fail a test: nothing closes a window while the app runs
  unless the window list says to, so the symptom is a dead window left on
  screen. The WGL backend was missing it until a window list became reactive.
- **Unfixed:** destroying a WGL window mid-run leaves two loose ends that were
  unreachable while windows lived for the whole process, and became reachable
  when the window list did. `WglDispatchedContext` caches the last DC it made
  current and nothing invalidates that entry, so a recycled `HDC` can make it
  skip a `wglMakeCurrent` it needed; and with no window left the run loop keeps
  submitting fences against a context current on a destroyed DC. Releasing the
  context from the window's destructor would close both, and has to be
  dispatched to the render thread.
- The headless (dummy) backend is compiled on every platform (`dummysrcs` in
  `src/ase/meson.build`), so any test or app can select it via
  `ase::makeDummyPlatform(loop)` without opening an OS window. `makeDefaultPlatform(loop)`
  returns the native backend where one exists (GLX/WGL) and the dummy otherwise;
  a dependent that must avoid opening a real window (e.g. `apptest` in
  `src/bqui/meson.build`) keys off the target OS.
- **WGL pixel format.** `WglPlatform` picks one pixel format at construction
  and `setPixelFormat(dc)` applies it to the dummy DC and every window: the
  shared contexts are created against the dummy DC, so the two must agree. It
  bootstraps a legacy context on a throwaway window (a window takes a pixel
  format only once) to load `wglChoosePixelFormatARB` and
  `wglCreateContextAttribsARB`, then asks for a double-buffered RGBA8 format
  with 24/8 depth/stencil and `WGL_FRAMEBUFFER_SRGB_CAPABLE_ARB` (GLX asks for
  `GLX_FRAMEBUFFER_SRGB_CAPABLE_EXT`); when the entry point is missing or no
  such format exists it keeps the `ChoosePixelFormat` result and says so on
  `DBG`. `GlRenderState` enables `GL_FRAMEBUFFER_SRGB` unconditionally, and
  the enable only converts on an sRGB-capable surface, which is why the pixel
  format matters. Nothing checks the chosen format at run time: verifying it
  takes a manual run on a machine with a GL driver. A window's framebuffer
  reports the formats the request asked for (`FORMAT_SRGBA`; depth
  `FORMAT_DEPTH24_STENCIL8` on WGL, `FORMAT_DEPTH24` on GLX), which is what a
  pipeline presenting to the window declares.
- **The platform does not own its run loop.** The `btl::RunLoop` is created by
  the caller (bqui's `App`, a test) and injected at construction; `PlatformBase`
  holds it by reference and `runLoop()` returns it. The loop must outlive the
  platform, so callers keep it as a named local declared before the platform
  (`RunLoop` is non-movable, so a plain local is the natural home). `App`
  registers its as the process default (`RunLoop::makeDefault()`) so socket IO
  can reach it via `RunLoop::getDefault()`.
- **The frame loop is context-free and lives on the platform.** `Platform::run`
  (`PlatformBase::run`, one shared body in `src/platformbase.cpp`) drives frames
  on the injected loop: per dirty window it gates — without blocking — on that
  window's own `canAcquire` backpressure, skipping a saturated window (which the
  fence recheck below brings back), renders and presents through the context the
  window carries, and fences on the window's own queue — so `run` names no
  `RenderContext` of its own. A backend supplies only what differs through
  protected virtuals: the static cadence via `runConfig()`
  (`PlatformBase::RunConfig`: just `frameStep`; the frame *rate* is per-window —
  the loop schedules to the earliest of the windows' `nextFrameTime`, not a
  platform cap — and the dummy queue signals fences on submit), the OS
  `wakeSource()` (read once at loop start), and the live `getRenderWindows()`
  list (re-read every tick, since windows open and close during a run); there is
  no `Session`. A wake (`requestFrame`, an OS event, the fence recheck) cuts a
  pending timer short, but never to sooner than one `frameStep` after the last
  tick, so the fence wakes cannot run an animating window past the cadence.
  Nothing wakes the loop when a fence signals: while a window wants a frame but
  has no free slot, a `kFenceRecheckInterval` (1 ms) timer recounts such windows
  and wakes the loop when the count drops; it is not armed otherwise. So a frame
  that quiesces gets no trailing tick, and a headless test that ends on one
  stops the loop from it. A tick's `dt` is its real elapsed time capped at the
  longer of four frame steps and the wait the loop scheduled for a window's
  `nextFrameTime`, so a scheduled update arrives on time. The wait counts in
  full even when a wake ends it early. Time past the cap, such as a stall, is
  dropped; a stall that follows a wake which cut the wait short, but ends before
  the wait's original end, is within the cap and counts in full. Manual driving
  is a `Platform::pause()` RAII token (`PauseToken`) whose `step(dt)` produces
  one frame; "paused" suspends auto-cadence frame *production*, not the loop
  (events/IO keep pumping), and dropping the token resumes the cadence. `step`
  lives only on the token, so a free-running loop cannot be stepped by
  construction. There is one frame body (`produceFrame` in `run`: advance the
  frame time, call the frame callback, render the dirty windows unless it asked
  to stop) and one frame timeline: a tick and a step both add their `dt` to the
  same frame time, so `Frame::time` never goes backwards across run, pause,
  step and resume, and each frame's time is the previous one plus its `dt`.
  Only the source of `dt` and the cadence differ. The paused interval is never
  frame time: a resume shifts the tick's wall-clock origin (`lastFrame_`) and
  any scheduled wait past it, so the unpaused time before the pause still
  counts and the pause does not. A step replaces that owed time -- it restarts
  the origin at the step -- so the first tick after a stepped pause counts only
  from the resume.
- **`PlatformImpl` is a pure interface; `PlatformBase` holds the shared guts.**
  Mirroring the `WindowImpl`/`WindowBase` split below: `PlatformImpl`
  (`include/ase/platformimpl.h`) is only the public platform virtuals the
  `Platform` handle and its `PauseToken` call (`makeWindow`, `makeRenderContext`,
  `run`, `pauseFrames`/`resumeFrames`/`stepFrame`, `requestFrame`, `runLoop`) plus
  the `getImplOfType` type-erasure plumbing. Every backend derives instead from
  `PlatformBase` (`include/ase/platformbase.h`, `src/platformbase.cpp`), which
  owns the injected `loop_`, the shared frame-loop body, the pause/step state, and
  the loop-contract *protected* virtuals a backend fills in (`handleEvents`,
  `runConfig`, `wakeSource`, `getRenderWindows`) — none of which are on the public
  interface. `RunConfig` moved here too (`PlatformBase::RunConfig`).
- **`WindowImpl` is a pure interface; `WindowBase` holds the shared guts.**
  `WindowImpl` (`include/ase/windowimpl.h`) is only the public window virtuals
  plus the `getImplOfType` type-erasure plumbing. Every backend window instead
  derives from `WindowBase` (`include/ase/windowbase.h`, `src/windowbase.cpp`),
  which owns the co-owned `RenderContext`, the per-window present backpressure
  (the non-blocking `canAcquire`/`submitFrameFence` over the window's own
  outstanding `Fence`s, loop thread only), the loop-contract members (the
  `frame` private virtual and the concrete `nextFrameTime`, both reached through
  `friend class PlatformBase`), and the `GenericWindow genericWindow_`
  (protected, so backends reach it during OS-event translation). The callback
  setters and event injectors that just forward to `genericWindow_` — plus
  `getSize`/`getScalingFactor` — are concrete forwarders on `WindowBase`; a
  backend overrides only what genuinely differs (`present`, framebuffer,
  visibility, scaling-aware title/requestFrame, `frame`). `nextFrameTime` reads
  `genericWindow_` on `WindowBase` itself, so backends do not reimplement it.
  `GenericWindow` is loop-thread only except `requestFrame`, which just sets an
  atomic flag, and a request made while the frame callback runs outranks the
  delay the callback returns. Every backend's `requestFrame` also wakes its
  platform loop through `PlatformBase::requestFrame`, which is why the dummy and
  offscreen windows hold a platform reference like the GLX/WGL ones. The
  `WindowBase` ctor takes `(context, size, scalingFactor)` so it can build
  `genericWindow_`. The platform render lists are `weak_ptr<WindowBase>` since
  the loop hooks live there. `getRenderContext` is a pure virtual on
  `WindowImpl` (implemented by `WindowBase`), so `Window` reaches the render
  context without a downcast; the window's main render queue is just
  `getRenderContext().getMainRenderQueue()`, so `Window::getMainRenderQueue` is
  a convenience computed on that and stays off the impl interface.
- **Offscreen ≠ dummy.** `Platform::makeWindow(context, size, headless)` with
  `headless` gives an `OffscreenWindow` (backend-agnostic,
  `src/offscreenwindow.cpp`): the *real* backend rendering into an FBO built from
  the `RenderContext`, shown nowhere. This is how the real GLX/WGL backend runs
  headless, distinct from the no-GL dummy backend; the one entry point makes an
  on-screen window when `headless` is false. The real GLX/WGL backends keep **one
  render list** of all their windows (real and offscreen) — the render-polling
  surface the platform's frame loop drives (`nextFrameTime()` for when a window is
  due, and the `frame()` private virtual), reached through `friend class
  PlatformBase` and not part of the public window API — which the loop draws
  uniformly. The **dummy
  backend registers its windows on the same render list** and is driven by the one
  loop like the real backends; its `frame()` runs (evaluating the signal graph and
  building the render tree), only the draw and present are no-ops on the dummy
  queue. **Event routing is separate and backend-specific**
  (WGL's HWND→window map for `wndProc`, GLX's X windows) and holds real windows
  only: a real window is in both, an offscreen window is in the render list
  alone. `present` is a **surface operation, not a render command**: the
  backend-agnostic, status-returning `WindowImpl::present()` virtual each window
  type implements. A GL window sequences its own swap by enqueuing it on the
  same GL dispatcher its draws went through (reached via its own
  `getRenderContext().getMainRenderQueue().getImpl<GlRenderQueue>().dispatch(...)`), so the swap
  runs FIFO after the submitted draws on the render thread; `present()` returns
  immediately without blocking. The swap body is what GlxWindow (swaps its GLX
  drawable with the X lock held inside) and WglWindow (`SwapBuffers`es its
  `hdc_`) run there; OffscreenWindow and DummyWindow are no-ops and name no GL
  types. Because the dispatched swap runs after `present()` returns, the GL
  windows capture a `shared_from_this()` keep-alive into the task so the window
  outlives it. `PresentStatus` is `Ok`-only on GL; it exists so a backend whose
  present can fail (a lost swapchain) is not a `void`-return retrofit.
- **The GL viewport size travels with the frame.** WglWindow and GlxWindow keep
  the pixel size on the loop thread (set at creation and on WM_SIZE,
  WM_DPICHANGED or ConfigureNotify), and `frame()` first dispatches a task
  carrying it, with the same keep-alive, that sets it on the default
  framebuffer. The FIFO runs it before that frame's draws, so the
  framebuffer's size is render-thread-only state that `makeCurrent` reads
  without a lock. GlxWindow's present task likewise captures the
  `_NET_WM_SYNC_REQUEST` counter value by value.
- **`Fence` is a polled handle.** `CommandBuffer::pushFence()` makes one and
  queues it. The command buffer is backend-agnostic, so every backend's fence
  is a `BasicFence`. `isSignaled()` is an atomic read, and the frame throttle
  uses only that. `whenSignaled()` is the one future entry point. The backend
  calls `signal()`, which hands back the waiting promises, and a per-queue
  `FenceDrain` fulfils them in order from one btl thread-pool task at a time,
  so no continuation runs on the GL render thread or under the dispatcher's
  mutex (where the idle poll runs).
  `~GlRenderState` deletes unsignaled sync objects and drops its idle poll,
  which captured it; those fences never signal, and once their last reference is
  released, on the destroying thread rather than the render thread, their
  futures fail with `btl::future::BrokenPromise`. The exception is a submit
  whose rendering throws before reaching a fence's command: that fence is
  destroyed on the render thread, so its `BrokenPromise` continuation runs
  there. A window co-owns its context and so its queues, so a live window's
  fences cannot lose their queue.
- **Render-thread-only GL functions take the `Dispatched` tag.** Its
  constructor is private and only `Dispatcher` is a friend: the dispatcher
  creates the tag on its thread and passes it to every task and idle callback
  it runs, and the task passes it down (the window tasks above, the render
  state's queue). Code that is not running as a dispatched task cannot make
  one, so a call from the loop thread does not compile. The tag is copyable:
  never store one or capture it into something that runs elsewhere. It
  belongs to the GL backend, the only one with a thread of its own (the
  `GlDispatchedContext` dispatcher), so only GL, GLX and WGL classes take it
  and backend-neutral interfaces stay free of it. A backend-neutral virtual
  such as `present` therefore has no tag; where its dispatched task calls a
  GL-side helper, as GLX's does, the helper takes it.
- **Cursor.** A window's pointer is a `Cursor` value (today only a
  `CursorKind`; an image cursor would be another constructor) stored in
  `GenericWindow`, and `WindowBase::setCursor`/`getCursor` forward to it, so the
  dummy and offscreen windows only store it. It covers the client area only;
  the frame and drag-resize pointers belong to the OS. WGL answers
  `WM_SETCURSOR` for `HTCLIENT` with the mapped `IDC_*` cursor (shared system
  handles, never destroyed) and lets `DefWindowProc` handle the rest;
  `setCursor` also calls `SetCursor` at once when the pointer is in the client
  area or captured by the window, since `WM_SETCURSOR` waits for the next move
  and is not sent during capture; it skips this during a move/size loop, where
  the system holds capture and owns the pointer. GLX loads the theme cursor
  through libXcursor when the optional `xcursor` dependency is found
  (`ASE_HAVE_XCURSOR`), falling back to `XCreateFontCursor`; `hidden` is a
  blank 1x1 pixmap cursor. Cursors are cached per window and freed in
  `destroy()`.
- **Pixel readback is a render command, not a window feature.**
  `CommandBuffer::pushReadback` (`ReadbackCommand` in `rendercommand.h`) reads a
  framebuffer's whole colour FIFO behind the commands before it. Like every
  non-draw command it bounds the GL draw sort, so it sees every draw pushed
  before it. The size is resolved on the render thread when the command runs
  (`GlBaseFramebuffer::getSize(Dispatched)` for a window framebuffer, whose
  pixel size lives only there; an `AttachmentFramebuffer`'s attachments
  otherwise) and returned in the `ReadbackImage`, so the caller never
  passes a size that a resize could have made stale. GL runs `glReadPixels`
  synchronously on the dispatcher thread
  (`GlRenderState::dispatchedRenderQueue`), which stalls the render thread until
  the preceding draws finish but never the loop thread, flips the rows to top
  first, and fulfils the command's promise there, so continuations run on the
  render thread. A failure is a `ReadbackFailure` carrying `Failed` or
  `Unsupported`. A submit dispatches at once, so a readback pushed outside a
  frame still completes. One still queued when the context is destroyed is
  dropped unrun (`Dispatcher::~Dispatcher`), and its future fails with
  `btl::future::BrokenPromise` on whichever thread drops it. The dummy queue
  fails it at once with `Unsupported`; `RenderContextImpl::canReadback` reports
  which a context does.
  A window's frame is read back by pushing one against `getDefaultFramebuffer()`
  on its main queue: queue order is the synchronisation, so it reads the last
  frame submitted, rendered this tick or not. Only an `OffscreenWindow` target
  is readable that way: an on-screen back buffer is undefined after the swap,
  so `GlBaseFramebuffer::canReadback` is false for the GLX/WGL window
  framebuffers and GL fails their readback with `Unsupported`. The real-GL
  check is the manual `bquiheadlesstest`.
- **`GlRenderState` caches GL state per context.** It skips a bind, program,
  buffer, blend or cull-mode call when its cache says that state is already
  set, so any GL call on that context made outside it (a texture `allocate` or
  upload, a buffer `setData`) must update or invalidate the matching cache, or
  a later draw silently uses the wrong object. Upload commands reset the cache
  they touch, and building a framebuffer object that allocates its targets
  drops the texture cache. The cache compares `getGlObjectId()`, a
  `btl::UniqueId` per GL object, not GL names: GL hands a deleted name to the
  next object it creates, and deletes run on the transfer queue, which can be
  another context sharing the names, so a name match can be a different object.
  Key any newly cached object the same way.
- **A draw carries an instance count** (`CommandBuffer::push`, default 1).
  GL keeps `glDrawElements`/`glDrawArrays` for 1 and uses the `*Instanced`
  calls otherwise, so 0 draws nothing. ase has no per-instance vertex data:
  a shader indexes its own uniform data with `gl_InstanceID`. The count is
  not a sort key. The dummy queue ignores draws, count included.
- **The GL queue sorts each run of consecutive draws** (stable, in
  `GlRenderState::submit`): grouped by framebuffer in order of first
  appearance in the run, opaque before blended, and blended back to front by
  `z`. Opaque draws keep their submission order; depth ties resolve by draw
  order. Grouping can move a later draw to framebuffer A ahead of earlier
  draws to B, so a target sampled by another target in the same run sees the
  run's final content. A run of one draw is not sorted. `sortDraws` is a
  `std::stable_sort` over the commands themselves, given a key projection, so
  it is tested without GL. Keep the members of render commands at ordinary
  alignment: MSVC's `std::stable_sort` rejects over-aligned types.
- **Framebuffer objects.** A backend builds its framebuffer objects from an
  `AttachmentFramebuffer` snapshot, cached in `FramebufferObjectCache`; a
  generation change means rebuild, and `sweep` runs on the thread that owns the
  handles. `asAttachments()` is null for a framebuffer not described by
  attachments. `asetest` includes ase's private `src/` headers on purpose, to
  test the cache and `sortDraws`.
- **Textures and uploads.** A texture's size and format are fixed by
  `makeTexture`: `TextureImpl` has no setters, `CommandBuffer::pushUpload`
  of a whole texture asserts that the size and format it is given are the
  texture's (and `GlTexture::setData` asserts it again on the render
  thread), and a consumer that needs a bigger texture makes a new one, as
  avg's glyph atlas and `TargetImage` do. `FORMAT_R8` is a linear
  single-channel 8-bit format (avg's glyph coverage); the GL context sets
  `GL_UNPACK_ALIGNMENT` to 1 once at setup so its odd-width rows upload
  tightly packed.
  `CommandBuffer::pushSubUpload` replaces a rectangle of an existing texture
  (`glTexSubImage2D`). An upload, whole or sub-image, is a non-draw command,
  so it ends a run of draws (see "Command buffer and draw order") and keeps
  its place relative to the draws around it.
- **Formats.** `format.h` has three colour formats and five depth formats.
  Colour formats make textures and are all colour-renderable under a core
  profile (`src/gl/glformat.h` maps them to sized internal formats):
  `FORMAT_SRGBA` -> `GL_SRGB8_ALPHA8`, `FORMAT_R8` -> `GL_R8` (both uploaded
  as `GL_UNSIGNED_BYTE`), and
  `FORMAT_RGBA16F` -> `GL_RGBA16F` (uploaded as `GL_HALF_FLOAT`, linear,
  8 bytes a pixel). Depth formats make renderbuffers only: `FORMAT_DEPTH16`,
  `_DEPTH24`, `_DEPTH32`, `_DEPTH32F` attach at `GL_DEPTH_ATTACHMENT` and
  `FORMAT_DEPTH24_STENCIL8` at `GL_DEPTH_STENCIL_ATTACHMENT`; a framebuffer
  has no separate stencil target. `getBytes` is the upload pixel size the
  buffer checks use. Every switch over `Format` lists each enumerator with no
  `default`, so adding a format fails to compile until it is placed in each
  of them; the dummy backend accepts any format, so `test/framebuffertest.cpp`
  covers only the public contract, not the GL mapping. There is no
  three-byte RGB format.
- **Framebuffers are attachment descriptions; each GL queue builds its own
  objects.** `makeFramebuffer()` returns an `AttachmentFramebuffer` on the
  GL and dummy backends alike. It records the attached textures and depth
  renderbuffer under a mutex, with a process-unique id and a generation
  that every set or unset bumps, and holds no backend state. A backend reaches
  it through `FramebufferImpl::asAttachments()` (null for a WGL/GLX/dummy
  window's framebuffer, which binds the drawable's framebuffer 0; an
  offscreen window's is an `AttachmentFramebuffer`); that and
  `snapshot()` are the seam a non-GL backend builds its own objects on.
  `GlRenderState` keeps a `FramebufferObjectCache`
  (`src/framebufferobjectcache.h`, backend-neutral and unit-tested with
  fake handles) of FBOs by framebuffer id. A bind builds one from a locked
  snapshot when there is none or the generation has moved, deleting the old
  one first, so an unset target is never left attached. The cache is per
  queue because FBOs are not shared between contexts: the GLX transfer
  queue has its own context, the WGL one is the main queue. Only colour
  attachment 0 is drawn (`glDrawBuffers` is never set), and nothing checks
  completeness (`glCheckFramebufferStatus` is not in `GlFunctions`).
- **FBOs are deleted only on their queue's thread.** The cache holds a
  weak reference to each framebuffer and a shared one to its generation
  counter, never the framebuffer itself, so dropping a framebuffer makes no
  GL call on its thread.
  `GlRenderState` sweeps - deletes the FBOs of framebuffers that are gone
  or have changed since - after every submit and from the dispatcher's one
  idle callback, and clears the cache in its destructor. `updateIdle` keeps
  that callback installed while fences are pending (every 16 ms; `onIdle`
  also polls them) or FBOs are cached (every second), and removes it
  otherwise. The period counts from the queue's last task, so a busy queue
  sweeps only after submits. The callback runs with the dispatcher's mutex
  held: it must never dispatch or wait, nor drop the last reference to
  anything whose destructor does (a texture's dispatches to the transfer
  queue), which is why the sweep reads the generation counter instead of
  locking the framebuffer.
- **Submission executes now or later; no backend thread is promised.**
  `RenderQueue::submit` promises only that the commands execute in order.
  The GL queue runs them on a dedicated thread (`GlRenderQueue::dispatch`)
  because a GL context is bound to one thread; the dummy queue runs
  `submit` inline. Neither is the contract, and nothing outside
  `src/gl/` may depend on the thread (the `Dispatched` tag marks what runs
  there). The backend keeps everything a submitted frame references alive
  until that frame completes, where completion is the frame's fence and
  the number of frames in flight is bounded by the window's `canAcquire`
  budget, so a caller may drop its handles after `submit`.
- **Coordinate conventions are GL's; only the clip-space adjustment is
  queryable.** Scissor rectangles have a bottom-left origin, texel rows
  upload bottom-up and viewports follow GL; a non-GL backend converts those
  itself. The one thing it cannot fix after the fact is the depth range and
  Y direction baked into a caller's projection, so
  `RenderContext::getClipSpaceAdjustment()` returns the matrix that maps
  GL clip space to the backend's, for the caller to multiply into its
  projection once; `GlRenderContext` and `DummyRenderContext` return the
  identity (`test/rendercontexttest.cpp`), and avg's painter applies it
  in `Painter::setSize`.
- The root `meson.build` adds MSVC-style flags (`/wd4251`, `/bigobj`, `/UNICODE`)
  for any Windows build; those assume an MSVC-compatible driver, which is why
  clang must be `clang-cl`, not `clang++` (the build notes in the repo-root
  `AGENTS.md` cover this).

## Command buffer and draw order

A `CommandBuffer` (`commandbuffer.h`) is a vector of `RenderCommand`
(`rendercommand.h`), a variant of `DrawCommand`, `ClearCommand`,
`FenceCommand`, `BarrierCommand`, `BufferUploadCommand`,
`TextureUploadCommand`, `ReadbackCommand` and `TextureSubUploadCommand`. A
queue takes the buffer whole on `submit`; the dummy queue draws nothing,
signals fences on submit and, with `recordSubmissions(true)`, keeps the
buffers for a test to read back (`test/commandbuffertest.cpp`, avg's
`test/renderingtest.cpp`).

- **Runs and the fence rule.** The GL queue reorders draws for state
  batching, but only within a *run*: the maximal sequence of consecutive
  depth-tested `DrawCommand`s. Every other command ends the run before it,
  so a clear, fence or upload keeps its place relative to the draws on
  either side. So does a draw whose pipeline has `depthTest = false`: depth
  cannot settle it against its neighbours, so it stays in submission order.
  `pushBarrier()` adds the command whose only effect is that split: the GL
  loop skips it without a GL call, since a framebuffer write is already
  visible to the draws submitted after it. A draw that samples a texture an
  earlier draw in the same frame rendered needs a barrier between them, or
  the sort may swap them. The splitting is `sortDrawRuns` in
  `commandbuffer.h`, a template that hands each run to a sorter: the GL
  state passes `sortDraws` with `drawKey` (`src/gl/glrenderstate.cpp`), the
  test a z sort.
- **The sort key.** `drawKey` treats a draw as opaque for `sortDraws` only
  when its pipeline is unblended, depth-tested *and* depth-writing (depth
  settles those among themselves); every other draw in a run, such as a
  blended or non-depth-writing one, is sorted back to front by z like a
  blended one (the painter assigns a lower z to a later-painted element, so
  this is paint order).
- **Scissor.** `DrawCommand` and `ClearCommand` carry an
  `std::optional<ScissorRect>` (`scissorrect.h`: `x, y, width, height` in
  framebuffer pixels, origin bottom-left as `gl_FragCoord` has it);
  `push` and `pushClear` take it as a trailing argument, unset by default.
  `GlRenderState::setScissor` enables `GL_SCISSOR_TEST` and calls
  `glScissor` when a command carries a rectangle, disables the test when
  one does not, and tracks the current value so a run of equally scissored
  commands costs nothing. `glClear` honours the scissor, which is how a
  clear is limited to a region. The viewport is separate: the framebuffer
  sets it to its full size on bind, and the scissor never changes it.
- **Pipeline state.** `makePipeline(program, spec, PipelineDesc)`
  (`pipelinedesc.h`) is the one creation path. A `PipelineDesc` is
  constructed from the target's colour `Format` and an optional depth
  `Format` (unset: no depth attachment), so there is no default description
  and no pipeline without declared formats; it then holds an optional
  `BlendFunc`, `depthTest` (default on), `depthWrite`, which left unset
  resolves (`writesDepth()`) to on for an opaque and off for a blended
  pipeline, and `cullMode` (default off). Every backend's pipeline reports
  `getColorFormat`, `getDepthFormat`, `isBlendEnabled`, `isDepthTestEnabled`
  and `isDepthWriteEnabled`; the dummy stores the desc. GL ignores the
  formats for state. `GlRenderState` tracks
  depth test, depth mask and blend enable as three separate booleans
  initialised to the GL defaults it sets up (`GL_DEPTH_TEST` on, mask true,
  blend off), switches each when the pipeline differs, and compares the
  blend factors on every blended draw rather than only when blending turns
  on. A clear with the depth bit forces the mask back on first, since
  `glClear` obeys it, and the next draw restores its pipeline's mask.
- **Declared formats are checked at draw time, in debug builds.** Every
  framebuffer reports `getColorFormat()` (attachment 0, `FORMAT_UNKNOWN`
  when empty) and `getDepthFormat()` (unset when there is none);
  `AttachmentFramebuffer` reads them off its attachments, the WGL/GLX window
  framebuffers answer with their platform's pixel-format request, and the
  dummy window's framebuffer answers `FORMAT_SRGBA` over
  `FORMAT_DEPTH24_STENCIL8`. `Pipeline::matchesTarget(framebuffer)` is the
  predicate: colour formats equal, depth present on both sides or neither,
  and equal when the target's is known (a target reporting
  `FORMAT_UNKNOWN` depth accepts any declared depth). `GlRenderState` and
  `DummyRenderQueue` `assert` it for every draw command, so the check costs
  nothing once `NDEBUG` is defined; note Meson's default `b_ndebug=false`
  leaves asserts on in every buildtype unless the option is set. Tests
  exercise the predicate directly rather than death-testing the assert.
- **What CI does not run.** All of the above compiles on every leg and the
  dummy tests cover the command shapes, the run splitting and the pipeline
  flags, but no GL context runs in CI: the scissor and depth switches in
  `glrenderstate.cpp` have only been compiled. A change there needs a
  manual run of an app or `bquiheadlesstest` on a machine with a driver.
  `asegltest` (`test/glframebufferobjecttest.cpp`) covers the FBO cache,
  sweep and attachments against a real context made without a visible window
  (a hidden dummy window under WGL, a pbuffer under GLX). It is built
  wherever there is a GL backend but is not a meson `test()`; run it by
  hand with `lw run gltest`. Its idle test sleeps a few seconds, and it
  counts FBOs by probing names 1 to 4096 with `glIsFramebuffer`.

## Shader interface and uniforms

The contract between a program and the C++ that feeds it is a
`ShaderInterface` (`shaderinterface.h`) the caller declares: vertex attributes
with their locations, uniform blocks with their bindings and std140 members,
samplers with their units. `docs/design/shader-interface.md` is the design;
`docs/decisions.md` records why it is declared rather than introspected.

- **Shaders are bytes in a declared language.**
  `RenderContext::getShaderLanguages` lists what a backend compiles (GL:
  GLSL 330; dummy: everything) and `makeShader` takes a stage, a language
  and a `Buffer`, so a caller picks its variant from the list instead of
  assuming GLSL. `makeProgram` takes the two shaders and the interface.
- **GL applies the declaration at link; reflection only validates.** The GL
  backend sets attribute locations before linking and the block bindings and
  sampler units after it, straight from the declaration, so GLSL 330 source
  needs no `layout(binding = N)` and no 420pack extension. In debug builds it
  then reflects the linked program and compares: a declared name the shader
  lacks, or a location, binding, unit or std140 offset that differs, fails
  loudly instead of rendering garbage. Release builds skip the comparison.
  All of it runs on the background context, whose `glFlush` must come last:
  the main context is not guaranteed to see program state set after it.
  The dummy backend stores the declaration and reflects nothing, so headless
  tests see the same resolved vertex specs as GL (`Pipeline::getVertexSpec`).
- **Block contents come from one layout computation.** `UniformBlock<T>`
  (`uniformblock.h`) mirrors a block as a C++ struct and checks the struct's
  size and each `blockMember`'s offset against the computed std140 layout at
  construction; `UniformValues` (`uniformvalues.h`) is a by-name shadow of a
  block for parameters that arrive as names (the effect scheduler). Both
  give the same bytes for the same block. Two `UniformValues` are equal
  when their blocks are and their bytes match.
- **Per-frame storage is a `UniformRing`** (`uniformring.h`): one
  `UniformBuffer` per frame in flight, `beginFrame`, `write` a block to the
  next slot aligned to `getUniformBufferOffsetAlignment` (GL reads it from
  the context, dummy fixes 256), `endFrame` pushes the frame's one upload
  into a command buffer the owner submits *before* the frame's draws. A
  constant change is therefore not a `pushUpload` fence in the draw stream.
- **`UniformSet` knows its interface.** It is made by `makeUniformSet(iface)`,
  binds a range by block name or declared binding, throws
  `std::invalid_argument` for an undeclared block or a range smaller than the
  block, and a rebind overwrites (the GL set used to insert and keep the
  first). `GlRenderState` skips re-binding the ranges of the set it bound
  last, keyed on the set and its version, which every bind bumps; a cache on
  the pointer alone would keep a rebound set's old ranges. The dummy set
  records its bindings for tests.
- Textures stay positional on the draw: index i binds unit i, and the
  declaration says which sampler lives there.
