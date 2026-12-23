#!/usr/bin/env python3
"""protoc_clever: compiles proto3 schemas to Clever (src/schemas.clvr) and a C header.

    tools/protoc_clever.py proto/*.proto --clv src/schemas.clvr --entry src/api.clvr --header out.h
        [--entry-base F]   hand-written exports to start the entry file with
        [--roots A,B,..]   the messages to export (default: every message)
        [--json F]         the schema model as JSON (what tests/model.py reads)

Supported: proto3 messages, nested messages and enums, every scalar type, enums, strings,
bytes, submessages (recursive ones too), `repeated` (packed and `[packed = false]`),
`optional`, `oneof`, `reserved`, options (ignored, but `packed`). Refused with an error:
proto2 and editions, `map`, groups, extensions, `import`, `service`.

For each message: a record layout (docs/DESIGN.md §4), `dec_M` (merges b[p .. end) into a
record), `enc_M` (writes a record, back to front), and for the roots the exports
`clever_proto_decode_M`, `clever_proto_encode_M` and `clever_proto_arena_bound_M`.
"""
import argparse
import json
import re
import sys

SCALARS = {
    "double": ("i64", "raw"), "float": ("i32", "raw"),
    "int32": ("var", "int32"), "int64": ("var", "raw"), "uint32": ("var", "uint32"),
    "uint64": ("var", "raw"), "sint32": ("var", "sint32"), "sint64": ("var", "sint64"),
    "fixed32": ("i32", "raw"), "fixed64": ("i64", "raw"), "sfixed32": ("i32", "raw"),
    "sfixed64": ("i64", "raw"), "bool": ("var", "bool"), "string": ("len", "string"),
    "bytes": ("len", "bytes"),
}
WT = {"var": 0, "i64": 1, "len": 2, "i32": 5}
MAX_FIELD = (1 << 29) - 1


class ProtoError(Exception):
    pass


def lex(text, name):
    tok = re.compile(r"\s+|//[^\n]*|/\*.*?\*/|(?P<t>[A-Za-z_][\w.]*|\.[A-Za-z_][\w.]*|0[xX][0-9a-fA-F]+|-?\d+(?:\.\d+)?(?:[eE][-+]?\d+)?|\"(?:[^\"\\]|\\.)*\"|'(?:[^'\\]|\\.)*'|[{}\[\]()<>=;,:+-])", re.S)
    out, i = [], 0
    while i < len(text):
        m = tok.match(text, i)
        if not m:
            raise ProtoError(f"{name}:{text.count(chr(10), 0, i) + 1}: unexpected character {text[i]!r}")
        if m.group("t"):
            out.append((m.group("t"), text.count("\n", 0, i) + 1))
        i = m.end()
    return out


class Message:
    def __init__(self, full):
        self.full, self.fields, self.oneofs, self.reserved = full, [], [], []


class Field:
    def __init__(self, **k):
        self.__dict__.update(k)


