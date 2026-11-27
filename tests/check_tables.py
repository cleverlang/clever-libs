#!/usr/bin/env python3
"""The decoder builds RFC 8878's predefined FSE tables exactly: `buildPredefTable`, run by
the interpreter (`clever run tests/unit/tables.clvr predef KIND`), against
tests/vectors/predefined_dtables.txt (zstd 1.5.7's precomputed tables)."""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
want = {}
for line in open(os.path.join(ROOT, "tests", "vectors", "predefined_dtables.txt")):
    if line.startswith("#") or not line.strip():
        continue
    t, i, ns, nb, ab, bv = line.split()
    want.setdefault(t, []).append((int(ns), int(nb), int(ab), int(bv)))
bad = 0
for kind, tag in ((0, "LL"), (1, "OF"), (2, "ML")):
    out = subprocess.run([os.path.join(ROOT, "tools", "clever.sh"), "run", "tests/unit/tables.clvr", "predef", str(kind)],
                         cwd=ROOT, capture_output=True, text=True, check=True).stdout
    es = [int(x) for x in re.findall(r"\d+", out)]
    got = [(e & 0xFFFF, (e >> 16) & 0xFF, (e >> 24) & 0xFF, e >> 32) for e in es]
    if got != want[tag]:
        print(f"{tag}: the predefined table differs from tests/vectors/predefined_dtables.txt")
        bad = 1
print("predefined tables: LL, OF, ML match" if not bad else "predefined tables: MISMATCH")
sys.exit(bad)
