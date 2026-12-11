#!/usr/bin/env python3
"""Maps the trap sites of `clever c --require-noabort` (lines of the package's files
concatenated in name order, two lines between files) back to file:line and prints them.
   python3 tools/sites.py < noabort.log"""
import os, re, sys
here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src")
files = sorted(f for f in os.listdir(here) if f.endswith(".clvr"))
starts, cum = [], 0
for f in files:
    lines = open(os.path.join(here, f)).read().split("\n")
    if lines and lines[-1] == "": lines.pop()
    starts.append((cum, f, lines)); cum += len(lines) + 2
seen = set()
for fn, kind, ln, col in re.findall(r"([\w:]+): ([a-z ]+?) at (\d+):(\d+)", sys.stdin.read()):
    g = int(ln)
    for st, f, lines in reversed(starts):
        if g > st:
            l = g - st
            key = (f, l, col, kind)
            if key in seen: break
            seen.add(key)
            text = lines[l - 1].strip() if 0 < l <= len(lines) else "?"
            print(f"{f}:{l}:{col} {kind} [{fn}] {text}")
            break
