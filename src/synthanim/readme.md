# synthanim

`synthanim` synthesises motion for a planar articulated figure by searching
for it. A deterministic rigid-body simulator steps a 9-body human biped
(torso, and per side thigh, shin, rear foot and toes) over a floor with
optional boxes. A sampling search then looks for joint-target splines
whose simulated motion scores well against a goal: stand upright, keep the
centre of mass over the feet, or step one foot to a target and bring the
other beside it.

The pieces, in the order a caller meets them:

- a `Model` (built by `makeHumanBiped`) and a `Terrain`;
- `step`, which advances a `State` by one time step under PD joint targets;
- a `ControlSpline` of joint targets and `rollout`, which simulates and scores
  one spline against a `Goal` and `CostWeights`;
- `Search`, which runs many rollouts on a `RolloutPool` and commits the best
  motion window by window; `RolloutLog` records every rollout so that any of
  them can be regenerated exactly, unless it was scored over several motor
  noise realisations (robust evaluation).

Results are bitwise reproducible: the same inputs give the same states on any
thread count.

The library depends only on Eigen and the standard library. The console app
`synthanimsearch` (in `src/synthanimsearch/`) runs the stand and step tasks
and writes the committed motion as a text trajectory. The step task ends
with a closing step unless `--no-close` is given, and then charges the
figure to come to rest over its feet (`--weight settle=0` turns that
off); `--seeds N` keeps the best of several seeds and `--duration T`
overrides the task's length.

See `AGENTS.md` for the simulation scheme, the file formats and the traps.
