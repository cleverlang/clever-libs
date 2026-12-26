"""Differential tests against Python msgpack (both directions) and against tests/model.py
(results, error codes and positions on valid, mutated and random bytes).

    python tests/difftest.py [--n CASES] [--seed S]
"""
import argparse
import random
import struct
import sys

import msgpack

import model as M
from lib import L, encode, raw, words

counts = {"ours decodes msgpack's": 0, "msgpack decodes ours": 0, "against the model": 0, "msgpack accepts what we accept": 0,
          "truncations completed": 0, "completions too long to try": 0}


def fail(what, *detail):
    sys.exit(f"difftest: {what}: " + " ".join(repr(d)[:300] for d in detail))


# ---- values: msgpack's Python types, maps as Pairs so any key and duplicates survive ------

class Pairs(tuple):
    pass


def scalar(rng):
    k = rng.randrange(10)
    if k == 0:
        return None
    if k == 1:
        return rng.random() < 0.5
    if k == 2:
        v = rng.getrandbits(rng.choice([4, 7, 8, 15, 16, 31, 32, 63, 64]))
        v += rng.choice([-1, 0, 1])
        return min(max(v, 0), 2 ** 64 - 1)
    if k == 3:
        v = -rng.getrandbits(rng.choice([4, 5, 7, 8, 15, 16, 31, 32, 63])) + rng.choice([-1, 0, 1])
        return min(max(v, -2 ** 63), 2 ** 63 - 1)
    if k == 4:
        return struct.unpack(">d", rng.getrandbits(64).to_bytes(8, "big"))[0]
    n = rng.choice([0, 1, 2, 4, 8, 16, 31, 32, 33, 255, 256, rng.randrange(40)])
    if rng.random() < 0.01:
        n = rng.choice([65535, 65536])
    if k == 5:
        return "".join(rng.choice("abc é€\U0001F600\x00\u07ff\uffff") for _ in range(n))
    if k == 6:
        return rng.randbytes(n)
    if k == 7:
        return msgpack.ExtType(rng.randrange(128), rng.randbytes(n))
    if k == 8:
        sec = rng.choice([0, 1, 2 ** 32 - 1, 2 ** 32, 2 ** 34 - 1, 2 ** 34, -1, rng.randrange(-2 ** 63, 2 ** 63),
                          rng.randrange(2 ** 34)])
        return msgpack.Timestamp(sec, rng.choice([0, 1, 999999999, rng.randrange(10 ** 9)]))
    return rng.choice([0, -1, 127, 128, -32, -33])


def value(rng, depth=0):
    if depth < 4 and rng.random() < 0.3 - 0.05 * depth:
        n = rng.choice([0, 1, 2, 3, 15, 16]) if depth < 2 else rng.randrange(4)
        if rng.random() < 0.5:
            return [value(rng, depth + 1) for _ in range(n)]
        key = lambda: rng.choice([rng.randrange(-100, 1000), "k%d" % rng.randrange(20), b"b%d" % rng.randrange(20)])
        return Pairs((key(), value(rng, depth + 1)) for _ in range(n))
    return scalar(rng)


def canon(v):
    """Comparable form: floats by bits, containers by shape, types kept apart."""
    if isinstance(v, float):
        return ("f", struct.pack(">d", v))
    if isinstance(v, Pairs):
        return ("m", tuple((canon(k), canon(x)) for k, x in v))
    if isinstance(v, msgpack.ExtType):
        return ("e", v.code, v.data)
    if isinstance(v, msgpack.Timestamp):
        return ("t", v.seconds, v.nanoseconds)
    if isinstance(v, list):
        return ("a", tuple(map(canon, v)))
    return (type(v).__name__, v)


def pack(v, packer):
    """Python msgpack's encoding, with Pairs written as maps."""
    if isinstance(v, Pairs):
        return packer.pack_map_header(len(v)) + b"".join(pack(k, packer) + pack(x, packer) for k, x in v)
    if isinstance(v, list):
        return packer.pack_array_header(len(v)) + b"".join(pack(x, packer) for x in v)
    return packer.pack(v)


def ours_encode(v):
    if v is None:
        return sized("nil", ())
    if isinstance(v, bool):
        return sized("bool", (v,), ())
    if isinstance(v, int):
        return sized("uint", (v,)) if v >= 0 else sized("int", (v,))
    if isinstance(v, float):
        return sized("f64", (struct.unpack(">Q", struct.pack(">d", v))[0],), ())
    if isinstance(v, str):
        b = v.encode()
        return sized("str", (b,), (len(b),))
    if isinstance(v, bytes):
        return sized("bin", (v,), (len(v),))
    if isinstance(v, msgpack.ExtType):
        return sized("ext", (v.code, v.data), (len(v.data),))
    if isinstance(v, msgpack.Timestamp):
        return sized("timestamp", (v.seconds, v.nanoseconds))
    if isinstance(v, Pairs):
        return sized("map", (len(v),)) + b"".join(ours_encode(k) + ours_encode(x) for k, x in v)
    return sized("array", (len(v),)) + b"".join(ours_encode(x) for x in v)


