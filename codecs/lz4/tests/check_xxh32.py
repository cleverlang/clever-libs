#!/usr/bin/env python3
"""XXH32 (src/xxhash32.clvr) against xxhsum's sanity vectors and a model.

    python3 -I tests/check_xxh32.py TRIAGE

TRIAGE is tests/c/triage.c built with tests/unit: `TRIAGE xxh32` prints Clever's XXH32 of
xxhsum's sanity buffer at every length 0..2367 with seeds 0 and 2654435761. Each must
equal the model's (tests/corpus.py's XXH32, written from the spec), and the six vectors
xxhsum checks must be the published values.
"""
import os
import runpy
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
xxh32 = runpy.run_path(os.path.join(HERE, "corpus.py"))["xxh32"]
P32, P64 = 2654435761, 11400714785074694797
PUBLISHED = {(0, 0): 0x02CC5D05, (0, P32): 0x36B78AE7, (1, 0): 0xCF65B03E, (1, P32): 0xB4545AA4,
             (14, 0): 0x1208E7E2, (14, P32): 0x6AF1D1FE, (222, 0): 0x5BD11DBD, (222, P32): 0x58803C5F}


def main():
    buf, g = bytearray(), P32
    for _ in range(2367):
        buf.append((g >> 56) & 0xFF)
        g = (g * P64) & 0xFFFFFFFFFFFFFFFF
    out = subprocess.run([sys.argv[1], "xxh32"], capture_output=True, text=True, check=True).stdout.split("\n")
    seen = 0
    for line in out:
        if not line:
            continue
        n, a, b = line.split()
        n = int(n)
        for seed, got in ((0, int(a, 16)), (P32, int(b, 16))):
            want = xxh32(bytes(buf[:n]), seed)
            if got != want:
                sys.exit(f"XXH32 length {n} seed {seed}: Clever {got:08x}, model {want:08x}")
            if (n, seed) in PUBLISHED and got != PUBLISHED[(n, seed)]:
                sys.exit(f"XXH32 length {n} seed {seed}: {got:08x}, published {PUBLISHED[(n, seed)]:08x}")
        seen += 1
    if seen != 2368:
        sys.exit(f"expected 2368 lengths, got {seen}")
    print(f"xxh32: {seen * 2} values match the model, the 8 published vectors among them")


if __name__ == "__main__":
    main()
