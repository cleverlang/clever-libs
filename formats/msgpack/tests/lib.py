"""The C ABI through ctypes: builds out/libmsgpack from the sources' C and binds every export."""
import contextlib
import ctypes as C
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PATH = os.environ.get("MSGPACK_LIB") or os.path.join(ROOT, "out", "libmsgpack.dylib" if sys.platform == "darwin" else "libmsgpack.so")

U64, U32, I64, I8, U8, B = C.c_uint64, C.c_uint32, C.c_int64, C.c_int8, C.c_uint8, C.c_bool
P, W = C.c_void_p, C.POINTER(C.c_uint64)
BUF, WORDS, IN = (P, U64), (W, U64), (P, U64)
SIGNATURES = {
    "is_error": ([U64], B), "error_code": ([U64], U64), "error_pos": ([U64], U64),
    "put_nil": ([*BUF, U64], U64), "put_bool": ([*BUF, U64, U8], U64), "put_uint": ([*BUF, U64, U64], U64),
    "put_int": ([*BUF, U64, I64], U64), "put_f32": ([*BUF, U64, U32], U64), "put_f64": ([*BUF, U64, U64], U64),
    "put_str": ([*BUF, U64, *IN], U64), "put_bin": ([*BUF, U64, *IN], U64), "put_str_header": ([*BUF, U64, U64], U64),
    "put_bin_header": ([*BUF, U64, U64], U64), "put_array": ([*BUF, U64, U64], U64), "put_map": ([*BUF, U64, U64], U64),
    "put_ext": ([*BUF, U64, I8, *IN], U64), "put_timestamp": ([*BUF, U64, I64, U32], U64),
    "size_nil": ([], U64), "size_bool": ([], U64), "size_uint": ([U64], U64), "size_int": ([I64], U64),
    "size_f32": ([], U64), "size_f64": ([], U64), "size_str": ([U64], U64), "size_bin": ([U64], U64),
    "size_str_header": ([U64], U64), "size_bin_header": ([U64], U64), "size_array": ([U64], U64),
    "size_map": ([U64], U64), "size_ext": ([U64], U64), "size_timestamp": ([I64, U32], U64),
    "next": ([*IN, U64, *WORDS], U64), "get_nil": ([*IN, U64], U64), "get_bool": ([*IN, U64, *WORDS], U64),
    "get_uint": ([*IN, U64, *WORDS], U64), "get_int": ([*IN, U64, *WORDS], U64), "get_f32": ([*IN, U64, *WORDS], U64),
    "get_f64": ([*IN, U64, *WORDS], U64), "get_str": ([*IN, U64, *WORDS], U64), "get_bin": ([*IN, U64, *WORDS], U64),
    "get_array": ([*IN, U64, *WORDS], U64), "get_map": ([*IN, U64, *WORDS], U64), "get_ext": ([*IN, U64, *WORDS], U64),
    "get_timestamp": ([*IN, U64, *WORDS], U64), "skip": ([*IN, U64, U64], U64), "validate": ([*IN, U64, U64, U64, U64], U64),
}


def build():
    os.makedirs(os.path.join(ROOT, "out"), exist_ok=True)
    c = os.path.join(ROOT, "out", "msgpack.c")
    subprocess.run(["clever", "c", "src/api.clvr", "--require-noabort", "-o", c], cwd=ROOT, check=True,
                   env=dict(os.environ, CLEVER_TV="strict"), stdout=subprocess.DEVNULL)
    subprocess.run(["clang", "-std=c11", "-O2", "-shared", "-fPIC", c, "-o", PATH], check=True)


def load():
    src = os.path.join(ROOT, "src")
    newest = max(os.path.getmtime(os.path.join(src, f)) for f in os.listdir(src))
    if "MSGPACK_LIB" not in os.environ and (not os.path.exists(PATH) or os.path.getmtime(PATH) < newest):
        build()
    lib = C.CDLL(PATH)
    ns = type("Lib", (), {})()
    for name, (args, res) in SIGNATURES.items():
        f = getattr(lib, "clever_msgpack_" + name)
        f.argtypes, f.restype = args, res
        setattr(ns, name, f)
    return ns


L = load()


def raw(data):
    """A buffer of exactly len(data) bytes."""
    return (C.c_uint8 * len(data)).from_buffer_copy(bytes(data))


LIBC = C.CDLL(None)
LIBC.malloc.argtypes, LIBC.malloc.restype = [C.c_size_t], C.c_void_p
LIBC.free.argtypes = [C.c_void_p]


@contextlib.contextmanager
def heap(data):
    """A malloc block of exactly len(data) bytes, freed afterwards."""
    p = LIBC.malloc(len(data))
    try:
        C.memmove(p, data, len(data))
        yield p
    finally:
        LIBC.free(p)


def words(n=4, fill=0):
    return (C.c_uint64 * n)(*[fill] * n)


def put(name, *args, size=1 << 17, off=0, fill=0xAA):
    """Calls put_<name> at `off` of a filled buffer: (result, the whole buffer)."""
    out = (C.c_uint8 * size)()
    C.memset(out, fill, size)
    conv = []
    for a in args:
        if isinstance(a, (bytes, bytearray)):
            conv += [raw(a), len(a)]
        else:
            conv.append(a)
    r = getattr(L, "put_" + name)(out, size, off, *conv)
    return r, bytes(out)


def encode(name, *args, off=3):
    """The bytes put_<name> writes, after checking that nothing else changed."""
    pay = sum(len(a) for a in args if isinstance(a, (bytes, bytearray)))
    size = off + pay + 32
    r, buf = put(name, *args, size=size, off=off)
    assert r < 1 << 63, (name, hex(r))
    assert buf[:off] == b"\xaa" * off and buf[off + r:] == b"\xaa" * (size - off - r), (name, "wrote outside")
    return buf[off:off + r]
