# Synthetic character animation (exploration)

Status: exploration. The planar biped of the first experiment is built
(`src/synthanim`, the `synthanimsearch` tool and the `animview` viewer);
everything past it is undecided and its names are invented. It uses the
3D renderer sketched in `reactive-3d.md`.

## Goal

Generate character animation from physics instead of from an animator or
motion capture. A skeleton with physical attributes is given goals; a
search finds joint controls that reach the goals in a physics simulation;
the result is stored as a normal animation clip. A large set of such
results is then used to train a network that animates characters directly.

Wanted properties:

- Any mesh can sit on the skeleton. Humans first, other creatures later.
- Constraints such as a hurt leg or a heavy item in a hand change the
  motion without hand-made variants.
- The search is visible while it runs: the best result so far, not the
  work in progress.

## The character model

- Each bone has a mass, a centre of gravity and an inertia.
- Each joint has a rest position and range limits.
- Each joint has a strength: the largest torque it can produce.

Without control this is a ragdoll.

## Control: joint targets, not raw forces

Raw torque per joint per frame is a poor search space. 30 joints at 60 Hz
for 2 s is about 10000 unknowns, and small changes topple the character.

Proposed instead:

- Each joint is a spring-damper pulling towards a target angle, limited by
  the joint strength.
- The rest position is the default target.
- The search looks for target angles at a coarse rate, for example a
  spline with a knot every 0.1 to 0.2 s.

Constraints then need no special handling:

| Constraint        | Encoding                                           |
|-------------------|----------------------------------------------------|
| Hurt leg          | lower strength, cost on load through the joint     |
| Heavy item        | mass on the hand bone                              |
| Stiff joint       | narrower range, higher damping                     |
| Tired character   | lower strength everywhere, higher effort weight    |

## Goals and the evaluation function

A goal is a term in the evaluation function: a foot at a place at a time,
a hand touching an object, the centre of mass at a position.

Reaching the goal is the easy part. Without further terms the search
reaches it by hopping, vibrating or sliding on a knee. Terms that usually
matter:

- effort: torque squared
- smoothness of the targets
- staying upright, head steady
- contact slip
- distance from the rest position

Most of the iteration is expected to go here, not into the solver.

## The search

Contact makes the evaluation function non-smooth: a foot touches or it
does not. Plain gradient descent gets no useful gradient across that edge.

Proposed:

- Sampling: run many perturbed rollouts, keep and average the best
  (CMA-ES, MPPI, predictive sampling). No gradients, trivially parallel.
- Short horizon, sliding window: optimise the next 0.5 to 1 s, commit the
  first part, slide forward. A whole 5 s motion at once rarely converges.
- The proposal, meaning the centre the samples are drawn around, is a
  pluggable input. First version: rest position plus noise.

Gradient methods need softened contact. Left for later.

## Networks

### The final animator: what it outputs

| Output                     | Good                    | Bad                   |
|----------------------------|-------------------------|-----------------------|
| Joint angles (kinematic)   | cheap, stable           | not physical at run   |
|                            |                         | time, drift, sliding  |
| Joint targets, physics     | stays physical, reacts  | harder to train       |
| still runs (policy)        | to pushes and terrain   |                       |

A policy trained only on perfect trajectories falls at the first error it
has not seen. The usual remedy: let the network drive, have the search
label the states it drifts into, retrain. The search must therefore be
callable from any state, which the sliding window gives.

### Networks that help the search

Three roles, in the order they would be added:

1. Proposal. The network guesses the targets and the search samples around
   the guess. A bad guess costs only time, since physics and the evaluation
   function still decide. This is the same network as the final policy, so
   search and network improve each other in a loop.
2. Value estimate. The network predicts how well things go from a state.
   Lets a short window see past its horizon. A wrong estimate steers the
   search silently, so it needs checking against full rollouts.
3. Naturalness prior. The network scores how human a motion looks and the
   score is a term in the evaluation function. Trained only on own output
   it learns the look the search already produces, not what is human.
   Naturalness has to come from outside the loop: from the physical terms,
   or from a small set of motion capture clips.

Risks of the loop:

- Narrowing. Guided search explores only near what the network believes.
  Keep a share of the samples unguided, for example 10 to 20 percent.
- Entrenched errors. A physics bug or a loophole in the evaluation
  function gets baked into the network and into all later data. Keep the
  ability to regenerate data with the network turned off.

### Data

Log every finished rollout, not only the winners: state, goal,
attributes, targets, cost. Failed rollouts are what the value estimate
learns from.

#### First dataset: balance recovery under random pushes

The first target is a stability (value) network: from a body state, did
this planner recover? The labels must be objective, so they come from
the committed motion, not from the cost.

- Recording. `synthanimsearch --record FILE` writes one episode file:
  the conditions (seed, effort, push, reaction delay, motor noise,
  samples, rollout log version), the labels, a committed state row
  every 10 ms, the state row at each search window's start, and one
  24-byte record per sampled rollout (window, iteration, sample, fell
  within the horizon, steps run, cost, smallest margin). A state row is
  time, q, v, per contact (heel, ball, toe tip per foot) an active flag
  and the normal force, and the margin of stability. The labels:
  `hasRecovered` (no fall, and at rest over the last 0.5 s), fell, the
  first fallen time, the smallest margin and the final pitch. Layout:
  `episode.h`.
