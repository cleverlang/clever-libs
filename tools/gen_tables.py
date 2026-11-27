#!/usr/bin/env python3
"""Generates the tables of clever-http from their definitions.

    tools/gen_tables.py RFC7541_TXT [--check]

writes (or, with --check, compares against the committed files):

  src/tables.clvr       the character classes of RFC 9110 / 9112 (one 256-entry class table
                       and the hex-digit table), the nibble tables that `lookup16` uses for
                       tchar, and the HPACK static table (RFC 7541 Appendix A) with the
                       collision-free hash of its names that the encoder uses
  src/huff_tables.clvr  the HPACK Huffman code (RFC 7541 Appendix B): code and length of
                       every symbol, the 12-bit two-symbol decode table, and the canonical
                       per-length tables of the slow path

The Huffman code and the static table are parsed from the RFC's own text (fetched by
tools/fetch_rfc.sh), never typed in. The laws in src/laws.clvr and src/huff_laws.clvr check
every table against its definition in the Clever kernel, so a wrong generator gives
failing proofs, not wrong tables.
"""
import re
import sys
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


# ---- RFC 7541 --------------------------------------------------------------------------

def parse_rfc(path):
    text = open(path, encoding="ascii", errors="replace").read()
    a = text[text.index("Appendix A.  Static Table Definition"):text.index("Appendix B.  Huffman Code")]
    static = []
    for m in re.finditer(r"^\s+\|\s*(\d+)\s*\|\s*(\S+)\s*\|\s*(.*?)\s*\|\s*$", a, re.M):
        idx, name, value = int(m.group(1)), m.group(2), m.group(3)
        static.append((idx, name, value))
    assert [s[0] for s in static] == list(range(1, 62)), "static table: 61 entries in order"
    b = text[text.index("Appendix B.  Huffman Code"):text.index("Appendix C.  Examples")]
    codes = {}
    for m in re.finditer(r"\(\s*(\d+)\)\s+\|([01|]+)\s+([0-9a-f]+)\s+\[\s*(\d+)\]", b):
        sym, bits, hexcode, n = int(m.group(1)), m.group(2).replace("|", ""), int(m.group(3), 16), int(m.group(4))
        assert len(bits) == n and int(bits, 2) == hexcode, f"symbol {sym}: bits and hex disagree"
        codes[sym] = (hexcode, n)
    assert sorted(codes) == list(range(257)), "Huffman code: 257 symbols"
    return [(n, v) for (_, n, v) in static], [codes[s] for s in range(257)]


# ---- character classes (RFC 9110 §5.6.2, §5.5; RFC 9112 §3.2; RFC 3986 §3.2.2) -------

TCHAR = set(b"!#$%&'*+-.^_`|~0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz")
C_TCHAR, C_VALUE, C_VCHAR, C_HOST, C_DIGIT, C_QDTEXT, C_OWS, C_UPPER = 1, 2, 4, 8, 16, 32, 64, 128


def classes(c):
    k = 0
    if c in TCHAR:
        k |= C_TCHAR
    if c == 9 or c == 32 or 0x21 <= c <= 0x7E or c >= 0x80:      # field-vchar, SP, HTAB
        k |= C_VALUE
    if 0x21 <= c <= 0x7E:                                       # VCHAR
        k |= C_VCHAR
    if (chr(c).isalnum() and c < 0x80) or c in b"-._~!$&'()*+,;=%:[]":   # uri-host [":" port]
        k |= C_HOST
    if 0x30 <= c <= 0x39:
        k |= C_DIGIT
    if c in (9, 32, 0x21) or 0x23 <= c <= 0x5B or 0x5D <= c <= 0x7E or c >= 0x80:  # qdtext
        k |= C_QDTEXT
    if c in (9, 32):
        k |= C_OWS
    if 0x41 <= c <= 0x5A:
        k |= C_UPPER
    return k


def nibble_tables(member):
    """lo, hi with (lo[c & 15] & hi[c >> 4]) != 0 exactly for the members: one bit per
    distinct set of low nibbles among the high nibbles"""
    sets = {}
    for h in range(16):
        s = frozenset(l for l in range(16) if member((h << 4) | l))
        if s:
            sets.setdefault(s, []).append(h)
    assert len(sets) <= 8
    lo, hi = [0] * 16, [0] * 16
    for bit, (s, hs) in enumerate(sets.items()):
        for h in hs:
            hi[h] |= 1 << bit
        for l in s:
            lo[l] |= 1 << bit
    for c in range(256):
        assert ((lo[c & 15] & hi[c >> 4]) != 0) == member(c)
    return lo, hi


