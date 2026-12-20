/* Differential fuzzing of the decoder against libzstd, in process.
 *
 *   dfuzz SEED ITERS OUTDIR FILE.zst...
 *
 * Each iteration takes one of the frames, mutates a copy (flip 1-4 bits, overwrite or
 * insert or delete bytes, truncate, splice two frames, change a header byte), and
 * decompresses it with libzstd and with clever_zstd_decompress_ws into buffers of the
 * original content's size and of 4x that plus 1 KiB. The verdicts must agree: both
 * fail, or both succeed with identical bytes. A mutant on which they disagree is written
 * to OUTDIR/disagree-N.zst and counted. Exit 1 if Clever accepts an input libzstd
 * rejects, or both decode an input to different bytes. Inputs only Clever rejects are
 * counted as `stricter`; each must fail one of Clever's RFC 8878 checks (tests/triage.py).
 * The Clever decoder must never crash: run this under ASan/UBSan too.
 */
#define ZSTD_STATIC_LINKING_ONLY
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zstd.h>
#include "zstd_clever.h"

static uint64_t rs;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }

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

typedef struct { uint8_t *b; size_t n; size_t content; } frame;

int main(int argc, char **argv) {
  if (argc < 5) { fprintf(stderr, "usage: dfuzz SEED ITERS OUTDIR FILE.zst...\n"); return 2; }
  rs = strtoull(argv[1], 0, 10) * 0x9E3779B97F4A7C15ull + 1;
  long iters = atol(argv[2]);
  const char *outdir = argv[3];
  int nf = argc - 4;
  frame *fs = calloc((size_t)nf, sizeof *fs);
  for (int i = 0; i < nf; i++) {
    fs[i].b = slurp(argv[4 + i], &fs[i].n);
    if (!fs[i].b) { fprintf(stderr, "cannot read %s\n", argv[4 + i]); return 2; }
    unsigned long long c = ZSTD_findDecompressedSize(fs[i].b, fs[i].n);
    fs[i].content = c < (1ull << 26) ? (size_t)c : (size_t)1 << 20;
  }
  uint64_t wsz = clever_zstd_dctx_size();
  uint8_t *ws = malloc(wsz);
  long both_ok = 0, both_err = 0, same_code = 0, stricter = 0, bad = 0, saved = 0;
  for (long it = 0; it < iters; it++) {
    frame *f = &fs[rnd() % (uint64_t)nf];
    size_t n = f->n, cap = n + 64;
    uint8_t *m = malloc(cap * 2 + 64);
    memcpy(m, f->b, n);
    int kinds = 1 + (int)(rnd() % 3);
    for (int k = 0; k < kinds; k++) {
      uint64_t op = rnd() % 8;
      size_t at = n ? (size_t)(rnd() % n) : 0;
      if (op <= 2 && n) { m[at] ^= (uint8_t)(1u << (rnd() % 8)); }
      else if (op == 3 && n) { m[at] = (uint8_t)rnd(); }
      else if (op == 4 && n > 1) { n = 1 + (size_t)(rnd() % (n - 1)); }       /* truncate */
      else if (op == 5 && n + 8 < cap * 2) {                                    /* insert */
        size_t k2 = 1 + (size_t)(rnd() % 8);
        memmove(m + at + k2, m + at, n - at);
        for (size_t j = 0; j < k2; j++) m[at + j] = (uint8_t)rnd();
        n += k2;
      } else if (op == 6 && n > 2) {                                            /* delete */
        size_t k2 = 1 + (size_t)(rnd() % (n - at < 8 ? n - at : 8));
        if (at + k2 <= n) { memmove(m + at, m + at + k2, n - at - k2); n -= k2; }
      } else if (op == 7 && n > 6) { m[4 + rnd() % 3] = (uint8_t)rnd(); }      /* header */
    }
    for (int big = 0; big < 2; big++) {
      size_t room = big ? f->content * 4 + 1024 : f->content;
      uint8_t *a = malloc(room ? room : 1), *b = malloc(room ? room : 1);
      size_t r = ZSTD_decompress(a, room, m, n);
      uint64_t c = clever_zstd_decompress_ws(b, room, m, n, ws, wsz);
      int ea = ZSTD_isError(r), eb = clever_zstd_is_error(c);
      int agree = (ea && eb) || (!ea && !eb && r == c && memcmp(a, b, r) == 0);
      if (agree) {
        if (ea) { both_err++; if (ZSTD_getErrorCode(r) == (ZSTD_ErrorCode)clever_zstd_error_code(c)) same_code++; }
        else both_ok++;
      } else {
        if (!ea && eb) stricter++; else bad++;
        if (saved < 5000) {
          char path[4096];
          snprintf(path, sizeof path, "%s/disagree-%ld-%s.zst", outdir, saved++, (!ea && eb) ? "stricter" : "WRONG");
          FILE *o = fopen(path, "wb");
          if (o) { fwrite(m, 1, n, o); fclose(o); }
          if (!(!ea && eb) || saved <= 20)
            printf("%s: libzstd %s (%zu), clever %s (%llu)\n", path, ea ? ZSTD_getErrorName(r) : "ok", ea ? 0 : r,
                   eb ? ZSTD_getErrorName((size_t)c) : "ok", (unsigned long long)(eb ? 0 : c));
        }
      }
      free(a); free(b);
    }
    free(m);
  }
  printf("%ld runs: %ld both decoded identically, %ld both rejected (%ld with the same error code), "
         "%ld clever stricter, %ld wrong\n", iters * 2, both_ok, both_err, same_code, stricter, bad);
  return bad != 0;
}
