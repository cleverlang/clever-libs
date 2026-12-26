"""Exact byte vectors (written out from the specification), every prefix of each, and the
error rules. Expected bytes are never taken from the codec."""
import struct
import sys

import model as M
from lib import L, encode, heap, put, raw, words

BIG = 2 ** 63
checks = 0


def eq(got, want, what):
    global checks
    checks += 1
    if got != want:
        sys.exit(f"vectors: {what}: got {got!r:.200}, want {want!r:.200}")


def err(code, pos):
    return BIG | code << 48 | pos


H = bytes.fromhex
# (name, put, arguments, expected bytes, size_* arguments, (getter, expected words))
V = [("nil", "nil", (), H("c0"), (), ("nil", [])),
     ("false", "bool", (False,), H("c2"), (), ("bool", [0])),
     ("true", "bool", (True,), H("c3"), (), ("bool", [1])),
     ("true from 255", "bool", (255,), H("c3"), (), ("bool", [1]))]

for v, hx in [(0, "00"), (1, "01"), (127, "7f"), (128, "cc80"), (255, "ccff"), (256, "cd0100"), (65535, "cdffff"),
              (65536, "ce00010000"), (2 ** 32 - 1, "ceffffffff"), (2 ** 32, "cf0000000100000000"),
              (2 ** 63 - 1, "cf7fffffffffffffff"), (2 ** 63, "cf8000000000000000"), (2 ** 64 - 1, "cfffffffffffffffff")]:
    V.append((f"uint {v}", "uint", (v,), H(hx), (v,), ("uint", [v])))
for v, hx in [(0, "00"), (127, "7f"), (128, "cc80"), (2 ** 63 - 1, "cf7fffffffffffffff"), (-1, "ff"), (-32, "e0"),
              (-33, "d0df"), (-128, "d080"), (-129, "d1ff7f"), (-32768, "d18000"), (-32769, "d2ffff7fff"),
              (-2 ** 31, "d280000000"), (-2 ** 31 - 1, "d3ffffffff7fffffff"), (-2 ** 63, "d38000000000000000")]:
    V.append((f"int {v}", "int", (v,), H(hx), (v,), ("int", [v % 2 ** 64])))

# -0.0, +-inf, quiet and signalling NaNs with payloads, subnormals
for bits in (0, 0x80000000, 0x3F800000, 0x7F800000, 0xFF800000, 0x7FC00000, 0x7FC12345, 0x7F800001, 0xFFFFFFFF, 1, 0x807FFFFF):
    V.append((f"f32 {bits:08x}", "f32", (bits,), b"\xca" + bits.to_bytes(4, "big"), (), ("f32", [bits])))
for bits in (0, 1 << 63, 0x3FF0000000000000, 0x7FF0000000000000, 0xFFF0000000000000, 0x7FF8000000000000,
             0x7FF8DEADBEEF0001, 0x7FF0000000000001, 2 ** 64 - 1, 1, 0x800FFFFFFFFFFFFF):
    V.append((f"f64 {bits:016x}", "f64", (bits,), b"\xcb" + bits.to_bytes(8, "big"), (), ("f64", [bits])))

for n, head, bhead in [(0, "a0", "c400"), (1, "a1", "c401"), (31, "bf", "c41f"), (32, "d920", "c420"),
                       (255, "d9ff", "c4ff"), (256, "da0100", "c50100"), (65535, "daffff", "c5ffff"),
                       (65536, "db00010000", "c600010000")]:
    s = bytes(97 + i % 26 for i in range(n))
    V.append((f"str {n}", "str", (s,), H(head) + s, (n,), ("str", [len(H(head)), n])))
    V.append((f"bin {n}", "bin", (s,), H(bhead) + s, (n,), ("bin", [len(H(bhead)), n])))
utf = "é€\U0001F600\x00".encode()
V.append(("str multibyte", "str", (utf,), H("aa") + utf, (len(utf),), ("str", [1, len(utf)])))

