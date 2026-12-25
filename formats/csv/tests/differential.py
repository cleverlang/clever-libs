#!/usr/bin/env python3
"""Differential tests of clever-csv. Standard library only, seeded.

    python3 tests/differential.py [--cases N] [--seed S] [--rust] [--papaparse]

1. The parser, validator and Reader against the Python model of the behavior table
   (tests/driver/model.py): must be identical, errors and offsets included.
2. The serializer against the model: identical bytes; and Python's csv module must read the
   output back as the rows that were written.
3. The parser against Python's csv module, strict and not. Every difference must belong to one
   of the known classes printed at the end; anything else fails the run.
4. With --rust or --papaparse (see tests/diff_rust, tests/diff_papaparse, which must have been
   installed), the same for those libraries.

Exit 0 when nothing is unexplained.
"""

import argparse
import collections
import csv
import io
import random
import shutil
import subprocess
import sys
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent / "driver"))
import model as m  # noqa: E402

csv.field_size_limit(2**31 - 1)
TESTS = Path(__file__).resolve().parent

PIECES = [b"a", b"b", b"xy", b",", b",", b",", b'"', b'"', b'""', b"\r", b"\n", b"\r\n",
          b" ", b"\t", b";", b"|", b"'", b"=", "é".encode(), "😀".encode(), m.BOM, b"\x00",
          b"\xff", b"\xc3"]
FIELDS = [b"", b"", b"a", b"bc", b"1", b" ", b",", b";", b"\t", b'"', b"\r", b"\n", b"\r\n",
          b"=1", b"+", b"-2", b"@x", "é€".encode(), "😀".encode(), m.BOM, b"\x00", b"'"]
DELIMITERS = [44] * 12 + [59, 9, 124, 32, 39, 0, 61]


def soup(rng):
    return b"".join(rng.choice(PIECES) for _ in range(rng.choice([0, 1, 2, 4, 8, 16, 40])))


def field(rng):
    return b"".join(rng.choice(FIELDS) for _ in range(rng.choice([1, 1, 1, 2, 3])))


def table(rng, ragged=False, names=False):
    width = rng.randint(1, 5)
    rows = []
    for _ in range(rng.randint(0, 6)):
        w = rng.randint(1, 5) if ragged and rng.random() < 0.3 else width
        rows.append([field(rng) for _ in range(w)])
    return rows


def document(rng, d):
    """A well-formed file in one of the RFC 4180 styles, sometimes with mixed line ends."""
    mixed = rng.random() < 0.25
    end = rng.choice([b"\n", b"\r\n", b"\r\n", b"\r"])
    out = bytearray(m.BOM if rng.random() < 0.05 else b"")
    rows = table(rng, ragged=rng.random() < 0.2)
    for i, row in enumerate(rows):
        cells = []
        for f in row:
            if rng.random() < 0.3 or any(c in (d, 34, 13, 10) for c in f):
                f = b'"' + f.replace(b'"', b'""') + b'"'
            cells.append(f)
        out += bytes([d]).join(cells)
        if i + 1 < len(rows) or rng.random() < 0.7:
            out += rng.choice([b"\n", b"\r\n", b"\r"]) if mixed else end
        if rng.random() < 0.05:
            out += end
    return bytes(out)


def parser_input(rng, d):
    r = rng.random()
    if r < 0.45:
        data = document(rng, d)
    elif r < 0.9:
        data = soup(rng)
    else:
        data = bytes(rng.getrandbits(8) for _ in range(rng.randint(0, 30)))
    if rng.random() < 0.15 and data:  # damage it
        i = rng.randrange(len(data))
        data = data[:i] + rng.choice(PIECES) + data[i + rng.randint(0, 1):]
    return data


def parser_case(rng):
    d = rng.choice([34, 10, 13, 200]) if rng.random() < 0.02 else rng.choice(DELIMITERS)
    data = parser_input(rng, d if d < 128 else 44)
    flags = rng.getrandbits(5) | (m.UTF8 if rng.random() < 0.15 else 0)
    if rng.random() < 0.7:
        flags |= m.SKIP_BOM
    limit = lambda: rng.randint(0, 6) if rng.random() < 0.12 else m.NONE
    return m.case("P", data, d, flags, limit(), limit(), limit())


class Report:
    def __init__(self):
        self.counts = collections.Counter()
        self.classes = collections.defaultdict(lambda: [0, None])
        self.failures = []

    def note(self, harness, name, example):
        entry = self.classes[(harness, name)]
        entry[0] += 1
        if entry[1] is None or len(example) < len(entry[1]):
            entry[1] = example

    def fail(self, harness, line, want, got):
        self.failures.append((harness, line, want, got))


