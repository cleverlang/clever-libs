#!/usr/bin/env python3
"""The vector tables, three ways that must agree:

  1. computed here from their definitions: the Base64 class, offset and roll tables from
     the RFC 4648 alphabets (and checked on all 256 bytes), the Keiser-Lemire tables as
     simdutf has them (NOTICE);
  2. the `val NAME = Vec<U8, 16>(..)` literals of src/validate.clv and src/base64.clv,
     which the vector code uses;
  3. the 64-bit word pairs in src/laws.clv, about which the kernel proves its laws.

    tools/gen_tables.py --check     exit 1 when they differ (the gate runs this)
    tools/gen_tables.py             print the tables and their word pairs
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STD = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
URL = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"


def b64_tables(a, special):
    valid = {h: frozenset(c & 15 for c in a if c >> 4 == h) for h in range(16)}
    classes = []
    for h in range(16):
        if valid[h] not in classes:
            classes.append(valid[h])
    assert len(classes) <= 8
    hi = [1 << classes.index(valid[h]) for h in range(16)]
    lo = [sum(1 << k for k, cl in enumerate(classes) if l not in cl) for l in range(16)]
    roll = [0] * 16
    for v, c in enumerate(a):
        ix = (c >> 4) | (8 if c == special else 0)
        off = (v - c) & 255
        assert roll[ix] in (0, off)
        roll[ix] = off
    enc = [0] * 16
    for v in range(64):
        r = max(v - 51, 0) | (13 if v < 26 else 0)
        o = (a[v] - v) & 255
        assert enc[r] in (0, o)
        enc[r] = o
    for c in range(256):  # every byte: class and value
        bad = hi[c >> 4] & lo[c & 15]
        assert (bad != 0) == (c not in a)
        if c in a:
            assert (c + roll[(c >> 4) | (8 if c == special else 0)]) & 255 == a.index(c)
    for v in range(64):
        r = max(v - 51, 0) | (13 if v < 26 else 0)
        assert (v + enc[r]) & 255 == a[v]
    return hi, lo, roll, enc


def tables():
    hs, ls, rs, es = b64_tables(STD, ord("/"))
    hu, lu, ru, eu = b64_tables(URL, ord("_"))
    return {
        # src/validate.clv (simdutf's Keiser-Lemire tables)
        "previousHigh": [2, 2, 2, 2, 2, 2, 2, 2, 128, 128, 128, 128, 33, 1, 21, 73],
        "previousLow": [231, 163, 131, 131, 139, 203, 203, 203, 203, 203, 203, 203, 203, 219, 203, 203],
        "currentHigh": [1, 1, 1, 1, 1, 1, 1, 1, 230, 174, 186, 186, 1, 1, 1, 1],
        # src/base64.clv
        "hiStd": hs, "loStd": ls, "rollStd": rs, "offStd": es,
        "hiUrl": hu, "loUrl": lu, "rollUrl": ru, "offUrl": eu,
    }


def words(t):
    return (int.from_bytes(bytes(t[:8]), "little"), int.from_bytes(bytes(t[8:]), "little"))


def literals():
    found = {}
    for f in ("src/validate.clv", "src/base64.clv"):
        s = open(os.path.join(ROOT, f)).read()
        for m in re.finditer(r"val (\w+) = Vec<U8, 16>\(([^)]*)\)", s, re.S):
            found[m.group(1)] = [int(x) for x in m.group(2).replace("\n", " ").split(",")]
    return found


def main(argv):
    t = tables()
    if "--check" not in argv:
        for k, v in t.items():
            lo, hi = words(v)
            print("%-13s %s\n%13s 0x%016Xu64 0x%016Xu64" % (k, v, "", lo, hi))
        return 0
    bad = 0
    lit = literals()
    laws = open(os.path.join(ROOT, "src/laws.clv")).read()
    pairs = set((int(a, 16), int(b, 16)) for a, b in re.findall(r"0x([0-9A-F]{16})u64, 0x([0-9A-F]{16})u64", laws))
    for k, v in t.items():
        if lit.get(k) != v:
            print("gen_tables: %s in the sources is %s, should be %s" % (k, lit.get(k), v))
            bad += 1
        if words(v) not in pairs:
            print("gen_tables: %s's words 0x%016X 0x%016X are not in src/laws.clv" % ((k,) + words(v)))
            bad += 1
    print("gen_tables: %d tables, %s" % (len(t), "all agree" if not bad else "%d differences" % bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
