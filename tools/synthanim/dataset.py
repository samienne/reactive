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
VERSION = 1
_HEAD = struct.Struct("<4s7I")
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


class Episode:
    """One episode: config and labels dicts, states as rows of floats."""

    def __init__(self):
        self.dofs = 0
        self.contacts = 0
        self.row_size = 0
        self.state_count = 0
        self.window_count = 0
        self.rollout_count = 0
        self.config = {}
        self.labels = {}
        self.states = []
        self.windows = []
        self.rollouts = []


def read_episode(path, header_only=False, rollouts=True):
    """Reads an episode file; header_only skips the arrays, rollouts=False
    the windows and rollout records."""
    with open(path, "rb") as f:
        data = f.read() if not header_only else f.read(
            _HEAD.size + _CONFIG.size + _LABELS.size)
    magic, version, dofs, contacts, states, windows, rollouts, size = \
        _HEAD.unpack_from(data, 0)
    if magic != MAGIC or version != VERSION:
        raise ValueError("%s: not a version %d episode" % (path, VERSION))
    ep = Episode()
    ep.dofs, ep.contacts, ep.row_size = dofs, contacts, size
    ep.state_count, ep.window_count = states, windows
    ep.rollout_count = rollouts
    offset = _HEAD.size
    ep.config = dict(zip(CONFIG_FIELDS, _CONFIG.unpack_from(data, offset)))
    offset += _CONFIG.size
    ep.labels = dict(zip(LABEL_FIELDS, _LABELS.unpack_from(data, offset)))
    offset += _LABELS.size
    if header_only:
        return ep
    row = struct.Struct("<%df" % size)
    for _ in range(states):
        ep.states.append(row.unpack_from(data, offset))
        offset += row.size
    if not rollouts:
        return ep
    for _ in range(windows):
        (step,) = struct.unpack_from("<I", data, offset)
        ep.windows.append((step, row.unpack_from(data, offset + 4)))
        offset += 4 + row.size
    for _ in range(rollouts):
        ep.rollouts.append(_ROLLOUT.unpack_from(data, offset))
        offset += _ROLLOUT.size
    if offset != len(data):
        raise ValueError("%s: %d trailing bytes" % (path, len(data) - offset))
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
    for path in episode_paths(root):
        ep = read_episode(path, header_only=True)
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
