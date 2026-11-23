#!/usr/bin/env python3
"""Round against round, from two native logs of bench/run.sh:

    python3 -I bench/compare.py OLD_native.txt NEW_native.txt [OLD_wasm.txt NEW_wasm.txt]

Per row: Clever's ns per call in each round, the speedup, and each reference's time ratio
(reference / Clever: above 1, Clever faster) in each round. Then the wins, ties and losses
of each round (a win or a loss is more than 5%).
"""
import re
import sys

LINE = re.compile(r"^(request head|response head|chunked body|hpack decode|hpack encode)\s+(\S+)\s+.*?\(clever ([\d.]+) ns/call\) \|(.*?)(\s+\(.*)?$")


def load(path):
    rows = {}
    for line in open(path):
        m = LINE.match(line.rstrip("\n"))
        if m:
            rt = {k: float(v) for k, v in re.findall(r"(\S+)/clever ([\d.]+)", m.group(4)) if k != "memcpy"}
            rows[(m.group(1), m.group(2))] = (float(m.group(3)), rt)
    return rows


def tally(rows):
    t = {"win": 0, "tie": 0, "loss": 0}
    for _, rt in rows.values():
        for r in rt.values():
            t["win" if r > 1.05 else "loss" if r < 0.95 else "tie"] += 1
    return t


def main(argv):
    old, new = load(argv[1]), load(argv[2])
    print("| workload | input | Clever ns, round 1 → 2 | speedup | reference time / Clever, round 1 → 2 |")
    print("|---|---|---|---|---|")
    for key, (ns2, rt2) in new.items():
        if key not in old:
            continue
        ns1, rt1 = old[key]
        refs = ", ".join(f"{r} {rt1[r]:.2f} → **{rt2[r]:.2f}**" for r in rt2 if r in rt1)
        print(f"| {key[0]} | `{key[1]}` | {ns1:.1f} → {ns2:.1f} | {ns1 / ns2:.2f}x | {refs} |")
    t1, t2 = tally(old), tally(new)
    print()
    print(f"Round 1: {t1['win']} wins, {t1['tie']} ties, {t1['loss']} losses. "
          f"Round 2: {t2['win']} wins, {t2['tie']} ties, {t2['loss']} losses.")
    if len(argv) > 4:
        w = re.compile(r"^(.*?)\s{2,}(\S+)\s+llvm\s+(\d+) direct\s+(\d+) MB/s \| direct/llvm time ([\d.]+)")
        def lw(p):
            return {(m.group(1).strip(), m.group(2)): (int(m.group(3)), int(m.group(4)), float(m.group(5)))
                    for m in (w.match(l.rstrip()) for l in open(p)) if m}
        o, n = lw(argv[3]), lw(argv[4])
        print()
        print("| wasm workload | input | LLVM MB/s, round 1 → 2 | direct MB/s, round 1 → 2 | direct time / LLVM, round 1 → 2 |")
        print("|---|---|---|---|---|")
        for k, (l2, d2, r2) in n.items():
            if k in o:
                l1, d1, r1 = o[k]
                print(f"| {k[0]} | `{k[1]}` | {l1} → {l2} | {d1} → {d2} | {r1:.3f} → {r2:.3f} |")


if __name__ == "__main__":
    main(sys.argv)
