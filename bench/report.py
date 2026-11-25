#!/usr/bin/env python3
"""The tables of BENCHMARKS.md from a raw log of bench/c/bench.c (all rows, nothing dropped).

    python3 -I bench/report.py bench/results/native.txt

Rule, fixed before the first recorded run: per row and competitor, the ratio of each round
(competitor's ns / clever's ns, same round) is taken and the median of the rounds is the
result: WIN at 1.02 or more, LOSS at 0.98 or less, TIE between.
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
comps = ["quiche", "ngtcp2"]
tally = {c: [0, 0, 0] for c in comps}
per = {}
groups = [("initial", "1. Initial packets (RFC 9001; client Initial of Appendix A, 1200 bytes)"),
          ("1rtt-chacha20", "2a. 1-RTT packets, ChaCha20-Poly1305"), ("1rtt-aes128", "2b. 1-RTT packets, AES-128-GCM"),
          ("frames", "3a. Frames: STREAM (700 B) + ACK (16 ranges) + CRYPTO (300 B)"), ("varints", "3b. 1000 varints of mixed lengths"),
          ("h3", "4. HTTP/3 HEADERS + QPACK (second competitor: nghttp3)"), ("recovery", "5. Recovery: 16 packets sent, one ACK of 15, one loss")]


def fmt(ns):
    return f"{ns / 1000:.2f} us" if ns >= 10000 else f"{ns:.1f} ns"


out = []
for g, title in groups:
    out += [f"### {title}\n", "| Row | clever-quic | quiche | ratio (min..max) | | ngtcp2 / nghttp3 | ratio (min..max) | |", "|---|---:|---:|---:|---|---:|---:|---|"]
    for name in seen:
        if name.split("/")[0] != g:
            continue
        r = rows[name]
        cells = [name.split("/")[1] if g != "initial" else name[8:], fmt(st.median(r["clever"].values()))]
        for c in comps:
            if c not in r:
                cells += ["n/a", "", ""]
                continue
            q = [r[c][k] / r["clever"][k] for k in sorted(r["clever"])]
            m = st.median(q)
            v = 0 if m >= 1.02 else 2 if m <= 0.98 else 1
            tally[c][v] += 1
            per.setdefault(g, {}).setdefault(c, [0, 0, 0])[v] += 1
            cells += [fmt(st.median(r[c].values())), f"{m:.2f}x ({min(q):.2f}..{max(q):.2f})", ["WIN", "tie", "**LOSS**"][v]]
        out.append("| " + " | ".join(cells) + " |")
    out.append("")
print("## The recorded run\n")
for h in head:
    print(f"- {h}")
print("\n## Tally\n")
print("| Against | wins | ties | losses |")
print("|---|---:|---:|---:|")
for c in comps:
    print(f"| {c if c == 'quiche' else 'ngtcp2 / nghttp3'} | {tally[c][0]} | {tally[c][1]} | {tally[c][2]} |")
print(f"| total | {sum(t[0] for t in tally.values())} | {sum(t[1] for t in tally.values())} | {sum(t[2] for t in tally.values())} |")
print("\n## Every row\n")
print("\n".join(out))
