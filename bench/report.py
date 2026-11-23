#!/usr/bin/env python3
"""BENCHMARKS.md's tables from bench/run.sh's output.

    python3 -I bench/report.py NATIVE.txt WASM.txt

NATIVE.txt (bench/c/bench.c, every mode): per workload and input the median MB/s of each
implementation and the medians of the per-round time ratios other / Clever. A ratio
above 1.05 is a Clever win, below 0.95 a loss, in between a tie. WASM.txt
(bench/wasm/bench.mjs): per workload the median MB/s of the LLVM route and of `clever
wasm --direct`, and the median ratio LLVM time / direct time (above 1: direct faster).
Prints Markdown: one table per kind of workload, a tally per reference, the wasm table.
"""
import collections
import re
import sys

# (the input's name ends in its size; a long workload label leaves one space before it)
FILE = r"(?P<file>\S+-(?:64k|1m|4m|16m))"
LINE = re.compile(r"^(?P<what>.*?)\s+" + FILE + r"\s+clever\s+(?P<clever>\d+)\s+(?P<rest>.*?)\s+MB/s \| (?P<ratios>.*)$")
WASM = re.compile(r"^(?P<what>.*?)\s+" + FILE + r"\s+llvm\s+(?P<llvm>\d+)\s+direct\s+(?P<direct>\d+)\s+MB/s \| llvm/direct (?P<r>[\d.]+)")
REFS = ["liblz4", "lz4_flex", "lz4_flex-unsafe"]


def verdict(r):
    return "win" if r > 1.05 else "loss" if r < 0.95 else "tie"


def size_key(f):
    order = {"64k": 0, "1m": 1, "4m": 2, "16m": 3}
    kind, _, size = f.rpartition("-")
    return (order.get(size, 9), kind)


def native(path):
    rows = []
    for line in open(path):
        m = LINE.match(line.rstrip("\n"))
        if not m:
            continue
        speeds = dict(zip(m["rest"].split()[0::2], (int(x) for x in m["rest"].split()[1::2])))
        ratios = {}
        for name, val in re.findall(r"(\S+)/clever ([\d.]+)", m["ratios"]):
            ratios[name] = float(val)
        extra = m["ratios"].split("  ", 1)[1].strip() if "  " in m["ratios"] else ""
        rows.append((m["what"].strip(), m["file"], int(m["clever"]), speeds, ratios, extra))
    return rows


def main():
    rows = native(sys.argv[1])
    tally = {r: collections.Counter() for r in REFS}
    groups = collections.OrderedDict()
    for row in rows:
        groups.setdefault(row[0], []).append(row)
    out = []
    for what, rs in groups.items():
        refs = [r for r in REFS if any(r in x[4] for x in rs)]
        out.append(f"### {what}\n")
        head = "| input | Clever MB/s | " + " | ".join(f"{r} MB/s | {r} / Clever" for r in refs) + " | |"
        out.append(head)
        out.append("|---|---:|" + "---:|---|" * len(refs) + "---|")
        for _, f, c, speeds, ratios, extra in sorted(rs, key=lambda x: size_key(x[1])):
            cells = [f, f"{c:,}"]
            for r in refs:
                if r in ratios:
                    v = verdict(ratios[r])
                    tally[r][v] += 1
                    cells += [f"{speeds.get(r, 0):,}", f"**{ratios[r]:.3f}** ({v})"]
                else:
                    cells += ["", ""]
            cells.append(extra)
            out.append("| " + " | ".join(cells) + " |")
        out.append("")
    print("\n".join(out))
    for r in REFS:
        t = tally[r]
        print(f"Against {r}: {t['win']} wins, {t['tie']} ties, {t['loss']} losses (other / Clever time above 1.05, within 5%, below 0.95).  ")
    print()
    if len(sys.argv) > 2:
        wt = collections.Counter()
        print("| workload | input | LLVM route MB/s | --direct MB/s | LLVM / --direct |")
        print("|---|---|---:|---:|---|")
        for line in open(sys.argv[2]):
            m = WASM.match(line.rstrip("\n"))
            if not m:
                continue
            r = float(m["r"])
            v = verdict(r)
            wt[v] += 1
            print(f"| {m['what'].strip()} | {m['file']} | {int(m['llvm']):,} | {int(m['direct']):,} | **{r:.3f}** ({'--direct faster' if v == 'win' else 'LLVM faster' if v == 'loss' else 'tie'}) |")
        print()
        print(f"--direct against the LLVM route: faster on {wt['win']}, a tie on {wt['tie']}, slower on {wt['loss']}.")


if __name__ == "__main__":
    main()
