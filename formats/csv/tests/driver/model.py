"""The behavior table of clever-csv written a second time, in Python, and the case format of
tests/driver. The model follows the documented behavior (README, src/error.clvr), not the code
of src/scan.clvr. Standard library only.

A case is one line of words separated by spaces:

    mode delimiter flags maxFieldBytes maxColumns maxRecords payload

mode P parses, V validates, R reads with a Reader, A does all three and a round trip through
Table.serialize, S serializes. The payload of P, V, R and A is the input in hex; that of S is
the rows, `[x61,x][]` being two records of two fields and of none (`-`: no records).
"""

import os
import signal
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NONE = 2**64 - 1

LENIENT, HEADER, FLEXIBLE, SKIP_BLANK, SKIP_BOM, UTF8 = 1, 2, 4, 8, 16, 32
W_LF, W_QUOTE_ALL, W_REJECT, W_PREFIX = 1, 2, 4, 8
BOM = b"\xef\xbb\xbf"
QUOTE, CR, LF = 34, 13, 10


def case(mode, data, delim=44, flags=SKIP_BOM, max_field=NONE, max_cols=NONE, max_recs=NONE):
    return f"{mode} {delim} {flags} {max_field} {max_cols} {max_recs} {data.hex()}"


def encode_rows(rows):
    if not rows:
        return "-"
    return "".join("[" + ",".join("x" + f.hex() for f in r) + "]" for r in rows)


def write_case(rows, delim=44, flags=0):
    return f"S {delim} {flags} {NONE} {NONE} {NONE} {encode_rows(rows)}"


def decode_table(text):
    """`OK H[x61][x62]` -> (header or None, rows)."""
    assert text.startswith("OK "), text
    body = text[3:]
    header = None
    records = []
    is_header = body.startswith("H")
    for part in body.lstrip("H").split("]")[:-1]:
        part = part[1:]
        records.append([bytes.fromhex(f[1:]) for f in part.split(",")] if part else [])
    if is_header:
        header, records = records[0], records[1:]
    return header, records


class Failure(Exception):
    def __init__(self, kind, offset=0, row=0, column=0):
        super().__init__(kind)
        self.line = f"E {kind} {offset} {row} {column}"


def valid_delimiter(d):
    return d < 128 and d not in (QUOTE, CR, LF)


def _record(data, i, d, lenient, max_field, max_cols, row):
    """The record that starts at i: its fields, their offsets, and where the next starts."""
    n = len(data)
    fields, starts = [], []
    while True:
        col = len(fields)
        out = bytearray()
        starts.append(i)

        def add(byte, at):
            if len(out) >= max_field:
                raise Failure("FieldTooLong", at, row, col)
            out.append(byte)

        unquoted = True
        if i < n and data[i] == QUOTE:
            opened = i
            i += 1
            while True:
                if i >= n:
                    raise Failure("UnterminatedQuote", opened, row, col)
                if data[i] != QUOTE:
                    add(data[i], i)
                    i += 1
                elif i + 1 < n and data[i + 1] == QUOTE:
                    add(QUOTE, i + 1)
                    i += 2
                else:
                    i += 1
                    break
            if i < n and data[i] not in (d, CR, LF):
                if not lenient:
                    raise Failure("InvalidAfterQuote", i, row, col)
                add(data[i], i)
                i += 1
            else:
                unquoted = False
        if unquoted:
            while i < n and data[i] not in (d, CR, LF):
                if data[i] == QUOTE and not lenient:
                    raise Failure("UnexpectedQuote", i, row, col)
                add(data[i], i)
                i += 1
        fields.append(bytes(out))
        if i >= n:
            return fields, starts, n
        if data[i] == d:
            if len(fields) >= max_cols:
                raise Failure("TooManyColumns", i, row, len(fields))
            i += 1
            continue
        step = 2 if data[i] == CR and i + 1 < n and data[i + 1] == LF else 1
        return fields, starts, i + step


def records(data, d, flags, max_field=NONE, max_cols=NONE, max_recs=NONE):
    """All records, the header included. Raises Failure."""
    if not valid_delimiter(d):
        raise Failure("InvalidDelimiter")
    if flags & UTF8:
        try:
            data.decode("utf-8")
        except UnicodeDecodeError as e:
            raise Failure("InvalidUtf8", e.start) from None
    i = 3 if flags & SKIP_BOM and data.startswith(BOM) else 0
    out, width = [], None
    while True:
        if flags & SKIP_BLANK:
            while i < len(data) and data[i] in (CR, LF):
                i += 1
        if i >= len(data):
            return out
        row = len(out)
        if row >= max_recs:
            raise Failure("TooManyRecords", i, row, 0)
        if max_cols == 0:
            raise Failure("TooManyColumns", i, row, 0)
        start = i
        fields, starts, i = _record(data, i, d, flags & LENIENT, max_field, max_cols, row)
        if not flags & FLEXIBLE and width is not None and len(fields) != width:
            raise Failure("InconsistentWidth", start, row, min(len(fields), width))
        if flags & HEADER and row == 0:
            seen = set()
            for k, name in enumerate(fields):
                if name in seen:
                    raise Failure("DuplicateHeader", starts[k], 0, k)
                seen.add(name)
        width = width if width is not None else len(fields)
        out.append(fields)


