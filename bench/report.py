#!/usr/bin/env python3
"""The tables of BENCHMARKS.md from a raw log of bench/c/bench.c (all rows, nothing dropped).

    python3 -I bench/report.py bench/results/native.txt

Rule, fixed before the first recorded run: per row and competitor, the ratio of each round
(competitor's ns / clever's ns, same round) is taken and the median of the rounds is the result:
WIN at 1.02 or more, LOSS at 0.98 or less, tie between.
"""
import statistics as st
import sys

rows, head, seen = {}, [], []
for line in open(sys.argv[1]):
    if line.startswith("#"):
        head.append(line[1:].strip())
        continue
    name, impl, rnd, ns = line.split()
    rows.setdefault(name, {}).setdefault(impl, {})[int(rnd)] = float(ns)
    if name not in seen:
        seen.append(name)
comps = [("russh", "russh 0.65.4"), ("openssh", "OpenSSH 10.6p2")]
tally = {c: [0, 0, 0] for c, _ in comps}
for h in head:
    print(f"- {h}")
print()
groups = [("kex", "Key exchange (both sides; the host key signature made and verified; keys derived)"),
          ("chacha-seal+open", "chacha20-poly1305@openssh.com: seal + open"),
          ("chacha-seal", "chacha20-poly1305@openssh.com: seal"), ("chacha-open", "chacha20-poly1305@openssh.com: open"),
          ("gcm-seal+open", "aes128-gcm@openssh.com: seal + open"), ("gcm-seal", "aes128-gcm@openssh.com: seal"),
          ("gcm-open", "aes128-gcm@openssh.com: open"), ("parse", "Parsing")]
assert {n.split("/")[0] for n in seen} <= {g for g, _ in groups}
for g, title in groups:
    if not any(n.split("/")[0] == g for n in seen):
        continue
    print(f"### {title}\n")
    print("| Row | clever-ssh | " + " | ".join(f"{t} | ratio (min..max) | " for _, t in comps) + " |")
    print("|---|---:|" + "---:|---:|---|" * len(comps))
    for name in seen:
        if name.split("/")[0] != g:
            continue
        r = rows[name]
        med = {i: st.median(r[i].values()) for i in ["clever"] + [c for c, _ in comps]}

        def fmt(ns):
            s = f"{ns / 1000:.2f} us" if ns >= 10000 else f"{ns:.1f} ns" if ns >= 10 else f"{ns:.2f} ns"
            if g.startswith(("chacha", "gcm")):
                s += f" ({int(name.split('/')[1]) / ns:.2f} GB/s)"
            return s
        cells = [name.split("/")[1], fmt(med["clever"])]
        for c, _ in comps:
            q = [r[c][k] / r["clever"][k] for k in sorted(r["clever"])]
            m = st.median(q)
            v = 0 if m >= 1.02 else 2 if m <= 0.98 else 1
            tally[c][v] += 1
            cells += [fmt(med[c]), f"{m:.2f}x ({min(q):.2f}..{max(q):.2f})", ["WIN", "tie", "**LOSS**"][v]]
        print("| " + " | ".join(cells) + " |")
    print()
print("### Tally\n")
print("| Against | wins | ties | losses |")
print("|---|---:|---:|---:|")
for c, t in comps:
    print(f"| {t} | {tally[c][0]} | {tally[c][1]} | {tally[c][2]} |")
print(f"| total | {sum(t[0] for t in tally.values())} | {sum(t[1] for t in tally.values())} | {sum(t[2] for t in tally.values())} |")
