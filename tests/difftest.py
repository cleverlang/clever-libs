#!/usr/bin/env python3
"""Differential test of the parser: mutated messages through Clever (C at -O2, the same
under ASan/UBSan, both Wasm builds under node --no-maglev) against tests/model.py, exactly
(error code and position included).

    tests/difftest.py --n 20000 --seed 1 [--san] [--wasm a.wasm,b.wasm] [--refs]

With --refs the driver (out/test/driver-refs: Clever, ldns and c-ares under ASan/UBSan)
also prints the reference libraries' parses; those are compared
with the model only where both accept, and every disagreement is written to the private
security inbox (never to this repository; docs/DESIGN.md §8), the run's output naming
only how many there were.
"""
import os
import random
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import corpus  # noqa: E402
import model  # noqa: E402


def mutate(r, m, pool):
    m = bytearray(m)
    k = r.randrange(12)
    if k == 0 and m:                       # bit flips
        for _ in range(r.randint(1, 4)):
            i = r.randrange(len(m))
            m[i] ^= 1 << r.randrange(8)
    elif k == 1 and m:                     # random bytes
        for _ in range(r.randint(1, 3)):
            m[r.randrange(len(m))] = r.getrandbits(8)
    elif k == 2:                           # truncation
        m = m[:r.randrange(len(m) + 1)]
    elif k == 3:                           # insertion
        i = r.randrange(len(m) + 1)
        m[i:i] = r.randbytes(r.randint(1, 4))
    elif k == 4 and m:                     # deletion
        i = r.randrange(len(m))
        del m[i:i + r.randint(1, 4)]
    elif k == 5 and len(m) >= 12:          # counts
        struct.pack_into(">H", m, r.choice([4, 6, 8, 10]), r.choice([0, 1, 2, 3, r.getrandbits(16), r.getrandbits(4)]))
    elif k == 6 and len(m) > 14:           # a pointer anywhere, to anywhere (loops, forward)
        i = r.randrange(12, len(m) - 1)
        t = r.choice([i, i - 1, i + 1, r.randrange(len(m)), 12, r.getrandbits(14)])
        struct.pack_into(">H", m, i, 0xC000 | (t & 0x3FFF))
    elif k == 7 and len(m) > 14:           # rewrite an existing pointer
        ps = [i for i in range(12, len(m) - 1) if m[i] & 0xC0 == 0xC0]
        if ps:
            i = r.choice(ps)
            t = r.choice([i, i + 2, r.randrange(len(m)), (m[i] & 0x3F) << 8 | m[i + 1]])
            struct.pack_into(">H", m, i, 0xC000 | (t & 0x3FFF))
    elif k == 8 and len(m) > 12:           # label length bytes
        i = r.randrange(12, len(m))
        m[i] = r.choice([0, 63, 64, 0x40, 0x80, 0xBF, 0xFF, m[i] + 1 & 255, m[i] - 1 & 255])
    elif k == 9:                           # splice two messages
        o = r.choice(pool)
        a, b = r.randrange(len(m) + 1), r.randrange(len(o) + 1)
        m = m[:a] + o[b:]
    elif k == 10 and len(m) > 14:          # an RDLENGTH-ish 16-bit field
        i = r.randrange(12, len(m) - 1)
        v = (m[i] << 8 | m[i + 1])
        struct.pack_into(">H", m, i, r.choice([0, v + 1 & 0xFFFF, v - 1 & 0xFFFF, 0xFFFF]))
    elif k == 11:                          # a long name: many labels / long label
        i = r.randrange(12, max(13, len(m)))
        ls = b"".join(bytes([n]) + b"a" * n for n in [r.choice([1, 63, 62, 30])] * r.randint(1, 10))
        m[i:i] = ls
    return bytes(m)


