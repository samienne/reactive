# Exploration: 3D in the reactive model

> **Status: exploration.** Notes from a design discussion (2026-12-04). Only
> the animation visualiser at the end is built, as the `r3` and `r3ui`
> libraries (see their readmes); the rest is undecided, the API names in its
> examples are invented, and several claims about `bq` are unchecked (listed
> under "Not verified"). It may fail as a whole; the purpose is to find out
> whether something less conventional than a scene graph with an ECS
> underneath is workable.

## Goal

Bring 3D to Reactive, described with something resembling today's widgets and
built on signals.

Constraints from the discussion:

- Game-like content: a moving camera, static backgrounds, many dynamic things.
- Large scenes, and a result that is fairly optimal.
- A renderer owned by the toolkit, not a front end to another engine.
- 2D inside 3D and 3D inside 2D, nested as deep as the developer wants.
- PBR materials and user-defined materials.

## The problem with the obvious design

The UI render tree is a value that widgets rebuild and the runtime diffs. Its
cost follows the size of the part that changed shape. A game frame is the
opposite case: the structure is stable and thousands of values move.

Per-entity signals do not scale either. `forEach(bullets)` cannot spawn
thousands of bullets, and a forest should not be one widget per tree.

The rule that came out of this: **a signal node corresponds to something that
is named, not something that is counted.** "The forest in cell (3,4)" is named.
Its trees are counted.

## The idea

The signal graph is reserved for low-frequency events. It does not describe a
scene. It describes two retained programs, and it rebuilds them only when
something structural changes:

- the **render pipeline**: passes, targets and renderers, evaluated every frame
  as a function of time;
- the **update schedule**: nodes that own state and step it at a fixed rate.

The data itself (levels, bullets, bodies, lights) lives in **sources** that
those programs read. The toolkit does not dictate how scene data is stored.

| Layer | Runs | Size | Holds |
|---|---|---|---|
| Signal graph | On events | Tens to hundreds of nodes | Structure, parameters, game state |
| Update schedule | Per tick, fixed step | Dozens of nodes | Simulation state, one owner each |
| Pipeline IR | Per frame, per view | Dozens of nodes | Passes, providers, queries |
| Shaders | Per vertex and pixel | - | Rules and materials |

Each layer builds the program for the next. The UI already has this shape:
widgets, render tree, drawing, GPU commands.

## Sources

A source is data written outside the pipeline and read by it. It offers:

- **A read at a time.** The pipeline asks for the value at the time the frame
  will be shown. With a fixed-step writer that is an interpolation between two
  snapshots.
- **A version**, so consumers can tell whether it changed.
- **Sensors**: callbacks the writer runs after each write, which turn a fast
  quantity into a slow event (see below).

The UI precedent is a render tree node that shows a video or a render view:
the tree says "draw this source here" and the content changes without the tree
changing.

### Evaluation at a time point, with a horizon

The render tree can be evaluated at any time because its nodes are functions
of time. Sources keep a weaker form of that property. Each published value is
valid for some window:

| Thing | Valid until |
|---|---|
| Transition, clip playback | Forever, or the next event |
| Ballistic bullet | Impact |
| Body at rest | Something touches it |
| Ragdoll | The next tick |

The scene at `t` is a pure function of the pipeline IR, the source versions
and `t`, for any `t` inside the published window. Consequences:

- A simulation that publishes position and velocity can tick slower than the
  display; the pipeline extrapolates.
- A sleeping body costs nothing.
- Seeking backwards needs kept snapshots, or a checkpoint plus a replay of the
  event log, and the latter needs a deterministic simulation.

### Sensors

A sensor is how per-frame data becomes an event. `visibleCells(level, camera)`
is a plain input signal; the sensor runs where the camera is written and calls
`set` on the input when the set of cells changes. The signal graph is never
polled. The value arrives one frame after the crossing.

LOD band crossings, proximity triggers and "became visible" are the same
mechanism.

## The pipeline

There are two kinds of node.

