#!/usr/bin/env python3
"""Writes src/rank.clv: the rank of each byte by its frequency in a corpus (0 = rarest,
255 = commonest), which the prefilter compiler uses to pick rare bytes of literals.

The corpus is the text of a cleverlang checkout at a pinned commit (source code in several
languages, Markdown prose, JSON, Python, C): `git show COMMIT:PATH` of every file under
docs/, lib/ and examples/ smaller than 1 MiB.

    tools/rank.py [CLEVERLANG] [COMMIT]
"""
import os, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
lang = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "..", "cleverlang")
commit = sys.argv[2] if len(sys.argv) > 2 else "2dc97bc7"
files = subprocess.run(["git", "-C", lang, "ls-tree", "-r", "--name-only", commit], capture_output=True, text=True, check=True).stdout.split()
counts = [0] * 256
total = 0
for f in sorted(files):
    if not f.split("/")[0] in ("docs", "lib", "examples"):
        continue
    data = subprocess.run(["git", "-C", lang, "show", f"{commit}:{f}"], capture_output=True, check=True).stdout
    if len(data) > 1 << 20:
        continue
    for b in data:
        counts[b] += 1
    total += len(data)
order = sorted(range(256), key=lambda b: (counts[b], b))
rank = [0] * 256
for r, b in enumerate(order):
    rank[b] = r
rows = []
for i in range(0, 256, 16):
    rows.append("  " + ", ".join(f"{rank[b]}u8" for b in range(i, i + 16)))
out = f"""package regex

// The rank of each byte by frequency (0 rarest, 255 commonest), measured over {total} bytes
// of cleverlang {commit} (docs, lib, examples): tools/rank.py writes this file.
const BYTE_RANK: Array<U8, 256> = [
{(","+chr(10)).join(rows)}
]

fun byteRank(b: U64): U64 = BYTE_RANK[b & 255u64].toU64()
"""
open(os.path.join(ROOT, "src", "rank.clv"), "w").write(out)
print(f"{total} bytes; commonest: {[chr(b) for b in order[-8:]]}, ranks of a,e,space: {rank[97]}, {rank[101]}, {rank[32]}")
