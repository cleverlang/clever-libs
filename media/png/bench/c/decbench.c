/* In-process PNG decoding benchmark: Clever (clever_png_decode, one workspace reused)
 * against libpng (png_read_image, a read struct per image as a libpng caller makes) and,
 * when linked with bench/rust (-DWITH_RUST), the Rust `png` crate (Decoder::new, a
 * Reader per image), on the same PNG into the same output buffer, in the stored format
 * (libpng's default output, Rust png's Transformations::IDENTITY, Clever's FMT_RAW).
 *
 *   decbench ROUNDS MS FILE.png...
 *
 * Every implementation's output is checked against libpng's once before timing. For each
 * file: the implementations alternate, the order reversed every other round; a round runs
 * one implementation for about MS milliseconds and its time is the mean per call. Prints,
 * per file and implementation, the median MB/s of decoded bytes over ROUNDS rounds, and the
 * medians of the per-round ratios libpng-time / clever-time (above 1: Clever faster) and
 * rust-time / clever-time.
 */
#include <png.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "png_clever.h"

#ifdef WITH_RUST
/* bench/rust: the png crate's decode of src into out (stored format); bytes or 0 */
size_t rust_png_decode(const uint8_t *src, size_t n, uint8_t *out, size_t cap);
#endif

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

typedef struct { const uint8_t *p; size_t n, at; } reader;

static void rd(png_structp png, png_bytep out, png_size_t k) {
  reader *r = png_get_io_ptr(png);
  if (k > r->n - r->at) png_error(png, "read past the end");
  memcpy(out, r->p + r->at, k);
  r->at += k;
}

static void on_error(png_structp png, png_const_charp msg) { (void)msg; longjmp(png_jmpbuf(png), 1); }
static void on_warning(png_structp png, png_const_charp msg) { (void)png; (void)msg; }

/* libpng: decode into out (rows of rowbytes), with a reusable row pointer array */
static size_t libpng_decode(const uint8_t *src, size_t n, uint8_t *out, png_bytep *rows) {
  png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, on_error, on_warning);
  png_infop info = png_create_info_struct(png);
  if (setjmp(png_jmpbuf(png))) { png_destroy_read_struct(&png, &info, NULL); return 0; }
  reader r = {src, n, 0};
  png_set_read_fn(png, &r, rd);
  png_set_user_limits(png, 0x7fffffff, 0x7fffffff);
  png_read_info(png, info);
  png_set_interlace_handling(png);
  png_read_update_info(png, info);
  size_t rb = png_get_rowbytes(png, info), h = png_get_image_height(png, info);
  for (size_t y = 0; y < h; y++) rows[y] = out + y * rb;
  png_read_image(png, rows);
  png_read_end(png, NULL);
  png_destroy_read_struct(&png, &info, NULL);
  return rb * h;
}

enum { CLEVER, LIBPNG, RUST, NIMPL };
static const char *names[NIMPL] = {"clever", "libpng", "rust-png"};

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
  int rounds = atoi(argv[1]);
  double ms = atof(argv[2]);
#ifdef WITH_RUST
  int nimpl = NIMPL;
#else
  int nimpl = RUST;
#endif
  for (int a = 3; a < argc; a++) {
    size_t n;
    uint8_t *src = slurp(argv[a], &n);
    if (!src) { printf("cannot read %s\n", argv[a]); return 2; }
    uint8_t info[64];
    if (clever_png_is_error(clever_png_info(src, n, info, 64))) { printf("%s: clever_png_info fails\n", argv[a]); return 1; }
    uint64_t w, h, raw, wsz;
    memcpy(&w, info, 8); memcpy(&h, info + 8, 8); memcpy(&raw, info + 40, 8);
    wsz = clever_png_decode_ws_size(src, n, 0);
    uint8_t *ws = malloc(wsz), *ref = calloc(raw + 1, 1), *dst = calloc(raw + 1, 1);
    png_bytep *rows = malloc(sizeof(png_bytep) * h);
    size_t want = libpng_decode(src, n, ref, rows);
    uint64_t got = clever_png_decode(dst, raw, src, n, 0, ws, wsz);
    if (want != raw || got != raw || memcmp(ref, dst, raw)) { printf("%s: clever differs from libpng\n", argv[a]); return 1; }
#ifdef WITH_RUST
    memset(dst, 0, raw);
    size_t rg = rust_png_decode(src, n, dst, raw);
    if (rg != raw || memcmp(ref, dst, raw)) { printf("%s: rust png differs from libpng (%zu bytes)\n", argv[a], rg); return 1; }
#endif
    double *t[NIMPL], *rl = malloc(sizeof(double) * (size_t)rounds), *rr = malloc(sizeof(double) * (size_t)rounds);
    for (int i = 0; i < NIMPL; i++) t[i] = malloc(sizeof(double) * (size_t)rounds);
    for (int rd_ = 0; rd_ < rounds; rd_++) {
      double per[NIMPL] = {0};
      for (int k = 0; k < nimpl; k++) {
        int i = rd_ % 2 ? nimpl - 1 - k : k;
        long calls = 0;
        double t0 = now(), t1;
        do {
          size_t g = 0;
          if (i == CLEVER) g = (size_t)clever_png_decode(dst, raw, src, n, 0, ws, wsz);
          else if (i == LIBPNG) g = libpng_decode(src, n, dst, rows);
#ifdef WITH_RUST
          else g = rust_png_decode(src, n, dst, raw);
#endif
          if (g != raw) { printf("bad size\n"); return 1; }
          calls++;
          t1 = now();
        } while ((t1 - t0) * 1e3 < ms);
        per[i] = (t1 - t0) / (double)calls;
        t[i][rd_] = (double)raw / per[i] / 1e6;
      }
      rl[rd_] = per[LIBPNG] / per[CLEVER];
      rr[rd_] = nimpl > RUST ? per[RUST] / per[CLEVER] : 0;
    }
    const char *base = strrchr(argv[a], '/');
    printf("%-34s %5llux%-5llu %9llu B:", base ? base + 1 : argv[a], (unsigned long long)w, (unsigned long long)h, (unsigned long long)raw);
    for (int i = 0; i < nimpl; i++) printf("  %s %6.0f MB/s", names[i], median(t[i], rounds));
    printf("  libpng/clever %.3f", median(rl, rounds));
    if (nimpl > RUST) printf("  rust/clever %.3f", median(rr, rounds));
    printf("\n");
    fflush(stdout);
    free(src); free(ws); free(ref); free(dst); free(rows); free(rl); free(rr);
    for (int i = 0; i < NIMPL; i++) free(t[i]);
  }
  return 0;
}