- Format version 2 adds what later networks read, beyond the state:
  per state row a goal row (stand height, swing foot, and per foot a
  present flag, the heel target's x relative to the root and the time
  until the goal; 8 floats for the biped) and a drive row (the
  committed PD target of each actuated joint and the stiffness scale
  `kpScale`; 7 floats), and in the header a character block (height,
  mass, gravity, effort and gain scales, then per body length and mass
  and per joint strength, gains, rest angle and range, then the motor
  noise seed as four 16-bit pieces so it stays exact in floats; 78
  floats). The block has its own version (2 since the seed) and length
  and only grows by appending, so new parameters such as load or
  injury need no format bump. A biped row grows from 36 to 51 floats
  (144 to 204 bytes), which adds about 18 kB per 3 s episode. Version 1
  files (the first night's data) still read, with no goals, drives or
  parameters. The model has no load or injury yet, and the stand and
  step tasks have no path goal, so those fields wait for the tasks.
  Version 3 keeps the layout and marks the windowed `recovered` label
  (below).
- Trade-off. Every sampled rollout is kept (about 61 000 per 3 s
  episode, 1.5 MB), but without its spline, so a rollout cannot be
  replayed from the record; its start state is the window's row. The
  rollout margin is the minimum over every tenth state, and with robust
  evaluation it is realisation 0's. Full `.rlog` (about 100 MB)
  and `.traj` files are kept only for a sampled fraction and for the
  first failures, rerun with logging; reruns are bitwise identical, and
  the runner checks that the labels agree.
- Runner. `tools/synthanim/batch.py CONFIG --out DIR` draws each
  episode's conditions from a generator seeded by the base seed and the
  index, so the list is fixed and a killed run resumes: an episode
  counts once its `done.json` exists, and an unfinished one is redone.
  It pins a copy of the executable in `DIR/bin` on the first start,
  runs it directly (`lw run` added about 6.6 s per call against a 15 s
  episode), 16 threads, one episode at a time, and writes
  `progress.log` and `summary.csv`. It stops at a time budget, an
  episode count, or below 50 GB free disk. An episode that runs past
  600 s is killed and, like one that exits non-zero or leaves an
  unreadable record, marked with `failed.json` and skipped. A failed
  full-log rerun keeps the first record without the logs. A restart
  may change only the operational keys (`OPERATIONAL` in the script).
  The `weights` key overrides cost weights by name (`--weight`).
  `tools/synthanim/dataset.py DIR` prints the label balance and the
  recovery rate by direction, effort and impulse.
- Sampling. Stand task, 3 s; impulse uniform 6.3 to 33.6 N s (0.3 to
  1.6 times the 21 N s forward threshold at effort 0.5) over 0.1 s on
  the torso; forward or backward with equal odds; onset uniform 0.6 to
  1.4 s; effort uniform 0 to 1; reaction delay 0.1 s, motor noise 0.1,
  robust 1, noise seed equal to the search seed. The model has no
  separate pelvis body, so every push is on the torso (body 0).
- Samples. 128 against 256 on six pushes near the threshold: the labels
  agree on five; 256 lowers the committed cost by 2 to 21% and doubles
  the time (29 s against 15 s). The dataset uses 128, for twice the
  episodes.
- Smoke run (72 episodes in 20 minutes, killed and resumed once): 222
  episodes an hour, 16 s each; 1.58 MB per episode, 116 MB with full
  logs; 65% recovered (forward 33%, backward 84%). No episode fell:
  every failure is `hasRecovered` false because the body was not yet at
  rest at 3 s. So the label means "settled by 3 s", and a late onset
  leaves only 1.5 s to settle; a longer duration or an earlier onset
  window would make it closer to "kept its balance".

- Rest window (episode version 3). On the first night (1358 stand
  episodes, 5 s) most forward pushes above about 9 N s ended in a
  steady shuffle: the centre of mass creeping about 3.7 cm/s, the feet
  sliding 2 to 5 cm in turn, pitch near -0.14 rad. Judged on the final
  state alone, such an episode was recovered or not by which 10 ms it
  ended on. Backward failures were static, failed only by the passive
  toe tips wobbling in the air. `hasRecovered` now asks for the last
  0.5 s to be at rest: in every state pitch below 0.15 rad and every
  contact point inside the terrain below 5 cm/s, and the centre of mass
  moving less than 1 cm horizontally over the window. 1 cm is the 90th
  percentile of the window travel of the quiet backward recoveries and
  below the 10th percentile of the forward shuffles (1.1 cm; median
  1.8 cm); in practice the contact speed rejects nearly every shuffle
  and the travel adds slow creep with planted feet. `fell` is
  unchanged.
- Relabelling. `synthanimsearch --relabel OUT --episode FILE
  --drop-rollouts` recomputes `recovered` from the 10 ms state rows
  with the same `hasRecovered`, so no second implementation exists.
  The first night relabelled: forward 308 to 108 of 655 recovered,
  backward 665 to 588 of 703 (none fell). Forward recovery by impulse
  falls from 0.93 to 0.88 below 9 N s, 0.53 to 0.28 at 9 to 13 N s and
  from about 0.4 to 0.03 to 0.14 above 13 N s: the forward shuffle is
  not a recovery. Without rollouts the relabelled night takes 98 MB.
  Retrained on it, the value net's test AUC rose from 0.867 to 0.974
  (accuracy 0.799 to 0.928) and up to 0.5 s after the onset from 0.820
  to 0.919; the margin baseline from 0.776 to 0.865 and 0.600 to
  0.663. The windowed label is far easier to predict from the state.
  The first night predates the `stand` settle cost (below), so these
  impulse thresholds and rates describe the search without it.

#### First value network

Trained in Python (PyTorch), evaluated in C++ by a hand-written MLP on
Eigen, joined by a text weights file and a parity test. Not yet a cost
term.

- Target. P(the episode does not recover | state row), with the
  episode's label on every committed row from the push onset on plus
  the last row before it. The split into training, validation and
  test is by episode, so correlated rows of one episode never straddle
  it.
- Features, state only (no time since the push, so the net can be
  queried on any search state): q without the root x, v, the contact
  flags and normal forces, the margin (0 without support), a support
  flag and the effort; 36 for the biped. They are computed from the
  recorded state row by `valueFeatures` in C++ and by its mirror
  `value_features` in `tools/synthanim/train_value.py`; the parity
  fixture feeds raw rows, not features, to the C++ test, so it checks
  the mirror as well as the forward pass.
- Net. Inputs normalised by the training mean and standard deviation
  (stored in the file), 2 x 64 tanh, a sigmoid output; BCE, Adam,
  weight decay 1e-4, 200 epochs, the epoch with the lowest validation
  loss kept. The baseline is a logistic fit on the margin and the
  support flag alone. Both are reported on the test episodes, which
  take no part in epoch selection.
- Smoke data (72 episodes, 18 held out; 14 000 rows), before the
  test split, so on the validation rows that also picked the epoch.
  Over all validation rows the net has BCE 0.34, accuracy 0.86, AUC 0.96, the
  margin baseline 0.41, 0.76 and 0.975; up to 0.5 s after the onset,
  the net 0.40, 0.85, 0.89 and the baseline 0.45, 0.85, 0.87. The net
  is overconfident in the middle bins. These numbers say only that the
  pipeline runs: the label is "settled by 3 s", no episode fell, and 18
  validation episodes is far too few to rank the two.
- Inspection. `synthanimsearch --value NET --episode FILE` prints the
  prediction and the margin along a recorded episode.

## Fit with the 3D system

- The physics step is a pure function, `stepBody(state, controls, dt)`.
  The single-writer rule of the update nodes already requires that form.
  The same function runs in a live update node and in the rollouts on
  worker threads.
- The search runs outside the signal graph and publishes its best
  trajectory as a source with a version. The renderer reads it at a time
  like any clip. A sensor fires when the best improves, so the UI shows
  cost and iteration count without per-frame traffic.
- A finished trajectory is joint angles over time: an ordinary clip,
  sampled by the same pose rule as a hand-made one.
- Goals, constraints and the weights of the evaluation function are
  signals. Changing one restarts or redirects the search while it runs.
- The top few hundred candidate rollouts can be drawn as faint skeletons
  with a batch. That shows where the search spends its effort.

## Planar biped: design choices

The first experiment has a design note of its own, kept outside the
repository for now. Its choices:

- Bodies: torso, two thighs, two shins, two rear feet and two toes.
  Eleven degrees of freedom: position and pitch of the root plus six
  actuated joints and two passive toe joints.
- Dynamics: the 11x11 mass matrix is built from per-body Jacobians and
  solved directly. At this size it is the easiest code to verify, and the
  implicit terms need the matrix anyway. Double precision, no allocation.
- Integrator: semi-implicit Euler, 1 ms step. Every stiff force is folded
  into the solve implicitly: joint springs, damping, joint limits, contact
  and friction.
- Strength limit: a joint whose spring torque exceeds its strength is
  switched to a constant torque and the system is solved again. At most
  four solves per step.
- Contact: heel, ball and toe-tip points per foot, a spring-damper for
  the normal force, smoothed Coulomb friction. The ground is a function
  of position, so boxes and stairs can be added.
- Search defaults: 64 samples (`synthanimsearch` uses 128), 16 rounds
  per window, a knot every 0.1 s, a 0.8 s horizon, one knot committed per
  window. Each round mixes noise scales 1, 0.3 and 0.1 over the samples.
  The seed of a sample is derived from its indices, so the result does not
  depend on the thread count.
- Tests before any search: pendulum period, energy without control or
  contact, free fall, bitwise determinism, a held standing pose, resting
  contact.

Unsure:

- Body proportions, mass fractions, joint limits and strengths follow the
  Winter and Dempster tables from memory. To be checked against the
  source.
- The biped may not stand on rest targets alone.
- The friction model lets feet creep slightly.
- Test tolerances and cost weights are starting guesses.
- The state is not laid out for batching and the strength loop branches
  on data. Fine on the CPU, to be revisited for SIMD or a GPU.

## Planar biped: tasks and cost as built

Tasks in `synthanimsearch`:

- `stand`: hold the standing height for 2 s, and come to rest after
  a push.
- `step`: one foot's heel reaches a point 0.35 m ahead from 1.4 s on.
  With the closing step (the default) the run is 3.2 s: the other foot
  swings from 1.7 s and its heel reaches the same point, flat, from
  2.3 s on. `--no-close` leaves it out (2.4 s); `--duration` overrides
  either length.

A goal names a step foot and, for the closing step, a close foot, its
target x, and the start and goal times of its swing. The swing foot is the
step foot until the close start, the close foot until the close goal
time, then none; the stance terms (flat on the ground, no motion) cover
every other foot. The swing hand-overs are hard switches, without a ramp.

Terms beyond the list above: foot goal and close goal (heel distance from
the target plus heel and ball height), stance flatness and motion, torque
rate, fall. The settle term ends the closing step at rest. Its weight
ramps from 0 at the close goal time to full over 0.6 s. It charges the
centre of mass's horizontal distance outside the middle fifth of the
support span, its horizontal velocity times 0.3 s and the root pitch
times 0.5 m, all squared. `step` weights it 300. Without it the step
could end still drifting; a centred target, or the full weight at once,
held the body back and pulled the closing foot short.

`stand` weights it 300 as well, ramping from the end of the push (from
0 without one). Without it a forward push above about 13 N s mostly
ended in a steady forward shuffle: pitch about -0.13 rad, the centre of
mass creeping at 3 to 5 cm/s, feet sliding 5 to 10 cm in the last
1.5 s, never at rest (83% of such night-one episodes). On 25 paired
episodes of 5 s (19 forward, 6 backward, 13 to 34 N s, effort 0 to 1,
motor noise 0.1, reaction delay 0.1, 128 samples by 16 iterations),
forward recovered 4 of 19 without it (15 shuffling) and 18 of 19 with
it (none shuffling; the last still drifting at 2.5 cm/s), backward 6
of 6 either way, no falls. With it the forward runs end upright
(median final pitch 0.007 rad against 0.12) with the feet still (2 mm
heel travel against 7 cm), the centre of mass returning backwards at
about 1.7 cm/s towards the middle of the feet. The default was the
first weight tried.

`--weight TERM=V` sets any weight. `--seeds N` runs N consecutive seeds
and keeps the one with the lowest committed cost: each window's committed
part rolled out again on its own and summed, with a fall charged to the
end of the duration. It compares runs of one task and duration.

Every rollout goes to a binary log (`--log`), version 10: model, goal with
all cost weights, and per-rollout records flagged fell, improved and
final. With several seeds only the best seed's log is kept. `--out`
writes the committed motion as a trajectory file.

`animview` plays a trajectory in an `r3` view with debug marks (sole
contacts, centre of mass), a flat shadow and a following camera. Given a
log, it re-simulates a spread of one window's rollouts, from best to
worst, and draws them as faint ghosts. It also renders headless shots.

### Step task defaults

With the closing step, the defaults set by the search program came from
comparing eight seeds:

- 256 samples per round instead of 128, for `step` only. More samples
  halved the number of seeds whose search fails.
- footGoal 1200 and closeGoal 800, slip 30.
- goalLinear 0.02: a length, not a weight. It adds 0.02 times the heel's
  distance from its target, smoothed over a millimetre, to the squared
  distance. A squared distance is nearly flat within a centimetre, so
  heels used to land one to three centimetres short or slide back after
  landing. With the linear part most seeds put both heels within half a
  centimetre of the target. Replacing the square by a pseudo-Huber shape
  instead lost the pull at large distances and the foot did not step.

Tried and rejected, each made other seeds worse: charging the closing
foot for touching the ground while it swings (stops it dragging along
the ground but lands it short), charging the landed step foot's motion
between landing and the closing step, higher slip weights (shorter
steps).

Left open: some seeds still drag the closing heel along the ground
instead of lifting it. The result depends strongly on the seed.

### Effort

`--effort E`, from 0 to 1, sets how relaxed or tense the biped is. One
function blends three things:

- The rest pose, used as the initial pose, the default PD targets, the
  restPose cost and the standing height. At 0 the knees are straight,
  resting on their extension limit, the hips slightly extended and the
  ankles slightly flexed. Towards 1 the hip and ankle flex by the same
  angle and the knee by twice it, up to 23 degrees of knee flexion at 1.
  The pelvis stays over the same point of the foot, so the centre of
  mass stays over the support and only drops.
- The PD gains: kp scales from 0.4 times at 0 to 2 times at 1, kd by the
  square root of that, so the damping ratio is kept.
- The effort cost weight: 4 times at 0, a quarter at 1.

The scales are log-linear on either side of 0.25, the default, which
gives the model's own rest angles and gains exactly, so the default
search results are unchanged. `--weight effort=V` still sets the weight
outright.

The rollout log needs no new version for this: it already records the
model's rest angles and gains and the cost weights. The trajectory file
does not record the effort; a viewer only needs the geometry.

### Disturbances

`--push T,DURATION,FX[,BODY]` pushes one body's centre of mass (the
torso by default) horizontally. The push acts on the committed motion
only: each window's committed part is re-simulated with it, and the
rollouts include it only from the first window that starts after its
onset. The planner cannot foresee a push, and with 0.1 s windows it
reacts 0 to 0.1 s after the onset (see `--reaction-delay` below).
`--curb H` puts a box of height H under the front half of the feet
(H > 0) or the back half (H < 0).
A slope is not built: the terrain is a flat floor plus boxes, and a
sloped floor would change the rollout log, the trajectory header and
the viewer.

