#!/usr/bin/env python3
"""Markdown tables from the output of bench/run.sh (for BENCHMARKS.md).

    python3 -I bench/report.py RUN.txt [--summary]
"""
import re
import sys


def rng(v, fmt="{:.2f}"):
    v = sorted(v)
    return (fmt + "–" + fmt).format(v[0], v[-1]) if v else "-"


def summary(text):
    """The summary tables of BENCHMARKS.md, computed from the log."""
    d = re.findall(r"frames/(\w+)-\w+\.(\d+)\.zst\s+\d+ B ratio [\d.]+:.*?clever/dctx ([\d.]+)", text)
    if d:
        print("**Decompression** (Clever / libzstd DCtx speed; above 1 means Clever is faster):\n")
        lv = sorted({int(x[1]) for x in d})
        print("| | " + " | ".join(f"level {l}" for l in lv) + " |")
        print("|---|" + "---:|" * len(lv))
        med = lambda v: sorted(v)[len(v) // 2]
        print("| median | " + " | ".join(f"{med([float(q) for k, l, q in d if int(l) == x]):.2f}" for x in lv) + " |")
        print("| range | " + " | ".join(rng([float(q) for k, l, q in d if int(l) == x]) for x in lv) + " |")
        kinds = sorted({x[0] for x in d})
        print("\nBy corpus (median over its levels and sizes): " + ", ".join(
            f"{k} {med([float(q) for kk, l, q in d if kk == k]):.2f}" for k in kinds) +
            f"; over all {len(d)} frames: {med([float(q) for k, l, q in d]):.3f}.\n")
    c = re.findall(r"corpus/(\S+)\s+L(\d+)\s+clever\s+([\d.]+) MB/s ratio ([\d.]+) \| libzstd\s+([\d.]+) MB/s ratio ([\d.]+) \| clever/libzstd ([\d.]+) \| libzstd at >= ratio: (?:L\d+ \([\d.]+\) [\d.]+ MB/s \| clever/that ([\d.]+)|none)", text)
    if c:
        print("**Compression** (Clever / libzstd):\n")
        lv = sorted({int(x[1]) for x in c})
        print("| | " + " | ".join(f"level {l}" for l in lv) + " |")
        print("|---|" + "---:|" * len(lv))
        print("| speed at the same level | " + " | ".join(rng([float(x[6]) for x in c if int(x[1]) == l]) for l in lv) + " |")
        print("| Clever's ratio vs libzstd's, same level | " + " | ".join(
            rng([100 * (float(x[3]) / float(x[5]) - 1) for x in c if int(x[1]) == l], "{:+.1f}%") for l in lv) + " |")
        print("| speed against libzstd's lowest level reaching Clever's ratio | " + " | ".join(
            rng([float(x[7]) for x in c if int(x[1]) == l and x[7]]) for l in lv) + " |")
        wins = [f"{x[0]} L{x[1]} ({float(x[7]):.2f})" for x in c if x[7] and float(x[7]) >= 1.0]
        print("\nAt equal or better ratio, Clever is faster on: " + (", ".join(wins) if wins else "none") + ".\n")


def main():
    text = open(sys.argv[1]).read()
    if "--summary" in sys.argv:
        summary(text)
        return
    host = re.search(r"== host: (.*)", text)
    print(f"Host: {host.group(1) if host else '?'}; {re.search(r'== load after: (.*)', text).group(1) if 'load after' in text else ''}\n")
    # decompression: FILE BYTES B ratio R: clever X MB/s libzstd-dctx Y MB/s libzstd-oneshot Z MB/s clever/dctx Q
    rows = re.findall(r"frames/(\S+)\.(\d+)\.zst\s+(\d+) B ratio ([\d.]+):\s+clever\s+(\d+) MB/s\s+libzstd-dctx\s+(\d+) MB/s\s+libzstd-oneshot\s+(\d+) MB/s\s+clever/dctx ([\d.]+)", text)
    if rows:
        print("### Decompression (MB/s of output)\n")
        print("| Input | Level | Ratio | Clever | libzstd DCtx | libzstd one-shot | Clever / DCtx |")
        print("|---|---:|---:|---:|---:|---:|---:|")
        for f, lv, n, r, c, d, o, q in rows:
            print(f"| {f} | {lv} | {r} | {int(c):,} | {int(d):,} | {int(o):,} | {q} |")
        qs = sorted(float(x[7]) for x in rows)
        print(f"\nMedian Clever / DCtx over {len(qs)} frames: {qs[len(qs) // 2]:.3f} (min {qs[0]:.3f}, max {qs[-1]:.3f}).\n")
    rows = re.findall(r"corpus/(\S+)\s+L(\d+)\s+clever\s+([\d.]+) MB/s ratio ([\d.]+) \| libzstd\s+([\d.]+) MB/s ratio ([\d.]+) \| clever/libzstd ([\d.]+) \| libzstd at >= ratio: (none \(its best [\d.]+\)|L\d+ \([\d.]+\) [\d.]+ MB/s \| clever/that [\d.]+)", text)
    if rows:
        print("### Compression (MB/s of input)\n")
        print("At the same level, and against libzstd's lowest level whose ratio on that input is at least Clever's.\n")
        print("| Input | Level | Clever MB/s | Clever ratio | libzstd MB/s | libzstd ratio | Clever / libzstd speed | libzstd at >= Clever's ratio | Clever / that speed |")
        print("|---|---:|---:|---:|---:|---:|---:|---|---:|")
        for f, lv, c, cr, z, zr, q, eq in rows:
            m = re.match(r"L(\d+) \(([\d.]+)\) ([\d.]+) MB/s \| clever/that ([\d.]+)", eq)
            e1, e2 = (f"L{m.group(1)} ({m.group(2)}), {float(m.group(3)):,.1f} MB/s", m.group(4)) if m else (eq.replace("none (its best", "none (best").rstrip(), "-")
            print(f"| {f} | {lv} | {float(c):,.1f} | {cr} | {float(z):,.1f} | {zr} | {q} | {e1} | {e2} |")
        print()
    rows = re.findall(r"(decompress|compress L\d+) (\S+)\s+direct\s+(\d+) MB/s\s+llvm\s+(\d+) MB/s\s+direct/llvm time ([\d.]+)", text)
    if rows:
        print("### WebAssembly: `clever wasm --direct` against the LLVM route (Node/V8)\n")
        print("| Workload | Input | direct MB/s | LLVM MB/s | direct / LLVM time |")
        print("|---|---|---:|---:|---:|")
        for w, f, d, l, q in rows:
            print(f"| {w} | {f} | {int(d):,} | {int(l):,} | {q} |")


if __name__ == "__main__":
    main()