- **Passes**: a view, targets and a variant kind (depth only, lit, ...).
- **Providers**: given a view and a variant, emit draw items.

The graph wires a list of providers into each pass. That list is what "the
scene" becomes: a set of renderers, not a set of entities. The split exists
because foliage has to draw into the shadow pass, the depth prepass and the
main pass, each with another view and shader variant.

Rules that follow:

- **Providers emit items, not commands.** Transparent draws need one sort
  across all providers, so the pass collects keyed items, sorts and executes.
  This is the 3D counterpart of `Drawing`.
- **Edges carry GPU resources.** A shadow map or a light list is produced by
  one node and consumed by materials in another, so edges are typed.
- **Per-view work is shared.** Culling for the main view serves the prepass
  and the lit pass; evaluation memoises per provider and view.
- **Structural and parameter changes are separate.** Adding a pass or resizing
  a target recompiles the pipeline. A matrix or a colour writes a slot. Without
  this split a day cycle would recompile every frame.

Because the pipeline is retained, the compile step on a structural change can
be expensive (target aliasing, pass merging, prebuilt pipeline states), which
per-frame frame graphs cannot afford. A structural change can also be a
transition, so a quality switch or a debug view can cross-fade.

### Example

```cpp
// Sources: written by the game, read by the pipeline at evaluation time.
auto world   = game.world();      // Source<World>: characters, props
auto bullets = game.bullets();    // Source<Table<Bullet>>
auto camera  = game.camera();     // Source<Camera>

// Low-frequency state: ordinary signals.
AnySignal<Settings> settings = game.settings();
auto cells = r3::visibleCells(level, camera);   // ArraySignal<CellId>

// Providers: things that can draw themselves into any pass.
auto geometry = r3::group({
    r3::staticMesh(level.terrain()),

    r3::forEach(cells, [&](CellId id)
    {
        return r3::group({
            r3::staticMesh(level.cell(id)),
            r3::foliage(level.forest(id))
                | r3::lod(settings.map(&Settings::foliageLod)),
        });
    }),

    r3::skinnedMeshes(world),

    r3::batch(bullets, bulletMesh, bulletMaterial)
        | r3::rule([](auto row, auto t)
        {
            return translate(row.origin + row.velocity * (t - row.spawn));
        }),

    r3::worldPanel(terminalWidget(), panelPlacement),   // 2D in 3D
});

// Passes: a view, targets, and the providers drawn into them.
auto sun = r3::directionalLight(sunDirection, sunColor);

auto shadow = r3::shadowMap(sun, camera, geometry)
    | r3::resolution(settings.map(&Settings::shadowSize));

auto scene = r3::sequence({
        r3::depthPrepass(camera, geometry),
        r3::forward(camera, geometry)
            | r3::lights({ sun | r3::shadowedBy(shadow) }),
        r3::sky(skyTexture, camera),
    })
    | r3::tonemap();

// 3D in 2D: the pipeline is the content of a widget.
auto ui = bqui::widget::overlay({
    bqui::widget::renderView(scene),
    hud(game.playerHealth()),
    minimap(r3::forward(topDownCamera, geometry)),
});
```

| Event | What reacts |
|---|---|
| Every frame | Nothing in the signal graph; the IR is evaluated at `t` |
| Camera crosses a cell border | `visibleCells` changes; `forEach` adds and removes cell groups |
| Shadow size setting changes | One target is reallocated; the pipeline recompiles |
| Bullet spawned | A row is written to the table; the graph does not see it |
| Player health changes | Only the HUD |

A game developer would want a packaged `standardPipeline(camera, geometry,
lights)` built from the same pieces, as widgets are built from modifiers.

### The camera

The camera position is a source, not a signal, for timing reasons: it should
be read at the present time of the frame and sampled as late as possible. The
signal holds *which* camera is active:

```cpp
AnySignal<Source<Camera>> activeCamera = game.activeCamera();
```

Switching from the player camera to a cutscene camera is then a low-frequency
change and can blend like any other transition.

