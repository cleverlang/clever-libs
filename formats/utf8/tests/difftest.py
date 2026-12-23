#!/usr/bin/env python3
"""The differential test: generated cases through Clever's C (at -O2 and under ASan/UBSan),
simdutf 9.4.0, simdutf8, the base64 crate and base64-simd (tests/c/driver.cpp), and through
the Wasm builds (tests/wasm/run.mjs), every result compared with the model (tests/model.py).

    tests/difftest.py [--n N] [--seed S] [--san] [--wasm A.wasm,B.wasm] [--keep FILE]

Clever must equal the model on every case: result, error code, position and output. The
references must too, except for the documented classes (docs/DESIGN.md §4), which are
counted and printed:
  b64-ws          simdutf skips ASCII whitespace in Base64 (WHATWG forgiving-base64)
  b64-nopad-opt   the unpadded options are not compared with simdutf (its documented strict mode
                  rejects an unpadded final chunk); the base64 crates are compared there
  b64-errkind     the base64 crates name another kind of error for a rejected input
                  (accept/reject and output are compared exactly)
A difference outside them fails the run and prints the case.
"""
import os
import random
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import model as M  # noqa: E402

RANGES = {
    "ascii": [(0x20, 0x7E), (0x0A, 0x0A)],
    "latin": [(0x20, 0x7E), (0xA0, 0xFF)],
    "cyrillic": [(0x410, 0x44F), (0x20, 0x20)],
    "greek": [(0x391, 0x3C9), (0x20, 0x20)],
    "arabic": [(0x621, 0x64A), (0x20, 0x20)],
    "cjk": [(0x4E00, 0x9FFF), (0x3000, 0x303F)],
    "emoji": [(0x1F300, 0x1F64F), (0x1F900, 0x1F9FF), (0x20, 0x20)],
    "bmp": [(0, 0xD7FF), (0xE000, 0xFFFF)],
    "all": [(0, 0xD7FF), (0xE000, 0x10FFFF)],
    "edges": [(0, 1), (0x7F, 0x80), (0x7FF, 0x800), (0xD7FF, 0xD7FF), (0xE000, 0xE000),
              (0xFFFF, 0x10000), (0x10FFFF, 0x10FFFF)],
}
BAD8 = [b"\x80", b"\xbf", b"\xc0\x80", b"\xc1\xbf", b"\xe0\x80\x80", b"\xe0\x9f\xbf",
        b"\xed\xa0\x80", b"\xed\xbf\xbf", b"\xf0\x80\x80\x80", b"\xf0\x8f\xbf\xbf",
        b"\xf4\x90\x80\x80", b"\xf5\x80\x80\x80", b"\xf8", b"\xff", b"\xfe", b"\xc3",
        b"\xe4\xb8", b"\xf0\x9f\x98", b"\xc3\xa9\xa9", b"\xe4\xb8\xad\x80", b"\xc2\x41",
        b"\xe4\x41\x80", b"\xf0\x9f\x41\x80"]


def scalars(rng, kind, n):
    rs = RANGES[kind]
    out = []
    for _ in range(n):
        lo, hi = rng.choice(rs)
        out.append(rng.randint(lo, hi))
    return out


def enc8(cps):
    return bytes(b for c in cps for b in M.utf8_bytes(c))


def enc16(cps):
    return [u for c in cps for u in M.utf16_units(c)]


def length(rng):
    r = rng.random()
    if r < 0.5:
        return rng.randint(0, 80)
    if r < 0.85:
        return rng.randint(0, 300)
    return rng.randint(300, 3000)


def seam(rng, n):
    """A position near a 16- or 64-byte seam, or the end, or anywhere."""
    if n == 0:
        return 0
    r = rng.random()
    if r < 0.5:
        base = rng.choice([16, 32, 48, 64, 128, 192, 256])
        p = base + rng.randint(-4, 3)
    elif r < 0.7:
        p = n - rng.randint(0, 4)
    else:
        p = rng.randint(0, n)
    return max(0, min(n, p))


