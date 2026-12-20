#!/usr/bin/env python3
"""Differential testing of clever-json: generated and corpus inputs through Clever's C (and
its ASan/UBSan build), the independent model (tests/model.py), simdjson, yyjson,
serde_json and sonic-rs.

  tests/difftest.py [--n N] [--seed S] [--san] [--refs] [--wasm MODS] [--keep DIR]

Checks, per input:
  * Clever's parse (canonical tokens), validate verdict and minify output equal the model's,
    exactly (the model is RFC 8259 + docs/DESIGN.md's policy; it shares nothing with Clever)
  * with --refs: each reference library's canonical output equals the model's, or the
    difference is one of the documented classes below (a library's own documented limit or
    representation), each counted. Anything else is not explained: if CLEVER_DIFF_QUARANTINE
    is set, the input is saved there, and the run fails.

Documented classes, each the library's own stated behavior (the line that states it):
  simdjson-bigint    simdjson rejects an integer beyond 64 bits: BIGINT_ERROR, "The integer
                     value exceeds 64 bits" (include/simdjson/error.h)
  simdjson-bom       the DOM parser skips a UTF-8 BOM: "If there is a UTF-8 BOM, the parser
                     skips it" (include/simdjson/dom/parser.h); clever-json rejects it
  simdjson-depth     simdjson's max_depth, DEFAULT_MAX_DEPTH = 1024 (include/simdjson/base.h),
                     counts the innermost value as a level (1024 arrays around a scalar are
                     rejected, around an empty array accepted; the same for objects)
  yyjson-depth       yyjson reads with fixed-size stack memory and no nesting limit
                     (doc/API.md, "Stack Memory Usage"); clever-json stops at 1024
  serde-depth        serde_json's recursion limit, remaining_depth 128 (src/de.rs; lifted
                     only by disable_recursion_limit and the unbounded_depth feature)
  serde-negzero      serde_json reads the integer `-0` as the double -0.0: "Convert into a
                     float if we underflow, or on `-0`" (src/de.rs, parse_number)
  sonic-depth        sonic-rs's recursion limit, MAX_ALLOWED_DEPTH = u8::MAX (src/parser.rs)
Other explanations, if any, are loaded at run time from outside the repository.
"""
import argparse
import hashlib
import importlib.util
import os
import random
import struct
import subprocess
import sys
import time
from fractions import Fraction

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import model  # noqa: E402

sys.setrecursionlimit(20000)
if hasattr(sys, "set_int_max_str_digits"):
    sys.set_int_max_str_digits(0)
HOOKS_PATH = os.environ.get("CLEVER_DIFF_HOOKS", "")
QUARANTINE_DIR = os.environ.get("CLEVER_DIFF_QUARANTINE", "")


# ---- generation ---------------------------------------------------------------------------

