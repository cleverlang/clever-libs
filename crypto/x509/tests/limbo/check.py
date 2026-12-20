#!/usr/bin/env python3
"""Compares tests/c/limbo.c's output with tests/limbo/expect.txt: every scored case agrees
with limbo except exactly the listed ones. Exit 1 otherwise.
    python3 -I tests/limbo/check.py out/test/limbo.txt tests/limbo/expect.txt"""
import sys
got = {}
for line in open(sys.argv[1]):
    i, exp, res, err, skip = line.split()
    if skip == "0":
        got[i] = (exp != res, err)
expect = {}
for line in open(sys.argv[2]):
    line = line.strip()
    if line and not line.startswith("#"):
        expect[line.split()[0]] = line
new = sorted(i for i, (d, _) in got.items() if d and i not in expect)
stale = sorted(i for i in expect if not got.get(i, (False, 0))[0])
for i in new:
    print("NEW DISAGREEMENT %s (error %s)" % (i, got[i][1]))
for i in stale:
    print("STALE ENTRY %s (now agrees, or not in the suite)" % i)
agree = sum(1 for d, _ in got.values() if not d)
print("limbo: %d of %d scored cases agree; %d listed divergences" % (agree, len(got), len(expect)))
sys.exit(1 if new or stale else 0)