def cases(n, seed):
    r = random.Random(seed)
    base = corpus.corpus(max(200, n // 20), seed)
    out = list(base[: n // 10])
    while len(out) < n:
        m = r.choice(base)
        for _ in range(r.choice([1, 1, 1, 2, 3])):
            m = mutate(r, m, base)
        out.append(m[:65535])
    return out[:n]


def model_line(m):
    res = model.parse(m)
    if res[0] == "err":
        return "E %d %d" % (res[1], res[2])
    _, total, h, recs = res
    parts = ["K %d" % total]
    parts.append(" ".join(str(h[k]) for k in ("id", "flags", "qd", "an", "ns", "ar", "opt", "udp", "ercode", "version", "do", "qname", "qwl", "qtype", "qclass")))
    for rc in recs:
        parts.append(",".join(str(x) for x in rc))
    if recs:
        names = [model.fold(model.wire(model.name_at(m, rc[0]))).hex() for rc in recs]
        parts.append("N " + ":".join(names))
    return " ".join(parts)


def encode_all(msgs):
    """(message, dns_encode of it) through out/test/libclever_dns.dylib"""
    import ctypes
    L = ctypes.CDLL(os.path.join(ROOT, "out/test/libclever_dns.dylib"))
    for f in (L.dns_parse, L.dns_encode):
        f.restype = ctypes.c_uint64
    idx = ctypes.create_string_buffer(8224)
    out = ctypes.create_string_buffer(70000)
    res = []
    for m in msgs:
        if L.dns_parse(m, ctypes.c_uint64(len(m)), idx, ctypes.c_uint64(8224)) >> 63:
            continue
        n = L.dns_encode(out, ctypes.c_uint64(70000), m, ctypes.c_uint64(len(m)), idx, ctypes.c_uint64(8224))
        if n >> 63 == 0:
            res.append((m, out.raw[:n]))
    return res


def run_bin(cmd, data):
    p = subprocess.run(cmd, input=data, capture_output=True)
    if p.returncode != 0:
        sys.stderr.write(p.stderr.decode(errors="replace")[-4000:])
        raise SystemExit("%s exited with %d" % (cmd[0], p.returncode))
    return p.stdout.decode().split("\n")


def main():
    a = sys.argv
    n = int(a[a.index("--n") + 1]) if "--n" in a else 20000
    seed = int(a[a.index("--seed") + 1]) if "--seed" in a else 1
    wasm = a[a.index("--wasm") + 1].split(",") if "--wasm" in a else []
    cs = cases(n, seed)
    data = b"".join(struct.pack("<I", len(m)) + m for m in cs)
    want = [model_line(m) for m in cs]
    runs = [("c", [os.path.join(ROOT, "out/test/driver")])]
    if "--san" in a:
        runs.append(("asan", [os.path.join(ROOT, "out/test/driver-san")]))
    for w in wasm:
        runs.append((os.path.basename(w), ["node", "--no-maglev", "--stack-size=4000", os.path.join(HERE, "wasm", "driver.mjs"), w]))
    fails = 0
    for name, cmd in runs:
        got = run_bin(cmd, data)
        bad = [i for i in range(n) if got[i] != want[i]]
        if bad:
            fails += 1
            i = bad[0]
            print("%s: %d of %d differ; first case %d (%s)\n  model:  %s\n  clever: %s" % (name, len(bad), n, i, cs[i].hex(), want[i][:300], got[i][:300]))
        else:
            acc = sum(1 for w_ in want if w_.startswith("K"))
            print("%s: %d cases agree with the model (%d accepted, %d rejected)" % (name, n, acc, n - acc))
    if "--refs" in a:
        import refcmp
        refcmp.compare(cs, want, os.path.join(ROOT, "out/test/driver-refs"), seed)
        # Clever's encoder's output, to the model and to the reference libraries: every
        # accepted message re-encoded must read as the same records
        enc = encode_all([m for m, w in zip(cs, want) if w.startswith("K")])
        bad_enc = sum(1 for m, e in enc if model.ref_form(e) != model.ref_form(m))
        print("encoder: %d messages re-encoded, %d read differently by the model" % (len(enc), bad_enc))
        fails += 1 if bad_enc else 0
        refcmp.compare([e for _, e in enc], [model_line(e) for _, e in enc], os.path.join(ROOT, "out/test/driver-refs"), seed + 1000)
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
