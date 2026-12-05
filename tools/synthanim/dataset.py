"""Loader and statistics for synthanim episode datasets (stdlib only).

An episode file (.saep) is written by `synthanimsearch --record`; its
layout is documented in src/synthanim/include/synthanim/episode.h.

    python -I tools/synthanim/dataset.py DATASET_DIR
"""

import argparse
import csv
import math
import os
import struct
import sys

MAGIC = b"SAEP"
_START = struct.Struct("<4sI")
# After the version: dofs, contacts, state, window and rollout counts,
# row size; version 2 adds feet, actuated, goal and drive row sizes.
# Version 3 has the layout of version 2 and the windowed recovered label.
_HEAD = {1: struct.Struct("<6I"), 2: struct.Struct("<10I"),
         3: struct.Struct("<10I")}
_PARAMETER_HEAD = struct.Struct("<2I")
_CONFIG = struct.Struct("<QfIfffiffIIIffI")
_LABELS = struct.Struct("<IIfff")
_ROLLOUT = struct.Struct("<IHHIIff")
CONFIG_FIELDS = (
    "seed", "effort", "has_push", "push_time", "push_duration",
    "push_force", "push_body", "reaction_delay", "motor_noise",
    "samples", "iterations", "robust", "duration", "state_interval",
    "log_version",
)
LABEL_FIELDS = ("recovered", "fell", "fall_time", "min_margin",
                "final_pitch")
# Leading fields of parameter block version 1; per body length and mass,
# then per joint strength, kp, kd, rest, min and max angle follow.
PARAMETER_FIELDS = ("height", "mass", "gravity", "effort", "kp_scale",
                    "kd_scale", "body_count", "joint_count")


def noise_seed(parameters):
    """The motor noise seed of parameter block version 2, else None.

    It follows the per joint fields as four 16-bit pieces, least
    significant first."""
    if len(parameters) < 8:
        return None
    at = 8 + 2 * int(parameters[6]) + 6 * int(parameters[7])
    if len(parameters) < at + 4:
        return None
    return sum(int(parameters[at + i]) << (16 * i) for i in range(4))


def goal_size(feet):
    """Goal row: stand height, swing foot, per foot present, dx, time to."""
    return 2 + 3 * feet


def drive_size(actuated):
    """Drive row: PD target per actuated joint, then stiffness scale."""
    return actuated + 1


class Episode:
    """One episode: config and labels dicts, states as rows of floats.

    goals and drives hold one row per state, window_goals and
    window_drives one per window; all are empty in a version 1 file, as
    is parameters (the character block). noise_seed is None when the
    block predates it."""

    def __init__(self):
        self.version = 0
        self.dofs = 0
        self.contacts = 0
        self.feet = 0
        self.actuated = 0
        self.row_size = 0
        self.goal_size = 0
        self.drive_size = 0
        self.state_count = 0
        self.window_count = 0
        self.rollout_count = 0
        self.config = {}
        self.labels = {}
        self.parameter_version = 0
        self.parameters = ()
        self.noise_seed = None
        self.states = []
        self.goals = []
        self.drives = []
        self.windows = []
        self.window_goals = []
        self.window_drives = []
        self.rollouts = []


def _take(f, fmt, path):
    data = f.read(fmt.size)
    if len(data) != fmt.size:
        raise ValueError("%s: short file" % path)
    return fmt.unpack(data)


