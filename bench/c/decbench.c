// decbench: JPEG decoding to RGB8, in process: Clever vs libjpeg-turbo vs (with -DWITH_RUST)
// zune-jpeg and jpeg-decoder.
//
//   decbench ROUNDS MS FILE...
//
// For each file: ROUNDS rounds; in a round every decoder decodes repeatedly for MS
// milliseconds, and the order of the decoders rotates from round to round. Reported: each
// decoder's MEDIAN time per decode over the rounds (as MP/s), and for each other decoder the
// MEDIAN over the rounds of that round's time ratio other/clever (above 1: Clever is
// faster). Output buffers are allocated once; Clever's workspace too (its API takes one);
// libjpeg-turbo and the Rust crates allocate their own working memory inside each call, as
// their APIs do.
// Every decoder's pixels are checked before timing: Clever's must equal libjpeg-turbo's
// bytes; zune-jpeg's and jpeg-decoder's (other IDCTs and upsampling filters) must have the
// same size and differ from libjpeg-turbo's by at most MAX_DIFF in any sample, or the
// decoder is not timed for that file. The largest difference is printed (d=).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <setjmp.h>
#include <time.h>
#include <jpeglib.h>
#include "clever_jpeg.h"

#ifdef WITH_RUST
size_t zune_decode(const uint8_t *src, size_t n, uint8_t *dst, size_t cap, uint32_t *w, uint32_t *h);
size_t jpegdec_decode(const uint8_t *src, size_t n, uint8_t *dst, size_t cap, uint32_t *w, uint32_t *h);
#endif

