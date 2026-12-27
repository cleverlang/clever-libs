"""Python msgpack on the messages of `msgpack-bench --dump DIR`. It builds and serializes Python
objects, which is other work than a caller-buffer codec does: its numbers are not comparable."""
import glob
import statistics
import sys
import timeit

import msgpack

print("| workload | unpack us (range) | pack us (range) |\n|---|---|---|")
for path in sorted(glob.glob(sys.argv[1] + "/*.msgpack")):
    data = open(path, "rb").read()

    def unpack():
        u = msgpack.Unpacker(raw=False, strict_map_key=False, max_buffer_size=1 << 24)
        u.feed(data)
        return list(u)

    objs = unpack()
    cells = []
    for f in (unpack, lambda: [msgpack.packb(o) for o in objs]):
        t = timeit.Timer(f)
        n = t.autorange()[0]
        us = [x / n * 1e6 for x in t.repeat(7, n)]
        cells.append(f"{statistics.median(us):.1f} ({min(us):.1f}-{max(us):.1f})")
    print(f"| {path.rsplit('/', 1)[1][:-8].replace('_', ' ')} | {cells[0]} | {cells[1]} |")
