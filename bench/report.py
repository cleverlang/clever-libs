#!/usr/bin/env python3
"""BENCHMARKS.md tables from bench/run.sh's JSON (and bench/wasm/run.sh's).

For each workload and baseline: Clever's and the baseline's median GB/s (input bytes; for
UTF-16/UTF-32 input, the bytes of the same text in UTF-8, so every row of a corpus has the
same denominator), the median over rounds of the per-round speedup (baseline ns / Clever
ns, paired: both measured in the same round), the rounds Clever was faster, and a verdict:
  win   speedup >= 1.03 and Clever faster in at least 80% of the rounds
  loss  speedup <= 0.97 and Clever slower in at least 80% of the rounds
  tie   otherwise

    bench/report.py RESULTS.json [--md] [--summary]
"""
import json
import statistics
import sys


def verdict(speed, wins, rounds):
    if speed >= 1.03 and wins >= 0.8 * rounds:
        return "win"
    if speed <= 0.97 and (rounds - wins) >= 0.8 * rounds:
        return "loss"
    return "tie"


SIZE = {"64": "64 B", "4096": "4 KiB", "65536": "64 KiB", "1048576": "1 MiB"}


def rows(data):
    out = []
    for w in data["works"]:
        ns = w["ns"]
        c = ns["clever"]
        for base, b in ns.items():
            if base == "clever":
                continue
            ratios = [bt / ct for bt, ct in zip(b, c)]
            wins = sum(1 for r in ratios if r > 1)
            sp = statistics.median(ratios)
            corpus, size = w["file"].rsplit("-", 1)
            out.append({
                "op": w["op"], "corpus": corpus, "size": size, "base": base,
                "clever_gbps": w["bytes"] / statistics.median(c), "base_gbps": w["bytes"] / statistics.median(b),
                "speedup": sp, "wins": wins, "rounds": len(ratios), "verdict": verdict(sp, wins, len(ratios)),
            })
    return out


def main(argv):
    data = json.load(open(argv[1]))
    rs = rows(data)
    if "--summary" in argv:
        tally = {}
        for r in rs:
            t = tally.setdefault((r["op"], r["base"]), {"win": 0, "tie": 0, "loss": 0})
            t[r["verdict"]] += 1
        print("| workload | vs | win | tie | loss |\n|---|---|---|---|---|")
        for (op, base), t in tally.items():
            print("| %s | %s | %d | %d | %d |" % (op, base, t["win"], t["tie"], t["loss"]))
        tot = {k: sum(t[k] for t in tally.values()) for k in ("win", "tie", "loss")}
        print("| **all** | | **%d** | **%d** | **%d** |" % (tot["win"], tot["tie"], tot["loss"]))
        return 0
    cur = None
    for r in rs:
        key = (r["op"], r["base"])
        if key != cur:
            cur = key
            print("\n#### %s: Clever vs %s\n" % key)
            print("| corpus | size | Clever GB/s | %s GB/s | speedup | Clever faster | verdict |" % r["base"])
            print("|---|---|---:|---:|---:|---:|---|")
        print("| %s | %s | %.2f | %.2f | %.2fx | %d/%d | %s |" % (
            r["corpus"], SIZE.get(r["size"], r["size"]), r["clever_gbps"], r["base_gbps"], r["speedup"],
            r["wins"], r["rounds"], "**win**" if r["verdict"] == "win" else r["verdict"]))
    return 0


def matrix(path, base, sizes=("64", "4096", "65536", "1048576")):
    """Markdown: speedup and verdict of every op x corpus x size against one baseline."""
    rs = [r for r in rows(json.load(open(path))) if r["base"] == base]
    ops = list(dict.fromkeys(r["op"] for r in rs))
    out = ["| workload | corpus | " + " | ".join(SIZE[s] for s in sizes) + " |",
           "|---|---|" + "---:|" * len(sizes)]
    for op in ops:
        for corpus in dict.fromkeys(r["corpus"] for r in rs if r["op"] == op):
            cells = []
            for s in sizes:
                m = [r for r in rs if r["op"] == op and r["corpus"] == corpus and r["size"] == s]
                cells.append("%.2fx %s" % (m[0]["speedup"], {"win": "W", "tie": "=", "loss": "L"}[m[0]["verdict"]]) if m else "")
            out.append("| %s | %s | %s |" % (op, corpus, " | ".join(cells)))
    return "\n".join(out)


if __name__ == "__main__":
    sys.exit(main(sys.argv))