First measurement (stand task, seed 5, 3 s, 0.1 s push on the torso at
1.0 s; weight 736 N). "Recovered" means not fallen and, at the end,
root pitch below 0.15 rad with the heels still; the impulse is the
largest that recovered, in N s and body weight times seconds:

| effort | forward       | backward      |
| ------ | ------------- | ------------- |
| 0      | 25.0 (0.034)  | 19.3 (0.026)  |
| 0.5    | 26.8 (0.036)  | 21.2 (0.029)  |
| 1      | 29.6 (0.040)  | 22.1 (0.030)  |

- Every recovery keeps the feet planted: mostly an ankle strategy (5 to
  9 degrees of ankle motion) with a few degrees of hip and knee, while
  the torso pitches 5 to 9 degrees and the pelvis travels 9 to 15 cm.
  Above the threshold the search lifts the feet and staggers in the
  push direction, gaining speed and pitch, and never settles; the
  stand task has no term that rewards a recovery step, and its stance
  terms charge any foot motion.
- The fall term alone is a weak test: the staggering motions survive
  3 s without a fall probe touching the ground up to two to four times
  the impulses above.
- Tension helps a little, most forward. Backward is weaker, as the
  centre of mass sits near the heels.
- The curb mostly fails, because the start settles with the rest
  pose's PD targets, which on a 3 cm curb tips the body before the
  search starts; a terrain-aware start pose is missing. At effort 0.5 a
  1 cm curb under the heels stands, one under the toes staggers back.
