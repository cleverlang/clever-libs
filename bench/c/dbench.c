/* In-process decompression benchmark: Clever (clever_zstd_decompress_ws, one workspace
 * reused) against libzstd (ZSTD_decompressDCtx, one DCtx reused; and ZSTD_decompress, a
 * context per call) on the same frame and the same output buffer.
 *
 *   dbench ROUNDS MS FILE.zst...
 *
 * For each file: the implementations alternate, the order reversed every other round;
 * a round runs one implementation for about MS milliseconds and its time is the mean per
 * call. Every call's output is checked against libzstd's once before timing. Prints, per
 * file and implementation, the median MB/s (of decompressed bytes) over ROUNDS rounds and
 * the median of the per-round ratios clever / libzstd-DCtx (above 1: Clever faster).
 */
#define _POSIX_C_SOURCE 200809L
#define ZSTD_STATIC_LINKING_ONLY
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zstd.h>
#include "zstd_clever.h"

static double now(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static int cmpd(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return x < y ? -1 : x > y;
}

static double median(double *v, int n) {
  qsort(v, (size_t)n, sizeof *v, cmpd);
  return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2;
}

enum { CLEVER, DCTX, ONESHOT, NIMPL };
static const char *names[NIMPL] = {"clever", "libzstd-dctx", "libzstd-oneshot"};

int main(int argc, char **argv) {
  int rounds = atoi(argv[1]);
  double ms = atof(argv[2]);
  ZSTD_DCtx *dctx = ZSTD_createDCtx();
  uint64_t wsz = clever_zstd_dctx_size();
  uint8_t *ws = malloc(wsz);
  for (int a = 3; a < argc; a++) {
    FILE *f = fopen(argv[a], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END);
    size_t n = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *src = malloc(n);
    if (fread(src, 1, n, f) != n) return 2;
    fclose(f);
    size_t cap = (size_t)ZSTD_findDecompressedSize(src, n);
    uint8_t *ref = malloc(cap + 1), *dst = malloc(cap + 1);
    size_t r = ZSTD_decompress(ref, cap, src, n);
    uint64_t c = clever_zstd_decompress_ws(dst, cap, src, n, ws, wsz);
    if (ZSTD_isError(r) || c != r || memcmp(ref, dst, r)) { printf("%s: outputs differ (libzstd %zu, clever %llu)\n", argv[a], r, (unsigned long long)c); return 1; }
    double *t[NIMPL], *ratio = malloc(sizeof(double) * (size_t)rounds);
    for (int i = 0; i < NIMPL; i++) t[i] = malloc(sizeof(double) * (size_t)rounds);
    for (int rd = 0; rd < rounds; rd++) {
      double per[NIMPL];
      for (int k = 0; k < NIMPL; k++) {
        int i = rd % 2 ? NIMPL - 1 - k : k;
        long calls = 0;
        double t0 = now(), t1;
        do {
          size_t got = 0;
          if (i == CLEVER) got = (size_t)clever_zstd_decompress_ws(dst, cap, src, n, ws, wsz);
          else if (i == DCTX) got = ZSTD_decompressDCtx(dctx, dst, cap, src, n);
          else got = ZSTD_decompress(dst, cap, src, n);
          if (got != r) { printf("bad size\n"); return 1; }
          calls++;
          t1 = now();
        } while ((t1 - t0) * 1e3 < ms);
        per[i] = (t1 - t0) / (double)calls;
        t[i][rd] = (double)r / per[i] / 1e6;
      }
      ratio[rd] = per[DCTX] / per[CLEVER];
    }
    printf("%-44s %9zu B ratio %.2f:", argv[a], r, (double)r / (double)n);
    for (int i = 0; i < NIMPL; i++) printf("  %s %7.0f MB/s", names[i], median(t[i], rounds));
    printf("  clever/dctx %.3f\n", median(ratio, rounds));
    free(src); free(ref); free(dst); free(ratio);
    for (int i = 0; i < NIMPL; i++) free(t[i]);
  }
  ZSTD_freeDCtx(dctx);
  return 0;
}
