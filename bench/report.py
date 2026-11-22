#!/usr/bin/env python3
"""Markdown tables from the output of bench/run.sh (for BENCHMARKS.md).

    python3 -I bench/report.py RUN.txt
"""
import re
import sys


def main():
    text = open(sys.argv[1]).read()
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