class Parser:
    def __init__(self, path, messages, enums):
        self.path, self.toks, self.i = path, lex(open(path).read(), path), 0
        self.messages, self.enums, self.pkg = messages, enums, ""

    def err(self, msg):
        line = self.toks[min(self.i, len(self.toks) - 1)][1] if self.toks else 0
        raise ProtoError(f"{self.path}:{line}: {msg}")

    def peek(self):
        return self.toks[self.i][0] if self.i < len(self.toks) else None

    def next(self):
        if self.i >= len(self.toks):
            self.err("unexpected end of file")
        self.i += 1
        return self.toks[self.i - 1][0]

    def expect(self, t):
        g = self.next()
        if g != t:
            self.i -= 1
            self.err(f"expected `{t}`, found `{g}`")

    def ident(self):
        t = self.next()
        if not re.fullmatch(r"[A-Za-z_]\w*", t):
            self.i -= 1
            self.err(f"expected a name, found `{t}`")
        return t

    def number(self, what):
        t = self.next()
        try:
            return int(t, 0)
        except ValueError:
            self.i -= 1
            self.err(f"expected {what}, found `{t}`")

    def skip_option(self):
        depth = 0
        while True:
            t = self.next()
            if t == "{":
                depth += 1
            elif t == "}":
                depth -= 1
            elif t == ";" and depth == 0:
                return

    def parse(self):
        if self.peek() != "syntax":
            self.err("only `syntax = \"proto3\";` is supported (a file without it is proto2)")
        self.next()
        self.expect("=")
        s = self.next().strip("\"'")
        self.expect(";")
        if s != "proto3":
            self.err(f"syntax {s} is not supported, only proto3")
        while self.peek() is not None:
            t = self.next()
            if t == "package":
                self.pkg = self.next()
                self.expect(";")
            elif t == "option":
                self.skip_option()
            elif t == "message":
                self.message(self.pkg)
            elif t == "enum":
                self.enum(self.pkg)
            elif t == ";":
                pass
            else:
                self.i -= 1
                self.err(f"`{t}` is not supported")

    def enum(self, scope):
        full = (scope + "." if scope else "") + self.ident()
        values = []
        self.expect("{")
        while self.peek() != "}":
            if self.peek() in ("option", "reserved"):
                self.skip_option()
                continue
            if self.peek() == ";":
                self.next()
                continue
            n = self.ident()
            self.expect("=")
            values.append((n, self.number("an enum value")))
            if self.peek() == "[":
                self.options()
            self.expect(";")
        self.expect("}")
        if not values or values[0][1] != 0:
            self.err(f"enum {full}: the first value of a proto3 enum must be 0")
        self.enums[full] = values

    def options(self):
        out = {}
        self.expect("[")
        while True:
            n = self.next()
            if n == "(":
                n = self.next()
                self.expect(")")
            self.expect("=")
            out[n] = self.next()
            t = self.next()
            if t == "]":
                return out
            if t != ",":
                self.i -= 1
                self.err("expected `,` or `]`")

    def reserved(self, m):
        while True:
            t = self.next()
            if t[0] in "\"'":
                m.reserved.append(t.strip("\"'"))
            else:
                lo = int(t, 0)
                hi = lo
                if self.peek() == "to":
                    self.next()
                    e = self.next()
                    hi = MAX_FIELD if e == "max" else int(e, 0)
                m.reserved.append((lo, hi))
            t = self.next()
            if t == ";":
                return
            if t != ",":
                self.i -= 1
                self.err("expected `,` or `;`")

    def message(self, scope):
        m = Message((scope + "." if scope else "") + self.ident())
        if m.full in self.messages or m.full in self.enums:
            self.err(f"{m.full} is defined twice")
        self.messages[m.full] = m
        self.expect("{")
        while self.peek() != "}":
            t = self.peek()
            if t == "message" and self.toks[self.i + 2][0] == "{":
                self.next()
                self.message(m.full)
            elif t == "enum" and self.toks[self.i + 2][0] == "{":
                self.next()
                self.enum(m.full)
            elif t == "option":
                self.skip_option()
            elif t == "reserved":
                self.next()
                self.reserved(m)
            elif t == ";":
                self.next()
            elif t == "oneof":
                self.next()
                name = self.ident()
                self.expect("{")
                m.oneofs.append(name)
                n0 = len(m.fields)
                while self.peek() != "}":
                    if self.peek() == "option":
                        self.skip_option()
                    else:
                        self.field(m, oneof=name)
                self.expect("}")
                if len(m.fields) == n0:
                    self.err(f"oneof {name} is empty")
            elif t in ("map", "group", "extensions", "extend", "required"):
                self.err(f"`{t}` is not supported")
            else:
                self.field(m)
        self.expect("}")
        nums, names = {}, set()
        for f in m.fields:
            if f.num in nums:
                self.err(f"{m.full}: field number {f.num} is used twice")
            if f.name in names:
                self.err(f"{m.full}: field {f.name} is defined twice")
            for r in m.reserved:
                if r == f.name or (isinstance(r, tuple) and r[0] <= f.num <= r[1]):
                    self.err(f"{m.full}.{f.name}: the name or number is reserved")
            nums[f.num] = f
            names.add(f.name)

    def field(self, m, oneof=None):
        label = ""
        if self.peek() in ("repeated", "optional") and self.toks[self.i + 2][0] != "=":
            label = self.next()
            if oneof:
                self.err(f"`{label}` inside a oneof")
        ty = self.next()
        if ty in ("map", "group", "required"):
            self.err(f"`{ty}` is not supported")
        name = self.ident()
        self.expect("=")
        num = self.number("a field number")
        opts = self.options() if self.peek() == "[" else {}
        self.expect(";")
        if not (1 <= num <= MAX_FIELD) or 19000 <= num <= 19999:
            self.err(f"{m.full}.{name}: {num} is not a field number")
        m.fields.append(Field(name=name, num=num, ty=ty, label=label, oneof=oneof,
                              packed=opts.get("packed", "true") == "true", scope=m.full))


