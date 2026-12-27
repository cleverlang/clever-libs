#!/usr/bin/env python3
"""Mutation fuzzer for clever-csv. Standard library only, deterministic for a given seed and
number of rounds.

    python3 tests/fuzz.py [--seed S] [--seconds 60 | --rounds N] [--asan]

Inputs are mutated from a small corpus and given to tests/driver with random options. A case
fails when the driver exits non-zero, is killed by a signal, writes to standard error or gives
no answer in time; when parse, validate or Reader differ from the model (tests/driver/model.py),
and so from each other; or when a parsed table is not read back from its own serialization.
A second stream writes rows made of mutated bytes and parses the result back.

With --seconds the number of rounds depends on the machine; the run of round k depends only on
the seed and k. --asan runs a build with AddressSanitizer (through C).
"""

import argparse
import random
import sys
import time
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent / "driver"))
import model as m  # noqa: E402

BATCH = 500
TIMEOUT = 60  # seconds for one batch; a batch normally takes well under one second

CORPUS = [
    b"",
    b"\n",
    b"\r\n\r\n",
    b"a,b,c\n1,2,3\n",
    b"name,city\r\n\"Doe, J\",\"Pune\"\r\n",
    b'"a""b","c\r\nd",\r\n',
    b'""\n""\n',
    b"x,,\n,,\n",
    b'a"b,c\n',
    b'"a"b,c\n',
    b'"unterminated,\n',
    b"\xef\xbb\xbfh1,h2\nv1,v2\n",
    b'\xef\xbb\xbf"\xef\xbb\xbf",a\n',
    "é,€,😀\n".encode(),
    b"\xc0\xaf,\xed\xa0\x80,\xf4\x90\x80\x80\n",
    b"a;b\tc|d e'f=g\n",
    b"=1,+2,-3,@4,\t5,\r6\n",
    b"\x00,\x00\x00\n",
    b"h,h\n1,2\n",
    b"a\rb\nc\r\nd",
]
TOKENS = [b",", b'"', b'""', b"\r", b"\n", b"\r\n", b";", b"\t", b"|", b" ", b"'", b"=",
          m.BOM, b"\x00", b"\xff", "é".encode(), "😀".encode(), b"a", b"ab,", b'",', b',"']


def mutate(rng, data):
    for _ in range(rng.choice([1, 1, 2, 3, 6])):
        i = rng.randint(0, len(data))
        j = min(len(data), i + rng.choice([0, 1, 1, 2, 5, 20]))
        what = rng.randrange(7)
        if what == 0:
            data = data[:i] + rng.choice(TOKENS) + data[i:]
        elif what == 1:
            data = data[:i] + data[j:]
        elif what == 2:
            data = data[:i] + rng.choice(TOKENS) + data[j:]
        elif what == 3:
            data = data[:i] + data[i:j] * rng.choice([2, 3, 8, 50]) + data[j:]
        elif what == 4:
            data = data[:i] + rng.choice(CORPUS) + data[i:]
        elif what == 5 and data:
            k = rng.randrange(len(data))
            data = data[:k] + bytes([data[k] ^ (1 << rng.randrange(8))]) + data[k + 1:]
        else:
            data = data[:i]
    return data[:4096]