### Nesting 2D and 3D

The render view is the one recursion primitive. A view renders a widget tree
or a pipeline into a target; a widget can show a view and a material can
sample one. Views form a DAG per frame and render in dependency order. Input
follows the chain in reverse: ray hit, UV, 2D hit test, possibly another ray.

A second mode for 2D in 3D is to draw `avg` output directly as geometry in
world space. It stays sharp at any distance and needs no target, but effects
and clipping get harder.

## Tables, rules and queries

### A batch is a table plus a rule

A table is columns of plain data. A rule is an expression over a row, the time
and the view, written once and compiled for both shader and CPU:

    position = origin + velocity * age

A thousand bullets then cost nothing per frame on the CPU. The same expression
mechanism serves user materials, which should be surface functions plugged
into engine-owned pass templates so that depth, shadow and lit variants come
from one definition.

In C++17 a generic lambda over expression types can build the expression
tree, which limits what can be written inside it.

An instance that needs individual behaviour (a tree being chopped) is promoted
out of its batch into its own element and demoted later; a sensor drives that.

### Queries

Selecting lights, culling and LOD are the same shape: a table plus a view
gives a smaller table.

```cpp
auto nearLights = r3::select(lights, camera)
    | r3::where([](auto light, auto view)
    {
        return intersects(sphere(light.position, light.range), view.frustum);
    })
    | r3::score([](auto light, auto view)
    {
        return light.intensity
            / distanceSquared(light.position, view.position);
    })
    | r3::top(20)
    | r3::fade(0.3s);

auto lightShadows = r3::shadowAtlas(nearLights | r3::top(4), geometry);
```

- The query runs per view at evaluation time; the signal graph never sees the
  result.
- `fade` ramps a weight when a row enters or leaves the selection. It keeps
  state between frames, a small break of pure evaluation at `t`.
- `shadowAtlas` renders once per selected row, so the pass count comes from
  data and needs a cap.
- With many lights visible at once, a per-cluster light list replaces `top`;
  it is the same kind of node with another edge type.

### How a query finds rows

1. **Brute force first.** Scoring is a few operations per row over packed
   columns. Rough estimate, not measured: tens of microseconds for 10,000
   rows.
2. **Indexes on the table.** A static table gets a bounding volume hierarchy
   at load; a dynamic one a grid or refitted tree, updated from the rows the
   writer marks changed. The source owns the index.
3. **`where` uses the index, `score` does not.** A spatial index cannot answer
   an arbitrary score, so the spatial predicate narrows the rows and the score
   runs over the survivors.

Speculative: because a score is an expression tree, it can be evaluated over
intervals. Given a tree node's bounds it yields an upper bound for everything
below, which would allow a best-first search for any score without a `where`.

## Update nodes

The game loop becomes part of the graph. An update node is a fold over time:

```cpp
auto bullets = r3::onUpdate(
    r3::fixedStep(30),
    Table<Bullet>(),
    spawns,                                   // Stream<Spawn> in
    [](Table<Bullet>& table, Tick tick, auto const& spawned, Emit<Hit>& hits)
    {
        // append spawned rows, test hits, remove dead rows
    });

auto health = bullets.events.fold(100, applyHit);    // signal graph
auto drawn = r3::batch(bullets.source, bulletMesh, bulletMaterial);
```

The node lives in the signal graph, so its existence, rate and parameters are
signals, but the tick is run by a scheduler and does not propagate as a
changed signal. Its outputs are a source (state) and event streams.

### Single writer

Every piece of state belongs to exactly one node; everything else may read it.

- Order comes from the reads: a node that reads another runs after it.
- Nodes that share no edge can tick in parallel, with no access declarations.
- Influence replaces writing: the AI outputs an intent, and the node that owns
  the position reads it.

Rejected alternative: systems that write into one shared world with declared
read and write sets, as ECS schedulers do. It was disliked because a node no
longer defines itself.

### Loops

