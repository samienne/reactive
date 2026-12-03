# Design: the frame model - windows, vsync, pacing, and on-demand rendering

> **Status: design, mostly implemented.** This pins the model the `ase` frame
> layer and `bqui`'s frame policy are built against (there is no `FrameClock`
> class; the policy lives in `App` and `WindowBridge`); the API contract will be
> Doxygen in the headers. It sits on top of [`runloop.md`](runloop.md) and does
> not change `btl::RunLoop`. Verified against the `runloop-design` branch
> (2026-07-29). The frame contract, desktop pacing and the cut were revised on
> 2026-12-03. Stages 1-3 and 6 are implemented; stages 4 (X Present) and 5
> (multi-monitor) are planned. [Implemented today and
> planned](#implemented-today-and-planned) says which parts exist, and its
> claims about today's code were checked against `f7c9f327` (2026-12-03),
> those about the cut against `7dc392b4` (2026-12-03), and those about wake
> snapping and the waiter's first wait against `11a99fc8` (2026-12-04).
> Unverified: the vblank-paced path has not run on an unlocked desktop, and
> GLX is unverified at runtime.

## Why

Before this model the desktop loop busy-spun: the frame tick re-posted itself
every iteration, `requestFrame` was an empty stub, and the GPU fence was awaited
with a blocking `wait()` on the loop thread. So the loop never slept, never
paced to the display, and could not host a platform that *pushes* frames (iOS,
Android, web).

This model fixes all of that with one shift: **frames are requested on demand
by the window and paced by the platform, which calls the frame body; there is no
pacing object in the API.** Everything else - idle sleep, vsync pacing, async
GPU completion, and platform-pushed frames - falls out of that.

## What a window is

The desktop assumption baked into "the app creates N OS windows, each with an
always-present surface" is false on mobile in two independent ways, so the model
splits the window from its surface:

- **Logical window** - app-owned, stable identity, part of the reactive window set
  the `App` declares. The app says *what it wants*; it has its own signal context.
- **Surface** - platform-owned renderable (swapchain / `CAMetalLayer` /
  `ANativeWindow`). It may be **absent**, and it **attaches and detaches** on a
  lifecycle the platform controls.

The platform **reconciles** declared windows against available surfaces:

| platform | creation | surface lifetime |
|---|---|---|
| desktop | app-driven, 1:1 | always present while the window lives |
| iOS | system hands a `UIWindow` per `UIScreen` | drawable attaches/detaches; extra windows are scenes (later) |
| Android | one `Surface` per `Activity` | `surfaceCreated` / `surfaceDestroyed` |
| web | one `<canvas>` | present while mounted |

When the surface is absent (backgrounded), the **logical window persists** and
the platform produces no frames for it, so rendering simply pauses; it resumes
when the surface reattaches. A minimised desktop window is the same case (see
[The cut](#the-cut)). This is why
*declare-and-reconcile* beats imperative window creation: the platform matches
intent against reality instead of assuming it can conjure OS windows.

## The frame contract

1. **Frames are requested; the platform paces them.** A window asks for a frame
   (`requestFrame`, or the delay its frame callback returned). The platform
   decides when the frame is produced and calls the frame callback, which
   provides the window's contents for that frame. Nothing outside the platform
   paces frames.
2. **A frame's time is its intended present time.** `Frame::time` is the time
   at which the platform intends the frame to reach the display, on the frame
   timeline. The platform uses the best estimate it has: where the OS predicts
   the present time (iOS, Android) it passes that prediction unquantised;
   where it knows only the display's refresh grid (Windows, X11, Wayland from
   presentation feedback) its estimate lies on that grid, so `dt` is a whole
   multiple of the refresh period while the rate is fixed. A window that tears
   presents as soon as its frame is ready, so that is its estimate and its
   `dt` is off the grid. Quantising is not a mode; it follows from which
   estimate the platform has.
3. **`dt` counts from the window's own last frame.** A window's `Frame::dt` is
   its frame time minus the time of its previous frame. It includes any gap:
   ticks the window sat out, idle time, and a cut. The frame also says
   whether it is continuous (see [The cut](#the-cut)). The `dt` of the
   `Platform::run` callback counts from the previous tick.
4. **The frame timeline is monotonic and excludes pauses.** Time never goes
   backwards. A paused interval is not frame time; a step advances time by
   exactly the caller's `dt`. A stall is frame time like any other gap; no
   cap drops it.
5. **Windows are independent.** Each window is paced as the platform decides.
   The contract promises neither that two windows render on the same frames
   nor that they see the same time.
6. **The refresh period is not a constant.** The platform may re-read it for
   every frame (mode change, DRR boost, VRR, a later variable-rate policy);
   nothing caches it at startup.

### How the implementation keeps it

The implementation is **one app timeline**: the platform produces ticks, each
window renders on the ticks it is due on and has a free in-flight slot, and
every window rendered on a tick sees the tick's time. That is a choice of the
implementation, not part of the contract.

- **The tick's time is the main display's intended present time.** It is exact
  for windows on that display and off by under one period on another.
- **Mixed refresh rates:** the main display is the fastest display that has a
  window wanting frames. A window on a slower display renders every Nth tick,
  `N = ceil(its period / main period)`, with ratios within 5 percent snapped.
- **Mobile:** only the main display's callback drives ticks, and its
  prediction is the tick time. Predictions from two displays' callbacks need not
  be monotonic in arrival order (a 60 Hz callback firing after a 120 Hz one can
  predict an earlier present), so one timeline can take only one of them.
- **Per-window time stays additive.** Window code must not depend on all
  windows sharing a time. The per-window signal contexts already exist, so
  giving each window its own display's time later changes the implementation,
  not the contract.
- **Pacing is private to the platform.** The backends share the scheduler in
  `PlatformBase` through a protected hook: report the refresh period and a
  recent vblank, start and stop vblank wakes, deliver a vblank. It is an
  implementation detail, not API.

## Vsync is the platform's business

Vsync is a platform source that rides on the `RunLoop` (see
[`runloop.md`](runloop.md)): its callback runs on the loop thread and the idle
loop blocks on it alongside everything else. Two things make it special:

1. **It is per display**, or per surface where the platform paces surfaces
   (Wayland frame callbacks). The platform maps windows to displays and paces
   each window to its display (through the main display and a divisor,
   above).
2. **It is armed only while a frame is pending.** Unlike a socket ("ready when
   data arrives"), a vblank wake is only wanted when a frame is pending.
   The platform arms it while any window has a frame pending; after a frame
   renders with nothing more wanted, it disarms and the loop stops waking on
   it. That arm/disarm *is* the on-demand
   mechanism. Where a wake can only be requested together with a commit
   (Wayland), arming rides the frame's own present and a timer on the known
   grid covers the gaps.

| platform | pacing source |
|---|---|
| Windows | the Windows 11 compositor clock, loaded at runtime, on a waiter thread that posts to the loop; `IDXGIOutput::WaitForVBlank` on that thread where it is missing; a timer on the vblank grid below that |
| X11 | X Present `PresentNotifyMSC` events on the X connection fd (no thread); a timer at the display rate where X Present is missing |
| Wayland (future) | `wl_surface.frame` callbacks on the display fd, with `wp_presentation` feedback for the grid; a grid timer as backstop |
| dummy | a timer at a fixed 16667 us period |
| iOS / Android / web | a **native callback** (`CADisplayLink` / `AChoreographer` / `requestAnimationFrame`) that `post`s into the adapter loop |

No new loop type: `ase` registers sources and keeps the scheduling policy; it
never owns iteration, so the mobile `RunLoopImpl`-as-adapter story holds.

## Desktop pacing

Common to all desktop backends: every tick the platform queries the refresh
period and computes the tick's intended present time `P` on the vblank grid, so
`dt = P - P_prev = k * period` with `k >= 1`, with `P_prev`
shifted past paused intervals. Frame time stays the running sum of `dt`, so the
one-timeline invariant holds.

- **With vblank wakes** (the Windows waiter, X Present) the tick runs on the
  wake; the frame it produces presents at the next vblank, so `P` is the wake
  time plus one period. With a known vblank phase the wake time is first
  snapped to the nearest vblank, so wake latency cannot shift which vblank a
  wake counts as. A wake whose vblank the last frame already took, or
  whose `P` would leave every window short of its due time, waits for the next
  wake, so no vblank interval gets two frames and no tick runs with nothing to
  render. If no wake comes within two periods of the tick, a timer ticks
  instead, so wakes that stop silently cannot stall the loop.
- **Without them** (the timer fallback, dummy) the scheduler phase-aligns a loop
  timer to the grid from a known vblank, or from the loop start when none is
  known, and `P` is the grid point after the tick.
- **A first frame after idle** is produced at once on the wake, as today; its
  `P` is the next grid point, so input latency does not grow.
- **`nextFrameTime`** stays per window on the frame timeline. A window renders
  on the first tick whose `P` is at or past its due time, so a scheduled update
  (a caret blink) lands on the first vblank after it is due: at most one period
  late, never early. The animating floor is the last frame plus one period
  (times the window's divisor).
- **Backpressure** is unchanged: a window without a free slot is skipped and
  picked up on a later tick. While vblank wakes pace the loop the fence recheck
  only refreshes counts; the in-flight budget bounds latency rather than
  providing the pacing.
- **Pause and step.** A pause stops the vblank wake and a resume re-arms it;
  a step never touches it and its `dt` is the caller's, exact and unquantised.

**Swap interval:** 0 while a real vblank wait paces the loop, since a blocking
swap there is redundant and stalls the shared GL dispatcher (and, on GLX, holds
the X lock against event handling); 1 on the timer fallback, where the swap is
the only real alignment. The tearing variant, -1 (adaptive vsync,
https://registry.khronos.org/OpenGL/extensions/EXT/GLX_EXT_swap_control_tear.txt ),
is used only for a window that allows tearing (below). That windowed content
does not tear at interval 0 under a compositor is unverified for independent
flip and unredirected fullscreen. Where a blocking swap can block indefinitely
(Wayland, a hidden surface), the interval is 0 everywhere, fullscreen
included, and the platform never swaps a surface before its frame callback
has arrived. Unverified: whether Mesa's EGL turns interval 0 into the `async`
tearing hint; if it does, the Wayland backend keeps the hint at `vsync`
unless the window allows tearing.

**Tearing is a per-window preference** of the `ase` window, not a consequence
of the swap interval; `bqui` does not expose it for now. It can be changed at
any time after the window is created, and the platform applies it from the
next frame. It is a preference, not a guarantee: whether a frame tears depends
on the platform, the compositor's settings and whether the window is
fullscreen. How each backend allows it (unverified):

| backend | allowing tearing |
|---|---|
| WGL | `wglSwapIntervalEXT(-1)` (adaptive), at any time |
| GLX | `glXSwapIntervalEXT(-1)` with `GLX_EXT_swap_control_tear` |
| Wayland (future) | the `wp_tearing_control_v1` presentation hint, applied with the next commit |
| Vulkan (future) | the present mode: swapchain recreation, or `VK_EXT_swapchain_maintenance1` |

### Windows

The compositor clock is loaded from `dcomp.dll` at runtime, with
`IDXGIOutput::WaitForVBlank` as fallback, so the build does not require Windows
11. Both block, so they run on a waiter thread that stamps the wake time, keeps
it in a one-slot mailbox and `post`s to the loop only when no post is pending.
While no frame is wanted the thread blocks on an "armed" event. A wait
that fails or returns without blocking (under about a millisecond: display
off, device removed) counts as no vsync; the test does not depend on the
period, which can be stale or another monitor's. After a few in a row the
platform falls back to the timer, and tries the waiter again on the next
display change and every two seconds, so a display that slept gets vblank
pacing back. A newly opened source counts only once a first wait on it has
blocked and succeeded. The `WaitForVBlank` fallback (Windows 10) waits on the
primary output, so a window on another monitor is paced by the primary's
vblanks until per-display pacing (stage 5).

| source | gives | verdict |
|---|---|---|
| `DCompositionWaitForCompositorClock` | wake per compositor frame; frame id, time, period via statistics | primary (Windows 11, build 22000) |
| `IDXGIOutput::WaitForVBlank` | wake per vblank, per output | fallback (DXGI 1.0) |
| timer + `DwmGetCompositionTimingInfo` | period and vblank phase | last fallback |
| blocking `SwapBuffers` at interval -1 | implicit alignment, blocks the GL thread | replaced |
| `D3DKMTWaitForVerticalBlankEvent` | as `WaitForVBlank` | rejected |
| `DwmFlush` | nothing | rejected |
| DXGI frame-latency waitable | a "start the next frame" slot | rejected for WGL |

- `DCompositionWaitForCompositorClock` halts a thread until the next compositor
  clock signal or until one of the given handles fires, and returns at once with
  `STATUS_GRAPHICS_PRESENT_OCCLUDED` when the display is off:
  https://learn.microsoft.com/en-us/windows/win32/api/dcomp/nf-dcomp-dcompositionwaitforcompositorclock .
  The clock is a display-independent heartbeat that follows DRR boosts and
  replaces `WaitForVBlank`; it is a wait rather than an event so the vblank
  interrupt can be turned off when nothing waits. Per-frame timing comes from
  `DCompositionGetFrameId` / `DCompositionGetStatistics` and
  `IDCompositionDevice::GetFrameStatistics` (`nextEstimatedFrameTime`, a
  candidate for a predicted `P` later; its semantics are unverified):
  https://learn.microsoft.com/en-us/windows/win32/directcomp/compositor-clock/compositor-clock .
- `IDXGIOutput::WaitForVBlank` halts a thread until the next vblank of an
  output:
  https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgioutput-waitforvblank .
  Its behaviour with the display off or under DRR is undocumented.
- `DwmGetCompositionTimingInfo` gives `qpcRefreshPeriod` and `qpcVBlank`; since
  Windows 8.1 its `hwnd` must be NULL:
  https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/nf-dwmapi-dwmgetcompositiontiminginfo .
  Per-monitor rates for the multi-monitor stage would come from
  `EnumDisplaySettings` or `QueryDisplayConfig` (unverified).
- Rejected: `D3DKMTWaitForVerticalBlankEvent` is a driver-kit thunk that adds
  nothing over `WaitForVBlank`
  (https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmthk/nf-d3dkmthk-d3dkmtwaitforverticalblankevent );
  `DwmFlush` waits for the caller's own outstanding updates, so its wake time
  with nothing pending is unspecified
  (https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/nf-dwmapi-dwmflush );
  the frame-latency waitable needs a DXGI swapchain
  (https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_3/nf-dxgi1_3-idxgiswapchain2-getframelatencywaitableobject ),
  which WGL reaches only through `WGL_NV_DX_interop2`
  (https://registry.khronos.org/OpenGL/extensions/NV/WGL_NV_DX_interop2.txt ),
  replacing the whole present path - and it is backpressure, not a clock.

### X11

X Present is an optional dependency (`libXpresent` or xcb-present); without it
the platform uses a timer at the display rate. `XPresentNotifyMSC` requests a
`PresentCompleteNotify` event carrying `ust` and `msc`, cancelled if the window
is destroyed:
https://manpages.opensuse.org/Leap-15.6/libXpresent-devel/XPresentNotifyMSC.3.en.html ,
https://www.mankier.com/3/xcb_present_notify_msc .
The events arrive on the X connection, which is already the loop's wake source,
so no thread is needed: event handling delivers the vblank, and arming sends one
request per tick.

- `GLX_OML_sync_control` gives the rate (`glXGetMscRateOML`), but its waits
  block the calling thread and need a current context, with no fd:
  https://registry.khronos.org/OpenGL/extensions/OML/GLX_OML_sync_control.txt .
  It serves only as a rate query.
- `GLX_SGI_video_sync` blocks and needs a current direct context; rejected:
  https://registry.khronos.org/OpenGL/extensions/SGI/GLX_SGI_video_sync.txt .
- The RandR rate of the CRTC's mode, `dotClock / (hTotal * vTotal)`, with
  `RRScreenChangeNotify` on changes, is the other rate source (unverified).

### Dummy, headless and steps

The dummy platform reports a fixed 16667 us period with no phase; the timer
path makes `dt` whole multiples of it, with no special case. A step resets
`P_prev` to now, so the first tick after a stepped pause counts from the
resume. A virtual test clock would replace the wall clock behind `P`, not add a
source.

## The cadence

Per window, the frame scheduler is a two-state machine:

```
        external change (observe fires -> requestFrame)
  IDLE ------------------------------------------------> ACTIVE
   ^                                                       |
   |  render result: not animating (re-arm observe)        | render result:
   +-------------------------------------------------------+ still animating
                                                           (requestFrame)
```

- **idle**: `observe` is armed on the window's root signal; the loop sleeps. The
  window renders nothing.
- **idle -> active**: an external leaf invokes `observe`'s stored callback, which
  calls `requestFrame` and so asks the platform for a frame.
- **active tick** (on a frame the platform produces): advance the window's
  frame-time signal to the frame's intended present time, evaluate the graph to
  build the render tree, render it, and submit with an async fence. The
  **render result reports whether animations are still running**.
- **active -> active**: still animating -> `requestFrame` again (stay armed).
- **active -> idle**: nothing animating -> **re-arm `observe`**, request no
  frame, sleep.

Two drivers, cleanly separated: **`observe` drives idle -> active** (discrete
external changes), and the **render result drives active -> active** (animation).
`observe` alone cannot drive animation - an animated value depends on the
frame-time signal, which only advances when we render, so there is nothing for
`observe` to fire on. The render result closes that loop.

## `signal::observe`

`observe` is the idle wakeup, and the whole on-demand story rests on it:

- It walks the graph from the window root and registers a callback on every leaf
  that can change from **outside** - `signal::input`, stream-to-signal connectors,
  async-backed signals.
- On an external change the leaf invokes the callback **immediately, without
  evaluating the graph**. So the callback is cheap (just `requestFrame`), and a
  burst of changes coalesces into one armed frame.
- It is **one-shot and re-armed on each idle entry**. This is not a limitation but
  the correct choice for a *dynamic* graph: `forEach` and conditionals reshape
  which leaves are external, and re-walking on idle re-discovers them. A persistent
  subscription would go stale. During active mode `observe` is not armed at all -
  every frame evaluates fresh - so reshaping there is picked up for free.

Because `observe` is armed **only while idle**, the frame-time advance we do each
active tick cannot masquerade as an external change and re-arm us into a
busy-loop.

**Ordering rule (a real correctness dependency on single-threadedness):** re-arm
`observe` *inside* the going-idle step of the tick, before yielding to the loop. An
input or stream delivery only runs as a source callback *after* the current tick
returns, so as long as re-arm is part of the tick, the next external change is
always caught. Re-arming after yielding would open a lost-wakeup window.

**What to verify.** The failure mode is not a leaf type - it is a *combinator that
does not forward `observe` registration to its inputs*. If `map` / `join` /
`forEach` / conditional register on themselves but not recursively on their
upstream external leaves, a change below them fires nothing and that subtree
silently freezes while idle. The test matrix is therefore **{`signal::input`,
stream->signal, async-backed} x {reached through `map`/`join` and the dynamic
`forEach`/conditional}**, asserting the callback fires exactly once per change.

## The GPU fence is async, not awaited

The frame submits a command buffer with a fence and **posts** its completion back
onto the loop rather than blocking on it: the fence's continuation runs on the loop
thread via the threadpool -> `post` seam ([`runloop.md`](runloop.md)). The loop
keeps servicing input and vsync while the GPU works. Back-pressure is an in-flight
cap: the fence continuation is what releases a slot and requests the next frame, so
the pipeline never queues more than N frames deep and never stalls the loop thread.
(ase now polls the fences instead; see `docs/decisions.md`.)
The cost is a touch of latency the frame after a stall actually resolves - an
acceptable trade for a responsive loop.

## The cut

A **cut** is an interval in which a window is not rendered although it lives:
minimised (decided: minimised windows are not rendered), later also fully
occluded, and on mobile an app whose surface went away. Rule 3 makes it a
problem: if `dt` counts from the window's own last frame, the first frame after
a long cut gets the whole cut as `dt`, and anything integrating `dt` jumps.

**What exists today.** A minimised or unmapped window is suspended; see
[Implemented today and planned](#implemented-today-and-planned). Occlusion is
not detected, and `isVisible` still reports only the app's own `setVisible`.

**Decided: the frame says whether it is continuous, and the window reports
its state.** Dropping the cut from `dt`, as the old stall cap did, was
rejected: `dt` stays honest and the flag tells a consumer when not to step
across it.

1. A window that is cut is skipped by the scheduler and by rendering, and does
   not count as wanting frames. So when every window is cut the loop idles.
2. The frame info carries three things: the intended present time, `dt` since
   the window's last frame, and whether the frame is **continuous**. `dt`
   always includes the gap; nothing is dropped from it for a cut.
3. A frame is continuous when the window is being rendered constantly: the
   frame was asked for during the previous frame's callback, for the next
   frame, and the window was not cut in between. It is not continuous after
   any idle time (the previous callback did not ask for the next frame), after
   a suspend (minimised, backgrounded) or after the platform withheld frames
   from the window, and for the window's first frame. A
   consumer that integrates `dt` restarts on a frame that is not continuous
   instead of stepping across the gap.
4. The timeline does not stop for a cut. It runs on while every window is cut,
   as it does while the app idles, and a window resumes at the current time. A
   pause token still excludes its interval (rule 4); that is a deliberate
   control, not a cut.
5. The platform reports suspend and resume per window, as far as it can
   detect them, as it reports close; `bqui::Window` exposes it as a `bool`
   signal. Wayland has `xdg_toplevel.suspended` (xdg-shell v6) and otherwise
   only a frame-callback timeout. The change is delivered on the
   app context in a tick of its own, which runs even when no window renders.
6. Sources: Windows `WM_SIZE` with `SIZE_MINIMIZED` / `SIZE_RESTORED`
   (https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-size ); X11
   `UnmapNotify` / `MapNotify`, since iconifying unmaps a window (unverified
   across window managers); on mobile the surface detaching and reattaching.
   Decided for now: X11 also suspends a window unmapped by the app hiding it
   or by a workspace switch, while Windows does not suspend a hidden window.
   Occlusion is left for later.

The mobile case is the same mechanism: a backgrounded app has every window cut,
so the loop idles and each window reports suspended, then resumed.

## Per-window independence

The contract treats windows as independent: each window has its own **surface,
signal context, `observe` registration and `requestFrame` state**, and may be
paced to its own display. The implementation uses one app timeline (one `Frame`
per tick, shared by the windows rendered on it; see [How the implementation
keeps it](#how-the-implementation-keeps-it)), kept because it is simpler and
exact for same-refresh desktop. Per-window time is additive: the per-window
signal contexts already exist, so relaxing the shared timeline into per-window
time is a change of policy, not of structure.

## What lives where

- **`btl::RunLoop`** - unchanged. Readable/timer/post is enough; a waiter
  thread `post`s and X Present arrives on the X fd. Frames and vsync stay out
  of it.
- **`ase`** - the pacing: the per-display vblank wake and its fallbacks, the
  frame scheduler (arm/disarm, render, async fence), the frame timeline, and
  cut detection. On the push platforms the display callback feeds the adapter
  loop.
- **`bqui`** - the frame policy over the scheduler (`observe` wiring, the
  cadence state machine, `requestFrame`, animation continuation), the
  window/surface reconciliation in `App`, and the window state signal. The
  frame callback's result reports "wants another frame" (animating), distinct
  from the old "shut down" bool.

## Implemented today and planned

**Implemented:** on-demand frames (`requestFrame`, the frame callback's delay,
`observe`, idle sleep); fence backpressure, polled; one frame timeline across
run, pause, step and resume, with no cap on `dt`; per-window signal contexts.
Stage 1: a window's `dt` counts from its own last frame (the tick's `dt` for a
first frame), and the frame carries the continuity flag. A frame is continuous
when the window's previous callback asked for its next frame, that is a delay
of at most one period or `requestFrame` during the callback, however late it
comes: a stall, fence backpressure or a long step delays it but leaves it
continuous, with the delay in `dt`. A longer delay is never continuous, so the
flag does not depend on other windows' cadence. The `Platform::run` callback's
frame is never continuous. A window's signal contexts are updated only on some
of its frames, so bqui gives their `FrameInfo` its own `dt`, counted from their
last update, and marks it continuous only when that update ran on the window's
previous frame and asked for this one. Nothing consumes `dt` in the toolkit
today (avg reads absolute time), so the per-window `dt` is latent.
Stage 2: the period is a per-tick query of the backend's display timing (the
`PlatformBase::displayTiming` hook), and every tick's `P` lies on the grid by
the timer path above. `dt` is the rounded number of periods since the last
present, at least one, so it stays whole when the vblank jitters and after a
resume; a step's `dt` is the caller's. The continuity rule's period is the
tick's. A period that is not positive falls back to the 60 Hz default. WGL
reads the period and the vblank phase from `DwmGetCompositionTimingInfo` every
tick, which gives the composition rate, not a per-window one; without it, the
fastest `EnumDisplaySettings` rate among the windows' monitors, re-read at most
once a second, then 60 Hz. GLX reads `glXGetMscRateOML` for each window at most
once a second under the X lock and takes the fastest, else 60 Hz, with no
phase. The dummy platform has a fixed period and an optional vblank that a test
can set.
Stage 3: `PlatformBase` takes vblank wakes through the protected hooks above
(whether the backend has them, arm and disarm, deliver a wake from any thread).
While a backend has them, a tick due within a period waits for the next wake and
presents a period after it, and a later one sleeps on a timer until a period
before it. A wake is snapped to the nearest vblank when the display timing has a
phase. It ticks only when the last frame has not taken its vblank and the frame
time it gives, with `dt` rounded to whole periods, reaches the earliest due
window; a wake not later than the last one handled in the same run is dropped. A
tick that waits for a wake ticks on a timer two periods after its tick time if
none came. The wakes are armed only while a tick waits for one, including while
a window waits for a fence slot, and that wait is rescheduled when a fence frees
a slot; a pause disarms them on the next wake. WGL runs the waiter thread: the
compositor clock from `dcomp.dll`, waited on with no extra handles so a tick is
its only success, else `WaitForVBlank` on the primary output, both loaded at
runtime. A newly opened source makes the waiter available only once a first wait
on it has blocked and succeeded. Disarmed, the thread blocks on an event. Three
waits in a row that fail or return in under 1 ms mark it lost: it wakes the
loop, which reschedules a waiting tick on the timer, and it tries again on
`WM_DISPLAYCHANGE` and every two seconds. WGL swaps at interval 0 while the
waiter is available and 1 otherwise, so 1 after the waiter is lost, set on the
render thread before a window's swap when it differs from the value last set on
that window or on its shared context. The `ase` window has a tearing preference,
off by default and not exposed in `bqui`; WGL and GLX turn it into interval -1
where `EXT_swap_control_tear` exists. GLX swaps at interval 1 otherwise, since
it has no wakes yet. The dummy platform can simulate wakes for tests.
Stage 6: the `ase` window is suspended while it cannot be presented
(`Window::isSuspended`) and reports each change to a callback on the loop
thread. WGL suspends on `WM_SIZE` with `SIZE_MINIMIZED`, keeping the size it
had, and resumes on `SIZE_RESTORED` or `SIZE_MAXIMIZED`; GLX suspends on
`UnmapNotify` and resumes on `MapNotify`, so a window unmapped by the app
hiding it or by a workspace switch is suspended too, while a WGL window the
app hides is not; the dummy window can be suspended by a test. The scheduler
skips a suspended window when it renders, when it picks the next tick and when
it counts windows held back by fences, so it neither renders nor presents, and
a loop whose windows are all suspended idles. A suspend makes the window's next
frame not continuous; a resume requests a frame, which the next tick renders
with `dt` from the window's last frame, the cut included. A request made while
suspended stays pending. `bqui::Window::isSuspended` is a `bool` signal over an
input in the window's shared data, set by the `WindowBridge` from that
callback; a context that reads it is woken through `observe` like any input,
so the `App`'s `running` context sees a change in a tick of its own. It is
false while the window is not open.

**Not implemented:** vblank wakes on X11. No backend predicts `P` beyond the
grid. Occlusion is not a cut.

**Stages.** Each is separately mergeable. Stages 1-3 and 6 (above) are done;
2, 3 and 6 are checked on CI for the dummy path only. The vblank-paced WGL
path builds but has not run on an unlocked desktop; stage 6 was checked on a
WGL window minimised and restored by message, with the session locked. GLX is
unverified at runtime, and its stage 6 part was not compiled. Stages 3-5
change no `bqui` API (stage 3 adds only the `ase` window's public
`Window::setTearingAllowed`); stage 6 added the suspended signal to
`bqui::Window` and clears the continuity flag across a cut.

3. **Windows waiter.** Compositor clock with the `WaitForVBlank` fallback and
   the guards; interval 0 while it paces, and the `ase` window's tearing
   preference, which takes over the swap interval. Manual check only, since
   the real swap paths are dark on CI.
4. **X Present.** The optional dependency, `NotifyMSC` through event handling;
   interval 0 while it paces. Checked by hand on an X server and Xwayland.
5. **Multi-monitor.** Window-to-display mapping, the main display as the
   fastest one with a window wanting frames, per-window divisors, invalidation
   on display changes. Needs two monitors at different rates.
6. **The cut.** Detect minimise, skip cut windows, the window state signal.

Later: predicted `P` from `nextEstimatedFrameTime` or Wayland presentation
feedback; occlusion; per-window time; the variable-rate policy.

**Non-goals.** Fully separated per-window loops (see
[`render-architecture.md`](render-architecture.md), "Cadence"). The
window/surface split degrades to "surface always present" on desktop at no
cost.
