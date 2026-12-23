#!/usr/bin/env python3
"""Wire-format vectors with expected results written out by hand. The categories are those of
the binary section of protobuf's conformance suite (premature end of input everywhere it can
happen, illegal tags, scalar ranges and truncation, last value wins, packed and unpacked
forms of every type, merging of submessages and oneofs, unknown fields), over this
repository's own messages: they are not copies of the suite's files.

    tests/vectors.py [--driver out/test/driver]

Every vector runs through Clever (-O2, and under ASan/UBSan); where the references agree with
each other, the expected result must be theirs.
"""
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from difftest import fnv  # noqa: E402

TYPES = {"TestAll": 0, "LogBatch": 1, "Envelope": 2, "AddressBook": 3, "AddressBookLite": 4, "Nothing": 5}
TRUNCATED, VARINT, TAG, GROUP, UTF8, DEPTH, PACKED = 1, 2, 3, 4, 5, 6, 9
V = []       # (name, type, bytes, expected bytes or error code)


def vi(n):
    o = b""
    while n > 127:
        o += bytes([n & 127 | 128])
        n >>= 7
    return o + bytes([n])


def tag(f, w):
    return vi(f << 3 | w)


def ld(f, body):
    return tag(f, 2) + vi(len(body)) + body


def ok(name, b, out=None, ty="TestAll"):
    V.append((name, ty, b, b if out is None else out))


def bad(name, b, code, ty="TestAll"):
    V.append((name, ty, b, code))