# ---- the chunk-extension DFA (RFC 9112 §7.1.1) ------------------------------------------
#
# The states of src/chunked.clvr's extStep (X_START .. X_QESC = 0 .. 8; 9 an error, 10 the
# CR that ends the extension), and byte classes that extStep cannot tell apart:
# 0 other, 1 CR, 2 ";", 3 "=", 4 DQUOTE, 5 "\", 6 OWS, 7 tchar, 8 qdtext not in 2..7.
# EXT_NEXT[16 * state + class] is extStep(state, byte); rows 9 .. 15 are all errors.
# Law ext_dfa_* (src/laws.clvr) proves the table equals extStep for every state and byte.

X_ERR, X_END = 9, 10


def ext_class(c):
    k = classes(c)
    if c == 13:
        return 1
    if c == 59:
        return 2
    if c == 61:
        return 3
    if c == 34:
        return 4
    if c == 92:
        return 5
    if k & C_OWS:
        return 6
    if k & C_TCHAR:
        return 7
    if k & C_QDTEXT:
        return 8
    return 0


def ext_step(x, cls):
    """extStep of src/chunked.clvr on a byte of class cls"""
    CR, SEMI, EQ, DQ, BS, OWS, TCH, QD = 1, 2, 3, 4, 5, 6, 7, 8
    if x == 0:   # X_START
        return X_END if cls == CR else 2 if cls == SEMI else 1 if cls == OWS else X_ERR
    if x == 1:   # X_SP
        return 2 if cls == SEMI else 1 if cls == OWS else X_ERR
    if x == 2:   # X_NAME0
        return 3 if cls == TCH else 2 if cls == OWS else X_ERR
    if x == 3:   # X_NAME
        return {TCH: 3, CR: X_END, SEMI: 2, EQ: 5, OWS: 4}.get(cls, X_ERR)
    if x == 4:   # X_NAME_SP
        return {SEMI: 2, EQ: 5, OWS: 4}.get(cls, X_ERR)
    if x == 5:   # X_VAL0
        return {TCH: 6, DQ: 7, OWS: 5}.get(cls, X_ERR)
    if x == 6:   # X_TOKEN
        return {TCH: 6, CR: X_END, SEMI: 2, OWS: 1}.get(cls, X_ERR)
    if x == 7:   # X_QUOTED: qdtext stays (tchar, ";", "=", OWS and the rest of qdtext)
        return {DQ: 0, BS: 8, TCH: 7, SEMI: 7, EQ: 7, OWS: 7, QD: 7}.get(cls, X_ERR)
    if x == 8:   # X_QESC: HTAB / SP / VCHAR / obs-text
        return 7 if cls in (SEMI, EQ, DQ, BS, OWS, TCH, QD) else X_ERR
    return X_ERR


def ext_tables():
    cls = [ext_class(c) for c in range(256)]
    nxt = [X_ERR] * 256
    for x in range(9):
        for k in range(16):
            nxt[16 * x + k] = ext_step(x, k) if k <= 8 else X_ERR
    return cls, nxt


# ---- the static table's name hash ------------------------------------------------------

