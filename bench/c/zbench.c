/* In-process standalone DEFLATE/zlib benchmark on the zlib streams of PNG images (their
 * IDAT data) and on their filtered data:
 *   inflate: Clever (clever_zlib_decompress) vs zlib 1.2.12 (uncompress) vs flate2
 *            (miniz_oxide) vs fdeflate
 *   deflate: Clever (clever_zlib_compress) at levels 1, 6, 9 vs zlib (compress2) and
 *            flate2 at the same levels; fdeflate (its one fast mode) next to level 1
 * Every output is checked once (inflate: the same bytes; deflate: zlib decodes it back).
 *   zbench ROUNDS MS FILE.png... */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>
#include "png_clever.h"

size_t rust_flate2_inflate(const uint8_t *src, size_t n, uint8_t *out, size_t cap);
size_t rust_flate2_deflate(const uint8_t *src, size_t n, uint32_t level, uint8_t *out, size_t cap);
size_t rust_fdeflate_inflate(const uint8_t *src, size_t n, uint8_t *out, size_t cap);
size_t rust_fdeflate_deflate(const uint8_t *src, size_t n, uint8_t *out, size_t cap);

static double now(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9; }
static int cmpd(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static double median(double *v, int n) { qsort(v, (size_t)n, sizeof *v, cmpd); return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

/* time `f` per round: alternating order; returns per-impl medians of MB/s of `bytes` */
#define BENCH(N, BODY) do { \
  for (int rd = 0; rd < rounds; rd++) for (int k = 0; k < (N); k++) { \
    int i = rd % 2 ? (N) - 1 - k : k; long calls = 0; double t0 = now(), t1; \
    do { BODY; calls++; t1 = now(); } while ((t1 - t0) * 1e3 < ms); \
    tm[i][rd] = (t1 - t0) / (double)calls; } } while (0)

int main(int argc, char **argv) {
  int rounds = atoi(argv[1]);
  double ms = atof(argv[2]);
  double *tm[8];
  for (int i = 0; i < 8; i++) tm[i] = malloc(sizeof(double) * (size_t)rounds);
  size_t iwsz = clever_inflate_ws_size(), ewsz = clever_deflate_ws_size();
  uint8_t *iw = malloc(iwsz), *ew = malloc(ewsz);
  for (int a = 3; a < argc; a++) {
    FILE *f = fopen(argv[a], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END); size_t n = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *png = malloc(n); if (fread(png, 1, n, f) != n) return 2; fclose(f);
    uint8_t *z = malloc(n);
    size_t zn = 0;
    for (size_t p = 8; p + 12 <= n;) { uint32_t len = be32(png + p); if (memcmp(png + p + 4, "IDAT", 4) == 0) { memcpy(z + zn, png + p + 8, len); zn += len; } p += 12 + (size_t)len; }
    uLongf rn = 1u << 30;
    uint8_t *ref = malloc(rn);
    if (uncompress(ref, &rn, z, zn) != Z_OK) { printf("%s: zlib fails\n", argv[a]); return 1; }
    uint8_t *out = malloc(rn + 1);
    const char *base = strrchr(argv[a], '/'); base = base ? base + 1 : argv[a];
    /* inflate */
    size_t g0 = (size_t)clever_zlib_decompress(out, rn, z, zn, iw, iwsz);
    int ok = g0 == rn && !memcmp(out, ref, rn);
    ok &= rust_flate2_inflate(z, zn, out, rn) == rn && !memcmp(out, ref, rn);
    ok &= rust_fdeflate_inflate(z, zn, out, rn) == rn && !memcmp(out, ref, rn);
    if (!ok) { printf("%s: an inflater differs\n", base); return 1; }
    BENCH(4, { uLongf o = rn; if (i == 0) clever_zlib_decompress(out, rn, z, zn, iw, iwsz); else if (i == 1) uncompress(out, &o, z, zn);
               else if (i == 2) rust_flate2_inflate(z, zn, out, rn); else rust_fdeflate_inflate(z, zn, out, rn); });
    double c = median(tm[0], rounds), zl = median(tm[1], rounds), fl = median(tm[2], rounds), fd = median(tm[3], rounds);
    double rz[64], rfl[64], rfd[64];
    for (int r = 0; r < rounds && r < 64; r++) { rz[r] = tm[1][r] / tm[0][r]; rfl[r] = tm[2][r] / tm[0][r]; rfd[r] = tm[3][r] / tm[0][r]; }
    printf("inflate %-28s %9lu B: clever %6.0f MB/s  zlib %6.0f  flate2 %6.0f  fdeflate %6.0f  zlib/clever %.3f  flate2/clever %.3f  fdeflate/clever %.3f\n",
           base, (unsigned long)rn, rn / c / 1e6, rn / zl / 1e6, rn / fl / 1e6, rn / fd / 1e6, median(rz, rounds), median(rfl, rounds), median(rfd, rounds));
    /* deflate the filtered data */
    size_t cap = (size_t)clever_deflate_bound(rn) + compressBound(rn);
    uint8_t *cz = malloc(cap), *back = malloc(rn + 1);
    for (int lv = 1; lv <= 9; lv += lv == 1 ? 5 : 3) {
      size_t sc = (size_t)clever_zlib_compress(cz, cap, ref, rn, (uint32_t)lv, ew, ewsz);
      uLongf b = rn; if (uncompress(back, &b, cz, sc) != Z_OK || b != rn || memcmp(back, ref, rn)) { printf("%s: clever L%d does not decode back\n", base, lv); return 1; }
      uLongf sz = cap; compress2(cz, &sz, ref, rn, lv);
      size_t sf = rust_flate2_deflate(ref, rn, (uint32_t)lv, cz, cap);
      size_t sd = lv == 1 ? rust_fdeflate_deflate(ref, rn, cz, cap) : 0;
      int nimpl = lv == 1 ? 4 : 3;
      BENCH(nimpl, { uLongf o = cap; if (i == 0) clever_zlib_compress(cz, cap, ref, rn, (uint32_t)lv, ew, ewsz); else if (i == 1) compress2(cz, &o, ref, rn, lv);
                     else if (i == 2) rust_flate2_deflate(ref, rn, (uint32_t)lv, cz, cap); else rust_fdeflate_deflate(ref, rn, cz, cap); });
      double rr[64];
      for (int r = 0; r < rounds && r < 64; r++) rr[r] = tm[1][r] / tm[0][r];
      printf("deflate %-28s L%d: clever %6.1f MB/s %9zu B  zlib %6.1f MB/s %9lu B  flate2 %6.1f MB/s %9zu B", base, lv,
             rn / median(tm[0], rounds) / 1e6, sc, rn / median(tm[1], rounds) / 1e6, (unsigned long)sz, rn / median(tm[2], rounds) / 1e6, sf);
      if (lv == 1) printf("  fdeflate %6.1f MB/s %9zu B", rn / median(tm[3], rounds) / 1e6, sd);
      printf("  zlib/clever %.3f\n", median(rr, rounds));
    }
    fflush(stdout);
    free(png); free(z); free(ref); free(out); free(cz); free(back);
  }
  return 0;
}
