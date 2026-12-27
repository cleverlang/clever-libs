"""Zstandard frames, over the clever-zstd library."""

import ctypes
import ctypes.util
import os
import pathlib
import platform
from typing import Optional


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
    name = "libclever_zstd" + (".dylib" if system == "darwin" else ".so")
    path = os.environ.get("CLEVER_ZSTD_LIB")
    if not path:
        built = f"dist/zstd/lib/{system}-{machine}/{name}"
        for parent in pathlib.Path(__file__).resolve().parents:
            if (parent / built).is_file():
                path = str(parent / built)
                break
    path = path or ctypes.util.find_library("clever_zstd")
    if not path:
        raise ImportError(
            f"{name} not found: run `python3 tools/ffi/ship.py codecs/zstd` or set CLEVER_ZSTD_LIB")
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


_is_error = _fn("zstd_is_error", ctypes.c_bool, _u64)
_error_code = _fn("zstd_error_code", _u64, _u64)
_bound = _fn("zstd_compress_bound", _u64, _u64)
_cctx_size = _fn("zstd_cctx_size", _u64, ctypes.c_int32, _u64)
_compress = _fn("zstd_compress_ws", _u64, _buf, _u64, _in, _u64, ctypes.c_int32, ctypes.c_bool,
                _buf, _u64)
_dctx_size = _fn("zstd_dctx_size", _u64)
_decompress = _fn("zstd_decompress_ws", _u64, _buf, _u64, _in, _u64, _buf, _u64)
_content_size = _fn("zstd_get_frame_content_size", _u64, _in, _u64)

DEFAULT_LEVEL = 3
DEFAULT_MAX_SIZE = 1 << 28  # decompress refuses more than this unless told otherwise
DST_TOO_SMALL = 70
_NAMES = {10: "not a zstd frame", 14: "unsupported frame parameter", 16: "window too large",
          20: "corrupted data", 22: "wrong checksum", 24: "bad literals header",
          30: "corrupted dictionary", 32: "wrong dictionary", 42: "parameter out of bound",
          44: "table log too large", 66: "workspace too small", 70: "output too large",
          72: "truncated or wrong source size"}


class ZstdError(ValueError):
    """`code` is a ZSTD_ErrorCode."""

    def __init__(self, code: int):
        super().__init__(f"zstd: {_NAMES.get(code, 'error')} ({code})")
        self.code = code


def _check(r: int) -> int:
    if _is_error(r):
        raise ZstdError(_error_code(r))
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


def compress(data, level: int = DEFAULT_LEVEL, *, checksum: bool = False) -> bytes:
    """One frame holding `data`, at level 1 to 19."""
    data = _bytes(data)
    if not 0 <= level <= 19:
        raise ValueError("level must be 1 to 19 (0: the default, 3)")
    cap = _check(_bound(len(data)))
    size = _check(_cctx_size(level, len(data)))
    dst, ws = ctypes.create_string_buffer(cap), ctypes.create_string_buffer(size)
    n = _check(_compress(dst, cap, data, len(data), level, checksum, ws, size))
    return ctypes.string_at(dst, n)


def content_size(data) -> Optional[int]:
    """The content size the first frame of `data` declares, or None if it declares none."""
    data = _bytes(data)
    n = _content_size(data, len(data))
    if n == 2**64 - 2:
        raise ZstdError(10)
    return None if n == 2**64 - 1 else n


def decompress(data, max_size: int = DEFAULT_MAX_SIZE) -> bytes:
    """The content of every frame of `data`, at most `max_size` bytes (else ZstdError 70)."""
    data = _bytes(data)
    if max_size < 0:
        raise ValueError("max_size must not be negative")
    declared = _content_size(data, len(data))  # untrusted: a first guess, capped by max_size
    first = declared if declared < 2**64 - 2 else 4 * len(data)
    size = _dctx_size()
    ws = ctypes.create_string_buffer(size)
    return _decode(lambda dst, cap: _decompress(dst, cap, data, len(data), ws, size), first,
                   max_size)


__all__ = ["DEFAULT_LEVEL", "DEFAULT_MAX_SIZE", "ZstdError", "compress", "content_size",
           "decompress"]
