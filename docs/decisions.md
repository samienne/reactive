# Decisions

*Last verified against `a662f42` (2026-08-22); the `Collection` and `forEach`
entries against `3ba9415` (2026-09-28); the pixel readback entry against
`5a26b28f` (2026-11-22); the fence and backpressure entries against `f1595378`
(2026-11-22); the remote window adapter in the frame loop entry against
`b35b75f0` (2026-11-29); the draw order entry against `882e35a7` (2026-12-27);
the text entries against `f1784a9a` (2026-12-03); the shader interface entry
against `43658e69` (2026-11-12); the seven Vulkan readiness entries against
`1d28b1a2` (2026-11-12), implemented in `ddd8c6ba` (2026-11-12) except the
compiler component, which waits for Vulkan work; the five backdrop-effect
entries against `1d28b1a2` (2026-11-12); the standard memory resources entry
against `40e6d4f0` (2027-01-01).*

Why non-obvious choices were made, so they are not re-litigated. Newest first.
Each entry is intentionally short: the decision and its rationale.

## btl uses the standard memory resources but keeps its own allocator

`pmr::memory_resource`, `monotonic_buffer_resource`,
`unsynchronized_pool_resource` and `new_delete_resource()` are the `std::pmr`
ones, re-exported into namespace `pmr`. `pmr::polymorphic_allocator`, and the
containers and helpers built on it, stay btl's own, as does
`pmr::statistics_resource`, now a counting resource on the standard base.

**Why:** btl's resources predate `<memory_resource>` and carried their own
bugs: the monotonic resource crashed when allocating after `release()`, and
the pool ignored `pool_options`. The allocator is kept because the standard one
behaves differently: it does not propagate on container copy, move assignment
or swap, and it falls back to a default resource. Code built on btl's
allocator relies on a copied or moved value keeping its source's resource and
on every container being given one explicitly. The statistics resource is kept
because the standard library has no resource that counts allocations.

## A framebuffer is a description; each queue builds its own objects

A context framebuffer (`makeFramebuffer`) records its attachments and a
generation and owns no GL object. Each GL render queue keeps its own
framebuffer objects, built on first bind from a locked snapshot of the
attachments, deleted and rebuilt when the generation moves, and deleted on
that queue's thread when the framebuffer is gone.

**Why:** an FBO belongs to one context, but a framebuffer is used from
whichever queue submits against it, and the GLX transfer queue has its own
context; an object made on one thread and deleted on another leaked there
and could delete an unrelated object. Rebuilding on change, rather than
re-attaching in place, leaves no stale attachment behind and keeps the
cache to one rule. The snapshot is copied under a lock so a queue never
sees half an update; a change applies to the commands the queue executes
after it, including ones submitted earlier. The description is also what a
Vulkan backend would build its own framebuffers from. Rejected: one FBO per
framebuffer with cross-thread deletion (the leak); re-attaching on change
(every attachment point must be reset correctly, and an unset one was not);
reading attachments without a lock (a torn read between colour and depth).

## Shadows are one union and one blur per shadow boundary; casting is opt-out

A shadow boundary takes the outlines that reach it, moves them by the
light's offset, unions them with `Shape::add` and paints the union as one
fill blurred by `contentBlur` under all of its content. The light is an
offset, a radius and a colour, in logical units, with no spread. Every
outline casts: opaque colour fills and pens set one in `bqui`, and only the
toolkit's window background opts out. No surface or widget paints a shadow
of its own. `docs/design/effect-brushes-and-shadows.md` is the full design.

**Why:** one unioned shape cannot darken where two shadows overlap or
blend twice along its own edge, which the per-surface shadow (a fill plus
a spread stroke, each blended) did. Opt-out keeps a plain card casting
without a modifier. Rejected: pending shadows placed by `Drawing::over`
(no blur, no knowledge of each other).

## Outlines are carried inside the `Drawing` and lifted out of sub-drawings

A `Drawing` carries the outline shapes of the widgets that produced it
next to its elements; the renderer never reads them. Every drawing
operation (transform, scale, clip, `filterByRect`, concatenation, `over`)
applies to both, so outlines arrive at a shadow boundary transformed and
clipped. Whatever wraps a drawing into an element holding a sub-drawing
lifts the inner drawing's outlines onto the drawing that holds the
element, through `Drawing::liftSubDrawing`, so only the outermost drawing
holds them; the root drops what no boundary took.

**Why:** the drawing operations already place and clip what a widget
paints, so the outline gets the same placement for free and no render
tree node needs to know about it. Rejected: carrying outlines next to the
drawing through the render tree, with an outline node around every shape
widget (every node kind would have to forward them).

## Sub-drawings use scratch targets and one pooled depth buffer per size

An effect element's sub-drawing input is rendered into a scratch target
by the ordinary mesh path, cleared to transparent with its depth cleared
on entry. One pooled depth buffer per target size serves every
sub-drawing of that size, which is safe because a sub-drawing is
self-contained: the sub-drawings inside it are rendered before it begins.
Every effect final pass blends premultiplied (One, OneMinusSrcAlpha), the
painter's blend, so a final pass composites a sub-drawing correctly into
the main target or into another sub-drawing.

**Why:** group opacity, content blur and a shadow's blur need a widget's
own content as a texture, and only the widget knows which content that
is, so no overlap analysis is involved: each item is drawn once, into the
target of the element that holds it. This is unlike the rejected "region
passes that re-render the overlapped items" of "Effects are pass graphs
over a scope snapshot". Depth is never read after the sub-drawing, so
nothing has to outlive its draw.

## Equal pass chains always share; final passes never merge

Within a frame, two passes with an output that read the same snapshot
and the same inputs and compare equal (shader identity, parameter bytes
and output) are one node of the pass graph, whose region is the bounding
box of what all its readers need. A pass without an output, the final
pass that paints a shape, is never merged. There is no logic that splits a
chain or decides against sharing.

**Why:** two panels with the same blur over the same backdrop then cost
one chain, and the rule stays simple by owner decision. The price is
pixels: far-apart panels blur the box that spans them. The per-frame
counters (pixels shaded against passes) measure that trade, and a pass
over a set of rectangles is the recorded refinement if it matters. A
shared Region pass sees the grown region, so a Region pass must not depend
on its own region (`conventions.md`).

## Effect sizes are logical units, converted at lowering

An effect's sizes (a blur radius, a highlight width, a pass's reach) are
given in logical units and converted to device pixels when the renderer
lowers it (`toPixels`), at the scaling factor times the scale of its
transform to the root. An effect brush and an effect element convert
alike, so an effect's sizes scale with the drawing it is in.

**Why:** an effect is built before the scaling factor is known, and a
size in device pixels would blur half as wide, relative to the content, on
a 2x display. Lowering is the first place that has both the effect and the
factor.

## A brush is a colour or an effect

`avg::Brush` holds a colour or an opaque `Effect`, so glass fills,
strokes and text wherever a brush is accepted. Two effects of the same kind
interpolate their parameters; any other pair (two kinds, or a colour and
an effect) switches sharply to the new brush at the start of the
transition.

**Why:** an effect placed by one node kind (the surface's closed effect
variant) could not fill a stroke or a text run, and a new effect meant a
new variant in two libraries. A sharp switch keeps the result of `lerp` a
single `Brush`; a crossfade would need a brush holding two brushes and a
weight.

## `avg` selects its shader language through one seam

