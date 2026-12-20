#!/usr/bin/env python3
"""The canonical name order (RFC 4034 §6.1): dns_name_cmp against the model's key order on
random name pairs (shared prefixes and suffixes, case variants, binary octets, empty and
maximal labels), and the order's laws checked on the results: antisymmetry on every pair,
transitivity on every sorted triple.

    tests/name_test.py --n 200000 --seed 1     (needs out/test/libclever_dns.dylib)
"""
import ctypes
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import model  # noqa: E402

ROOT = os.path.dirname(HERE)


def lib():
    L = ctypes.CDLL(os.path.join(ROOT, "out/test/libclever_dns.dylib"))
    L.dns_name_cmp.restype = ctypes.c_uint64
    L.dns_name_cmp.argtypes = [ctypes.c_char_p, ctypes.c_uint64, ctypes.c_char_p, ctypes.c_uint64]
    return L


def rlabel(r):
    k = r.random()
    if k < 0.4:
        return bytes(r.choice(b"abcAB") for _ in range(r.randint(1, 3)))
    if k < 0.7:
        return bytes(r.choice(b"aAzZ09-_@[`{") for _ in range(r.randint(1, 6)))
    if k < 0.9:
        return r.randbytes(r.randint(1, 8))
    return bytes([r.choice(b"aA")]) * r.choice([1, 62, 63])


def rname(r, pool):
    if pool and r.random() < 0.5:
        ls = list(r.choice(pool))
        op = r.randrange(4)
        if op == 0 and ls:
            i = r.randrange(len(ls))
            ls[i] = bytes(c ^ 32 if 65 <= (c | 32) - 32 <= 90 else c for c in ls[i])   # flip case
        elif op == 1:
            ls.insert(0, rlabel(r))
        elif op == 2 and ls:
            ls.pop(0)
        elif ls:
            ls[r.randrange(len(ls))] = rlabel(r)
    else:
        ls = [rlabel(r) for _ in range(r.randint(0, 5))]
    while sum(len(l) + 1 for l in ls) + 1 > 255:
        ls.pop()
    return ls


def main():
    a = sys.argv
    n = int(a[a.index("--n") + 1]) if "--n" in a else 200000
    seed = int(a[a.index("--seed") + 1]) if "--seed" in a else 1
    r = random.Random(seed)
    L = lib()
    pool, bad = [], 0
    res = {}
    for i in range(n):
        x, y = rname(r, pool), rname(r, pool)
        pool.append(x)
        if len(pool) > 64:
            pool.pop(r.randrange(len(pool)))
        wx, wy = model.wire(x), model.wire(y)
        got = L.dns_name_cmp(wx, len(wx), wy, len(wy))
        want = model.name_cmp(x, y) + 1
        back = L.dns_name_cmp(wy, len(wy), wx, len(wx))
        if got != want or back != 2 - got:
            bad += 1
            if bad <= 5:
                print("differ: %s vs %s: clever %d (reverse %d), model %d" % (wx.hex(), wy.hex(), got, back, want))
        res[(wx, wy)] = got
    # transitivity over the distinct names seen, sorted by the model
    names = sorted({model.wire(x) for x in pool})
    for i in range(len(names)):
        for j in range(len(names)):
            for k in range(len(names)):
                ab = L.dns_name_cmp(names[i], len(names[i]), names[j], len(names[j]))
                bc = L.dns_name_cmp(names[j], len(names[j]), names[k], len(names[k]))
                ac = L.dns_name_cmp(names[i], len(names[i]), names[k], len(names[k]))
                if ab == 0 and bc == 0 and ac != 0:
                    bad += 1
    # malformed input is answered, not trapped on
    for _ in range(2000):
        x = r.randbytes(r.randint(0, 20))
        if L.dns_name_cmp(x, len(x), b"\0", 1) not in (0, 1, 2, 3):
            bad += 1
    print("names: %d pairs, %d^3 triples, %d wrong" % (n, len(names), bad))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