Bullets read characters to test hits; characters read hits to lose health.
Every cycle must contain a delay, as in synchronous dataflow languages:

```cpp
auto hits = r3::events<Hit>();      // declared first, tied below

auto characters = r3::onUpdate(step, Table<Character>(),
    r3::previous(hits), stepCharacters);

auto bullets = r3::onUpdate(step, Table<Bullet>(),
    spawns, characters.source, stepBullets);

hits.tie(bullets.events);
```

Reads see the current tick, and a cycle without `previous` is an error when
the graph is built. The alternative, where every read sees the previous tick,
needs no ordering but makes a chain of five nodes five ticks late.

A graph of update nodes with delayed back edges is one fold over the combined
state, split along the graph. The simulation stays a pure function of its
inputs, which replay and rollback need.

### One value, several drivers

In an ECS, "position" is one mutable cell that animation, physics and IK all
write at different stages, held together by ordering rules. Under the
single-writer rule there is no such cell. Each stage produces its own named
value:

```cpp
auto anim   = r3::onUpdate(step, AnimState(), intents, stepAnimation);
auto bodies = r3::onUpdate(step, Bodies(), anim.rootMotion, stepPhysics);
auto pose   = r3::combine(bodies.source, anim.pose, ragdollWeight, footIk);

auto drawn = r3::skinnedMeshes(pose);
```

Animation outputs an intent, physics resolves it, and the final pose is
defined in one place from both. It is single assignment in place of mutable
variables with ordering: every value has one definition and the blend is an
expression that can be read. The cost is memory for the intermediate tables;
interpolation and parallel ticking need those copies anyway.

### Named things are elements

A door, an elevator or a boss is a named thing, so it is an ordinary element
in the signal graph with a few signals or its own small fold. It needs no
component type, no system and no registration. Only things that really are
counted go into tables.

### Row-aligned families

Nodes fed by the same spawn stream can keep their rows in the same order, so
reading a sibling's output is a plain index and not a lookup. Such a family is
what an ECS calls an archetype, with each column owned by its writer. Only a
read across families pays for a join by key. Removal and reordering are not
thought through, and that is where aligned tables usually get difficult.

### What the rule costs

- **Things solved together are one node.** Bodies in contact cannot be split.
  A node boundary is where simultaneous solving ends and reading the other
  side's last state, or its events, is enough.
- **An entity is spread over tables.** A character has a row in the physics,
  AI and animation nodes. This is an ECS turned around: each column is owned
  by the system that writes it. Within a family the rows line up; across
  families they are joined by a key.
- **Cross-cutting behaviour needs wiring.** "Burning" on characters, crates
  and trees is one component and one system in an ECS. Here it is a node with
  its own table that reads positions from several sources and emits damage
  events, and each owner has to consume them.
- **Spawning is an event.** Each node adds its row when it sees it. The node
  that emits the spawn allocates the key.

A coarse node that hosts a whole existing engine or ECS library is the escape
hatch for tightly coupled gameplay code, and an option for cross-cutting
behaviour. It is not the default simulation source.

## What it would give

- Lifetime from the graph: physics for a cell exists while the cell does.
- Transitions for free: a LOD swap or a pipeline change replaces a behaviour
  with continuity, as in the UI.
- Several views of one world for one line each (minimap, editor viewports).
- Determinism between events, hence replay and time scrubbing.
- No imposed scene storage.

## Does it buy anything

Compared with an ECS engine or a plain game loop.

**Better:**

- **Structure and lifetime.** What exists follows from state, with no spawn
  and cleanup code for levels, cells, systems, views and targets.
- **UI and 3D as one thing**, with nesting and shared input routing.
- **Many views and live changes.** A retained graph can be inspected and
  edited while running.
- **No imposed data model.**
- **Ordering.** In an ECS, order is a constraint added afterwards, and a wrong
  one fails silently as a one-frame lag. Here a node cannot read what it was
  not handed, and a lag is visible as `previous`.