- One seed and a bisection to about 4 %; thresholds near a cliff
  between planted and stepping are noisy.

### Stability margins

The owner's aim is that the search prefers poses the body's own
stiffness keeps up, not a narrow balance a slight bump undoes. Two
cost terms and three per-run metrics (`synthanim/stability.h`, printed
in the `synthanimsearch` summary) address it.

- `stabilityMargin` (default 1000): the margin of stability (Hof 2005),
  the distance from the extrapolated centre of mass `x + vx / w0`,
  `w0 = sqrt(g / l)`, to the nearer edge of the active contacts. A
  squared hinge below 4 cm, ten times steeper outside the support.
  Charged only while no foot swings: a step must carry it out of the
  stance foot.
- `contactMargin` (default 0): stance contacts near lift-off (normal
  force below a tenth of body weight) or near the friction cone (above
  0.7 mu). It hurts: it charges the heel unloading of the ankle
  strategy, halving the push threshold, and worsens the step.
- Metrics: `recovered` (no fall; then, at the end, pitch below
  0.15 rad, contact points below 5 cm/s, centre of mass below 10 cm/s;
  now judged over a window, see the rest window above), the
  minimum margin over quiet stance, and the frozen-plan bump test: the
  committed controls replayed from 0.5 s with a 5 N s torso push
  forward and backward and no re-planning, reporting the peak and
  residual centre-of-mass deviation over 1 s against an unpushed replay.
  Both replays carry the run's `--push` and its committed motor noise
  realisation, so the bump is their only difference.