`avg` walks a preference list - SPIR-V first, then GLSL 330 - against
`RenderContext::getShaderLanguages()` and takes the first match, instead of
hardcoding GLSL 330. One `avg` function takes the chosen language and returns
the shader bytes together with the `ShaderInterface`; today it is a GLSL
passthrough over the hand-written declarations. Implemented in `ddd8c6ba`
(`src/avg/src/shadersource.h`).

**Why:** the compiler component (see "Shader compilation lives in a component
above `ase`") is deferred until Vulkan work starts, but the place it plugs in
should exist now so that it replaces one function rather than every program
creation site. Because the seam is a passthrough, glslang and SPIRV-Cross are
not a dependency of any current build, and the dummy backend's tests exercise
the language walk without a compiler. Rejected: pulling the component in now
(a toolchain dependency for a backend that does not exist).

## Swapchain recreation is backend-internal

`PresentStatus` does not gain suboptimal or out-of-date values. A Vulkan window
recreates its swapchain inside present or resize without the caller knowing,
as the GL window's default framebuffer already resizes itself; `avg` and `bqui`
keep ignoring the status.

**Why:** swapchain staleness is a condition only the window can act on, so
reporting it to a caller who would hand it straight back is noise. The status
remains for failures the caller must act on, such as a lost device, which is
what "`present` returns `PresentStatus`" introduced it for. Rejected: adding
the values and documenting that the caller may ignore them (a contract with
nothing on the other side).

## `FORMAT_SRGB` is removed

The three-byte RGB8 `Format` is removed from `ase`. Implemented in `ddd8c6ba`.

**Why:** it has no Vulkan mapping (RGB8 is not a required format for anything),
and nothing uses it outside the format tables and one unit test. Removing it
keeps the exhaustive format switches honest. Rejected: defining it as
"emulated as SRGBA" (a format whose byte size lies).

## Pipelines declare their target formats

`PipelineDesc` is constructed from a required colour `Format` and an optional
depth `Format` (a sample count can be added later) and passed at
`makePipeline`; there is no `makePipelineWithBlend`, callers build a
`PipelineDesc`. GL and dummy ignore the formats for state and, in debug
builds, assert that every draw's framebuffer matches them. Implemented in
`ddd8c6ba`.

**Why:** Vulkan, Metal and WebGPU all need the attachment formats at pipeline
creation, Vulkan even with dynamic rendering. With the formats declared, a
Vulkan backend creates its pipeline eagerly at `makePipeline`, with no lazy
per-format variants and no first-draw hitch. There is no GL-side cache of
format-only variants: a GL pipeline is a shared program handle plus a few bytes
of state, nothing worth caching. Deduplicating programs across formats is
`avg`'s job, in `PassPipelineCache` (programs keyed by shader source,
pipelines by program, geometry and format). Corollary: a texture's size and
format are fixed at creation, not mutable through upload (implemented in
`ddd8c6ba`); `avg` already recreates textures to grow. Rejected: a
format-free `PipelineDesc` with per-format pipeline variants cached lazily
inside the backend.

## `ase` keeps GL's conventions; only the clip-space adjustment is queryable

Scissor origin bottom-left, texel rows bottom-up at upload, GL viewport
semantics: these stay `ase`'s API conventions, and a non-GL backend converts
(on Vulkan: a negative viewport height, scissor arithmetic on the CPU, row
order at upload). The one convention a backend cannot absorb is the clip-space
depth range and Y direction baked into the caller's projection, so
`RenderContext` exposes a single clip-space adjustment matrix - identity on GL;
a Y flip and z' = z * 0.5 + 0.5 on Vulkan - that `avg`'s painter multiplies
into its projection once, when the projection is built (`Painter::setSize`).
Implemented in `ddd8c6ba` (`RenderContext::getClipSpaceAdjustment`).

Only the painter's projection carries the adjustment. The effect pass vertex
shader (`passVertexSource`) and the painter's present quad emit GL clip
coordinates directly, so a backend whose adjustment is not the identity
cannot rely on it alone: those two paths have to be adjusted first.

**Why:** the conversions a backend can do are free or one-time, and the
projection is the only place the caller holds the data. Fragment-coordinate
sampling inside effect shaders needs nothing: written and sampled textures
share one memory orientation within a backend, so it is self-consistent.
Rejected: a full queryable convention struct (origin, depth range, row order)
that every `ase` consumer, including the per-pixel paths in effect shaders,
would have to branch on; and moving `ase` to top-left/[0,1], which touches the
painter's projection, every scissor caller and the GL backend for no gain.

## Shader compilation lives in a component above `ase`

`ase` lists the languages a backend accepts, creates shaders from bytes in one
of them, and takes a declared `ShaderInterface`; it never compiles,
cross-compiles or reflects shader source. A separate compiler library between
`ase` and `avg` in the dependency order turns GLSL source into bytes for a
requested language and returns the `ShaderInterface` it reflected from the
SPIR-V it compiled on the way (glslang and SPIRV-Cross as subprojects; `ase`
and the dummy backend never link them). For GL 3.3 it passes GLSL 330 through
or cross-compiles to it.

**Why:** SPIR-V bakes binding decorations into the module, so a backend cannot
remap them after the fact the way GL does with `glBindAttribLocation` and
`glUniformBlockBinding`; when one component produces both the module and the
interface, they agree by construction. `avg` generates its effect shaders as
GLSL text at runtime, and this keeps that path valid on every backend. It
refines the "runtime cross-compilation" rejection in the shader interface
entry rather than reversing it: what stays rejected is a compiler inside a
backend; ahead-of-time compilation with committed outputs remains right for
the painter's fixed shaders, and the component is the runtime path. Rejected:
a GLSL-to-SPIR-V compiler inside the Vulkan backend as an exception to "a
backend never transpiles" (the toolchain lands in `ase` and the listed
languages stop meaning what they say); a finite precompiled effect set (gives
up runtime effect generation); emitting SPIR-V directly from the effect
generator (a second generator to keep in step with the GLSL one).

## A submission may execute now or later; no backend thread is promised

`RenderQueue::submit` hands the backend a recorded command buffer and promises
only that it executes, in order, now or later. Whether that happens inline on
the caller's thread or on a thread the backend owns is the backend's business.
The backend keeps everything a submitted frame references alive until that
frame completes (its fence), and the number of frames in flight is bounded by
the window's existing `canAcquire` budget.

**Why:** the GL backend runs submissions on a dedicated thread only because a
GL context is bound to one thread, and the dummy backend already runs them
inline, so neither shape was ever a contract callers could rely on. A Vulkan
backend records and submits on the calling thread and keeps the per-queue
external synchronisation Vulkan requires inside the backend. Rejected: making
the GL shape (a submit thread per queue) the contract, which the dummy breaks
and Vulkan has no use for.

## The shader interface is declared, not introspected

A program's inputs - vertex attributes and their locations, uniform blocks
with their bindings and std140 members, samplers and their units - are an
`ase::ShaderInterface` the caller declares and passes to `makeProgram`. Every
backend consumes the declaration: GL applies the locations, bindings and units
at link and, in debug builds, reflects the linked program to check that the
shader agrees; the dummy backend just stores it. Shaders are bytes in a
language the backend lists, so GLSL text carries no `layout(binding = N)`.
Block contents are produced from the same declaration, either as a typed
`UniformBlock<T>` whose struct layout is checked at construction, or by name
through `UniformValues`, and are written once a frame into a `UniformRing`
whose upload goes ahead of the draws. `docs/design/shader-interface.md` is the
full design.

