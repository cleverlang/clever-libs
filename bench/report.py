#!/usr/bin/env python3
"""BENCHMARKS.md's tables from out/bench/results.jsonl (bench/bench.c's output): per
operation and input, each implementation's median ns per operation over the rounds, its
spread (min..max), and Clever's ratio against it. A ratio is "win" when Clever is faster by
more than both spreads' half-widths would allow, "loss" when slower by as much, else "tie".

    bench/report.py out/bench/results.jsonl [--md]
"""
import json
import statistics
import sys
from collections import defaultdict


def main():
    rows = [json.loads(l) for l in open(sys.argv[1]) if l.strip()]
    by = defaultdict(list)
    for r in rows:
        by[(r["op"], r["input"], r["impl"])].append(r["ns"])
    keys = sorted({(o, i) for o, i, _ in by}, key=lambda k: (["parse", "parse+encode", "verify"].index(k[0]), k[1]))
    out = []
    tally = defaultdict(int)
    for op, inp in keys:
        impls = [im for (o, i, im) in by if o == op and i == inp]
        base = by.get((op, inp, "clever"))
        if not base:
            continue
        cm = statistics.median(base)
        out.append("\n**%s, %s** (median of %d rounds; ns per operation, min..max)\n" % (op, inp, len(base)))
        out.append("| implementation | median ns | spread | Clever vs it |")
        out.append("|---|---:|---:|---|")
        order = ["clever", "clever+expand", "hickory", "ldns", "knot", "c-ares"]
        for im in sorted(impls, key=lambda x: order.index(x) if x in order else 99):
            v = by[(op, inp, im)]
            m = statistics.median(v)
            spread = "%.0f..%.0f" % (min(v), max(v))
            if im in ("clever", "clever+expand"):
                verdict = ""
            else:
                ratio = m / cm
                # noise: half the relative spread of both sides
                noise = 0.5 * ((max(v) - min(v)) / m + (max(base) - min(base)) / cm)
                kind = "win" if ratio > 1 + noise else "loss" if ratio < 1 - noise else "tie"
                tally[kind] += 1
                verdict = "%.2fx (%s)" % (ratio, kind)
            out.append("| %s | %.1f | %s | %s |" % (im, m, spread, verdict))
    print("\n".join(out))
    print("\nTally (Clever's `clever` row against each other implementation): %d wins, %d ties, %d losses" %
          (tally["win"], tally["tie"], tally["loss"]))


if __name__ == "__main__":
    main()
