# r3

`r3` is a small 3D renderer on top of `ase` and `bq`. It draws a scene of
meshes into an `ase` framebuffer with a perspective camera, one directional
light and distance fog. It is experimental, and has only what its sample apps
need.

An app describes its scene with `bq` signals as **`Content`** and shows it
with `r3ui::View` in a `bqui` window, or with a **`Driver`** without one (see
Scenes from signals). The pieces underneath (sources, providers, passes) can
also be put together by hand; that is the low level the signal front end is
built on.

## Sources

Scene values are written outside the renderer and read by it when a frame
shows. A **`Source<T>`** is such a value: `constant(value)` never changes, and
a **`MutableSource<T>`** is set by its owner from any thread. Each read takes a
time, and a version tells a reader whether the value may have changed.
`map(f, sources...)` derives a source whose value is `f(time, values...)` and
whose version changes when an input's does; a value that `f` computes from the
time changes without a new version.

## Providers and draw lists

A **provider** turns sources into **draw items** for a view at a time: each
item is a mesh, a material and the per-object values the material reads (a
model matrix, a colour, four parameters). Providers never talk to the GPU, so
they can be shared and tested without a context. The built-in providers are
`boxes` (coloured boxes), `ground` (a floor with grid lines), `skeleton`
(see below), `marks` and `flatShadow` (see Debug marks and shadows).

`batch(table, rule, mesh, material)` draws many objects of one mesh and
material from a table: the source reads a shared vector of rows, and the
rule turns a row and a time into the object's values, or into nothing to skip
the row. An optional clock source maps the frame time to the time the rule
sees, so a batch can follow a playback.

The renderer draws items that share a mesh and a material together, as one
instanced draw per up to 96 items, so a few hundred boxes or the bones of
several skeletons cost a handful of draws.

A **`Mesh`** is immutable vertex data with named attributes. A **`Material`**
is a pair of GLSL bodies plus fixed state (face culling, blending); the
renderer gives them the camera, light and per-object values as uniform blocks.
The vertex body defines `vertexMain()` rather than `main`, which the renderer
supplies.
`litMaterial`, `unlitMaterial`, `gridMaterial`, `boneMaterial`,
`ghostMaterial`, `cubeMesh`, `quadMesh`, `boneMesh` and `markerMesh` are the
shared built-ins. `ghostMaterial` is
`boneMaterial` blended at the opacity `color.a`, for faint bones such as
candidate skeletons behind a chosen one.

## Skeletons and poses

A **skeleton** is a list of bones drawn as boxes that taper along the bone.
Its `SkeletonShape` is fixed: each `BoneShape` has a length, widths at both
ends, a depth and a colour. A **`Pose`** places every bone in the world: a
`BonePose` is the bone's proximal joint and a rotation that turns its local
+x onto the bone. Poses carry no hierarchy; whoever makes them works out the
joints, so data from a simulator or a file feeds in directly.
`skeleton(shape, poseSource)` draws the pose a source reads.

A **`PoseTrack`** holds poses sampled at a fixed step from a start time.
`samplePose` interpolates it (origins linearly, rotations along the shortest
arc) and clamps outside it. A **`Playback`** is plain data saying where a
track is: playing or paused, looping, a speed, and an anchor pairing a frame
time with a track time. `playbackTime` turns a frame time into a track time;
`play`, `pause`, `setSpeed`, `setLoop` and `scrub` return a new `Playback`
anchored so the shown time does not jump, and `atEnd` tells when a track
that does not loop has run to its end, so an app can pause it there and
stop asking for frames. They need the current frame time,
which only the render thread knows, so an app with controls keeps the
playback in a `PlaybackControl`: a control queues a change, and the render
callback applies the queued changes at its frame time before drawing.
`trajectory(trackSource, playbackSource)` is the pose source to draw.

## Debug marks and shadows

A **`Mark`** is debug geometry: a line from one point to another, drawn as a
thin square bar, or a point, drawn as a small diamond. `marks(source)` draws
the marks a source reads, unlit and depth tested, so a source mapped from a
pose can show contacts, a centre of mass or a target as it moves.

`flatShadow(casters, shadow)` flattens what other providers emit onto a
horizontal plane along a fixed light direction and draws it as a dark,
blended silhouette. It needs no extra pass: each caster item is drawn again
with `flatShadowMatrix` folded into its model. A **`FlatShadow`** lifts the
plane 2 mm above the floor by default, so the shadow does not fight the floor
for depth. Only opaque items cast, and two casters whose shadows overlap
darken the overlap twice.

## Scenes from signals

A scene is described with `bq` signals, so a toggle, a list of ghosts or a
choice of camera can change while it shows, and only what changed is rebuilt.
**`Content`** is a signal of a provider list:

