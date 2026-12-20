#!/usr/bin/env python3
"""The benchmark: clever-json against simdjson, yyjson, serde_json and sonic-rs.

  bench/run.py [--rounds 11] [--files twitter,canada,...] [--ops parse,...] [--out FILE]
               [--cbench PATH] [--label TEXT]

--cbench times another build of bench/c/bench.cpp (BENCHMARKS.md's Round 1 row: the same
bench linked against the C of an earlier commit, re-timed in the same session).

Each sample is a fresh process that times ITERS calls (about 40 ms of work, calibrated once
per row); the order of the libraries rotates every round; round 0 is warmup and is
discarded; a row's time is each library's median. Clever, simdjson and yyjson run in
bench/c/bench.cpp (clang -O3 -mcpu=native, every one built from source); serde_json and
sonic-rs in bench/rust (cargo --release, lto, -C target-cpu=native, serde_json's default
features). Run it under the host lock (tools/heavy.sh); the load average is recorded.

What each op is per library: bench/c/bench.cpp's header and BENCHMARKS.md.
"""
import argparse
import json
import os
import statistics
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA = os.path.join(ROOT, "deps", "simdjson-data", "jsonexamples")
C = os.path.join(ROOT, "out", "bench", "bench")
RS = os.path.join(ROOT, "out", "ref", "rsjson-bench")
LIBS = {
    "parse": ["clever", "simdjson", "yyjson", "serde_json", "sonic-rs"],
    "validate": ["clever", "simdjson", "yyjson", "serde_json", "sonic-rs"],
    "minify": ["clever", "simdjson"],
    "roundtrip": ["clever", "simdjson", "yyjson", "serde_json", "sonic-rs"],
}


def sample(lib, op, path, iters):
    if lib in ("serde_json", "sonic-rs"):
        cmd = [RS, "time", op, lib, path, str(iters)]
    else:
        cmd = [C, "time", lib, op, path, str(iters)]
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode != 0:
        raise SystemExit("FAIL: %s: %s" % (" ".join(cmd), p.stderr.strip()))
    return float(p.stdout.split()[0])


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--rounds", type=int, default=11)
    ap.add_argument("--files", default="twitter,citm_catalog,canada,gsoc-2018,github_events,twitterescaped")
    ap.add_argument("--ops", default="parse,validate,minify,roundtrip")
    ap.add_argument("--out", default=os.path.join(ROOT, "bench", "results", "latest.json"))
    ap.add_argument("--cbench", default=None)
    ap.add_argument("--label", default="")
    a = ap.parse_args(argv)
    global C
    if a.cbench:
        C = os.path.abspath(a.cbench)
    t0 = time.time()
    rows = []
    load0 = os.getloadavg()[0]
    for f in a.files.split(","):
        path = os.path.join(DATA, f + ".json")
        size = os.path.getsize(path)
        for op in a.ops.split(","):
            libs = LIBS[op]
            iters = {}
            for lib in libs:
                ns = sample(lib, op, path, 3)
                iters[lib] = max(3, int(40e6 / ns))
            times = {lib: [] for lib in libs}
            for r in range(a.rounds + 1):
                order = libs[r % len(libs):] + libs[:r % len(libs)]
                for lib in order:
                    ns = sample(lib, op, path, iters[lib])
                    if r > 0:
                        times[lib].append(ns)
            med = {lib: statistics.median(v) for lib, v in times.items()}
            row = {"file": f, "bytes": size, "op": op, "load": os.getloadavg()[0],
                   "ns": med, "gbps": {lib: size / ns for lib, ns in med.items()},
                   "samples": times}
            rows.append(row)
            print("%-15s %-9s %s  (load %.1f)" % (f, op, "  ".join(
                "%s %.2f" % (lib, size / med[lib]) for lib in libs), row["load"]), flush=True)
    info = subprocess.run([C, "info"], capture_output=True, text=True).stdout.strip()
    res = {"date": time.strftime("%F %T"), "load_start": load0, "load_end": os.getloadavg()[0],
           "simdjson_impl": info, "rounds": a.rounds, "seconds": time.time() - t0,
           "compiler": open(os.path.join(ROOT, "deps", "clever", "COMMIT")).read().strip(),
           "label": a.label, "cbench": os.path.relpath(C, ROOT),
           "rows": rows}
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    json.dump(res, open(a.out, "w"), indent=1)
    print("wrote %s (%.0f s)" % (a.out, time.time() - t0))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