def read_episode(path, header_only=False, rollouts=True):
    """Reads a version 1 to 3 episode file; header_only skips the arrays,
    rollouts=False the windows and rollout records."""
    ep = Episode()
    with open(path, "rb") as f:
        magic, ep.version = _take(f, _START, path)
        if magic != MAGIC or ep.version not in _HEAD:
            raise ValueError("%s: not a version 1 to 3 episode" % path)
        head = _take(f, _HEAD[ep.version], path)
        (ep.dofs, ep.contacts, ep.state_count, ep.window_count,
         ep.rollout_count, ep.row_size) = head[:6]
        if ep.version >= 2:
            ep.feet, ep.actuated, ep.goal_size, ep.drive_size = head[6:]
            if (ep.goal_size != goal_size(ep.feet)
                    or ep.drive_size != drive_size(ep.actuated)):
                raise ValueError("%s: inconsistent row sizes" % path)
        ep.config = dict(zip(CONFIG_FIELDS, _take(f, _CONFIG, path)))
        ep.labels = dict(zip(LABEL_FIELDS, _take(f, _LABELS, path)))
        if ep.version >= 2:
            ep.parameter_version, count = _take(f, _PARAMETER_HEAD, path)
            ep.parameters = _take(f, struct.Struct("<%df" % count), path)
            ep.noise_seed = noise_seed(ep.parameters)
        if header_only:
            return ep
        data = f.read()
    offset = 0
    row = struct.Struct("<%df" % ep.row_size)
    goal = struct.Struct("<%df" % ep.goal_size)
    drive = struct.Struct("<%df" % ep.drive_size)
    full = row.size + goal.size + drive.size
    if ep.state_count * full + ep.window_count * (4 + full) \
            + ep.rollout_count * _ROLLOUT.size != len(data):
        raise ValueError("%s: size does not match the header" % path)
    for _ in range(ep.state_count):
        ep.states.append(row.unpack_from(data, offset))
        offset += row.size
        if ep.version >= 2:
            ep.goals.append(goal.unpack_from(data, offset))
            ep.drives.append(drive.unpack_from(data, offset + goal.size))
            offset += goal.size + drive.size
    if not rollouts:
        return ep
    for _ in range(ep.window_count):
        (step,) = struct.unpack_from("<I", data, offset)
        ep.windows.append((step, row.unpack_from(data, offset + 4)))
        offset += 4 + row.size
        if ep.version >= 2:
            ep.window_goals.append(goal.unpack_from(data, offset))
            ep.window_drives.append(drive.unpack_from(data,
                                                      offset + goal.size))
            offset += goal.size + drive.size
    for _ in range(ep.rollout_count):
        ep.rollouts.append(_ROLLOUT.unpack_from(data, offset))
        offset += _ROLLOUT.size
    return ep


def episode_paths(root):
    """Episode files of finished episodes under root, in index order."""
    base = os.path.join(root, "episodes")
    if not os.path.isdir(base):
        return []
    paths = []
    for name in sorted(os.listdir(base)):
        folder = os.path.join(base, name)
        if os.path.exists(os.path.join(folder, "done.json")):
            paths.append(os.path.join(folder, "episode.saep"))
    return paths


def _rate(rows):
    if not rows:
        return "    -   "
    ok = sum(int(r["recovered"]) for r in rows)
    return "%3.0f%% %3d" % (100.0 * ok / len(rows), len(rows))


def _bins(lo, hi, n):
    step = (hi - lo) / n
    return [(lo + i * step, lo + (i + 1) * step) for i in range(n)]


def _threshold(rows, edges):
    """Impulse where recovery first drops below 50%, interpolated."""
    prev = None
    for lo, hi in edges:
        sel = [r for r in rows if lo <= r["impulse"] < hi]
        if not sel:
            continue
        rate = sum(int(r["recovered"]) for r in sel) / len(sel)
        mid = 0.5 * (lo + hi)
        if rate < 0.5:
            if prev is None:
                return "<%.1f" % mid
            pmid, prate = prev
            t = (prate - 0.5) / (prate - rate) if prate != rate else 0.5
            return "%.1f" % (pmid + t * (mid - pmid))
        prev = (mid, rate)
    return ">%.1f" % edges[-1][1] if prev else "-"


