/* In-process compression benchmark: Clever (clever_zstd_compress_ws, one workspace reused)
 * against libzstd (ZSTD_compressCCtx, one CCtx reused) at the same levels, on the same
 * input and output buffer. Ratio beside speed: the comparison that matters for an encoder
 * is speed at an equal ratio, so each line also times libzstd at the lowest of its levels
 * 1..19 whose ratio on this input is at least Clever's ("at >= ratio"), when one exists.
 *
 *   cbench ROUNDS MS LEVELS FILE...       LEVELS comma-separated, e.g. 1,3,9,19
 *
 * The three alternate within a round, the order rotated every round; a
 * round runs one for about MS milliseconds; the reported speed is the median of the
 * per-round MB/s (input bytes). Every Clever frame is checked to decode back with libzstd.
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
static double median(double *v, int n) { qsort(v, (size_t)n, sizeof *v, cmpd); return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2; }

int main(int argc, char **argv) {
  int rounds = atoi(argv[1]);
  double ms = atof(argv[2]);
  int levels[32], nl = 0;
  for (char *t = strtok(argv[3], ","); t && nl < 32; t = strtok(NULL, ",")) levels[nl++] = atoi(t);
  ZSTD_CCtx *cctx = ZSTD_createCCtx();
  for (int a = 4; a < argc; a++) {
    FILE *f = fopen(argv[a], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END);
    size_t n = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *src = malloc(n ? n : 1);
    if (n && fread(src, 1, n, f) != n) return 2;
    fclose(f);
    size_t bound = (size_t)clever_zstd_compress_bound(n);
    uint8_t *dst = malloc(bound), *back = malloc(n + 1);
    double refRatio[20];
    for (int k = 1; k <= 19; k++) refRatio[k] = (double)n / (double)ZSTD_compressCCtx(cctx, dst, bound, src, n, k);
    for (int li = 0; li < nl; li++) {
      int lv = levels[li];
      size_t wsz = (size_t)clever_zstd_cctx_size(lv, n);
      uint8_t *ws = malloc(wsz);
      uint64_t c = clever_zstd_compress_ws(dst, bound, src, n, lv, 0, ws, wsz);
      size_t d = ZSTD_decompress(back, n, dst, (size_t)c);
      if (clever_zstd_is_error(c) || ZSTD_isError(d) || d != n || memcmp(back, src, n)) { printf("%s level %d: bad frame\n", argv[a], lv); return 1; }
      size_t rsize = ZSTD_compressCCtx(cctx, dst, bound, src, n, lv);
      double cr = (double)n / (double)c;
      int eq = 0;  /* libzstd's lowest level reaching Clever's ratio, 0 if none */
      for (int k = 19; k >= 1; k--) if (refRatio[k] >= cr) eq = k;
      int impls = eq ? 3 : 2;
      double tc[64], tr[64], te[64], ratio[64], ratioEq[64];
      for (int rd = 0; rd < rounds && rd < 64; rd++) {
        double per[3];
        for (int k = 0; k < impls; k++) {
          int i = (k + rd) % impls;
          long calls = 0;
          double t0 = now(), t1;
          do {
            if (i == 0) clever_zstd_compress_ws(dst, bound, src, n, lv, 0, ws, wsz);
            else ZSTD_compressCCtx(cctx, dst, bound, src, n, i == 1 ? lv : eq);
            calls++;
            t1 = now();
          } while ((t1 - t0) * 1e3 < ms);
          per[i] = (t1 - t0) / (double)calls;
        }
        tc[rd] = (double)n / per[0] / 1e6;
        tr[rd] = (double)n / per[1] / 1e6;
        ratio[rd] = per[1] / per[0];
        if (eq) { te[rd] = (double)n / per[2] / 1e6; ratioEq[rd] = per[2] / per[0]; }
      }
      printf("%-36s L%-2d clever %7.1f MB/s ratio %.3f | libzstd %7.1f MB/s ratio %.3f | clever/libzstd %.3f | ",
             argv[a], lv, median(tc, rounds), cr, median(tr, rounds), (double)n / (double)rsize, median(ratio, rounds));
      if (eq) printf("libzstd at >= ratio: L%d (%.3f) %.1f MB/s | clever/that %.3f\n", eq, refRatio[eq], median(te, rounds), median(ratioEq, rounds));
      else printf("libzstd at >= ratio: none (its best %.3f)\n", refRatio[19]);
      free(ws);
    }
    free(src); free(dst); free(back);
  }
  ZSTD_freeCCtx(cctx);
  return 0;
}