def resolve(messages, enums):
    for m in messages.values():
        for f in m.fields:
            if f.ty in SCALARS:
                f.kind, f.conv = SCALARS[f.ty]
                f.target = None
                continue
            scope = f.scope.split(".")
            found = None
            if f.ty.startswith("."):
                found = f.ty[1:]
            else:
                for k in range(len(scope), -1, -1):
                    c = ".".join(scope[:k] + [f.ty])
                    if c in messages or c in enums:
                        found = c
                        break
            if found in messages:
                f.kind, f.conv, f.target = "msg", "msg", found
            elif found in enums:
                f.kind, f.conv, f.target = "var", "int32", found
                f.is_enum = True
            else:
                raise ProtoError(f"{f.scope}.{f.name}: unknown type {f.ty}")
        for f in m.fields:
            f.repeated = f.label == "repeated"
            f.packable = f.repeated and f.kind in ("var", "i32", "i64")


def short(full, names):
    """The name in Clever and C: without the package, dots as underscores."""
    return names[full]


def layout(m):
    """Word offsets in the record. Presence bits first, then fields in declaration order."""
    w = 0
    opt = [f for f in m.fields if f.label == "optional" and f.kind != "msg"]
    m.hasw = (len(opt) + 63) // 64
    for i, f in enumerate(opt):
        f.has = i
    for f in m.fields:
        if f not in opt:
            f.has = None
    w = m.hasw
    seen = {}
    for f in m.fields:
        if f.oneof:
            if f.oneof not in seen:
                seen[f.oneof] = w
                w += 2
            f.casew, f.off = seen[f.oneof], seen[f.oneof] + 1
        else:
            f.off = w
            w += 2 if f.repeated else 1
    m.words = max(w, 1)
    m.oneof_words = seen


def varint(n):
    o = b""
    while n > 127:
        o += bytes([n & 127 | 128])
        n >>= 7
    return o + bytes([n])


def tag_const(num, wt):
    t = varint(num << 3 | wt)
    return f"0x{int.from_bytes(t, 'little'):X}u64, {len(t)}u64"


def rec(f, k=0):
    o = f.off + k
    return f"rec + {o}u64" if o else "rec"


def conv_dec(f, v):
    return {"raw": v, "int32": f"{v} & 0xFFFF_FFFFu64", "uint32": f"{v} & 0xFFFF_FFFFu64",
            "sint32": f"unzigzag32({v}.truncU32()).toU64()", "sint64": f"unzigzag64({v})",
            "bool": f"if ({v} != 0u64) {{ 1u64 }} else {{ 0u64 }}"}[f.conv]


def conv_enc(f, v):
    return {"raw": v, "int32": f"sext32({v})", "uint32": f"{v} & 0xFFFF_FFFFu64",
            "sint32": f"zigzag32({v}.truncU32()).toU64()", "sint64": f"zigzag64({v})",
            "bool": f"(if ({v} != 0u64) {{ 1u64 }} else {{ 0u64 }})"}[f.conv]


PACKERS = {"raw": "packU64", "int32": "packU32", "uint32": "packU32", "sint32": "packS32",
           "sint64": "packS64", "bool": "packBool"}


def setter(m, f, v):
    """Statements that store the scalar or span `v` of field `f`, singular."""
    out = [f"a[{rec(f)}] = {v}"]
    if f.oneof:
        out.append(f"a[rec + {f.casew}u64] = {f.num}u64")
    if f.has is not None:
        h = f"rec + {f.has // 64}u64" if f.has // 64 else "rec"
        out.append(f"a[{h}] = a[{h}] | {1 << (f.has % 64)}u64")
    return out


