"""An independent model of the codec, written from the protobuf encoding document, over the
schema the compiler read (out/schema.json): decode to a tree, encode the tree. Slow and
obvious on purpose; no code or algorithm is shared with src/."""
import json
import os
import struct

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAX_DEPTH = 100
M32, M64 = (1 << 32) - 1, (1 << 64) - 1
FIXED = {"i64": 8, "i32": 4}
WT = {"var": 0, "i64": 1, "len": 2, "i32": 5}


class Reject(Exception):
    pass


def load_schema():
    msgs = json.load(open(os.path.join(ROOT, "out", "schema.json")))["messages"]
    for m in msgs.values():
        m["by"] = {f["num"]: f for f in m["fields"]}
    return msgs


def read_varint(b, i, end, limit=10):
    v = 0
    for k in range(limit):
        if i >= end:
            raise Reject("truncated")
        c = b[i]
        i += 1
        v |= (c & 127) << (7 * k)
        if c < 128:
            return v, i
    raise Reject("varint")


def read_tag(b, i, end):
    v, i = read_varint(b, i, end, 5)
    if v > M32 or v >> 3 == 0 or v & 7 > 5:
        raise Reject("tag")
    return v >> 3, v & 7, i


def read_len(b, i, end):
    """A length prefix: a varint of at most 5 bytes, and that many bytes there."""
    n, i = read_varint(b, i, end, 5)
    if n > end - i:
        raise Reject("truncated")
    return n, i


def skip(b, i, end, num, wt, depth):
    if wt == 0:
        return read_varint(b, i, end)[1]
    if wt == 2:
        n, i = read_len(b, i, end)
        return i + n
    if wt in (1, 5):
        n = 8 if wt == 1 else 4
        if end - i < n:
            raise Reject("truncated")
        return i + n
    if wt == 4:
        raise Reject("group")
    if depth == 0:
        raise Reject("depth")
    while True:
        if i >= end:
            raise Reject("truncated")
        n2, w2, i = read_tag(b, i, end)
        if w2 == 4:
            if n2 != num:
                raise Reject("group")
            return i
        i = skip(b, i, end, n2, w2, depth - 1)


def signed(v, bits):
    return v - (1 << bits) if v >> (bits - 1) else v


def from_wire(f, raw):
    """A varint's 64 bits (or the fixed bits) as the field's value."""
    c, ty = f["conv"], f["ty"]
    if c == "bool":
        return raw & M64 != 0
    if c == "int32":
        return signed(raw & M32, 32)
    if c == "uint32":
        return raw & M32
    if c in ("sint32", "sint64"):
        u = raw & (M32 if c == "sint32" else M64)
        return u // 2 if u % 2 == 0 else -(u // 2) - 1
    if ty == "int64":
        return signed(raw & M64, 64)
    return raw & M64


def fixed(f, b, i):
    n = FIXED[f["kind"]]
    return int.from_bytes(b[i:i + n], "little")


def decode(S, name, b, i=0, end=None, depth=MAX_DEPTH, into=None):
    end = len(b) if end is None else end
    m = S[name]
    t = {} if into is None else into
    while i < end:
        num, wt, i = read_tag(b, i, end)
        f = m["by"].get(num)
        if f is not None and f["repeated"] and f["kind"] in ("var", "i32", "i64") and wt == 2:
            n, i = read_len(b, i, end)
            e = i + n
            xs = t.setdefault(num, [])
            if f["kind"] == "var":
                while i < e:
                    v, i = read_varint(b, i, e)
                    xs.append(from_wire(f, v))
            else:
                if n % FIXED[f["kind"]]:
                    raise Reject("packed")
                while i < e:
                    xs.append(fixed(f, b, i))
                    i += FIXED[f["kind"]]
            continue
        want = None if f is None else WT.get(f["kind"], 2)
        if f is None or wt != want:
            i = skip(b, i, end, num, wt, depth)
            continue
        if f["kind"] == "var":
            v, i = read_varint(b, i, end)
            x = from_wire(f, v)
        elif f["kind"] in FIXED:
            if end - i < FIXED[f["kind"]]:
                raise Reject("truncated")
            x = fixed(f, b, i)
            i += FIXED[f["kind"]]
        else:
            n, i = read_len(b, i, end)
            e = i + n
            if f["kind"] == "msg":
                if depth == 0:
                    raise Reject("depth")
                old = None if f["repeated"] else t.get(num)
                x = decode(S, f["target"], b, i, e, depth - 1, old)
            else:
                x = bytes(b[i:e])
                if f["conv"] == "string":
                    try:
                        x.decode("utf-8")
                    except UnicodeDecodeError:
                        raise Reject("utf8")
            i = e
        if f["repeated"]:
            t.setdefault(num, []).append(x)
        else:
            if f["oneof"]:
                for g in m["fields"]:
                    if g["oneof"] == f["oneof"] and g["num"] != num:
                        t.pop(g["num"], None)
            t[num] = x
    return t


def varint(v):
    out = bytearray()
    while v > 127:
        out.append(v & 127 | 128)
        v >>= 7
    out.append(v)
    return bytes(out)


def to_wire(f, x):
    c = f["conv"]
    if c in ("sint32", "sint64"):
        return varint(2 * x if x >= 0 else -2 * x - 1)
    return varint(int(x) & M64)


def scalar(f, x):
    if f["kind"] == "var":
        return to_wire(f, x)
    return x.to_bytes(FIXED[f["kind"]], "little")


def encode(S, name, t):
    out = bytearray()
    m = S[name]
    for f in sorted(m["fields"], key=lambda f: f["num"]):
        num = f["num"]
        if num not in t:
            continue
        x = t[num]
        tag = lambda wt: varint(num << 3 | wt)
        if f["repeated"]:
            if not x:
                continue
            if f["kind"] in ("var", "i32", "i64") and f["packed"]:
                body = b"".join(scalar(f, v) for v in x)
                out += tag(2) + varint(len(body)) + body
                continue
            items = x
        else:
            if not f["optional"] and not f["oneof"] and f["kind"] != "msg" and not x:
                continue
            items = [x]
        for v in items:
            if f["kind"] == "msg":
                body = encode(S, f["target"], v)
                out += tag(2) + varint(len(body)) + body
            elif f["kind"] == "len":
                out += tag(2) + varint(len(v)) + v
            else:
                out += tag(WT[f["kind"]]) + scalar(f, v)
    return bytes(out)


def canon(S, name, b):
    """The canonical re-encoding, or None: rejected."""
    try:
        return encode(S, name, decode(S, name, b))
    except Reject:
        return None