- **Shared writes.** See "One value, several drivers".
- **Small things.** See "Named things are elements".

**The same:**

- **The hot loop.** Tables are columns either way. The optimal part comes
  from the renderer design, which does not depend on the reactive framing.
- **Closed-form rules on the GPU.** Any engine can do them.

**Worse:**

- **Cross-cutting behaviour**, the main strength of an ECS.
- **Parallel scheduling.** An ECS derives it per component from each system's
  query; edges between update nodes are coarser.
- **The expression language** is a large thing to build and debug.

The trade is explicit wiring for implicit composition. The ECS strength
(anyone can write anything) and its ordering and shared-write problems are the
same property. Which side wins depends on which of those hurts more; the
ordering and shared-write problems were the ones reported from experience.

A paper test: write a status effect across several kinds of entity, and level
streaming with per-cell physics, in both styles. The expectation is that the
ECS wins the first and the graph the second.

## Where it may fail

- **A fixed pipeline leaves the reactive part little to do.** The value is
  where structure changes: streaming, settings, debug views, many views.
- **Branching per-frame logic** (AI, character control) fits neither rules nor
  events well. Enough coarse escape-hatch nodes make this a conventional
  engine again.
- **Interaction merges nodes.** The more things interact, the more of the
  simulation collapses into one physics world behind one source.
- **Joins.** Reading an entity across several tables by key may cost more than
  the shared world it replaces, where row-aligned families do not apply.
- **Gameplay reading simulation state** must come back as events or coarse
  samples; polling rows from signals rebuilds the per-entity cost.
- **Backend.** Indirect multi-draw and compute culling do not fit GL 3.3,
  which `ase` targets today. The optimal path assumes the Vulkan backend; GL
  would be a reduced path with instancing and CPU culling.

## Considered and dropped

- **A render-tree-like scene value, diffed.** Cost follows scene size.
- **Signals per entity or per property.** Does not reach thousands.
- **A conventional ECS under a declarative layer.** Workable and well known
  (RealityKit under SwiftUI, react-three-fiber); set aside as not exploratory.
- **An ECS as the default simulation source**, with the graph only deciding
  which worlds and systems exist. Considered when the single-writer nodes
  looked weaker than an ECS; dropped again because ordering and shared writes
  are the problems the graph removes.
- **Simulations and sensors inside the IR.** Made the IR two-way. They moved
  beside the signal graph so that the IR stays a pure sink.
- **The camera as a per-frame signal.** Affordable, but a source gives the
  value at present time.

## Connections to existing plans