for n, head, mhead in [(0, "90", "80"), (1, "91", "81"), (15, "9f", "8f"), (16, "dc0010", "de0010"),
                       (65535, "dcffff", "deffff"), (65536, "dd00010000", "df00010000")]:
    V.append((f"array {n}", "array", (n,), H(head), (n,), ("array", [n])))
    V.append((f"map {n}", "map", (n,), H(mhead), (n,), ("map", [n])))

for n, head in [(0, "c700"), (1, "d4"), (2, "d5"), (3, "c703"), (4, "d6"), (5, "c705"), (8, "d7"), (16, "d8"),
                (17, "c711"), (255, "c7ff"), (256, "c80100"), (65536, "c900010000")]:
    for ty, tb in ((5, "05"), (-128, "80")):
        p = bytes(i % 251 for i in range(n))
        h = H(head) + H(tb)
        V.append((f"ext {n} type {ty}", "ext", (ty, p), h + p, (n,), ("ext", [ty % 2 ** 64, len(h), n])))

for sec, ns, hx in [
        (0, 0, "d6ff00000000"), (1, 0, "d6ff00000001"), (2 ** 32 - 1, 0, "d6ffffffffff"),
        (2 ** 32, 0, "d7ff0000000100000000"), (0, 1, "d7ff0000000400000000"),
        (2 ** 34 - 1, 999999999, "d7ffee6b27ffffffffff"), (2 ** 34 - 1, 0, "d7ff00000003ffffffff"),
        (2 ** 34, 0, "c70cff000000000000000400000000"), (-1, 0, "c70cff00000000ffffffffffffffff"),
        (-1, 999999999, "c70cff3b9ac9ffffffffffffffffff"), (-2 ** 63, 5, "c70cff000000058000000000000000"),
        (2 ** 63 - 1, 0, "c70cff000000007fffffffffffffff")]:
    V.append((f"timestamp {sec} {ns}", "timestamp", (sec, ns), H(hx), (sec, ns), ("timestamp", [sec % 2 ** 64, ns])))


# (input, code, position) for skip and validate with no count limit. TRUNCATED only when more
# input, within 2^31-1 bytes, can complete the value.
TRUTHFUL = [
    ("92c1", M.MARKER, 1), ("dd0000ffffc1", M.MARKER, 5), ("ddffffffffc1", M.TOO_LARGE, 0),
    ("92c0", M.TRUNCATED, 2), ("81c0", M.TRUNCATED, 2), ("dcffffc0c0", M.TRUNCATED, 5),
    ("dbffffffff", M.TOO_LARGE, 0), ("c6ffffffff", M.TOO_LARGE, 0), ("c9ffffffff00", M.TOO_LARGE, 0),
    ("ddffffffff", M.TOO_LARGE, 0), ("dfffffffff", M.TOO_LARGE, 0), ("ddff", M.TOO_LARGE, 0),
    ("dbff", M.TOO_LARGE, 0), ("dd7f", M.TRUNCATED, 0), ("dd80", M.TOO_LARGE, 0),
    # 5 header bytes and one byte per element against 2^31-1
    ("dd7ffffffa", M.TRUNCATED, 5), ("dd7ffffffb", M.TOO_LARGE, 0),
    ("df3ffffffd", M.TRUNCATED, 5), ("df3ffffffe", M.TOO_LARGE, 0),
    # the outer containers' remaining elements count too
    ("92dd7ffffff8", M.TRUNCATED, 6), ("92dd7ffffff9", M.TOO_LARGE, 1),
    ("92db7ffffff8", M.TRUNCATED, 1), ("92db7ffffff9", M.TOO_LARGE, 1),
    ("dd7ffffffacf0000000000000000", M.TOO_LARGE, 5),
]