def large(rng):
    """Now and then: a long field, many columns, many records or many quotes."""
    n = rng.choice([10_000, 100_000, 300_000])
    return rng.choice([
        b"a" * n,
        b'"' + b"a," * (n // 2) + b'"',
        b'"' * n,
        b"," * n,
        b"\n" * n,
        b"a,b\r\n" * (n // 5),
        b'"""\n"\n' * (n // 6),
        b"a," + b"x" * rng.randrange(2000) + rng.choice([b"\xff", "é".encode(), b'""']) + b"y" * 700
        + b"\nb,c\n",
    ])


def options(rng):
    d = rng.choice([44] * 10 + [59, 9, 124, 32, 39, 0, 61, 34])
    flags = rng.getrandbits(5) | (m.UTF8 if rng.random() < 0.1 else 0)
    limit = lambda: rng.choice([0, 1, 2, 3, 8, 100]) if rng.random() < 0.08 else m.NONE
    return d, flags, limit(), limit(), limit()


def expected(line):
    """What an A case must print: parse, validate, Reader, round trip, ChunkReader, views."""
    parsed = m.parse_line(line)
    words = line.split(" ")
    valid = m.parse_line("V " + " ".join(words[1:]))
    again = parsed
    if parsed.startswith("OK"):
        again = "SAME"
        header, rows = m.decode_table(parsed)
        records = ([header] if header is not None else []) + rows
        for r, row in enumerate(records):
            width = len(records[0])
            if len(row) != width:  # Table.serialize refuses a table of uneven widths
                again = f"E InconsistentWidth 0 {r} {min(len(row), width)}"
                break
    return "|".join([parsed, valid, parsed, again, "SAME", "SAME"])


def parser_round(driver, rng, pool):
    lines = []
    for _ in range(BATCH):
        if rng.random() < 0.0015:
            data = large(rng)
        else:
            data = mutate(rng, rng.choice(pool))
            if len(pool) < 3000 and rng.random() < 0.05:
                pool.append(data)
        d, flags, mf, mc, mr = options(rng)
        lines.append(m.case("A", data, d, flags, mf, mc, mr))
    return lines, [expected(line) for line in lines]


def writer_round(driver, rng, pool):
    cases = []
    for _ in range(BATCH // 2):
        width = rng.randint(1, 4)
        rows = [[mutate(rng, rng.choice(pool))[:60] for _ in range(width)]
                for _ in range(rng.randint(0, 4))]
        d = rng.choice([44] * 6 + [59, 9, 124, 32, 39, 0, 61])
        flags = rng.choice([0, 1, 2, 3, 4, 8, 9, 10])
        cases.append((rows, d, flags))
    lines = [m.write_case(*c) for c in cases]
    want = [m.serialize_line(*c) for c in cases]
    # Parse what the model says is written: it must give the rows back.
    for (rows, d, flags), written in zip(cases, list(want)):
        if not written.startswith("OK"):
            continue
        if flags & m.W_PREFIX:
            rows = [[b"'" + f if m._formula(f) else f for f in r] for r in rows]
        options_ = m.SKIP_BOM | rng.choice([0, m.LENIENT, m.SKIP_BLANK])
        lines.append(m.case("P", bytes.fromhex(written[4:]), d, options_))
        want.append(m.show_table(rows, False))
    return lines, want


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--seed", type=int, default=1)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--seconds", type=float, default=60.0)
    group.add_argument("--rounds", type=int)
    parser.add_argument("--asan", action="store_true")
    args = parser.parse_args()

    driver = m.Driver(asan=args.asan)
    pool = list(CORPUS)
    started = time.monotonic()
    rounds = parsed = written = 0
    while (rounds < args.rounds) if args.rounds else (time.monotonic() - started < args.seconds):
        rng = random.Random(f"{args.seed} {rounds}")
        writer = rounds % 5 == 4
        lines, want = (writer_round if writer else parser_round)(driver, rng, pool)
        got, why = driver.attempt(lines, TIMEOUT)
        if got is None:
            line, why = driver.culprit(lines, TIMEOUT, why)
            print(f"FAIL round {rounds}: {why}\n  case: {line}")
            return 1
        for line, w, g in zip(lines, want, got):
            if w != g:
                at = next((i for i, (a, b) in enumerate(zip(w, g)) if a != b), len(min(w, g, key=len)))
                a, b = max(0, at - 100), at + 300
                print(f"FAIL round {rounds}\n  case: {line[:2000]}\n  they differ at {at}\n"
                      f"  want {w[a:b]}\n  got  {g[a:b]}")
                return 1
        if writer:
            written += len(lines)
        else:
            parsed += len(lines)
        rounds += 1
    print(f"ok: seed {args.seed}, {'ASan' if args.asan else 'release'} build, {rounds} rounds, "
          f"{parsed} parser cases (each parse, validate, Reader, round trip), {written} writer "
          f"cases, {time.monotonic() - started:.1f} s; no crash, hang or disagreement")
    return 0


if __name__ == "__main__":
    sys.exit(main())
