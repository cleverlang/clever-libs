"""An independent model of clever-json, written from RFC 8259 and docs/DESIGN.md ("What is
accepted"), byte by byte: a recursive descent, Python's strict UTF-8 decoder, strings
unescaped by hand, numbers by Python's `int` and correctly rounded `float`. It shares no
code or tables with the Clever source. (It began as cleverlang's bench/json/model.py.)

  canon(b)    `OK` and the value's tokens in tests/ref/refs.cpp's canonical form, or `ERR`
  minify(b)   `b` without the whitespace outside strings, or None if it ends in a string
"""
import struct

MAX_DEPTH = 1024
WS = b" \t\n\r"
TERMINATORS = b" \t\n\r,:[]{}"
SIMPLE = {0x22: 0x22, 0x5C: 0x5C, 0x2F: 0x2F, 0x62: 8, 0x66: 12, 0x6E: 10, 0x72: 13, 0x74: 9}


class Invalid(Exception):
    pass


class Parser:
    def __init__(self, b):
        self.b = b
        self.i = 0
        self.out = []

    def ws(self):
        while self.i < len(self.b) and self.b[self.i] in WS:
            self.i += 1

    def peek(self):
        return self.b[self.i] if self.i < len(self.b) else None

    def value(self, depth):
        self.ws()
        c = self.peek()
        if c is None:
            raise Invalid("value expected")
        if c in b"{[":
            return self.container(c, depth + 1)
        if c == 0x22:
            self.out.append("s" + self.string().hex())
            return
        for lit, tok in ((b"true", "t"), (b"false", "f"), (b"null", "n")):
            if self.b.startswith(lit, self.i):
                end = self.i + len(lit)
                if end < len(self.b) and self.b[end] not in TERMINATORS:
                    raise Invalid("literal runs on")
                self.i = end
                self.out.append(tok)
                return
        self.number()

    def container(self, c, depth):
        if depth > MAX_DEPTH:
            raise Invalid("too deep")
        close = c + 2
        at = len(self.out)
        self.out.append(None)
        self.i += 1
        count = 0
        self.ws()
        if self.peek() == close:
            self.i += 1
        else:
            while True:
                if c == ord("{"):
                    self.ws()
                    if self.peek() != 0x22:
                        raise Invalid("key expected")
                    self.out.append("k" + self.string().hex())
                    self.ws()
                    if self.peek() != ord(":"):
                        raise Invalid("colon expected")
                    self.i += 1
                self.value(depth)
                count += 1
                self.ws()
                d = self.peek()
                if d == ord(","):
                    self.i += 1
                    continue
                if d == close:
                    self.i += 1
                    break
                raise Invalid("comma or close expected")
        self.out[at] = chr(c) + str(count)
        self.out.append(chr(close))

    def hex4(self, p):
        h = self.b[p:p + 4]
        if len(h) != 4 or any(x not in b"0123456789abcdefABCDEF" for x in h):
            raise Invalid("bad \\u escape")
        return int(h, 16)

    def string(self):
        b = self.b
        self.i += 1
        out = bytearray()
        while True:
            if self.i >= len(b):
                raise Invalid("unclosed string")
            c = b[self.i]
            if c == 0x22:
                self.i += 1
                return bytes(out)
            if c < 0x20:
                raise Invalid("control character in a string")
            if c != 0x5C:
                out.append(c)
                self.i += 1
                continue
            e = b[self.i + 1] if self.i + 1 < len(b) else None
            if e in SIMPLE:
                out.append(SIMPLE[e])
                self.i += 2
                continue
            if e != 0x75:
                raise Invalid("bad escape")
            u = self.hex4(self.i + 2)
            self.i += 6
            if 0xDC00 <= u < 0xE000:
                raise Invalid("lone low surrogate")
            if 0xD800 <= u < 0xDC00:
                if b[self.i:self.i + 2] != b"\\u":
                    raise Invalid("lone high surrogate")
                w = self.hex4(self.i + 2)
                if not 0xDC00 <= w < 0xE000:
                    raise Invalid("high surrogate without its low half")
                u = 0x10000 + ((u - 0xD800) << 10) + (w - 0xDC00)
                self.i += 6
            out += chr(u).encode("utf-8")

    def number(self):
        b, start = self.b, self.i
        i = start
        digit = lambda j: j < len(b) and 0x30 <= b[j] <= 0x39
        if i < len(b) and b[i] == ord("-"):
            i += 1
        if i < len(b) and b[i] == ord("0"):
            i += 1
        elif i < len(b) and ord("1") <= b[i] <= ord("9"):
            while digit(i):
                i += 1
        else:
            raise Invalid("number expected")
        integer = True
        if i < len(b) and b[i] == ord("."):
            integer = False
            i += 1
            if not digit(i):
                raise Invalid("digit expected")
            while digit(i):
                i += 1
        if i < len(b) and b[i] in b"eE":
            integer = False
            i += 1
            if i < len(b) and b[i] in b"+-":
                i += 1
            if not digit(i):
                raise Invalid("digit expected")
            while digit(i):
                i += 1
        if i < len(b) and b[i] not in TERMINATORS:
            raise Invalid("number runs on")
        self.i = i
        text = b[start:i]
        if integer:
            v = int(text)
            if -(1 << 63) <= v < (1 << 64):
                self.out.append("i%d" % v)
                return
        f = float(text)
        if f in (float("inf"), float("-inf")):
            raise Invalid("beyond the doubles")
        self.out.append("d%016x" % struct.unpack("<Q", struct.pack("<d", f))[0])