def dec_arms(m, names, messages):
    """The arms of a message's `when (tag)`: (tag, field, statements). They read `vp` (the
    value's position) and, for wire types 0 and 2, `n` (the varint there: the value or the
    length) and `q` (the position after it), with `np` the position after the field; the others
    set `np`. They may move `top`."""
    out = []
    for f in sorted(m.fields, key=lambda f: f.num):
        arms = []
        if f.kind == "msg":
            T = names[f.target]
            N = messages[f.target].words
            s = ["if (depth == 0u64) { return err(E_DEPTH, p) }"]
            alloc = [f"if (top > a.len || a.len - top < {N}u64) {{ return err(E_ARENA, p) }}",
                     f"for (i in 0u64 until {N}u64) {{ a[top + i] = 0u64 }}"]
            if f.repeated:
                s += ["val r = top"] + alloc + [f"top = arrPush(a, {rec(f)}, r, top + {N}u64, p)",
                                                "if (isError(top)) { return top }"]
            elif f.oneof:
                s += [f"var r = if (a[rec + {f.casew}u64] == {f.num}u64) {{ a[{rec(f)}] }} else {{ 0u64 }}",
                      "if (r == 0u64) {"] + ["  " + x for x in alloc] + \
                     ["  r = top", f"  top = top + {N}u64", f"  a[{rec(f)}] = r", f"  a[rec + {f.casew}u64] = {f.num}u64", "}"]
            else:
                s += [f"var r = a[{rec(f)}]", "if (r == 0u64) {"] + ["  " + x for x in alloc] + \
                     ["  r = top", f"  top = top + {N}u64", f"  a[{rec(f)}] = r", "}"]
            s += [f"top = dec_{T}(b, a, q, np, r, top, depth - 1u64)", "if (isError(top)) { return top }"]
            arms.append((2, s))
        elif f.kind == "len":
            s = []
            if f.conv == "string":
                s.append("if (!strOk(b, q, n)) { return err(E_UTF8, p) }")
            if f.repeated:
                s += [f"top = arrPush(a, {rec(f)}, q | (n << 32), top, p)", "if (isError(top)) { return top }"]
            else:
                s += setter(m, f, "q | (n << 32)")
            arms.append((2, s))
        else:
            if f.kind == "var":
                rd = []
                val, nx = conv_dec(f, "n"), ""
            elif f.kind == "i64":
                rd, val, nx = [], "ld64(b, vp)", "np = vp + 8u64"
            else:
                rd, val, nx = [], "lo32(ld64(b, vp))", "np = vp + 4u64"
            if f.repeated:
                st = [f"top = arrPush(a, {rec(f)}, {val}, top, p)", "if (isError(top)) { return top }"]
            else:
                st = setter(m, f, val)
            arms.append((WT[f.kind], rd + st + ([nx] if nx else [])))
            if f.packable:
                fn = PACKERS[f.conv] if f.kind == "var" else {"i64": "packI64", "i32": "packI32"}[f.kind]
                arms.append((2, [f"top = {fn}(b, a, {rec(f)}, q, n, top)",
                                 "if (isError(top)) { return top }"]))
        out += [(f.num << 3 | wt, f, s) for wt, s in arms]
    return out


def flat_entry(f):
    """The word of field `f` in its message's table (src/wire.clvr, F_*), or None: the singular
    varint, string and bytes fields without presence whose tag is one byte. They differ only in
    where the value goes and how it is converted, so they share two arms instead of a jump each
    (which optional fields are there is what a branch predictor cannot know)."""
    if f.repeated or f.oneof or f.has is not None or f.num > 15 or f.off > 0xFFFF:
        return None
    if f.kind == "var":
        return f.off | 1 << 16 | {"raw": 0, "uint32": 1 << 19, "int32": 1 << 19, "sint64": 1 << 20,
                                  "sint32": 1 << 19 | 1 << 20, "bool": 1 << 21}[f.conv]
    if f.kind == "len":
        return f.off | 1 << 17 | (1 << 18 if f.conv == "string" else 0)
    return None


FLAT = 4                # a message of fewer such fields than FLAT has an arm for each
WIDE, GROUP = 24, 14    # a message of more arms than WIDE has its scalar arms in functions of GROUP


