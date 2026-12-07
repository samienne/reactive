# r3 - agent notes

*Last verified against `3404e1f8` plus uncommitted work (2026-12-04).*

Internals, entry points and traps for the 3D renderer. Concepts and usage are
in `readme.md`; project-wide conventions are in the top-level `docs/`.

## Frame path

- `ForwardPass::render` (`forwardpass.cpp`) reads its `Forward` setup source,
  then the camera and environment sources from it, builds a `View`, runs
  `collect` over the providers, sorts the `DrawList`, then records a clear
  and the draws into one `ase::CommandBuffer` and submits it to the context's
  main queue.
- `Renderer` (`src/renderer.h`, private) turns a draw list into `ase`
  commands. `makeChunks` (`src/batching.h`) groups the sorted items into
  chunks of at most 96 with one mesh and material: opaque items by key in
  first-seen order, blended items only in consecutive runs. Each chunk is one
  instanced draw.
- It uploads the `Frame` block (binding 0) and the items (binding 1) into two
  stream uniform buffers each frame. A chunk's items are packed at 160 bytes
  from an offset aligned to 256 (the largest
  `GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT` of any known implementation; GL sets
  no upper bound and the value is not queried), and its uniform set binds a
  whole 96-item block from there, so the buffer runs one block past the last
  offset. Uniform sets are kept per 256-byte slot, made on first use.
- A chunk's `ase` draw `z` is its smallest sort key when opaque and its
  largest when blended. The GL backend keeps opaque draws in submission
  order and moves blended ones after them by descending `z`, so chunk order
  decides depth ties between coplanar or touching surfaces (a box on the
  ground, two bones at a joint), and a change in grouping can change a few
  such pixels. Output is byte-stable across runs only because nothing in
  that order depends on an address.
- Blended chunks get strictly decreasing `z` (`makeChunks` nudges a tie
  below the previous one), so their order never rests on the sort's
  tie-breaking.
- `ghostMaterial` writes no depth, so ghosts never hide each other or what
  is drawn after them; overlapping ghosts add up in list order, which is only
  approximately back to front within a chunk (items sort by their model's
  translation). At the low opacities ghosts use the error does not show.

## Caches

- Vertex and index buffers per mesh and programs per material live in an
  `OwnedCache` (`src/ownedcache.h`) keyed by the object's address. Each entry
  holds the object's `shared_ptr`, so the address cannot be reused while the
  entry exists. Pipelines are keyed by the (material, mesh) pair.
- After each `draw`, entries whose object only the cache holds are evicted,
  with the pipelines that used them. A mesh kept alive elsewhere (the
  built-ins hold theirs in a function-local static) keeps its GPU objects; a
  provider that makes a new mesh every frame uploads it every frame.
- `release()` drops everything. `Pass::release` must run before the context is
  destroyed; in `bqui` that is the `RenderHandle` release callback.

## Shaders

- Material sources are bodies: the renderer prepends `#version 330`, the
  `GL_ARB_shading_language_420pack` extension (for `binding =` on the blocks),
  the two blocks and `applyFog`. A material must not declare any of these.
- The item block is an array `r3Items[96]`; `item` is a macro for
  `r3Items[gl_InstanceID]` in the vertex stage and `r3Items[r3Instance]` in
  the fragment stage, where `r3Instance` is a flat varying. The vertex body
  defines `vertexMain()` and the renderer appends the `main` that sets
  `r3Instance` and calls it. The array length is written in the prelude and
  as `maxInstances` in `renderer.cpp`; change both together, keeping the
  block under 16384 bytes.
- The `normalMatrix` it uploads is the sign-corrected cofactor matrix of the
  model's upper 3x3, not its inverse transpose: the same up to a positive
  scale, and defined for a box with a zero size. Shaders must normalise the
  transformed normal.
- `boneMaterial` tapers `boneMesh` in the vertex shader (`params.x` is the
  end-to-start ratio) and transforms the gradient of the tapered faces as the
  normal. Every bone of every skeleton therefore shares one mesh and one
  material; keep it that way so instancing can batch them.
- `gridMaterial` clamps `params.w` (the cell size) to `1e-4`, so a zero cell
  draws a plain floor rather than dividing by zero.

## Shadows and marks

- `flatShadow` collects its casters' items for the same view and time and
  emits each again with the model `flatShadowMatrix * model` and a blended
  material made from the caster material's vertex body and a fixed colour
  fragment, so tapered bones cast tapered shadows. Those materials are
  cached in the provider (an `OwnedCache` keyed by the caster material),
  so the renderer's per-material programs stay cached too. Each `emit`
  ends with `evictUnshared()`: an entry whose caster material nobody else
  holds is dropped, and the renderer then drops its program, so a caster
  that makes new materials does not leak programs.
