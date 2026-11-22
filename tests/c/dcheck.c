/* Differential decoder check: every FILE.zst named on the command line is decompressed by
 * libzstd (ZSTD_decompress) and by Clever (clever_zstd_decompress_ws, then the allocating
 * clever_zstd_decompress), each into a buffer of exactly the size libzstd produced
 * (dst exactly as large as the content; more room when libzstd fails), malloc'd so that
 * ASan sees every byte past the end. The verdicts must agree: both fail, or both succeed
 * with identical bytes. Prints one line per disagreement, then a summary; exit 1 if any.
 *
 * With -e DIR, DIR/NAME.zst.out (written by tests/corpus.py from the input, not by any
 * decoder) is the content NAME.zst must decode to, and both decoders are held to it.
 * -v lists the files both reject.
 *
 *   dcheck [-q] [-v] [-e DIR] FILE.zst...
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ZSTD_STATIC_LINKING_ONLY
#include <zstd.h>
#include "zstd_clever.h"

static uint8_t *slurp(const char *path, size_t *n) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long len = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t *b = malloc(len > 0 ? (size_t)len : 1);
  if (len > 0 && fread(b, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(b); return NULL; }
  fclose(f);
  *n = (size_t)len;
  return b;
}

int main(int argc, char **argv) {
  int quiet = 0, verbose = 0, bad = 0, files = 0, ok = 0, errs = 0;
  const char *edir = NULL;
  uint64_t wsz = clever_zstd_dctx_size();
  uint8_t *ws = malloc(wsz);
  for (int a = 1; a < argc; a++) {
    if (!strcmp(argv[a], "-q")) { quiet = 1; continue; }
    if (!strcmp(argv[a], "-v")) { verbose = 1; continue; }
    if (!strcmp(argv[a], "-e") && a + 1 < argc) { edir = argv[++a]; continue; }
    size_t n;
    uint8_t *src = slurp(argv[a], &n);
    if (!src) { printf("cannot read %s\n", argv[a]); bad++; continue; }
    files++;
    /* the capacity: the expected content's size (exact), else what the headers declare */
    uint8_t *want = NULL;
    size_t en = 0;
    if (edir) {
      const char *base = strrchr(argv[a], '/');
      base = base ? base + 1 : argv[a];
      char path[4096];
      snprintf(path, sizeof path, "%s/%s.out", edir, base);
      want = slurp(path, &en);
      if (!want) { printf("no expected content %s\n", path); bad++; free(src); continue; }
    }
    unsigned long long fcs = ZSTD_findDecompressedSize(src, n);
    size_t cap = want ? en : (fcs < (1ull << 31)) ? (size_t)fcs : (size_t)1 << 26;
    uint8_t *ref = malloc(cap ? cap : 1);
    size_t r = ZSTD_decompress(ref, cap, src, n);
    size_t exact = ZSTD_isError(r) ? cap : r;
    for (int pass = 0; pass < 3; pass++) {
      /* pass 2: one byte short of the content, which must fail on both */
      size_t room = pass == 2 ? exact - 1 : exact;
      if (pass == 2 && (ZSTD_isError(r) || exact == 0)) break;
      uint8_t *out = malloc(room ? room : 1);
      uint64_t c = pass == 1 ? clever_zstd_decompress(out, room, src, n)
                             : clever_zstd_decompress_ws(out, room, src, n, ws, wsz);
      int refErr = pass == 2 ? 1 : ZSTD_isError(r), cErr = clever_zstd_is_error(c);
      if (pass == 2) {
        size_t r2 = ZSTD_decompress(out, room, src, n);
        if (!ZSTD_isError(r2) || !cErr) {
          printf("DIFF %s (one byte short): libzstd %s, clever %s\n", argv[a],
                 ZSTD_isError(r2) ? ZSTD_getErrorName(r2) : "ok", cErr ? ZSTD_getErrorName((size_t)c) : "ok");
          bad++;
        }
      } else if (refErr != cErr || (!refErr && (c != r || memcmp(out, ref, r) != 0))) {
        printf("DIFF %s (%s): libzstd %s, clever %s\n", argv[a], pass ? "alloc" : "ws",
               refErr ? ZSTD_getErrorName(r) : "ok", cErr ? ZSTD_getErrorName((size_t)c) : "ok");
        bad++;
      } else if (!quiet && pass == 0 && refErr && ZSTD_getErrorCode(r) != (ZSTD_ErrorCode)clever_zstd_error_code(c)) {
        printf("note %s: both fail, libzstd \"%s\", clever \"%s\"\n", argv[a], ZSTD_getErrorName(r),
               ZSTD_getErrorName((size_t)c));
      }
      free(out);
    }
    if (want && (ZSTD_isError(r) || r != en || memcmp(ref, want, en) != 0)) {
      printf("EXPECT %s: libzstd's output is not the expected content\n", argv[a]); bad++;
    }
    free(want);
    if (verbose && ZSTD_isError(r)) printf("rejected %s: %s\n", argv[a], ZSTD_getErrorName(r));
    if (ZSTD_isError(r)) errs++; else ok++;
    free(ref);
    free(src);
  }
  printf("%d files: %d decoded, %d rejected by both; %d disagreements\n", files, ok, errs, bad);
  free(ws);
  return bad != 0;
}