Seed 5, stand task. Quiet stance keeps the extrapolated centre of mass
10 to 11 cm from the support edge, far above the 4 cm threshold, so the
stand and step results do not change (stand is bitwise identical):

| effort | min margin | knee   | bump growth (fwd/back) | residual |
| ------ | ---------- | ------ | ---------------------- | -------- |
| 0      | 0.112 m    | -0.016 | 8.3 / 8.5              | 2.7 cm   |
| 0.5    | 0.104 m    | -0.195 | 4.0 / 4.0              | 0.8 cm   |
| 1      | 0.106 m    | -0.396 | 3.4 / 3.4              | 0.8 cm   |

Passive robustness comes from effort (gain), not from the margin term;
a relaxed body does not return after a bump. Under a push the margin
term matters: the largest forward push (0.1 s at 1.0 s, effort 0.5)
that ends `recovered` rose from 27.1 to 33.7 N s, and at 30 N s the
search without it staggers (margin -0.39 m, not recovered) while with
it settles (stance foot motion cost 0.38 against 8.0).

### Reaction delay and motor noise

Physiology the model follows: intrinsic stiffness (the PD gains, set by
effort) acts instantly, the automatic postural response, which the
re-planning stands for, starts about 100 ms after a disturbance, and
voluntary decisions about 200 ms (not modelled).

- `--reaction-delay D`: the planner learns of the push exactly at
  onset + D. Rollouts launched earlier never contain it; the window
  that contains onset + D is cut short there, so re-planning starts at
  that instant. Without the option the planner learns at the first
  window start after the onset (0 to 0.1 s late), bitwise as before.
- `--motor-noise S`: torque noise on the committed motion only, with
  standard deviation S times (|torque| + 5 N m), low-pass filtered with
  50 ms, from its own stream. `--noise-seed S` (default 1) seeds it,
  independently of `--seed`, so the seeds of `--seeds N` face the same
  disturbances and the best seed is not the luckiest noise draw. The
  planner never knows the realisation.
- `--robust K [--robust-mode mean|worst]`: each candidate is scored
  over K noise realisations, shared by all candidates of a window; it
  costs K times the rollouts. The cost is the mean or worst; the
  states, end, steps run and fall of the result, as published and
  logged, are realisation 0's. The window commits up to the longest
  realisation's steps.
- The rollout log (since version 7) records the push and these settings.

Seed 5, stand, 2 s (the driver default; stricter than the 3 s table
above, where the same push recovers), 0.1 s torso push forward at 1.0
s, effort 0.5, S = 0.1. Threshold is the largest impulse (N s) that
ends `recovered`, bisected to about 4 %; quiet stance metrics without a
push; wall time per run on 16 threads:

| case                       | threshold | min margin | bump growth | wall  |
| -------------------------- | --------- | ---------- | ----------- | ----- |
| a: delay 0                 | 28.5      | 0.104 m    | 4.04 / 4.04 | 7 s   |
| b: delay 0.1 s             | 19.75     | 0.104 m    | 4.04 / 4.04 | 7 s   |
| c: b + noise               | 19.0      | 0.105 m    | 4.03 / 4.04 | 7 s   |
| d: c + robust 3            | 16.75     | 0.106 m    | 4.03 / 4.04 | 23 s  |
| d at effort 0              | 19.4      | 0.110 m    | 8.36 / 8.60 | 23 s  |
| d at effort 1              | 21.25     | 0.097 m    | 3.39 / 3.39 | 23 s  |

- The 100 ms delay costs about a third of the threshold. Noise at 10 %
  barely moves it. The robust mean did not help on this seed; one seed
  and a cliff-like threshold (b recovers at 19.75, c at 19.0 but not
  19.75) make differences under about 5 % noise.
- Quiet stance is unchanged in strategy: knee -0.20 rad, margin 0.10 m
  and bump growth (measured when the bump replays had no noise) stay at
  the noiseless values; neither the noise nor robust scoring makes the
  search bend the knees more or stand wider.
- Delay 0 is not the old default: a falling rollout shortens its
  window, so windows drift off the 0.1 s grid and the old rule can
  learn of the push later (legacy fails at 28.5 where delay 0
  recovers).

### Toes

Each foot is a rear foot (heel to ball, 73 % of the foot) and a toe
segment hinged at the ball, with contacts at heel, ball and toe tip. The
toe joint is passive: a spring toward 0 (30 N m/rad), damping 0.5 N m
s/rad, limits -20 to +60 degrees, no actuator, so the search's control
vector is unchanged. The toes take a fifth of the foot mass, placed so
the straight foot keeps the old foot's centre of mass and inertia. The
stance, contact-margin and foot-goal terms use the rear-foot contacts
(heel and ball), so the toes bend freely under a stance foot; the
support interval for the margins is still the contacting points' x
extent, so it reaches the toe tip.

Step task, seeds 1 to 8, against the same code without toes (heel errors
in cm, step / close):

| seed | no toes: cost | errors      | toes: cost | errors      |
|------|---------------|-------------|------------|-------------|
| 1    | 4.9           | -1.2 / -0.2 | 4.6        | -0.5 / -0.9 |
| 2    | 1.9           | -0.2 / -0.1 | 7.5        | -1.3 / -0.8 |
| 3    | 26.2 (drag)   | -1.3 / -5.4 | 3.9        | +0.0 / +0.1 |
| 4    | 16.2 (drag)   | +0.0 / -4.1 | 6.9        | -0.1 / -3.0 |
| 5    | 2.1           | -0.1 / -0.0 | 3.4        | -0.2 / -0.7 |
| 6    | 2.4           | -0.1 / -0.1 | 2.9        | -0.0 / -0.8 |
| 7    | 6.2           | -0.0 / -0.1 | 6.1        | -0.1 / -4.2 |
| 8    | 17.8 (drag)   | -0.7 / -2.8 | 4.9        | -0.4 / -0.4 |

