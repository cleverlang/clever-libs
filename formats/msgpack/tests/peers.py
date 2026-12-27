"""Differential tests against Rust rmp and rmp-serde (tests/rust) and @msgpack/msgpack
(tests/js), both directions: the peer decodes what we encode, and we decode what it encodes.

    python tests/peers.py [--n CASES] [--seed S]

Normalised: integers by sign (every width is the same value), timestamps as (seconds,
nanoseconds). For JavaScript also: floats as f64 with one NaN; map keys are distinct strings
(its decoder builds objects); no integer-valued floats (it would write them as integers); and
timestamps within 2^53 seconds (it reads seconds into a number).
"""
import argparse
import os
import random
import struct
import subprocess
import sys

import msgpack

import difftest as D
import model as M
from lib import L, encode, raw, words

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RUST = os.path.join(ROOT, "tests", "rust")
JS = os.path.join(ROOT, "tests", "js")


class F32:
    def __init__(self, bits):
        self.bits = bits


def fail(what, *detail):
    sys.exit(f"peers: {what}: " + " ".join(repr(d)[:300] for d in detail))


def signed(v):
    return v - 2 ** 64 if v >= 2 ** 63 else v


def num(v):
    return f"i{v}" if v < 0 else f"u{v}"


def f64_text(bits, js):
    if js and (bits & 0x7FF0000000000000) == 0x7FF0000000000000 and bits & (2 ** 52 - 1):
        bits = 0x7FF8000000000000
    return f"f64:{bits:016x}"


def text(v, js):
    """The canonical text of a value, as the peers write it."""
    if v is None:
        return "n"
    if isinstance(v, bool):
        return "T" if v else "F"
    if isinstance(v, int):
        return num(v)
    if isinstance(v, F32):
        if not js:
            return f"f32:{v.bits:08x}"
        x = struct.unpack(">f", v.bits.to_bytes(4, "big"))[0]
        return f64_text(struct.unpack(">Q", struct.pack(">d", x))[0], js)
    if isinstance(v, float):
        return f64_text(struct.unpack(">Q", struct.pack(">d", v))[0], js)
    if isinstance(v, str):
        return "s" + v.encode().hex()
    if isinstance(v, bytes):
        return "b" + v.hex()
    if isinstance(v, msgpack.ExtType):
        return f"e{v.code}:{v.data.hex()}"
    if isinstance(v, msgpack.Timestamp):
        return f"t{v.seconds}:{v.nanoseconds}"
    if isinstance(v, D.Pairs):
        return "{" + ",".join(text(k, js) + ":" + text(x, js) for k, x in v) + "}"
    return "[" + ",".join(text(x, js) for x in v) + "]"


def ours_bytes(v):
    if isinstance(v, F32):
        return encode("f32", v.bits)
    if isinstance(v, D.Pairs):
        return encode("map", len(v)) + b"".join(ours_bytes(k) + ours_bytes(x) for k, x in v)
    if isinstance(v, list):
        return encode("array", len(v)) + b"".join(map(ours_bytes, v))
    return D.ours_encode(v)


def ours_text(data, js):
    """What our decoder reads from a whole message: next for every item, get_timestamp for -1."""
    src, tok, out = raw(data), words(), words()
    if L.validate(src, len(data), 0, 64, 2 ** 32, 1) != len(data):
        fail("validate refuses a peer's bytes", data)

    def one(p):
        end = L.next(src, len(data), p, tok, 4)
        if end >= 1 << 63:
            fail("next", hex(end), data)
        kind, val, off, ty = tok
        if kind == M.NIL:
            return "n", end
        if kind == M.BOOL:
            return "T" if val else "F", end
        if kind in (M.UINT, M.INT):
            return num(signed(val) if kind == M.INT else val), end
        if kind == M.F32:
            return text(F32(val), js), end
        if kind == M.F64:
            return f64_text(val, js), end
        if kind == M.STR:
            return "s" + data[off:off + val].hex(), end
        if kind == M.BIN:
            return "b" + data[off:off + val].hex(), end
        if kind == M.EXT:
            if signed(ty) != -1:
                return f"e{signed(ty)}:{data[off:off + val].hex()}", end
            if L.get_timestamp(src, len(data), p, out, 4) != end:
                fail("get_timestamp", data)
            return f"t{signed(out[0])}:{out[1]}", end
        items = []
        for _ in range(val * (2 if kind == M.MAP else 1)):
            s, end = one(end)
            items.append(s)
        if kind == M.ARRAY:
            return "[" + ",".join(items) + "]", end
        return "{" + ",".join(k + ":" + x for k, x in zip(items[::2], items[1::2])) + "}", end

    return one(0)[0]


# ---- generators ---------------------------------------------------------------------------