def canon(b):
    try:
        b.decode("utf-8")
    except UnicodeDecodeError:
        return "ERR"
    p = Parser(b)
    try:
        p.value(0)
        p.ws()
        if p.i != len(b):
            raise Invalid("trailing bytes")
    except (Invalid, RecursionError):
        return "ERR"
    return "OK " + " ".join(p.out)


def minify(b):
    """The bytes of `b` that are not whitespace outside a string, or None if `b` ends in
    a string. Like simdjson's minify nothing else is validated, and strings are found the
    way stage 1 finds them on any input: a backslash that is not itself escaped escapes the
    next byte, inside a string or not; quotes that are not escaped open and close strings."""
    out, inside, escaped = bytearray(), False, False
    for c in b:
        if escaped:
            escaped = False
        elif c == 0x5C:
            escaped = True
        elif c == 0x22:
            inside = not inside
            out.append(c)
            continue
        if inside or c not in WS:
            out.append(c)
    if inside:
        return None
    return bytes(out)


SHORT = {8: b"\\b", 9: b"\\t", 10: b"\\n", 12: b"\\f", 13: b"\\r", 0x22: b'\\"', 0x5C: b"\\\\"}


def write(canon_line):
    """The minified JSON text clever_json_write must give for a document whose canonical
    form is `canon_line`: strings with `"`, `\\` and control characters escaped (\\b \\f \\n
    \\r \\t, else \\u00xx), integers in decimal, doubles as Python's repr writes them."""
    toks = canon_line.split()[1:]
    out = bytearray()
    need = []          # per open container: [is_object, items written]

    def sep():
        if need:
            obj, k = need[-1]
            if (not obj or k % 2 == 0) and k > 0:
                out.extend(b",")
            need[-1][1] += 1

    for t in toks:
        c = t[0]
        if c in "]}":
            need.pop()
            out.extend(c.encode())
            continue
        if c == "k":
            sep()
            out.extend(string_text(bytes.fromhex(t[1:])) + b":")
            continue
        if need and need[-1][0] and need[-1][1] % 2 == 1:
            need[-1][1] += 1          # a member's value: the colon is written
        else:
            sep()
        if c in "[{":
            out.extend(c.encode())
            need.append([c == "{", 0])
        elif c == "s":
            out.extend(string_text(bytes.fromhex(t[1:])))
        elif c == "i":
            out.extend(t[1:].encode())
        elif c == "d":
            out.extend(repr(struct.unpack("<d", bytes.fromhex(t[1:])[::-1])[0]).encode())
        else:
            out.extend({"t": b"true", "f": b"false", "n": b"null"}[c])
    return bytes(out)


def string_text(b):
    out = bytearray(b'"')
    for c in b:
        if c in SHORT:
            out.extend(SHORT[c])
        elif c < 0x20:
            out.extend(b"\\u%04x" % c)
        else:
            out.append(c)
    return bytes(out + b'"')


def unescape(b):
    """A string's contents unescaped (clever_json_unescape), or None."""
    p = Parser(b'"' + b + b'"')
    try:
        b.decode("utf-8")
        s = p.string()
    except (Invalid, UnicodeDecodeError):
        return None
    return s if p.i == len(b) + 2 else None


def number(b):
    """One number's canonical token (clever_json_parse_number), or None."""
    p = Parser(b)
    try:
        if not b or b[0] not in b"-0123456789":
            return None
        p.number()
    except Invalid:
        return None
    if p.i != len(b):
        return None
    return p.out[0]
