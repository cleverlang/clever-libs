"""JSON validation, parsing, minification and queries, over the clever-json library."""

import ctypes
import ctypes.util
import os
import pathlib
import platform
import struct
from typing import Any, Iterator, Optional, Tuple, Union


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
    name = "libclever_json" + (".dylib" if system == "darwin" else ".so")
    path = os.environ.get("CLEVER_JSON_LIB")
    if not path:
        built = f"dist/json/lib/{system}-{machine}/{name}"
        for parent in pathlib.Path(__file__).resolve().parents:
            if (parent / built).is_file():
                path = str(parent / built)
                break
    path = path or ctypes.util.find_library("clever_json")
    if not path:
        raise ImportError(
            f"{name} not found: run `python3 tools/ffi/ship.py formats/json` or set CLEVER_JSON_LIB")
    return ctypes.CDLL(path)


_u64, _in, _buf = ctypes.c_uint64, ctypes.c_char_p, ctypes.c_void_p
_lib = _load()


def _fn(name, result, *args):
    f = _lib[f"clever_{name}"]  # a fresh object: _ffi's own signatures stay as they are
    f.restype, f.argtypes = result, args
    return f


def _bytes(data) -> bytes:
    if isinstance(data, str):
        return data.encode("utf-8")
    return data if type(data) is bytes else bytes(memoryview(data))


_validate = _fn("json_validate", _u64, _in, _u64, _buf, _u64, _buf, _u64)
_minify = _fn("json_minify", _u64, _in, _u64, _buf, _u64)
_parse = _fn("json_parse", _u64, _in, _u64, _u64, _buf, _u64, _buf, _u64, _buf, _u64, _buf, _u64)
_write = _fn("json_write", _u64, _buf, _u64, _u64, _buf, _u64, _buf, _u64, _buf, _u64)
_find = _fn("json_find", _u64, _buf, _u64, _u64, _buf, _u64, _u64, _in, _u64)
_index = _fn("json_index", _u64, _buf, _u64, _u64, _u64, _u64)
_pointer = _fn("json_pointer", _u64, _buf, _u64, _u64, _buf, _u64, _in, _u64, _buf, _u64)
_is_error = _fn("json_is_error", ctypes.c_bool, _u64)
_error_code = _fn("json_error_code", _u64, _u64)
_idx_size = _fn("json_idx_size", _u64, _u64)
_tape_size = _fn("json_tape_size", _u64, _u64)
_strs_size = _fn("json_strs_size", _u64, _u64)
_minify_size = _fn("json_minify_size", _u64, _u64)
_write_size = _fn("json_write_size", _u64, _u64)
_stack_size = _fn("json_stack_size", _u64)()
_padding = _fn("json_padding", _u64)()
_max_len = _fn("json_max_len", _u64)()

_TOO_LARGE, _NOT_FOUND = 2, 15
_NAMES = {1: "buffer too small", 2: "input too large", 3: "not UTF-8",
          4: "control character in a string", 5: "bad escape", 6: "lone surrogate",
          7: "unclosed string", 8: "syntax error", 9: "malformed number",
          10: "number out of range", 11: "malformed literal", 12: "nested too deeply",
          13: "malformed JSON Pointer", 14: "corrupted tape", 15: "not found"}


class JsonError(ValueError):
    """`code` is one of the codes of the clever-json README."""

    def __init__(self, code: int):
        super().__init__(f"json: {_NAMES.get(code, 'error')} ({code})")
        self.code = code


def _check(r: int) -> int:
    if _is_error(r):
        raise JsonError(_error_code(r))
    return r


def _input(data) -> bytes:
    data = _bytes(data)
    if len(data) > _max_len:
        raise JsonError(_TOO_LARGE)
    return data


def _validity(data) -> int:
    data = _input(data)
    n = _idx_size(len(data))
    idx, stack = (ctypes.c_uint32 * n)(), (_u64 * _stack_size)()
    return _validate(data, len(data), idx, n, stack, _stack_size)


def is_valid(data) -> bool:
    """Is `data` (str or bytes-like) one RFC 8259 JSON text?"""
    try:
        return _validity(data) == 0
    except (JsonError, UnicodeEncodeError):  # too large; a str with a lone surrogate
        return False


def validate(data) -> None:
    """Raises JsonError unless `data` is one JSON text."""
    code = _validity(data)
    if code:
        raise JsonError(code)


def minify(data) -> bytes:
    """`data` without the whitespace outside strings. Like simdjson's minify it does not
    validate: call validate() first for untrusted text."""
    data = _input(data)
    n = _minify_size(len(data))
    out = ctypes.create_string_buffer(max(n, 1))
    return ctypes.string_at(out, _check(_minify(data, len(data), out, n)))


