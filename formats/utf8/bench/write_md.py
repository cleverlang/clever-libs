#!/usr/bin/env python3
"""BENCHMARKS.md from the native and Wasm results; every number and sentence of the notes
is computed from the data (bench/report.py), none written by hand.

    bench/write_md.py NATIVE.json WASM.json > BENCHMARKS.md
"""
import json
import os
import statistics
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import report  # noqa: E402

METHOD = """# Benchmarks

Apple M5 Max (macOS, arm64), {date}. Every win, tie and loss is listed; nothing is left
out. The raw per-round times are in `bench/results/`. To reproduce: `bench/run.sh 15 20`
(native), `bench/wasm/run.sh 15 20` (Wasm), then `bench/write_md.py`.

## Method

- **Native.** `out/dist/clever_utf8.c` is compiled with `clang -O3 -mcpu=native` (Apple clang
  21). simdutf 9.4.0 is built **from its source release with the same clang and flags**,
  and its active kernel is `{impl}`. The Rust crates (simdutf8 0.1.5, base64-simd 0.8.0,
  base64 0.22.1) are built in release mode with fat LTO and `-C target-cpu=native`;
  simdutf8 and base64-simd take their NEON paths. All of them run in one C++ harness
  (`bench/c/bench.cpp`). Every output is checked against Clever's before timing.
- **Rounds.** There are {rounds} paired rounds of about {ms} ms per implementation and
  workload, in an order shuffled each round. The speedup is the median over rounds of
  (baseline ns / Clever ns) measured in the same round; above 1, Clever is faster.
  - **W** (win): speedup ≥ 1.03 and Clever faster in at least 80% of the rounds.
  - **L** (loss): speedup ≤ 0.97 and Clever slower in at least 80% of the rounds.
  - **=** (tie): anything else.
- **GB/s.** Bytes of the workload's text in UTF-8 per second. UTF-16 and UTF-32 inputs are
  the same text, so every row of a corpus has one denominator. Base64 rows use the size of
  the Base64 text.
- **Corpora** (`bench/corpus.py`): synthetic, deterministic, word-structured text per
  script, cut at a character boundary to at most 64 B, 4 KiB, 64 KiB or 1 MiB. Base64
  inputs are random bytes, encoded with the standard padded alphabet. URL-safe Base64 is
  tested but not benchmarked.
- **What each call does.**
  - Every transcoder validates. Clever also checks the output capacity; simdutf's
    `convert_*` functions trust the caller's buffer.
  - Base64 decoding is strict on every side: Clever; simdutf's `base64_to_binary_safe`
    with `last_chunk_handling_options::strict`; base64-simd `STANDARD`; base64
    `STANDARD`.
- **Wasm.** Run under Node {node} with `node --no-maglev`.
  - The reference column is `out/dist/clever_utf8.wasm` (`clever wasm --direct`, SIMD128).
  - `clever-llvm` is Clever's LLVM route (`clever wasm`, `-msimd128`).
  - The Rust crates are built for `wasm32-unknown-unknown` with `+simd128`.
  - simdutf has no Wasm SIMD kernel and is not in the Wasm tables.
  - The `node … (native)` columns are Node's built-ins: native C++, **not Wasm**,
    including the cost of making a JS string or Buffer. They are context.
"""


def notes(rs, base, sizes_big=("65536", "1048576")):
    out = []
    small = [r for r in rs if r["base"] == base and r["size"] == "64"]
    if small:
        w = sum(r["verdict"] == "win" for r in small)
        out.append("- At 64 B Clever wins %d of %d rows against %s." % (w, len(small), base))
    big = [r for r in rs if r["base"] == base and r["size"] in sizes_big]
    for op in dict.fromkeys(r["op"] for r in big):
        b = [r for r in big if r["op"] == op]
        t = {k: sum(r["verdict"] == k for r in b) for k in ("win", "tie", "loss")}
        sp = [r["speedup"] for r in b]
        fast = statistics.median([r["wins"] for r in b])
        out.append("- %s at 64 KiB and 1 MiB: %d wins, %d ties, %d losses; speedups %.2f–%.2fx "
                   "(Clever faster in a median of %d of %d rounds)." % (
                       op, t["win"], t["tie"], t["loss"], min(sp), max(sp), fast, b[0]["rounds"]))
    return "\n".join(out)


def main(argv):
    nat = json.load(open(argv[1]))
    was = json.load(open(argv[2]))
    nr = report.rows(nat)
    wr = report.rows(was)
    print(METHOD.format(date="2026-11-24", impl=nat["simdutf_impl"], rounds=nat["rounds"], ms=int(nat["ms"]),
                        node=was["node"]))
    print("## Native: tally\n")
    sys.stdout.flush()
    subprocess.run([sys.executable, "-I", os.path.join(os.path.dirname(__file__), "report.py"), argv[1], "--summary"])
    for base in dict.fromkeys(r["base"] for r in nr):
        print("\n### Against %s\n" % base)
        print(notes(nr, base))
        print()
        print(report.matrix(argv[1], base))
    print("\n## WebAssembly: tally\n")
    real = [b for b in dict.fromkeys(r["base"] for r in wr) if "(wasm)" in b]
    t = {k: sum(r["verdict"] == k for r in wr if r["base"] in real) for k in ("win", "tie", "loss")}
    print("Against the Wasm baselines only (%s): **%d wins, %d ties, %d losses**. The tally below also "
          "counts Clever's LLVM route and Node's native built-ins.\n" % (", ".join(real), t["win"], t["tie"], t["loss"]))
    sys.stdout.flush()
    subprocess.run([sys.executable, "-I", os.path.join(os.path.dirname(__file__), "report.py"), argv[2], "--summary"])
    for base in dict.fromkeys(r["base"] for r in wr):
        print("\n### Against %s\n" % base)
        print(notes(wr, base))
        print()
        print(report.matrix(argv[2], base))
    print("\n## Native: every row")
    sys.stdout.flush()
    subprocess.run([sys.executable, "-I", os.path.join(os.path.dirname(__file__), "report.py"), argv[1]])
    print("\n## WebAssembly: every row")
    sys.stdout.flush()
    subprocess.run([sys.executable, "-I", os.path.join(os.path.dirname(__file__), "report.py"), argv[2]])


if __name__ == "__main__":
    main(sys.argv)
