#!/usr/bin/env python3
"""The vector tables, three ways that must agree:

  1. computed here from their definitions: the Base64 class, offset and roll tables from
     the RFC 4648 alphabets (and checked on all 256 bytes), the Keiser-Lemire tables as
     simdutf has them (NOTICE);
  2. the `val NAME = Vec<U8, 16>(..)` literals of src/validate.clvr and src/base64.clvr,
     which the vector code uses;
  3. the 64-bit word pairs in src/laws.clvr, about which the kernel proves its laws.

and the compaction tables of src/tables.clvr (written by --write, checked by --check):
  COMPACT8[16 m ..]   the lanes j of an 8-lane byte half with bit j of m set, in order, then
                      0x80 (beyond any table: lookup16 gives 0)
  COMPACT16[16 m ..]  the same for 8 lanes of 16 bits (bytes 2j, 2j + 1)
  COMPACT2[16 m ..]   for 8 two-byte slots: byte 2j of each, and byte 2j + 1 when bit j of m
                      is set, in order, then 0x80
  COMPACT32[16 m ..]  for 4 lanes of 32 bits: bytes 4j .. 4j + 3 when bit j of m (m < 16)
  UTF8_PACK[16 m ..]  for 4 slots of 4 bytes, slot j a character of 1 + (m >> 2 j & 3) bytes, its
                      last byte first: the characters' bytes in order, then 0x80
  UTF8_LEN[m]         how many bytes those are
  POP8[m]             the number of set bits of m

    tools/gen_tables.py --check     exit 1 when anything differs (the gate runs this)
    tools/gen_tables.py --write     write src/tables.clvr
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
        ix = 1 if c == special else (c >> 4)
        off = (v - c) & 255
        assert roll[ix] in (0, off)
        roll[ix] = off
    enc = [0] * 16
    for v in range(64):
        r = max(v - 51, 0) + (1 if v > 25 else 0)
        o = (a[v] - v) & 255
        assert enc[r] in (0, o)
        enc[r] = o
    for c in range(256):  # every byte: class and value
        bad = hi[c >> 4] & lo[c & 15]
        assert (bad != 0) == (c not in a)
        if c in a:
            assert (c + roll[1 if c == special else (c >> 4)]) & 255 == a.index(c)
    for v in range(64):
        r = max(v - 51, 0) + (1 if v > 25 else 0)
        assert (v + enc[r]) & 255 == a[v]
    return hi, lo, roll, enc


def tables():
    hs, ls, rs, es = b64_tables(STD, ord("/"))
    hu, lu, ru, eu = b64_tables(URL, ord("_"))
    return {
        # src/validate.clvr (simdutf's Keiser-Lemire tables)
        "previousHigh": [2, 2, 2, 2, 2, 2, 2, 2, 128, 128, 128, 128, 33, 1, 21, 73],
        "previousLow": [231, 163, 131, 131, 139, 203, 203, 203, 203, 203, 203, 203, 203, 219, 203, 203],
        "currentHigh": [1, 1, 1, 1, 1, 1, 1, 1, 230, 174, 186, 186, 1, 1, 1, 1],
        # src/base64.clvr
        "hiStd": hs, "loStd": ls, "rollStd": rs, "offStd": es,
        "hiUrl": hu, "loUrl": lu, "rollUrl": ru, "offUrl": eu,
    }


def words(t):
    return (int.from_bytes(bytes(t[:8]), "little"), int.from_bytes(bytes(t[8:]), "little"))


def literals():
    found = {}
    for f in ("src/validate.clvr", "src/base64.clvr"):
        s = open(os.path.join(ROOT, f)).read()
        for m in re.finditer(r"val (\w+) = Vec<U8, 16>\(([^)]*)\)", s, re.S):
            found[m.group(1)] = [int(x) for x in m.group(2).replace("\n", " ").split(",")]
    return found


def compact_tables():
    c8, c16, c2, pop = [], [], [], []
    for m in range(256):
        js = [j for j in range(8) if m >> j & 1]
        r8 = js + [0x80] * (16 - len(js))
        r16 = [b for j in js for b in (2 * j, 2 * j + 1)]
        r16 += [0x80] * (16 - len(r16))
        r2 = [b for j in range(8) for b in ((2 * j, 2 * j + 1) if m >> j & 1 else (2 * j,))]
        r2 += [0x80] * (16 - len(r2))
        c8 += r8
        c16 += r16
        c2 += r2
        pop.append(len(js))
    return c8, c16, c2, pop


def compact32():
    out = []
    for m in range(16):
        r = [b for j in range(4) if m >> j & 1 for b in range(4 * j, 4 * j + 4)]
        out += r + [0x80] * (16 - len(r))
    return out


def utf8_pack():
    pack, lens = [], []
    for m in range(256):
        r = [4 * j + k for j in range(4) for k in range(m >> 2 * j & 3, -1, -1)]
        lens.append(len(r))
        pack += r + [0x80] * (16 - len(r))
    return pack, lens


def tables_clv():
    c8, c16, c2, pop = compact_tables()

    def arr(name, ty, xs, doc):
        rows = ["  " + ", ".join("%du8" % x for x in xs[k:k + 16]) + "," for k in range(0, len(xs), 16)]
        rows[-1] = rows[-1][:-1]
        return "%s\nconst %s: Array<U8, %d> = [\n%s\n]\n" % (doc, name, len(xs), "\n".join(rows))
    return ("package utf8\n\n// Generated by tools/gen_tables.py --write. Do not edit.\n\n"
            + arr("COMPACT8", "U8", c8, "// row m: the byte lanes j < 8 with bit j of m set, in order, then 0x80")
            + "\n" + arr("COMPACT16", "U8", c16, "// row m: bytes 2j, 2j + 1 of the 16-bit lanes j < 8 with bit j of m set, then 0x80")
            + "\n" + arr("COMPACT2", "U8", c2, "// row m: byte 2j of each of 8 two-byte slots, and byte 2j + 1 when bit j of m is set, then 0x80")
            + "\n" + arr("COMPACT32", "U8", compact32(), "// row m (m < 16): bytes 4j .. 4j + 3 of the 32-bit lanes j < 4 with bit j of m set, then 0x80")
            + "\n" + arr("UTF8_PACK", "U8", utf8_pack()[0], "// row m: of slot j < 4 the bytes 4j + k .. 4j, k = m >> 2j & 3, then 0x80")
            + "\n" + arr("UTF8_LEN", "U8", utf8_pack()[1], "// row m: the bytes row m of UTF8_PACK picks")
            + "\n" + arr("POP8", "U8", pop, "// the number of set bits of m"))


def main(argv):
    if "--write" in argv:
        open(os.path.join(ROOT, "src/tables.clvr"), "w").write(tables_clv())
        print("gen_tables: wrote src/tables.clvr")
        return 0
    t = tables()
    if "--check" not in argv:
        for k, v in t.items():
            lo, hi = words(v)
            print("%-13s %s\n%13s 0x%016Xu64 0x%016Xu64" % (k, v, "", lo, hi))
        return 0
    bad = 0
    lit = literals()
    laws = open(os.path.join(ROOT, "src/laws.clvr")).read()
    pairs = set((int(a, 16), int(b, 16)) for a, b in re.findall(r"0x([0-9A-F]{16})u64, 0x([0-9A-F]{16})u64", laws))
    for k, v in t.items():
        if lit.get(k) != v:
            print("gen_tables: %s in the sources is %s, should be %s" % (k, lit.get(k), v))
            bad += 1
        if words(v) not in pairs:
            print("gen_tables: %s's words 0x%016X 0x%016X are not in src/laws.clvr" % ((k,) + words(v)))
            bad += 1
    try:
        cur = open(os.path.join(ROOT, "src/tables.clvr")).read()
    except OSError:
        cur = ""
    if cur != tables_clv():
        print("gen_tables: src/tables.clvr is not what --write makes")
        bad += 1
    print("gen_tables: %d tables and src/tables.clvr, %s" % (len(t), "all agree" if not bad else "%d differences" % bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