def show_table(recs, has_header):
    text = "".join("[" + ",".join("x" + f.hex() for f in r) + "]" for r in recs)
    return "OK " + ("H" if has_header and recs else "") + text


def parse_line(line):
    """What the driver must print for a P, V or R case."""
    mode, d, flags, mf, mc, mr, payload = line.split(" ")
    d, flags = int(d), int(flags)
    try:
        recs = records(bytes.fromhex(payload), d, flags, int(mf), int(mc), int(mr))
    except Failure as e:
        return e.line
    if mode == "V":
        return f"OK {len(recs)}"
    return show_table(recs, flags & HEADER)


def _formula(f):
    return bool(f) and f[0] in b"=+-@\t\r"


def field_bytes(f, only, d, flags):
    prefix = bool(flags & W_PREFIX) and not flags & W_REJECT and _formula(f)
    quoted = (
        bool(flags & W_QUOTE_ALL)
        or (only and not f)
        or f.startswith(BOM)
        or (d == ord("'") and prefix)
        or any(c in (d, QUOTE, CR, LF) for c in f)
    )
    body = (b"'" if prefix else b"") + f
    return b'"' + body.replace(b'"', b'""') + b'"' if quoted else body


def serialize(rows, d, flags):
    """The bytes `serializeWith` must produce. Raises Failure."""
    if not valid_delimiter(d):
        raise Failure("InvalidDelimiter")
    end = b"\n" if flags & W_LF else b"\r\n"
    out = bytearray()
    for r, row in enumerate(rows):
        if not row:
            raise Failure("EmptyRecord", 0, r, 0)
        if len(row) != len(rows[0]):
            raise Failure("InconsistentWidth", 0, r, min(len(row), len(rows[0])))
        for col, f in enumerate(row):
            if flags & W_REJECT and _formula(f):
                raise Failure("FormulaRejected", 0, r, col)
        out += bytes([d]).join(field_bytes(f, len(row) == 1, d, flags) for f in row) + end
    return bytes(out)


def serialize_line(rows, d, flags):
    try:
        return "OK x" + serialize(rows, d, flags).hex()
    except Failure as e:
        return e.line


class Driver:
    """tests/driver built and run. `run` gives one output line per case."""

    def __init__(self, asan=False):
        here = Path(__file__).resolve().parent
        out = "build-asan" if asan else "build"
        env = dict(os.environ)
        env["PATH"] = f"{Path.home()}/.clever/bin:{Path.home()}/.elan/bin:" + env["PATH"]
        cmd = ["clever", "build", "--no-lock", "--asan" if asan else "--release", "-o", out]
        built = subprocess.run(cmd, cwd=here, env=env, capture_output=True, text=True)
        if built.returncode != 0:
            raise SystemExit(f"driver build failed:\n{built.stdout}{built.stderr}")
        self.binary = str(here / out / "driver")

    def attempt(self, lines, timeout):
        """(output lines, None) or (None, why the process failed)."""
        data = "".join(line + "\n" for line in lines).encode()
        try:
            p = subprocess.run([self.binary], input=data, capture_output=True, timeout=timeout)
        except subprocess.TimeoutExpired:
            return None, f"hang: no answer in {timeout} s"
        err = p.stderr.decode(errors="replace")[-2000:]
        if p.returncode < 0:
            return None, f"signal {signal.Signals(-p.returncode).name}: {err}"
        if p.returncode != 0:
            return None, f"exit {p.returncode}: {err}"
        if err:
            return None, f"wrote to standard error: {err}"
        out = p.stdout.decode().split("\n")[:-1]
        if len(out) != len(lines):
            return None, f"{len(out)} answers for {len(lines)} cases"
        return out, None

    def run(self, lines, batch=2000, timeout=60):
        out = []
        for i in range(0, len(lines), batch):
            got, why = self.attempt(lines[i : i + batch], timeout)
            if got is None:
                line, why = self.culprit(lines[i : i + batch], timeout, why)
                raise SystemExit(f"driver failed on case `{line}`: {why}")
            out += got
        return out

    def culprit(self, lines, timeout, why):
        """The single case that makes a failing batch fail."""
        while len(lines) > 1:
            half = lines[: len(lines) // 2]
            got, w = self.attempt(half, timeout)
            if got is None:
                lines, why = half, w
            else:
                lines = lines[len(half) :]
        _, w = self.attempt(lines, timeout)
        return lines[0], w or why
