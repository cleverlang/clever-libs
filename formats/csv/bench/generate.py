#!/usr/bin/env python3
"""Writes the benchmark inputs into bench/data/. Seeded; standard library only.

    python3 bench/generate.py [--seed 1]
"""

import argparse
import random
from pathlib import Path

DATA = Path(__file__).resolve().parent / "data"
MB = 1_000_000
WORDS = ["alpha", "bravo", "charlie", "delta", "echo", "foxtrot", "golf", "hotel", "india",
         "juliett", "kilo", "lima", "mike", "november", "oscar", "papa", "quebec", "romeo"]
UNICODE = ["é", "ß", "λ", "Ж", "नमस्ते", "中文", "日本語", "한글", "€", "😀", "🚀", "a", "word"]


def typical(rng, i):
    """Eight columns as in an exported table; about one field in sixteen is quoted."""
    note = rng.choice(WORDS) + " " + rng.choice(WORDS)
    if rng.random() < 0.5:
        note = f'"{note}, {rng.choice(WORDS)}"'
    return ",".join([
        str(i), rng.choice(WORDS), rng.choice(WORDS), str(rng.randrange(100000)),
        f"{rng.random() * 1000:.2f}", "2026-%02d-%02d" % (rng.randint(1, 12), rng.randint(1, 28)),
        rng.choice(["true", "false", ""]), note,
    ])


def quoted(rng, i):
    cells = []
    for _ in range(6):
        parts = [rng.choice(WORDS + ['""', '""', ",", "\r\n", " "]) for _ in range(6)]
        cells.append('"' + "".join(parts) + '"')
    return ",".join(cells)


def unicode_row(rng, i):
    return ",".join("".join(rng.choice(UNICODE) for _ in range(rng.randint(1, 5)))
                    for _ in range(8))


def long_row(rng, i):
    return ",".join(rng.choice(WORDS) * (65536 // 6) for _ in range(4))


def wide_row(rng, i):
    return ",".join(str(rng.randrange(1_000_000)) for _ in range(10_000))


def narrow_row(rng, i):
    return ",".join(rng.choice("0123456789") for _ in range(4))


def build(size, row, seed):
    """Whole rows with CRLF ends until `size` bytes are reached."""
    rng = random.Random(seed)
    out = []
    total = i = 0
    while total < size:
        line = (row(rng, i) + "\r\n").encode()
        out.append(line)
        total += len(line)
        i += 1
    return b"".join(out)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--seed", type=int, default=1)
    seed = parser.parse_args().seed
    DATA.mkdir(exist_ok=True)
    files = {
        "small": build(1000, typical, seed),
        "large": build(50 * MB, typical, seed),
        "wide": build(20 * MB, wide_row, seed),
        "long": build(20 * MB, long_row, seed),
        "quoted": build(20 * MB, quoted, seed),
        "unicode": build(20 * MB, unicode_row, seed),
        "narrow": build(20 * MB, narrow_row, seed),
    }
    ten = build(10 * MB, typical, seed)
    # An open quote at the very end: everything before it has to be read first.
    files["malformed_late"] = ten + b'"never closed'
    # A byte after a closing quote in the second record: a parser can stop at once.
    cut = ten.index(b"\r\n") + 2
    files["malformed_early"] = ten[:cut] + b'"a"b\r\n' + ten[cut:]
    for n in (1, 2, 4, 8, 16, 32, 64):
        files[f"linear_{n:02}"] = build(n * MB, typical, seed)
    for name, data in files.items():
        (DATA / f"{name}.csv").write_bytes(data)
        print(f"{name}: {len(data)} bytes")


if __name__ == "__main__":
    main()
