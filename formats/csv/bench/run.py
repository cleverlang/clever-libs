#!/usr/bin/env python3
"""Builds and runs the benchmarks and prints the tables of BENCHMARKS.md.

    python3 bench/generate.py
    python3 bench/run.py [--reps 5] [--rounds 3] [--only WORKLOAD[,..]] [--out FILE]
    python3 bench/run.py --report FILE

Each cell is `rounds` processes of `reps` timed repetitions; the implementations take turns
within a round, so that load from elsewhere falls on all of them. Run nothing else meanwhile.

The operations, and what each implementation does for them:

  parse      the whole input into a table. clever: parseWith, a copy of the input and one offset
             a field. rust: a Vec of ByteRecord. python: a list of lists of str
  owned      clever: parseOwned, without the copy
  parallel   clever: parseParallel (owned_parallel: parseOwnedParallel)
  strings    rust: a Vec of StringRecord, which checks UTF-8
  slices     parse, then the length of every field without a copy
  fields     parse, then a copy of every field (rust: Vec<Vec<Vec<u8>>>)
  read       record by record into one Record, the length of every field
  reader     the same with a copy of every field
  chunks     clever: read, with the input in pieces of 64 KiB through ChunkReader
  validate   the checks alone. rust: reads into one ByteRecord
  index      clever: csvIndex into a buffer that is there already; rust-core: csv-core's
             read_record, likewise
  serialize  the parsed table with the options it was read with (CR LF, comma)
  convert    the parsed table to tabs and LF
  quote_all  the parsed table with every field between quotes
  rows       rows held as nested buffers (rust: Vec<Vec<Vec<u8>>>)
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
PARALLEL = HERE / "parallel" / "build" / "parallel"
RUST = HERE / "rust" / "target" / "release" / "bench_rust"

READ = ["parse", "slices", "fields", "read", "reader", "validate"]
WRITE = ["serialize", "convert", "quote_all", "rows"]
ONLY_CLEVER = ["owned", "parallel", "owned_parallel", "chunks", "index", "index_parallel"]
CELLS = ([("clever", m) for m in READ + WRITE + ONLY_CLEVER] +
         [("rust", m) for m in READ + WRITE + ["strings", "core"]] +
         [("simd-csv", m) for m in ("read", "parse", "serialize", "convert")] +
         [("python", m) for m in ("parse", "serialize")])
MALFORMED = [("clever", "parse"), ("clever", "validate"), ("rust", "parse"), ("rust", "validate")]
WORKLOADS = [("small", CELLS, 5000), ("large", CELLS, 1), ("wide", CELLS, 1), ("long", CELLS, 1),
             ("quoted", CELLS, 1), ("unicode", CELLS, 1), ("narrow", CELLS, 1),
             ("malformed_late", MALFORMED, 1)]
SCALING = [(f"linear_{n:02}", [("clever", "parse"), ("clever", "validate")], 1)
           for n in (1, 2, 4, 8, 16, 32, 64)]
# Which of the others a mode of clever is held against.
AGAINST = {"owned": ["rust parse"], "parallel": ["rust parse"], "owned_parallel": ["rust parse"],
           "chunks": ["rust read"], "index": ["rust core"], "index_parallel": ["rust core"]}


def sh(*cmd, cwd=None):
    return subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, check=True).stdout.strip()


def command(impl, mode, reps, inner, path):
    if impl == "clever":
        return [str(PARALLEL if "parallel" in mode else CLEVER), mode, str(reps), str(inner)]
    if impl == "python":
        return [sys.executable, str(HERE / "bench_python.py"), mode, str(reps), str(inner), str(path)]
    return [str(RUST), ("simd_" if impl == "simd-csv" else "") + mode, str(reps), str(inner), str(path)]


def run(cmd, path):
    with open(path, "rb") as stdin:
        p = subprocess.run(cmd, stdin=stdin, capture_output=True, text=True, timeout=900)
    if p.returncode != 0:
        raise SystemExit(f"{cmd} on {path}: exit {p.returncode}: {p.stderr[-500:]}")
    return p.stdout.split("\n")[:-1]


def measure(args):
    for program in ("bench", "parallel"):
        sh(os.environ.get("CLEVER_BIN", "clever"), "build", "--no-lock", "--release", "-o", "build",
           cwd=HERE / program)
    sh("cargo", "build", "--release", cwd=HERE / "rust")
    result = {
        "date": time.strftime("%Y-%m-%d %H:%M"),
        "machine": sh("sysctl", "-n", "machdep.cpu.brand_string") if sys.platform == "darwin"
        else platform.processor(),
        "cores": os.cpu_count(),
        "os": platform.platform(),
        "clever": sh(os.environ.get("CLEVER_BIN", "clever"), "--version"),
        "rustc": sh("rustc", "--version"),
        "python": platform.python_version(),
        "reps": args.reps,
        "rounds": args.rounds,
        "load_before": os.getloadavg(),
        "workloads": {},
    }
    for name, cells, inner in WORKLOADS + SCALING:
        if args.only and name not in args.only.split(","):
            continue
        path = DATA / f"{name}.csv"
        entry = {"bytes": path.stat().st_size, "inner": inner, "check": {}, "ns": {}}
        for impl in ("clever", "rust"):
            entry["check"][impl] = run(command(impl, "check", 0, 0, path), path)[0].strip()
        if not name.startswith("malformed") and len(set(entry["check"].values())) != 1:
            raise SystemExit(f"{name}: the implementations read different things: {entry['check']}")
        for turn in range(args.rounds):
            for impl, mode in cells:
                # python is many times slower: one round, for the scale
                if impl == "python" and turn > 0:
                    continue
                n = max(1, inner // 20) if impl == "python" and inner > 1 else inner
                reps = 2 if impl == "python" else args.reps
                lines = run(command(impl, mode, reps, n, path), path)
                assert lines[-1].startswith("sink"), lines
                entry["ns"].setdefault(f"{impl} {mode}", []).extend(int(x) / n for x in lines[:-1])
        result["workloads"][name] = entry
        print(f"measured {name}", file=sys.stderr)
    result["load_after"] = os.getloadavg()
    return result


def report(result):
    losses = []
    for name, entry in result["workloads"].items():
        size, ns = entry["bytes"], entry["ns"]
        mid = {k: statistics.median(v) for k, v in ns.items()}
        micro = size < 100_000
        unit, scale = ("µs", 1e3) if micro else ("ms", 1e6)
        others = [("csv 1.4.0", "rust"), ("simd-csv", "simd-csv"), ("Python", "python")]
        others = [o for o in others if any(k.startswith(o[1]) for k in mid)]
        print(f"\n### {name}\n\n{size:,} bytes. Median {unit}, and GB/s of input for clever-csv.\n")
        print("| operation | " + " | ".join(["clever-csv", "GB/s", *(o[0] for o in others), "against csv"]) + " |")
        print("|---|" + "---:|" * (len(others) + 3))
        for key, t in mid.items():
            impl, mode = key.split()
            if impl != "clever":
                continue
            row = [f"{t / scale:.2f}", f"{size / t:.1f}"]
            for _, other in others:
                x = mid.get(f"{other} {mode}")
                row.append(f"{x / scale:.2f}" if x else "")
                if x and x < t:
                    losses.append(f"{name} {mode}: {other} {x / scale:.2f} {unit}, clever {t / scale:.2f}")
            base = [mid[k] for k in AGAINST.get(mode, [f"rust {mode}"]) if k in mid]
            row.append(f"{base[0] / t:.1f}×" if base else "")
            print(f"| {mode} | " + " | ".join(row) + " |")
        for key in ("rust strings", "rust core"):
            if key in mid:
                print(f"| ({key.replace('rust ', 'csv ').replace('csv core', 'csv-core')}) | | | "
                      f"{mid[key] / scale:.2f} |" + " |" * len(others))
        print("\nRead: `" + entry["check"]["clever"] + "`")
    print(f"\n{len(losses)} cells in which another implementation is faster")
    for x in losses:
        print("  " + x)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--reps", type=int, default=5)
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--only")
    parser.add_argument("--out")
    parser.add_argument("--report")
    args = parser.parse_args()
    if args.report:
        result = json.loads(Path(args.report).read_text())
    else:
        result = measure(args)
        if args.out:
            Path(args.out).write_text(json.dumps(result, indent=1) + "\n")
    print({k: v for k, v in result.items() if k != "workloads"})
    report(result)


if __name__ == "__main__":
    main()