NEG1 = b"\xff" * 9 + b"\x01"
# ---- scalars: (field, wire type, name, [(input bytes, canonical bytes; None: the default, left out)])
u32max, i32min, i64min = vi(2**32 - 1), vi(2**64 - 2**31), vi(2**63)
SC = {
    "int32": (1, 31, 0, [(vi(0), None), (vi(1), vi(1)), (vi(2**31 - 1), vi(2**31 - 1)), (i32min, i32min), (NEG1, NEG1),
                         (u32max, NEG1), (vi(2**32), None), (vi(2**32 + 5), vi(5)), (vi(2**31), i32min), (b"\x80\x80\x00", None), (b"\x85\x80\x80\x80\x80\x80\x80\x80\x80\x00", vi(5))]),
    "int64": (2, 32, 0, [(vi(2**63 - 1), vi(2**63 - 1)), (i64min, i64min), (NEG1, NEG1), (b"\x81\x00", vi(1))]),
    "uint32": (3, 33, 0, [(u32max, u32max), (vi(2**32), None), (vi(2**33 + 7), vi(7)), (NEG1, u32max)]),
    "uint64": (4, 34, 0, [(NEG1, NEG1), (vi(2**63), vi(2**63)), (b"\xff" * 9 + b"\x03", NEG1)]),
    "sint32": (5, 35, 0, [(vi(1), vi(1)), (u32max, u32max), (vi(2**32 - 2), vi(2**32 - 2)), (vi(2**32 + 1), vi(1)), (NEG1, u32max)]),
    "sint64": (6, 36, 0, [(vi(1), vi(1)), (NEG1, NEG1), (vi(2**64 - 2), vi(2**64 - 2))]),
    "fixed32": (7, 37, 5, [(b"\x01\x02\x03\x04", b"\x01\x02\x03\x04"), (b"\xff" * 4, b"\xff" * 4), (bytes(4), None)]),
    "fixed64": (8, 38, 1, [(bytes(range(1, 9)), bytes(range(1, 9))), (b"\xff" * 8, b"\xff" * 8), (bytes(8), None)]),
    "sfixed32": (9, 39, 5, [(struct.pack("<i", -1), struct.pack("<i", -1)), (struct.pack("<i", -2**31), struct.pack("<i", -2**31))]),
    "sfixed64": (10, 40, 1, [(struct.pack("<q", -2**63), struct.pack("<q", -2**63))]),
    "float": (11, 41, 5, [(struct.pack("<f", x), struct.pack("<f", x)) for x in (1.5, -1e38, float("inf"))] + [(b"\x01\0\xc0\x7f", b"\x01\0\xc0\x7f"), (b"\0\0\0\x80", b"\0\0\0\x80"), (bytes(4), None)]),
    "double": (12, 42, 1, [(struct.pack("<d", x), struct.pack("<d", x)) for x in (0.1, -1e308, 5e-324)] + [(b"\0" * 7 + b"\x80", b"\0" * 7 + b"\x80"), (bytes(8), None)]),
    "bool": (13, 43, 0, [(vi(1), vi(1)), (vi(0), None), (vi(2), vi(1)), (vi(256), vi(1)), (vi(2**32), vi(1)), (b"\x80\x80\x00", None), (NEG1, vi(1))]),
    "enum": (16, 46, 0, [(vi(1), vi(1)), (NEG1, NEG1), (vi(77), vi(77)), (vi(2**32 + 2), vi(2)), (u32max, NEG1)]),
}
for nm, (f, rf, wt, vals) in SC.items():
    for k, (b, c) in enumerate(vals):
        ok(f"scalar.{nm}.{k}", tag(f, wt) + b, b"" if c is None else tag(f, wt) + c)
    nz = [(b, c) for b, c in vals if c is not None]
    b1, c1 = nz[0]
    ok(f"last-wins.{nm}", tag(f, wt) + nz[-1][0] + tag(f, wt) + b1, tag(f, wt) + c1)
    # repeated: the default is an element like any other
    zero = b"\0" * {0: 1, 5: 4, 1: 8}[wt]
    el = [(b, zero if c is None else c) for b, c in vals]
    packed_out = ld(rf, b"".join(c for _, c in el))
    ok(f"repeated.{nm}.packed", ld(rf, b"".join(b for b, _ in el)), packed_out)
    ok(f"repeated.{nm}.unpacked", b"".join(tag(rf, wt) + b for b, _ in el), packed_out)
    ok(f"repeated.{nm}.mixed", tag(rf, wt) + el[0][0] + ld(rf, b"".join(b for b, _ in el[1:])) + tag(rf, wt) + el[0][0] + ld(rf, b""),
       ld(rf, b"".join(c for _, c in el) + el[0][1]))
    many = ld(rf, el[0][0] * 300)
    ok(f"repeated.{nm}.long", many, ld(rf, el[0][1] * 300))
    # truncation: the tag alone, and all but the last byte of a value
    bad(f"eof.{nm}.before-value", tag(f, wt), TRUNCATED)
    if len(b1) > 1:
        bad(f"eof.{nm}.in-value", tag(f, wt) + b1[:-1], TRUNCATED)
    bad(f"eof.{nm}.repeated-before-value", tag(rf, wt), TRUNCATED)
    bad(f"eof.{nm}.packed-length-short", tag(rf, 2) + vi(len(b1) + 1) + b1, TRUNCATED)
    if wt == 0:
        bad(f"eof.{nm}.varint-continues", tag(f, wt) + b"\x80", TRUNCATED)
        bad(f"eof.{nm}.packed-last-continues", ld(rf, b"\x01\x80"), TRUNCATED)
        bad(f"varint.{nm}.eleven-bytes", tag(f, 0) + b"\x80" * 10 + b"\x01", VARINT)
        bad(f"varint.{nm}.packed-eleven-bytes", ld(rf, b"\x80" * 10 + b"\x01"), VARINT)
        bad(f"varint.{nm}.packed-eleven-bytes-long", ld(rf, b"\x01" * 100 + b"\x80" * 10 + b"\x01" + b"\x01" * 100), VARINT)
    else:
        bad(f"packed.{nm}.partial-element", ld(rf, el[0][1] + b"\x01"), PACKED)
    # a field of another wire type is an unknown field
    if wt != 0:
        ok(f"wire-type.{nm}.as-varint", tag(f, 0) + vi(300), b"")
    ok(f"wire-type.{nm}.as-len", ld(f, b"abc"), b"")
    ok(f"wire-type.{nm}.as-group", tag(f, 3) + tag(f, 4), b"")
    ok(f"wire-type.{nm}.as-other-fixed", tag(f, 1 if wt != 1 else 5) + bytes(8 if wt != 1 else 4), b"")
# varints across the 64-byte blocks of a long packed field, between runs of one-byte ones
for f, big in ((32, NEG1), (34, vi(2**40)), (35, vi(300)), (43, vi(1)), (46, vi(128)), (33, vi(2**21))):
    for pre in list(range(50, 66)) + [127, 128]:
        body = b"\x01" * pre + big + b"\x01" * 200
        ok(f"packed-block.{f}.{pre}", ld(f, body))
    for L in (2, 9, 10):
        pad = b"\x81" + b"\x80" * (L - 2) + b"\x00"
        for pre in (55, 60, 62, 63):
            ok(f"packed-block.{f}.{pre}.padded-{L}", ld(f, b"\x01" * pre + pad + b"\x01" * 130), ld(f, b"\x01" * (pre + 131)))
