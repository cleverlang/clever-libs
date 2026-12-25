#!/usr/bin/env python3
"""Builds and runs the benchmarks and writes raw numbers to bench/raw/.

    python3 bench/generate.py
    python3 bench/run.py [--reps 5] [--rounds 3] [--out results.json] [--before BENCH]

Each cell is `rounds` processes of `reps` timed repetitions each; the implementations take
turns within a round, so that load from elsewhere on the machine falls on all of them. Run
nothing else at the same time. --report only prints the tables of an earlier run.

--before names the CleverLang bench program built from an earlier commit (the commits named in
BENCHMARKS.md are those of github.com/shrirajpawar4/clever-csv). It takes its turn
with the others in every round, so that a change is measured under the same conditions.
"""

import argparse
import json
import os
import platform
import statistics
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
DATA = HERE / "data"
CLEVER = HERE / "bench" / "build" / "bench"
RUST = HERE / "rust" / "target" / "release" / "bench_rust"

# (implementation, mode)
PARSE = [("clever", "parse"), ("rust", "parse"), ("python", "parse")]
ALL = PARSE + [("rust", "fields"), ("clever", "reader"), ("rust", "reader"),
               ("clever", "validate"), ("rust", "validate"),
               ("clever", "serialize"), ("rust", "serialize"), ("python", "serialize")]
MALFORMED = PARSE + [("clever", "validate")]
WORKLOADS = [("small", ALL, 10000), ("large", ALL, 1), ("wide", ALL, 1), ("long", ALL, 1),
             ("quoted", ALL, 1), ("unicode", ALL, 1), ("malformed_late", MALFORMED, 1),
             ("malformed_early", MALFORMED, 1000)] + [
    (f"linear_{n:02}", PARSE + [("clever", "validate")], 1) for n in (1, 2, 4, 8, 16, 32, 64)]


def sh(*cmd, cwd=None):
    return subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, check=True).stdout.strip()


def command(impl, mode, reps, inner, path, before=None):
    if impl == "before":
        return [before, mode, str(reps), str(inner)]
    if impl == "clever":
        return [str(CLEVER), mode, str(reps), str(inner)]
    head = [str(RUST)] if impl == "rust" else [sys.executable, str(HERE / "bench_python.py")]
    return head + [mode, str(reps), str(inner), str(path)]


def run(cmd, path):
    with open(path, "rb") as stdin:
        p = subprocess.run(cmd, stdin=stdin, capture_output=True, text=True, timeout=900)
    if p.returncode != 0:
        raise SystemExit(f"{cmd} on {path}: exit {p.returncode}: {p.stderr[-500:]}")
    return p.stdout.split("\n")[:-1]


def measure(args):
    env = os.environ
    env["PATH"] = f"{Path.home()}/.clever/bin:{Path.home()}/.elan/bin:" + env["PATH"]
    sh("clever", "build", "--no-lock", "--release", "-o", "build", cwd=HERE / "bench")
    sh("cargo", "build", "--release", cwd=HERE / "rust")
    result = {
        "date": time.strftime("%Y-%m-%d %H:%M"),
        "machine": sh("sysctl", "-n", "machdep.cpu.brand_string") if sys.platform == "darwin"
        else platform.processor(),
        "os": platform.platform(),
        "clever": sh("clever", "--version"),
        "rustc": sh("rustc", "--version"),
        "python": platform.python_version(),
        "reps": args.reps,
        "rounds": args.rounds,
        "load_before": os.getloadavg(),
        "workloads": {},
    }
    for name, cells, inner in WORKLOADS:
        path = DATA / f"{name}.csv"
        entry = {"bytes": path.stat().st_size, "inner": inner, "check": {}, "ns": {}}
        impls = ("clever", "rust", "python") + (("before",) if args.before else ())
        for impl in impls:
            entry["check"][impl] = run(command(impl, "check", 0, 0, path, args.before), path)[0]
        if args.before:
            cells = cells + [("before", mode) for impl, mode in cells if impl == "clever"]
        for _ in range(args.rounds):
            for impl, mode in cells:
                lines = run(command(impl, mode, args.reps, inner, path, args.before), path)
                assert lines[-1].startswith("sink"), lines
                entry["ns"].setdefault(f"{impl} {mode}", []).extend(int(x) for x in lines[:-1])
        entry["load_after"] = os.getloadavg()
        result["workloads"][name] = entry
        print(f"measured {name}", file=sys.stderr)
    result["load_after"] = os.getloadavg()
    return result


def report(result):
    """The tables of BENCHMARKS.md, in Markdown."""
    for name, entry in result["workloads"].items():
        size, inner = entry["bytes"], entry["inner"]
        print(f"\n### {name}\n\n{size} bytes, {inner} operation(s) per sample.\n")
        for impl, line in entry["check"].items():
            print(f"- check, {impl}: `{line.strip()}`")
        print("\n| implementation | mode | median ms/op | min | max | MB/s at median |")
        print("|---|---|---|---|---|---|")
        for key, samples in entry["ns"].items():
            impl, mode = key.split()
            ms = [s / inner / 1e6 for s in samples]
            mid = statistics.median(ms)
            digits = 5 if mid < 0.1 else 2
            # A parser that stops at the second record does not read the file, and a time
            # under the clock's microsecond has no rate.
            rate = "-" if name == "malformed_early" or mid == 0 else f"{size / 1e3 / mid:.0f}"
            print(f"| {impl} | {mode} | {mid:.{digits}f} | {min(ms):.{digits}f} | "
                  f"{max(ms):.{digits}f} | {rate} |")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--reps", type=int, default=5)
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--out", default="results.json")
    parser.add_argument("--report", action="store_true")
    parser.add_argument("--before")
    args = parser.parse_args()
    path = HERE / "raw" / args.out
    if not args.report:
        result = measure(args)
        path.parent.mkdir(exist_ok=True)
        path.write_text(json.dumps(result, indent=1) + "\n")
    report(json.loads(path.read_text()))


if __name__ == "__main__":
    main()
