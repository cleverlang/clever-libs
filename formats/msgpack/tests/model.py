"""An independent model of the codec, written from the MessagePack specification and the
documented error rules, not from the CleverLang sources. It is recursive and value based."""
import struct

TRUNCATED, MARKER, TYPE, OUTPUT, RANGE, LENGTH, UTF8, TOO_LARGE, DEPTH, COUNT, TIMESTAMP, CONFIG, TRAILING = range(1, 14)
NIL, BOOL, UINT, INT, F32, F64, STR, BIN, ARRAY, MAP, EXT = range(1, 12)


class Err(Exception):
    def __init__(self, code, pos):
        super().__init__(code, pos)
        self.code, self.pos = code, pos

    def word(self):
        return (1 << 63) | (self.code << 48) | (self.pos & (2 ** 48 - 1))


# marker -> (family, format of the number or length field after it)
FIELDS = {
    0xC4: (BIN, "B"), 0xC5: (BIN, "H"), 0xC6: (BIN, "I"), 0xC7: (EXT, "B"), 0xC8: (EXT, "H"), 0xC9: (EXT, "I"),
    0xCA: (F32, "I"), 0xCB: (F64, "Q"), 0xCC: (UINT, "B"), 0xCD: (UINT, "H"), 0xCE: (UINT, "I"), 0xCF: (UINT, "Q"),
    0xD0: (INT, "b"), 0xD1: (INT, "h"), 0xD2: (INT, "i"), 0xD3: (INT, "q"), 0xD9: (STR, "B"), 0xDA: (STR, "H"),
    0xDB: (STR, "I"), 0xDC: (ARRAY, "H"), 0xDD: (ARRAY, "I"), 0xDE: (MAP, "H"), 0xDF: (MAP, "I"),
}
FIXEXT = {0xD4: 1, 0xD5: 2, 0xD6: 4, 0xD7: 8, 0xD8: 16}


LIMIT = 2 ** 31 - 1  # no input is longer


def shape(b, p):
    """(kind, header length, payload length, element count) of the item at p, b[p] not 0xc1. A
    length field that is cut short is read with zeros for the missing bytes, so the last two are
    the least any completion can have."""
    m = b[p]
    if m <= 0x7F:
        return UINT, 1, 0, 0
    if m >= 0xE0:
        return INT, 1, 0, 0
    if m <= 0x8F:
        return MAP, 1, 0, m - 0x80
    if m <= 0x9F:
        return ARRAY, 1, 0, m - 0x90
    if m <= 0xBF:
        return STR, 1, m - 0xA0, 0
    if m in (0xC0, 0xC2, 0xC3):
        return (NIL if m == 0xC0 else BOOL), 1, 0, 0
    if m in FIXEXT:
        return EXT, 2, FIXEXT[m], 0
    kind, f = FIELDS[m]
    w = struct.calcsize(f)
    head = 1 + w + (kind == EXT)
    low = int.from_bytes(bytes(b[p + 1:p + 1 + w]).ljust(w, b"\0"), "big")
    if kind in (STR, BIN, EXT):
        return kind, head, low, 0
    if kind in (ARRAY, MAP):
        return kind, head, 0, low
    return kind, head, 0, 0


def missing(p):
    """Nothing at all at p."""
    return Err(TOO_LARGE if p >= LIMIT else TRUNCATED, p)


def item(b, p):
    """(next, kind, value, payload offset, ext type) of the item at p."""
    if p >= len(b):
        raise missing(p)
    m = b[p]
    if m == 0xC1:
        raise Err(MARKER, p)
    kind, head, pay, count = shape(b, p)
    end = p + head + pay
    if end > LIMIT:
        raise Err(TOO_LARGE, p)
    if end > len(b):
        raise Err(TRUNCATED, p)
    value, ty, off = 0, 0, 0
    if kind in (ARRAY, MAP):
        value = count
    elif kind in (STR, BIN, EXT):
        value, off = pay, p + head
        if kind == EXT:
            ty = struct.unpack("b", bytes(b[off - 1:off]))[0]
    elif m <= 0x7F:
        value = m
    elif m >= 0xE0:
        value = m - 256
    elif kind == BOOL:
        value = m - 0xC2
    elif kind != NIL:
        value = struct.unpack(">" + FIELDS[m][1], bytes(b[p + 1:p + head]))[0]
    if kind == INT and value >= 0:
        kind = UINT
    return end, kind, value % 2 ** 64, off, ty % 2 ** 64


def timestamp(payload):
    """(seconds, nanoseconds), or None when malformed."""
    if len(payload) == 4:
        sec, ns = struct.unpack(">I", payload)[0], 0
    elif len(payload) == 8:
        d = struct.unpack(">Q", payload)[0]
        sec, ns = d % 2 ** 34, d >> 34
    elif len(payload) == 12:
        ns, sec = struct.unpack(">Iq", payload)
    else:
        return None
    return (sec, ns) if ns <= 999999999 else None


