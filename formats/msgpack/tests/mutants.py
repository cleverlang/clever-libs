#!/usr/bin/env python3
"""Planted bugs: each mutant changes one place of the sources, is compiled by `clever c`, and
must be caught by tests/vectors.py or else tests/difftest.py. (The laws are not consulted: this
measures the tests.) A mutant that does not apply or does not compile is an error.

    python tests/mutants.py [--only NAME,NAME] [--jobs 4]
"""
import argparse
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "out", "mut")
EXT = "dylib" if sys.platform == "darwin" else "so"

M = [  # name, file, old (exactly once, or with its context), new
    ("uint8-bound", "wire", "if (v < 128u64) { 0u64 } else if (v <= 0xFFu64) { 1u64 }", "if (v < 128u64) { 0u64 } else if (v <= 0xFEu64) { 1u64 }"),
    ("uint16-marker", "wire", "else if (v <= 0xFFFFu64) { 0xCDu64 }\n  else if", "else if (v <= 0xFFFFu64) { 0xCEu64 }\n  else if"),
    ("fixneg-bound", "wire", "else if (b >= 0xFFFF_FFFF_FFFF_FFE0u64) { 0u64 }", "else if (b >= 0xFFFF_FFFF_FFFF_FFE1u64) { 0u64 }"),
    ("int16-marker", "wire", "else if (b >= 0xFFFF_FFFF_FFFF_8000u64) { 0xD1u64 }", "else if (b >= 0xFFFF_FFFF_FFFF_8000u64) { 0xD2u64 }"),
    ("sign-extend", "wire", "v | 0xFFFF_FFFF_FFFF_0000u64", "v | 0xFFFF_FFFF_0000_0000u64"),
    ("int-kind", "wire", "if (markerKind(m) == K_INT && value < 0x8000_0000_0000_0000u64) { K_UINT } else", "if (false) { K_UINT } else"),
    ("fixstr-bound", "wire", "strExtra(n: U64): U64 = if (n < 32u64)", "strExtra(n: U64): U64 = if (n < 31u64)"),
    ("bin16-bound", "wire", "binExtra(n: U64): U64 = if (n <= 0xFFu64)", "binExtra(n: U64): U64 = if (n <= 0x100u64)"),
    ("seq-bound", "wire", "seqExtra(n: U64): U64 = if (n < 16u64)", "seqExtra(n: U64): U64 = if (n < 15u64)"),
    ("map-marker", "wire", "else if (n <= 0xFFFFu64) { 0xDEu64 } else { 0xDFu64 }", "else if (n <= 0xFFFFu64) { 0xDCu64 } else { 0xDFu64 }"),
    ("fixext16", "wire", "|| n == 8u64 || n == 16u64", "|| n == 8u64"),
    ("ts-34-bits", "wire", "if ((sec >> 34) != 0u64) { 12u64 }", "if ((sec >> 33) != 0u64) { 12u64 }"),
    ("ts32-nanos", "wire", "else if (nsec == 0u64 && sec <= MAX_U32) { 4u64 }", "else if (sec <= MAX_U32) { 4u64 }"),
    ("ts64-pack", "wire", "(nsec << 34) | (sec & 0x3_FFFF_FFFFu64)", "(nsec << 33) | (sec & 0x3_FFFF_FFFFu64)"),
    ("nanos-limit", "wire", "MAX_NANOS: U64 = 999_999_999u64", "MAX_NANOS: U64 = 1_000_000_000u64"),
    ("ext8-length", "wire", "isLong(m)) { entry(LEN_C, LEN_D, m) }", "isLong(m) && m != 0xC7u64) { entry(LEN_C, LEN_D, m) }"),
    ("advance-limit", "wire", "else if (pay > (MAX_LEN -% p) -% h) { err(E_TOO_LARGE, p) }", "else if (false) { err(E_TOO_LARGE, p) }"),
    ("advance-end", "wire", "else if (p > end || h > end -% p) { err(E_TRUNCATED, p) }\n  else if (pay > (end -% p) -% h)", "else if (p > end || h > end -% p) { err(E_TRUNCATED, p) }\n  else if (pay > (end -% p))"),
    ("fixmap-range", "decode", "if (m <= 0x8Fu64) { K_MAP }", "if (m <= 0x8Eu64) { K_MAP }"),
    ("fixstr-mask", "decode", "val n = m & 31u64", "val n = m & 15u64"),
    ("fixcount-mask", "decode", "m & 15u64, 0u64, 0u64)", "m & 7u64, 0u64, 0u64)"),
    ("fixneg-fast", "decode", "m | 0xFFFF_FFFF_FFFF_FF00u64", "m"),
    ("number-width", "decode", "getBe(src, p +% 1u64, w))", "getBe(src, p +% 1u64, w +% 1u64))"),
    ("table-kind", "wire", "B888_2201u64", "B887_2201u64"),
    ("table-len", "wire", "inline fun lenBytes(m: U64): U64 = if (isLong(m)) { entry(LEN_C, LEN_D, m) }", "inline fun lenBytes(m: U64): U64 = if (isLong(m)) { entry(LEN_D, LEN_C, m) }"),
    ("table-val", "wire", "fun valBytes(m: U64): U64 = if (isLong(m)) { entry(VAL_C, VAL_D, m) }", "fun valBytes(m: U64): U64 = if (isLong(m)) { entry(VAL_D, VAL_C, m) }"),
    ("num-sign", "wire", "if (m >= 0xD0u64) { signExtend", "if (m >= 0xD1u64) { signExtend"),
    ("num-kind", "wire", "if (m <= 0xCBu64) { m -% 0xC5u64 }", "if (m <= 0xCBu64) { m -% 0xC4u64 }"),
    ("nil-fast", "decode", "if (m == 0xC0u64) { K_NIL } else { K_BOOL }", "if (m == 0xC2u64) { K_NIL } else { K_BOOL }"),
    ("str-fit", "decode", "if (n >= end - p) { return", "if (n > end - p) { return"),
    ("num-fit", "decode", "if (w >= end - p) { return", "if (w > end - p) { return"),
    ("num-next", "decode", "return (p +% 1u64 +% w,", "return (p +% w,"),
    ("short-marker", "decode", "if (m <= 0xC3u64 && m != 0xC1u64)", "if (m <= 0xC3u64)"),
    ("short-token", "decode", "  tok[2u64] = off\n  tok[3u64] = ty\n  r\n}\n\nfun getNil", "  tok[2u64] = ty\n  tok[3u64] = ty\n  r\n}\n\nfun getNil"),
    ("num-int-kind", "wire", "else if (m <= 0xCFu64 || value < 0x8000_0000_0000_0000u64)", "else if (m <= 0xCFu64)"),
    ("uint-fixint", "decode", "      out[0u64] = m\n", "      out[0u64] = m & 63u64\n"),
    ("uint-signed", "decode", "if (!signed || v < ERR_BIT) {", "if (true) {"),
    ("uint-family", "decode", "if (k < 4u64) {", "if (k < 5u64) {"),
    ("uint-fit", "decode", "if (w < end - pos) {", "if (w <= end - pos) {"),
    ("uint-next", "decode", "return pos +% 1u64 +% w\n", "return pos +% w\n"),
    ("span-utf8", "decode", "n < end - pos && utf8Ok(src, pos +% 1u64, n)", "n < end - pos"),
    ("span-fit", "decode", "n < end - pos && utf8Ok", "n <= end - pos && utf8Ok"),
    ("span-range", "decode", "if (n < 32u64 && n < end", "if (n < 33u64 && n < end"),
    ("span-next", "decode", "out[1u64] = n\n      return pos +% 1u64 +% n", "out[1u64] = n\n      return pos +% n"),
    ("ascii-tail", "utf8", "  !hi7(or64(b, last))\n", "  true\n"),
    ("ascii-step", "utf8", "o = o +% 64u64", "o = o +% 128u64"),
    ("be-load", "decode", "join4(b[p], b[p + 1u64], b[p + 2u64], b[p + 3u64]) }", "join4(b[p], b[p + 1u64], b[p + 3u64], b[p + 2u64]) }"),
    ("be-store", "encode", "out[p + 6u64] = beByte(v, 8u64, 6u64)", "out[p + 6u64] = beByte(v, 8u64, 7u64)"),
    ("scalar-atomic", "encode", ["  if (!room(out, off, n)) { return err(E_OUTPUT, off) }\n", "if (p >= out.len || extra >= out.len - p) { return false }"],
     ["", "if (p >= out.len) { return false }"]),
    ("scalar-room", "encode", "  if (!room(out, off, n)) { return err(E_OUTPUT, off) }\n", ""),
    ("blob-atomic", "encode", "  if (!room(out, off, total)) { return err(E_OUTPUT, off) }\n  if (!putHead(out, off, marker", "  if (!putHead(out, off, marker"),
    ("ext-atomic", "encode", "val total = sizeOf(extra, n) +% 1u64\n  if (!room(out, off, total)) { return err(E_OUTPUT, off) }", "val total = sizeOf(extra, n) +% 1u64"),
    ("put-utf8", "encode", "  if (!utf8Ok(s, 0u64, n)) { return err(E_UTF8, off) }\n", ""),
    ("put-nanos", "encode", "  if (nsec > MAX_NANOS) { return err(E_TIMESTAMP, off) }\n", ""),
    ("put-length", "encode", "fun putArray(out: &mut Bytes, off: U64, n: U64): U64 {\n  if (out.len > MAX_LEN) { return err(E_TOO_LARGE, off) }\n  if (n > MAX_U32)", "fun putArray(out: &mut Bytes, off: U64, n: U64): U64 {\n  if (out.len > MAX_LEN) { return err(E_TOO_LARGE, off) }\n  if (n > MAX_U32 +% 1u64)"),
    ("range-signed", "decode", "  if (signed && kind == K_UINT && value >= ERR_BIT) { return err(E_RANGE, pos) }\n", ""),
    ("range-unsigned", "decode", "  if (!signed && kind == K_INT) { return err(E_RANGE, pos) }\n", ""),
    ("word-type", "decode", "  if (kind != want) { return err(E_TYPE, pos) }\n  if (out.len < 1u64)", "  if (out.len < 1u64)"),
    ("get-utf8", "decode", "  if (want == K_STR && !utf8Ok(src, off, value)) { return err(E_UTF8, pos) }\n", ""),
    ("ts-type", "decode", "if (kind != K_EXT || ty != TS_TYPE)", "if (kind != K_EXT)"),
    ("ts-read-nanos", "decode", "(nsec <= MAX_NANOS, sec, nsec)", "(true, sec, nsec)"),
    ("field-min", "decode", "    v = (v << 8) | b\n", "    v = v << 8\n"),
    ("pos-limit", "decode", "val code = if (p >= MAX_LEN) { E_TOO_LARGE } else { E_TRUNCATED }", "val code = E_TRUNCATED"),
    ("walk-utf8", "skip", "if (utf8 && kind == K_STR && !utf8Ok(src, off, value))", "if (false)"),
    ("walk-ts", "skip", "if (!ok) { return err(E_TIMESTAMP, p) }", ""),
    ("depth-off-by-one", "skip", "if (d >= maxDepth || d >= STACK) { return err(E_DEPTH, p) }\n      if", "if (d > maxDepth || d >= STACK) { return err(E_DEPTH, p) }\n      if"),
    ("count-off-by-one", "skip", "if (value > maxCount) { return err(E_COUNT, p) }", "if (value >= maxCount) { return err(E_COUNT, p) }"),
    ("map-entries", "skip", "inner = if (kind == K_MAP) { (value & MAX_U32) << 1 }", "inner = if (kind == K_MAP) { value & MAX_U32 }"),
    ("pop-once", "skip", "while (left == 0u64 && d > 0u64) decreases (d) {", "if (left == 0u64 && d > 0u64) {"),
    ("stack-restore", "skip", "rem[d & 127u64] = left\n", "rem[d & 127u64] = left +% 1u64\n"),
    ("due-limit", "skip", "    if (np +% due > MAX_LEN) { return err(E_TOO_LARGE, p) }\n", ""),
    ("due-count", "skip", "    due = due -% 1u64\n", ""),
    ("cut-depth", "skip", "    if (d >= maxDepth || d >= STACK) { return err(E_DEPTH, p) }\n    val n", "    val n"),
    ("cut-count", "skip", "    if (n > maxCount) { return err(E_COUNT, p) }\n", ""),
    ("cut-due", "skip", "+% (due -% 1u64) > MAX_LEN", "> MAX_LEN"),
    ("trailing", "skip", "if ((flags & F_NO_TRAILING) != 0u64 && r != src.len)", "if (false)"),
    ("flags", "skip", "if (flags > (F_NO_TRAILING | F_NO_UTF8))", "if (flags > 7u64)"),
    ("utf8-table", "utf8", "230, 174, 186, 186", "230, 174, 186, 190"),
]

