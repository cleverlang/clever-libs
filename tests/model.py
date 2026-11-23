"""The independent model: what every export must return, written from docs/DESIGN.md (RFC
3629, RFC 2781, RFC 4648 and the result rules of §1), not from the Clever code.

Each function returns (code, n, out): code 0 and n the count for success, else the
simdutf error code and the input position; `out` the output units (success only).
"""

HEADER_BITS, TOO_SHORT, TOO_LONG, OVERLONG, TOO_LARGE, SURROGATE = 1, 2, 3, 4, 5, 6
INVALID_B64, B64_REMAINDER, B64_EXTRA_BITS, TOO_SMALL = 7, 8, 9, 10

STD = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
URL = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"


def utf8_chars(b):
    """Yield (pos, code point) for each character, or raise Err(code, pos)."""
    i, n = 0, len(b)
    while i < n:
        c = b[i]
        if c < 0x80:
            yield i, c
            i += 1
            continue
        if 0x80 <= c <= 0xBF:
            raise Err(TOO_LONG, i)
        if c >= 0xF8:
            raise Err(HEADER_BITS, i)
        k = 2 if c < 0xE0 else 3 if c < 0xF0 else 4
        if n - i < k or any((b[i + j] & 0xC0) != 0x80 for j in range(1, k)):
            raise Err(TOO_SHORT, i)
        cp = c & (0x1F, 0x0F, 0x07)[k - 2]
        for j in range(1, k):
            cp = (cp << 6) | (b[i + j] & 0x3F)
        if cp < (0x80, 0x800, 0x10000)[k - 2]:
            raise Err(OVERLONG, i)
        if 0xD800 <= cp <= 0xDFFF:
            raise Err(SURROGATE, i)
        if cp > 0x10FFFF:
            raise Err(TOO_LARGE, i)
        yield i, cp
        i += k


class Err(Exception):
    def __init__(self, code, pos):
        self.code, self.pos = code, pos


def utf16_units(cp):
    if cp < 0x10000:
        return [cp]
    c = cp - 0x10000
    return [0xD800 + (c >> 10), 0xDC00 + (c & 0x3FF)]


def utf8_bytes(cp):
    if cp < 0x80:
        return [cp]
    if cp < 0x800:
        return [0xC0 | (cp >> 6), 0x80 | (cp & 0x3F)]
    if cp < 0x10000:
        return [0xE0 | (cp >> 12), 0x80 | ((cp >> 6) & 0x3F), 0x80 | (cp & 0x3F)]
    return [0xF0 | (cp >> 18), 0x80 | ((cp >> 12) & 0x3F), 0x80 | ((cp >> 6) & 0x3F), 0x80 | (cp & 0x3F)]


def utf16_chars(s):
    i, n = 0, len(s)
    while i < n:
        u = s[i]
        if u < 0xD800 or u > 0xDFFF:
            yield i, u
            i += 1
        elif u <= 0xDBFF and i + 1 < n and 0xDC00 <= s[i + 1] <= 0xDFFF:
            yield i, 0x10000 + ((u - 0xD800) << 10) + (s[i + 1] - 0xDC00)
            i += 2
        else:
            raise Err(SURROGATE, i)


def utf32_chars(s):
    for i, c in enumerate(s):
        if c > 0x10FFFF:
            raise Err(TOO_LARGE, i)
        if 0xD800 <= c <= 0xDFFF:
            raise Err(SURROGATE, i)
        yield i, c


def _convert(chars, enc, cap, extra=None):
    out = []
    try:
        for pos, cp in chars:
            if extra:
                extra(pos, cp)
            u = enc(cp)
            if len(out) + len(u) > cap:
                return TOO_SMALL, pos, None
            out += u
    except Err as e:
        return e.code, e.pos, None
    return 0, len(out), out


def _validate(chars, n):
    try:
        for _ in chars:
            pass
    except Err as e:
        return e.code, e.pos, None
    return 0, n, None


def validate_utf8(b):
    return _validate(utf8_chars(b), len(b))


def validate_utf16(s):
    return _validate(utf16_chars(s), len(s))


def validate_utf32(s):
    return _validate(utf32_chars(s), len(s))


def utf8_to_utf16(b, cap):
    return _convert(utf8_chars(b), utf16_units, cap)


