"""Unattended, resumable batch of synthanimsearch episodes (stdlib only).

    python -I tools/synthanim/batch.py CONFIG.json --out DIR [--exe PATH]

Each episode gets DIR/episodes/NNNNNN/ with the recorded episode.saep
and, once finished, done.json. Episode conditions depend only on the
base seed and the index, so a killed run restarts where it stopped:
finished episodes are skipped and an unfinished one is redone. An
episode that times out, exits non-zero or writes an unreadable record gets
failed.json and is skipped too; delete it to retry. The first start copies
the search executable to DIR/bin and every later start uses that copy, so
a dataset never mixes binaries. A restart must keep every config key but
the OPERATIONAL ones, which do not change any episode's record.
"""

import argparse
import csv
import datetime
import hashlib
import json
import os
import random
import shutil
import struct
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dataset  # noqa: E402

DEFAULTS = {
    "episodes": 100,
    "time_budget_hours": 0.0,
    "base_seed": 1,
    "task": "stand",
    "duration": 3.0,
    "impulse": [6.3, 33.6],
    "backward_fraction": 0.5,
    "onset": [0.6, 1.4],
    "push_duration": [0.1, 0.1],
    "push_body": 0,
    "effort": [0.0, 1.0],
    "reaction_delay": 0.1,
    "motor_noise": 0.1,
    "robust": 1,
    "samples": 128,
    "iterations": 16,
    "threads": 16,
    "full_log_fraction": 0.02,
    "full_log_first_failures": 5,
    "min_free_gb": 50.0,
    "episode_timeout_s": 600.0,
    "weights": {},
}

OPERATIONAL = {
    "episodes", "time_budget_hours", "threads", "full_log_fraction",
    "full_log_first_failures", "min_free_gb", "episode_timeout_s",
}

SUMMARY_FIELDS = [
    "index", "seed", "direction", "impulse", "push_force", "push_time",
    "push_duration", "push_body", "effort", "reaction_delay",
    "motor_noise", "robust", "samples", "recovered", "fell", "fall_time",
    "min_margin", "final_pitch", "states", "rollouts", "bytes", "full_log",
    "wall_s",
]


def episode_conditions(config, index):
    """Conditions of episode index; a pure function of seed and index."""
    rng = random.Random("%d:%d" % (config["base_seed"], index))
    impulse = rng.uniform(*config["impulse"])
    backward = rng.random() < config["backward_fraction"]
    duration = rng.uniform(*config["push_duration"])
    return {
        "index": index,
        "seed": config["base_seed"] * 1000003 + index,
        "direction": "backward" if backward else "forward",
        "impulse": impulse,
        "push_force": (-impulse if backward else impulse) / duration,
        "push_time": rng.uniform(*config["onset"]),
        "push_duration": duration,
        "push_body": config["push_body"],
        "effort": rng.uniform(*config["effort"]),
        "reaction_delay": config["reaction_delay"],
        "motor_noise": config["motor_noise"],
        "robust": config["robust"],
        "samples": config["samples"],
        "sampled_full_log": rng.random() < config["full_log_fraction"],
    }


def search_args(config, cond, folder, full):
    args = [
        "--task", config["task"],
        "--duration", repr(config["duration"]),
        "--threads", str(config["threads"]),
        "--seed", str(cond["seed"]),
        "--samples", str(cond["samples"]),
        "--iterations", str(config["iterations"]),
        "--effort", "%.6f" % cond["effort"],
        "--push", "%.6f,%.6f,%.6f,%d" % (cond["push_time"],
                                         cond["push_duration"],
                                         cond["push_force"],
                                         cond["push_body"]),
        "--reaction-delay", repr(cond["reaction_delay"]),
        "--motor-noise", repr(cond["motor_noise"]),
        "--noise-seed", str(cond["seed"]),
        "--robust", str(cond["robust"]),
        "--quiet",
        "--record", os.path.join(folder, "episode.saep"),
    ]
    for name, value in sorted(config["weights"].items()):
        args += ["--weight", "%s=%r" % (name, value)]
    if full:
        args += ["--log", os.path.join(folder, "rollouts.rlog"),
                 "--out", os.path.join(folder, "episode.traj")]
    return args