class _V2Stats:
    """Ranges of the version 2 goal, drive and parameter fields."""

    def __init__(self):
        self.rows = 0
        self.goal_rows = 0
        self.targets = [math.inf, -math.inf]
        self.stiffness = [math.inf, -math.inf]
        self.heights = set()

    def add(self, ep):
        self.rows += len(ep.drives)
        if ep.parameters:
            self.heights.add(round(ep.parameters[0], 3))
        for goal, drive in zip(ep.goals, ep.drives):
            if any(goal[2 + 3 * f] for f in range(ep.feet)):
                self.goal_rows += 1
            if drive[:-1]:
                self.targets[0] = min(self.targets[0], min(drive[:-1]))
                self.targets[1] = max(self.targets[1], max(drive[:-1]))
            self.stiffness[0] = min(self.stiffness[0], drive[-1])
            self.stiffness[1] = max(self.stiffness[1], drive[-1])

    def line(self):
        if not self.rows:
            return "no goal or drive rows"
        return ("v2 rows %d: foot goal %.0f%%, PD targets %.2f to %.2f "
                "rad, stiffness scale %.2f to %.2f, heights %s"
                % (self.rows, 100.0 * self.goal_rows / self.rows,
                   self.targets[0], self.targets[1], self.stiffness[0],
                   self.stiffness[1],
                   " ".join("%g" % h for h in sorted(self.heights))))


def stats(root, out=sys.stdout):
    summary = os.path.join(root, "summary.csv")
    with open(summary, newline="") as f:
        rows = list(csv.DictReader(f))
    for r in rows:
        r["impulse"] = abs(float(r["impulse"]))
        r["effort"] = float(r["effort"])
    n = len(rows)
    rec = sum(int(r["recovered"]) for r in rows)
    fell = sum(int(r["fell"]) for r in rows)
    states = rollouts = size = 0
    versions = {}
    v2 = _V2Stats()
    for path in episode_paths(root):
        ep = read_episode(path, header_only=True)
        if ep.version >= 2:
            v2.add(read_episode(path, rollouts=False))
        versions[ep.version] = versions.get(ep.version, 0) + 1
        states += ep.state_count
        rollouts += ep.rollout_count
        size += os.path.getsize(path)
    wall = sum(float(r["wall_s"]) for r in rows)
    print("episodes %d, recovered %d (%.0f%%), fell %d, neither %d"
          % (n, rec, 100.0 * rec / max(n, 1), fell, n - rec - fell),
          file=out)
    print("states %d, rollout records %d, episode files %.1f MB, "
          "search wall %.0f s (%.1f s/episode)"
          % (states, rollouts, size / 1e6, wall, wall / max(n, 1)),
          file=out)
    print("formats %s; %s" % (", ".join(
        "v%d %d" % item for item in sorted(versions.items())) or "-",
        v2.line()), file=out)
    print("\nrecovery by direction:", file=out)
    for name in ("forward", "backward"):
        print("  %-8s %s" % (name, _rate(
            [r for r in rows if r["direction"] == name])), file=out)
    print("\nrecovery by effort:", file=out)
    effort_bins = _bins(0.0, 1.0 + 1e-9, 5)
    for lo, hi in effort_bins:
        print("  %.1f-%.1f  %s" % (lo, min(hi, 1.0), _rate(
            [r for r in rows if lo <= r["effort"] < hi])), file=out)
    if not rows:
        return
    lo = min(r["impulse"] for r in rows)
    hi = max(r["impulse"] for r in rows) + 1e-9
    edges = _bins(lo, hi, 6)
    print("\nrecovery by impulse (N s) and effort, then the 50% "
          "threshold:", file=out)
    for name in ("forward", "backward"):
        sub = [r for r in rows if r["direction"] == name]
        print("  %s" % name, file=out)
        print("    effort  " + " ".join(
            "%8.1f" % (0.5 * (a + b)) for a, b in edges) + "  thresh",
            file=out)
        for elo, ehi in effort_bins:
            cell = [r for r in sub if elo <= r["effort"] < ehi]
            print("    %.1f-%.1f " % (elo, min(ehi, 1.0)) + " ".join(
                _rate([r for r in cell if a <= r["impulse"] < b])
                for a, b in edges) + "  " + _threshold(cell, edges),
                file=out)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("root", help="dataset directory (batch.py --out)")
    stats(parser.parse_args().root)


if __name__ == "__main__":
    main()