def sized(op, args, size_args=None):
    b = encode(op, *args)
    n = getattr(L, "size_" + op)(*(args if size_args is None else size_args))
    if n != len(b):
        fail("size", op, n, len(b))
    return b


def ours_decode(src, data, p):
    """(value, next position), through next and the typed getters only."""
    tok, out = words(), words()

    def get(name):
        r = getattr(L, "get_" + name)(src, len(data), p, out, 4)
        if r >= 1 << 63:
            fail("get_" + name, hex(r), data[p:p + 20])
        return r

    end = L.next(src, len(data), p, tok, 4)
    if end >= 1 << 63:
        fail("next", hex(end), data[p:p + 20])
    kind, val, off, ty = tok
    if kind == M.NIL:
        if L.get_nil(src, len(data), p) != end:
            fail("get_nil")
        return None, end
    if kind == M.BOOL:
        get("bool")
        return bool(out[0]), end
    if kind == M.UINT:
        get("uint")
        return out[0], end
    if kind == M.INT:
        get("int")
        return out[0] - 2 ** 64, end
    if kind == M.F32:
        get("f32")
        return struct.unpack(">f", out[0].to_bytes(4, "big"))[0], end
    if kind == M.F64:
        get("f64")
        return struct.unpack(">d", out[0].to_bytes(8, "big"))[0], end
    if kind == M.STR:
        get("str")
        return data[out[0]:out[0] + out[1]].decode(), end
    if kind == M.BIN:
        get("bin")
        return data[out[0]:out[0] + out[1]], end
    if kind == M.EXT:
        get("ext")
        code, at, n = out[0], out[1], out[2]
        code = code - 2 ** 64 if code >= 1 << 63 else code
        if code == -1:
            get("timestamp")
            sec = out[0] - 2 ** 64 if out[0] >= 1 << 63 else out[0]
            return msgpack.Timestamp(sec, out[1]), end
        return msgpack.ExtType(code, data[at:at + n]), end
    get("array" if kind == M.ARRAY else "map")
    n, p2 = out[0], end
    items = []
    for _ in range(n * (2 if kind == M.MAP else 1)):
        x, p2 = ours_decode(src, data, p2)
        items.append(x)
    if kind == M.ARRAY:
        return items, p2
    return Pairs(zip(items[::2], items[1::2])), p2


def unpack(data):
    return msgpack.unpackb(data, raw=False, strict_map_key=False, timestamp=0, object_pairs_hook=Pairs)


# ---- both directions ----------------------------------------------------------------------