def against_model(driver, rng, n, report):
    lines = [parser_case(rng) for _ in range(n)]
    for mode in "PVR":
        moded = [mode + line[1:] for line in lines]
        for line, got in zip(moded, driver.run(moded)):
            want = m.parse_line(line)
            report.counts[f"model-{mode}"] += 1
            if want != got:
                report.fail(f"model-{mode}", line, want, got)
            report.counts["model outcome " + (got.split()[1] if got.startswith("E") else "OK")] += 1


def serializer(driver, rng, n, report):
    cases = []
    for _ in range(n):
        d = rng.choice([34, 13, 130]) if rng.random() < 0.02 else rng.choice(DELIMITERS)
        flags = rng.choice([0, 0, 1, 2, 3, 4, 8, 9, 10, 12])
        rows = table(rng, ragged=rng.random() < 0.1)
        if rows and rng.random() < 0.05:
            rows[rng.randrange(len(rows))] = []
        cases.append((rows, d, flags))
    lines = [m.write_case(*c) for c in cases]
    for (rows, d, flags), line, got in zip(cases, lines, driver.run(lines)):
        report.counts["serialize"] += 1
        want = m.serialize_line(rows, d, flags)
        if got != want:
            report.fail("serialize", line, want, got)
            continue
        if not got.startswith("OK"):
            report.counts["serialize refused " + got.split()[1]] += 1
            continue
        text = bytes.fromhex(got[4:]).decode("latin-1")
        expect = rows
        if flags & m.W_PREFIX:
            expect = [[b"'" + f if m._formula(f) else f for f in r] for r in rows]
        try:
            back = python_rows(text, d, True)
        except csv.Error as e:
            back = str(e)
        report.counts["python reads serializer output"] += 1
        if back != expect:
            report.fail("python reads serializer output", line, expect, back)


def python_rows(text, d, strict):
    reader = csv.reader(io.StringIO(text, newline=""), delimiter=chr(d), strict=strict)
    # A blank line is [] in Python and one empty field here.
    return [[f.encode("latin-1") for f in r] or [b""] for r in reader]


def interop_inputs(rng, n):
    out = []
    for _ in range(n):
        d = rng.choice([44] * 8 + [59, 9, 124])
        out.append((d, parser_input(rng, d)))
    return out


def outcome(line):
    """A driver result as ('ok', rows) or (error kind, None)."""
    if line.startswith("OK "):
        return "ok", m.decode_table(line)[1]
    return line.split()[1], None


def python_differential(driver, inputs, report):
    for strict, name in ((True, "python strict"), (False, "python lenient")):
        flags = m.FLEXIBLE | m.SKIP_BOM | (0 if strict else m.LENIENT)
        lines = [m.case("P", data, d, flags) for d, data in inputs]
        # Python does not know the BOM.
        for (d, data), line, got in zip(inputs, lines, driver.run(lines)):
            report.counts[name] += 1
            text = data.removeprefix(m.BOM).decode("latin-1")
            try:
                theirs = python_rows(text, d, strict)
            except csv.Error as e:
                theirs = None
                why = str(e)
            kind, ours = outcome(got)
            if kind == "ok" and theirs == ours:
                report.counts[name + " agree"] += 1
            elif kind != "ok" and theirs is None:
                report.counts[name + " both refuse"] += 1
            elif kind == "UnterminatedQuote" and not strict:
                report.note(name, "open quote at end of input: refused here, accepted by Python "
                            "(intended: no silent truncation)", line)
            elif kind == "UnexpectedQuote" and strict:
                # Python has no such error; its rows must be those of the lenient parser.
                loose = driver.run([m.case("P", data, d, flags | m.LENIENT)])[0]
                if outcome(loose) == ("ok", theirs):
                    report.note(name, "quote inside an unquoted field: refused here, literal in "
                                "Python (intended: RFC 4180)", line)
                else:
                    report.fail(name, line, f"python {theirs}", f"lenient {loose}")
            else:
                report.fail(name, line, f"python {theirs if theirs is not None else why}", got)


def external(command, lines):
    data = "".join(line + "\n" for line in lines).encode()
    p = subprocess.run(command, input=data, capture_output=True, timeout=300, check=True)
    out = p.stdout.decode().split("\n")[:-1]
    assert len(out) == len(lines), f"{command}: {len(out)} answers for {len(lines)} cases"
    return out


def line_ends(data):
    crlf = data.count(b"\r\n")
    kinds = [crlf > 0, data.count(b"\n") > crlf, data.count(b"\r") > crlf]
    return sum(kinds)