def gen_dec(m, names, messages):
    M = names[m.full]
    L = []
    p = L.append
    guard = f"if (b.len > MAX_LEN || end > b.len || a.len > MAX_LEN || a.len < {m.words}u64 || rec > a.len - {m.words}u64)"

    def when(arms, indent, other):
        p(f"{indent}when (tag) {{")
        for tag, f, s in arms:
            p(f"{indent}  {tag}u64 -> {{ // {f.name}")
            for x in s:
                p(f"{indent}    {x}")
            p(f"{indent}  }}")
        p(f"{indent}  else -> {{")
        for x in other:
            p(f"{indent}    {x}")
        p(f"{indent}  }}")
        p(f"{indent}}}")

    arms = dec_arms(m, names, messages)
    flat = {f.num << 3 | WT[f.kind]: flat_entry(f) for f in m.fields if flat_entry(f) is not None}
    if len(flat) < FLAT or len(arms) > WIDE:
        flat = {}
    if flat:
        arms = [x for x in arms if x[0] not in flat]
        p(f"const FLAT_{M}: Array<U32, 128> = [")
        for i in range(0, 128, 8):
            p("  " + ", ".join(str(flat.get(t, 0)) for t in range(i, i + 8)) + ("," if i < 120 else "]"))
    skip = ["if (!tagOk(tag)) { return err(E_TAG, p) }",
            "if ((tag & 5u64) != 0u64) {",
            "  np = skipField(b, vp, end, tag, depth)",
            "  if (isError(np)) { return np }",
            "}"]
    if len(arms) > WIDE:
        rest = [x for x in arms if x[1].kind != "msg"]
        arms = [x for x in arms if x[1].kind == "msg"]
        groups = [rest[i:i + GROUP] for i in range(0, len(rest), GROUP)]
        for k, g in enumerate(groups):
            # the result: the position after the field and the arena's top, or an error and 0
            p(f"fun dec_{M}_{k}(b: &Bytes, a: &mut Slice<U64>, p: U64, vp: U64, n: U64, q: U64, np0: U64, end: U64, rec: U64, top0: U64, tag: U64, depth: U64): (U64, U64) {{")
            p(f"  {guard} {{ return (err(E_ARENA, p), 0u64) }}")
            p("  if (vp > end || q > end) { return (err(E_TRUNCATED, p), 0u64) }")
            p("  var top = top0")
            p("  var np = np0")
            fix = lambda s: [re.sub(r"return ((?:err\(E_\w+, p\))|top|np) \}", r"return (\1, 0u64) }", x) for x in s]
            when([(t, f, fix(s)) for t, f, s in g], "  ", fix(skip))
            p("  (np, top)")
            p("}")
        chain = []
        for k, g in enumerate(groups):
            call = [f"val (x, t) = dec_{M}_{k}(b, a, p, vp, n, q, np, end, rec, top, tag, depth)", "np = x", "top = t"]
            if k + 1 < len(groups):
                chain += [f"{'} else ' if k else ''}if (tag <= {g[-1][0]}u64) {{"] + ["  " + x for x in call]
            else:
                chain += (["} else {"] if k else ["{"]) + ["  " + x for x in call] + ["}"]
        skip = chain + ["if (isError(np)) { return np }"]
    p(f"fun dec_{M}(b: &Bytes, a: &mut Slice<U64>, p0: U64, end: U64, rec: U64, top0: U64, depth: U64): U64")
    if recursive(m.full, messages):
        p("  decreases (depth)")
    p("{")
    p(f"  {guard} {{ return err(E_ARENA, p0) }}")
    p("  var p = p0")
    p("  var top = top0")
    p("  while (p < end) decreases (end - p) {")
    p("    val w = ld64(b, p)")
    p("    val t1 = w & 0xFFu64")
    p("    val tag = if (t1 < 128u64) { t1 } else { tagVal(w) }")
    p("    val tl = if (t1 < 128u64) { 1u64 } else { tagLen(w) }")
    p("    if (tl == 0u64) { return err(E_TAG, p) }")
    p("    val vp = p + (tl & 7u64)")
    p("    var n = 0u64")
    p("    var q = vp")
    p("    var np = 0u64")
    p("    if ((tag & 5u64) == 0u64) {")
    p("      // wire type 0 or 2: a varint, of a length that fits")
    p("      val (x, e) = rdVar(b, vp, w >> ((tl << 3) & 63u64))")
    p("      if (e == 0u64) { return err(E_VARINT, p) }")
    p("      if (e > end) { return err(E_TRUNCATED, p) }")
    p("      n = x")
    p("      q = e")
    p("      if ((tag & 2u64) != 0u64) {")
    p("        if (e -% vp > MAX_LEN_BYTES) { return err(E_VARINT, p) }")
    p("        if (x > end - e) { return err(E_TRUNCATED, p) }")
    p("        np = e + x")
    p("      } else { np = e }")
    p("    }")
    if flat:
        p(f"    val f = if (tag < 128u64) {{ FLAT_{M}[tag].toU64() }} else {{ 0u64 }}")
        p("    val s = f & 0xFFFFu64")
        p(f"    if (s >= {m.words}u64) {{ return err(E_RECORD, p) }}")
        p("    if ((f & F_VAR) != 0u64) {")
        p("      a[rec + s] = flatVal(n, f)")
        p("    } else if ((f & F_LEN) != 0u64) {")
        p("      if ((f & F_UTF8) != 0u64 && !strOk(b, q, n)) { return err(E_UTF8, p) }")
        p("      a[rec + s] = q | (n << 32)")
        p("    } else {")
        when(arms, "      ", skip)
        p("    }")
    else:
        when(arms, "    ", skip)
    p("    if (np <= p) { return err(E_VARINT, p) }")
    p("    if (np > end) { return err(E_TRUNCATED, p) }")
    p("    p = np")
    p("  }")
    p("  top")
    p("}")
    return "\n".join(L)