- The light test is `!(y >= 0.001)` on the normalized direction, so a zero
  or NaN direction draws nothing; `flatShadowMatrix` itself asserts y > 0.
- The shadow material culls back faces whatever the caster culls: seen from
  above, the light-facing faces of a convex item cover its shadow exactly
  once. Blended items write no depth, so where two items' shadows overlap
  the overlap is darkened twice; a stencil would fix it and `ase` has none.
- The plane is lifted by `FlatShadow::height` (2 mm) rather than with a
  depth bias, which `ase` does not offer, so the floor and the shadow do
  not fight for depth. At very grazing views of distant shadows the lift
  can fall below depth precision and flicker.
- Marks are depth tested; a mark inside a body (a centre of mass inside the
  torso) is hidden by it.

## Signal front end

- Apps build scenes as `Content` and show them through `r3ui::View` or a
  `Driver`; a `ForwardPass` built from a fixed provider list is the low
  level underneath, used directly only by `r3shot`.
- r3 depends on `bq` for `content.h` and `driver.h` only; providers, the
  renderer and passes never see a signal. The signal graph runs on structural
  change, never per frame.
- `lift` (`detail::Lift`) and `source` (`detail::Bridge`) are custom `bq`
  nodes in `content.h`. Their state (the last arguments and provider, the
  `MutableSource`) is per `SignalContext`, so one setup signal evaluated in
  two contexts builds two sets of providers and two bridged sources. Never
  evaluate it in a throwaway context to peek at the value.
- Both nodes report the input's `didChange` even when they keep the provider
  or the source. That tick is deliberate: it is what makes the publisher set
  the slot and redraw after a bridged value changed.
- `bq`'s generic code must call its own `constant` qualified
  (`signal::constant`): `ProviderList` brings `r3` into ADL, and
  `r3::constant` is as good a match.
- `forEach` throws from an update on a duplicate key, and its context must
  then be discarded; a `Driver` is then unusable.
- A window hosts the setup signal through `r3ui::View` (`src/r3ui`), not
  through anything in r3. `r3app` is the smallest user (a fixed `group`
  and a camera source); `animview`'s `makeScene` is the largest, and
  `animviewtest` drives it through a `Driver` (toggles, ghost identity).

## Traps

- Face culling comes from the material through `ase::CullMode`; front faces
  wind counterclockwise, and `cubeMesh` winds its faces outward.
- `Source::version()` and `read()` are separate calls; read the version first,
  or use `readVersioned()`, which takes both under one lock.
- `map` adds input versions; it cannot see time. `trajectory` changes every
  frame while playing at an unchanged version, so never cache a mapped value
  by version alone across frame times.
- A `Playback` anchor can sit outside the track (after `scrub`, or a paused
  non-looping track); `playbackTime` wraps or clamps on every read, so store
  the playback, not a derived track time.
- Anchor a playback change at the frame time it first shows. A UI thread's
  idea of "now" (say, the last rendered frame's time) goes stale while
  nothing renders, and the anchor then jumps; `PlaybackControl` defers each
  change to the render thread's next `apply(frameTime)`, which swaps the
  queue out under the lock and runs the changes without it. A change may
  therefore queue another one (it waits for the next `apply`), and a change
  that throws drops the batch it was in rather than applying it twice.
- `skeleton` draws only the bones both the shape and the pose have; a pose
  with too few bones silently drops the rest.
- `batch` (`include/r3/batch.h`) is a header template; `emit` calls the
  rule for every row each frame, so a large table costs CPU per frame even
  when most rows return nothing.
- `r3test` covers sources and `identical`, content and the driver, view
  maths, draw lists, `OwnedCache`, playback,
  tracks, bone maths, marks, shadow matrices and providers, sRGB encoding,
  chunking (it compiles
  `src/batching.cpp` itself, as `makeChunks` is not exported) and `batch`,
  with no GL context. The renderer's GL output is
  tested only by `r3shot --check` (`src/r3shot/main.cpp`), which needs
  a GPU and is not a registered meson test: CI runners have no GPU and may
  have no GL 3.3 context at all. Without `--out` the check writes no
  images.
- `snapshot` relies on queue order: the readback is submitted after the pass's
  commands on the same main queue, so it sees the finished frame. It makes a
  new target each call. It flushes the queue before returning: the readback
  resolves while the queue still holds the commands, and if the render thread
  then drops the last `Framebuffer` reference, `~GlFramebuffer` waits on its
  own dispatcher and the context deadlocks (an `ase` bug). On its ten-second
  timeout it cannot flush (the render thread may be hung), so it leaks the
  target instead of dropping it and throws `SnapshotTimeout`. The pass's
  other GPU objects may still sit in the queue, so after that throw a
  caller must not release the pass or destroy the context; `r3shot` and
  `animview` print the error and `std::_Exit`.