class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)

    def ws(self):
        r = self.r
        k = r.random()
        if k < 0.6:
            return ""
        if k < 0.9:
            return " " * r.randint(1, 3)
        return "".join(r.choice(" \t\n\r") for _ in range(r.randint(1, 12)))

    def string_body(self):
        r = self.r
        out = []
        for _ in range(r.choice([0, 1, 3, 8, 20, 40, 90])):
            k = r.random()
            if k < 0.55:
                out.append(r.choice("abcdefghijklmnopqrstuvwxyzABCDEFXYZ0123456789 _-.,:;[]{}~/"))
            elif k < 0.65:
                out.append("\\" + r.choice('"\\/bfnrt'))
            elif k < 0.72:
                out.append("\\u%04x" % r.choice([0, 0x1F, 0x20, 0x41, 0x7F, 0x80, 0x7FF, 0x800,
                                                 0xFFFF, 0xFFFD, 0xE000, r.randint(0, 0xD7FF)]))
            elif k < 0.78:
                hi, lo = r.randint(0xD800, 0xDBFF), r.randint(0xDC00, 0xDFFF)
                out.append("\\u%04X\\u%04x" % (hi, lo))
            elif k < 0.80:
                # lone and broken surrogates (rejected)
                out.append(r.choice(["\\ud800", "\\udc00", "\\uDBFF\\u0041", "\\uD800\\uD800",
                                     "\\uDC00\\uD800", "\\uD834"]))
            elif k < 0.90:
                out.append(r.choice(["é", "ß", "€", "中文", "😀", " ", "﻿", "𝄞"]))
            elif k < 0.92:
                out.append(r.choice(["\\x", "\\u12", "\\u12G4", "\\", "\x01", "\x1f", "\t"]))
            else:
                out.append('"' if r.random() < 0.02 else "z")
        return "".join(out)

    def number(self):
        r = self.r
        k = r.random()
        if k < 0.25:
            return str(r.randint(-10**6, 10**6))
        if k < 0.35:
            return str(r.choice([0, -1, 2**63 - 1, -2**63, 2**63, 2**64 - 1, 2**64, -2**63 - 1,
                                 10**19, 10**20, 12345678901234567890123, -10**30]))
        if k < 0.55:
            return repr(r.uniform(-1e6, 1e6))
        if k < 0.65:
            return repr(struct.unpack("<d", struct.pack("<Q", r.getrandbits(63)))[0]) \
                .replace("inf", "1e400").replace("nan", "0")
        if k < 0.75:
            # many digits, with and without exponent
            d = "".join(r.choice("0123456789") for _ in range(r.randint(15, 60)))
            d = d.lstrip("0") or "1"
            p = r.randint(0, len(d))
            s = d[:p] + ("." + d[p:] if p < len(d) else "")
            if s.startswith("."):
                s = "0" + s
            if r.random() < 0.5:
                s += r.choice("eE") + r.choice(["", "+", "-"]) + str(r.randint(0, 330))
            return ("-" if r.random() < 0.3 else "") + s
        if k < 0.85:
            return halfway(r)
        if k < 0.92:
            return r.choice(["1e308", "1.7976931348623157e308", "1.7976931348623158e308",
                             "1.7976931348623159e308", "2e308", "-1e309", "4.9e-324",
                             "2.4703282292062327e-324", "2.4703282292062328e-324", "1e-400",
                             "0e99999", "-0", "-0.0", "0.0e0", "1E+2", "123e-2"])
        # malformed (rejected)
        return r.choice(["01", "-", "1.", ".5", "1e", "1e+", "+1", "0x10", "1.5e3.2", "--1",
                         "Infinity", "NaN", "1_0", "١"])

    def value(self, depth):
        r = self.r
        k = r.random()
        if depth > 6 or k < 0.45:
            j = r.random()
            if j < 0.35:
                return '"' + self.string_body() + '"'
            if j < 0.75:
                return self.number()
            return r.choice(["true", "false", "null", "tru", "nul", "falsee", "True"]
                            if r.random() < 0.05 else ["true", "false", "null"])
        n = r.choice([0, 1, 2, 3, 5, 10])
        if k < 0.72:
            items = [self.ws() + self.value(depth + 1) + self.ws() for _ in range(n)]
            return "[" + ",".join(items) + (self.ws() if n == 0 else "") + "]"
        items = [self.ws() + '"' + self.string_body() + '"' + self.ws() + ":" + self.ws()
                 + self.value(depth + 1) + self.ws() for _ in range(n)]
        return "{" + ",".join(items) + (self.ws() if n == 0 else "") + "}"

    def document(self):
        return (self.ws() + self.value(0) + self.ws()).encode("utf-8", "surrogatepass")

    def mutate(self, b):
        r = self.r
        b = bytearray(b)
        for _ in range(r.randint(1, 3)):
            k = r.random()
            if not b:
                b.append(r.randrange(256))
                continue
            i = r.randrange(len(b))
            if k < 0.4:
                b[i] = r.choice([r.randrange(256), ord(r.choice('"\\{}[],: 0e.-tfnu'))])
            elif k < 0.7:
                del b[i]
            else:
                b.insert(i, r.choice([r.randrange(256), ord(r.choice('"\\{}[],: 0'))]))
        return bytes(b)