def conforming(data, d):
    try:
        m.records(data, d, m.FLEXIBLE | m.SKIP_BOM)
        return True
    except m.Failure:
        return False


def rust_differential(driver, inputs, report):
    binary = TESTS / "diff_rust" / "target" / "release" / "diff_rust"
    if not binary.exists():
        raise SystemExit("build it first: cargo build --release --locked (in tests/diff_rust)")
    # The csv crate has no strict mode and always skips blank lines.
    flags = m.LENIENT | m.FLEXIBLE | m.SKIP_BLANK | m.SKIP_BOM
    lines = [m.case("P", data, d, flags) for d, data in inputs]
    ours_all = driver.run(lines)
    name = "rust csv"
    for (d, data), line, got, their in zip(inputs, lines, ours_all, external([str(binary)], lines)):
        report.counts[name] += 1
        kind, ours = outcome(got)
        theirs = outcome(their)[1]
        well = conforming(data, d)
        report.counts[name + (" conforming inputs" if well else " other inputs")] += 1
        if kind == "ok" and ours == theirs:
            report.counts[name + " agree"] += 1
        elif kind == "UnterminatedQuote":
            report.note(name, "open quote at end of input: refused here, accepted by the crate "
                        "(intended)", line)
        else:
            report.fail(name, line, their, got)


def papa_differential(driver, inputs, report):
    folder = TESTS / "diff_papaparse"
    if not (folder / "node_modules").exists() or not shutil.which("node"):
        raise SystemExit("install it first: npm ci (in tests/diff_papaparse)")
    flags = m.LENIENT | m.FLEXIBLE | m.SKIP_BOM
    lines = [m.case("P", data, d, flags) for d, data in inputs]
    ours_all = driver.run(lines)
    name = "papaparse"
    answers = external(["node", str(folder / "run.js")], lines)
    for (d, data), line, got, their in zip(inputs, lines, ours_all, answers):
        report.counts[name] += 1
        kind, ours = outcome(got)
        words = their.split(" ")
        theirs = outcome("OK " + words[1])[1]
        errors = words[2] if len(words) > 2 else ""
        body = data.removeprefix(m.BOM)
        well = conforming(data, d)
        report.counts[name + (" conforming inputs" if well else " other inputs")] += 1
        # PapaParse reports a last empty record after a final line end.
        trimmed = theirs
        if body.endswith((b"\r", b"\n")) and theirs and theirs[-1] == [b""]:
            trimmed = theirs[:-1]
        if kind == "ok" and ours in (theirs, trimmed):
            report.counts[name + " agree"] += 1
            if ours != theirs:
                report.note(name, "final line end gives one more record [''] in PapaParse", line)
        elif kind == "UnterminatedQuote":
            report.note(name, "open quote at end of input: refused here; PapaParse returns rows "
                        "and an error entry" if errors else
                        "open quote at end of input: refused here, silent in PapaParse", line)
        elif line_ends(body) > 1:
            report.note(name, "mixed line ends: PapaParse picks one for the whole file", line)
        elif not well:
            report.note(name, "malformed quoting recovered differently (lenient here keeps the "
                        "rest of the field unquoted; PapaParse looks for a later closing quote)",
                        line)
        else:
            report.fail(name, line, their, got)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cases", type=int, default=20000, help="cases per harness")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--rust", action="store_true")
    parser.add_argument("--papaparse", action="store_true")
    args = parser.parse_args()

    driver = m.Driver()
    report = Report()
    against_model(driver, random.Random(f"model {args.seed}"), args.cases, report)
    serializer(driver, random.Random(f"serialize {args.seed}"), args.cases, report)
    inputs = interop_inputs(random.Random(f"interop {args.seed}"), args.cases)
    python_differential(driver, inputs, report)
    if args.rust:
        rust_differential(driver, inputs, report)
    if args.papaparse:
        papa_differential(driver, inputs, report)

    print(f"seed {args.seed}, cases {args.cases}, python {sys.version.split()[0]}")
    for key in sorted(report.counts):
        print(f"  {key}: {report.counts[key]}")
    print("classes of difference:")
    for (harness, name), (count, example) in sorted(report.classes.items()):
        print(f"  [{harness}] {count}: {name}\n      shortest case: {example}")
    print(f"unexplained: {len(report.failures)}")
    shown = sorted(report.failures, key=lambda f: len(f[1]))
    for harness, line, want, got in shown[:8]:
        print(f"  [{harness}] {line}\n      want {want}\n      got  {got}")
    return 1 if report.failures else 0


if __name__ == "__main__":
    sys.exit(main())
