#!/usr/bin/env python3
"""A summary of a raw log (bench/cpp/bench.cpp's CSV): medians, and the median of the paired
ratios Clever / other (below 1: Clever is faster) with the rounds Clever won.
    bench/report.py LOG [--md]"""
import statistics as st
import sys
from collections import OrderedDict


def load(path):
    rows = OrderedDict()
    for line in open(path):
        p = line.strip().split(",")
        if len(p) != 6 or p[0] == "row" or line.startswith("#"):
            continue
        rows.setdefault(p[0], {"bytes": int(p[1]), "impl": OrderedDict()})["impl"].setdefault(p[2], {})[int(p[3])] = float(p[5])
    return rows


def verdict(r):
    return "win" if r < 0.95 else "loss" if r > 1.05 else "tie"


def summarize(rows):
    out = []
    for name, d in rows.items():
        c = d["impl"]["clever"]
        for impl, v in d["impl"].items():
            if impl == "clever":
                continue
            rs = [c[k] / v[k] for k in c if k in v]
            r = st.median(rs)
            out.append((name, d["bytes"], impl, st.median(c.values()), st.median(v.values()), r, sum(x < 1 for x in rs), len(rs), verdict(r)))
    return out


if __name__ == "__main__":
    for n, b, i, c, o, r, w, t, v in summarize(load(sys.argv[1])):
        print(f"{n:30} {b:6} {i:10} clever {c:11.1f} other {o:11.1f}  ratio {r:5.2f}  won {w}/{t}  {v}")