def gen_utf8(rng):
    kind = rng.choice(list(RANGES))
    b = enc8(scalars(rng, kind, length(rng) // (1 if kind == "ascii" else 2)))
    r = rng.random()
    if r < 0.35:
        p = seam(rng, len(b))
        b = b[:p] + rng.choice(BAD8) + b[p:]
    elif r < 0.45:
        p = seam(rng, len(b))
        b = b[:p]  # may cut a character
    elif r < 0.52:
        b = bytes(rng.randrange(256) for _ in range(length(rng)))
    elif r < 0.58 and b:
        b = bytearray(b)
        b[seam(rng, len(b) - 1)] = rng.randrange(256)
        b = bytes(b)
    return b


def gen_utf16(rng):
    kind = rng.choice(list(RANGES))
    s = enc16(scalars(rng, kind, length(rng) // 2))
    r = rng.random()
    if r < 0.35:
        p = seam(rng, len(s))
        s = s[:p] + rng.choice([[0xD800], [0xDBFF], [0xDC00], [0xDFFF], [0xDC00, 0xD800],
                                [0xD800, 0xD800], [0xD83D, 0x41], [0xDBFF, 0xE000]]) + s[p:]
    elif r < 0.45:
        s = s[:seam(rng, len(s))]
    elif r < 0.52:
        s = [rng.randrange(65536) for _ in range(length(rng) // 2)]
    return s


def gen_utf32(rng):
    kind = rng.choice(list(RANGES))
    s = scalars(rng, kind, length(rng) // 2)
    if rng.random() < 0.4:
        p = seam(rng, len(s))
        s = s[:p] + [rng.choice([0xD800, 0xDFFF, 0x110000, 0x7FFFFFFF, 0xFFFFFFFF, 0x80000000,
                                 0x10FFFF + rng.randint(1, 1 << 20)])] + s[p:]
    return s


B64_BAD = [b"=", b"*", b"\x80", b" ", b"\n", b"\xff", b"-", b"_", b"+", b"/", b"==", b"A", b"\x00"]


def gen_b64(rng, opt):
    raw = bytes(rng.randrange(256) for _ in range(length(rng)))
    t = bytes(M.b64_encode(raw, opt, 1 << 30)[2])
    r = rng.random()
    if r < 0.15 and t:
        p = seam(rng, len(t) - 1)
        t = t[:p] + rng.choice(B64_BAD) + t[p + 1:]
    elif r < 0.25 and t:
        p = seam(rng, len(t))
        t = t[:p] + rng.choice(B64_BAD) + t[p:]
    elif r < 0.35:
        t = t[:seam(rng, len(t))]
    elif r < 0.45 and t:
        # another last character: non-canonical trailing bits, or another padding
        e = len(t.rstrip(b"="))
        if e:
            a = M.b64_alphabet(opt)
            t = t[:e - 1] + bytes([rng.choice(a)]) + t[e:]
    elif r < 0.5:
        t = t + rng.choice([b"=", b"==", b"A", b"AA", b"AAA", b"AAAA"])
    elif r < 0.55:
        t = t.rstrip(b"=") if b64_pad(opt) else t + b"=" * rng.randint(1, 2)
    return t


def b64_pad(opt):
    return opt in (0, 3)


UNIT = {1: 2, 5: 2, 12: 2, 2: 4, 6: 4, 13: 4}


def gen_case(rng):
    op = rng.choice([0, 0, 1, 2, 3, 3, 4, 5, 5, 6, 7, 8, 9, 10, 10, 11, 12, 13, 14, 15])
    opt = rng.randrange(4)
    if op in (0, 3, 4, 11):
        data = gen_utf8(rng)
    elif op == 8:
        k = rng.choice(["latin", "ascii", "cyrillic", "edges"])
        data = enc8(scalars(rng, k, length(rng) // 2))
        if rng.random() < 0.3:
            data = gen_utf8(rng)
    elif op in (1, 5, 12):
        data = gen_utf16(rng)
    elif op in (2, 6, 13):
        data = gen_utf32(rng)
    elif op in (7, 14):
        data = bytes(rng.randrange(256) if rng.random() < 0.5 else rng.randrange(128) for _ in range(length(rng)))
    elif op == 9:
        data = bytes(rng.randrange(256) for _ in range(length(rng)))
    elif op == 10:
        data = gen_b64(rng, opt)
    else:
        data = bytes(rng.randrange(256) for _ in range(rng.randint(0, 40))) if rng.random() < 0.5 \
            else bytes(M.b64_encode(bytes(rng.randint(0, 9)), opt, 99)[2])
    if op in (11, 12, 13, 14):
        # the length functions are compared on valid input only
        if op == 11 and M.validate_utf8(data)[0]:
            data = enc8(scalars(rng, "all", len(data) // 3))
        if op == 12 and M.validate_utf16(data)[0]:
            data = enc16(scalars(rng, "all", len(data) // 2))
        if op == 13 and M.validate_utf32(data)[0]:
            data = scalars(rng, "all", len(data))
    full = need(op, opt, data)
    r = rng.random()
    cap = full if r < 0.5 else rng.randint(0, full + 2)
    if r > 0.7 and 3 <= op <= 10:
        # just enough room, or a little less or more: where the vector loops hand over
        code, size, _ = expect(op, opt, 1 << 40, data)
        if code == 0:
            cap = max(0, size + rng.choice([-1, 0, 0, 0, 1, rng.randint(-70, 70)]))
    return op, opt, cap, data


def seam_cases():
    """A surrogate pair across the end of a vector block or run, then an error or none."""
    out = []
    for seam_at in (8, 16, 32, 64, 128, 512, 1024):
        for bad_at in (None, 1, 2, 17, 70, 300):
            for bad in (0xD800, 0xDC00):
                s = [0x61] * (seam_at - 1) + [0xD83D, 0xDE00] + [0x4E2D, 0x61] * 200
                if bad_at is not None:
                    s[seam_at + bad_at] = bad
                out += [(1, 0, 0, s), (5, 0, 3 * len(s), s)]
    return out


def need(op, opt, data):
    n = len(data)
    return {3: n, 4: n, 5: 3 * n, 6: 4 * n, 7: 2 * n, 8: n,
            9: M.b64_encoded_len(n, opt), 10: M.b64_decoded_len(data, opt)}.get(op, 0)


def expect(op, opt, cap, data):
    big = 1 << 40
    f = {0: lambda: M.validate_utf8(data), 1: lambda: M.validate_utf16(data),
         2: lambda: M.validate_utf32(data), 3: lambda: M.utf8_to_utf16(data, cap),
         4: lambda: M.utf8_to_utf32(data, cap), 5: lambda: M.utf16_to_utf8(data, cap),
         6: lambda: M.utf32_to_utf8(data, cap), 7: lambda: M.latin1_to_utf8(data, cap),
         8: lambda: M.utf8_to_latin1(data, cap), 9: lambda: M.b64_encode(data, opt, cap),
         10: lambda: M.b64_decode(data, opt, cap)}
    if op in f:
        code, v, out = f[op]()
        unit = {3: 2, 4: 4}.get(op, 1)
        h = fnv(out, unit) if (out is not None and code == 0) else 0
        return code, v, h
    if op == 11:
        return 0, sum(len(M.utf16_units(c)) for _, c in M.utf8_chars(data)), 0
    if op == 12:
        return 0, sum(len(M.utf8_bytes(c)) for _, c in M.utf16_chars(data)), 0
    if op == 13:
        return 0, sum(len(M.utf8_bytes(c)) for _, c in M.utf32_chars(data)), 0
    if op == 14:
        return 0, sum(len(M.utf8_bytes(c)) for c in data), 0
    return 0, M.b64_encoded_len(len(data), opt), 0


def fnv(units, unit):
    h = 0xcbf29ce484222325
    for u in units:
        for k in range(unit):
            h ^= (u >> (8 * k)) & 255
            h = (h * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h


def pack(cases):
    out = bytearray()
    for op, opt, cap, data in cases:
        u = UNIT.get(op, 1)
        out += struct.pack("<BBHII", op, opt, 0, cap, len(data))
        if u == 1:
            out += bytes(data)
        else:
            out += struct.pack("<%d%s" % (len(data), "H" if u == 2 else "I"), *data)
    return bytes(out)


def parse(line):
    parts = line.split()
    res = {}
    for p in parts[1:]:
        t, rest = p.split("=", 1)
        code, v, h = rest.split(":")
        res.setdefault(t, []).append((int(code), int(v), int(h, 16)))
    return int(parts[0]), res


def py_utf8_error(b):
    try:
        b.decode("utf-8")
        return None
    except UnicodeDecodeError as e:
        return e.start, (0 if e.reason == "unexpected end of data" else e.end - e.start)


def check(cases, lines, who, classes, fails, refs=True):
    for line in lines:
        i, res = parse(line)
        op, opt, cap, data = cases[i]
        want = expect(op, opt, cap, data)
        c = res.get("C", [None])[0]
        if "X" in res:
            fails.append((who, "X (a write outside dst)", i, want, c))
        if c != want:
            fails.append((who, "C", i, want, c))
        if op == 15 and res.get("D", [None])[0] != (0, M.b64_decoded_len(data, opt), 0):
            fails.append((who, "D", i, (0, M.b64_decoded_len(data, opt), 0), res.get("D")))
        if not refs:
            continue
        s = res.get("S", [None])[0]
        if s is not None and op not in (10, 15):
            ws = expect(op, opt, 1 << 40, data)
            if op in (7, 9) or op >= 11:
                ws = (ws[0], ws[1], ws[2] if op in (7, 9) else 0)
            if s != ws:
                fails.append((who, "S", i, ws, s))
        if op == 15 and s != (0, M.b64_encoded_len(len(data), opt), 0):
            fails.append((who, "S", i, M.b64_encoded_len(len(data), opt), s))
        if op == 10:
            m = M.b64_decode(data, opt, 1 << 40)
            mh = (m[0], m[1], fnv(m[2], 1) if m[0] == 0 else 0)
            if not b64_pad(opt):
                classes["b64-nopad-opt"] += 1
            elif s != mh:
                if any(ch in b" \t\n\r\x0c" for ch in data):
                    classes["b64-ws"] += 1
                else:
                    fails.append((who, "S", i, mh, s))
            for t in ("B", "M"):
                r = res[t][0]
                if (r[0] == 0) != (m[0] == 0) or (r[0] == 0 and (r[1], r[2]) != (mh[1], mh[2])):
                    fails.append((who, t, i, mh, r))
                elif r[0] != 0:
                    classes["b64-errkind"] += 0 if kind_ok(t, r, m) else 1
        if op == 9:
            for t in ("B", "M"):
                r = res[t][0]
                ws = expect(9, opt, 1 << 40, data)
                if r != ws:
                    fails.append((who, t, i, ws, r))
        if op == 0:
            f = res["F"]
            ok = want[0] == 0
            if (f[0][0] == 0) != ok or len(f) != 1:
                fails.append((who, "F", i, want, f))
            elif not ok:
                pe = py_utf8_error(bytes(data))
                if pe is None or f[0][1] != want[1] or f[0][1] != pe[0] or f[0][2] != pe[1]:
                    fails.append((who, "F", i, (want, pe), f))


def kind_ok(t, r, m):
    if t == "M":
        return True  # base64-simd reports no kind
    code = m[0]
    return (code == M.INVALID_B64 and r[0] in (-1, -4)) or (code == M.B64_REMAINDER and r[0] in (-2, -4)) \
        or (code == M.B64_EXTRA_BITS and r[0] == -3)


def main(argv):
    n = int(argv[argv.index("--n") + 1]) if "--n" in argv else 2000
    seed = int(argv[argv.index("--seed") + 1]) if "--seed" in argv else 1
    rng = random.Random(seed)
    cases = [gen_case(rng) for _ in range(n)] + seam_cases()
    n = len(cases)
    tmp = argv[argv.index("--keep") + 1] if "--keep" in argv else tempfile.mktemp(suffix=".cases")
    with open(tmp, "wb") as f:
        f.write(pack(cases))
    classes = {"b64-ws": 0, "b64-nopad-opt": 0, "b64-errkind": 0}
    fails = []
    runs = [("c", [os.path.join(ROOT, "out/test/driver"), tmp], True)]
    if "--san" in argv:
        runs.append(("san", [os.path.join(ROOT, "out/test/driver-san"), tmp], False))
        runs.append(("x86", [os.path.join(ROOT, "out/test/driver-x86"), tmp], False))
    if "--wasm" in argv:
        for w in argv[argv.index("--wasm") + 1].split(","):
            runs.append((os.path.basename(w), ["node", "--no-maglev", os.path.join(HERE, "wasm/run.mjs"), w, tmp], False))
    for who, cmd, refs in runs:
        p = subprocess.run(cmd, capture_output=True, text=True)
        if p.returncode != 0:
            print("FAIL %s: exit %d\n%s" % (who, p.returncode, p.stderr[-3000:]))
            return 1
        lines = p.stdout.strip("\n").split("\n") if n else []
        if len(lines) != n:
            print("FAIL %s: %d lines for %d cases" % (who, len(lines), n))
            return 1
        check(cases, lines, who, classes, fails, refs)
    if "--keep" not in argv:
        os.unlink(tmp)
    by = {}
    for who, t, i, want, got in fails:
        by.setdefault((who, t), []).append((i, want, got))
    for (who, t), fs in sorted(by.items()):
        print("FAIL %s/%s: %d cases" % (who, t, len(fs)))
        for i, want, got in fs[:5]:
            op, opt, cap, data = cases[i]
            print("   case %d op %d opt %d cap %d len %d: want %s got %s\n      %r" %
                  (i, op, opt, cap, len(data), want, got, bytes(data[:120]) if UNIT.get(op, 1) == 1 else data[:60]))
    print("difftest seed %d: %d cases x %d builds; classes %s; %d failures" %
          (seed, n, len(runs), " ".join("%s=%d" % kv for kv in classes.items()), len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
