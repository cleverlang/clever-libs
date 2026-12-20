#!/usr/bin/env python3
"""Prints b2sCompress's ten unrolled rounds (RFC 7693 section 2.7's SIGMA as constant
indices), the body of src/blake2s.clvr between the `rounds` markers.
Run: python3 -I tools/gen_blake2s.py"""
SIGMA = [
    [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15],
    [14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3],
    [11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4],
    [7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8],
    [9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13],
    [2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9],
    [12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11],
    [13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10],
    [6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5],
    [10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0],
]
COLS = [(0, 4, 8, 12), (1, 5, 9, 13), (2, 6, 10, 14), (3, 7, 11, 15),
        (0, 5, 10, 15), (1, 6, 11, 12), (2, 7, 8, 13), (3, 4, 9, 14)]
for r in range(10):
    print(f"  // round {r}")
    for i, (a, b, c, d) in enumerate(COLS):
        x, y = SIGMA[r][2 * i], SIGMA[r][2 * i + 1]
        n = f"{r}_{i}"
        print(f"  val (a{n}, b{n}, c{n}, d{n}) = b2sG(v{a}, v{b}, v{c}, v{d}, m{x}, m{y})")
        print(f"  v{a} = a{n}; v{b} = b{n}; v{c} = c{n}; v{d} = d{n}")
