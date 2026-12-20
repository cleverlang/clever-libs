// encbench: baseline JPEG encoding from RGB8 (or gray), in process: Clever vs libjpeg-turbo.
//
//   encbench ROUNDS MS FILE.jpg...
//
// Each file is decoded once (libjpeg-turbo) to get pixels; they are then encoded at the
// file's own subsampling class (4:4:4, 4:2:2 or 4:2:0 by its luminance factors; gray stays
// gray) at quality 85 and 95. ROUNDS rounds; in a round each encoder encodes repeatedly for
// MS milliseconds, and which of the two goes first alternates from round to round. Reported:
// each encoder's MEDIAN time per encode over the rounds (as MP/s) and the MEDIAN over the
// rounds of that round's time ratio turbo/clever. Buffers are allocated once
// (libjpeg-turbo writes into a caller's buffer through jpeg_mem_dest and allocates its
// working memory inside each call, as its API does). The two files are compared before
// timing: they must be identical. (Ratio above 1: Clever is faster.)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <jpeglib.h>
#include "clever_jpeg.h"

#define MAX_ROUNDS 512
static int cmp_d(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static double median(double *v, int n) { double t[MAX_ROUNDS]; memcpy(t, v, n * sizeof *t); qsort(t, n, sizeof *t, cmp_d); return n & 1 ? t[n / 2] : 0.5 * (t[n / 2 - 1] + t[n / 2]); }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static unsigned long turbo_encode(const uint8_t *px, int w, int h, int gray, int q, int sub, uint8_t **out, unsigned long *cap) {
  struct jpeg_compress_struct c; struct jpeg_error_mgr em;
  unsigned long n = *cap;
  c.err = jpeg_std_error(&em);
  jpeg_create_compress(&c);
  jpeg_mem_dest(&c, out, &n);
  c.image_width = w; c.image_height = h;
  c.input_components = gray ? 1 : 3;
  c.in_color_space = gray ? JCS_GRAYSCALE : JCS_RGB;
  jpeg_set_defaults(&c);
  jpeg_set_quality(&c, q, TRUE);
  if (!gray) { c.comp_info[0].h_samp_factor = sub == 0 ? 1 : 2; c.comp_info[0].v_samp_factor = sub == 2 ? 2 : 1; }
  jpeg_start_compress(&c, TRUE);
  size_t rb = (size_t)w * c.input_components;
  while (c.next_scanline < c.image_height) {
    JSAMPROW rows[8];
    unsigned left = c.image_height - c.next_scanline, k = left < 8 ? left : 8;
    for (unsigned i = 0; i < k; i++) rows[i] = (JSAMPROW)(px + (c.next_scanline + i) * rb);
    jpeg_write_scanlines(&c, rows, k);
  }
  jpeg_finish_compress(&c);
  jpeg_destroy_compress(&c);
  return n;
}

int main(int argc, char **argv) {
  if (argc < 4) { fprintf(stderr, "usage: encbench ROUNDS MS FILE.jpg...\n"); return 2; }
  int rounds = atoi(argv[1]); double ms = atof(argv[2]);
  for (int a = 3; a < argc; a++) {
    FILE *f = fopen(argv[a], "rb");
    if (!f) continue;
    struct jpeg_decompress_struct d; struct jpeg_error_mgr em;
    d.err = jpeg_std_error(&em);
    jpeg_create_decompress(&d); jpeg_stdio_src(&d, f); jpeg_read_header(&d, TRUE);
    int gray = d.num_components == 1;
    int sub = gray ? 0 : d.comp_info[0].h_samp_factor == 1 ? 0 : d.comp_info[0].v_samp_factor == 1 ? 1 : 2;
    if (d.progressive_mode) { jpeg_destroy_decompress(&d); fclose(f); continue; }
    jpeg_start_decompress(&d);
    int w = d.output_width, h = d.output_height, ch = gray ? 1 : 3;
    uint8_t *px = malloc((size_t)w * h * ch);
    while (d.output_scanline < d.output_height) { JSAMPROW row = px + (size_t)d.output_scanline * w * ch; jpeg_read_scanlines(&d, &row, 1); }
    jpeg_finish_decompress(&d); jpeg_destroy_decompress(&d); fclose(f);
    uint32_t fmt = gray ? 2 : 0;
    uint64_t wsn = clever_jpeg_encode_ws_size(w, h, fmt, sub), bound = clever_jpeg_encode_bound(w, h, fmt, sub);
    uint8_t *ws = malloc(wsn), *oc = malloc(bound), *ot = malloc(bound);
    for (int qi = 0; qi < 2; qi++) {
      int q = qi ? 95 : 85;
      uint64_t cn = clever_jpeg_encode(oc, bound, px, (size_t)w * h * ch, w, h, fmt, q, sub, 0, ws, wsn);
      unsigned long cap = bound; uint8_t *op = ot;
      unsigned long tn = turbo_encode(px, w, h, gray, q, sub, &op, &cap);
      if (op != ot) { printf("FAIL %s: libjpeg-turbo reallocated its buffer\n", argv[a]); return 1; }
      if (clever_jpeg_is_error(cn) || cn != tn || memcmp(oc, ot, tn)) { printf("FAIL %s q%d: the files differ\n", argv[a], q); return 1; }
      static double t[2][MAX_ROUNDS];
      double ratio[MAX_ROUNDS];
      if (rounds > MAX_ROUNDS) rounds = MAX_ROUNDS;
      for (int r = 0; r < rounds; r++)
        for (int k = 0; k < 2; k++) {
          int e = (k + r) & 1;   // Clever first in even rounds, libjpeg-turbo first in odd ones
          int iters = 0; double t0 = now(), t1;
          do {
            if (e == 0) clever_jpeg_encode(oc, bound, px, (size_t)w * h * ch, w, h, fmt, q, sub, 0, ws, wsn);
            else { cap = bound; op = ot; turbo_encode(px, w, h, gray, q, sub, &op, &cap); }
            iters++; t1 = now();
          } while ((t1 - t0) * 1e3 < ms);
          t[e][r] = (t1 - t0) / iters;
        }
      for (int r = 0; r < rounds; r++) ratio[r] = t[1][r] / t[0][r];
      const char *base = strrchr(argv[a], '/'); base = base ? base + 1 : argv[a];
      double mp = (double)w * h / 1e6;
      printf("%-30s q%d %s %6.2f MP %7lu KB  clever %7.1f MP/s  turbo %7.1f MP/s (%.3fx)\n", base, q,
             gray ? "gray" : sub == 0 ? "444 " : sub == 1 ? "422 " : "420 ", mp, tn / 1024, mp / median(t[0], rounds), mp / median(t[1], rounds), median(ratio, rounds));
      fflush(stdout);
    }
    free(px); free(ws); free(oc); free(ot);
  }
  return 0;
}