def value(rng, js, depth=0):
    if depth < 4 and rng.random() < 0.4 - 0.08 * depth:
        n = rng.choice([0, 1, 2, 3, 15, 16]) if depth < 2 else rng.randrange(4)
        if rng.random() < 0.5:
            return [value(rng, js, depth + 1) for _ in range(n)]
        if js:
            keys = ["k%d é" % i for i in rng.sample(range(40), n)]
        else:
            keys = [rng.choice([rng.randrange(-100, 1000), "k%d" % rng.randrange(20), b"b%d" % rng.randrange(9)])
                    for _ in range(n)]
        return D.Pairs((k, value(rng, js, depth + 1)) for k in keys)
    if rng.random() < 0.08:
        bits = rng.getrandbits(32)
        x = struct.unpack(">f", bits.to_bytes(4, "big"))[0]
        if js and x == x and abs(x) != float("inf") and x == int(x):
            bits = 0x3F000000
        return F32(bits)
    v = D.scalar(rng)
    if js:
        if isinstance(v, float) and abs(v) != float("inf") and v == v and v == int(v):
            return 0.5  # it would be written as an integer
        if isinstance(v, msgpack.Timestamp) and abs(v.seconds) >= 2 ** 53:
            return msgpack.Timestamp(v.seconds >> 11, v.nanoseconds)
    elif isinstance(v, float) and rng.random() < 0.1:  # a NaN with a payload
        return struct.unpack(">d", (0x7FF0000000000000 | rng.getrandbits(52) | 1).to_bytes(8, "big"))[0]
    return v


def run(cmd, lines, cwd):
    p = subprocess.run(cmd, input="".join(x + "\n" for x in lines), capture_output=True, text=True, cwd=cwd, timeout=600)
    if p.returncode:
        fail("peer", cmd, p.stderr[-2000:])
    out = p.stdout.split("\n")[:-1]
    if len(out) != len(lines):
        fail("peer lines", cmd, len(out), len(lines))
    return [x.split("\t") for x in out]


def any_values(rng, n, js, cmd, cwd):
    values = [value(rng, js) for _ in range(n)]
    ours = [ours_bytes(v) for v in values]
    for v, b, (t, theirs) in zip(values, ours, run(cmd, [b.hex() for b in ours], cwd)):
        want = text(v, js)
        if t != want:
            fail("the peer's decode of our bytes", b, t, want)
        got = ours_text(bytes.fromhex(theirs), js)
        if got != want:
            fail("our decode of the peer's bytes", theirs, got, want)
    return len(values)


def records(rng, n):
    """rmp-serde: a record sent in array and in map form, both ways."""
    def word():
        return "".join(rng.choice("abc é€\U0001F600") for _ in range(rng.choice([0, 1, 31, 32, 255, 256])))

    def integer(bits):
        return rng.getrandbits(rng.choice([4, 7, 8, 15, 16, 31, 32, bits - 1, bits]) % (bits + 1))

    lines, wants = [], []
    for _ in range(n):
        keys = sorted({word() for _ in range(rng.randrange(4))}, key=str.encode)
        rec = [integer(64), max(-2 ** 63, min(2 ** 63 - 1, integer(63) * rng.choice([1, -1]))), word(),
               rng.randbytes(rng.choice([0, 1, 255, 256, rng.randrange(40)])),
               [word() for _ in range(rng.randrange(4))], rng.uniform(-1e300, 1e300), F32(rng.getrandbits(31) % 0x7F800000),
               rng.random() < 0.5, rng.choice([None, integer(32)]), D.Pairs((k, integer(63)) for k in keys)]
        names = ["id", "delta", "name", "blob", "tags", "score", "small", "flag", "opt", "map"]
        want = text(rec, False)
        for form in (rec, D.Pairs(zip(names, rec))):
            lines.append(ours_bytes(form).hex())
            wants.append(want)
    cmd = [os.path.join(RUST, "target", "release", "msgpack-peer"), "serde"]
    for b, want, (t, a, m) in zip(lines, wants, run(cmd, lines, RUST)):
        if t != want:
            fail("rmp-serde's decode of our bytes", b, t, want)
        if ours_text(bytes.fromhex(a), False) != want:
            fail("our decode of rmp-serde's array form", a, want)
        names = ["id", "delta", "name", "blob", "tags", "score", "small", "flag", "opt", "map"]
        items = split(want[1:-1])
        named = "{" + ",".join("s" + k.encode().hex() + ":" + x for k, x in zip(names, items)) + "}"
        if ours_text(bytes.fromhex(m), False) != named:
            fail("our decode of rmp-serde's map form", m, named)
    return len(lines)


def split(s):
    """The top-level items of a comma-separated canonical list."""
    items, depth, start = [], 0, 0
    for i, c in enumerate(s):
        depth += c in "[{"
        depth -= c in "]}"
        if c == "," and not depth:
            items.append(s[start:i])
            start = i + 1
    return items + [s[start:]]


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--n", type=int, default=2000)
    a.add_argument("--seed", type=int, default=1)
    args = a.parse_args()
    rng = random.Random(args.seed)
    subprocess.run(["cargo", "build", "--release", "--quiet", "--locked"], cwd=RUST, check=True)
    subprocess.run(["npm", "ci", "--silent", "--no-audit", "--no-fund"], cwd=JS, check=True)
    peer = os.path.join(RUST, "target", "release", "msgpack-peer")
    r = any_values(rng, args.n, False, [peer, "rmp"], RUST)
    s = records(rng, args.n // 4)
    j = any_values(rng, args.n, True, ["node", "peer.mjs"], JS)
    print(f"peers seed {args.seed}: both directions: {r} values with rmp, {s} records with rmp-serde, "
          f"{j} values with @msgpack/msgpack: ok")


if __name__ == "__main__":
    main()
