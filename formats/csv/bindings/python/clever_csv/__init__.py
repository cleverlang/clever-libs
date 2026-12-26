"""CSV (RFC 4180) by the CleverLang engine, over the C ABI of libclever_csv.

    >>> import clever_csv
    >>> t = clever_csv.parse(b'id,note\\n1,"a, ""b"" c"\\n')
    >>> t.records, t.width, t.get(1, 1)
    (2, 2, b'a, "b" c')

The library is $CLEVER_CSV_LIB, else the one in the wheel, else what tools/dist.sh made.
"""
from __future__ import annotations

import ctypes
import os
import pathlib
import platform
from ctypes import POINTER, c_bool, c_char_p, c_uint8, c_uint32, c_uint64
from typing import Iterator, List, Union

__all__ = [
    "CsvError", "Table", "parse", "unescape", "validate", "write_field",
    "LENIENT", "FLEXIBLE", "SKIP_BLANK", "SKIP_BOM", "UTF8",
    "QUOTE_ALL", "FORMULA_REJECT", "FORMULA_PREFIX",
]

Data = Union[bytes, bytearray, memoryview]

# reading, to be added up
LENIENT = 1  # quotes inside unquoted fields, bytes after a closing quote
FLEXIBLE = 2  # records of different widths
SKIP_BLANK = 4  # blank lines are no records
SKIP_BOM = 8
UTF8 = 16  # the input must be UTF-8
# writing, to be added up
QUOTE_ALL = 2
FORMULA_REJECT = 4  # a field that a spreadsheet would run is an error
FORMULA_PREFIX = 8  # .. gets a ' before it

_ERRORS = (
    "ok", "room", "argument", "unterminated quote", "unexpected quote",
    "invalid byte after a quote", "inconsistent width", "invalid UTF-8", "field too long",
    "too many columns", "too many records", "input too large",
)
_ROOM, _ARGUMENT = 1, 2
_OFFSET = 0x7FFF_FFFF
_NO_ROOM, _FORMULA = 2**64 - 1, 2**64 - 2


def _load() -> ctypes.CDLL:
    path = os.environ.get("CLEVER_CSV_LIB")
    if path:
        return ctypes.CDLL(path)
    system, machine = platform.system().lower(), platform.machine().lower()
    arch = {"aarch64": "arm64", "amd64": "x86_64"}.get(machine, machine)
    name = "libclever_csv." + ("dylib" if system == "darwin" else "so")
    here = pathlib.Path(__file__).resolve().parent
    places = [here / "lib" / f"{system}-{arch}" / name]
    if len(here.parents) > 2:
        places.append(here.parents[2] / "out" / "dist" / name)
    for place in places:
        if place.is_file():
            return ctypes.CDLL(str(place))
    raise OSError(f"no {name} for {system}-{arch}; looked at {', '.join(map(str, places))}")


_lib = _load()
_u8s, _u32s, _u64s = POINTER(c_uint8), POINTER(c_uint32), POINTER(c_uint64)


def _declare(name: str, answer: type, *arguments: type):  # type: ignore[no-untyped-def]
    f = getattr(_lib, name)
    f.restype, f.argtypes = answer, list(arguments)
    return f


_validate = _declare("clever_csv_validate", c_uint32, c_char_p, c_uint64, c_uint8, c_uint32,
                     _u64s, c_uint64, _u64s, c_uint64)
_index_size = _declare("clever_csv_index_size", c_uint64, c_uint64)
_index = _declare("clever_csv_index", c_uint32, c_char_p, c_uint64, c_uint8, c_uint32,
                  _u64s, c_uint64, _u32s, c_uint64, _u32s, c_uint64, _u64s, c_uint64)
_field = _declare("clever_csv_field", c_bool, c_char_p, c_uint64, _u32s, c_uint64, c_uint64,
                  c_uint32, c_uint64, c_uint64, _u64s, c_uint64)
_unescape = _declare("clever_csv_unescape_field", c_uint64, c_char_p, c_uint64, _u8s, c_uint64)
_field_size = _declare("clever_csv_field_size", c_uint64, c_char_p, c_uint64, c_bool, c_uint8,
                       c_uint32)
_write_field = _declare("clever_csv_write_field", c_uint64, c_char_p, c_uint64, c_bool, c_uint8,
                        c_uint32, _u8s, c_uint64, c_uint64)


class CsvError(ValueError):
    """What is wrong, and where: byte ``offset``, ``row`` and ``column``, counted from 0."""

    def __init__(self, kind: str, code: int = 0, offset: int = 0, row: int = 0,
                 column: int = 0) -> None:
        where = f" at byte {offset} (record {row}, field {column})" if code > _ARGUMENT else ""
        super().__init__(kind + where)
        self.kind, self.code = kind, code
        self.offset, self.row, self.column = offset, row, column


