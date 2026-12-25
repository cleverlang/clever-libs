#!/usr/bin/env python3
"""Python csv side of the benchmark: `bench_python.py MODE REPS INNER FILE`, as
bench/bench/main.clvr. Parsing includes decoding UTF-8, which the csv module needs."""

import csv
import io
import sys
import time

csv.field_size_limit(2**31 - 1)


def rows_of(data):
    text = io.TextIOWrapper(io.BytesIO(data), encoding="utf-8", newline="")
    return list(csv.reader(text, strict=True))


def parse(data):
    try:
        return len(rows_of(data))
    except csv.Error:
        return 0


def serialize(rows):
    out = io.StringIO(newline="")
    csv.writer(out).writerows(rows)
    return len(out.getvalue().encode("utf-8"))


def main():
    mode, path = sys.argv[1], sys.argv[-1]
    with open(path, "rb") as f:
        data = f.read()
    if mode == "check":
        try:
            rows = rows_of(data)
        except csv.Error:
            print("error")
            return
        fields = sum(len(r) for r in rows)
        size = sum(len(f.encode()) for r in rows for f in r)
        print("ok", len(rows), fields, size, serialize(rows))
        return
    reps, inner = int(sys.argv[2]), int(sys.argv[3])
    operation, argument = parse, data
    if mode == "serialize":
        operation, argument = serialize, rows_of(data)
    sink = 0
    for _ in range(reps):
        start = time.perf_counter_ns()
        for _ in range(inner):
            sink += operation(argument)
        print(time.perf_counter_ns() - start)
    print("sink", sink)


if __name__ == "__main__":
    main()
