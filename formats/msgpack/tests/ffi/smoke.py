"""A Python ctypes host of dist/ (MSGPACK_LIB names the library built from dist/clever_msgpack.c)."""
import ctypes as C
import os
import sys

lib = C.CDLL(os.environ["MSGPACK_LIB"])
U64, W = C.c_uint64, C.POINTER(C.c_uint64)


def fn(name, args, res=U64):
    f = getattr(lib, "clever_msgpack_" + name)
    f.argtypes, f.restype = args, res
    return f


put_int = fn("put_int", [C.c_void_p, U64, U64, C.c_int64])
put_ext = fn("put_ext", [C.c_void_p, U64, U64, C.c_int8, C.c_void_p, U64])
get_int = fn("get_int", [C.c_void_p, U64, U64, W, U64])
get_ext = fn("get_ext", [C.c_void_p, U64, U64, W, U64])

buf, out = C.create_string_buffer(32), (U64 * 4)()
n = put_int(buf, 32, 0, -2 ** 63)
m = n + put_ext(buf, 32, n, -1, b"abcd", 4)
ok = (buf.raw[:m] == bytes.fromhex("d38000000000000000d6ff61626364")
      and get_int(buf, m, 0, out, 4) == n and out[0] == 2 ** 63
      and get_ext(buf, m, n, out, 4) == m and out[0] == 2 ** 64 - 1 and out[2] == 4)
print("Python smoke: ok") if ok else sys.exit("Python smoke: wrong result")
