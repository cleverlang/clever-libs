#!/usr/bin/env python3
"""Why does Clever reject the inputs only it rejects?

    python3 -I tests/triage.py FUZZDIR

tests/c/dfuzz.c saves every mutant that libzstd decodes and Clever rejects as
FUZZDIR/disagree-*-stricter.zst. This builds an instrumented copy of the decoder (in
out/triage-build/) in which every `zerr(ERR_CORRUPTION)` returns its own error code and the
literals section passes the Huffman decoder's code through, decodes each such mutant, and
maps the code back to the check that fired. Each must be one of the RFC 8878 rules below,
which Clever enforces exactly; any other check, or a mutant Clever now accepts, fails.
"""
import glob
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "out", "triage-build")
CLEVER = os.path.join(ROOT, "tools", "clever.sh")
INC = os.environ.get("ZSTD_INC", "/opt/homebrew/include")
LIB = os.environ.get("ZSTD_LIB", "/opt/homebrew/lib")

# (file, the check's source text, the rule): the checks a valid frame never fails and
# that only make Clever stricter than a decoder that does not enforce the rule
ALLOWED = [
    ("huffman.clvr", "if (!bitDone(start, cons, ptr)) { return zerr(ERR_CORRUPTION) }",
     "§4.2.2: a Huffman stream must be consumed exactly"),
    ("huffman.clvr", "if (cons > 64u64) { return zerr(ERR_CORRUPTION) }",
     "§4.2.2: a Huffman stream read past its start"),
    ("frame.clvr", "if (btype != 2u64 && bsize > blockMax) { return (zerr(ERR_CORRUPTION), 0u64) }",
     "§3.1.1.2.4: Block_Maximum_Size bounds a raw or RLE block"),
    ("frame.clvr", "if (n > blockMax) { return (zerr(ERR_CORRUPTION), 0u64) }",
     "§3.1.1.2.4: Block_Maximum_Size bounds a compressed block's content"),
    ("sequences.clvr", "if (!bitDone(start, c5, p5)) { return zerr(ERR_CORRUPTION) }",
     "§3.1.1.3.2.1.2: the sequence bitstream must be entirely consumed"),
    ("sequences.clvr", "if (cons > 64u64) { return zerr(ERR_CORRUPTION) }",
     "§3.1.1.3.2.1.2: the sequence bitstream read past its start"),
]

DRIVER = r"""
#define ZSTD_STATIC_LINKING_ONLY
#include <stdio.h>
#include <stdlib.h>
#include <zstd.h>
#include "zstd_clever.h"
static unsigned char src[1 << 24], dst[1 << 25], ws[1 << 20];
int main(int argc, char **argv) {
  for (int a = 1; a < argc; a++) {
    FILE *f = fopen(argv[a], "rb");
    size_t n = fread(src, 1, sizeof src, f);
    fclose(f);
    size_t r = ZSTD_decompress(dst, sizeof dst, src, n);
    unsigned long long c = clever_zstd_decompress_ws(dst, sizeof dst, src, n, ws, sizeof ws);
    printf("%s %d %llu\n", argv[a], ZSTD_isError(r) ? 1 : 0, clever_zstd_is_error(c) ? clever_zstd_error_code(c) : 0ull);
  }
  return 0;
}
"""


def instrument():
    shutil.rmtree(OUT, ignore_errors=True)
    shutil.copytree(os.path.join(ROOT, "src"), os.path.join(OUT, "src"))
    shutil.copy(os.path.join(ROOT, "clever.toml"), OUT)
    codes, code = {}, 121          # above libzstd's codes; is_error treats them as values,
    for p in sorted(glob.glob(os.path.join(OUT, "src", "*.clvr"))):
        lines = open(p).read().split("\n")
        for i, line in enumerate(lines):
            if "zerr(ERR_CORRUPTION)" not in line:
                continue
            text = line.strip()
            # the literals section's remap of the Huffman decoder's error: pass it through
            if os.path.basename(p) == "literals.clvr" and text.startswith("if (isError(r))"):
                lines[i] = line.replace("(zerr(ERR_CORRUPTION), 0u64)", "(r, 0u64)")
                continue
            while "zerr(ERR_CORRUPTION)" in lines[i]:
                lines[i] = lines[i].replace("zerr(ERR_CORRUPTION)", f"zerr({code}u64)", 1)
                codes[code] = (os.path.basename(p), i + 1, text)
                code += 1
        open(p, "w").write("\n".join(lines))
    # instrumented codes run past ERR_MAX_CODE: make every one of them an error
    p = os.path.join(OUT, "src", "errors.clvr")
    s = open(p).read().replace("const ERR_MAX_CODE: U64 = 120u64", f"const ERR_MAX_CODE: U64 = {code + 1}u64")
    open(p, "w").write(s)
    return codes


def main():
    fuzzdir = sys.argv[1]
    cases = sorted(glob.glob(os.path.join(fuzzdir, "disagree-*-stricter.zst")))
    if not cases:
        print("triage: no stricter cases")
        return 0
    codes = instrument()
    env = dict(os.environ, CLEVER_TV="strict")
    subprocess.run([CLEVER, "c", os.path.join(OUT, "src", "zstd.clvr"), "-o", os.path.join(OUT, "zstd.c")], check=True, env=env)
    subprocess.run([CLEVER, "header", os.path.join(OUT, "src", "zstd.clvr"), "-o", os.path.join(OUT, "zstd_clever.h")], check=True, env=env)
    with open(os.path.join(OUT, "drv.c"), "w") as f:
        f.write(DRIVER)
    exe = os.path.join(OUT, "drv")
    subprocess.run(["clang", "-O1", "-w", "-I", OUT, "-I", INC, os.path.join(OUT, "drv.c"), os.path.join(OUT, "zstd.c"),
                    "-L", LIB, "-lzstd", "-o", exe], check=True)
    out = subprocess.run([exe] + cases, capture_output=True, text=True, check=True).stdout
    tally, bad = {}, 0
    allowed = {(f, t): rule for f, t, rule in ALLOWED}
    for line in out.split("\n"):
        if not line:
            continue
        path, ref_err, code = line.rsplit(" ", 2)
        code = int(code)
        if ref_err == "1" or code == 0:
            why = "libzstd rejects at a large capacity" if ref_err == "1" else "Clever accepts now"
            tally[why] = tally.get(why, 0) + 1
            if code == 0 and ref_err == "0":
                bad += 1
            continue
        f, ln, text = codes.get(code, ("?", 0, f"error code {code}"))
        rule = allowed.get((f, text))
        key = f"{f}:{ln} {rule}" if rule else f"NOT ALLOWED {f}:{ln} {text}"
        tally[key] = tally.get(key, 0) + 1
        if not rule:
            bad += 1
    for k, n in sorted(tally.items(), key=lambda x: -x[1]):
        print(f"{n:6d}  {k}")
    print(f"triage: {len(cases)} stricter cases, {bad} outside the RFC rules above")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