def both_ways(rng, n):
    packers = [msgpack.Packer(use_bin_type=True), msgpack.Packer(use_bin_type=True, use_single_float=True)]
    valid = []
    for _ in range(n):
        v = value(rng)
        single = rng.random() < 0.2
        try:
            theirs = pack(v, packers[single])
        except OverflowError:          # a double too large for f32
            theirs = pack(v, packers[0])
        src = raw(theirs)
        got, end = ours_decode(src, theirs, 0)
        want = unpack(theirs)          # f32 rounds, so compare with what was written
        if end != len(theirs) or canon(got) != canon(want):
            fail("decode of msgpack's bytes", theirs, got, want)
        for what, r in (("skip", L.skip(src, len(theirs), 0, 64)), ("validate", L.validate(src, len(theirs), 0, 64, 2 ** 32, 1))):
            if r != len(theirs):
                fail(what, hex(r), theirs)
        counts["ours decodes msgpack's"] += 1

        ours = ours_encode(v)
        if ours != pack(v, packers[0]):
            fail("encodings differ", v, ours, pack(v, packers[0]))
        if canon(unpack(ours)) != canon(v):
            fail("msgpack's decode of our bytes", v, ours)
        counts["msgpack decodes ours"] += 1
        valid.append(theirs if len(theirs) < 4000 else ours[:200])
    # f32 written by us, read by msgpack
    for _ in range(n // 10):
        bits = rng.getrandbits(32)
        b = encode("f32", bits)
        x = unpack(b)
        if struct.pack(">f", x) != bits.to_bytes(4, "big") and x == x:
            fail("f32", bits, x)
        counts["msgpack decodes ours"] += 1
    return valid


# ---- agreement with the model, on anything -------------------------------------------------

def run(f):
    try:
        return f()
    except M.Err as e:
        return e.word()


def mutate(rng, b):
    b = bytearray(b)
    for _ in range(rng.randrange(1, 4)):
        k = rng.randrange(6)
        at = rng.randrange(len(b) + 1)
        if k == 0 and at < len(b):
            b[at] ^= 1 << rng.randrange(8)
        elif k == 1 and at < len(b):
            b[at] = rng.choice([0xC1, 0xC7, 0xC9, 0xD7, 0xD6, 0xFF, 0x90, 0x91, 0x81, 0xDD, 0xDB, 0xA2, 0xC0, rng.randrange(256)])
        elif k == 2:
            del b[at:]
        elif k == 3:
            b[at:at] = rng.randbytes(rng.randrange(1, 5))
        elif k == 4:
            b[at:at] = bytes([rng.choice([0x91, 0x81])]) * rng.choice([1, 2, 63, 64, 65, 127, 128, 129])
        else:
            del b[at:at + rng.randrange(1, 4)]
    return bytes(b)


def random_bytes(rng):
    n = rng.randrange(64)
    alphabet = [0x90, 0x91, 0x92, 0x81, 0xA1, 0xA2, 0xC0, 0xC1, 0xC4, 0xC7, 0xCC, 0xD4, 0xD6, 0xD9, 0xDC, 0xFF, 0x00, 0x01, 0x80]
    return bytes(rng.choice(alphabet) if rng.random() < 0.7 else rng.randrange(256) for _ in range(n))


def against_model(rng, data):
    src, tok, n = raw(data), words(), len(data)
    pos = rng.choice([0, 0, 0, rng.randrange(n + 2)])
    depth = rng.choice([0, 1, 2, 3, 64, 127, 128, 129])
    count = rng.choice([0, 1, 2, 15, 16, 2 ** 64 - 1])
    flags = rng.choice([0, 1, 2, 3, 0, 1, 4])
    for what, got, want in (
            ("skip", L.skip(src, n, pos, depth), run(lambda: M.walk(data, pos, depth))),
            ("validate", L.validate(src, n, pos, depth, count, flags), run(lambda: M.validate(data, pos, depth, count, flags)))):
        if got != want:
            fail(f"{what} pos={pos} depth={depth} count={count} flags={flags}", data, hex(got), hex(want))
    got = L.next(src, n, pos, tok, 4)
    want = run(lambda: M.item(data, pos))
    if isinstance(want, tuple):
        if (got, *tok) != want:
            fail("next", data, pos, (got, *tok), want)
    elif got != want:
        fail("next", data, pos, hex(got), hex(want))
    counts["against the model"] += 1
    completes(data, pos, depth, count)
    # what we accept, msgpack accepts (it refuses ext types below -1, which are opaque here)
    if L.validate(src, n, 0, 64, 2 ** 32, 1) == n and not has_reserved_ext(data, 0)[0]:
        try:
            unpack(data)
        except Exception as e:  # noqa: BLE001
            fail("msgpack refuses", data, e)
        counts["msgpack accepts what we accept"] += 1


def completes(data, pos, depth, count):
    """TRUNCATED is truthful: with the model's completion appended the value is valid."""
    for what, flags, limit in (("skip", None, 2 ** 64 - 1), ("validate", 2, count)):
        def call(d):
            if flags is None:
                return L.skip(raw(d), len(d), pos, depth)
            return L.validate(raw(d), len(d), pos, depth, limit, flags)
        r = call(data)
        if r >> 48 != (1 << 15 | M.TRUNCATED):
            continue
        more = M.completion(data, pos)
        if more is None:
            counts["completions too long to try"] += 1
            continue
        got = call(data + more)
        # validate still checks timestamps, one of the two documented exceptions
        if got != len(data) + len(more) and not (flags is not None and got >> 48 == (1 << 15 | M.TIMESTAMP)):
            fail(f"{what}: TRUNCATED, but the completion gives {got:#x}", data, pos, depth, limit, more[:64])
        counts["truncations completed"] += 1


def has_reserved_ext(data, p):
    end, kind, val, _, ty = M.item(data, p)
    found = kind == M.EXT and 2 ** 63 <= ty < 2 ** 64 - 1
    if kind in (M.ARRAY, M.MAP):
        for _ in range(val * (2 if kind == M.MAP else 1)):
            f, end = has_reserved_ext(data, end)
            found = found or f
    return found, end


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--n", type=int, default=3000)
    a.add_argument("--seed", type=int, default=1)
    args = a.parse_args()
    rng = random.Random(args.seed)
    valid = both_ways(rng, args.n)
    for data in valid:
        against_model(rng, data)
        for _ in range(8):
            against_model(rng, mutate(rng, data))
    for _ in range(args.n * 10):
        against_model(rng, random_bytes(rng))
    print(f"difftest seed {args.seed}: " + ", ".join(f"{v} {k}" for k, v in counts.items()) + ": ok")


if __name__ == "__main__":
    main()
