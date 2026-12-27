"""The wasm module against the native library: the same calls, the same results and bytes.

    python tests/wasm.py MODULE.wasm [--seed S]     (MSGPACK_LIB: the native library)

The calls: every exact vector through its put (with exact and one byte too little room), size,
getter, next, skip and validate; prefixes of the short ones; the error inputs of vectors.py;
and random and mutated inputs and random encoder arguments.
"""
import argparse
import ctypes as C
import json
import os
import random
import subprocess
import sys
import tempfile

import difftest as D
import vectors as V
from lib import L, SIGNATURES, U8, U32, I8, U64, I64, P, W

HERE = os.path.dirname(os.path.abspath(__file__))
GETTERS = ["get_bool", "get_uint", "get_int", "get_f32", "get_f64", "get_str", "get_bin", "get_array", "get_map",
           "get_ext", "get_timestamp"]
cases = []


def call(name, *args):
    """Records one call. Arguments follow lib.SIGNATURES: bytes for a buffer pair, an int for a
    result slice (its length in words), an int for a scalar."""
    types, out, i, a = SIGNATURES[name][0], [], 0, list(args)
    while i < len(types):
        t, v = types[i], a.pop(0)
        if t in (P, W):
            out.append(["b", bytes(v).hex()] if t is P else ["w", v])
            i += 2
            continue
        out.append(["n", v] if t in (U8, U32, I8) else ["q", str(v)])
        i += 1
    cases.append({"f": name, "a": out})


def native(case):
    args, bufs, types, i = [], [], SIGNATURES[case["f"]][0], 0
    for kind, v in case["a"]:
        if kind in "bw":
            data = bytes.fromhex(v) if kind == "b" else (7).to_bytes(8, "little") * v
            buf = (C.c_uint8 * len(data)).from_buffer_copy(data)
            bufs.append(buf)
            args += [buf if kind == "b" else C.cast(buf, W), len(data) if kind == "b" else v]
            i += 2
        else:
            args.append(int(v))
            i += 1
    r = getattr(L, case["f"])(*args)
    if SIGNATURES[case["f"]][1] not in (U64,):
        r = int(r)
    return [str(r), [bytes(b).hex() for b in bufs]]


def decode_calls(data, pos=0):
    call("next", data, pos, 4)
    call("skip", data, pos, 64)
    call("validate", data, pos, 64, 2 ** 40, 0)
    call("get_nil", data, pos)
    for g in GETTERS:
        call(g, data, pos, 4)


def build(seed):
    rng = random.Random(seed)
    for _, op, args, want, sargs, _ in V.V:
        payload = [x for x in args]
        for cap in (len(want) + 2, len(want) + 1):
            call("put_" + op, b"\xaa" * cap, 2, *payload)
        call("size_" + op, *sargs)
        decode_calls(want)
        if len(want) <= 40:
            for k in range(len(want)):
                decode_calls(want[:k])
    errors = [bytes.fromhex(d) for d, _, _ in V.TRUTHFUL]
    errors += [bytes.fromhex(d) for d in ["c1", "90", "dc", "ddff", "91de01", "a3ff", "d7ffffffffff", "d4ff00"]]
    errors += [b"\x91" * 129 + b"\xc0", b"\x91" * 128 + b"\xc0", b"\xa2\xc0\xaf", b"\xa3\xed\xa0\x80"]
    for data in errors:
        decode_calls(data)
    for _ in range(1500):
        data = D.random_bytes(rng)
        decode_calls(data, rng.choice([0, 0, rng.randrange(len(data) + 2)]))
        data = D.mutate(rng, D.ours_encode(D.value(rng))[:300])
        call("skip", data, 0, rng.choice([0, 2, 64, 128, 129]))
        call("validate", data, 0, rng.choice([0, 2, 64, 128]), rng.choice([0, 2, 16, 2 ** 64 - 1]), rng.randrange(5))
        call("next", data, 0, rng.choice([3, 4]))
    for _ in range(2000):
        u = rng.getrandbits(rng.choice([4, 7, 8, 15, 16, 31, 32, 63, 64]))
        s = u - 2 ** 63 if u < 2 ** 64 else 0
        s = rng.choice([s, -(u >> 1), u >> 1])
        cap, off = rng.randrange(40), rng.choice([0, 1, 3, 2 ** 64 - 1])
        body = rng.randbytes(rng.randrange(20))
        fill = b"\xaa" * cap
        call("put_uint", fill, off, u)
        call("put_int", fill, off, s)
        call("put_ext", fill, off, rng.randrange(-128, 128), body)
        call("put_timestamp", fill, off, s, rng.choice([0, 1, 999999999, 10 ** 9, 2 ** 32 - 1]))
        call("put_str", fill, off, body)
        call("put_bool", fill, off, rng.randrange(256))
        call("put_f32", fill, off, u & 0xFFFFFFFF)
        for name in ("put_map", "put_array", "put_str_header", "put_bin_header"):
            call(name, fill, off, u)
        for name in ("size_uint", "size_str", "size_bin", "size_ext", "size_array", "size_map", "size_str_header",
                     "size_bin_header", "error_code"):
            call(name, u)
        call("size_int", s)
        call("is_error", u)
        call("error_pos", u)


def main():
    a = argparse.ArgumentParser()
    a.add_argument("module")
    a.add_argument("--seed", type=int, default=1)
    args = a.parse_args()
    build(args.seed)
    want = [native(c) for c in cases]
    with tempfile.NamedTemporaryFile("w", suffix=".jsonl") as f:
        f.write("".join(json.dumps(c) + "\n" for c in cases))
        f.flush()
        p = subprocess.run(["node", os.path.join(HERE, "wasm", "run.mjs"), args.module, f.name],
                           capture_output=True, text=True, timeout=600)
    if p.returncode:
        sys.exit("wasm: " + p.stderr[-2000:])
    missing = set(SIGNATURES) - {c["f"] for c in cases}
    if missing:
        sys.exit(f"wasm: no call of {sorted(missing)}")
    got = [json.loads(x) for x in p.stdout.splitlines()]
    if len(got) != len(want):
        sys.exit(f"wasm: {len(got)} results for {len(want)} calls")
    for c, g, w in zip(cases, got, want):
        if g != w:
            sys.exit(f"wasm: {c['f']} {str(c['a'])[:300]}: wasm {str(g)[:200]}, native {str(w)[:200]}")
    print(f"wasm seed {args.seed}: {len(cases)} calls of {len({c['f'] for c in cases})} exports agree with native: ok")


if __name__ == "__main__":
    main()