- No seed drags the closing heel any more (three did, landing about
  30 cm short and sliding), and the mean cost drops from 9.7 to 5.0.
  The closing heel lands a little short instead: within 1 cm on six
  seeds, 3 and 4 cm short on two.
- The trailing foot rolls: its heel lifts at about 1.2 s with the ball
  down, for 0.3 to 0.9 s, and the toe joint peaks at 0.18 to 0.33 rad
  before toe-off. The heel rises only 2 to 3.5 cm. The leading foot
  lifts off flat.
- Stand at effort 0.5: margin 0.126 m (0.104 without toes), bump growth
  5.1 / 4.8 (4.0): the passive toes give the replayed plan less to push
  against. Forward push with a 0.1 s reaction delay: recovers at 21.25,
  fails at 22.5 N s (19.75 / 20.5 without toes); the body rises onto
  the balls, heels up 2 to 2.6 cm, toes at 0.19 rad.
- A step run takes 31 s instead of 24 s (11 degrees of freedom and six
  contacts instead of 9 and four).

## CPU and GPU

Decision: CPU first.

The search is thousands of independent rollouts of one small system,
which is the workload GPU simulators are built for. The GPU wins only
with large batches, and it has costs here:

- `ase` is OpenGL 3.3 and has no compute shaders. The routes are Vulkan
  compute, or CUDA or OpenCL apart from the renderer.
- Single precision; stiff joints and contact need checking.
- Results are not bit-identical to the CPU. Acceptable, since clips store
  states.
- Physics bugs are much slower to find.

Estimates, not measurements:

| Case                              | Estimate                          |
|-----------------------------------|-----------------------------------|
| Planar biped, one step            | about 1 microsecond               |
| 3D humanoid (35 dof), one step    | 20 to 50 microseconds             |
| 3D, 16 cores                      | 500 to 1500 simulated s per s     |
| 3D, one 5 s clip                  | a few minutes                     |
| 3D, 10 hours of motion            | about 3 weeks on one desktop      |

So one clip at a time works on the CPU in 3D as well. Generating the data
set for the network is where it stops being practical.

Expected order of speed-ups:

1. Threads.
2. SIMD batches on the CPU: several times, and the same data layout a GPU
   needs.
3. The proposal network: 10 to 100 times fewer samples.
4. A GPU port, 5 to 30 times over a 16-core machine, only if data set
   generation still takes weeks.

The choice waits for measured step times from the 3D solver.

## Roadmap

Direction agreed on 2026-12-05. None of it past the planar biped is built.

### End state

Offline, physics and the search stay the data generator. They replace
motion capture as the source and add variables capture cannot vary:
effort, body proportions, load, injury, goals and terrain.

At run time a kinematic pose network is the default: pose history, goal
and character parameters in, the next poses out, no physics. It is
cheaper than a physics controller, cannot fall by mistake, blends with
authored animation and is deterministic. It reacts only within its
training data, slides feet without IK correction, and drifts over long
runs.

Physics runs only where it carries the realism: a hit that sends the
character over a railing, sports, shoving. The switch is animation to
powered ragdoll and back, which needs both sides to share one body
model. The value network flags a state about to lose balance and so
triggers the switch.

One shared network covers one body plan. Size, build, load, injury and
style are inputs; a main character gets a style input or a fine-tuned
copy. Only a different body plan, such as a quadruped, gets its own
network.

### Control and timing

Physics and the PD controllers run at 500 to 1000 Hz. A physics
controller acts at about 30 Hz and outputs joint targets, never torques.
The pose network outputs the next poses at the same rate.

Idle, start, run, turn and stop are one loop with a changing goal: speed
zero at a spot is idle, a path is a run. Foot placement is the network's
choice by default. Optional footstep targets for the next one or two
steps cover stairs, stepping stones and grid cells; a footstep planner
above the network produces them when terrain demands.

### Intermediate networks

Helpers for the search, in priority order:

1. Value. Built; next it goes into the search as a terminal estimate and
   for pruning, and filters the dataset by quality.
2. Proposal. State and goal to targets. Bootstraps data: the search
   polishes the guess instead of inventing motion. One network with a
   skill input, not one per movement, so transitions and balance are
   shared.
3. Learned dynamics. Screens candidates faster than physics; the best
   few are checked in real physics. Errors compound, so it comes last.

### Data

Episodes have to contain transitions: several goals per episode, goals
changed mid-motion, hits during a turn. Clips of single motions give a
network that stutters between them.

Parameter coverage is planned, not random, with samples concentrated
where the network is weakest. Data is the lasting asset: a retrain from
all of it takes hours on a GPU, generating it takes weeks of CPU.

New skills are added by fine-tuning on new data mixed with a share of
the old. The goal encoding is generic (target contacts, root path,
posture parameters) rather than a list of skills, so a new skill needs
data, not a new input layout.

### Scenes, posture and style