def enc_one(f, names, v, indent):
    """Statements that write one occurrence of `f` with element word `v` before `o`."""
    tg = None
    if f.kind == "msg":
        T = names[f.target]
        out = ["val e = o", f"o = enc_{T}(dst, b, a, {v}, o, depth - 1u64)",
               "if (isError(o) || o > e) { return outErr(o) }",
               f"o = putTagVar(dst, o, {tag_const(f.num, 2)}, e - o)"]
        out = ["if (depth == 0u64) { return err(E_DEPTH, 0u64) }"] + out
    elif f.kind == "len":
        out = [f"val s = {v}"]
        if f.conv == "string":
            out.append("if (!strOk(b, s & 0xFFFF_FFFFu64, s >> 32)) { return err(E_UTF8, 0u64) }")
        out += ["o = putSpan(dst, b, o, s)",
                f"o = putTagVar(dst, o, {tag_const(f.num, 2)}, s >> 32)"]
    elif f.kind == "var":
        out = [f"o = putTagVar(dst, o, {tag_const(f.num, 0)}, {conv_enc(f, v)})"]
    elif f.kind == "i64":
        out = [f"o = put64(dst, o, {v})", f"o = putTag(dst, o, {tag_const(f.num, 1)})"]
    else:
        out = [f"o = put32(dst, o, {v})", f"o = putTag(dst, o, {tag_const(f.num, 5)})"]
    return [indent + x for x in out]


def gen_enc(m, names, messages):
    M = names[m.full]
    L = []
    p = L.append
    order = sorted(m.fields, key=lambda f: -f.num)
    opt = lambda f: f.kind == "var" and not f.repeated and not f.oneof and f.has is None
    # `var`s that are left out when 0 are written or not without a branch (src/wire.clvr)
    put = lambda f: f"  o = putOptVar(dst, o, {tag_const(f.num, 0)}, {conv_enc(f, f'a[{rec(f)}]')})"
    runs = {}
    if len(m.fields) > WIDE:
        # runs of them in functions of their own, as in gen_dec (one alone has an `if`: Clever
        # would inline a function that small, and the fact engine would not finish)
        k = 0
        while k < len(order):
            e = k
            while e < len(order) and e - k < GROUP and opt(order[e]):
                e += 1
            if e - k > 1:
                runs[k] = e
                p(f"fun enc_{M}_{len(runs) - 1}(dst: &mut Bytes, a: &Slice<U64>, rec: U64, o0: U64): U64 {{")
                p(f"  if (a.len > MAX_LEN || a.len < {m.words}u64 || rec > a.len - {m.words}u64) {{ return err(E_RECORD, 0u64) }}")
                p("  var o = o0")
                for f in order[k:e]:
                    p(f"  // {f.name} = {f.num}")
                    p(put(f))
                p("  o")
                p("}")
            k = max(e, k + 1)
    p(f"fun enc_{M}(dst: &mut Bytes, b: &Bytes, a: &Slice<U64>, rec: U64, o0: U64, depth: U64): U64")
    if recursive(m.full, messages):
        p("  decreases (depth)")
    p("{")
    p(f"  if (a.len > MAX_LEN || a.len < {m.words}u64 || rec > a.len - {m.words}u64) {{ return err(E_RECORD, 0u64) }}")
    p("  var o = o0")
    done = 0
    for k, f in enumerate(order):
        if k in runs:
            p(f"  o = enc_{M}_{list(runs).index(k)}(dst, a, rec, o)")
            done = runs[k]
        if k < done:
            continue
        w = f"a[{rec(f)}]"
        p(f"  // {f.name} = {f.num}")
        if f.repeated:
            p("  {")
            p(f"    val n = {w} & 0xFFFF_FFFFu64")
            p(f"    val d = a[{rec(f, 1)}]")
            p("    if (n != 0u64) {")
            p("      if (d > a.len || n > a.len - d) { return err(E_RECORD, 0u64) }")
            if f.packable and f.packed:
                p("      val e = o")
                p("      for (k in 0u64 until n) {")
                p("        val x = a[d + (n - 1u64 - k)]")
                if f.kind == "var":
                    p(f"        o = putVar(dst, o, {conv_enc(f, 'x')})")
                else:
                    p(f"        o = {'put64' if f.kind == 'i64' else 'put32'}(dst, o, x)")
                p("        if (isError(o)) { return o }")
                p("      }")
                p("      if (o > e) { return outErr(o) }")
                p(f"      o = putTagVar(dst, o, {tag_const(f.num, 2)}, e - o)")
            else:
                p("      for (k in 0u64 until n) {")
                p("        val x = a[d + (n - 1u64 - k)]")
                L.extend(enc_one(f, names, "x", "        "))
                p("        if (isError(o)) { return o }")
                p("      }")
            p("    }")
            p("  }")
        else:
            if f.oneof:
                cond = f"a[rec + {f.casew}u64] == {f.num}u64"
            elif f.has is not None:
                h = f"a[rec + {f.has // 64}u64]" if f.has // 64 else "a[rec]"
                cond = f"({h} & {1 << (f.has % 64)}u64) != 0u64"
            elif f.kind == "len":
                cond = f"({w} >> 32) != 0u64"
            elif f.conv in ("int32", "uint32", "sint32") or f.kind == "i32":
                cond = f"({w} & 0xFFFF_FFFFu64) != 0u64"
            else:
                cond = f"{w} != 0u64"
            if opt(f) and len(m.fields) <= WIDE:
                p(put(f))
                continue
            p(f"  if ({cond}) {{")
            L.extend(enc_one(f, names, w, "    "))
            p("  }")
    p("  o")
    p("}")
    return "\n".join(L)