**Why:** the contract used to be split three ways - bindings in the GLSL
text, integers in C++, attribute names found by GL introspection - and no one
place owned it. An attribute the shader did not declare was silently dropped,
the headless backend resolved every name to -1 so tests could not check a
vertex layout, block bytes were laid out by hand, and every uniform update was
a `pushUpload` fence that split the draw batch. Backends for WGSL, Metal or
HLSL bind by slot and have no GL-style introspection to lean on, so names
could never be the portable contract. Rejected: keeping introspection as the
truth (GL-only, and the shader text decides what C++ must send); a slot-only
API (effect parameters arrive by name from the render tree, and a struct per
user effect is not acceptable); a by-name-only API (the painter's hot path
pays a lookup per member, or callers cache offsets by hand again); an optional
"introspect for me" fallback (behaviour would differ by backend, bringing the
silent drop back); runtime cross-compilation (a compiler toolchain in the
application, and shipped shaders depending on the device's translator). The
two setting styles share one layout computation so they cannot drift and one
validator covers both.

## Effect ordering is segment flushing, not a depth value

The renderer keeps paint order around an effect by splitting the frame's
draws into segments: the content before a used scope's entry is flushed
into draws before the snapshot copy, and the content before an effect is
flushed before its passes, with the emitter's barriers bracketing the copy
and every pass so the draw sort cannot cross them. Z is still assigned over
the whole frame, so the depth test orders opaque content across segments,
and a frame without effects is one segment with no barrier.
`docs/design/backdrop-effects.md` is the full design.

**Why:** the effect's final pass neither tests nor writes depth (it blends
its shape over the target it draws into), so a z value would not order it
against opaque content, and a run boundary costs nothing when no effect is
drawn. Rejected: giving the final pass a depth value and drawing it opaque
through the mesh path (it ties the pass to the mesh pipeline's depth
rules); a CPU wait or GL texture barrier between a pass and its reader (no
pass samples the texture it writes, so the FBO switch is the only
synchronisation needed).

## Stacking is declared by containers; surfaces never open a scope

A `ContainerNode` carries a stacking flag. A flat container (vbox, hbox,
grid) concatenates its children's drawings; a stacked one paints its first
child flat and each later child through `Drawing::over`, which puts the
child's content in a `BackdropScope`. A `SurfaceNode` adds its effect,
fill and child to the drawing and never a scope. In `bqui` every modifier
that paints behind or over its widget builds a stacked container, so the
rule in `conventions.md` is "whoever paints one child over another is a
stack", applied unconditionally.

**Why:** a scope's meaning is "effects in here see what was painted before
the scope", and only the code that places one child over another knows
that relation; a surface placing a scope around itself would give every
card in a vbox a private snapshot and no backdrop. Scopes are free when no
effect is inside, so the rule needs no "only when glass is present"
exception, which a container author could not evaluate anyway. Rejected:
a separate stack node class (the flag is the only difference); inferring
stacking from geometric overlap (see the next entry).

## Backdrop visibility is a scope in a flat drawing, not a z

A `Drawing` stays a flat, ordered list and elements carry no ordering
data. One nesting element, `BackdropScope`, wraps a sub-drawing: an effect
directly inside it samples the frame as it stood when the scope was
entered, the root is an implicit scope, scopes nest, and concatenation
keeps them whole.