EQUIVALENT = {"span-fit": "utf8Ok refuses a span that does not fit, and the general path then answers",
              "scalar-room": "putHead makes the same room check before its first write",
              "int-kind": "only 0xd0 .. 0xd3 are of kind INT; the general path sees one only when it is cut short, "
              "and fails before this line; laws fast_number_value and int*_any_form fail under it"}


def sh(cmd, **k):
    try:
        return subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, timeout=900, **k)
    except subprocess.TimeoutExpired:  # a mutant that loops is caught
        return subprocess.CompletedProcess(cmd, 124, "", "time limit")


def one(m):
    name, stem, old, new = m
    d = os.path.join(OUT, name)
    shutil.copytree(os.path.join(ROOT, "src"), os.path.join(d, "src"))
    shutil.copy(os.path.join(ROOT, "clever.toml"), d)
    path = os.path.join(d, "src", stem + ".clvr")
    text = open(path).read()
    for o, w in zip(old, new) if isinstance(old, list) else [(old, new)]:
        if text.count(o) != 1:
            return name, None, f"the pattern occurs {text.count(o)} times: {o!r}"
        text = text.replace(o, w)
    open(path, "w").write(text)
    c, lib = os.path.join(d, "msgpack.c"), os.path.join(d, "libmsgpack." + EXT)
    r = sh(["clever", "c", os.path.join(d, "src", "api.clvr"), "-o", c], env=dict(os.environ, CLEVER_TV="strict"))
    if r.returncode or not os.path.exists(c):
        return name, None, "clever c: " + (r.stdout + r.stderr)[-500:]
    r = sh(["clang", "-std=c11", "-O1", "-shared", "-fPIC", c, "-o", lib])
    if r.returncode:
        return name, None, "clang: " + r.stderr[-500:]
    env = dict(os.environ, MSGPACK_LIB=lib)
    for by, cmd in (("vectors", ["tests/vectors.py"]), ("difftest", ["tests/difftest.py", "--n", "1000", "--seed", "1"])):
        r = sh([sys.executable, *cmd], env=env)
        if r.returncode:
            why = (r.stderr.strip().splitlines() or r.stdout.strip().splitlines() or [f"exit {r.returncode}"])[-1]
            return name, by, why[:120]
    return name, "SURVIVED", ""


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--only")
    a.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 4) - 2))
    args = a.parse_args()
    ms = [m for m in M if not args.only or m[0] in args.only.split(",")]
    shutil.rmtree(OUT, ignore_errors=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(one, ms))
    bad = 0
    for name, by, why in results:
        if name in EQUIVALENT:
            # a mutant that changes no behaviour must survive: if it is caught, the note is wrong
            bad += by != "SURVIVED"
            why = "equivalent: " + EQUIVALENT[name]
        elif by is None or by == "SURVIVED":
            bad += 1
        print(f"  {name:18} {by or 'BROKEN':8} {why}")
    killed = sum(by not in (None, "SURVIVED") for _, by, _ in results)
    expected = len(results) - sum(name in EQUIVALENT for name, _, _ in results)
    print(f"mutants: {killed} of {expected} caught, {len(results) - expected} equivalent")
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