def reach(root, messages):
    seen, todo = set(), [root]
    while todo:
        n = todo.pop()
        if n in seen:
            continue
        seen.add(n)
        todo += [f.target for f in messages[n].fields if f.kind == "msg"]
    return seen


def recursive(full, messages):
    return any(full in reach(f.target, messages) for f in messages[full].fields if f.kind == "msg")


def bound_words(root, messages):
    """Arena words per input byte, at most: a submessage (2 bytes at least) takes its record
    and 8 words of its parent's pointer array; any other element at most 8 words a byte."""
    big = max((messages[n].words for n in reach(root, messages) if n != root or
               any(f.target == root for k in reach(root, messages) for f in messages[k].fields if f.kind == "msg")),
              default=0)
    return max(8, (big + 8 + 1) // 2 + 1)


def gen_exports(m, names, messages):
    M, w = names[m.full], m.words
    return f"""@noabort(strict)
export fun clever_proto_decode_{M}(src: &Bytes, arena: &mut Slice<U64>): U64 {{
  if (src.len > MAX_LEN || arena.len > MAX_LEN) {{ return err(E_TOO_LARGE, 0u64) }}
  if (arena.len < {w + 1}u64) {{ return err(E_ARENA, 0u64) }}
  for (i in 0u64 until {w + 1}u64) {{ arena[i] = 0u64 }}
  dec_{M}(src, arena, 0u64, src.len, 1u64, {w + 1}u64, MAX_DEPTH)
}}

@noabort(strict)
export fun clever_proto_encode_{M}(dst: &mut Bytes, text: &Bytes, arena: &Slice<U64>, root: U64): U64 {{
  if (text.len > MAX_LEN || arena.len > MAX_LEN || dst.len > MAX_LEN) {{ return err(E_TOO_LARGE, 0u64) }}
  enc_{M}(dst, text, arena, root, dst.len, MAX_DEPTH)
}}

@noabort(strict)
export fun clever_proto_arena_bound_{M}(n: U64): U64 =
  if (n > MAX_LEN) {{ err(E_TOO_LARGE, 0u64) }} else {{ n * {bound_words(m.full, messages)}u64 + {w + 1 + 8}u64 }}
"""


def gen_header(messages, enums, names, roots, files):
    L = ["/* Generated by tools/protoc_clever.py. Do not edit.",
         " * Sources: " + ", ".join(files),
         " *",
         " * Word offsets of the records of a decoded message (docs/DESIGN.md). A message is a record:",
         " * `CP_M_WORDS` consecutive arena words from its index. Field words:",
         " *   integers, bool, enum: the value (32-bit types: the low 32 bits); float/double: the bits",
         " *   string/bytes: offset | length << 32, a span of the input",
         " *   message: the arena index of its record, 0 when absent",
         " *   repeated: two words, count | capacity << 32 and the arena index of the elements",
         " *   oneof: two words, the field number that is set (0: none) and its value",
         " *   optional scalars: CP_M_HAS_f is the presence bit in word CP_M_HAS_f_WORD */",
         "#pragma once", "#include <stdint.h>", "",
         "static inline uint64_t cp_span(uint32_t off, uint32_t len) { return (uint64_t)off | (uint64_t)len << 32; }",
         "static inline uint32_t cp_off(uint64_t span) { return (uint32_t)span; }",
         "static inline uint32_t cp_len(uint64_t span) { return (uint32_t)(span >> 32); }",
         "static inline uint32_t cp_count(uint64_t header) { return (uint32_t)header; }", ""]
    for full, vals in enums.items():
        E = "_".join(full.split(".")[2:]) or full.split(".")[-1]
        for n, v in vals:
            L.append(f"#define CP_{n} ({v})")
    L.append("")
    for full, m in messages.items():
        M = names[full]
        L.append(f"/* {full} */")
        L.append(f"#define CP_{M}_WORDS {m.words}")
        for f in m.fields:
            L.append(f"#define CP_{M}_{f.name} {f.off} /* {f.label + ' ' if f.label else ''}{f.ty} = {f.num} */")
            if f.has is not None:
                L.append(f"#define CP_{M}_HAS_{f.name}_WORD {f.has // 64}")
                L.append(f"#define CP_{M}_HAS_{f.name} (UINT64_C(1) << {f.has % 64})")
        for o, w in m.oneof_words.items():
            L.append(f"#define CP_{M}_{o}_case {w}")
        L.append("")
    return "\n".join(L)


def build(files):
    messages, enums = {}, {}
    for path in files:
        Parser(path, messages, enums).parse()
    resolve(messages, enums)
    names, used = {}, {}
    for full in messages:
        # the package is dropped; nested names are joined
        parts = full.split(".")
        k = next(i for i, x in enumerate(parts) if x[:1].isupper())
        n = "_".join(parts[k:])
        if n in used:
            raise ProtoError(f"{full} and {used[n]} have the same name without their packages")
        names[full], used[n] = n, full
    for m in messages.values():
        layout(m)
    return messages, enums, names


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("files", nargs="+")
    ap.add_argument("--clv")
    ap.add_argument("--entry", help="the package's entry file: --entry-base and the exports")
    ap.add_argument("--entry-base")
    ap.add_argument("--header")
    ap.add_argument("--table", help="field offsets as X-macro lines (what tests/c/fields.h reads)")
    ap.add_argument("--json")
    ap.add_argument("--package", default="proto")
    ap.add_argument("--roots")
    args = ap.parse_args()
    try:
        messages, enums, names = build(args.files)
        roots = list(messages.values())
        if args.roots:
            by = {n: f for f, n in names.items()}
            for r in args.roots.split(","):
                if r not in by:
                    raise ProtoError(f"--roots: no message {r}")
            roots = [messages[by[r]] for r in args.roots.split(",")]
    except (ProtoError, OSError) as e:
        print(f"protoc_clever: {e}", file=sys.stderr)
        return 1
    need = set()
    for r in roots:
        need |= reach(r.full, messages)
    if args.clv:
        out = [f"package {args.package}\n",
               "// Generated by tools/protoc_clever.py from " + ", ".join(args.files) + ". Do not edit.\n"]
        for full, m in messages.items():
            if full in need:
                out += [f"// ---- {full}: {m.words} words\n", gen_dec(m, names, messages) + "\n", gen_enc(m, names, messages) + "\n"]
        open(args.clv, "w").write("\n".join(out))
    if args.entry:
        base = open(args.entry_base).read() if args.entry_base else f"package {args.package}\n"
        out = [base, "// ---- generated by tools/protoc_clever.py: the messages\n"]
        out += [gen_exports(m, names, messages) for m in roots]
        open(args.entry, "w").write("\n".join(out))
    if args.header:
        open(args.header, "w").write(gen_header(messages, enums, names, roots, args.files) + "\n")
    if args.table:
        # X(message's full name, field number, word offset, case word + 1 or 0, presence bit + 1 or 0)
        L = ["/* Generated by tools/protoc_clever.py. Do not edit. */"]
        for full, m in messages.items():
            L += [f'X("{full}", {f.num}, {f.off}, {f.casew + 1 if f.oneof else 0}, {f.has + 1 if f.has is not None else 0})' for f in m.fields]
        open(args.table, "w").write("\n".join(L) + "\n")
    if args.json:
        json.dump({"messages": {names[k]: {"words": m.words, "hasw": m.hasw, "fields": [
            {"name": f.name, "num": f.num, "kind": f.kind, "conv": f.conv, "ty": f.ty, "repeated": f.repeated,
             "packed": f.packed, "oneof": f.oneof, "optional": f.label == "optional", "has": f.has,
             "target": names.get(f.target), "off": f.off, "casew": getattr(f, "casew", None)} for f in m.fields]}
            for k, m in messages.items()}}, open(args.json, "w"), indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
