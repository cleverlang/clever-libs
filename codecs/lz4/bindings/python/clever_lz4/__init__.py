"""LZ4 blocks and frames, over the clever-lz4 library."""

import ctypes
import ctypes.util
import os
import pathlib
import platform


def _load() -> ctypes.CDLL:
    """The packaged library, or in a checkout the one tools/ffi/ship.py built."""
    try:
        from ._ffi import lib
        return lib
    except ModuleNotFoundError as e:
        if e.name != f"{__name__}._ffi":
            raise
    system = platform.system().lower()
    machine = platform.machine().lower()
    machine = {"aarch64": "arm64", "amd64": "x86_64"}.get(machine, machine)
    name = "libclever_lz4" + (".dylib" if system == "darwin" else ".so")
    path = os.environ.get("CLEVER_LZ4_LIB")
    if not path:
        built = f"dist/lz4/lib/{system}-{machine}/{name}"
        for parent in pathlib.Path(__file__).resolve().parents:
            if (parent / built).is_file():
                path = str(parent / built)
                break
    path = path or ctypes.util.find_library("clever_lz4")
    if not path:
        raise ImportError(
            f"{name} not found: run `python3 tools/ffi/ship.py codecs/lz4` or set CLEVER_LZ4_LIB")
    return ctypes.CDLL(path)


_u64, _in, _buf = ctypes.c_uint64, ctypes.c_char_p, ctypes.c_void_p
_lib = _load()


def _fn(name, result, *args):
    f = _lib[f"clever_{name}"]  # a fresh object: _ffi's own signatures stay as they are
    f.restype, f.argtypes = result, args
    return f


def _bytes(data) -> bytes:
    if isinstance(data, str):
        raise TypeError("expected a bytes-like object, not str")
    return data if type(data) is bytes else bytes(memoryview(data))


_i32 = ctypes.c_int32
_is_error = _fn("lz4_is_error", ctypes.c_bool, _u64)
_error_code = _fn("lz4_error_code", _u64, _u64)
_bound = _fn("lz4_compress_bound", _u64, _u64)
_fast_size = _fn("lz4_ws_size_fast", _u64)
_fast = _fn("lz4_compress_fast_ws", _u64, _in, _u64, _buf, _u64, _u64, _buf, _u64)
_hc_size = _fn("lz4_ws_size_hc", _u64)
_hc = _fn("lz4_compress_hc_ws", _u64, _in, _u64, _buf, _u64, _i32, _buf, _u64)
_decompress_block = _fn("lz4_decompress_safe", _u64, _in, _u64, _buf, _u64)
_frame_bound = _fn("lz4f_compress_bound", _u64, _u64, _u64, _u64)
_frame_size = _fn("lz4f_ws_size", _u64, _i32)
_frame = _fn("lz4f_compress_ws", _u64, _buf, _u64, _in, _u64, _i32, _u64, _u64, _buf, _u64)
_decompress_frame = _fn("lz4f_decompress", _u64, _buf, _u64, _in, _u64)
_content_size = _fn("lz4f_content_size", _u64, _in, _u64)

DEFAULT_MAX_SIZE = 1 << 28  # decompress refuses more than this unless told otherwise
DST_TOO_SMALL = 11
_NAMES = {2: "bad block size", 3: "bad block mode", 4: "bad parameter", 5: "bad level",
          6: "wrong header version", 7: "wrong block checksum", 8: "reserved flag set",
          10: "input too large", 11: "output too large", 12: "incomplete frame header",
          13: "not an LZ4 frame", 14: "wrong frame size", 16: "decompression failed",
          17: "wrong header checksum", 18: "wrong content checksum"}


class Lz4Error(ValueError):
    """`code` is an LZ4F_errorCodes value."""

    def __init__(self, code: int):
        super().__init__(f"lz4: {_NAMES.get(code, 'error')} ({code})")
        self.code = code


def _check(r: int) -> int:
    if _is_error(r):
        raise Lz4Error(_error_code(r))
    return r


def _decode(call, first: int, max_size: int) -> bytes:
    """call(dst, len) into a buffer that grows up to max_size."""
    cap = min(first, max_size)
    while True:
        dst = ctypes.create_string_buffer(max(cap, 1))
        r = call(dst, cap)
        if not _is_error(r):
            return ctypes.string_at(dst, r)
        if _error_code(r) != DST_TOO_SMALL or cap >= max_size:
            return _check(r)
        cap = min(max(4 * cap, 1 << 16), max_size)


def compress_block(data, level: int = 0) -> bytes:
    """One raw LZ4 block. Levels 3 to 12 use LZ4-HC; below, the fast compressor
    (level -k: acceleration k + 1). The block does not record its size."""
    data = _bytes(data)
    cap = _bound(len(data))
    if cap == 0:
        raise Lz4Error(10)
    dst = ctypes.create_string_buffer(cap)
    if level >= 3:
        size = _hc_size()
        ws = ctypes.create_string_buffer(size)
        r = _hc(data, len(data), dst, cap, min(level, 12), ws, size)
    else:
        size = _fast_size()
        ws = ctypes.create_string_buffer(size)
        r = _fast(data, len(data), dst, cap, 1 + max(0, -level), ws, size)
    return ctypes.string_at(dst, _check(r))


def decompress_block(data, max_size: int) -> bytes:
    """The content of one raw block, which must fit in `max_size` bytes."""
    data = _bytes(data)
    if max_size < 0:
        raise ValueError("max_size must not be negative")
    dst = ctypes.create_string_buffer(max(max_size, 1))
    return ctypes.string_at(dst, _check(_decompress_block(data, len(data), dst, max_size)))


def compress(data, level: int = 0, *, block_size_id: int = 0, independent_blocks: bool = False,
             block_checksum: bool = False, checksum: bool = False,
             store_size: bool = True) -> bytes:
    """One LZ4 frame, byte for byte LZ4F_compressFrame's. `block_size_id` is 4 (64 KiB) to
    7 (4 MiB); `store_size` records the content size in the header."""
    data = _bytes(data)
    if block_size_id not in (0, 4, 5, 6, 7):
        raise ValueError("block_size_id must be 4 to 7 (0: the default, 4)")
    level = max(-(2**31), min(level, 12))
    opts = independent_blocks | block_checksum << 1 | checksum << 2 | store_size << 3
    cap = _check(_frame_bound(len(data), block_size_id, opts))
    size = _check(_frame_size(level))
    dst, ws = ctypes.create_string_buffer(cap), ctypes.create_string_buffer(size)
    n = _check(_frame(dst, cap, data, len(data), level, block_size_id, opts, ws, size))
    return ctypes.string_at(dst, n)


def decompress(data, max_size: int = DEFAULT_MAX_SIZE) -> bytes:
    """The content of every frame of `data`, at most `max_size` bytes (else Lz4Error 11)."""
    data = _bytes(data)
    if max_size < 0:
        raise ValueError("max_size must not be negative")
    declared = _content_size(data, len(data))  # untrusted: a first guess, capped by max_size
    first = declared if declared and not _is_error(declared) else 4 * len(data)
    return _decode(lambda dst, cap: _decompress_frame(dst, cap, data, len(data)), first, max_size)


__all__ = ["DEFAULT_MAX_SIZE", "Lz4Error", "compress", "compress_block", "decompress",
           "decompress_block"]
