# synthanim — agent notes

*Last verified against `2a402280` (2026-12-05).*

Planar biped simulation and a sampling search over joint controls. Concepts
are in `readme.md`; project-wide conventions are in the top-level `docs/`.

## Layout

- `include/synthanim/` — the public headers: `model.h`, `state.h`,
  `terrain.h` (data), `dynamics.h` (`step`, kinematics), `spline.h`,
  `cost.h`, `rollout.h`, `sampler.h`, `search.h`, `rolloutlog.h`,
  `random.h`, `stability.h` (margin of stability and per-run robustness
  metrics, not costs), `conditions.h` (push, reaction delay, motor
  noise, robust evaluation), `episode.h` (the compact recorded episode
  for datasets), `valuenet.h` (the stability network's inference).
- `src/` — one `.cpp` per header.
- `test/` — the `synthanimtest` unit tests; `testmodels.*` holds the shared
  test models and helpers.
- The console app lives outside the library, in `src/synthanimsearch/`, and
  runs with `lw run <profile> synthanimsearch -- --task step --out FILE`.

## Dependencies

Eigen and threads only. synthanim is a standalone leaf: it is outside the
`btl -> bq -> ase -> avg -> bqui` chain, and nothing depends on it. The
thread pool (`RolloutPool`) and the generator (`Rng`) are hand-rolled on
purpose instead of using btl, so that the library stays independent.

## Model

- Generalised coordinates are `[x, y, theta, joints...]` for a floating root
  and `[theta, joints...]` for a pinned one. Joint `j` moves body `j + 1`;
  bodies are ordered parent before child.
- `makeHumanBiped` segment lengths, masses, centre-of-mass fractions and
  radii of gyration are recalled from Winter's anthropometric table
  (Dempster, Drillis and Contini) and are **unverified**. The PD gains,
  strengths, passive damping, contact and limit parameters are **unverified
  tuning values** chosen to make the stand and step tasks work, not measured
  data.
- Each foot is a rear foot (heel to ball, 73% of the foot's length) and a
  toe segment hinged at the ball. The toe joint (`kMtpL`, `kMtpR`) has
  no actuator (zero strength, `isActuated` false): a passive spring
  `Joint::stiffness` toward 0 and damping, limits -0.35 to 1.05 rad. The
  toe bodies and joints come after both legs. The toes take 20% of the
  foot mass; the rear foot's centre of mass and inertia are set so that
  the straight foot has those of a rigid foot. `synthanimsearch` zeroes
  the sampling sigma of passive joints, and the cost and the motor noise
  skip them.
- `effortTone` blends the biped's rest pose, PD gain scales and effort
  cost scale from relaxed (0) to tense (1); `applyEffort` writes it into a
  `makeHumanBiped` model. `kDefaultEffort` (0.25) reproduces the model
  bitwise, so the default search is unchanged. The bent pose flexes hip and
  ankle by the same angle and the knee by twice it, which keeps the pelvis
  over the foot because thigh and shin are nearly equal in length.
- Every model, state and record struct is trivially copyable, so models are
  shared across threads by const reference and states copied freely.

## Dynamics (`src/dynamics.cpp`)

- Mass matrix: `M = sum_b m_b Jc_b^T Jc_b + I_b Jw_b^T Jw_b`, assembled from
  a sparse point Jacobian (one column per dof that moves the body; a
  rotational column is `perp(p - pivot)`). The right-hand side starts as the
  generalised gravity and velocity-product force
  `sum_b Jc_b^T m_b (g - abias_b)`.
- Integration is semi-implicit Euler, `v' = v + dt a`, `q' = q + dt v'`,
  with every stiff force linearly implicit in the end-of-step state: a
  spring `K` and damper `D` add `dt D + dt^2 K` to the system matrix (PD
  "stable PD", joint limits, contact normal) and friction adds a viscous
  `dt ct Jt^T Jt`. The matrix is SPD and solved with Eigen LLT on fixed
  maximum-size matrices, so a step never allocates.
- Active set: after each solve, contacts are checked first; a contact whose
  normal force would pull is deactivated, every joint saturation is reset
  and the system re-solved. Only when no contact changes are the joints
  checked; a joint whose PD torque exceeds its strength is replaced by a
  constant torque of that strength. Contacts only ever deactivate and,
  between contact changes, joints only ever saturate, so a step takes at
  most `(contacts + 1) * (joints + 1)` solves.
- Known approximations: friction uses the start-of-step normal force, so it
  can slightly exceed `mu * Fn`; limit damping stays on while the joint moves
  back out of its limit; within one contact phase a saturated joint never
  un-saturates.

## Search

- `Search::run` is a receding-horizon search. Each window of one knot
  spacing starts from the proposal (`shiftedBestProposal`: the previous best
  resampled at the new start time, rest angles past its end), runs
  `iterations` rounds of `samples` perturbed copies of the window's best,
  keeps any that score lower, and commits the first knot spacing of the
  best rollout's states. A fall inside that spacing commits up to the
  fallen state and ends the run.
- `Search::setConditions` (or `setPush`) disturbs the committed motion:
  each window's committed part is re-simulated with the push and the
  motor noise before it is appended. `knownPush` decides which windows
  roll out with the push: by default those that start after its start
  time; with a reaction delay D, those that start at or after onset + D,
  and the window that contains onset + D is cut short there, so a window
  starts exactly at that time. Without a push or noise the re-simulation
  reproduces the best rollout's states bitwise. The committed noise has
  its own stream that runs across windows, seeded by
  `Conditions::noiseSeed` and not by the search seed, so the seeds of
  `--seeds N` all face the same disturbances; a robust evaluation
  draws K realisations per window (shared by every candidate of that
  window, seeded by window and k). A robust result's cost is the mean
  or worst over the K; its states (in the workspace, published as the
  best trajectory), `end`, `stepsRun` and `fell` are realisation 0's,
  run last for that reason; the window commits up to the longest of
  the K, so an early fall of realisation 0 alone does not shorten it.
  The log lacks the search seed, so robust
  rollouts are not regenerable from it and their ghosts are dropped.
  The goal record logs the conditions, so ghosts of non-robust windows
  replay the push as the planner knew it.
- Each iteration mixes noise scales: sample `s` uses `sigma` times
  `sigmaScales[s % sigmaScaleCount]`. One scale of `sigma = 0.1` could not
  improve on the rest pose for the stand task (every perturbation was too
  large) and gave a jerky step; mixing `1, 0.3, 0.1` fixed both.
- Cost terms that shape the step (`cost.cpp`): the stance terms sum over the
  rear-foot contacts (heel and ball; the toe tip is left free to bend) of
  every foot but `swingFoot(goal, time)` (three contacts per foot,
  `footContact(f, point)`: `3f` heel, `3f + 1` ball, `3f + 2` toe tip).
  Without a `Goal::closeFoot` that is always the step foot; with one, the
  closing step hands the swing to the close foot at `closeStartTime` (the
  step foot becomes a stance foot) and to no foot from `closeGoalTime`,
  when `closeGoal` starts charging the close
  heel's distance from `closeGoalX` and its heel and ball heights, as
  `footGoal` does for the step foot. `stanceFlat` uses the height above
  the terrain so a lifted heel or ball pays; `stanceMotion` uses the full
  point velocity, in contact or not, because a hop leaves contact and
  escapes `slip`.
  `torqueRate` charges the per-step change of `torque / strength`; the
  accumulator keeps the previous step's loads, so the first step of each
  rollout is free.
  The swing hand-overs are hard switches on the time grid, with no ramp:
  at `closeGoalTime` the close foot's stance terms and `closeGoal` start
  together. `validate(model, goal)` rejects a `closeFoot` equal to the
  `stepFoot`, a `closeStartTime` after `closeGoalTime` and feet the model
  lacks; `synthanimsearch` checks it, the cost does not.
  `settle` charges the end of the motion to come to rest, with a weight
  rising linearly from 0 at `Goal::settleTime` to full after
  `kSettleRamp`: the centre of mass's horizontal distance outside
  the middle fifth of the span from the foremost heel to the rearmost toe
  tip,
  its horizontal velocity and the root pitch, scaled to lengths by
  `kSettleTime` and `kSettleLength`, all in its own `settle` term.
  Without it the step task could end with the centre of mass still
  drifting: the horizon runs past the duration, but
  `comVelocity` is lowered to 1 for the step. A centred target (offset
  from the support centre) or a full weight from `closeGoalTime` held the
  centre of mass back and pulled the closing foot short instead.
  `synthanimsearch` starts it at `closeGoalTime` for the closing step
  and, weighted 300 too, at the end of the push for `stand` (at 0
  without a push). Without it a forward push above about 13 N s left
  the stand in a steady forward shuffle, leaning 7 degrees, that never
  came to rest.
- `hasRecovered` judges rest over a window (`RecoveryLimits::window`),
  not the final state: a forward shuffle meets the instantaneous limits
  on some 10 ms and not on the next. Contact speed counts only points
  inside the terrain (the dynamics' own contact test), so the passive
  toe tips may wobble in the air. Fewer states than the window is not
  at rest.
- `stabilityMargin` uses the margin of stability (Hof 2005): the
  extrapolated centre of mass `x + vx / w0`, `w0 = sqrt(g / l)`, to the
  nearer edge of the active contacts. It is charged only while no foot
  swings, since a step necessarily carries it out of the stance foot.
  `contactMargin` charges rear-foot stance contacts near lift-off or near
  the friction cone's edge. `Search::committedControls` keeps the controls
  of every committed step so that `bumpTest` can replay the plan with a
  push and no re-planning, in the run's conditions (its push and
  committed noise realisation), which measures what the PD stiffness alone
  absorbs. It and `rollout` both step through `noisyStep`, so its replay
  from the run's first state reproduces the committed states bitwise.
- `Search::committedCost` scores the committed motion: each window's
  committed part is rolled out once more on its own and the terms summed
  (so each part's first step pays no `torqueRate`, and `smoothness` covers
  each window's whole spline). A run that falls is charged `fall` for the
  rest of the duration, as a falling rollout is. `synthanimsearch
  --seeds N` runs seeds `seed .. seed + N - 1` and keeps the lowest.
- Seeds come from `seedFor(seed, window, iteration, sample)`, not from the
  thread, so results do not depend on the thread count.
  `Rng` is SplitMix64 with Box-Muller normals, chosen because its output is
  identical on every platform and standard library (`<random>`
  distributions are not).
- Splines are uniform Catmull-Rom, holding the end knots outside their
  range.

## Rollout log (`rolloutlog.cpp`)

Binary, host byte order. The file starts with `SYNA`, then thirteen u32
header fields in `RolloutLogHeader` order (version 10, byte-order mark
`0x01020304`, the `kMax*` constants, the term count and the encoded size of
each record type). Then records follow, each a u32 tag (1 model, 2 goal,
3 rollout), a u32 payload size and the payload. A payload is the record's
fields written one by one in declaration order, arrays in full, with no
padding, so identical records give identical bytes. Ids count records of
their tag from 0. `readRolloutLog` rejects a file whose header differs from
`currentRolloutLogHeader()`; the sizes alone miss a reorder of same-size
fields, so bump `kVersion` on every change of a logged type's layout.

Each window writes its starting spline (iteration 0, sample 0) and every
sample, flagged `kRolloutFell`, `kRolloutImproved` (beat the window's best
so far) and `kRolloutFinal` (the one the window committed from; exactly one
per window). `steps` is the horizon, `stepsRun` what was simulated.
With a robust evaluation `cost` is the combined cost of the K
realisations, and `stepsRun`, `end` and `kRolloutFell` are realisation
0's.

## Episode file (`episode.cpp`, `synthanimsearch --record`)

The compact per-episode record for training data, layout in the
`writeEpisode` doxygen. Unlike the rollout log it is explicitly
little-endian, float32 and versioned by `kEpisodeVersion` alone (bump
it on any layout change), and its readers are `readEpisode` and
`tools/synthanim/dataset.py`, which both still read version 1 (the
writer writes any known version, so `synthanimsearch --relabel` can
rewrite a version 1 file). Version 3 changed only the meaning of
`recovered`, to the windowed rest test of `hasRecovered`; `--relabel`
recomputes it from the 10 ms state rows, keeps `fell`, and lifts a
version 2 file to 3, while a relabelled version 1 file stays version 1
(its layout has no room for the drive rows). It holds the character
parameter block, a committed state, goal and drive row every 10 ms, the
same three rows per search window start, and one 24-byte record per
sampled rollout. The parameter block has its own
`kEpisodeParameterVersion` and length and only grows by appending, so
adding a parameter bumps that version, not `kEpisodeVersion`. The state
row keeps the version 1 layout, which `valueFeatures` reads; the goal
and drive rows sit in `Episode::goals` and `Episode::drives`. The drive
row is `Search::committedControls` at the row's step, which is what
the planner committed, not the noisy applied torque. The rollout
records come from `Search::setRolloutObserver`; their margin is
computed on every tenth rollout state only when an observer is set, so
recording does not change the search. The contact forces of a row come
from re-stepping the committed state without motor noise. `--record`
rejects `--seeds` above 1. The batch runner is
`tools/synthanim/batch.py`.

## Value network (`valuenet.cpp`)

`ValueNet` evaluates the MLP that `tools/synthanim/train_value.py`
trains; the text format is in the `ValueNet` doxygen and is parsed
both by `load` and by `read_net` in the script. `valueFeatures` and
the script's `value_features` must stay identical: change both, then
regenerate the parity fixture in `test/data/` (a 16 x 16 net) with

    train_value.py DATASET --hidden 16,16 --parity-count 32
        --out src/synthanim/test/data/valuenet_parity.net
        --parity src/synthanim/test/data/valuenet_parity.txt

The fixture stores raw rows and the float64 output of the exported
file, so the test checks feature extraction and the forward pass to
1e-5. `evaluate` writes mutable scratch: one instance per thread. The
features drop q[0], which assumes a floating root.

## Trajectory file (`synthanimsearch --out`)

Text, one state per line after a header of `# key value...` lines:

```
# synthanim trajectory 3
# model makeHumanBiped height 1.75 mass 75
# root floating
# gravity 9.81
# dt 0.001
# dofs 11
# states 3201
# bodies torso thighL shinL footL thighR shinR footR toeL toeR
# joints hipL kneeL ankleL hipR kneeR ankleR mtpL mtpR
# floor 0
# boxes 0
# contact kn 100000 cn 2000 mu 0.9 slip 0.005
# limits stiffness 10000 damping 20
# columns time q.x q.y q.pitch q.hipL ... v.x v.y v.pitch v.hipL ...
```

`# box minx miny maxx maxy` follows `# boxes` once per box. A pinned root
has `q.pitch` without `q.x q.y`. `dt` is the spacing between lines.

## Traps

- Determinism is tested bitwise (`memcmp` of states across runs and thread
  counts). Reordering floating-point operations in `step`, the cost or the
  sampler changes every search result; rerun the step task and compare.
- `test/allocationtest.cpp` replaces the global `operator new` (aligned
  forms included) for the whole test binary to count allocations.
