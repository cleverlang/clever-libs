#!/usr/bin/env python3
"""Planted bugs: each mutant changes one place of the Clever sources (or of the schema
compiler's output), is compiled, and must be caught by the vectors or the differential test.
    tests/mutants.py [--only NAME] [--n 4000]"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
OUT = os.path.join(ROOT, "out", "mut")
ALL = "ALL:"   # every occurrence
M = [  # name, file, old, new (the first occurrence; or a list of edits)
    ("varint-mask", "varint.clvr", "compact7(lo & (stop ^ (stop -% 1u64)))", "compact7(lo & (stop -% 1u64) >> 1)"),
    ("varint-no-mask", "varint.clvr", "compact7(lo & (stop ^ (stop -% 1u64)))", "compact7(lo)"),
    ("varint-tenth-byte", "varint.clvr", "((hi >> 8) & 1u64) << 63", "0u64"),
    ("varint-11-bytes", "varint.clvr", "else if ((hi & 0x8000u64) == 0u64) { 10u64 } else { 0u64 }", "else { 10u64 }"),
    ("varint-size", "varint.clvr", "(640u64 -%", "(639u64 -%"),
    ("varint-hi", "varint.clvr", "((v >> 56) & 0x7Fu64) | 0x180u64", "((v >> 56) & 0x7Fu64) | 0x80u64"),
    ("zigzag32", "varint.clvr", "(u >> 1) ^ (0u32 -% (u & 1u32))", "(u >> 1) ^ (0u32 -% (u >> 31))"),
    ("zigzag64", "varint.clvr", "(x << 1) ^ (0u64 -% (x >> 63))", "(x << 1)"),
    ("sext32", "varint.clvr", "| (0u64 -% ((x >> 31) & 1u64)) << 32", "| 0u64"),
    ("tag-field-0", "varint.clvr", "&& tag >= 8u64 ", ""),
    ("tag-wire-6", "varint.clvr", "(tag & 7u64) < 6u64", "(tag & 7u64) < 7u64"),
    ("tag-six-bytes", "varint.clvr", "if (n > 5u64 ||", "if (n > 6u64 ||"),
    # both guards: either one alone rejects what the other does
    ("tag-wide", "varint.clvr", ["tag <= 0xFFFF_FFFFu64 && ", "|| (n == 5u64 && ((lo >> 32) & 0xF0u64) != 0u64)"], ["", ""]),
    ("utf8-table", "utf8.clvr", "230, 174, 186, 186", "230, 174, 186, 190"),
    ("utf8-table2", "utf8.clvr", "203, 203, 219, 203, 203)", "203, 203, 203, 203, 203)"),
    ("utf8-tail", "utf8.clvr", "  if (hi7(x | prev)) { bad = bad | klErrors(x, prev) }\n  !any", "  !any"),
    ("utf8-prev", "utf8.clvr", "    prev = x\n", ""),
    ("utf8-short", "utf8.clvr", "(64u64 -% (n << 3)) & 63u64)) & CONT8", "(56u64 -% (n << 3)) & 63u64)) & CONT8"),
    ("group-field", "wire.clvr", "if (open[d].toU64() != tagField(tag)) { return err(E_GROUP, p) }", ""),
    ("group-depth", "wire.clvr", "if (d >= depth || d >= 127u64)", "if (d > depth || d >= 127u64)"),
    ("skip-len", "wire.clvr", "if (n > end - np) { return err(E_TRUNCATED, p) }\n    return np + n", "return if (n > end - np) { end } else { np + n }"),
    ("len-5-bytes", "wire.clvr", "MAX_LEN_BYTES: U64 = 5u64", "MAX_LEN_BYTES: U64 = 6u64"),
    ("arr-copy", "wire.clvr", "for (i in 0u64 until n) {\n    if (d + i < a.len) { a[top + i] = a[d + i] }", "for (i in 1u64 until n) {\n    if (d + i < a.len) { a[top + i] = a[d + i] }"),
    ("arr-in-place", "wire.clvr", "if (d + cap == top) {", "if (d + cap <= top) {"),
    ("packed-partial", "wire.clvr", "if ((n & 7u64) != 0u64) { return err(E_PACKED, p) }", ""),
    ("packed-end", "wire.clvr", "if (q != end) { return err(E_TRUNCATED, p) }", ""),
    ("packed-block", "wire.clvr", "m = m & (m -% 1u64)", "m = m ^ (m >> 63)"),
    ("packed-run", "wire.clvr", "if (m == 0xFFFF_FFFF_FFFF_FFFFu64 && s == blk)", "if (m == 0xFFFF_FFFF_FFFF_FFFFu64)"),
    ("packed-long", "wire.clvr", "if (l > 10u64) { return (i, err(E_VARINT, s)) }", "if (l > 11u64) { return (i, err(E_VARINT, s)) }"),
    ("bool-elem", "wire.clvr", "else if (v != 0u64) { 1u64 } else { 0u64 }", "else { v & 1u64 }"),
    ("put-9", "wire.clvr", "dst[o - 1u64] = hi.truncU8()", "dst[o - 1u64] = 0u8"),
    ("span-16", "wire.clvr", "if (n <= 16u64 && b.len", "if (n <= 17u64 && b.len"),
    ("slack", "wire.clvr", "if (o > dst.len || dst.len > MAX_LEN || o < SLACK) { return outErr(o) }\n  if (tl", "if (o > dst.len || dst.len > MAX_LEN || o < SLACK) { return o }\n  if (tl"),
    ("merge-sub", "schemas.clvr", "var r = a[rec + 17u64]", "var r = 0u64"),
    ("depth-limit", "errors.clvr", "MAX_DEPTH: U64 = 100u64", "MAX_DEPTH: U64 = 101u64"),
    ("sub-end", "schemas.clvr", ALL + "    if (np > end) { return err(E_TRUNCATED, p) }\n", ""),
    ("oneof-case", "schemas.clvr", "a[rec + 77u64] = 113u64", "a[rec + 77u64] = 111u64"),
    ("presence-bit", "schemas.clvr", "a[rec] = a[rec] | 2u64", "a[rec] = a[rec] | 4u64"),
]


def sh(cmd, **k):
    return subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, **k)


def main():
    only = sys.argv[sys.argv.index("--only") + 1] if "--only" in sys.argv else None
    n = sys.argv[sys.argv.index("--n") + 1] if "--n" in sys.argv else "4000"
    os.makedirs(os.path.join(OUT, "src"), exist_ok=True)
    flags = sh(["pkg-config", "--cflags", "protobuf"]).stdout.split()
    inc = ["-Iout", "-Iout/gen", "-Idist", "-Itests/ref", "-Itests/c"]
    r = sh(["clang++", "-std=c++17", "-O1", *inc, *flags, "-c", "tests/c/driver.cpp", "-o", "out/mut/driver.o"])
    if r.returncode:
        sys.exit(r.stderr)
    libs = open(os.path.join(ROOT, "out/ref/LIBS")).read().split()
    killed, alive = 0, []
    env = dict(os.environ, CLEVER_TV="off")
    for name, file, old, new in M:
        if only and name != only:
            continue
        for f in os.listdir(os.path.join(ROOT, "src")):
            text = open(os.path.join(ROOT, "src", f)).read()
            if f == file:
                for o, w in zip(*((old, new) if isinstance(old, list) else ([old], [new]))):
                    every, o = o.startswith(ALL), o.removeprefix(ALL)
                    if o not in text:
                        sys.exit(f"mutant {name}: {file} no longer holds {o!r}")
                    text = text.replace(o, w, -1 if every else 1)
            open(os.path.join(OUT, "src", f), "w").write(text)
        r = sh(["tools/clever.sh", "c", "out/mut/src/api.clvr", "-o", "out/mut/cp.c"], env=env)
        if r.returncode:
            sys.exit(f"mutant {name}: does not compile\n{r.stdout[-800:]}{r.stderr[-800:]}")
        r = sh(["clang", "-std=c11", "-O1", "-w", "-c", "out/mut/cp.c", "-o", "out/mut/cp.o"])
        r = r if r.returncode else sh(["clang++", "out/mut/driver.o", "out/mut/cp.o", "out/test/glue.o", *libs, "-o", "out/mut/driver"])
        if r.returncode:
            sys.exit(f"mutant {name}: {r.stderr[-800:]}")
        if file == "utf8.clvr":
            sh(["clang", "-O2", "-Idist", "tests/c/utf8.c", "out/mut/cp.o", "-o", "out/mut/utf8"])
        by = None
        for what, cmd in (("vectors", ["python3", "-I", "tests/vectors.py", "--driver", "out/mut/driver"]),
                          ("utf8", ["out/mut/utf8"]), ("difftest", ["python3", "-I", "tests/difftest.py", "--n", n, "--seed", "77", "--driver", "out/mut/driver"])):
            if what == "utf8" and file != "utf8.clvr":
                continue
            try:
                if sh(cmd, timeout=300).returncode:
                    by = what
                    break
            except subprocess.TimeoutExpired:
                by = what + " (hang)"
                break
        print(f"{'killed by ' + by if by else 'ALIVE':20} {name}", flush=True)
        if by:
            killed += 1
        else:
            alive.append(name)
    print(f"mutants: {killed} killed, {len(alive)} alive {alive}")
    sys.exit(1 if alive else 0)


if __name__ == "__main__":
    main()