class Runner:
    def __init__(self, config, out, exe):
        self.config = config
        self.out = out
        self.episodes = os.path.join(out, "episodes")
        os.makedirs(self.episodes, exist_ok=True)
        self.progress = open(os.path.join(out, "progress.log"), "a")
        self.exe = self._pin_exe(exe)

    def log(self, message):
        stamp = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
        line = "%s %s" % (stamp, message)
        print(line, flush=True)
        self.progress.write(line + "\n")
        self.progress.flush()

    def _pin_exe(self, exe):
        pinned = os.path.join(self.out, "bin", "synthanimsearch.exe")
        if not os.path.exists(pinned):
            if not exe or not os.path.exists(exe):
                sys.exit("no pinned executable in %s; pass --exe" % self.out)
            os.makedirs(os.path.dirname(pinned), exist_ok=True)
            shutil.copy2(exe, pinned + ".tmp")
            os.replace(pinned + ".tmp", pinned)
            with open(pinned, "rb") as f:
                digest = hashlib.sha256(f.read()).hexdigest()
            with open(os.path.join(self.out, "run.json"), "w") as f:
                json.dump({"source": os.path.abspath(exe), "sha256": digest,
                           "config": self.config}, f, indent=2)
        with open(os.path.join(self.out, "run.json")) as f:
            pinned_config = json.load(f)["config"]
        pinned_config.setdefault("weights", {})
        keys = (set(pinned_config) | set(self.config)) - OPERATIONAL
        differ = sorted(k for k in keys
                        if pinned_config.get(k) != self.config.get(k))
        if differ:
            sys.exit("config differs from %s/run.json: %s"
                     % (self.out, ", ".join(differ)))
        return pinned

    def done_records(self):
        records = []
        for name in sorted(os.listdir(self.episodes)):
            path = os.path.join(self.episodes, name, "done.json")
            if os.path.exists(path):
                with open(path) as f:
                    records.append(json.load(f))
        return records

    def failed_indices(self):
        return {int(name) for name in os.listdir(self.episodes)
                if os.path.exists(os.path.join(self.episodes, name,
                                               "failed.json"))}

    def record_failure(self, cond, error):
        folder = os.path.join(self.episodes, "%06d" % cond["index"])
        os.makedirs(folder, exist_ok=True)
        with open(os.path.join(folder, "failed.json"), "w") as f:
            json.dump({"index": cond["index"], "error": str(error)}, f,
                      indent=1)

    def write_summary(self, records):
        path = os.path.join(self.out, "summary.csv")
        with open(path + ".tmp", "w", newline="") as f:
            writer = csv.DictWriter(f, SUMMARY_FIELDS,
                                    extrasaction="ignore")
            writer.writeheader()
            for record in records:
                writer.writerow(record)
        os.replace(path + ".tmp", path)

    def run_search(self, cond, folder, full):
        """None on success, else what went wrong."""
        args = [self.exe] + search_args(self.config, cond, folder, full)
        timeout = self.config["episode_timeout_s"] or None
        with open(os.path.join(folder, "stdout.txt"), "w") as stdout:
            try:
                status = subprocess.run(args,
                                        stdout=stdout,
                                        stderr=subprocess.STDOUT,
                                        timeout=timeout).returncode
            except subprocess.TimeoutExpired:
                return "synthanimsearch timed out after %.0f s" % timeout
        if status != 0:
            return "synthanimsearch exit %d" % status
        return None

    def run_episode(self, cond, failures):
        folder = os.path.join(self.episodes, "%06d" % cond["index"])
        if os.path.isdir(folder):
            shutil.rmtree(folder)
        os.makedirs(folder)
        full = cond["sampled_full_log"]
        start = time.monotonic()
        problem = self.run_search(cond, folder, full)
        wall = time.monotonic() - start
        if problem:
            raise RuntimeError("episode %d: %s" % (cond["index"], problem))
        path = os.path.join(folder, "episode.saep")
        ep = dataset.read_episode(path, header_only=True)
        if (not full and not ep.labels["recovered"]
                and failures < self.config["full_log_first_failures"]):
            full = self.rerun_full(cond, folder, ep)
        size = sum(os.path.getsize(os.path.join(folder, n))
                   for n in os.listdir(folder))
        record = dict(cond)
        record.update(ep.labels)
        record.update({"states": ep.state_count,
                       "rollouts": ep.rollout_count, "bytes": size,
                       "full_log": int(full), "wall_s": round(wall, 2)})
        with open(os.path.join(folder, "done.json.tmp"), "w") as f:
            json.dump(record, f, indent=1)
        os.replace(os.path.join(folder, "done.json.tmp"),
                   os.path.join(folder, "done.json"))
        return record

    def rerun_full(self, cond, folder, ep):
        """Reruns with the full log; on failure keeps the first record."""
        path = os.path.join(folder, "episode.saep")
        first = path + ".first"
        os.replace(path, first)
        problem = self.run_search(cond, folder, True)
        if not problem:
            try:
                again = dataset.read_episode(path, header_only=True)
                if again.labels != ep.labels:
                    problem = "rerun changed the labels"
            except (OSError, ValueError, struct.error) as error:
                problem = str(error)
        if not problem:
            os.remove(first)
            return True
        self.log("episode %d: full-log rerun failed: %s"
                 % (cond["index"], problem))
        for name in ("rollouts.rlog", "episode.traj"):
            if os.path.exists(os.path.join(folder, name)):
                os.remove(os.path.join(folder, name))
        os.replace(first, path)
        return False

    def run(self):
        config = self.config
        records = self.done_records()
        done = {r["index"] for r in records}
        failed = self.failed_indices() - done
        failures = sum(1 for r in records
                       if not r["recovered"] and r["full_log"])
        self.write_summary(records)
        budget = config["time_budget_hours"] * 3600.0
        limit = config["episodes"] or sys.maxsize
        started = time.monotonic()
        ran = 0
        errors = 0
        self.log("start: %d done, %d failed, exe %s"
                 % (len(done), len(failed), self.exe))
        index = 0
        while index < limit:
            if index in done or index in failed:
                index += 1
                continue
            if budget > 0 and time.monotonic() - started > budget:
                self.log("stop: time budget reached")
                break
            free = shutil.disk_usage(self.out).free / 1e9
            if free < config["min_free_gb"]:
                self.log("stop: %.1f GB free, below %.0f GB"
                         % (free, config["min_free_gb"]))
                break
            cond = episode_conditions(config, index)
            try:
                record = self.run_episode(cond, failures)
            except (RuntimeError, ValueError, struct.error) as error:
                self.record_failure(cond, error)
                errors += 1
                self.log("error: %s" % error)
            except OSError as error:
                errors += 1
                self.log("error: %s" % error)
                if errors >= 3:
                    self.log("stop: three errors in a row")
                    break
                index += 1
                continue
            errors = 0
            if not record["recovered"] and record["full_log"]:
                failures += 1
            records.append(record)
            self.write_summary(records)
            ran += 1
            elapsed = time.monotonic() - started
            rate = sum(r["recovered"] for r in records) / len(records)
            self.log("episode %d %s %.1f Ns effort %.2f: %s in %.1f s; "
                     "%d done, %.0f/h, %.0f%% recovered"
                     % (index, cond["direction"], cond["impulse"],
                        cond["effort"],
                        "recovered" if record["recovered"]
                        else ("fell" if record["fell"] else "not at rest"),
                        record["wall_s"], len(records),
                        3600.0 * ran / elapsed, 100.0 * rate))
            index += 1
        else:
            self.log("stop: %d episodes done" % len(records))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("config", help="JSON config; see DEFAULTS")
    parser.add_argument("--out", required=True, help="dataset directory")
    parser.add_argument("--exe", help="synthanimsearch to pin on first start")
    parser.add_argument("--list", type=int, metavar="N",
                        help="print the first N episode conditions and exit")
    args = parser.parse_args()
    config = dict(DEFAULTS)
    with open(args.config) as f:
        loaded = json.load(f)
    unknown = set(loaded) - set(DEFAULTS)
    if unknown:
        sys.exit("unknown config keys: %s" % ", ".join(sorted(unknown)))
    config.update(loaded)
    if args.list:
        for i in range(args.list):
            print(json.dumps(episode_conditions(config, i)))
        return
    Runner(config, args.out, args.exe).run()


if __name__ == "__main__":
    main()
