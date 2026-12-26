"""UTF-8 validation and counting, over the clever-utf8 library."""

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
    name = "libclever_utf8" + (".dylib" if system == "darwin" else ".so")
    path = os.environ.get("CLEVER_UTF8_LIB")
    if not path:
        built = f"dist/utf8/lib/{system}-{machine}/{name}"
        for parent in pathlib.Path(__file__).resolve().parents:
            if (parent / built).is_file():
                path = str(parent / built)
                break
    path = path or ctypes.util.find_library("clever_utf8")
    if not path:
        raise ImportError(
            f"{name} not found: run `python3 tools/ffi/ship.py formats/utf8` or set CLEVER_UTF8_LIB")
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


_validate = _fn("utf8_validate", _u64, _in, _u64)
_is_error = _fn("utf8_is_error", ctypes.c_bool, _u64)
_error_code = _fn("utf8_error_code", _u64, _u64)
_error_pos = _fn("utf8_error_pos", _u64, _u64)
_utf16_len = _fn("utf16_len_from_utf8", _u64, _in, _u64)
_to_utf32 = _fn("utf8_to_utf32", _u64, _buf, _u64, _in, _u64)

_NAMES = {1: "header bits", 2: "too short", 3: "too long", 4: "overlong", 5: "too large",
          6: "surrogate"}


class Utf8Error(ValueError):
    """The input is not UTF-8: `code` says why, `position` is the byte offset."""

    def __init__(self, code: int, position: int):
        super().__init__(f"invalid UTF-8 at byte {position}: {_NAMES.get(code, code)}")
        self.code, self.position = code, position


def _check(r: int) -> int:
    if _is_error(r):
        raise Utf8Error(_error_code(r), _error_pos(r))
    return r


def is_valid(data) -> bool:
    """Is `data` (bytes-like) UTF-8?"""
    data = _bytes(data)
    return not _is_error(_validate(data, len(data)))


def validate(data) -> None:
    """Raises Utf8Error at the first error of `data`."""
    data = _bytes(data)
    _check(_validate(data, len(data)))


def count(data) -> int:
    """The number of code points of `data`. Raises Utf8Error if it is not UTF-8.

    Uses four scratch bytes per input byte."""
    data = _bytes(data)
    scratch = (ctypes.c_uint32 * len(data))()
    return _check(_to_utf32(scratch, len(data), data, len(data)))


def utf16_len(data) -> int:
    """The number of UTF-16 code units of `data`. Raises Utf8Error if it is not UTF-8."""
    data = _bytes(data)
    _check(_validate(data, len(data)))
    return _utf16_len(data, len(data))


__all__ = ["Utf8Error", "count", "is_valid", "utf16_len", "validate"]