class Document:
    """A parsed JSON text. `root` is its value."""

    def __init__(self, data):
        data = _input(data)
        n = len(data)
        ni, nt, ns = _idx_size(n), _tape_size(n), _strs_size(n)
        idx, stack = (ctypes.c_uint32 * ni)(), (_u64 * _stack_size)()
        tape, strs = (_u64 * nt)(), ctypes.create_string_buffer(max(ns, 1))
        self._words = _check(_parse(data + bytes(_padding), n + _padding, n, idx, ni, tape, nt,
                                    strs, ns, stack, _stack_size))
        self._tape, self._strs, self._ns, self._n = tape, strs, ns, n
        self._text = memoryview(strs)

    @property
    def root(self) -> "Value":
        return Value(self, 1)

    def pointer(self, pointer: str) -> "Value":
        """The value a JSON Pointer (RFC 6901) names. Raises KeyError if there is none."""
        p = pointer.encode("utf-8")
        scratch = ctypes.create_string_buffer(max(len(p), 1))
        return self._at(_pointer(self._tape, len(self._tape), self._words, self._strs, self._ns,
                                 p, len(p), scratch, len(p)), pointer, KeyError)

    def to_json(self) -> bytes:
        """The document as minified JSON."""
        n = _write_size(self._n)
        out, stack = ctypes.create_string_buffer(max(n, 1)), (_u64 * _stack_size)()
        return ctypes.string_at(out, _check(_write(
            self._tape, len(self._tape), self._words, self._strs, self._ns, out, n, stack,
            _stack_size)))

    def _at(self, r: int, what, missing) -> "Value":
        if _is_error(r) and _error_code(r) == _NOT_FOUND:
            raise missing(what)
        return Value(self, _check(r))

    def _str(self, at: int) -> str:
        i = self._tape[at] & _PAYLOAD
        n = int.from_bytes(self._text[i:i + 4], "little")
        return str(self._text[i + 4:i + 4 + n], "utf-8")

    def _next(self, at: int) -> int:
        word = self._tape[at]
        kind = word >> 56
        if kind in _OPEN:
            return word & 0xFFFFFFFF
        return at + 2 if kind in _WIDE else at + 1


_PAYLOAD = (1 << 56) - 1
_OPEN, _WIDE = frozenset(b"{["), frozenset(b"lud")
_KINDS = {ord(c): k for c, k in {"{": "object", "[": "array", '"': "string", "l": "number",
                                 "u": "number", "d": "number", "t": "boolean", "f": "boolean",
                                 "n": "null"}.items()}


class Value:
    """One value of a Document: index it with a key or an integer, iterate over it, or turn
    it into Python objects with to_python()."""

    __slots__ = ("_doc", "_i")

    def __init__(self, doc: Document, i: int):
        self._doc, self._i = doc, i

    @property
    def kind(self) -> str:
        """"object", "array", "string", "number", "boolean" or "null"."""
        return _KINDS[self._doc._tape[self._i] >> 56]

    def _want(self, kind: str) -> None:
        if self.kind != kind:
            raise TypeError(f"JSON {self.kind} is not an {kind}")

    def __getitem__(self, key: Union[str, int]) -> "Value":
        """A member by name (the first, if the key repeats) or an element by index."""
        d = self._doc
        if isinstance(key, str):
            self._want("object")
            k = key.encode("utf-8")
            return d._at(_find(d._tape, len(d._tape), d._words, d._strs, d._ns, self._i, k,
                               len(k)), key, KeyError)
        self._want("array")
        i = key + len(self) if key < 0 else key
        if not 0 <= i < 2**64:
            raise IndexError(key)
        return d._at(_index(d._tape, len(d._tape), d._words, self._i, i), key, IndexError)

    def get(self, key: str) -> Optional["Value"]:
        """The member `key`, or None."""
        try:
            return self[key]
        except KeyError:
            return None

    def __contains__(self, key: str) -> bool:
        return self.get(key) is not None

    def __len__(self) -> int:
        if self.kind not in ("object", "array"):
            raise TypeError(f"JSON {self.kind} has no length")
        n = self._doc._tape[self._i] >> 32 & 0xFFFFFF
        if n < 0xFFFFFF:  # the tape's count saturates there
            return n
        return sum(1 for _ in (self.items() if self.kind == "object" else self))

    def __bool__(self) -> bool:
        return True

    def __iter__(self) -> Iterator["Value"]:
        """The elements of an array."""
        self._want("array")
        d, i = self._doc, self._i + 1
        end = d._next(self._i) - 1
        while i < end:
            yield Value(d, i)
            i = d._next(i)

    def items(self) -> Iterator[Tuple[str, "Value"]]:
        """The members of an object, in order, repeated keys included."""
        self._want("object")
        d, i = self._doc, self._i + 1
        end = d._next(self._i) - 1
        while i < end:
            yield d._str(i), Value(d, i + 1)
            i = d._next(i + 1)

    def to_python(self) -> Any:
        """dict, list, str, int, float, bool or None, as json.loads gives them (of a repeated
        key the last value wins; an integer beyond 64 bits is a float)."""
        d, tape = self._doc, self._doc._tape
        i, end = self._i, d._next(self._i)
        stack, out, key = [], [], None  # out: the open container
        while i < end:
            word = tape[i]
            kind = chr(word >> 56)
            if kind in "}]":
                value, (out, key) = out, stack.pop()
                i += 1
            elif type(out) is dict and key is None:
                key = d._str(i)
                i += 1
                continue
            elif kind in "{[":
                stack.append((out, key))
                out, key = ({} if kind == "{" else []), None
                i += 1
                continue
            else:
                if kind == '"':
                    value = d._str(i)
                elif kind in "lud":
                    value = struct.unpack("<" + {"l": "q", "u": "Q", "d": "d"}[kind],
                                          tape[i + 1].to_bytes(8, "little"))[0]
                else:
                    value = {"t": True, "f": False, "n": None}[kind]
                i += 2 if kind in "lud" else 1
            if type(out) is dict:
                out[key], key = value, None
            else:
                out.append(value)
        return out[0]

    def __repr__(self) -> str:
        return f"<clever_json.Value {self.kind}>"


def parse(data) -> Document:
    """Parses one JSON text (str or bytes-like). Raises JsonError."""
    return Document(data)


def loads(data) -> Any:
    """`data` as Python objects: parse(data).root.to_python()."""
    return Document(data).root.to_python()


__all__ = ["Document", "JsonError", "Value", "is_valid", "loads", "minify", "parse", "validate"]
