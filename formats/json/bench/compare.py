#!/usr/bin/env python3
"""BENCHMARKS.md's round-to-round tables from two bench/run.py results of one session.

  bench/compare.py bench/results/OLD.json bench/results/NEW.json [OLD_ROUND NEW_ROUND]

(the round numbers default to 1 and 2)

For each row: Clever's GB/s in both, Round 2's time over Round 1's (below 1: faster now),
and Clever's time over simdjson's and yyjson's in both runs (each run's own reference
timings, so the references' drift between the runs shows too). Within 5% is a tie. Then the
win/tie/loss counts of both runs against every library.
"""
import json
import sys

TIE = 0.05
LIBS = ["simdjson", "yyjson", "serde_json", "sonic-rs"]


def tally(r):
    t = {lib: [0, 0, 0] for lib in LIBS}
    for x in r["rows"]:
        for lib in LIBS:
            if lib not in x["ns"]:
                continue
            ratio = x["ns"]["clever"] / x["ns"][lib]
            t[lib][0 if ratio < 1 - TIE else (2 if ratio > 1 + TIE else 1)] += 1
    return t


def main(argv):
    a = json.load(open(argv[1]))
    b = json.load(open(argv[2]))
    ra, rb = (argv[3], argv[4]) if len(argv) > 4 else ("1", "2")
    rows_a = {(x["file"], x["op"]): x for x in a["rows"]}
    out = []
    p = out.append
    p("Round %s (`%s`) and Round %s (`%s`), timed one after the other: load average %.1f to"
      " %.1f and %.1f to %.1f." % (ra, a.get("label") or a.get("cbench"), rb, b.get("label") or b.get("cbench"),
                                    a["load_start"], a["load_end"], b["load_start"], b["load_end"]))
    p("")
    p(("| file | op | Round {a} GB/s | Round {b} GB/s | R{b} / R{a} time | vs simdjson R{a} | vs simdjson R{b}"
       " | vs yyjson R{a} | vs yyjson R{b} |").format(a=ra, b=rb))
    p("|---|---|---|---|---|---|---|---|---|")
    for op in ["parse", "validate", "minify", "roundtrip"]:
        for x in b["rows"]:
            if x["op"] != op:
                continue
            y = rows_a[(x["file"], op)]
            c1, c2 = y["ns"]["clever"], x["ns"]["clever"]
            ch = c2 / c1
            cells = ["`%s`" % x["file"], op, "%.2f" % y["gbps"]["clever"], "%.2f" % x["gbps"]["clever"],
                     ("**%.2f**" if ch < 1 - TIE else "%.2f") % ch]
            for lib in ["simdjson", "yyjson"]:
                for r in (y, x):
                    cells.append("%.2f" % (r["ns"]["clever"] / r["ns"][lib]) if lib in r["ns"] else "")
            # columns: simdjson R1, simdjson R2, yyjson R1, yyjson R2
            p("| " + " | ".join(cells) + " |")
    p("")
    ta, tb = tally(a), tally(b)
    p("| against | Round %s faster / tie / slower | Round %s faster / tie / slower |" % (ra, rb))
    p("|---|---|---|")
    for lib in LIBS:
        p("| %s | %d / %d / %d | %d / %d / %d |" % ((lib,) + tuple(ta[lib]) + tuple(tb[lib])))
    print("\n".join(out))


if __name__ == "__main__":
    main(sys.argv)
