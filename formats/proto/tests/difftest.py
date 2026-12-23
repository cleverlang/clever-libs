#!/usr/bin/env python3
"""The differential test: random valid and malformed messages (tests/gen.py) through Clever's C
(-O2, and under ASan/UBSan), the wasm build, the model (tests/model.py), C++ protobuf, upb and
prost.

    tests/difftest.py --n 60000 --seed 1 [--san] [--wasm F.wasm] [--dump FILE]

Clever must give the model's answer (accepted or not, and the canonical bytes) on every input,
and the references' wherever they agree with each other; where they do not, the encoding
document leaves room or the model decides. Clever must also agree with at least one of them.
"""
import argparse
import os
import random
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import gen  # noqa: E402
import model  # noqa: E402


def fnv(b):
    h = 0xcbf29ce484222325
    for c in b:
        h = ((h ^ c) * 0x100000001b3) & model.M64
    return h


def run(cmd):
    p = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
    if p.returncode != 0:
        sys.stderr.write(p.stderr[-4000:])
        sys.exit(f"{cmd[0]}: exit {p.returncode}")
    return p.stdout.splitlines()


def parse(line):
    return {k: v for k, v in (x.split("=", 1) for x in line.split(" ", 1)[1].split(" "))}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--n", type=int, default=20000)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--san", action="store_true")
    ap.add_argument("--wasm")
    ap.add_argument("--driver", default="out/test/driver")
    ap.add_argument("--cases", help="where to write the cases (default: out/test/cases-SEED.bin)")
    ap.add_argument("--max-fail", type=int, default=5)
    a = ap.parse_args()
    S = model.load_schema()
    r = random.Random(a.seed)
    cases = [gen.case(S, r) for _ in range(a.n)]
    path = os.path.join(ROOT, a.cases or f"out/test/cases-{a.seed}.bin")
    with open(path, "wb") as f:
        for ty, b in cases:
            f.write(struct.pack("<BBBBI", ty, 0, 0, 0, len(b)) + b)
    want = []
    for ty, b in cases:
        c = model.canon(S, gen.TYPES[ty], b)
        want.append(None if c is None else (len(c), f"{fnv(c):016x}"))
    fails, unanimous, acc = 0, 0, sum(w is not None for w in want)

    def check(i, what, got, exp):
        nonlocal fails
        fails += 1
        if fails <= a.max_fail:
            ty, b = cases[i]
            print(f"FAIL case {i} {gen.TYPES[ty]} {what}: {got}, want {exp}\n  {b.hex()[:600]}")

    def key(v):
        n, h = v.split(":")
        return None if int(n) < 0 else (int(n), h)

    for i, line in enumerate(run([a.driver, path])):
        d = parse(line)
        c = key(d["C"])
        if c != want[i]:
            check(i, "Clever", d["C"], want[i])
        if d["K"] != "ok":
            check(i, "checks", d["K"], "ok")
        refs = [key(d[x]) for x in "PUR"]
        if refs[0] == refs[1] == refs[2]:
            unanimous += 1
            if c != refs[0]:
                check(i, "references", d["C"], d["P"])
        elif c not in refs:
            check(i, "no reference agrees", d["C"], [d[x] for x in "PUR"])
    others = [([a.driver + "-san", path, "--no-refs"], "asan/ubsan")] if a.san else []
    if a.wasm:
        others.append((["node", "--no-maglev", "tests/wasm/run.mjs", a.wasm, path], "wasm"))
    for cmd, what in others:
        lines = run(cmd)
        if len(lines) != len(cases):
            sys.exit(f"{what}: {len(lines)} lines of {len(cases)}")
        for i, line in enumerate(lines):
            d = parse(line)
            if key(d["C"]) != want[i] or d.get("K", "ok") != "ok":
                check(i, what, line, want[i])
    if fails:
        sys.exit(f"difftest: {fails} failures")
    print(f"difftest seed {a.seed}: {a.n} cases ({acc} accepted, {a.n - acc} rejected), Clever == model on all"
          + "".join(f", {w}" for _, w in others)
          + f"; the references unanimous on {unanimous} and Clever with them on all of those")


if __name__ == "__main__":
    main()