# several arrays growing at once, each past its capacity
ok("repeated.interleaved", b"".join(tag(31, 0) + vi(i) + tag(36, 0) + vi(i) + ld(44, b"s%d" % i) + ld(48, tag(1, 0) + vi(i + 1)) for i in range(40)),
   ld(31, b"".join(vi(i) for i in range(40))) + ld(36, b"".join(vi(i) for i in range(40)))
   + b"".join(ld(44, b"s%d" % i) for i in range(40)) + b"".join(ld(48, tag(1, 0) + vi(i + 1)) for i in range(40)))
# [packed = false]: written one by one, read in both forms
ok("unpacked-field.from-packed", ld(61, vi(1) + NEG1), tag(61, 0) + vi(1) + tag(61, 0) + NEG1)
ok("unpacked-field.from-unpacked", tag(62, 0) + vi(3) + tag(62, 0) + vi(4))
ok("unpacked-field.bool", ld(65, vi(7) + vi(0)), tag(65, 0) + b"\x01" + tag(65, 0) + b"\x00")
ok("unpacked-field.double", ld(64, struct.pack("<dd", 1.0, 0.0)), tag(64, 1) + struct.pack("<d", 1.0) + tag(64, 1) + bytes(8))
# ---- strings and bytes
GOOD = [b"a", b"\x7f", "é".encode(), b"\xc2\x80", b"\xdf\xbf", b"\xe0\xa0\x80", b"\xed\x9f\xbf", b"\xee\x80\x80", b"\xef\xbf\xbf", b"\xf0\x90\x80\x80", b"\xf4\x8f\xbf\xbf", b"\x00", b"\xe0\xb0\x80", b"\xe0\xbf\xbf", b"\xe1\x80\x80", b"\xec\xb1\x81", b"\xf0\xb0\x80\x80", b"\xf3\xa1\xb2\x83"]
EVIL = [b"\x80", b"\xbf", b"\xc0\x80", b"\xc1\xbf", b"\xc2", b"\xc2\x00", b"\xc2\xc2", b"\xe0\x9f\xbf", b"\xe0\xa0", b"\xe1\x80", b"\xed\xa0\x80", b"\xed\xbf\xbf", b"\xf0\x8f\xbf\xbf",
        b"\xf0\x90\x80", b"\xf1\x80\x80", b"\xf4\x90\x80\x80", b"\xf5\x80\x80\x80", b"\xf8\x88\x80\x80\x80", b"\xfe", b"\xff", "é".encode() + b"\x80", b"\xe2\x82\x28"]
for k, s in enumerate(GOOD):
    for pad in (0, 5, 7, 8, 13, 14, 15, 16, 31, 63):
        ok(f"utf8.good.{k}.{pad}", ld(14, b"x" * pad + s))
        ok(f"utf8.good.{k}.{pad}.tail", ld(14, b"x" * pad + s + b"tail"))
for k, s in enumerate(EVIL):
    for pad in (0, 3, 7, 8, 12, 13, 14, 15, 16, 30, 31, 62):
        bad(f"utf8.bad.{k}.{pad}", ld(14, b"x" * pad + s), UTF8)
        bad(f"utf8.bad.{k}.{pad}.tail", ld(44, b"x" * pad + s + b"t" * 20), UTF8)
    ok(f"utf8.bytes.{k}", ld(15, s))
    bad(f"utf8.oneof.{k}", ld(113, s), UTF8)
    bad(f"utf8.optional.{k}", ld(77, s), UTF8)
    ok(f"utf8.unknown.{k}", ld(500, s), b"")
bad("utf8.split-across-fields", ld(44, b"\xe2\x82") + ld(44, b"\xac"), UTF8)
ok("string.empty", ld(14, b""), b"")
ok("string.last-wins-empty", ld(14, b"abc") + ld(14, b""), b"")
ok("string.optional-empty", ld(77, b""))
ok("string.repeated-empty", ld(44, b"") + ld(44, b"a") + ld(44, b""))
for n in (1, 15, 16, 17, 31, 32, 33, 127, 128, 129, 300, 20000):
    ok(f"string.length-{n}", ld(14, b"q" * n))
    ok(f"bytes.length-{n}", ld(15, bytes(i * 7 & 255 for i in range(n))))
    bad(f"string.length-{n}-short", tag(14, 2) + vi(n) + b"q" * (n - 1), TRUNCATED)