def name_hash(name, k):
    """the slot of a name: (len * k1 + first * k2 + last * k3) mod 2^32, top bits; the
    encoder computes exactly this (src/hpack_enc.clvr, staticSlot)"""
    k1, k2, k3, shift = k
    x = (len(name) * k1 + name[0] * k2 + name[-1] * k3 + name[len(name) // 2] * 0x9E37) & 0xFFFFFFFF
    return (x >> shift) & 127


def find_hash(names):
    import random
    rnd = random.Random(7541)
    for _ in range(2_000_000):
        k = (rnd.randrange(1, 1 << 32) | 1, rnd.randrange(1, 1 << 32) | 1, rnd.randrange(1, 1 << 32) | 1, rnd.randrange(8, 25))
        slots = {name_hash(n, k) for n in names}
        if len(slots) == len(names):
            return k
    raise SystemExit("no collision-free hash found")


# ---- Huffman ---------------------------------------------------------------------------

DEC_BITS = 12


def huffman_tables(codes):
    lens = [n for (_, n) in codes]
    # canonical: sorted by (length, symbol), each code is the previous one plus one, shifted
    order = sorted(range(257), key=lambda s: (lens[s], s))
    code = 0
    prev = lens[order[0]]
    for i, s in enumerate(order):
        if i:
            code = (code + 1) << (lens[s] - prev)
        prev = lens[s]
        assert codes[s][0] == code, "the RFC 7541 code is canonical"
    assert sum(1 << (30 - n) for n in lens) == 1 << 30, "complete (Kraft sum 1)"
    assert codes[256] == ((1 << 30) - 1, 30), "EOS is 30 ones"
    # the decode table: for each 12-bit window, up to two whole symbols at its start
    by_prefix = {}
    for s in range(256):
        c, n = codes[s]
        if n <= DEC_BITS:
            by_prefix[(n, c)] = s

    def first(w, avail):
        for n in range(5, min(avail, DEC_BITS) + 1):
            s = by_prefix.get((n, w >> (avail - n)))
            if s is not None:
                return s, n
        return None

    dec = []
    for w in range(1 << DEC_BITS):
        f = first(w, DEC_BITS)
        if f is None:
            dec.append(0)
            continue
        s1, n1 = f
        rest = DEC_BITS - n1
        g = first(w & ((1 << rest) - 1), rest) if rest >= 5 else None
        if g is None:
            dec.append(s1 | (n1 << 16) | (n1 << 21) | (1 << 26))
        else:
            s2, n2 = g
            dec.append(s1 | (s2 << 8) | (n1 << 16) | ((n1 + n2) << 21) | (2 << 26))
    # the slow path: per length L, the left-justified (32-bit) limit of the codes of
    # length <= L, the first code of length L, and where its symbols start in SYMS
    limit, firstc, offset = [0] * 32, [0] * 32, [0] * 32
    k = 0
    for L in range(32):
        syms = [s for s in order if lens[s] == L]
        offset[L] = k
        if syms:
            firstc[L] = codes[syms[0]][0]
            last = codes[syms[-1]][0]
            limit[L] = (last + 1) << (32 - L)
        else:
            limit[L] = limit[L - 1] if L else 0
            firstc[L] = 0
        k += len(syms)
    return dec, order, limit, firstc, offset


# ---- output ----------------------------------------------------------------------------

def arr(name, ty, vals, per=16, suffix=None):
    suffix = suffix or ty.lower()
    lines = []
    for i in range(0, len(vals), per):
        lines.append("  " + ", ".join(f"{v}{suffix}" if ty != "U8" else f"{v}" for v in vals[i:i + per]))
    return f"const {name}: Array<{ty}, {len(vals)}> = [\n" + ",\n".join(lines) + "\n]\n"


def gen_tables(static, codes):
    cls = [classes(c) for c in range(256)]
    hexv = [int(chr(c), 16) if chr(c) in "0123456789abcdefABCDEF" else 16 for c in range(256)]
    tlo, thi = nibble_tables(lambda c: c in TCHAR)
    llo, lhi = nibble_tables(lambda c: c in TCHAR and not (0x41 <= c <= 0x5A))
    hlo, hhi = nibble_tables(lambda c: (classes(c) & C_HOST) != 0)
    ecls, enxt = ext_tables()

    def vec(name, vals):
        return f"inline fun {name}(): Vec<U8, 16> = Vec<U8, 16>(" + ", ".join(str(v) for v in vals) + ")"
    names = []
    for (n, _) in static:
        if n.encode() not in names:
            names.append(n.encode())
    k = find_hash(names)
    slots = [0] * 128
    for i, (n, _) in enumerate(static):
        h = name_hash(n.encode(), k)
        if slots[h] == 0:
            slots[h] = i + 1
    data = bytearray()
    noff, nlen, voff, vlen = [0], [0], [0], [0]
    for (n, v) in static:
        noff.append(len(data)); data += n.encode(); nlen.append(len(n))
        voff.append(len(data)); data += v.encode(); vlen.append(len(v))
    for a in (noff, nlen, voff, vlen):     # 64 entries: an index & 63 is always inside
        a += [0] * (64 - len(a))
    # how many entries from i on share i's name (Appendix A lists equal names together)
    run = [0] * 64
    for i in range(1, 62):
        last = i
        while last + 1 <= 61 and static[last][0] == static[i - 1][0]:
            last += 1
        run[i] = last - i + 1
    out = [
        "package http\n",
        "// Generated by tools/gen_tables.py from RFC 9110, RFC 9112 and RFC 7541 (Appendix A).",
        "// Do not edit: the laws of src/laws.clvr check every table against its definition.\n",
        "// ---- character classes: CLASS[c] has one bit per class (src/chars.clvr names them) ----\n",
        arr("CLASS", "U8", cls),
        "// the value of a hexadecimal digit, 16 for any other byte",
        arr("HEXV", "U8", hexv),
        "// tchar by two nibble lookups: (TCHAR_LO[c & 15] & TCHAR_HI[c >> 4]) != 0",
        arr("TCHAR_LO", "U8", tlo),
        arr("TCHAR_HI", "U8", thi),
        "// lowercase tchar (no A-Z), the field names of HTTP/2 (RFC 9113 §8.2.1), the same way",
        arr("LTCHAR_LO", "U8", llo),
        arr("LTCHAR_HI", "U8", lhi),
        "// the uri-host [\":\" port] characters (C_HOST), the same way",
        arr("HOST_LO", "U8", hlo),
        arr("HOST_HI", "U8", hhi),
        "// the same tables as vector constants for lookup16 (the scanners of src/chars.clvr), from",
        "// the same numbers as the arrays above (src/laws.clvr proves the arrays)",
        vec("tcharLoVec", tlo), vec("tcharHiVec", thi),
        vec("ltcharLoVec", llo), vec("ltcharHiVec", lhi),
        vec("hostLoVec", hlo), vec("hostHiVec", hhi),
        "",
        "// ---- the chunk-extension DFA (tools/gen_tables.py says how; law ext_dfa_*) ----\n",
        "// the byte classes: 0 other, 1 CR, 2 ';', 3 '=', 4 DQUOTE, 5 '\\\\', 6 OWS, 7 tchar, 8 other qdtext",
        arr("EXT_CLASS", "U8", ecls),
        "// EXT_NEXT[16 * state + class]: the next state (0 .. 8), 9 an error, 10 the end (CR)",
        arr("EXT_NEXT", "U8", enxt),
        "// ---- the HPACK static table (RFC 7541 Appendix A); entries 0, 62 and 63 are unused ----\n",
        arr("ST_DATA", "U8", list(data)),
        arr("ST_NAME_OFF", "U16", noff),
        arr("ST_NAME_LEN", "U8", nlen),
        arr("ST_VAL_OFF", "U16", voff),
        arr("ST_VAL_LEN", "U8", vlen),
        "// the number of entries from each index on that have its name (1 .. 7)",
        arr("ST_RUN", "U8", run),
        f"// the static entries by name: slot staticSlot(name) holds the first index with that",
        f"// name, or 0 (collision-free over the 52 names)",
        f"const ST_K1: U32 = {k[0]}u32",
        f"const ST_K2: U32 = {k[1]}u32",
        f"const ST_K3: U32 = {k[2]}u32",
        f"const ST_SHIFT: U32 = {k[3]}u32",
        arr("ST_SLOT", "U8", slots),
    ]
    return "\n".join(out)


def gen_huff(codes):
    dec, order, limit, firstc, offset = huffman_tables(codes)
    out = [
        "package http\n",
        "// Generated by tools/gen_tables.py from RFC 7541 Appendix B. Do not edit: the laws of",
        "// src/huff_laws.clvr check every table against the code.\n",
        "// the code of every symbol (256 is EOS), right-aligned, and its length in bits",
        arr("HUFF_CODE", "U32", [c for (c, _) in codes], per=8),
        arr("HUFF_LEN", "U8", [n for (_, n) in codes]),
        "// The decode table, indexed by the next 12 bits: bits 0..7 the first symbol, 8..15 the",
        "// second, 16..20 the bits of the first, 21..25 the bits of both, 26..27 how many whole",
        "// symbols the 12 bits start with (0: the first code is longer than 12 bits).",
        arr("HUFF_DEC", "U32", dec, per=8),
        "// the slow path, canonical decoding: the symbols in code order, and per length L the",
        "// left-justified limit of the codes of length <= L, the first code of length L, and",
        "// the index in HUFF_SYMS of its first symbol",
        arr("HUFF_SYMS", "U16", order),
        arr("HUFF_LIMIT", "U64", limit, per=4),
        arr("HUFF_FIRST", "U32", firstc, per=8),
        arr("HUFF_OFFSET", "U16", offset),
    ]
    return "\n".join(out)


def main(argv):
    rfc = argv[1]
    check = "--check" in argv
    static, codes = parse_rfc(rfc)
    files = {
        os.path.join(ROOT, "src", "tables.clvr"): gen_tables(static, codes),
        os.path.join(ROOT, "src", "huff_tables.clvr"): gen_huff(codes),
    }
    bad = 0
    for path, text in files.items():
        if check:
            if not os.path.exists(path) or open(path).read() != text:
                print(f"{os.path.relpath(path, ROOT)} differs from what tools/gen_tables.py makes")
                bad = 1
        else:
            open(path, "w").write(text)
    if not check:
        print("wrote " + ", ".join(os.path.relpath(p, ROOT) for p in files))
    sys.exit(bad)


if __name__ == "__main__":
    main(sys.argv)