- Render views and async resources (#195), device loss (#225).
- The backdrop effects are already pass DAGs with pooled scratch targets.
- The declared shader interface and the Vulkan pre-work.
- Frame pacing (#224) supplies the present time a source is read at.
- `ArraySignal` and `forEach` for cells and other named collections.

## First user: the animation visualiser

The first thing built on this is the viewer for the synthetic animation
project (`synthetic-animation.md`). It needs little, so it sets the
minimum and the order of work.

### Minimum

- A 3D view with depth inside a bqui window, next to ordinary widgets.
- A camera: orbit by mouse, follow the character.
- Lit solid shapes with a transform and a colour each: boxes for the
  scene, capsules or tapered boxes for bones.
- A ground with a procedural grid.
- Debug marks: goals, contact points, centre of mass, force arrows.
- A faint batch: a few hundred candidate skeletons, blended.
- Poses read from a trajectory at a time: play, pause, scrub.

Not needed: textures, PBR, skinning, shadow maps, light selection, cells
and LOD, the material language. No assets either: the geometry is
procedural and the skeleton is a table.

### What ase has

From a survey of master, updated for the ase changes the visualiser made.

| Need                  | State                          | Consequence          |
|-----------------------|--------------------------------|----------------------|
| Embed a view          | render view, on its branch     | built on that branch |
|                       | only (#195)                    |                      |
| Depth test            | on globally, `GL_LESS`; write  | enough               |
|                       | is on when blend is off        |                      |
| Depth precision       | 16-bit offscreen               | near plane out; 24   |
|                       |                                | bits later           |
| Vertex layout         | free, one buffer per draw      | fine                 |
| Own shaders           | yes, uniform buffers only      | items as a uniform   |
|                       |                                | array                |
| Instancing            | an instance count per draw,    | up to 96 items per   |
|                       | no per-instance attributes     | draw                 |
| Face culling          | per pipeline                   | set by the material  |
| Draw sorting          | opaque in submission order,    | r3 sorts its items;  |
|                       | blended back to front by z     | blended get a z      |
| Camera maths          | Eigen, no perspective/lookAt   | helpers in r3        |
| Antialiasing          | no MSAA offscreen, no mipmaps  | grid antialiased in  |
|                       |                                | the shader           |
| Depth textures        | none                           | flat projected       |
|                       |                                | shadow               |

Culling, instancing and the stable draw order are a separate ase change
(#228).

### Interfaces fixed in stage 1

Fixed early so that later stages would not force a redesign; they held.

- `Source<T>`: read at a time, and a version. Constant, mutable (set from
  any thread) and mapped sources. The trajectory, the camera and the
  environment are sources.
- Provider: emits draw items for a view at a time. It issues no graphics
  commands itself.
- Pass: reads its setup (camera, providers, environment) from a source at
  the frame time and renders into a target. One forward pass.
- Draw item: mesh, material, per-object values (a model matrix, a colour,
  four parameters). Instancing changed how items are flushed, not the
  providers.

### Stages

All five are built.

1. Lit boxes in a view: culling in ase, camera helpers, one lit shader
   with a grid, a forward pass, a boxes provider, an orbit camera.
2. Time and sources: a pose track source, a skeleton provider reading a
   pose at the frame's time, a playback clock. Playback changes from
   controls are queued and applied by the render thread at its frame
   time (`PlaybackControl`), since only it knows that time.
3. Batch and rule: a table plus a rule as a plain C++ lambda on the CPU,
   and instancing in ase. Items of one mesh and material are drawn
   together, so a batch needs no instancing of its own. Candidate
   skeletons (ghosts) are the first user. The rule keeps its signature,
   so compiling it to a shader later replaces only the evaluator.
4. Debug marks (points and lines) and a flat shadow: casters drawn again,
   flattened onto the floor and blended, with no extra pass.
5. Signal front end: a scene is `Content`, a signal of a provider list,
   built with `group`, `when`, `lift`, `source` and `bq`'s `forEach`.
   Only providers whose inputs changed are rebuilt, and per-frame values
   stay in sources. `forward` makes the pass setup signal; `r3ui::View`
   shows it in a bqui window, and a `Driver` evaluates it without one
   for headless renders and tests.

Deferred until something needs them: the expression language, queries,
shadow maps, user materials beyond GLSL bodies, the update node
scheduler. The simulator runs its own threads and writes files the
viewer reads, so it needs no update nodes.

The renderer is `r3`, above ase and bq; `r3ui` is the bqui part and only
shows the view. Both names are placeholders.

## Not verified

- What `bq` costs per frame for a large, mostly idle signal graph.
- Whether `bq` can tell a constant signal from a live one at bind time (it
  would allow deriving static geometry without a flag).
- Whether `InputHandle::set` skips an unchanged value, and whether it may be
  called from another thread.
- How `bq` ties signal loops; `input.h` has a `set` overload taking a weak
  signal and there is a `withprevious.h`, but only the declarations were read.
- Any prior work combining these ideas; none was searched for.
- All performance figures are estimates.

## Possible first experiments

0. The paper test under "Does it buy anything".
1. The expression language: one rule compiled to GLSL and to a CPU loop. Both
   batches and materials depend on it.
2. The provider and pass interface, on paper, for the example above. If it
   cannot stay small, the pipeline idea does not hold.
3. Bullets end to end: a spawn stream, one update node, a batch with a rule, a
   hit stream folded into a signal.