def walk(b, p, max_depth, max_count=2 ** 64 - 1, utf8=False, ts=False):
    if max_depth > 128:
        raise Err(CONFIG, p)
    due = 1  # values still to read; each takes a byte at least

    def one(p, depth):
        nonlocal due
        if p >= len(b):
            raise missing(p)
        if b[p] == 0xC1:
            raise Err(MARKER, p)
        kind, head, pay, count = shape(b, p)
        if p + head + pay > LIMIT:
            raise Err(TOO_LARGE, p)
        if kind in (ARRAY, MAP):
            # enough of the header is there to judge depth and count, complete or not
            if depth >= max_depth:
                raise Err(DEPTH, p)
            if count > max_count:
                raise Err(COUNT, p)
            n = count * (2 if kind == MAP else 1)
            due += n - 1
            if p + head + due > LIMIT:
                raise Err(TOO_LARGE, p)
            if p + head > len(b):
                raise Err(TRUNCATED, p)
            end = p + head
            for _ in range(n):
                end = one(end, depth + 1)
            return end
        due -= 1
        if p + head + pay > len(b):
            raise Err(TOO_LARGE if p + head + pay + due > LIMIT else TRUNCATED, p)
        end, kind, value, off, ty = item(b, p)
        if utf8 and kind == STR:
            try:
                bytes(b[off:off + value]).decode("utf-8")
            except UnicodeDecodeError:
                raise Err(UTF8, p)
        if ts and kind == EXT and ty == 2 ** 64 - 1 and timestamp(bytes(b[off:off + value])) is None:
            raise Err(TIMESTAMP, p)
        if end + due > LIMIT:
            raise Err(TOO_LARGE, p)
        return end

    return one(p, 0)


def completion(b, p, most=1 << 16):
    """For a value at p that walk finds TRUNCATED: bytes that complete it when appended (zeros
    for what the last item lacks, nil for every value still due), or None if over `most`."""
    due, at = 1, p
    while due:
        if at >= len(b):
            gap = at - len(b) + due
            return None if gap > most else b"\xc0" * gap
        kind, head, pay, count = shape(b, at)
        due += count * (2 if kind == MAP else 1) - 1
        at += head + pay
        if at > len(b):
            gap = at - len(b) + due
            return None if gap > most else bytes(at - len(b)) + b"\xc0" * due
    return b""


def validate(b, p, max_depth, max_count, flags):
    if flags > 3:
        raise Err(CONFIG, p)
    end = walk(b, p, max_depth, max_count, not flags & 2, True)
    if flags & 1 and end != len(b):
        raise Err(TRAILING, end)
    return end


# ---- encoding: the smallest form of each value --------------------------------------------

def uint(v):
    if v < 128:
        return bytes([v])
    for marker, f, bound in ((0xCC, "B", 2 ** 8), (0xCD, "H", 2 ** 16), (0xCE, "I", 2 ** 32), (0xCF, "Q", 2 ** 64)):
        if v < bound:
            return bytes([marker]) + struct.pack(">" + f, v)


def int_(v):
    if v >= 0:
        return uint(v)
    if v >= -32:
        return struct.pack("b", v)
    for marker, f, bits in ((0xD0, "b", 8), (0xD1, "h", 16), (0xD2, "i", 32), (0xD3, "q", 64)):
        if v >= -2 ** (bits - 1):
            return bytes([marker]) + struct.pack(">" + f, v)


def str_header(n):
    if n < 32:
        return bytes([0xA0 + n])
    return (b"\xd9" + struct.pack(">B", n)) if n < 256 else (b"\xda" + struct.pack(">H", n)) if n < 65536 else (b"\xdb" + struct.pack(">I", n))


def bin_header(n):
    return (b"\xc4" + struct.pack(">B", n)) if n < 256 else (b"\xc5" + struct.pack(">H", n)) if n < 65536 else (b"\xc6" + struct.pack(">I", n))


def seq_header(n, fix, m16, m32):
    if n < 16:
        return bytes([fix + n])
    return (bytes([m16]) + struct.pack(">H", n)) if n < 65536 else (bytes([m32]) + struct.pack(">I", n))


def array_header(n):
    return seq_header(n, 0x90, 0xDC, 0xDD)


def map_header(n):
    return seq_header(n, 0x80, 0xDE, 0xDF)


def ext(ty, payload):
    n = len(payload)
    fixed = {v: k for k, v in FIXEXT.items()}
    if n in fixed:
        head = bytes([fixed[n]])
    elif n < 256:
        head = b"\xc7" + struct.pack(">B", n)
    elif n < 65536:
        head = b"\xc8" + struct.pack(">H", n)
    else:
        head = b"\xc9" + struct.pack(">I", n)
    return head + struct.pack("b", ty) + payload


def timestamp_bytes(sec, ns):
    if 0 <= sec < 2 ** 34:
        d = (ns << 34) | sec
        if d < 2 ** 32:
            return ext(-1, struct.pack(">I", d))
        return ext(-1, struct.pack(">Q", d))
    return ext(-1, struct.pack(">Iq", ns, sec))
