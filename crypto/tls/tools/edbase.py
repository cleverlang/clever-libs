#!/usr/bin/env python3
"""The fixed-base table of Ed25519 signing (src/crypto/edbase.clvr): for i = 0..31 and
j = 1..8, j * 256^i * B in the affine "Niels" form (y + x, y - x, 2 d x y) mod p, each
reduced below p and written as four 64-bit limbs. Exact integer arithmetic (RFC 8032's curve and base point); printed as a
Clever constant. Run: python3 -I tools/edbase.py > table.txt

With the argument "verify": the constants of src/crypto/ed25519.clvr instead (d, 2 d,
sqrt(-1) and the odd multiples i B, i = 1, 3, ..., 127, in the same form and limbs).
"""
import sys
p = 2**255 - 19
d = (-121665 * pow(121666, p - 2, p)) % p
By = 4 * pow(5, p - 2, p) % p
Bx = 15112221349535400772501151409588531511454012693041857206046113283949847762202


def add(P, Q):
    (x1, y1), (x2, y2) = P, Q
    t = d * x1 * x2 * y1 * y2 % p
    x3 = (x1 * y2 + y1 * x2) * pow(1 + t, p - 2, p) % p
    y3 = (y1 * y2 + x1 * x2) * pow(1 - t, p - 2, p) % p
    return (x3, y3)


def limbs(v):
    assert 0 <= v < p
    return [(v >> (64 * k)) & ((1 << 64) - 1) for k in range(4)]


assert (-Bx * Bx + By * By - 1 - d * Bx * Bx * By * By) % p == 0


def hexs(vs):
    return ", ".join(f"0x{v:016x}" for v in vs)


if sys.argv[1:] == ["verify"]:
    sqrtm1 = pow(2, (p - 1) // 4, p)
    assert sqrtm1 * sqrtm1 % p == p - 1
    print("// d = -121665 / 121666, 2 d, and sqrt(-1) = 2^((p - 1) / 4), as four 64-bit limbs")
    print("const ED_D: Array<U64, 4> =\n  [" + hexs(limbs(d)) + "]")
    print("const ED_2D: Array<U64, 4> =\n  [" + hexs(limbs(2 * d % p)) + "]")
    print("const SQRT_M1: Array<U64, 4> =\n  [" + hexs(limbs(sqrtm1)) + "]")
    print("// i B for odd i = 1, 3, ..., 127 as 12 limbs each: y + x, y - x, 2 d x y (affine)")
    print("const B_ODD: Array<U64, 768> = [")
    b2 = add((Bx, By), (Bx, By))
    P, ent = (Bx, By), []
    for i in range(64):
        x, y = P
        ent += limbs((y + x) % p) + limbs((y - x) % p) + limbs(2 * d * x * y % p)
        P = add(P, b2)
    for k in range(0, len(ent), 4):
        print("  " + hexs(ent[k:k + 4]) + ("," if k + 4 < len(ent) else ""))
    print("]")
    sys.exit(0)
rows = []
base = (Bx, By)
for i in range(32):
    P = base
    for j in range(1, 9):
        x, y = P
        rows.append(limbs((y + x) % p) + limbs((y - x) % p) + limbs(2 * d * x * y % p))
        P = add(P, base)
    for _ in range(8):           # base <- 256 * base
        base = add(base, base)
flat = [v for r in rows for v in r]
assert len(flat) == 32 * 8 * 12
print(f"// {len(flat)} limbs: j * 256^i * B (i = 0..31, j = 1..8) as (y + x, y - x, 2 d x y), 4 limbs each")
print("private const EDB: Array<U64, 3072> = [")
for k in range(0, len(flat), 4):
    print("  " + ", ".join(f"0x{v:016x}u64" for v in flat[k:k + 4]) + ("," if k + 4 < len(flat) else ""))
print("]")