bad("length.huge", tag(14, 2) + vi(2**31 - 1) + b"abc", TRUNCATED)
bad("length.32-bits", tag(14, 2) + vi(2**32 - 1) + b"abc", TRUNCATED)
bad("length.64-bits", tag(14, 2) + NEG1 + b"abc", VARINT)
ok("length.padded-5-bytes", tag(14, 2) + b"\x83\x80\x80\x80\x00abc", ld(14, b"abc"))
bad("length.padded-6-bytes", tag(14, 2) + b"\x83\x80\x80\x80\x80\x00abc", VARINT)
bad("length.missing", tag(14, 2), TRUNCATED)
bad("length.unknown-field", tag(500, 2) + vi(4) + b"abc", TRUNCATED)
# ---- presence
ok("optional.zero", tag(71, 0) + vi(0))
ok("optional.false", tag(76, 0) + vi(0))
ok("optional.all-zero", tag(71, 0) + b"\0" + tag(72, 0) + b"\0" + tag(73, 0) + b"\0" + tag(74, 1) + bytes(8) + tag(75, 5) + bytes(4) + tag(76, 0) + b"\0" + ld(77, b"") + ld(78, b"") + tag(79, 0) + b"\0" + ld(80, b""))
ok("implicit.empty-sub", ld(18, b""))
# ---- merging
ok("merge.sub", ld(18, tag(1, 0) + vi(5) + ld(3, vi(1))) + ld(18, ld(2, b"b") + ld(3, vi(2))), ld(18, tag(1, 0) + vi(5) + ld(2, b"b") + ld(3, vi(1) + vi(2))))
ok("merge.sub-last-wins", ld(18, tag(1, 0) + vi(5)) + ld(18, tag(1, 0) + vi(6)), ld(18, tag(1, 0) + vi(6)))
ok("merge.deep", ld(18, ld(4, tag(1, 0) + vi(1))) + ld(18, ld(4, ld(2, b"z"))), ld(18, ld(4, tag(1, 0) + vi(1) + ld(2, b"z"))))
ok("merge.repeated-not-merged", ld(48, tag(1, 0) + vi(1)) + ld(48, ld(2, b"b")))
ok("merge.recursive", ld(27, tag(1, 0) + vi(1)) + ld(27, tag(2, 0) + vi(2)), ld(27, tag(1, 0) + vi(1) + tag(2, 0) + vi(2)))
ok("oneof.last-wins", tag(111, 0) + vi(1) + ld(113, b"s") + tag(115, 0) + vi(1), tag(115, 0) + vi(1))
ok("oneof.zero-is-set", tag(111, 0) + vi(0))
ok("oneof.empty-string-is-set", ld(113, b""))
ok("oneof.sub-merges", ld(112, tag(1, 0) + vi(1)) + ld(112, ld(2, b"b")), ld(112, tag(1, 0) + vi(1) + ld(2, b"b")))
ok("oneof.sub-cleared-between", ld(112, tag(1, 0) + vi(1)) + tag(111, 0) + vi(7) + ld(112, ld(2, b"b")), ld(112, ld(2, b"b")))
ok("oneof.any-value", ld(1, ld(1, ld(1, b"k") + ld(2, tag(2, 0) + vi(0)))), ty="LogBatch")
ok("order.reversed", ld(14, b"z") + tag(2, 0) + vi(2) + tag(1, 0) + vi(1), tag(1, 0) + vi(1) + tag(2, 0) + vi(2) + ld(14, b"z"))
# ---- tags
for w in range(8):
    if w != 4:
        bad(f"tag.field-0.wire-{w}", vi(w) + b"\0" * 8, TAG)
        bad(f"tag.field-0.padded.wire-{w}", bytes([w | 128, 0]) + b"\0" * 8, TAG)
for f in (1, 15, 16, 500, 2**29 - 1):
    for w in (6, 7):
        bad(f"tag.field-{f}.wire-{w}", tag(f, w) + b"\0" * 8, TAG)
    bad(f"tag.field-{f}.end-group", tag(f, 4), GROUP)