def exact():
    for name, op, args, want, sargs, (getter, gw) in V:
        container = op in ("array", "map")
        eq(encode(op, *args), want, name)
        eq(getattr(L, "size_" + op)(*sargs), len(want), name + " size")
        # exactly enough room succeeds, one byte less writes nothing
        r, buf = put(op, *args, size=len(want) + 2, off=2)
        eq((r, buf), (len(want), b"\xaa\xaa" + want), name + " exact room")
        r, buf = put(op, *args, size=len(want) + 1, off=2)
        eq((r, buf), (err(M.OUTPUT, 2), b"\xaa" * (len(want) + 1)), name + " short")
        src = raw(want)
        out = words(4, 7)
        g = getattr(L, "get_" + getter)
        r = g(src, len(want), 0) if getter == "nil" else g(src, len(want), 0, out, 4)
        eq(r, len(want), name + " get")
        eq(list(out[:len(gw)]), gw, name + " get words")
        eq(list(out[len(gw):]), [7] * (4 - len(gw)), name + " get wrote extra")
        tok = words()
        eq(L.next(src, len(want), 0, tok, 4), len(want), name + " next")
        eq(list(tok), list(M.item(want, 0)[1:]), name + " token")
        if not container:
            eq(L.skip(src, len(want), 0, 64), len(want), name + " skip")
            eq(L.validate(src, len(want), 0, 0, 0, 1), len(want), name + " validate")


def cuts(n):
    """The prefix lengths of an n-byte value to try. All of them, except that without --full a
    long value is sampled: a prefix of a container is walked item by item, so all is quadratic."""
    if n <= 5000 or "--full" in sys.argv:
        return range(n)
    return sorted({*range(300), *range(n - 300, n), *range(300, n - 300, 101)})


def wholes():
    """(name, a complete value, its typed getter or None): what the prefix tests cut."""
    whole = [(name, want, getter) for name, op, _, want, _, (getter, _) in V if op not in ("array", "map")]
    # containers, complete: their elements (nil) follow the header
    for name, op, args, want, _, (getter, _) in V:
        if op in ("array", "map"):
            whole.append((name + " filled", want + b"\xc0" * (args[0] * (2 if op == "map" else 1)), None))
    nested = H("95") + H("82a16b91c3a178d30000000000000001") + H("a26869") + H("cd0102") + H("d6ff00000001") + H("c70105aa")
    whole.append(("nested", nested, None))
    return whole


def prefixes():
    """Every proper prefix of each vector is TRUNCATED, for every reader that accepts the whole."""
    out, n_prefix, whole = words(), 0, wholes()
    for name, data, getter in whole:
        src = raw(data)
        eq(L.skip(src, len(data), 0, 64), len(data), name + " whole skip")
        eq(L.validate(src, len(data), 0, 64, 2 ** 40, 1), len(data), name + " whole validate")
        g = getattr(L, "get_" + getter) if getter else None
        for k in cuts(len(data)):
            with heap(data[:k]) as cut:  # exactly k bytes (tests/fuzz.c does this under ASan)
                for what, r in [("skip", L.skip(cut, k, 0, 64)), ("validate", L.validate(cut, k, 0, 64, 2 ** 40, 0))]:
                    eq(r >> 48, BIG >> 48 | M.TRUNCATED, f"{name} prefix {k} {what}")
                if g:
                    r = g(cut, k, 0) if getter == "nil" else g(cut, k, 0, out, 4)
                    eq(r, err(M.TRUNCATED, 0), f"{name} prefix {k} get")
                    eq(L.next(cut, k, 0, out, 4), err(M.TRUNCATED, 0), f"{name} prefix {k} next")
            n_prefix += 1
    return n_prefix


def utf8_pairs():
    """Every first and second byte, the character completed with continuation bytes, against
    Python's UTF-8 decoder: a wrong table entry rejects or admits some pair."""
    n = 0
    for lead in range(256):
        tail = b"\x80" * (2 if 0xF0 <= lead else 1 if 0xE0 <= lead else 0)
        for second in range(256):
            payload = b"x" * (second % 17) + bytes([lead, second]) + (tail if lead >= 0xC0 else b"")
            try:
                payload.decode("utf-8")
                want = True
            except UnicodeDecodeError:
                want = False
            d = M.str_header(len(payload)) + payload
            r = L.validate(raw(d), len(d), 0, 0, 0, 1)
            eq(r, len(d) if want else err(M.UTF8, 0), f"utf8 pair {lead:02x} {second:02x}")
            n += 1
    return n