def utf8_to_utf32(b, cap):
    return _convert(utf8_chars(b), lambda c: [c], cap)


def utf16_to_utf8(s, cap):
    return _convert(utf16_chars(s), utf8_bytes, cap)


def utf32_to_utf8(s, cap):
    return _convert(utf32_chars(s), utf8_bytes, cap)


def latin1_to_utf8(b, cap):
    return _convert(enumerate(b), utf8_bytes, cap)


def utf8_to_latin1(b, cap):
    """simdutf's order: a 3- or 4-byte lead (E0..F7) is TOO_LARGE at once; C4..DF is
    TOO_LARGE once its continuation byte is there."""
    def big(pos, cp):
        if cp > 0xFF:
            raise Err(TOO_LARGE, pos)
    return _convert(_latin1_chars(b), lambda c: [c], cap, big)


def _latin1_chars(b):
    i, n = 0, len(b)
    while i < n:
        if 0xE0 <= b[i] <= 0xF7:
            raise Err(TOO_LARGE, i)
        piece = b[i:i + 2] if b[i] >= 0xC0 else b[i:i + 1]
        try:
            (pos, cp), = list(utf8_chars(piece))
        except Err as e:
            raise Err(e.code, i + e.pos)
        yield i, cp
        i += len(piece)


# ---- Base64 (docs/DESIGN.md §4) ---------------------------------------------------------------

def b64_padded(opt):
    return opt in (0, 3)


def b64_alphabet(opt):
    return URL if opt in (1, 3) else STD


def b64_encoded_len(n, opt):
    return (n + 2) // 3 * 4 if b64_padded(opt) else n // 3 * 4 + (0, 2, 3)[n % 3]


def b64_encode(b, opt, cap):
    need = b64_encoded_len(len(b), opt)
    if cap < need:
        return TOO_SMALL, 0, None
    a = b64_alphabet(opt)
    out = []
    for i in range(0, len(b), 3):
        g = b[i:i + 3]
        x = int.from_bytes(bytes(g) + b"\0" * (3 - len(g)), "big")
        cs = [a[(x >> s) & 63] for s in (18, 12, 6, 0)][:len(g) + 1]
        if b64_padded(opt):
            cs += [61] * (4 - len(cs))
        out += cs
    assert len(out) == need
    return 0, need, out


def b64_decode(t, opt, cap):
    """Strict: the simdutf error codes and positions of docs/DESIGN.md §4."""
    a = b64_alphabet(opt)
    val = {c: i for i, c in enumerate(a)}
    n = len(t)
    if cap < b64_decoded_len(t, opt):
        return TOO_SMALL, 0, None
    if b64_padded(opt):
        e = t.find(b"=") if isinstance(t, bytes) else (t.index(61) if 61 in t else -1)
        e = n if e < 0 else e
    else:
        e = n
    for i in range(e):
        if t[i] not in val:
            return INVALID_B64, i, None
    pad = n - e
    if pad and (any(c != 61 for c in t[e:]) or pad > 2):
        return INVALID_B64, e, None
    rem = e % 4
    if pad and (rem == 0 or pad + rem > 4):
        return INVALID_B64, e, None
    if rem == 1:
        return B64_REMAINDER, e, None
    if b64_padded(opt) and rem and pad + rem != 4:
        return B64_REMAINDER, e, None
    out = []
    for g in range(0, e, 4):
        vs = [val[c] for c in t[g:min(g + 4, e)]]
        x = 0
        for v in vs:
            x = (x << 6) | v
        k = len(vs)
        x <<= 6 * (4 - k)
        bs = list(x.to_bytes(3, "big"))[:k - 1]
        if k < 4 and (x & ((1 << (8 * (3 - (k - 1)))) - 1)):
            return B64_EXTRA_BITS, e, None
        out += bs
    assert len(out) == b64_decoded_len(t, opt)
    return 0, len(out), out


def b64_decoded_len(t, opt):
    """The size of a successful decode, from the length and the final `=` alone."""
    n = len(t)
    p = 0
    if b64_padded(opt):
        while p < 2 and p < n and t[n - 1 - p] == 61:
            p += 1
    return (n - p) * 3 // 4


def b64_decoded_max(n):
    return (n + 3) // 4 * 3
