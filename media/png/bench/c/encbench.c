/* In-process PNG encoding benchmark: Clever (clever_png_encode, level 6 and level 1)
 * against libpng (its defaults: adaptive filters, zlib level 6, Z_FILTERED; and level 1)
 * and the Rust png crate (Compression::Balanced and ::Fast, adaptive filters), on each
 * image as libpng decodes it (stored layout). Every output is decoded back by libpng and
 * checked once. Prints per image and setting the median MB/s (of raw image bytes) over
 * ROUNDS alternating rounds, the output size, and the medians of the per-round speed ratios.
 *   encbench ROUNDS MS FILE.png... */
#include <png.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "png_clever.h"

size_t rust_png_encode(const uint8_t *px, size_t n, uint32_t w, uint32_t h, uint32_t ct, uint32_t d, uint32_t fast, uint8_t *out, size_t cap);
int libpng_decode(const uint8_t *buf, size_t n, int rgba, uint8_t **out, size_t *outn);  /* pngcheck.c */

static double now(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9; }
static int cmpd(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static double median(double *v, int n) { qsort(v, (size_t)n, sizeof *v, cmpd); return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2; }

typedef struct { uint8_t *p; size_t n, cap; } writer;
static void wr(png_structp png, png_bytep in, png_size_t k) { writer *w = png_get_io_ptr(png); if (w->n + k <= w->cap) memcpy(w->p + w->n, in, k); w->n += k; }
static void fl(png_structp png) { (void)png; }

typedef struct { uint32_t w, h; int ct, d; const uint8_t *px; size_t rb; const uint8_t *pal; int npal; } image;

static size_t libpng_encode(const image *im, int level, uint8_t *out, size_t cap, png_bytep *rows) {
  png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
  png_infop info = png_create_info_struct(png);
  writer w = {out, 0, cap};
  png_set_write_fn(png, &w, wr, fl);
  png_set_IHDR(png, info, im->w, im->h, im->d, im->ct, 0, 0, 0);
  if (level >= 0) png_set_compression_level(png, level);
  png_write_info(png, info);
  for (size_t y = 0; y < im->h; y++) rows[y] = (png_bytep)im->px + y * im->rb;
  png_write_image(png, rows);
  png_write_end(png, info);
  png_destroy_write_struct(&png, &info);
  return w.n <= cap ? w.n : 0;
}

enum { CL6, LIB6, RUST_BAL, CL1, LIB1, RUST_FAST, NIMPL };
static const char *names[NIMPL] = {"clever-6", "libpng-6", "rust-balanced", "clever-1", "libpng-1", "rust-fast"};

int main(int argc, char **argv) {
  int rounds = atoi(argv[1]);
  double ms = atof(argv[2]);
  for (int a = 3; a < argc; a++) {
    FILE *f = fopen(argv[a], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END); size_t n = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *src = malloc(n); if (fread(src, 1, n, f) != n) return 2; fclose(f);
    uint8_t info[64];
    clever_png_info(src, n, info, 64);
    uint64_t w, h, d, ct;
    memcpy(&w, info, 8); memcpy(&h, info + 8, 8); memcpy(&d, info + 16, 8); memcpy(&ct, info + 24, 8);
    if (ct == 3) { printf("%s: indexed images are skipped (the png crate's encoder needs its palette API)\n", argv[a]); continue; }
    uint8_t *px; size_t pn;
    if (libpng_decode(src, n, 0, &px, &pn)) return 1;
    image im = {(uint32_t)w, (uint32_t)h, (int)ct, (int)d, px, pn / h, NULL, 0};
    uint64_t ewsz = clever_png_encode_ws_size(im.w, im.h, (uint32_t)ct, (uint32_t)d);
    size_t cap = (size_t)clever_png_encode_bound(im.w, im.h, (uint32_t)ct, (uint32_t)d, 0) * 2;
    uint8_t *ews = malloc(ewsz), *out = malloc(cap);
    png_bytep *rows = malloc(sizeof(png_bytep) * h);
    size_t sz[NIMPL];
    double *t[NIMPL], *r6 = malloc(sizeof(double) * rounds), *r1 = malloc(sizeof(double) * rounds), *rr = malloc(sizeof(double) * rounds);
    for (int i = 0; i < NIMPL; i++) t[i] = malloc(sizeof(double) * rounds);
    for (int i = 0; i < NIMPL; i++) {   /* sizes, and every output decodes back */
      size_t s = 0;
      if (i == CL6 || i == CL1) s = (size_t)clever_png_encode(out, cap, px, pn, im.w, im.h, (uint32_t)ct, (uint32_t)d, NULL, 0, i == CL6 ? 6 : 1, ews, ewsz);
      else if (i == LIB6 || i == LIB1) s = libpng_encode(&im, i == LIB6 ? -1 : 1, out, cap, rows);
      else s = rust_png_encode(px, pn, im.w, im.h, (uint32_t)ct, (uint32_t)d, i == RUST_FAST, out, cap);
      uint8_t *back; size_t bn;
      if (clever_png_is_error(s) || s == 0 || libpng_decode(out, s, 0, &back, &bn) || bn != pn || memcmp(back, px, pn)) { printf("%s: %s output does not decode back\n", argv[a], names[i]); return 1; }
      free(back);
      sz[i] = s;
    }
    for (int rd = 0; rd < rounds; rd++) {
      double per[NIMPL];
      for (int k = 0; k < NIMPL; k++) {
        int i = rd % 2 ? NIMPL - 1 - k : k;
        long calls = 0;
        double t0 = now(), t1;
        do {
          if (i == CL6 || i == CL1) clever_png_encode(out, cap, px, pn, im.w, im.h, (uint32_t)ct, (uint32_t)d, NULL, 0, i == CL6 ? 6 : 1, ews, ewsz);
          else if (i == LIB6 || i == LIB1) libpng_encode(&im, i == LIB6 ? -1 : 1, out, cap, rows);
          else rust_png_encode(px, pn, im.w, im.h, (uint32_t)ct, (uint32_t)d, i == RUST_FAST, out, cap);
          calls++;
          t1 = now();
        } while ((t1 - t0) * 1e3 < ms);
        per[i] = (t1 - t0) / (double)calls;
        t[i][rd] = (double)pn / per[i] / 1e6;
      }
      r6[rd] = per[LIB6] / per[CL6];
      r1[rd] = per[LIB1] / per[CL1];
      rr[rd] = per[RUST_BAL] / per[CL6];
    }
    const char *base = strrchr(argv[a], '/');
    printf("%-30s %9zu B:", base ? base + 1 : argv[a], pn);
    for (int i = 0; i < NIMPL; i++) printf("  %s %.1f MB/s %zu B", names[i], median(t[i], rounds), sz[i]);
    printf("  libpng6/clever6 %.3f  libpng1/clever1 %.3f  rustbal/clever6 %.3f\n", median(r6, rounds), median(r1, rounds), median(rr, rounds));
    fflush(stdout);
    free(px); free(src); free(ews); free(out); free(rows);
  }
  return 0;
}