Sitting, lying and leaning need full-body contacts (3D stage) and scene
geometry as input: seat height and depth, backrest, armrests, or a local
height map. Goals are contacts ("pelvis on the seat, back on the
backrest"), not poses. Soft furniture is only approximated by soft
contacts.

Any cost term or goal varied during training becomes a slider: upright
or relaxed, spine flex, effort, leg and hand placement, gaze, fatigue.
Combinations far from the training data degrade.

### Cutscenes

Cutscenes are offline, so the search runs directly on the director's
beats with no network: timed contacts, targets and style values, motion
filled in physically between them. Changing a beat reruns a stretch.
Acting, faces and fingers are out of scope; exact poses and timing need
a small kinematic correction or an animator pass.

### Video reference

Monocular 3D pose estimation gives a body trajectory with sliding feet,
depth error and jitter. A cost term that tracks it, with physics
enforcing contact and balance, cleans it up and retargets it to our
body. Fast motion, occlusion, hands and unmodelled objects stay weak.
Video-derived motion can also train a naturalness discriminator, the
answer to the style risk under "Where it may fail".

### Motion description language

A text timeline of beats, contacts, targets and style values, naming
scene objects:

```
character hero  effort 0.3  load backpack(8kg)
at 0.0   idle
at 1.0   walk to chair_1  speed 1.2
by 4.0   sit chair_1  posture relaxed(0.7)  hands on armrests
at 6.5   look at door  head_only
at 8.0   stand  then walk to door  speed 0.9  limp left(0.4)
```

It is the search's goal specification made readable and is worth having
without any language model. A frontier LLM can write it from prose and a
scene's object list. It is good at intent, order and style values and
weak at feasible numbers and 3D reach. So a parser validates it, the
search decides feasibility and reports failures in plain terms ("earliest
feasible 4.6 s"), and the LLM revises. The LLM can also caption generated
motion, which gives text-labelled data for a later text-conditioned
network.

### Input and output space

Decided on 2026-12-05 for the run-time pose network of a humanoid. The
planar biped uses a subset. Other body plans, such as animals, get their
own network with their own skeleton.

Conventions:

- One fixed humanoid skeleton for all characters; proportions are inputs.
- Everything is in the character frame: the root projected to the ground,
  heading removed. Heights are relative to the root.
- Rotations use the 6D representation (two columns of the rotation
  matrix), which is continuous.
- 30 Hz. The network predicts a chunk of 4 to 8 frames; 1 or 2 are
  played before it is asked again.
- Every optional group carries a present flag and is zero when absent.
  Training drops groups at random, so absent means "choose yourself".

Inputs, with rough sizes:

| Group             | Contents                                       | Size |
|-------------------|------------------------------------------------|------|
| Body state        | per body: rotation, position, velocity,        | 330  |
|                   | angular velocity                               |      |
| Root              | height, up vector, linear and angular velocity | 10   |
| Contacts          | heels, balls, toes, pelvis, hands, back        | 10   |
| History           | a few root and foot samples over 0.5 s         | 60   |
| Path goal         | root position and facing at +0.2 to +1.0 s,    | 25   |
|                   | speed, distance to stop                        |      |
| Footsteps (opt.)  | next two: foot, position, heading, time        | 12   |
| Gaze (opt.)       | direction, head only or whole body             | 4    |
| Contact goals     | per body part slot, see below                  | 80   |
| Character         | proportions, mass, load mass and place,        | 30   |
|                   | per-joint strength and range, effort, fatigue  |      |
| Style             | learned vector                                 | 16   |
| Height map        | see below, encoded to 32                       | 180  |
| Proximity sensors | see below                                      | 120  |
| Disturbance (opt.)| body, point, impulse, time since               | 8    |

The environment is three layers, each of fixed size, so new kinds of
objects need data, not a new input layout:

1. Height map: ground heights around the character, forward-biased,
   about 10 cm cells near the feet and 20 cm out to 2 m ahead. A small
   convolutional encoder reduces it to about 32 values. One height per
   cell cannot express overhangs, which is what the sensors are for.
2. Proximity sensors: on about 20 body parts (hands, forearms, feet,
   shins, pelvis, chest, head), the vector to the nearest surface and its
   normal, capped at 0.5 m. Covers walls, table edges, armrests, railings
   and low ceilings without describing objects.
3. Contact goals: one fixed slot per body part that can take a target
   (pelvis, back, hands, feet, head, thighs): present flag, target point,
   surface normal, time until contact, patch size. Sitting is "pelvis on
   this patch, back on that one"; the network never learns what a chair
   is. Fixed slots avoid ordering problems.

Object primitives stay an authoring tool: the description language names
`chair_1` and tooling turns it into the three layers. In training all
three come from the simulator's geometry over procedural scenes (stairs,
slopes, boxes, chairs and couches with random dimensions). In a game they
are raycasts or a heightfield, and one closest-point query per sensor.

Outputs, per frame of the chunk:

| Group                 | Contents                                   | Size |
|-----------------------|--------------------------------------------|------|
| Pose                  | per body rotation, as a change from the    | 130  |
|                       | current frame                              |      |
| Velocities            | per body                                   | 65   |
| Root motion           | forward, sideways, yaw change; height, tilt| 6    |
| Contact probabilities | per contact body, for foot locking         | 10   |

Plus one stability estimate per chunk, the value network as a second
head, used to trigger the physics switch. A physics controller variant
keeps the inputs and outputs joint targets and optional per-joint
stiffness instead.

The episode format has to log what the network will read: goals over
time, character parameters and per-body contacts, not only state rows
and the task name.

### Topology

Decided on 2026-12-05. The main difficulty is that the future has several
valid answers: a turn can start on either foot, a first step can come now
or later. A network trained by plain regression averages them into mushy
poses, sliding feet and hesitation.

| Option                   | Good                      | Bad                |
|--------------------------|---------------------------|--------------------|
| Plain MLP                | simple, fast              | averages answers   |
| Gated mixture of experts | sharp, phase-aware gaits; | deterministic      |
| (PFNN, MANN, DeepPhase)  | proven for games          |                    |
| Conditional VAE          | sampled latent picks one  | drift, needs care  |
|                          | answer; variety           |                    |
| Diffusion, flow matching | best quality              | several passes     |
| Transformer              | history and sets          | heavier, small gain|
| Learned motion matching  | very cheap                | tied to a database |

Chosen: group encoders feeding a gated mixture of experts, with a small
noise input trained the VAE way.

```
height map -- CNN --+
sensors ---- MLP ---+
contacts --- MLP ---+
character, style ---+--> fuse --> gating --> 4 to 8 experts --> chunk
body state, path ---+               ^                           decoder
noise z (8 to 16) --+         learned phase
```

- Each input group has its own small encoder, so a step edge or a seat is
  learned once and a changed group stays local.
- The gating network blends the expert weights by state and a learned
  motion phase, which keeps gait cycles crisp.
- The noise input lets the network commit to one answer and gives
  variety between characters on the same path.
- About 2 to 4 million parameters; estimated 0.1 to 0.3 ms per character
  and chunk on one core, less when characters are batched. Not measured.
- Training feeds the network its own predictions, so it learns to
  correct its own drift. This matters more than the topology.

Order: a plain MLP baseline on the planar biped first, to measure what
each addition buys; then experts and phase; then the noise input.
Diffusion or flow matching is the upgrade if quality falls short. All of
them read the same inputs, so generated data does not depend on the
choice.

### Face and eyes

A layer over the body, not part of the search: facial expression is not
a dynamics problem, so no cost term defines it.

- Head and neck stay in the body network, driven by its gaze input.
- Eyes are procedural first: saccades following the main sequence (peak
  speed and duration against amplitude), eyes leading the head on large
  shifts, the vestibulo-ocular reflex countering head motion from the
  body output, smooth pursuit, drift, and blinks tied to saccades. It
  needs two eye joints and an eyelid value, no face mesh and no data.
- Breathing follows effort and exertion history. It moves chest and
  shoulders, so it is a body network output (not yet in the output
  table).
- Expression is a separate face network: speech audio, emotion, effort,
  pain and gaze events in, weights of a fixed blendshape set (the 52
  ARKit-style shapes) out, about 0.5-2M parameters. Data comes from
  performance capture, shape fitting on video and audio-driven lip sync,
  not from the search. A fixed shape set serves every character, as the
  single skeleton does.

The layers couple both ways. The body gives the face effort, impacts,
fatigue and breathing phase. A game-side attention system picks the gaze
target, which both layers read. Speech can later drive gestures and nods
as a body network input, like style.

Order: procedural eyes with head turns, then breathing, then the face
network for speech and emotion, then its coupling to effort and pain.

### Stages

1. Planar biped: night datasets, value network in the search, recovery
   step, walking to a goal, idle variation, biomechanics checks.
2. MuJoCo 3D humanoid: standing and push recovery in every direction,
   walking and turning, randomised body and load.
3. Proposal network and bootstrapped data; multi-goal episodes.
4. First run-time network, kinematic pose output, steered by velocity,
   heading and effort.
5. Scene contacts (sitting, lying), footstep targets, video reference,
   the description language.

### Characters (exploratory)

Beyond stage 5; recorded so the earlier stages keep the interfaces it
needs.

Body and face come from one parametric model: a fixed topology and
skeleton, with identity shapes (20-50 PCA directions) and the 52
expression shapes added to a template. Joints are regressed from the
shaped mesh. The same parameter vector sets segment lengths, masses and
joint positions of the physics body, so it is the pose network's
character parameters. A first version scripts MakeHuman (MPFB2 in
Blender); later the PCA basis is fitted to samples of it. SMPL-X and
FLAME are the reference models; their licences need checking before use.
Skin, hair, eyes, teeth and textures are separate problems.

Clothing is layered over the body:

- Garments are authored once on the template. Each vertex binds to the
  nearest body point plus a normal offset, so it follows any body shape
  and copies the body's skinning weights. Outer layers bind to inner
  ones with a minimum gap.
- Skin-tight garments are only skinned; loose ones add spring bones;
  free ones (capes, skirts) use cloth simulation on a coarse mesh. A
  per-vertex weight mixes skinned and simulated.
- The body is split into regions. A garment hides the regions it covers
  opaquely, shrinks those under tight edges and keeps those under sheer
  material, which draws as a transparent layer. A mask texture splits
  partly sheer fabric. Replacement parts hide a region and bring their
  own mesh on the same bones.
- Garments carry physical properties into the character parameters:
  mass, load and joint limits (a tight skirt limits stride).

Soft tissue and tight clothing are baked the same way as motion. Offline,
a coupled simulation (tetrahedral soft tissue with stiffness set by the
fat and muscle parameters, cloth with a rest size, two-way contact) runs
over body shapes, garment sizes, poses and motions. Small networks then
predict, as coefficients of PCA bases:

- a static fit from body shape, garment and pose;
- dynamic jiggle from recent bone accelerations;
- fabric strain, which blends wrinkle normal maps and switches authored
  shapes such as button gaps.

Training on a physics energy (stretch, bending, contact, inertia)
instead of stored simulations is the alternative. High strain can feed
a cost term in the search, so tight clothing restrains reach. Damped
jiggle bones are the first step, then the static fit, then dynamics.

## What is new and what is not

Not new: trajectory optimisation for characters, sampling-based control,
distilling a search into a network. No novelty is expected in the solver.

Possibly new: the tooling. A live, inspectable search inside a reactive
UI, with goals and weights editable while it runs. Research setups are
mostly batch scripts.

## Where it may fail

- Own physics not fast or stable enough with stiff joints.
- The evaluation function never yields natural motion without capture
  data.
- Compute: published work ranges from hours to weeks for the network
  stage.
- The policy network does not generalise across goals and attributes.
- 3D balance is much harder than the planar case.

## Not verified

Everything about cost and data volume is from memory of published work,
not measured. Only the planar solver and its sample counts have been
tried; the value network only on smoke data. The step costs and speed-up
factors under "CPU and GPU" are estimates.

## Possible first experiments

Experiment 1 is built, and 2 in part: `animview` plays the best result
and its candidates offline rather than live.

1. Planar biped, about seven bones, own rigid body solver, viewed from
   the side. Goal: stand up and take one step. Rest position plus noise
   as the proposal.
2. Live view: best so far as a source, candidates as a batch, weights as
   signals.
3. Constraints: hurt leg and heavy item on the planar biped.
4. Proposal network trained on the logged rollouts; measure samples
   needed with and without it.
5. Move to 3D.
