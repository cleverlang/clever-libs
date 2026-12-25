"""The cost of calling through ctypes: ns per call, 7 runs (argument: the shared library)."""
import ctypes as C
import statistics
import sys
import timeit

lib = C.CDLL(sys.argv[1])
U64 = C.c_uint64
put, nxt = lib.clever_msgpack_put_uint, lib.clever_msgpack_next
put.argtypes, put.restype = [C.c_void_p, U64, U64, U64], U64
nxt.argtypes, nxt.restype = [C.c_void_p, U64, U64, C.c_void_p, U64], U64
buf, tok = C.create_string_buffer(16), (U64 * 4)()
n = put(buf, 16, 0, 1 << 40)


def cell(f):
    us = [x / 200000 * 1e9 for x in timeit.repeat(f, number=200000, repeat=7)]
    return f"{statistics.median(us):.0f} ({min(us):.0f}-{max(us):.0f})"


print(f"| Python ctypes | {cell(lambda: put(buf, 16, 0, 1 << 40))} | {cell(lambda: nxt(buf, n, 0, tok, 4))} |")