bad("tag.field-0.end-group", b"\x04", TAG)
ok("tag.padded-2", b"\x88\x00\x05", tag(1, 0) + vi(5))
ok("tag.padded-5", b"\x88\x80\x80\x80\x00\x05", tag(1, 0) + vi(5))
bad("tag.six-bytes", b"\x88\x80\x80\x80\x80\x00\x05", TAG)
bad("tag.beyond-32-bits", b"\x88\x80\x80\x80\x10\x05", TAG)
bad("tag.truncated", b"\x88", TRUNCATED)
bad("tag.truncated-5", b"\x88\x80\x80\x80", TRUNCATED)
ok("tag.largest-field", ld(2**29 - 1, b"m"))
ok("tag.far-field", tag(100000, 0) + vi(3))
# ---- unknown fields
UNK = tag(500, 0) + vi(9) + tag(501, 1) + bytes(8) + ld(502, b"abc") + tag(503, 5) + bytes(4)
ok("unknown.every-wire-type", UNK, b"")
ok("unknown.around-known", UNK + tag(1, 0) + vi(1) + UNK + tag(2, 0) + vi(2) + UNK, tag(1, 0) + vi(1) + tag(2, 0) + vi(2))
ok("unknown.group", tag(500, 3) + UNK + tag(500, 4) + tag(1, 0) + vi(1), tag(1, 0) + vi(1))
ok("unknown.nested-groups", tag(500, 3) + tag(1, 3) + UNK + tag(1, 4) + tag(500, 3) + tag(500, 4) + tag(500, 4), b"")
bad("unknown.group-unended", tag(500, 3) + UNK, TRUNCATED)
bad("unknown.group-empty-unended", tag(500, 3), TRUNCATED)
bad("unknown.group-wrong-end", tag(500, 3) + tag(501, 4), GROUP)
bad("unknown.group-crossed", tag(500, 3) + tag(501, 3) + tag(500, 4) + tag(501, 4), GROUP)
bad("unknown.group-ends-outside-message", ld(18, tag(500, 3)) + tag(500, 4), TRUNCATED)
bad("unknown.group-field-0", tag(500, 3) + b"\x00\x05" + tag(500, 4), TAG)
bad("unknown.group-wire-6", tag(500, 3) + tag(7, 6) + tag(500, 4), TAG)
bad("unknown.eof-varint", tag(500, 0) + b"\x80", TRUNCATED)
bad("unknown.eof-fixed64", tag(500, 1) + bytes(7), TRUNCATED)
bad("unknown.eof-fixed32", tag(500, 5) + bytes(3), TRUNCATED)
bad("unknown.varint-eleven-bytes", tag(500, 0) + b"\x80" * 10 + b"\x01", VARINT)
ok("unknown.nothing", UNK + tag(1, 0) + vi(5), b"", ty="Nothing")
ok("unknown.old-reader", ld(1, ld(1, b"Ada") + tag(2, 0) + vi(7) + ld(3, b"a@b") + ld(6, ld(1, b"\xff"))), ld(1, ld(1, b"Ada") + tag(2, 0) + vi(7)), ty="AddressBookLite")
bad("sub.value-past-its-end", ld(18, tag(1, 0)) + vi(1), TRUNCATED)
bad("sub.varint-past-its-end", tag(18, 2) + vi(2) + tag(1, 0) + b"\x80\x01", TRUNCATED)
bad("sub.string-past-its-end", tag(18, 2) + vi(3) + tag(2, 2) + vi(5) + b"hello", TRUNCATED)
bad("sub.length-past-the-end", tag(18, 2) + vi(9) + tag(1, 0) + vi(1), TRUNCATED)


# ---- depth
def nest(fields, inner=b""):
    for f in fields:
        inner = ld(f, inner)
    return inner


ok("depth.messages-100", nest([27] * 100))
bad("depth.messages-101", nest([27] * 101), DEPTH)
bad("depth.messages-5000", nest([27] * 5000), DEPTH)
ok("depth.mixed-fields-100", nest([27, 49, 121, 27] * 25))
bad("depth.mixed-fields-101", nest([49] + [27, 49, 121, 27] * 25), DEPTH)
ok("depth.groups-100", tag(500, 3) * 100 + tag(500, 4) * 100, b"")
bad("depth.groups-101", tag(500, 3) * 101 + tag(500, 4) * 101, DEPTH)
bad("depth.groups-100000", tag(500, 3) * 100000, DEPTH)
ok("depth.groups-in-messages-100", nest([27] * 60, tag(500, 3) * 40 + tag(500, 4) * 40), nest([27] * 60))
bad("depth.groups-in-messages-101", nest([27] * 60, tag(500, 3) * 41 + tag(500, 4) * 41), DEPTH)
ok("depth.any-value-nesting", ld(1, ld(1, ld(2, nest([1, 5] * 30)))), None, ty="LogBatch")
# ---- every prefix of a message is the message cut at a field, or an error
full = (tag(1, 0) + vi(300) + tag(8, 1) + bytes(range(1, 9)) + ld(14, "héllo".encode()) + ld(18, tag(1, 0) + vi(7) + ld(2, b"xy"))
        + ld(31, vi(1) + vi(300) + vi(70000)) + tag(75, 5) + b"\1\2\3\4" + tag(500, 3) + tag(1, 0) + vi(1) + tag(500, 4))
