#!/usr/bin/env python3
"""Races programs with the command line of the Blood suite's `proto` harness.

    race.py [--rounds R] [--rows A,B] NAME=PROGRAM ... --data DIR

Clever's programs and C++ protobuf's (bench.c, bench.cpp; NAME starts with `clever` or `cpp`) take the encoded file where the others build
the batch themselves. The time of one iteration is (t(hi) - t(lo)) / (hi - lo), t the CPU time
of a whole process, so the set-up is not counted. The programs alternate, in an order that
rotates every round; the table has the least of the rounds and their median in brackets: far
apart, something else was running, and the row says nothing. Outputs of `decode` are compared.
"""
import os, resource, statistics, subprocess, sys

ROWS = {  # row: (Clever's mode, file, the others' arguments, lo, hi)
    "decode": ("decode", "tel.pb", ["decode", "@"], 1, 5),
    "decode-fresh": ("decode-fresh", "tel.pb", ["decode", "@"], 1, 5),
    "encode": ("encode", "tel.pb", ["encode", "50000"], 1, 9),
    "encode-fresh": ("encode-fresh", "tel.pb", ["encode-fresh", "50000"], 1, 9),
    "parse": ("parse", "tel.pb", None, 1, 7),  # bench.c and bench.cpp only
    "parse-long": ("parse", "long.pb", None, 1, 7),
    "roundtrip": ("roundtrip", "tel.pb", ["roundtrip", "@"], 1, 5),
    "decode-long": ("decode", "long.pb", ["decode", "@"], 1, 5),
    "encode-long": ("encode", "long.pb", ["encode-long", "20000"], 1, 9),
}


def run(cmd):
    a = resource.getrusage(resource.RUSAGE_CHILDREN)
    out = subprocess.run(cmd, capture_output=True, text=True)
    b = resource.getrusage(resource.RUSAGE_CHILDREN)
    if out.returncode:
        sys.exit(f"{cmd}: {out.stderr}")
    return b.ru_utime + b.ru_stime - a.ru_utime - a.ru_stime, out.stdout


def main():
    av = sys.argv[1:]
    opt = lambda k, d: av[av.index(k) + 1] if k in av else d
    rounds, data = int(opt("--rounds", "5")), opt("--data", "data")
    rows = opt("--rows", ",".join(ROWS)).split(",")
    progs = [x.split("=", 1) for x in av if "=" in x]
    print("ms per iteration; " + ", ".join(n for n, _ in progs))
    for row in rows:
        mode, f, other, lo, hi = ROWS[row]
        path = os.path.join(data, f)
        if other is None and not all(n.startswith(("clever", "cpp")) for n, _ in progs):
            continue
        ts, sums = {n: [] for n, _ in progs}, {}
        for r in range(rounds):
            for n, p in progs[r % len(progs):] + progs[:r % len(progs)]:
                base = [p, "decode-reuse" if n == "cpp-reuse" and mode.startswith("decode") else mode, path] if n.startswith(("clever", "cpp")) else [p] + [path if x == "@" else x for x in other]
                t0, _ = run(base + [str(lo)])
                t1, out = run(base + [str(hi)])
                ts[n].append((t1 - t0) / (hi - lo) * 1e3)
                if "checksum=" in out and row != "roundtrip" and not row.startswith("parse"):
                    sums[n] = out.split("checksum=")[1].split()[0]
        if len(set(sums.values())) > 1:
            sys.exit(f"{row}: the checksums differ: {sums}")
        mb = os.path.getsize(path) / 1e6
        print(f"{row:12s} " + "  ".join(f"{n} {min(v):.2f} [{statistics.median(v):.2f}] {mb / min(v):.2f} GB/s |" for n, v in ts.items()), flush=True)


main()