#define MAX_DIFF 24
#define MAX_ROUNDS 512
static int cmp_d(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static double median(double *v, int n) { double t[MAX_ROUNDS]; memcpy(t, v, n * sizeof *t); qsort(t, n, sizeof *t, cmp_d); return n & 1 ? t[n / 2] : 0.5 * (t[n / 2 - 1] + t[n / 2]); }
static int max_diff(const uint8_t *a, const uint8_t *b, size_t n) { int m = 0; for (size_t i = 0; i < n; i++) { int d = abs(a[i] - b[i]); if (d > m) m = d; } return m; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

typedef struct { struct jpeg_error_mgr pub; jmp_buf jb; } errmgr;
static void on_error(j_common_ptr c) { longjmp(((errmgr *)c->err)->jb, 1); }

static size_t turbo_decode(const uint8_t *src, size_t n, uint8_t *dst, size_t cap, int gray) {
  struct jpeg_decompress_struct c;
  errmgr em;
  c.err = jpeg_std_error(&em.pub);
  em.pub.error_exit = on_error;
  if (setjmp(em.jb)) { jpeg_destroy_decompress(&c); return 0; }
  jpeg_create_decompress(&c);
  jpeg_mem_src(&c, src, n);
  jpeg_read_header(&c, TRUE);
  c.out_color_space = gray ? JCS_GRAYSCALE : JCS_RGB;
  jpeg_start_decompress(&c);
  size_t rb = (size_t)c.output_width * (gray ? 1 : 3);
  if (rb * c.output_height > cap) { jpeg_destroy_decompress(&c); return 0; }
  while (c.output_scanline < c.output_height) {
    JSAMPROW rows[4];
    for (int i = 0; i < 4; i++) rows[i] = dst + (size_t)(c.output_scanline + i) * rb;
    unsigned left = c.output_height - c.output_scanline;
    jpeg_read_scanlines(&c, rows, left < 4 ? left : 4);
  }
  size_t out = rb * c.output_height;
  jpeg_finish_decompress(&c);
  jpeg_destroy_decompress(&c);
  return out;
}

static uint8_t *slurp(const char *path, size_t *n) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
  uint8_t *b = malloc(len + 16);
  if (fread(b, 1, len, f) != (size_t)len) { fclose(f); free(b); return NULL; }
  fclose(f); *n = len; return b;
}

int main(int argc, char **argv) {
  if (argc < 4) { fprintf(stderr, "usage: decbench ROUNDS MS FILE...\n"); return 2; }
  int rounds = atoi(argv[1]); double ms = atof(argv[2]);
  for (int a = 3; a < argc; a++) {
    size_t n; uint8_t *src = slurp(argv[a], &n);
    if (!src) { printf("skip %s (cannot read)\n", argv[a]); continue; }
    uint8_t info[64];
    if (clever_jpeg_is_error(clever_jpeg_info(src, n, info, 64))) { printf("skip %s (clever: %llu)\n", argv[a], (unsigned long long)clever_jpeg_error_code(clever_jpeg_info(src, n, info, 64))); free(src); continue; }
    uint64_t w, h, nc, wsn; memcpy(&w, info, 8); memcpy(&h, info + 8, 8); memcpy(&nc, info + 16, 8); memcpy(&wsn, info + 48, 8);
    int gray = nc == 1;
    int bpp = gray ? 1 : 3;
    size_t on = (size_t)w * h * bpp;
    uint8_t *o_clever = malloc(on + 64), *o_turbo = malloc(on + 64), *o_rust = malloc(on + 64), *ws = malloc(wsn + 64);
    uint32_t fmt = gray ? 2 : 0;
    // check
    uint64_t cr = clever_jpeg_decode(o_clever, on, src, n, fmt, ws, wsn);
    size_t tr = turbo_decode(src, n, o_turbo, on, gray);
    if (clever_jpeg_is_error(cr) || tr != on || memcmp(o_clever, o_turbo, on)) { printf("FAIL %s: clever and libjpeg-turbo differ\n", argv[a]); return 1; }
    enum { ND = 4 };
    static double t[ND][MAX_ROUNDS];
    int have[ND] = { 1, 1, 0, 0 }, diff[ND] = { 0, 0, -1, -1 };
#ifdef WITH_RUST
    uint32_t rw = 0, rh = 0;
    memset(o_rust, 0, on);
    if (zune_decode(src, n, o_rust, on, &rw, &rh) == on && rw == w && rh == h) { diff[2] = max_diff(o_rust, o_turbo, on); have[2] = diff[2] <= MAX_DIFF; }
    memset(o_rust, 0, on); rw = rh = 0;
    if (jpegdec_decode(src, n, o_rust, on, &rw, &rh) == on && rw == w && rh == h) { diff[3] = max_diff(o_rust, o_turbo, on); have[3] = diff[3] <= MAX_DIFF; }
#endif
    if (rounds > MAX_ROUNDS) rounds = MAX_ROUNDS;
    for (int r = 0; r < rounds; r++) {
      for (int k = 0; k < ND; k++) {
        int d = (k + r) % ND;   // the order rotates
        if (!have[d]) continue;
        int iters = 0; double t0 = now(), t1;
        do {
          if (d == 0) clever_jpeg_decode(o_clever, on, src, n, fmt, ws, wsn);
          else if (d == 1) turbo_decode(src, n, o_turbo, on, gray);
#ifdef WITH_RUST
          else if (d == 2) zune_decode(src, n, o_rust, on, &rw, &rh);
          else jpegdec_decode(src, n, o_rust, on, &rw, &rh);
#endif
          iters++; t1 = now();
        } while ((t1 - t0) * 1e3 < ms);
        t[d][r] = (t1 - t0) / iters;
      }
    }
    const char *base = strrchr(argv[a], '/'); base = base ? base + 1 : argv[a];
    double mp = (double)w * h / 1e6, ratio[MAX_ROUNDS];
    static const char *names[ND] = { "clever", "turbo", "zune", "jpeg-decoder" };
    printf("%-34s %6.2f MP %7zu KB  clever %7.1f MP/s", base, mp, n / 1024, mp / median(t[0], rounds));
    for (int d = 1; d < ND; d++) {
      if (!have[d]) { if (diff[d] > MAX_DIFF) printf("  %s not timed (d=%d)", names[d], diff[d]); continue; }
      for (int r = 0; r < rounds; r++) ratio[r] = t[d][r] / t[0][r];
      printf("  %s %7.1f MP/s (%.3fx", names[d], mp / median(t[d], rounds), median(ratio, rounds));
      if (d >= 2) printf(", d=%d", diff[d]);
      printf(")");
    }
    printf("\n");
    fflush(stdout);
    free(src); free(o_clever); free(o_turbo); free(o_rust); free(ws);
  }
  return 0;
}