cuts = {0}
pos = 0
for part in (tag(1, 0) + vi(300), tag(8, 1) + bytes(8), ld(14, "héllo".encode()), ld(18, tag(1, 0) + vi(7) + ld(2, b"xy")), ld(31, vi(1) + vi(300) + vi(70000)), tag(75, 5) + bytes(4)):
    pos += len(part)
    cuts.add(pos)
for n in range(len(full)):
    if n in cuts:
        ok(f"prefix.{n}", full[:n])
    else:
        bad(f"prefix.{n}", full[:n], TRUNCATED)


# ---- the short paths, which need 64 readable bytes after the field's start: the same faults
# with a long field behind them
room = ld(15, bytes(range(100)))
for n in range(1, 71):
    ok(f"room.string.{n}", ld(14, b"a" * n) + room)
    bad(f"room.string.{n}.last-bad", ld(14, b"a" * (n - 1) + b"\xff") + room, UTF8)
    bad(f"room.string.{n}.first-bad", ld(14, b"\xff" + b"a" * (n - 1)) + room, UTF8)
    if n > 1:
        ok(f"room.string.{n}.last-two-bytes", ld(14, b"a" * (n - 2) + "é".encode()) + room)
        bad(f"room.string.{n}.cut", ld(14, b"a" * (n - 1) + b"\xc3") + room, UTF8)
        bad(f"room.packed.{n}.last-continues", ld(31, b"\x01" * (n - 1) + b"\x80") + room, TRUNCATED)
    if n > 10:
        bad(f"room.packed.{n}.eleven-bytes", ld(31, b"\x01" * (n - 11) + b"\x80" * 10 + b"\x01") + room, VARINT)
        bad(f"room.packed.{n}.eleven-bytes-first", ld(31, b"\x80" * 10 + b"\x01" * (n - 10)) + room, VARINT)
        ok(f"room.packed.{n}.ten-bytes", ld(31, b"\x01" * (n - 10) + NEG1) + room, room + ld(31, b"\x01" * (n - 10) + NEG1))


def main():
    driver = sys.argv[sys.argv.index("--driver") + 1] if "--driver" in sys.argv else "out/test/driver"
    os.makedirs(os.path.join(ROOT, "out/test"), exist_ok=True)
    path = os.path.join(ROOT, os.path.dirname(driver), "vectors.bin")   # one per driver: mutants run side by side
    with open(path, "wb") as f:
        for _, ty, b, _ in V:
            f.write(struct.pack("<BBBBI", TYPES[ty], 0, 0, 0, len(b)) + b)
    fails = 0
    for cmd, san in (([driver, path], False), ([driver + "-san", path, "--no-refs"], True)):
        if san and not os.path.exists(os.path.join(ROOT, cmd[0])):
            continue
        p = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
        lines = p.stdout.splitlines()
        if p.returncode or len(lines) != len(V):
            sys.exit(f"{cmd[0]}: exit {p.returncode}, {len(lines)} lines of {len(V)}\n{p.stderr[-2000:]}")
        for (name, ty, b, want), line in zip(V, lines):
            d = dict(x.split("=", 1) for x in line.split(" ")[1:])
            exp = f"{-1000 - want}:{0:016x}" if isinstance(want, int) else f"{len(want)}:{fnv(want):016x}"
            why = []
            if d["C"] != exp:
                why.append(f"Clever {d['C']}")
            if d["K"] != "ok":
                why.append(d["K"])
            if not san and d["P"] == d["U"] == d["R"]:
                e = "-1:" + "0" * 16 if isinstance(want, int) else exp
                if d["P"] != e:
                    why.append(f"the references {d['P']}")
            if why:
                fails += 1
                if fails < 20:
                    print(f"FAIL {name} ({cmd[0]}): {', '.join(why)}; want {exp}; {b[:60].hex()}")
    if fails:
        sys.exit(f"vectors: {fails} failures")
    print(f"vectors: {len(V)} ok ({sum(not isinstance(w, int) for _, _, _, w in V)} accepted, {sum(isinstance(w, int) for _, _, _, w in V)} rejected with the right code)")


if __name__ == "__main__":
    main()