- `content(provider)` is one fixed provider.
- `group({...})` joins children in order; a braced list mixes contents, nested
  lists and `bq::signal::forEach` results, which build one content per key and
  keep it while the key stays.
- `when(on, content)` shows the content while `on` is true. The content stays
  alive while off, so it comes back with the same providers.
- `lift(build, signals...)` builds a provider from signal values. `build` runs
  again only when a value is not `identical()` to the one it was built from:
  sources compare by shared state, pointers by address, vectors element by
  element, anything else with `==`; a type without `==` does not compile.
- `source(signal)` turns a signal into a `Source` that each new value sets. The
  source stays identical, so a provider lifted over it is never rebuilt, but
  the change still reaches the top, which redraws.

A structural change makes new providers only where an input changed; every
other provider keeps its object, so the renderer keeps its GPU objects too.
Use `lift` over plain values by default; bridge with `source` where a rebuild
is costly (a provider that makes materials, such as `flatShadow`) or the value
changes often. Per-frame values (a playback, a dragged camera) stay in
sources: the signals never run per frame.

`forward(camera, content, environment)` makes the signal of a **`Forward`**
setup: which camera source, which providers, which environment source. Two
things show it:

- **`r3ui::View`** (`src/r3ui`) in a `bqui` window. It evaluates the signal in
  the window's own context, so `bq` inputs set by buttons reach it like any
  widget's inputs.
- A **`Driver`** without a window, for headless renders and tests: it
  evaluates the signal in a `bq` context of its own, and each `update()`
  advances it one frame and sets the source `slot()` returns when the
  setup changed.

Signal state lives in the context that evaluates it, so one setup signal
belongs to one view or driver.

`r3app` is the small example: a fixed `group` of a ground and boxes, with a
camera source that a drag sets. `animview` builds a larger `Content` whose
marks, shadow and ghost count change while it runs.

## Passes

A **pass** renders one frame of a size at a time into a target; it is what a
view or a driver's user renders with. A **`ForwardPass`** reads a `Forward`
setup from a source at the frame time, collects what the providers emit, sorts
it (opaque near to far, then blended far to near), clears to the background
and draws. A new setup keeps the pass and its renderer, so GPU objects for
what the old and the new setup share stay. A pass keeps the GPU objects it
made until `release()`, which must run before the `ase` context goes away.

At the low level a `ForwardPass` is built directly from a camera source, a
provider list and an environment source, with no signals: a fixed scene whose
values change only through sources needs nothing more. `r3shot` works that
way. Showing such a pass in a window means rendering it from a `bqui`
`RenderHandle` callback and releasing it from the handle's release callback,
which is what `r3ui::View` does.

## Images without a window

`snapshot` renders one frame of a pass into an offscreen target and reads the
pixels back, sRGB-encoded with the top row first; `writePpm` saves them.
`projectToPixel` finds where a world point lands in the image. Reading back
needs a real GPU context: the dummy `ase` backend cannot.

`r3shot` is a console tool built on these. It renders fixed scenes at the
given times into `<out>/<scene>-<ms>ms.ppm` without opening a window. `--out`
defaults to the current directory, except with `--check`, which then writes
no images and only tests pixels:

```sh
./lw.sh --no-input run Release:clang-cl-18.1.7 r3shot -- \
    --scene all --size 800x450 --times 0,0.25,0.5 --out shots --check
```

The scenes are `boxes`, `skeleton` (a biped walking on a synthetic track,
seen by a camera that follows it), `crowd` (four hundred boxes and a row
of eight walkers drawn by one `batch`) and `marks` (a point and a line mark
and a floating box with a flat shadow). With `--check` it tests pixels (the
background colour, each box's colour at its projected centre, lit faces that
differ, depth order; each limb's colour at its projected middle, and that
the skeleton frames change over time; in `crowd`, boxes from every instanced
chunk and each walker's torso; in `marks`, each mark's colour and that the
shadow darkens the floor without hiding it) and exits with 1 when one fails.

## Layout

- `source.h` - sources; `view.h` - camera and projection maths.
- `provider.h`, `drawlist.h` - providers and what they emit.
- `mesh.h`, `material.h` - geometry and shading, with the built-ins.
- `boxes.h`, `ground.h` - built-in providers.
- `batch.h` - a provider drawing a table of rows with one mesh and material.
- `marks.h`, `shadow.h` - debug marks and flat shadows.
- `skeleton.h` - bone shapes, poses and the skeleton provider.
- `track.h`, `playback.h` - pose tracks and the clock that plays them.
- `pass.h` - passes, the forward setup and the environment.
- `content.h`, `driver.h` - content from signals and its headless driver.
- `snapshot.h` - offscreen frames and image files.

More passes (for example shadow maps) may come later. For internals and
traps, see `AGENTS.md` in this directory.
