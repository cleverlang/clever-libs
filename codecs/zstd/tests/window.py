#!/usr/bin/env python3
"""Does the encoder keep every offset within the frame's window?

    python3 -I tests/window.py RAWDIR [--src DIR]

A frame with a window descriptor promises that no offset exceeds Window_Size (RFC 8878
§3.1.1.1.2), and a decoder that keeps only that much history depends on it; a one-shot
decoder (libzstd's or Clever's) holds the whole output and does not notice. This builds an
instrumented copy of the package (in out/window-build/) whose decoder rejects any offset
above the frame's Window_Size with window_too_large, then compresses inputs larger than
the windows of the levels below with the copy's encoder (the sources' encoder, unchanged)
and decodes them with that decoder. Inputs: every file of RAWDIR and their concatenation
(long-range repeats past every window up to 4 MiB). --src checks another copy of the
package (e.g. one with a change reverted, to see this test fail).
"""
import glob
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "out", "window-build")
CLEVER = os.path.join(ROOT, "tools", "clever.sh")
INC = os.environ.get("ZSTD_INC", "/opt/homebrew/include")
LIB = os.environ.get("ZSTD_LIB", "/opt/homebrew/lib")
LEVELS = [1, 2, 3, 5, 9, 19]  # windows 2^19, 2^20, 2^21, 2^21, 2^22, 2^22

DRIVER = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "zstd_clever.h"
int main(int argc, char **argv) {
  int bad = 0, frames = 0;
  uint64_t dsz = clever_zstd_dctx_size();
  uint8_t *dws = malloc(dsz);
  for (int a = 2; a < argc; a++) {
    FILE *f = fopen(argv[a], "rb");
    fseek(f, 0, SEEK_END);
    size_t n = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *src = malloc(n + 1), *back = malloc(n + 1);
    if (fread(src, 1, n, f) != n) return 2;
    fclose(f);
    uint64_t bound = clever_zstd_compress_bound(n);
    uint8_t *z = malloc(bound);
    for (char *t = strtok(strdup(argv[1]), ","); t; t = strtok(NULL, ",")) {
      int lv = atoi(t);
      uint64_t c = clever_zstd_compress(z, bound, src, n, lv);
      uint64_t d = clever_zstd_is_error(c) ? c : clever_zstd_decompress_ws(back, n, z, c, dws, dsz);
      frames++;
      if (clever_zstd_is_error(d) || d != n || memcmp(back, src, n)) {
        printf("FAIL %s level %d: %s\n", argv[a], lv,
               clever_zstd_is_error(d) && clever_zstd_error_code(d) == 16 ? "an offset beyond the window" : "does not decode");
        bad++;
      }
    }
    free(src); free(back); free(z);
  }
  printf("window: %d frames, %d with an offset beyond Window_Size or not decoding\n", frames, bad);
  return bad != 0;
}
"""


def instrument(src, dst):
    shutil.rmtree(dst, ignore_errors=True)
    shutil.copytree(src, dst)
    p = os.path.join(dst, "frame.clvr")
    s = open(p).read()
    a = "  var ip = at + hs\n"
    assert s.count(a) == 1, "frame.clvr: the frame's start is not where the instrumentation expects it"
    s = s.replace(a, "  stSet(ws, 120u64, window)\n  var ip = at + hs\n")
    open(p, "w").write(s)
    p = os.path.join(dst, "sequences.clvr")
    s = open(p).read()
    a = "  val opl = op + ll\n  if (off == 0u64) { return zerr(ERR_CORRUPTION) }\n"
    assert s.count(a) == 1, "sequences.clvr: the offset check is not where the instrumentation expects it"
    s = s.replace(a, a + "  if (off > stGet(ws, 120u64)) { return zerr(ERR_WINDOW_TOO_LARGE) }\n")
    a = "    val opl = op + ll\n"
    assert s.count(a) == 1, "sequences.clvr: expected fast path"
    s = s.replace(a, a + "    if (off > stGet(ws, 120u64)) { return (zerr(ERR_WINDOW_TOO_LARGE), 0u64, 0u64) }\n")
    open(p, "w").write(s)


def main(argv):
    raw = argv[1]
    src = argv[argv.index("--src") + 1] if "--src" in argv else os.path.join(ROOT, "src")
    pkg = os.path.join(OUT, "src")
    instrument(src, pkg)
    shutil.copy(os.path.join(ROOT, "clever.toml"), OUT)
    env = dict(os.environ, CLEVER_TV=os.environ.get("CLEVER_TV", "strict"))
    subprocess.run([CLEVER, "c", os.path.join(pkg, "zstd.clvr"), "-o", os.path.join(OUT, "zstd.c")], check=True, env=env,
                   stdout=subprocess.DEVNULL)
    subprocess.run([CLEVER, "header", os.path.join(pkg, "zstd.clvr"), "-o", os.path.join(OUT, "zstd_clever.h")], check=True,
                   env=env)
    open(os.path.join(OUT, "driver.c"), "w").write(DRIVER)
    exe = os.path.join(OUT, "window")
    subprocess.run(["clang", "-O2", "-w", "-I", OUT, os.path.join(OUT, "driver.c"), os.path.join(OUT, "zstd.c"), "-o", exe],
                   check=True)
    files = sorted(glob.glob(os.path.join(raw, "*")))
    cat = os.path.join(OUT, "all-inputs")
    with open(cat, "wb") as f:
        for p in files:
            f.write(open(p, "rb").read())
    big = [p for p in files if os.path.getsize(p) > (1 << 19)] + [cat]
    r = subprocess.run([exe, ",".join(map(str, LEVELS))] + big, capture_output=True, text=True)
    sys.stdout.write(r.stdout)
    return r.returncode


if __name__ == "__main__":
    sys.exit(main(sys.argv))