def halfway(r):
    """The exact decimal text of a halfway point between two neighbouring doubles (or one
    ulp of it away), the hardest inputs for correct rounding."""
    while True:
        x = struct.unpack("<d", struct.pack("<Q", r.getrandbits(62) | (r.random() < 0.1) * 0))[0]
        if x != 0 and x == x and abs(x) != float("inf"):
            break
    nxt = struct.unpack("<d", struct.pack("<Q", struct.unpack("<Q", struct.pack("<d", x))[0] + 1))[0]
    if nxt in (float("inf"), float("-inf")) or nxt != nxt:
        return repr(x)
    h = (Fraction(x) + Fraction(nxt)) / 2
    # h = p / 2^k exactly: its decimal expansion is finite
    num, den = h.numerator, h.denominator
    k = den.bit_length() - 1
    digits = str(num * 5 ** k)
    tweak = r.random()
    if tweak < 0.3:
        digits = str(int(digits) + 1)
    elif tweak < 0.6:
        digits = str(int(digits) - 1)
    s = digits.rjust(k + 1, "0")
    s = (s[:-k] + "." + s[-k:]) if k > 0 else s
    s = s.rstrip("0").rstrip(".") if "." in s else s
    return s


def inputs(n, seed):
    """(origin, bytes) pairs: the suite, the corpus, then generated inputs to `n` in all."""
    g = Gen(seed)
    out = []
    suite = os.path.join(HERE, "suite")
    for f in sorted(os.listdir(suite)):
        if f.endswith(".json"):
            out.append(("suite/" + f, open(os.path.join(suite, f), "rb").read()))
    ex = os.path.join(ROOT, "deps", "simdjson-data", "jsonexamples")
    corpus = []
    if os.path.isdir(ex):
        for f in sorted(os.listdir(ex)):
            p = os.path.join(ex, f)
            if f.endswith(".json") and os.path.getsize(p) < 8_000_000:
                corpus.append(("corpus/" + f, open(p, "rb").read()))
    out += corpus
    base = [b for _, b in out if len(b) < 4000][:300]
    docs = [g.document() for _ in range(200)]
    # nesting around the limits of everyone
    for d in [1, 2, 63, 64, 65, 127, 128, 129, 254, 255, 256, 1000, 1023, 1024, 1025, 1100, 3000]:
        out.append(("depth/%d" % d, b"[" * d + b"]" * d))
        out.append(("depth-obj/%d" % d, b'{"a":' * d + b"1" + b"}" * d))
        out.append(("depth-open/%d" % d, b"[" * d))
    # backslash runs, inside and outside strings, across block boundaries
    for k in range(0, 140):
        out.append(("bs/%d" % k, b'["' + b"\\" * k + b'"]'))
        out.append(("bs-tail/%d" % k, b" " * (k % 70) + b'"' + b"\\\\" * (k // 2) + b'"'))
    # every length and alignment of one document
    d0 = docs[0] + b" " + docs[1]
    for L in range(0, min(len(d0), 320)):
        out.append(("prefix/%d" % L, d0[:L]))
    for s in range(130):
        out.append(("shift/%d" % s, b" " * s + docs[2]))
    # truncations
    for d in docs[:40]:
        for L in range(0, len(d), max(1, len(d) // 25)):
            out.append(("trunc", d[:L]))
    # number arrays
    for k in range(60):
        out.append(("numbers", ("[" + ",".join(g.number() for _ in range(200)) + "]").encode()))
    # numbers whose exponent makes up for their length: more digits than any saturation
    # bound of the exponent, and halfway points carried past the 769 digits the exact path
    # compares (an exact tie, and a tie broken by a nonzero digit far out)
    for k in [30, 800, 5000, 200000, 1500000]:
        z = "0" * k
        out.append(("longnum", ("[0.%s1e%d]" % (z, k + 1)).encode()))
        out.append(("longnum", ("[1%se-%d]" % (z, k)).encode()))
        out.append(("longnum", ("[-0.%s25e%d]" % (z, k + 1)).encode()))
    for k in range(40):
        h = halfway(g.r)
        if "." not in h:
            h += ".0"
        out.append(("tie-sticky", ("[%s%s1]" % (h, "0" * g.r.choice([800, 2000, 10000]))).encode()))
        out.append(("tie-exact", ("[%s%s]" % (h, "0" * 900)).encode()))
    # RFC 6901 §5's example: keys with "/", "~", "%", "^", "|", "\\", '"', " " and ""
    out.append(("rfc6901", b'{"foo": ["bar", "baz"], "": 0, "a/b": 1, "c%d": 2, "e^f": 3, '
                b'"g|h": 4, "i\\\\j": 5, "k\\"l": 6, " ": 7, "m~n": 8, "~0~1/": 9}'))
    # random doubles by their bits, as Python's repr writes them (which is what the writer
    # must give back, the shortest digits)
    for k in range(30):
        xs = []
        while len(xs) < 1000:
            x = struct.unpack("<d", struct.pack("<Q", g.r.getrandbits(64)))[0]
            if x == x and abs(x) != float("inf"):
                xs.append(repr(x))
        out.append(("doubles", ("[" + ",".join(xs) + "]").encode()))
    i = 0
    while len(out) < n:
        k = g.r.random()
        if k < 0.45:
            out.append(("gen", g.document()))
        elif k < 0.8:
            out.append(("mut", g.mutate(g.r.choice(docs + base))))
        elif k < 0.9:
            out.append(("mut2", g.mutate(g.mutate(g.document()))))
        else:
            # the bytes of short random strings over a JSON-ish alphabet
            alpha = b'[]{}",:0123456789.eE+-tfnrulas\\ \t\n\x00\x1f\x80\xc3\xa9\xed\xa0\x80\xf0\x9f'
            out.append(("bytes", bytes(g.r.choice(alpha) for _ in range(g.r.randint(0, 40)))))
        i += 1
    return out


# ---- running ------------------------------------------------------------------------------

def batch(docs, path):
    with open(path, "wb") as f:
        for b in docs:
            f.write(struct.pack("<I", len(b)))
            f.write(b)


def run(cmd, timeout=3600):
    p = subprocess.run(cmd, capture_output=True, timeout=timeout)
    if p.returncode != 0:
        sys.stderr.write(p.stderr.decode(errors="replace")[-4000:])
        raise SystemExit("FAIL: %s exited %d" % (" ".join(cmd), p.returncode))
    return p.stdout.decode().split("\n")[:-1]


def features(b):
    """What a documented class needs to know of an input."""
    depth = cur = 0
    inside = esc = False
    for c in b:
        if inside:
            if esc:
                esc = False
            elif c == 0x5C:
                esc = True
            elif c == 0x22:
                inside = False
        elif c == 0x22:
            inside = True
        elif c in (0x5B, 0x7B):
            cur += 1
            depth = max(depth, cur)
        elif c in (0x5D, 0x7D):
            cur -= 1
    return {"depth": depth, "bom": b.startswith(b"\xef\xbb\xbf")}


def big_ints(canon_line):
    return any(t.startswith("d") for t in canon_line.split()[1:])


def explain(lib, b, want, got, feats, known):
    """The documented class of a difference between the model's line and a library's, or
    None."""
    if lib == "simdjson":
        if got == "ERR" and want.startswith("OK"):
            # an integer token beyond 64 bits: the model has a double for it
            if bigint_tokens(b):
                return "simdjson-bigint"
        if feats["bom"] and want == "ERR" and got == model.canon(b[3:]):
            return "simdjson-bom"
        if feats["depth"] >= 1024 and got == "ERR":
            return "simdjson-depth"
    if lib == "yyjson" and feats["depth"] > 1024 and want == "ERR" and got.startswith("OK"):
        return "yyjson-depth"
    if lib == "serde_json":
        if feats["depth"] >= 128 and got == "ERR":
            return "serde-depth"
        if want.startswith("OK") and got.startswith("OK") and negzero_equal(want, got):
            return "serde-negzero"
    if lib == "sonic-rs" and feats["depth"] >= 255 and got == "ERR":
        return "sonic-depth"
    for hook in known:
        c = hook(lib, b, want, got, feats)
        if c:
            return c
    return None


def bigint_tokens(b):
    """Does the text have an integer token outside [-2^63, 2^64)?"""
    import re
    try:
        s = b.decode("utf-8")
    except UnicodeDecodeError:
        return False
    for m in re.finditer(r'(?<![\w."\\])-?(?:0|[1-9][0-9]*)(?![0-9.eE])', s):
        v = int(m.group(0))
        if not -(1 << 63) <= v < (1 << 64):
            return True
    return False


def negzero_equal(want, got):
    w, g = want.split(), got.split()
    if len(w) != len(g):
        return False
    return all(a == c or (a == "i0" and c == "d8000000000000000") for a, c in zip(w, g))


def load_known():
    """Optional external divergence hooks configured via CLEVER_DIFF_HOOKS."""
    p = os.path.expanduser(HOOKS_PATH) if HOOKS_PATH else ""
    if not p or not os.path.exists(p):
        return []
    spec = importlib.util.spec_from_file_location("diff_known_hooks", p)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return list(getattr(m, "HOOKS", []))


def quarantine(lib, b, want, got):
    if not QUARANTINE_DIR:
        return
    d = os.path.expanduser(QUARANTINE_DIR)
    os.makedirs(d, mode=0o700, exist_ok=True)
    h = hashlib.sha256(b).hexdigest()[:16]
    with open(os.path.join(d, "%s-%s.json" % (lib, h)), "wb") as f:
        f.write(b)
    with open(os.path.join(d, "LOG.txt"), "a") as f:
        f.write("%s %s %s\n  model: %s\n  lib:   %s\n" % (time.strftime("%F %T"), lib, h,
                                                         want[:300], got[:300]))


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--n", type=int, default=20000)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--san", action="store_true", help="also through the ASan/UBSan build")
    ap.add_argument("--refs", action="store_true", help="against the four reference libraries")
    ap.add_argument("--wasm", default="", help="comma-separated wasm modules to run too")
    ap.add_argument("--out", default=os.path.join(ROOT, "out", "diff"))
    a = ap.parse_args(argv)
    os.makedirs(a.out, exist_ok=True)
    t0 = time.time()
    items = inputs(a.n, a.seed)
    docs = [b for _, b in items]
    bp = os.path.join(a.out, "batch.bin")
    batch(docs, bp)
    want = [model.canon(b) for b in docs]
    wmin = [model.minify(b) for b in docs]
    print("   %d inputs (%d valid by the model), seed %d, %.1fs to generate"
          % (len(docs), sum(w.startswith("OK") for w in want), a.seed, time.time() - t0))
    cj = os.path.join(ROOT, "out", "c", "cj")
    builds = [cj] + ([cj + "-san"] if a.san else [])
    bad = 0

    def report(kind, i, got, exp):
        nonlocal bad
        bad += 1
        if bad <= 10:
            print("DIFF %s on input %d (%s, %d bytes): %r\n  clever: %s\n  model:  %s"
                  % (kind, i, items[i][0], len(docs[i]), docs[i][:120], got[:200], exp[:200]))

    for exe in builds:
        tag = os.path.basename(exe)
        bad0 = bad
        canon = run([exe, "canon", bp])
        val = run([exe, "validate", bp])
        mini = run([exe, "minify", bp])
        for i, b in enumerate(docs):
            got = canon[i] if not canon[i].startswith("ERR") else "ERR"
            if got != want[i]:
                report(tag + " parse", i, canon[i], want[i])
            vok = val[i] == "OK"
            if vok != want[i].startswith("OK"):
                report(tag + " validate", i, val[i], want[i])
            m = wmin[i]
            exp = "ERR 7" if m is None else "OK " + m.hex()
            if mini[i] != exp:
                report(tag + " minify", i, mini[i][:200], exp[:200])
        rt = run([exe, "roundtrip", bp])
        qy = run([exe, "query", bp])
        values = 0
        for i, b in enumerate(docs):
            if want[i] == "ERR":
                continue
            exp = model.write(want[i])
            if rt[i] != "OK " + exp.hex():
                report(tag + " write", i, rt[i][:200], "OK " + exp.hex()[:200])
            elif model.canon(exp) != want[i]:
                report(tag + " write reparse", i, model.canon(exp), want[i])
            if not qy[i].startswith("OK "):
                report(tag + " query", i, qy[i], "OK")
            else:
                values += int(qy[i].split()[1])
        # one string's contents and one number's text: string bodies and number tokens of
        # the generated inputs, and mutations of them
        g = Gen(a.seed + 1000)
        bodies = [g.string_body().encode("utf-8", "surrogatepass") for _ in range(4000)]
        bodies += [g.mutate(x) for x in bodies[:2000]]
        nums = [g.number().encode() for _ in range(6000)] + [halfway(g.r).encode() for _ in range(2000)]
        nums += [g.mutate(x) for x in nums[:2000]]
        up, npth = os.path.join(a.out, "unesc.bin"), os.path.join(a.out, "num.bin")
        batch(bodies, up)
        batch(nums, npth)
        ue = run([exe, "unescape", up])
        nu = run([exe, "number", npth])
        for i, x in enumerate(bodies):
            m = model.unescape(x)
            exp = "ERR" if m is None else "OK " + m.hex()
            if (ue[i] if not ue[i].startswith("ERR") else "ERR") != exp:
                bad += 1
                if bad <= 10:
                    print("DIFF %s unescape %r\n  clever: %s\n  model:  %s" % (tag, x[:80], ue[i][:120], exp[:120]))
        for i, x in enumerate(nums):
            m = model.number(x)
            exp = "ERR" if m is None else "OK " + m
            if (nu[i] if not nu[i].startswith("ERR") else "ERR") != exp:
                bad += 1
                if bad <= 10:
                    print("DIFF %s number %r\n  clever: %s\n  model:  %s" % (tag, x[:80], nu[i], exp))
        if bad > bad0:
            print("FAIL: %s: %d differences from the model" % (tag, bad - bad0))
        else:
            print("   %s: parse, validate, minify, write equal the model on all %d inputs; %d values"
                  " found back by JSON Pointer; %d string bodies, %d numbers"
                  % (tag, len(docs), values, len(bodies), len(nums)))
    for mod in [m for m in a.wasm.split(",") if m]:
        lines = run(["node", "--no-maglev", os.path.join(HERE, "wasm", "run.mjs"), mod, bp, "all"])
        tag = os.path.basename(mod)
        bad0 = bad
        for i, b in enumerate(docs):
            parts = lines[i].split("|")
            got = parts[0] if not parts[0].startswith("ERR") else "ERR"
            if got != want[i]:
                report(tag + " parse", i, parts[0], want[i])
            if (parts[1] == "OK") != want[i].startswith("OK"):
                report(tag + " validate", i, parts[1], want[i])
            if want[i] != "ERR" and parts[2] != "OK " + model.write(want[i]).hex():
                report(tag + " write", i, parts[2][:200], model.write(want[i]).hex()[:200])
        if bad > bad0:
            print("FAIL: %s: %d differences from the model" % (tag, bad - bad0))
        else:
            print("   %s: parse, validate, write equal the model on all %d inputs" % (tag, len(docs)))
    if a.refs:
        known = load_known()
        refs = os.path.join(ROOT, "out", "ref")
        outs = {
            "simdjson": run([os.path.join(refs, "refs"), "simdjson", bp]),
            "yyjson": run([os.path.join(refs, "refs"), "yyjson", bp]),
            "serde_json": run([os.path.join(refs, "rsjson-exact"), "serde_json", bp]),
            "sonic-rs": run([os.path.join(refs, "rsjson-exact"), "sonic-rs", bp]),
        }
        unexplained = 0
        for lib, lines in outs.items():
            classes = {}
            agree = 0
            for i, b in enumerate(docs):
                got = lines[i]
                if got == want[i]:
                    agree += 1
                    continue
                c = explain(lib, b, want[i], got, features(b), known)
                if c is None:
                    unexplained += 1
                    quarantine(lib, b, want[i], got)
                    c = "UNEXPLAINED"
                classes[c] = classes.get(c, 0) + 1
            print("   %-10s agrees with the model on %d of %d; documented classes: %s"
                  % (lib, agree, len(docs), ", ".join("%s %d" % kv for kv in sorted(classes.items())) or "none"))
        if unexplained:
            where = (" (saved in %s)" % QUARANTINE_DIR) if QUARANTINE_DIR else ""
            if HOOKS_PATH:
                print("FAIL: %d differences of a reference library are not explained%s" % (unexplained, where))
                bad += 1
            else:
                print("   note: %d reference-library differences unclassified (set CLEVER_DIFF_HOOKS to classify)" % unexplained)
    print("   %.1fs" % (time.time() - t0))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
