#!/usr/bin/env python3
"""Markdown tables from the output of bench/run.sh (for BENCHMARKS.md).

    python3 -I bench/report.py RUN.txt
"""
import re
import sys


def med(v):
    v = sorted(v)
    return v[len(v) // 2] if v else float("nan")


def main():
    text = open(sys.argv[1]).read()
    host = re.search(r"== host: (.*)", text)
    after = re.search(r"== load after: (.*)", text)
    print(f"Host: {host.group(1) if host else '?'}; load after: {after.group(1) if after else '?'}\n")

    rows = re.findall(r"^(\S+\.png)\s+(\d+)x(\d+)\s+(\d+) B:\s+clever\s+(\d+) MB/s\s+libpng\s+(\d+) MB/s\s+rust-png\s+(\d+) MB/s\s+"
                      r"libpng/clever ([\d.]+)\s+rust/clever ([\d.]+)", text, re.M)
    if rows:
        print("### PNG decoding (MB/s of decoded bytes, stored layout)\n")
        print("| Image | Size | Clever | libpng | Rust png | libpng / Clever time | Rust png / Clever time |")
        print("|---|---|---:|---:|---:|---:|---:|")
        for f, w, h, n, c, l, r, ql, qr in rows:
            print(f"| {f} | {w}x{h} | {int(c):,} | {int(l):,} | {int(r):,} | {ql} | {qr} |")
        ql = [float(x[7]) for x in rows]
        qr = [float(x[8]) for x in rows]
        print(f"\nMedian over {len(rows)} images: libpng / Clever {med(ql):.3f} (range {min(ql):.2f}-{max(ql):.2f}); "
              f"Rust png / Clever {med(qr):.3f} (range {min(qr):.2f}-{max(qr):.2f}). Above 1: Clever faster.\n")

    rows = re.findall(r"^(\S+\.png)\s+(\d+) B:\s+clever-6 ([\d.]+) MB/s (\d+) B\s+libpng-6 ([\d.]+) MB/s (\d+) B\s+rust-balanced ([\d.]+) MB/s (\d+) B\s+"
                      r"clever-1 ([\d.]+) MB/s (\d+) B\s+libpng-1 ([\d.]+) MB/s (\d+) B\s+rust-fast ([\d.]+) MB/s (\d+) B\s+"
                      r"libpng6/clever6 ([\d.]+)\s+libpng1/clever1 ([\d.]+)\s+rustbal/clever6 ([\d.]+)", text, re.M)
    if rows:
        print("### PNG encoding (MB/s of raw image bytes; output size)\n")
        print("| Image | Clever L6 | libpng L6 | Rust png Balanced | Clever L1 | libpng L1 | Rust png Fast | libpng / Clever (L6) | libpng / Clever (L1) | Rust Balanced / Clever L6 |")
        print("|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
        for r in rows:
            f = r[0]
            cells = [f"{float(r[2 + 2 * i]):.0f} MB/s, {int(r[3 + 2 * i]):,} B" for i in range(6)]
            print(f"| {f} | " + " | ".join(cells) + f" | {r[14]} | {r[15]} | {r[16]} |")
        print()

    rows = re.findall(r"^inflate (\S+)\s+(\d+) B: clever\s+(\d+) MB/s\s+zlib\s+(\d+)\s+flate2\s+(\d+)\s+fdeflate\s+(\d+)\s+"
                      r"zlib/clever ([\d.]+)\s+flate2/clever ([\d.]+)\s+fdeflate/clever ([\d.]+)", text, re.M)
    if rows:
        print("### Inflate (MB/s of output; the images' zlib streams)\n")
        print("| Stream of | Bytes | Clever | zlib 1.2.12 | flate2 | fdeflate | zlib / Clever | flate2 / Clever | fdeflate / Clever |")
        print("|---|---:|---:|---:|---:|---:|---:|---:|---:|")
        for f, n, c, z, fl, fd, qz, qf, qd in rows:
            print(f"| {f} | {int(n):,} | {int(c):,} | {int(z):,} | {int(fl):,} | {int(fd):,} | {qz} | {qf} | {qd} |")
        print()

    rows = re.findall(r"^deflate (\S+)\s+L(\d+): clever\s+([\d.]+) MB/s\s+(\d+) B\s+zlib\s+([\d.]+) MB/s\s+(\d+) B\s+flate2\s+([\d.]+) MB/s\s+(\d+) B"
                      r"(?:\s+fdeflate\s+([\d.]+) MB/s\s+(\d+) B)?\s+zlib/clever ([\d.]+)", text, re.M)
    if rows:
        print("### Deflate (MB/s of input; output bytes; the images' filtered data)\n")
        print("| Data of | Level | Clever | zlib 1.2.12 | flate2 | fdeflate (one mode) | zlib / Clever time |")
        print("|---|---:|---:|---:|---:|---:|---:|")
        for f, lv, c, cs, z, zs, fl, fs, fd, fds, q in rows:
            fdc = f"{float(fd):.0f} MB/s, {int(fds):,} B" if fd else "-"
            print(f"| {f} | {lv} | {float(c):.1f} MB/s, {int(cs):,} B | {float(z):.1f} MB/s, {int(zs):,} B | "
                  f"{float(fl):.1f} MB/s, {int(fs):,} B | {fdc} | {q} |")
        print()

    rows = re.findall(r"^(decode|encode L6) (\S+)\s+direct (\d+) MB/s\s+llvm (\d+) MB/s\s+direct/llvm time ([\d.]+)", text, re.M)
    if rows:
        print("### WebAssembly: `clever wasm --direct` against the LLVM route (Node/V8)\n")
        print("| Workload | Image | direct MB/s | LLVM MB/s | direct / LLVM time |")
        print("|---|---|---:|---:|---:|")
        for w, f, d, l, q in rows:
            print(f"| {w} | {f} | {int(d):,} | {int(l):,} | {q} |")


if __name__ == "__main__":
    main()
