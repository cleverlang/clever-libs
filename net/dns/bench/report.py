#!/usr/bin/env python3
"""BENCHMARKS.md's tables from out/bench/results.jsonl (bench/bench.c's output): per
operation and input, each implementation's median ns per operation over the rounds, its
spread (min..max), and Clever's ratio against it. Ratios are the other side's time over Clever's (above 1: Clever faster), for both Clever rows
where the operation has them (clever+expand: parse, then every owner and RDATA expanded,
the closer to a library that builds owned records). A ratio is "win" when Clever is faster by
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
        ex = by.get((op, inp, "clever+expand"))
        em = statistics.median(ex) if ex else None
        out.append("| implementation | median ns | spread | clever vs it | clever+expand vs it |")
        out.append("|---|---:|---:|---|---|")
        order = ["clever", "clever+expand", "hickory", "ldns", "knot", "c-ares"]
        for im in sorted(impls, key=lambda x: order.index(x) if x in order else 99):
            v = by[(op, inp, im)]
            m = statistics.median(v)
            spread = "%.0f..%.0f" % (min(v), max(v))
            def judge(ref, rm, label):
                ratio = m / rm
                # noise: half the relative spread of both sides
                noise = 0.5 * ((max(v) - min(v)) / m + (max(ref) - min(ref)) / rm)
                kind = "win" if ratio > 1 + noise else "loss" if ratio < 1 - noise else "tie"
                tally[(label, kind)] += 1
                return "%.2fx (%s)" % (ratio, kind)
            if im in ("clever", "clever+expand"):
                v1 = v2 = ""
            else:
                v1 = judge(base, cm, "clever")
                v2 = judge(ex, em, "clever+expand") if ex else ""
            out.append("| %s | %.1f | %s | %s | %s |" % (im, m, spread, v1, v2))
    print("\n".join(out))
    for label in ("clever+expand", "clever"):
        print("\nTally, `%s` against each other implementation and input: %d wins, %d ties, %d losses" %
              (label, tally[(label, "win")], tally[(label, "tie")], tally[(label, "loss")]))


if __name__ == "__main__":
    main()
