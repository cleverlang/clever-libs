"""Random wire buffers for a message type: valid ones (fields in any order, repeated, with
non-minimal varints, packed and unpacked, unknown fields and groups), and broken ones."""
import struct

from model import FIXED, MAX_DEPTH, WT, encode, varint

TYPES = ["TestAll", "LogBatch", "Envelope", "AddressBook", "AddressBookLite", "Nothing"]
STRS = ["", "a", "hello", "exactly8", "sixteen bytes ok", "a string of more than sixteen bytes, ASCII",
        "é", "日本語テキスト", "😀", "mixed é 日 😀 text", "\u0000", "\u007f\u0080߿ࠀ￿", "\U0010ffff",
        "x" * 15 + "é", "x" * 14 + "日", "x" * 13 + "😀", "x" * 31 + "é", "é" * 40]
BAD_UTF8 = [b"\xff", b"\xc0\x80", b"\xed\xa0\x80", b"\xf4\x90\x80\x80", b"\xe2\x82", b"\xf0\x9f\x98", b"\x80", b"abc\xc3",
            b"0123456789abcde\xc3", b"0123456789abcdef\xe2\x82", b"\xf8\x88\x80\x80\x80", b"\xc1\xbf", b"\xe0\x9f\xbf", b"\xf0\x8f\xbf\xbf"]


def rvar(r):
    k = r.random()
    if k < 0.45:
        return r.randrange(128)
    if k < 0.9:
        return r.getrandbits(r.randrange(1, 65))
    return r.choice([0, 1, 127, 128, 2**14 - 1, 2**14, 2**31 - 1, 2**31, 2**32 - 1, 2**32, 2**56 - 1, 2**56, 2**63 - 1, 2**63, 2**64 - 1])


def wvar(r, v):
    """A varint, sometimes longer than it needs to be."""
    b = varint(v)
    if r.random() < 0.04 and len(b) < 10:
        n = r.randrange(len(b) + 1, 11)
        b = b[:-1] + bytes([b[-1] | 128]) + b"\x80" * (n - len(b) - 1) + b"\x00"
    return b


def wtag(r, num, wt):
    b = varint(num << 3 | wt)
    if r.random() < 0.02 and len(b) < 5:
        n = r.randrange(len(b) + 1, 6)
        b = b[:-1] + bytes([b[-1] | 128]) + b"\x80" * (n - len(b) - 1) + b"\x00"
    return b


def rstr(r, conv):
    if conv == "bytes":
        return r.randbytes(r.choice([0, 1, 5, 8, 15, 16, 17, 33, 100]))
    s = r.choice(STRS).encode()
    if r.random() < 0.3:
        s = bytes(r.randrange(32, 127) for _ in range(r.randrange(0, 40)))
    if r.random() < 0.003:
        s = r.choice(BAD_UTF8)
    return s


def unknown(r, used, depth=0):
    num = r.choice([n for n in (17, 29, 500, 12345, 2**29 - 2) if n not in used] or [2**29 - 3])
    wt = r.choice([0, 1, 2, 5, 3])
    t = wtag(r, num, wt)
    if wt == 0:
        return t + wvar(r, rvar(r))
    if wt == 1:
        return t + r.randbytes(8)
    if wt == 5:
        return t + r.randbytes(4)
    if wt == 2:
        n = r.randrange(0, 30)
        return t + wvar(r, n) + r.randbytes(n)
    body = b"".join(unknown(r, (), depth + 1) for _ in range(r.randrange(0, 3))) if depth < 4 else b""
    return t + body + wtag(r, num, 4)


def scalar(r, f):
    return wvar(r, rvar(r)) if f["kind"] == "var" else r.randbytes(FIXED[f["kind"]]) if r.random() < 0.9 else bytes(FIXED[f["kind"]])


def message(S, r, name, depth=0, size=None):
    m = S[name]
    fs = m["fields"]
    parts = []
    n = size if size is not None else r.choice([0, 1, 2, 3, 5, 8, 14]) if depth < 3 else r.choice([0, 0, 1, 2])
    run = None
    for _ in range(n if fs else 0):
        f = run if run and r.random() < 0.3 else r.choice(fs)
        run = f
        if f["kind"] == "msg":
            if depth > 5:
                continue
            body = message(S, r, f["target"], depth + 1)
            parts.append(wtag(r, f["num"], 2) + wvar(r, len(body)) + body)
        elif f["kind"] == "len":
            s = rstr(r, f["conv"])
            parts.append(wtag(r, f["num"], 2) + wvar(r, len(s)) + s)
        elif f["repeated"] and r.random() < 0.6:
            k = r.choice([0, 1, 2, 7, 8, 9, 20, 70, 200])
            small = r.random() < 0.3
            body = b"".join(varint(r.randrange(128)) if small and f["kind"] == "var" else scalar(r, f) for _ in range(k))
            parts.append(wtag(r, f["num"], 2) + wvar(r, len(body)) + body)
        else:
            parts.append(wtag(r, f["num"], WT[f["kind"]]) + scalar(r, f))
        if r.random() < 0.08:
            parts.append(unknown(r, m["by"]))
    if r.random() < 0.1:
        parts.append(unknown(r, m["by"]))
    return b"".join(parts)


def mutate(r, b):
    b = bytearray(b)
    for _ in range(r.choice([1, 1, 1, 2, 4])):
        k = r.randrange(8)
        if not b:
            b += r.randbytes(r.randrange(1, 12))
            continue
        i = r.randrange(len(b))
        if k == 0:
            b[i] ^= 1 << r.randrange(8)
        elif k == 1:
            b[i] = r.choice([0, 1, 0x7F, 0x80, 0xFF, 0x0B, 0x0C, 0x0E, 0x0F, 0x12])
        elif k == 2:
            del b[i:]
        elif k == 3:
            del b[i:i + r.randrange(1, 5)]
        elif k == 4:
            b[i:i] = r.randbytes(r.randrange(1, 5))
        elif k == 5:
            b[i:i] = r.choice([b"\xff" * 9, b"\x80" * 10, b"\x80" * 4, b"\xff" * 10 + b"\x01", b"\x80" * 9 + b"\x02"])
        elif k == 6:
            j = r.randrange(len(b))
            b[i:i] = b[j:j + r.randrange(1, 20)]
        else:
            b[i:i] = r.choice(BAD_UTF8)
    return bytes(b)


def nested(r):
    """TestAll around the depth limit: messages and groups."""
    d, g = r.choice([(r.randrange(95, 104), 0), (0, r.randrange(95, 104)), (r.randrange(0, 101), 0), (50, r.randrange(47, 54))])
    b = b"\xa3\x1f" * g + b"\xa4\x1f" * g
    for _ in range(d):
        num = r.choice([27, 27, 49, 121])
        b = varint(num << 3 | 2) + varint(len(b)) + b
    return b


def case(S, r):
    ty = r.choices(range(6), [50, 15, 15, 12, 4, 4])[0]
    k = r.random()
    if k < 0.02:
        return 0, nested(r)
    if k < 0.06:
        return ty, r.randbytes(r.randrange(0, 40))
    src = TYPES[ty] if ty < 4 else r.choice(["AddressBook", "TestAll"])
    b = message(S, r, src)
    return (ty, mutate(r, b)) if k < 0.5 else (ty, b)
