#!/usr/bin/env python3
"""BENCHMARKS.md's tables from a bench/run.py result.

  bench/report.py bench/results/FILE.json

For each row: GB/s per library (bytes / median time), and Clever's time over each other
library's (below 1: Clever is faster). Within 5% is a tie. Every row is printed, wins and
losses alike, with a count at the end.
"""
import json
import sys

TIE = 0.05
LIBS = ["simdjson", "yyjson", "serde_json", "sonic-rs"]


def main(argv):
    r = json.load(open(argv[1]))
    out = []
    p = out.append
    p("Run of %s, load average %.1f at the start and %.1f at the end, simdjson's `%s`"
      " kernel, %d rounds per row, compiler %s." % (r["date"], r["load_start"], r["load_end"],
                                                    r["simdjson_impl"], r["rounds"], r["compiler"]))
    p("")
    tally = {lib: [0, 0, 0] for lib in LIBS}
    for op in ["parse", "validate", "minify", "roundtrip"]:
        rows = [x for x in r["rows"] if x["op"] == op]
        if not rows:
            continue
        libs = [l for l in LIBS if l in rows[0]["ns"]]
        p("### %s" % op)
        p("")
        p("| file | bytes | " + " | ".join(["Clever GB/s"] + ["%s GB/s" % l for l in libs])
          + " | " + " | ".join("vs %s" % l for l in libs) + " |")
        p("|" + "---|" * (2 + 1 + 2 * len(libs)))
        for x in rows:
            c = x["ns"]["clever"]
            cells = ["`%s`" % x["file"], "{:,}".format(x["bytes"]), "%.2f" % x["gbps"]["clever"]]
            cells += ["%.2f" % x["gbps"][l] for l in libs]
            for l in libs:
                ratio = c / x["ns"][l]
                k = 0 if ratio < 1 - TIE else (2 if ratio > 1 + TIE else 1)
                tally[l][k] += 1
                cells.append(("**%.2f**" if k == 0 else "%.2f") % ratio)
            p("| " + " | ".join(cells) + " |")
        p("")
    p("Clever's time over the other library's; **bold**: Clever faster by more than 5%; within"
      " 5%: a tie.")
    p("")
    p("| against | Clever faster | tie | Clever slower |")
    p("|---|---|---|---|")
    for l in LIBS:
        w, t, s = tally[l]
        p("| %s | %d | %d | %d |" % (l, w, t, s))
    print("\n".join(out))


if __name__ == "__main__":
    main(sys.argv)