**Why:** a glass surface must see what lies below it and never its own
content or its siblings, and a nested stack must not change what the
siblings after it see. A scope states exactly that and composes under
`+=`, clip and transform without bookkeeping. Rejected: an explicit
integer z per element with a stable sort (ordinal, not geometric;
serialises vbox siblings with glass and breaks batches); a geometric
dependency scheduler over bounding boxes with layers, deferral and a soft
padding ring (correct but approximate and unnecessary once containers
declare stacking); elevation levels inside the drawing (duplicates the
render tree's hierarchy and needs level counts in stacks); a flat barrier
element or per-element barrier flag (a nested stack's barrier leaks to the
following siblings, and the flag is lost on concatenation); push/pop
barrier pairs (unbalanced on concatenation); named barriers (id uniqueness
across independently composed drawings); author-declared parallel sibling
branches (authors cannot know pixel overlap).

## Effects are pass graphs over a scope snapshot, with pooled scratch

An `Effect` is a list of passes in execution order - a DAG by
construction - each reading the enclosing scope's snapshot or an earlier
pass's output and writing a scratch texture at an integer divisor of the
screen (1, 2, 4 or 8) in a declared format, until a final pass draws the
effect's shape into the target it is drawn in (the main target or a
sub-drawing's). Regions are derived backwards from
the shape's device bounds through each pass's padding, so each pass writes
exactly what its readers sample and the snapshot copies only the union of
what the scope's effects read. Scratch textures are pooled per window and
allocated by liveness over the frame's pass graph, in which equal passes
with an output reading the same values of one scope are merged into one
(final passes never merge); a pass takes its output before its inputs are
released, so no pass ever reads the texture it writes. The pool releases a
texture no frame has acquired for 120 frames.

**Why:** the cost scales with the effects on screen, not with the elements
under them, and nothing is analysed per item. A chain ping-pongs between
two textures and a snapshot lives only until its last reader, so the pool
is small and reused across frames. Rejected: region passes that re-render
the overlapped items into a per-effect texture (analysis cost proportional
to items times effects, items drawn once per covering effect, text
re-laid-out per pass); a second colour target through MRT (double colour
bandwidth on every draw for a rare feature); window framebuffer read-back
(GL window surfaces are not reliably readable, and it couples effects to
the platform surface); ping-pong full-screen main targets (a full-screen
copy per effect where the graph copies a region); a pool that never
shrinks (a window that stops showing effects would keep the memory).

## Every window frame renders offscreen and is presented with a quad

The painter draws each window frame into one full-screen offscreen target
of the window's pixel size - an sRGB colour texture over a depth-stencil
renderbuffer, remade on resize - and ends the frame with a barrier and one
textured quad into the window's default framebuffer. Every frame takes
this path, with or without effects; the window itself is never cleared.
WGL asks for an sRGB-capable pixel format and a 3.3 context, as GLX
does.

**Why:** a backdrop effect needs the frame as a texture, and a window's
default framebuffer is not one; drawing into a texture always, rather than
only when an effect is present, keeps one set of command shapes to test and
no mode switch when the first glass appears. The target and window being
both sRGB lets content blend in linear light and the present quad decode
and re-encode without shaders handling gamma. The extra cost is one
full-screen draw a frame. Rejected: rendering to the window and switching
to a texture only when an effect appears (two code paths, a mid-animation
mode switch); a blit instead of the quad (the quad reuses the draw path and
needs no new `ase` operation; a copy-image path remains a later option).

## Text is drawn from a glyph atlas, not tessellated every frame

`avg` rasterises each glyph once, at its device pixel size, into a single
coverage texture per `Painter`, which is one per window (`GlyphAtlas` over a
pure `AtlasAllocator`), and draws text as textured quads. The atlas grows on
demand to a fixed maximum and evicts least-recently-used glyphs, never one
drawn in the current frame.

**Why:** tessellating outlines every frame cost a polygon pipeline per glyph
and gave no anti-aliasing. A coverage bitmap is cheap to draw and already
anti-aliased by FreeType. LRU with per-frame pinning keeps a working set of
glyphs resident without a size policy to tune; the allocator is separate from
the GPU so its packing and eviction are unit-testable.

## Glyphs are not hinted; the atlas key is a struct

Metrics, outlines and bitmaps are all loaded with `FT_LOAD_NO_HINTING`, and
layout metrics stay fractional. The atlas is keyed by a `GlyphKey` struct
rather than a packed integer.

**Why:** hinting changes advances, so hinted drawing would need hinted layout
to match, and `bqui` lays out in unhinted fractional units; with no hinting
the atlas path and the outline fallback measure identically. The struct key
leaves room to add a hinting mode as one more field later, without reworking
the allocator or the atlas.

## Four subpixel bins in x, none in y

A glyph is rasterised at one of four fractional x offsets, chosen from the
pen position; the pen's y is rounded to the device pixel.

**Why:** unhinted text has fractional advances, and snapping every glyph to
whole pixels makes spacing visibly uneven; four x bins hide that for a
four-fold atlas cost per glyph. Rows of text share a baseline, so snapping y
costs nothing visible and keeps every glyph on a line crisp.

## Text the atlas does not serve falls back to outlines

Stroked text, text under a rotation (its own or an enclosing transform's),
text whose device pixel size is outside 1..128, and glyphs the atlas cannot
place in the current frame are drawn through the outline path, like a shape.

**Why:** a bitmap rasterised through a rotation or at an arbitrary size would
need its own key space and would blur under resampling; the outline path
already handles every transform exactly, so it is the fallback rather than a
second rasteriser. Keeping the atlas to upright, filled, moderate text keeps
its working set small.

## Glyph uploads ride the draw command buffer

The atlas pushes its sub-image uploads into the same `CommandBuffer` as the
frame's draws, immediately before them, instead of a separate upload pass.

**Why:** several `render()` calls accumulate into one buffer before it is
submitted, and the GL queue leaves non-draw commands in place (sorting only
the draws between them), so an in-line upload is an ordering fence: a later
render cannot overwrite texels an earlier render's draws still sample. A
separate upload buffer would have to reproduce that ordering by hand.

## The text shader applies a gamma term of 1.45

The text pipeline raises sampled coverage to `1 / 1.45` before it scales the
colour.

**Why:** when the framebuffer is sRGB (the usual case), linear coverage
blends in linear light, which makes dark-on-light text look thin and
light-on-dark text look bold. The gamma term thickens all text; the exponent
is tuned by eye, and it is a constant in `painter.cpp`, not a knob.

## Integer vectors are unaligned, so draws stable-sort directly

`ase::Vector2i`, `Vector3i` and `Vector4i` are `Eigen::DontAlign`; the float
vectors keep Eigen's alignment. The GL queue sorts a run of draws with one
`std::stable_sort` over the commands.

**Why:** an Eigen-aligned `int64_t` vector is 16-aligned, which made
`RenderCommand` over-aligned (above MSVC's `alignof(std::max_align_t)` of 8),
and MSVC's `std::stable_sort` does not compile on over-aligned types.

## Opaque draws keep their submission order

The GL queue reorders each run of consecutive draws only as far as it must:
framebuffers grouped in order of first appearance, opaque before blended, and
blended back to front by `z`. Opaque draws keep their submission order rather
than being sorted by pipeline, texture or framebuffer.

**Why:** the earlier sorts compared object addresses, which differ between
runs, so the same frame drew in a different order each run and depth ties
resolved differently: the output was nondeterministic.

## A fence is polled; its futures are fulfilled off the render thread

A GPU fence is an `ase::Fence` object a command buffer makes and carries, not
a bare future. The frame throttle
reads only its atomic `isSignaled()`, so a window counts its unsignaled fences
and the loop, which nothing wakes when a fence signals, polls on a short timer
only while a window is held back. `whenSignaled()` still gives a future, but
its promises are fulfilled in order by at most one btl thread-pool task at a
time per queue, never on the backend thread that saw the fence complete.

**Why:** the fence continuation used to run on the GL render thread under the
dispatcher's mutex, so any user continuation could stall or deadlock rendering,
and the throttle needed a mutex shared with that thread. Polling keeps the
throttle on the loop thread alone; the drain keeps continuations off backend
threads for GL and for a future Vulkan waiter thread alike.

## The compiler floor is GCC 12, Clang 15 and MSVC 2022

The oldest supported compilers are GCC 12, Clang 15, and MSVC 2022 or
clang-cl, and CI builds nothing older. The language stays C++17 for now.

**Why:** GCC 11 and older have bug
[c++/94376](https://gcc.gnu.org/bugzilla/show_bug.cgi?id=94376), fixed in GCC
12 and never backported: a lambda's by-copy capture of a name that is itself a
by-copy capture of an enclosing non-mutable lambda gets a const type, so even a
mutable inner lambda cannot call a non-const member such as
`Collection::write()`. The standard, GCC 12, clang and MSVC keep the original
non-const type. The workarounds, an init-capture `[x = x]` or a mutable outer
lambda, would leak into every user's code. Clang 11 is too old for the planned
move to C++20 (it cannot build libstdc++'s `<ranges>`). CI runs Linux on
ubuntu-24.04 and builds both the floor (GCC 12, Clang 15) and the newest
compilers the image ships. Ubuntu 22.04, which leaves standard support in
April 2027, is not a target.

## `forEach` delegates take the value first; the key is optional

A `forEach` delegate takes the item's value signal first and its key (a
`Collection` item's id, or what a vector `forEach`'s key function returned)
second, and may take only the value.

**Why:** the plain form is then the keyed form minus its trailing argument.
The value is what a delegate works with; the key is a construction-time extra
that most delegates do not need.

## `forEach` builds each item's description once; delegates have no side effects

`forEach` is the public way to turn a list into per-item results; `map`,
`scatter` and `forEach` share one internal build-once-per-key node
(`detail::ArrayOnce`). A delegate runs once per item identity per signal
context and returns a live description, such as a widget, whose later changes
arrive only through the signals it captured: the item's value signal, never a
re-run. The item passed at build time is only a construction argument.
Delegates must be free of side effects.

**Why:** widgets, builders and elements are descriptions over signals, built
once and then kept live, so the Widget -> Element chain for an item must be
evaluated exactly once. "Once" is per context, because each context keeps its
own table, so a delegate runs again in another window or in a second
evaluation of the same signal; a side effect there would repeat, or be missed,
depending on how the signal is evaluated. A `Collection` item signal keeps its
last value when its item is already gone, where the vector `forEach` throws,
because a description built from a collection may be instantiated after the
item was erased.

## `Collection` is iterated only through `items()` and `values()`

A `Collection` snapshot, view or transaction is not a range and has no
`operator[]`; iterating or indexing goes explicitly through `items()` or
`values()`.

**Why:** an item is both an id-carrying `CollectionItem` and a value, and
neither is the obvious element. Making the caller name the one it wants keeps a
loop or an index from silently picking the other.

## Mutating standard algorithms do not work on a `Collection`

Items and values are immutable, so `std::sort`, `std::reverse` and the like do
not compile on a transaction's ranges; the transaction's own mutations, such as
`sort` and `swap`, are the way to reorder.

**Why:** routing an algorithm's writes through the transaction would need a
proxy reference type, which a random access iterator may not have before C++20.

## `Collection` publishes generational snapshots and mints its own item ids

`Collection<T>` lives in `bq` and is a sequence of immutable snapshots: a write
transaction publishes one snapshot with one new generation when it ends (or
nothing, if it made no change or an exception left its scope), and readers load
the latest snapshot without the write lock. Item ids are minted by the
collection.

**Why:** a snapshot is a complete state that existed, so every consumer sees a
coherent list, and sharing one snapshot per frame keeps two views of one
collection in one context in agreement. The previous `bqui` `Collection` used
heap addresses as ids, which a reused allocation could hand to a new item.
Container-minted ids are kept, against the `SharedVector` position that identity
should come from content (`docs/design/arraysignal.md`, *No container-assigned
item identity*), because a list whose items the user edits in place otherwise
needs an application-minted id in every element to keep its widgets. An update
is always a change, never compared with the old value, so values need not be
comparable; signals detect changes by item generation.

## Pixel readback is a render command, not a window feature

`CommandBuffer::pushReadback` reads a framebuffer's whole colour in queue order,
like a fence, at the size the framebuffer has on the render thread. A window's
frame is read by pushing it against the window's framebuffer on its main queue:
queue order is the synchronisation, and it reads the last frame submitted.
Whether a framebuffer can be read is the backend's call, reported per readback:
GL reads the offscreen window's target and context framebuffers, but fails an
on-screen window's back buffer as unsupported, since it is undefined after the
swap. There is no window-level query; a caller needs only
`RenderContext::canReadback` and the future's failure. GL reads with a
synchronous `glReadPixels` on the render thread. The push returns a future that
fails with `ReadbackFailure` (unsupported or failed), or with `BrokenPromise`
when the command is dropped unrun.

**Why:** a render command is backend-neutral, where a "run this on the render
thread" hook is not (see *Frame cadence is per-window*): a command-buffer
backend implements it as a copy into a buffer. Synchronous `glReadPixels` stalls
only the render thread, never the loop; a PBO with a fence would un-stall it at
the cost of a two-phase state machine, which a few captures a second does not
justify. Fixing the pixel layout at the ase boundary means no consumer guesses
row order or colour space. An earlier version armed one-shot captures on the
window that its next `present()` served; it needed a callback list, a mutex, a
present count and a cancel path in every window, for a guarantee queue order
already gives. Resolving the size on the render thread matters because a
default framebuffer's pixel size lives there. An on-screen back buffer is
undefined after the swap, so on-screen windows report unsupported rather than
grow a present hook. A future rather than a callback, like the fence, because
a broken promise turns "the context dropped the command" into an answer, where
a callback that never ran left the consumer to time out.

## Per-window backpressure is a non-blocking readiness gate, not a blocking wait

`acquire()` blocked the run-loop thread on a condition variable until a window
had a free in-flight slot, stalling the whole loop — input draining, inspector
RPC, every other window — through one window's GPU wait. It is now
`canAcquire()`, a non-blocking check: the loop renders a window only when it has
a free slot, skips it otherwise, and retries it once its fences signal (see
the fence entry above).

**Why:** the loop is a reactor; blocking it defeats that. A headful window still
paces to vsync, but as readiness-plus-wake rather than a blocking wait, so the
loop stays live for other windows and I/O. It matches the design's own "a tick
never blocks" intent, and is the shape a future readback/double-buffer path wants
(`acquire` waiting on the consumer's fence).

## Frame cadence is per-window, not a platform property

The frame *rate* is a property of each window. A window's frame callback returns
when it next wants to render (an `optional<microseconds>` delay, or nullopt to
quiesce); `GenericWindow` turns that into a `nextFrameTime`, and the loop
schedules its next tick to the earliest `nextFrameTime` across the windows that
can render. There is no platform-wide `maxFps`; the platform *derives* its cadence
from the windows.

**Why:** different windows want different rates (30 vs 60), and an adaptive window
varies its own by content — both fall out of a per-window next-frame request, and
a single platform cap cannot express them. The mechanism was already half-built:
`frame()` returned that delay end-to-end and the loop discarded it, collapsing it
to a bool. Headless has no vsync, so a headless window paces itself the same way;
the dummy render queue signals fences on submit, with their futures fulfilled
on the thread pool, and adds no pacing of its own (an
earlier background fence-completer that faked vsync was removed, taking its
`wait_until` hazard with it). Fences are left to signal only *real* completion —
headful vsync today, a pixel-readback / double-buffer swap later. A
`dispatch()`-a-task-to-the-render-thread method on the render queue was considered
for an offscreen pacer and rejected as GL-specific — it assumes a thread a
command-buffer backend need not have. (bqui returns a real interval for a
scheduled render-tree update, the delay to the end of a transition; while a
render tree animates it still returns 0, and a real interval there is a
follow-up.)

## The platform owns a context-free frame loop; `App` picks the driver

`Platform::run(frameCallback)` drives frames on the injected loop, and `App`
delegates to it. The loop is **context-free**: per dirty window it renders and
presents through the context the window carries (`acquire` backpressure + fence
on the window's own queue), so `run` names no `RenderContext`. A backend supplies
only what differs — render list, wake source, and cadence — through a protected
`runConfig()` override; the shared loop body is one
`PlatformImpl::run`. There is no `Session` (it was dropped: with the context on
the window, the loop, and the windows all unbound from it, nothing was left to
bind). Manual driving is a `Platform::pause()` RAII token whose `step(dt)`
produces one frame off the same callback path.

`App` attaches the driver. Locally it just calls `platform.run(frameCallback)`.
With a remote endpoint configured it also attaches a bqui `remote::RemoteDriver`
over the platform's `pause()`/`step()` *before* `run()`: the driver connects the
client socket, registers it on the platform's run loop, and — in client-driven
mode — holds a `pause()` token so the client owns the clock. Either way the same
per-frame callback drives every frame; the only branch is whether the driver is
attached.

Remote adds no ase platform decorator. Introspection, snapshot and event
injection are plain capabilities of the bqui window glue (`WindowBridge`),
available for any window; the glue knows nothing of remote. A thin
`remote::WindowAdapter` in `bqui/src/remote/` implements `remote::RemoteWindow`
over a glue, and `App`, the one composition point, builds an adapter per window
when the driver asks for the live set. The driver addresses each window by its
`UniqueId`. `RemoteDriver` maps each protocol message to a universal primitive
(`advance(dt)` -> `token.step(dt)`, `inject` -> the window's inject,
`introspect` -> the glue's resolved tree), reusing the transport and JSON-RPC
protocol unchanged.

**Why:** once the frame loop is context-free and driven by one `frameCallback`,
nothing context-specific is left for a `Session` to bind, and nothing
remote-specific is left for a platform decorator to do. Remote becomes a thin
driver that pauses the *one* loop and steps it from a socket source, instead of a
parallel `runSession` loop over a wrapped platform. Folding remote onto the same
`pause`/`step` primitive that every test and the dummy backend already use is what
keeps the frame path identical local and remote — no `RemoteWindowImpl`, no
decorator, no second driving path. The glue does not implement
`remote::RemoteWindow` itself so that the dependency points one way: remote is a
feature built on the window core, and the core compiles and changes without it.
The adapter is a forwarding shell, so it costs nothing in behaviour.

## `present` returns `PresentStatus`, not `void`

Present is modelled as a surface operation on the render queue, sequenced behind
the frame's draws, and it returns a `PresentStatus` rather than `void`.

**Why:** a backend whose present can fail (a lost swapchain that must be
recreated) needs a channel to report it. Giving present a status from the start
avoids retrofitting one at every call site later. GL cannot fail this way, so it
always reports `Ok`.

## `getImpl<T>` is a checked accessor over a `getImplOfType` primitive

`Window::getImpl<T>` and `Platform::getImpl<T>` are the single typed accessors
for reaching a concrete impl. Each calls a virtual `getImplOfType(type_index)` on
`WindowImpl` / `PlatformImpl` and **throws `std::bad_cast`** when no impl of that
type is found, replacing the old unchecked `reinterpret_cast`: a loud failure in
every build, not just Debug, and never a wrong cast. A caller that must tolerate a
miss calls `getImplOfType` directly and null-checks.

**Why:** this is foundational plumbing for decorators. The default self-match
body handles a plain backend impl, and a wrapping decorator overrides
`getImplOfType` to self-match or forward to its inner impl, so `getImpl` reaches
the real backend through any decorators rather than blindly casting the outermost
handle. The unchecked cast worked only because every handle was the concrete impl
it named; the checked accessor removes that latent assumption.

**Why `type_index`, not a name/hash key.** The concrete impl types (`GlxWindow`,
`WglWindow`) are ase-internal — only ase both requests and defines them, so a
match always resolves within one binary. `type_index` fails safe across a binary
boundary: a cross-binary lookup misses, returns null, and surfaces as a thrown
`std::bad_cast` from `getImpl`, whereas a name-hash key could false-positive and
cast to the wrong type. The lookup is same-binary by construction; see
`reviewing.md` ("Cross-binary type-identity hazard") for why this is a scoped,
intentional exception.

## A `Window` is a handle; its widget is supplied at `addWindow`

A `Window` is a small value handle over shared, persistent data (identity,
title, close callbacks) — `std::shared_ptr<WindowData>`. It holds none of the
window's contents. The widget is supplied to `App::addWindow(window, widget)` at
mount time and lives in the app-owned `WindowImpl` (which absorbed the old
`WindowGlue`), not on the window. `removeWindow`/`Window::close` unmount and
destroy the impl and its widget; the window's data persists as long as a
`Window` naming it is held, so a re-add is a clean remount that re-supplies a
fresh widget. `WindowData` links back to the app only weakly, so it is a
strong-leaf.

**Why:** it decouples the widget from the window so a widget can capture the
very `Window` that owns it — a close button is `[w]{ w.close(); }` — with no
retain cycle. The strong chain is `App → WindowImpl → widget → closure → Window
→ WindowData`, and `WindowData`'s only link back (to the app) is weak, so
closing the window tears the impl down and the captured handle with it. Before
this, the widget lived on the `Window`, so a window captured in its own widget
owned the widget that owned it; the workaround was a separate `WindowHandle`
minted ahead of the window and captured in its place. Folding that weak
back-reference into `WindowData` and moving the widget to the impl deletes
`WindowHandle` outright — the `Window` is the handle now — and makes
remove/re-add an ordinary unmount/remount rather than a special case.

The cost is that the widget is no longer part of a window's identity: a re-add
must re-supply one, and there is no way to persist a widget across a remove. That
is the intended model — the widget is mount-time content — not a limitation to
route around.

## `App`'s window collection is imperative, not an `ArraySignal`

`App` holds its windows in a plain, thread-safe collection
(`bq::signal::SharedVector<Window>` behind `WindowList`) reached with
`addWindow`/`addWindows`, `removeWindow` and `Window::close`. `getWindows`
snapshots it and `getWindowsSignal` observes it, but that signal is a *report*,
not the source: nothing derives the windows from a signal. The run loop reads
the collection each frame and syncs one `WindowGlue` per window to it with a
plain O(n) set-diff — build a glue for a window that has none, tear down a glue
whose window has left.

An earlier design (PR #121's first form) made the window set an
`ArraySignal<Window>`: the loop mapped the array to one glue per identity, joined
the glues, and reconciled a cached glue vector from that signal each frame, with
a second caller-driven `addWindowArray` path for windows a caller's own model
owned.

**Why the change:** a window is an imperative OS resource — an `ase::Window`, a
framebuffer, input state — created and destroyed by the app, not a value derived
from data. Modelling the *set* of them as a signal solved a matching problem the
signal itself created: `forEach` earns its keep when a delegate must not rebuild
a surviving item as its neighbours change, but `App` never had that problem —
the window *is* the stable identity, held by value, and a set-diff over ids is
all "keep the survivor, drop the departed" needs. Removing the signal layer
deleted `addWindowArray`, `takeAllWindows`, the `join`-of-glues, the fused
two-signal loop context, and the signal-driven `collect()` reconcile, and left a
shorter run loop whose glue lifecycle reads straight down the page. `ArraySignal`
and `forEach` stay in `bq` — the layout engine is their real consumer; `App`
simply was not one.

## A render tree snapshot is pure data in avg; JSON lives in bqui

`avg::RenderTree::snapshot` builds a plain struct tree (`avg::Snapshot`), and
that is all `avg` does with it — it carries no serialisation. Turning a snapshot
into a JSON document is `bqui`'s job: its remote layer already owns the
`nlohmann_json` dependency and encodes the snapshot there
(`bqui/src/remote/introspectionjson.cpp`), beside the introspection it serves
over the same protocol.

**Why:** `avg` is beneath `bqui` in the dependency order, and a JSON encoding is
a wire concern of the remote protocol, not of the graphics core. Keeping the
struct tree free of any encoding lets the serialisation — and its schema
version — sit with the protocol that defines it, and spares `avg` a JSON
dependency entirely. The alternative considered was a small hand-written writer
in `avg` itself, so no library need be vendored; it was rejected because it
duplicated the escaping and number rules `bqui` already gets right through
`nlohmann`, and split snapshot serialisation across two libraries.

## `App::run()` with no arguments stops at zero windows, not at the first close

`run()` used to stop when *any* window closed; it now runs while a window
remains in the collection. It is not a rule of the loop: `run()` with no
argument builds a default `running` signal from that collection — true while it
holds a window, false when the last one leaves — and passes it to the same loop
`run(running)` drives, which is unchanged and stops when its signal says so. A
caller who wants another policy, such as outliving an empty collection, passes a
`running` signal of its own.

**Why:** the app owns its windows now, so closing one is a removal and not an
exit — that is what makes a close button, a title bar, and `removeWindow` one
thing. "Stop at the first close" only ever described a single-window app, and it
described it by accident: with one window the two rules agree. Making the default
an ordinary signal rather than a special case in the loop is what lets a caller
replace it: an app that wants the old behaviour passes `run(running)` an
`onClose` that sets the signal false.

**The cost is real and accepted.** A multi-window app that relied on the main
window closing the whole app now has to say so. There is no deprecation path
worth building for it: the call is the same and only the meaning changed, so a
compiler cannot help, and the behaviour it changes to is the one a reader
expects from the name.

## A draw context is memory, nothing more

`avg::DrawContext` can be constructed from a `pmr::memory_resource*` as well as
from an `avg::Painter*`, and holds only the resource.

**Why:** drawing a render tree produces `avg::Drawing`s, `Shape`s and `Path`s,
all of which allocate out of the context and none of which touch a graphics
back end — the painter was only ever asked for its memory. Splitting the
constructor out makes the whole render tree drawable, and its output
assertable, with no `ase::RenderContext` and therefore no window, which is what
lets the unit tests cover drawing at all. The alternative — compiling ase's
`dummy` back end alongside the real one to get a headless `Painter` — buys a
whole headless *platform*, which is worth having on its own terms and is a
separate concern; drawing does not need it.

## Signals are copyable, not move-only

`bq::signal` is freely copyable. It was once **move-only**, with an explicit
`.clone()` to opt into copying, so a second consumer of a signal could not
appear by accident.

**Why the change:** move-only was too painful to write against. The cost is that
accidental duplication of a signal chain (see `docs/conventions.md`) no longer
fails to compile — only review catches it. The surviving `.clone()` methods and
the parameter-passing habit are residue of the move-only era.

## bqui's type-erased classes use no `extern template`

`Widget`, `Element`, `WidgetModifier`, `ElementModifier` and `BuilderModifier`
have no `extern template` declaration and no explicit instantiation on any
toolchain. Every translation unit instantiates them implicitly.

**Why:** GCC cannot export them at all (see `docs/conventions.md`), which is why
Linux `Debug` had never linked. Guarding the declarations under GCC only was
tried first, but it leaves a GCC-built library unusable from a clang-compiled
consumer: the consumer honours the declaration and references a symbol the
library cannot emit.

**Why the cost is acceptable — measured, not assumed.** Baseline versus dropped,
alternating on the same runner, two repetitions each: full-rebuild wall clock
moved by −0.5 s (linux gcc-12 Debug and Release, ~249 s), +1.5 s (windows
msvc-17 Debug, ~225 s) and −5 s (windows msvc-17 Release, ~468 s) — every delta
smaller than the spread between repetitions of the *same* variant. Binary size
is flat: Linux Release `libbqui.so` and `bquitest` byte-identical; Windows
`bqui.dll` 4–20 KB *smaller* and `bquitest.exe` 2–7 KB larger, the copy having
moved from the DLL into the consumer. Cross-compiler linking works in both
directions afterwards, which it did not before. Only 26 translation units name
these types at all.

**Not a general rule.** `avg::Animated<T>` still uses `extern template` and
exports correctly, because it never names its own erased specialization.

## Sanitizers run on one dedicated leg, not on every leg

CI has a single `Sanitize` configuration set (`-Db_sanitize=address,undefined`
over `RelWithDebInfo`) built by one Linux leg with clang. The other legs build
unsanitized, exactly as they did before.

**Why not everywhere:** ASan is *not* a superset of the existing coverage. The
`merge` re-entrancy bug fixed in #104 was clean under ASan — nothing was read
after the invalidation and the buffer stayed live — and was caught by clang-cl's
debug iterators instead. Sanitizers and debug-STL checks find different classes
of bug, so turning ASan on everywhere would trade coverage away rather than add
it. Always-on also costs roughly 2x runtime and 2–3x memory per leg, makes every
failure ambiguous between a real regression and a sanitizer interaction, and —
because ASan changes allocation and layout — would leave the shipped
configuration untested.

`RelWithDebInfo` rather than `Debug`: ASan wants optimized code for tolerable
wall-clock while still keeping frame pointers and symbols for a usable stack.
`ASAN_OPTIONS`/`UBSAN_OPTIONS` set `halt_on_error`/`abort_on_error`, because
UBSan's default is to diagnose and *continue*, which would let the leg report
findings and still exit 0.

**It earned its place immediately:** on its first run the leg surfaced a latent
null-pointer dereference in `pmr::monotonic_buffer_resource` — allocating after
an explicit `release()` walks off a null `current_`. UBSan flagged the pointer
arithmetic leading into it; the defect itself is a hard access violation, not a
paper-only diagnosis.

**Why the configurations repeat themselves:** `Debug`, `Release`, `Tracy` and
`Sanitize` each spell out `wrap_mode` rather than inheriting it from a shared
mixin. `lw` configurations do have an `inherits` chain, and the obvious
refactor is a `Common` mixin plus an `AddressUndefined` one that a TSan or
Debug+ASan set could compose with. It does not work as of lw v0.1.2: a
configuration that inherits a mixin does *not* pick up the mixin's `options`.
Restructuring that way configures with `wrap_mode = default` and an empty
`b_sanitize`, i.e. a sanitizer leg that builds uninstrumented and passes. Revisit
when `inherits` merges options.

## Azure Pipelines is retired

`azure-pipelines.yml` is deleted. It was superseded by the GitHub Actions
workflow years ago — `ci-success` is the only required check — and it invoked
`build/meson/meson.py`, so removing the vendored submodule left it referencing a
path that no longer exists. Nothing else in the tree pointed at Azure DevOps.

## meson comes from pip, and the vendored copy is gone

CI runs `lw` through the committed launcher (`./lw.sh`), which fetches the
loomworks release pinned in `lw.pin` and checks it against the SHA-256 recorded
there, and gets meson and ninja from pip with no version pin. The vendored
`build/meson` submodule and the `build/*.sh` wrappers around it are deleted.

**Why lw is pinned in the repo:** CI used to install a pinned lw and then run
`lw self-update`, which floated to the latest release, so a loomworks release
could change CI without a commit here. The pin now moves only when `lw bootstrap install`
rewrites `lw.pin` in a PR.

**Why:** meson installs trivially from pip and its language is stable enough
that floating costs less than maintaining a pin, so a submodule pinning a whole
meson checkout bought nothing. The scripts it existed for had rotted anyway —
they hardcoded `g++-6` and called `mesonconf.py`, removed from meson years ago —
and `lw` plus the plain `meson setup`/`compile`/`test` sequence covers what they
did. The sanitizer variants they configured (`-Db_sanitize=thread`,
`-Db_sanitize=undefined`) are a `meson setup` flag away, or an `lw`
configuration if they earn a permanent home.

**Not done:** a Linux `Debug` leg. It does not link — the member-template
constructor of `Widget<std::function<AnyBuilder(BuildParams)>>` is left
undefined once the class is declared `extern template`, which only stays hidden
while Release inlines it. Debug coverage runs on macOS until that is fixed.

## Introspection rides the `Instance`; obbs are realised geometry

A widget's `Introspection` (name, role, capabilities, obb, data, children) is a
field on the realised `Instance`, alongside its render tree, input areas, and
keyboard inputs. Its `obb` is the widget's actual resolved on-screen geometry:
`makeInstance` seeds it from the realised size, and `addWidgets` folds each
child instance's introspection into its parent's `children`.

**Why:** introspection geometry must reflect what is actually drawn, and the
realised size only exists once a `Builder` is invoked with a size to produce an
`Instance`. Carrying introspection on the `Instance` (rather than as a `Builder`
signal resolved from size *hints*) makes the obb exact, makes composition reuse
the same transform chain as rendering, and makes the metadata modifiers plain
`InstanceModifier`s that read/adjust the realised node.

A node whose widget never contributes a role/name/data keeps the default
`Introspection` (role `"Widget"`, obb from its realised size). Because
introspection lives on the `Instance`, modifiers that round-trip through
`Element` (`margin`/`frame`/`clip`) preserve it.

## Introspection nodes are shared-immutable with local obbs (like the render tree)

An `Introspection` node stores its `obb` in its **own local space** and holds
its children as `std::shared_ptr<Introspection const>` — structurally shared,
immutable subtrees. `Instance::transform(t)` composes `t` onto only the node's
own obb (**O(1) per level**), leaving the shared child subtree untouched; the
absolute window-space obbs are produced by a single top-down pass,
`resolveIntrospection`, run once at the consumer boundary
(`Element::getIntrospection`). This mirrors avg's render tree, where each node
stores a local transform and `ContainerNode::draw` composes
`parentObb.getTransform() * localObb` as it descends.

**Why:** the earlier version stored absolute obbs and had `Instance::transform`
rewrite every node in the subtree, so cost multiplied with depth
(`O(depth × subtree)`) and every level deep-copied the tree. Local obbs +
shared children make a transform `O(1)` and let a signal that changes one node
rebuild only that node and its ancestors' references, keeping untouched sibling
subtrees shared. The public contract is unchanged: the consumer still receives
absolute window-space obbs — the flatten just happens once, lazily, at the
boundary instead of eagerly at every level.

## Async tests drive completion manually, not with sleeps

Tests in `src/btl/test/asynctest.cpp` whose correctness depends on *ordering*
(a task hasn't finished yet, a cancelled continuation must not run) create their
own promise/future pair with the test-only `makeManualFuture<Ts...>()` helper
(`src/btl/test/manualfuture.h`) and complete it explicitly, instead of running
a real `async()` job and racing a `sleep_for` against the outcome.

**Why:** the sleeps were an ordering *proxy* — "sleep 100 ms so the other thing
finishes first" — which loses the race under CI load. `whenAllCancelOnFail` was
the worst case and the source of the macOS flake. Manual promises make the
ordering explicit and remove the wall-clock waits, so those tests are
deterministic and the btl suite dropped from ~17 s to ~3 s. This needs **no
change to `async()`/`then()`** — the helper mirrors what `async.h` does
internally (control + weak `Promise` + owning `Future`) without the threadpool.

**Follow-up (deferred):** `async.delayed` genuinely tests the `TimedQueue`
timer and must measure elapsed time; `async.perf`, `whenAllFail`, and
`mergeFail` are throughput/concurrency stress tests. Making *those* fast and
deterministic needs `async()`/`then()` to accept an injectable executor with a
controllable virtual clock plus a pump (`handleTimers`/`drain`) — a production
change we chose not to build here.

## `SignalContext` holds N signals over one shared `DataContext`

`SignalContext` is parameterized over signal *types* (`SignalContext<TSignals...>`,
each a `Signal<...>`/`AnySignal<...>`), not value packs, and drives all of them
over a single shared `DataContext`. Every entry is addressed by index —
`evaluate<I>()`, `didChange<I>()`, plus `didAnyChange()` — even with a single
signal; there is no non-indexed convenience accessor.

**Why:** several top-level signals (widget instance, introspection, window
title) must advance in lockstep and dedup their shared sub-graphs. One shared
`DataContext` makes `.share()` the cross-signal dedup lever — a shared node
reachable from two entries is evaluated once per pass, not once per entry —
while `.cache()` remains the temporal/sub-expression memoization lever.

Parameterizing over signal *types* (rather than value packs) lets typed and
type-erased signals coexist in one context and keeps `SignalContext` distinct
from `merge`/`combine`, which fuse signals into one value pack. Per-signal
**cadence was deliberately dropped**: every entry updates every frame, and
per-signal evaluation memoization is the user's explicit choice via `.cache()`.

Each entry's result is **cached by owned value**, uniformly regardless of
arity — evaluated on construction and refreshed after any update in which that
entry changed. `evaluate<I>()` returns a reference into that cached
`SignalResult`; the caller extracts a value with `.get<N>()`. Caching by owned
value (never by the reference-holding result the signal evaluates to) is the
deliberate choice: an evaluated result can hold element references into signal
data that go stale after `swapFrameData()` or a move, so the context copies the
result into owned values on the way in and never aliases signal data.

The one hard correctness constraint: `dataContext_.swapFrameData()` runs
**exactly once per update pass, after every entry has updated** — never per
entry, or one entry would rotate away frame data another still needs.

## Shape transforms are paint-time; layout size is separate

Transforms on a shape (`translate`/`rotate`/`scale`/`transform`) and the
paint-time `.size(size, gravity)` change *what is drawn* and never affect the
widget's layout size — translating a shape 50px does not move its neighbours.
Layout size is a distinct axis, set at the widget level (size-hint modifiers)
or, in future, a dedicated shape-level `.frame()`.

**Why:** the two axes are genuinely independent (how big the widget is vs. how
the shape paints within it), and keeping transforms paint-only makes them
compose freely and lets a shape overflow its bounds (needed for composition).
When `.frame()` lands, composing two shapes will take the **receiver's** frame,
not the operand's — the operand contributes only geometry.

*Status:* `.size()` (paint) exists; `.frame()` (layout) is not yet implemented.

## No non-uniform scale on shapes

`Shape::scale` takes a single uniform factor. Non-uniform (per-axis) scale is
intentionally omitted.

**Why:** the transform chain is meant to stay a clean translate/rotate/scale
(similarity) group that composes and interpolates cleanly; non-uniform scale
forces full affine handling and breaks that. Arbitrary affine — including
non-uniform scaling — is already available via `Shape::transform(Animated<Transform>)`
for the rare case that needs it.

## `rectangle` covers rounded and square; no separate `roundedRectangle`

There is one `rectangle` with a corner-radius parameter (radius 0 = square);
no distinct non-rounded rectangle factory.

**Why:** a single animatable radius means you can animate between square and
rounded. `roundedRectangle`/`capsule` would just be `rectangle` with a radius,
so they are not worth separate factories. SwiftUI-style names were explicitly
not adopted.

## Path/shape clipping is deferred

`modifier::clip` and `avg::ClipNode` clip to a rectangular OBB only. Clipping a
widget to an arbitrary shape (e.g. a rounded rect) is **not** implemented.

**Why:** it needs the polygon engine wired into the render pipeline
(region-based masking in `avg::Drawing`, a shape-aware clip node, and backend
support) — a real feature, not a modifier tweak. Deferred until the easy wins
are done. Note: the *builder-level* `Shape::clip` (geometry intersection of two
shapes) is unrelated and does work.

## clang-cl is a first-class Windows toolchain

Windows CI builds with both MSVC and clang-cl, and the visibility macros export
template instantiations correctly for clang-cl (see `docs/conventions.md`).

**Why:** clang-cl caught real portability issues MSVC silently tolerated
(unexported template symbols), and broadening compiler coverage is cheap on
hosted runners.

## Merge policy: merge commits, no rebase

PRs merge as **merge commits** by default; **squash** only when explicitly
requested; **rebase-merge is disabled** repo-wide.

**Why:** `master`'s first-parent chain should read as meaningful units of work —
one merge commit (or one squash commit) per PR — rather than a linear spread of
a branch's individual commits.

## Documentation lives in three homes

User narrative → `readme.md`. API reference → **Doxygen in the headers**.
Cross-cutting model, conventions, style, and decisions → `docs/`, with a thin
hub in `AGENTS.md` (imported by `CLAUDE.md` so Claude Code auto-loads it).
`AGENTS.md` is the canonical, tool-neutral name; `CLAUDE.md` is a one-line
pointer for Claude Code specifically.

**Why:** one home per fact minimises drift. Reference docs co-located with
declarations are updated in the same diff; narrative and model docs never
transcribe signatures (the thing that rotted the previous docs). Docs may point
at code; code never points at docs.