def _failed(code: int, info: "ctypes.Array[c_uint64]") -> CsvError:
    kind = _ERRORS[code] if code < len(_ERRORS) else f"error {code}"
    return CsvError(kind, code, info[4], info[5], info[6])


def _delimiter(delimiter: bytes) -> int:
    if len(delimiter) != 1 or delimiter[0] > 127 or delimiter in (b'"', b"\r", b"\n"):
        raise CsvError(f"{delimiter!r} cannot be a delimiter", _ARGUMENT)
    return delimiter[0]


def _bytes(data: Data) -> bytes:
    if not isinstance(data, (bytes, bytearray, memoryview)):
        raise TypeError(f"expected bytes, not {type(data).__name__}")
    return bytes(data)  # no copy of what is bytes already


def _count(data: bytes, delim: int, flags: int) -> "ctypes.Array[c_uint64]":
    info = (c_uint64 * 8)()
    code = _validate(data, len(data), delim, flags, None, 0, info, 8)
    if code:
        raise _failed(code, info)
    return info


def validate(data: Data, delimiter: bytes = b",", flags: int = SKIP_BOM) -> None:
    """Raises a :class:`CsvError` if ``parse`` would; faster, and without a table."""
    _count(_bytes(data), _delimiter(delimiter), flags)


class Table:
    """The input and four bytes a field; :func:`parse` makes it. A field is copied when asked for."""

    __slots__ = ("_data", "_flags", "_ends", "_firsts", "_from", "_fields", "records", "width")

    records: int
    #: The fields of every record; 0 with ``FLEXIBLE``, see :meth:`columns`.
    width: int

    def __init__(self, data: bytes, delimiter: int, flags: int) -> None:
        info = _count(data, delimiter, flags)
        # The engine writes whole blocks, so it wants more room than there are fields.
        most = _index_size(len(data))
        for room in (min(most, max(info[0], info[1]) + 1024), most):
            ends = (c_uint32 * room)()
            firsts = (c_uint32 * room)() if flags & FLEXIBLE else None
            code = _index(data, len(data), delimiter, flags, None, 0, ends, room, firsts,
                          room if firsts is not None else 0, info, 8)
            if code != _ROOM:
                break
        if code:
            raise _failed(code, info)
        self._data, self._flags, self._ends, self._firsts = data, flags, ends, firsts
        self._fields, self.records, self.width, self._from = info[0], info[1], info[2], info[3]

    def __len__(self) -> int:
        return self.records

    def _first(self, row: int) -> int:
        if self._firsts is None:
            return row * self.width
        return self._firsts[row] if row < self.records else self._fields

    def columns(self, row: int) -> int:
        """The number of fields of one record."""
        if not 0 <= row < self.records:
            raise IndexError(f"no record {row}")
        return self._first(row + 1) - self._first(row)

    def get(self, row: int, col: int) -> bytes:
        """The contents of a field, without its quotes. Raises ``IndexError`` when there is none."""
        if not 0 <= col < self.columns(row):
            raise IndexError(f"no field {col} in record {row}")
        span = (c_uint64 * 3)()
        if not _field(self._data, len(self._data), self._ends, self._fields, self._from,
                      self._flags, self._first(row) + col, col, span, 3):
            raise IndexError(f"no field {col} in record {row}")
        raw = self._data[span[0]:span[0] + span[1]]
        return unescape(raw) if span[2] else raw

    def row(self, row: int) -> List[bytes]:
        return [self.get(row, col) for col in range(self.columns(row))]

    def rows(self) -> Iterator[List[bytes]]:
        """Every record, the header too if there is one."""
        return map(self.row, range(self.records))

    __iter__ = rows

    def __repr__(self) -> str:
        return f"<clever_csv.Table: {self.records} records, width {self.width}>"


def parse(data: Data, delimiter: bytes = b",", flags: int = SKIP_BOM) -> Table:
    """Reads a whole input; raises a :class:`CsvError`."""
    return Table(_bytes(data), _delimiter(delimiter), flags)


def unescape(raw: Data) -> bytes:
    """The contents of a field that is given with the quotes around it."""
    data = _bytes(raw)
    out = (c_uint8 * len(data))()
    return ctypes.string_at(out, _unescape(data, len(data), out, len(data)))


def write_field(field: Data, delimiter: bytes = b",", flags: int = 0, only: bool = False) -> bytes:
    """One field as CSV, quoted if it has to be. ``only``: it is the only one of its record."""
    data, delim = _bytes(field), _delimiter(delimiter)
    size: int = _field_size(data, len(data), only, delim, flags)
    out = (c_uint8 * size)()
    end = _write_field(data, len(data), only, delim, flags, out, size, 0)
    if end == _FORMULA:
        raise CsvError("the field is a formula")
    if end == _NO_ROOM:
        raise CsvError("room", _ROOM)
    return ctypes.string_at(out, end)
