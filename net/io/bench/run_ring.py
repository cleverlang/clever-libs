#!/usr/bin/env python3
"""Run from net/io with python3 bench/run_ring.py <baseline-revision>."""

import argparse
import os
from pathlib import Path
import shutil
from statistics import median
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CAP = 4096


def build(source, binary):
    subprocess.run([
        ROOT / "tools/clever.sh", "c", "bench/clever/bench_ring.clvr",
        "--exe", "--llvm", "--cleverlibc", "--platform", "darwin-arm64",
        "--release", "-o", binary,
    ], cwd=source, check=True)


def compare(binaries, size, start):
    reps = max(65536, (32 << 20) // size)
    samples = {binary: [] for binary in binaries}
    for round_id in range(8):  # Discard the warmup pair, alternate execution order.
        for binary in (binaries if round_id % 2 == 0 else reversed(binaries)):
            result = subprocess.check_output(
                [binary, str(size), str(start), str(reps), str(CAP)],
                env=dict(os.environ, CLEVER_THREADS="1"), text=True,
            )
            write, read = map(int, result.split())
            if round_id:
                samples[binary].append((write / reps, read / reps))
    for op, index in (("write", 0), ("read", 1)):
        old, new = (median(pair[index] for pair in samples[b]) for b in binaries)
        print(f"{size:4} {'wrap' if start else 'aligned':7} {op:5} "
              f"{old:9.2f} {new:9.2f} {old / new:7.2f}x")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline")
    args = parser.parse_args()
    (ROOT / "out").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / "out") as tmp:
        base = Path(tmp)
        archive = subprocess.check_output(
            ["git", "archive", args.baseline, "src", "clever.toml"], cwd=ROOT,
        )
        subprocess.run(["tar", "-xf", "-"], input=archive, cwd=base, check=True)
        shutil.copytree(ROOT / "bench/clever", base / "bench/clever")
        binaries = [base / "before", base / "after"]
        build(base, binaries[0])
        build(ROOT, binaries[1])
        print("bytes layout  op    before ns  after ns  speedup")
        for size in (16, 64, 256, 1500, 4096):
            for start in (0, CAP - size // 2):
                compare(binaries, size, start)


if __name__ == "__main__":
    main()