def utf8_long():
    """Long spans: the all-ASCII shortcut takes 64 bytes a step and ends on the last 64."""
    for n in (63, 64, 65, 127, 128, 129, 200):
        for at in range(n):
            for bad in (b"\x80", b"\xc3"):
                s = b"a" * at + bad + b"a" * (n - at - 1)
                d = (bytes([0xD9, n])) + s
                eq(L.validate(raw(d), len(d), 0, 64, 99, 0), err(M.UTF8, 0), f"utf8 long {n} {at} {bad}")
                eq(put("str", s)[0], err(M.UTF8, 0), f"utf8 long put {n} {at} {bad}")
            if at + 2 <= n:
                s = b"a" * at + "é".encode() + b"a" * (n - at - 2)
                d = bytes([0xD9, n]) + s
                eq(L.validate(raw(d), len(d), 0, 64, 99, 0), len(d), f"utf8 long good {n} {at}")


def rules():
    out = words()

    def call(f, data, *a):
        return getattr(L, f)(raw(data), len(data), *a)

    def get(f, data, pos=0):
        return call("get_" + f, data, pos, out, 4)

    # helpers
    eq((L.is_error(5), L.is_error(err(3, 9)), L.error_code(err(3, 9)), L.error_pos(err(3, 9)), L.error_code(5), L.error_pos(5)),
       (False, True, 3, 9, 0, 0), "error helpers")
    # marker, position
    eq(call("skip", H("c1"), 0, 64), err(M.MARKER, 0), "c1")
    eq(call("next", H("00c1"), 1, out, 4), err(M.MARKER, 1), "c1 at 1")
    eq(call("skip", H("920 0c1".replace(" ", "")), 0, 64), err(M.MARKER, 2), "nested c1")
    eq(call("next", H("c0"), 1, out, 4), err(M.TRUNCATED, 1), "pos == len")
    eq(call("next", H("c0"), 2 ** 64 - 1, out, 4), err(M.TOO_LARGE, 2 ** 48 - 1), "pos huge")
    eq(call("skip", H("c0"), 2 ** 31 - 2, 64), err(M.TRUNCATED, 2 ** 31 - 2), "pos below the limit")
    eq(call("skip", H("c0"), 2 ** 31 - 1, 64), err(M.TOO_LARGE, 2 ** 31 - 1), "pos at the limit")
    # type and range
    for f, data in [("nil", "c2"), ("bool", "c0"), ("uint", "cb0000000000000000"), ("int", "a0"), ("f32", "cb0000000000000000"),
                    ("f64", "ca00000000"), ("str", "c400"), ("bin", "a0"), ("array", "80"), ("map", "90"), ("ext", "c400"),
                    ("timestamp", "d40100"), ("timestamp", "c0")]:
        r = call("get_nil", H(data), 0) if f == "nil" else get(f, H(data))
        eq(r, err(M.TYPE, 0), f"type {f} {data}")
    eq(get("uint", H("ff")), err(M.RANGE, 0), "negative as uint")
    eq(get("uint", H("d3ffffffffffffffff")), err(M.RANGE, 0), "negative i64 as uint")
    eq(get("int", H("cf8000000000000000")), err(M.RANGE, 0), "2^63 as int")
    # every marker, with bytes enough behind it: a getter of another family is TYPE
    for m in range(256):
        d = bytes([m]) + bytes(40)  # zeros: every length field says 0
        for f, family in [("str", [*range(0xA0, 0xC0), 0xD9, 0xDA, 0xDB]),
                          ("uint", [*range(0x80), *range(0xCC, 0xD4), *range(0xE0, 0x100)])]:
            if m not in family and m != 0xC1:
                eq(get(f, d), err(M.TYPE, 0), f"get_{f} of marker {m:02x}")
    # non-minimal integers
    for data, v in [("cc05", 5), ("cd0005", 5), ("ce00000005", 5), ("cf0000000000000005", 5), ("d005", 5), ("d10005", 5),
                    ("d200000005", 5), ("d30000000000000005", 5), ("d0ff", -1), ("d1ffff", -1), ("d2ffffffff", -1),
                    ("d3ffffffffffffffff", -1)]:
        d = H(data)
        eq((get("int", d), out[0]), (len(d), v % 2 ** 64), "get_int " + data)
        eq((call("next", d, 0, out, 4), out[0], out[1]), (len(d), M.UINT if v >= 0 else M.INT, v % 2 ** 64), "token " + data)
        if v >= 0:
            eq((get("uint", d), out[0]), (len(d), v), "get_uint " + data)
    # result slice too small: nothing written
    for f, data, need in [("bool", "c3", 1), ("uint", "05", 1), ("str", "a0", 2), ("ext", "d40500", 3), ("timestamp", "d6ff00000001", 2)]:
        small = words(4, 7)
        eq(getattr(L, "get_" + f)(raw(H(data)), len(H(data)), 0, small, need - 1), err(M.OUTPUT, 0), "small " + f)
        eq(list(small), [7] * 4, "small untouched " + f)
    small = words(4, 7)
    eq(L.next(raw(H("c0")), 1, 0, small, 3), err(M.OUTPUT, 0), "small tok")
    eq(list(small), [7] * 4, "small tok untouched")
    # UTF-8: next and skip do not look, get_str and validate do
    for bad in ["80", "c0af", "c1bf", "e08080", "eda080", "f0808080", "f4908080", "f5808080", "ff", "c2", "e282", "f09f98", "c241"]:
        for pad in (0, 13, 14, 15, 16, 17, 31, 64):
            payload = b"x" * pad + H(bad)
            d = M.str_header(len(payload)) + payload
            eq(get("str", d), err(M.UTF8, 0), f"utf8 get {bad} {pad}")
            eq(call("validate", d, 0, 64, 99, 0), err(M.UTF8, 0), f"utf8 validate {bad} {pad}")
            eq(call("validate", d, 0, 64, 99, 2), len(d), f"utf8 off {bad} {pad}")
            eq(call("skip", d, 0, 64), len(d), f"utf8 skip {bad} {pad}")
            eq(put("str", payload)[0], err(M.UTF8, 0), f"utf8 put {bad} {pad}")
            eq(put("str", payload)[1], b"\xaa" * (1 << 17), f"utf8 put wrote {bad}")
            eq(put("bin", payload)[0], len(M.bin_header(len(payload))) + len(payload), f"bin takes {bad}")
    # streaming headers
    for n in (0, 31, 32, 255, 256, 65535, 65536, 2 ** 31, 2 ** 32 - 1):
        for op, model in (("str_header", M.str_header), ("bin_header", M.bin_header), ("array", M.array_header), ("map", M.map_header)):
            eq(encode(op, n), model(n), f"{op} {n}")
            eq(getattr(L, "size_" + op)(n), len(model(n)), f"size {op} {n}")
    # lengths the wire cannot hold; inputs and buffers over 2^31-1
    for op in ("str_header", "bin_header", "array", "map"):
        eq(put(op, 2 ** 32, off=4)[0], err(M.LENGTH, 4), op + " 2^32")
        eq(put(op, 2 ** 32, off=4)[1], b"\xaa" * (1 << 17), op + " wrote")
        eq(getattr(L, "size_" + op)(2 ** 32), err(M.LENGTH, 0), "size " + op)
    for op in ("str", "bin", "ext"):
        size = getattr(L, "size_" + op)
        eq((size(2 ** 31), size(2 ** 32), size(2 ** 64 - 1)), (err(M.TOO_LARGE, 0), err(M.LENGTH, 0), err(M.LENGTH, 0)), "size " + op)
    one = raw(b"\x00")
    huge = 2 ** 31
    eq(L.skip(one, huge, 0, 64), err(M.TOO_LARGE, 0), "skip too large")
    eq(L.validate(one, huge, 0, 64, 1, 0), err(M.TOO_LARGE, 0), "validate too large")
    eq(L.next(one, huge, 0, out, 4), err(M.TOO_LARGE, 0), "next too large")
    eq(L.put_nil(one, huge, 0), err(M.TOO_LARGE, 0), "put too large")
    eq(L.put_array(one, huge, 0, 1), err(M.TOO_LARGE, 0), "put array too large")
    eq(L.put_timestamp(one, huge, 0, 0, 0), err(M.TOO_LARGE, 0), "put ts too large")
    buf = (raw(b"\xaa" * 8))
    for r in (L.put_str(buf, 8, 0, one, huge), L.put_bin(buf, 8, 0, one, huge), L.put_ext(buf, 8, 0, 1, one, huge)):
        eq((r, bytes(buf)), (err(M.TOO_LARGE, 0), b"\xaa" * 8), "source too large")
    # offsets past the end
    for off in (8, 9, 2 ** 63, 2 ** 64 - 1):
        eq(L.put_uint(buf, 8, off, 1), err(M.OUTPUT, off % 2 ** 48), f"off {off}")
        eq(bytes(buf), b"\xaa" * 8, "off wrote")
    # huge declared lengths and counts
    for d, code, at in TRUTHFUL:
        eq(call("skip", H(d), 0, 64), err(code, at), "skip " + d)
        eq(call("validate", H(d), 0, 64, 2 ** 40, 0), err(code, at), "validate " + d)
    # DEPTH and COUNT come before TOO_LARGE and TRUNCATED, even from a cut-short header
    for d in ["90", "dc", "dc00", "ddffffffff", "81", "df"]:
        eq(call("skip", H(d), 0, 0), err(M.DEPTH, 0), "depth, header " + d)
    eq(call("validate", H("ddff"), 0, 8, 10, 0), err(M.COUNT, 0), "count from a cut-short header")
    eq(call("validate", H("91de01"), 0, 8, 255, 0), err(M.COUNT, 1), "count from a cut-short inner header")
    eq(call("validate", H("91de00"), 0, 8, 255, 0), err(M.TRUNCATED, 1), "count may still fit")
    # single-item readers: only the item's own header and payload count
    for f, d, code in [("str", "db7ffffffa", M.TRUNCATED), ("str", "db7ffffffb", M.TOO_LARGE),
                       ("str", "dbff", M.TOO_LARGE), ("str", "db7f", M.TRUNCATED), ("bin", "c6ffffffff", M.TOO_LARGE),
                       ("array", "dd", M.TRUNCATED), ("array", "ddff", M.TRUNCATED)]:
        eq(get(f, H(d)), err(code, 0), f"get_{f} {d}")
        eq(call("next", H(d), 0, out, 4), err(code, 0), "next " + d)
    eq(get("array", H("ddffffffff")), 5, "a header alone may declare anything")
    # the two documented exceptions: cut short and already beyond repair
    eq(call("validate", H("a3ff"), 0, 8, 8, 0), err(M.TRUNCATED, 0), "cut-short bad UTF-8")
    eq(call("validate", H("d7ffffffffff"), 0, 8, 8, 0), err(M.TRUNCATED, 0), "cut-short bad timestamp")
    # depth
    for depth in (1, 2, 64, 128):
        d = b"\x91" * depth + b"\xc0"
        eq(call("skip", d, 0, depth), len(d), f"depth {depth}")
        eq(call("skip", d, 0, depth - 1), err(M.DEPTH, depth - 1), f"depth {depth} over")
        e = b"\x91" * (depth - 1) + b"\x80"
        eq(call("skip", e, 0, depth), len(e), f"empty map depth {depth}")
        eq(call("skip", e, 0, depth - 1), err(M.DEPTH, depth - 1), f"empty map depth {depth} over")
    eq(call("skip", b"\x90", 0, 0), err(M.DEPTH, 0), "depth 0 empty array")
    eq(call("skip", b"\x91" * 129 + b"\xc0", 0, 128), err(M.DEPTH, 128), "129 deep")
    eq(call("skip", b"\xc0", 0, 129), err(M.CONFIG, 0), "max depth 129")
    eq(call("validate", b"\xc0", 0, 129, 1, 0), err(M.CONFIG, 0), "validate max depth 129")
    eq(call("validate", b"\xc0", 0, 1, 1, 4), err(M.CONFIG, 0), "unknown flag")
    eq(call("validate", b"\xc0", 0, 1, 1, 2 ** 63), err(M.CONFIG, 0), "unknown high flag")
    # siblings after deep branches
    d = H("93") + b"\x91" * 127 + H("c0") + H("8101 9192c0c0".replace(" ", "")) + H("05")
    eq(call("skip", d, 0, 128), len(d), "siblings")
    # counts
    eq(call("validate", H("92c0c0"), 0, 8, 2, 1), 3, "count at limit")
    eq(call("validate", H("92c0c0"), 0, 8, 1, 1), err(M.COUNT, 0), "count over")
    eq(call("validate", H("820000 0000".replace(" ", "")), 0, 8, 2, 1), 5, "map counts entries")
    eq(call("validate", H("91920000"), 0, 8, 1, 1), err(M.COUNT, 1), "inner count")
    eq(call("validate", H("92"), 0, 8, 1, 1), err(M.COUNT, 0), "count before truncation")
    # trailing
    eq(call("validate", H("c0c0"), 0, 8, 8, 0), 1, "trailing allowed")
    eq(call("validate", H("c0c0"), 0, 8, 8, 1), err(M.TRAILING, 1), "trailing")
    eq(call("validate", H("c0c0"), 1, 8, 8, 1), 2, "from pos 1")
    # timestamps: malformed ones are opaque to next and skip
    for d in ["d4ff00", "d5ff0000", "c700ff", "c703ff000000", "d8ff" + "00" * 16, "d7ff" + f"{10 ** 9 << 34:016x}",
              "d7ffffffffffffffffff", "c70cff3b9aca000000000000000000", "c70cffffffffff0000000000000000"]:
        data = H(d)
        eq(get("timestamp", data), err(M.TIMESTAMP, 0), "ts get " + d)
        eq(call("validate", data, 0, 8, 8, 0), err(M.TIMESTAMP, 0), "ts validate " + d)
        eq(call("skip", data, 0, 8), len(data), "ts skip " + d)
        eq(call("next", data, 0, out, 4), len(data), "ts next " + d)
    for ns in (10 ** 9, 2 ** 32 - 1):
        for sec in (0, -1, 2 ** 34):
            r, b = put("timestamp", sec, ns, size=32)
            eq((r, b), (err(M.TIMESTAMP, 0), b"\xaa" * 32), f"put ts {sec} {ns}")
            eq(L.size_timestamp(sec, ns), err(M.TIMESTAMP, 0), "size ts")
    # unknown negative extension types are opaque
    d = H("d4fe00")
    eq((call("validate", d, 0, 8, 8, 1), get("ext", d), out[0]), (3, 3, 2 ** 64 - 2), "ext -2")
    # duplicate map keys are delivered as written
    d = H("82a16101a16102")
    eq(call("validate", d, 0, 8, 8, 1), len(d), "duplicate keys")


if __name__ == "__main__":
    if "--corpus" in sys.argv:  # for tests/fuzz.c: u32 little-endian length, then the value
        with open(sys.argv[sys.argv.index("--corpus") + 1], "wb") as f:
            for _, data, _ in wholes():
                f.write(struct.pack("<I", len(data)) + data)
        sys.exit()
    exact()
    n = prefixes()
    rules()
    pairs = utf8_pairs()
    utf8_long()
    print(f"vectors: {len(V)} exact vectors, {n} prefixes, {pairs} UTF-8 byte pairs, {checks} checks: ok")
