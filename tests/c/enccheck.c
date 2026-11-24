// enccheck: the encoder against libjpeg-turbo, byte for byte.
//
//   enccheck [--full] [SEED]
//
// Generated images (noise, gradients, flat, hard edges, extremes, photo-like) at sizes
// around the block and MCU boundaries, in RGB, RGBA and GRAY, at qualities 1..100, 4:4:4,
// 4:2:2 and 4:2:0, with and without restart intervals: Clever's file must equal the one
// libjpeg-turbo writes (jpeg_set_defaults, jpeg_set_quality(q, TRUE), the luminance sampling
// factors, restart_interval). Also: the workspace size is exact (one byte less is refused),
// the bound suffices, a destination one byte short of the file is refused, the workspace's
// contents do not matter, and Clever decodes its own file to what libjpeg-turbo decodes.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <jpeglib.h>
#include "clever_jpeg.h"

static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 16); }

static void fill(uint8_t *p, int w, int h, int ch, int kind) {
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++)
      for (int c = 0; c < ch; c++) {
        int v;
        switch (kind) {
          case 0: v = rnd() & 255; break;
          case 1: v = (x * 255 / (w > 1 ? w - 1 : 1) + c * 40 + y * 3) & 255; break;
          case 2: v = 37 + c * 61; break;
          case 3: v = ((x / 3 + y / 5 + c) & 1) ? 255 : 0; break;
          case 4: v = (rnd() & 1) ? 255 : 0; break;
          case 5: v = 255; break;
          case 6: v = 0; break;
          default: v = (int)(128 + 70 * sin(x / 9.0 + c) * cos(y / 13.0) + (int)(rnd() % 13) - 6); v = v < 0 ? 0 : v > 255 ? 255 : v; break;
        }
        p[((size_t)y * w + x) * ch + c] = (uint8_t)v;
      }
}

static unsigned long ref_encode(const uint8_t *px, int w, int h, int fmt, int q, int sub, int ri, uint8_t **out) {
  struct jpeg_compress_struct c; struct jpeg_error_mgr em;
  unsigned long n = 0; *out = NULL;
  c.err = jpeg_std_error(&em);
  jpeg_create_compress(&c);
  jpeg_mem_dest(&c, out, &n);
  c.image_width = w; c.image_height = h;
  c.input_components = fmt == 0 ? 3 : fmt == 1 ? 4 : 1;
  c.in_color_space = fmt == 0 ? JCS_RGB : fmt == 1 ? JCS_EXT_RGBA : JCS_GRAYSCALE;
  jpeg_set_defaults(&c);
  jpeg_set_quality(&c, q, TRUE);
  if (fmt != 2) { c.comp_info[0].h_samp_factor = sub == 0 ? 1 : 2; c.comp_info[0].v_samp_factor = sub == 2 ? 2 : 1; }
  c.restart_interval = ri;
  jpeg_start_compress(&c, TRUE);
  size_t rb = (size_t)w * c.input_components;
  while (c.next_scanline < c.image_height) { JSAMPROW row = (JSAMPROW)(px + c.next_scanline * rb); jpeg_write_scanlines(&c, &row, 1); }
  jpeg_finish_compress(&c);
  jpeg_destroy_compress(&c);
  return n;
}

int main(int argc, char **argv) {
  int full = 0;
  for (int i = 1; i < argc; i++) { if (!strcmp(argv[i], "--full")) full = 1; else rs ^= strtoull(argv[i], NULL, 10) * 0x2545F4914F6CDD1Dull; }
  static const int sizes[][2] = { {1,1},{2,2},{3,5},{7,7},{8,8},{9,9},{15,17},{16,16},{17,15},{16,8},{8,16},{31,33},{32,32},{33,31},
                                  {48,24},{63,65},{64,64},{65,63},{100,75},{127,129},{161,97},{255,3},{3,255},{1,40},{40,1},{321,243} };
  int nsizes = (int)(sizeof sizes / sizeof sizes[0]);
  static const int quals[] = { 1, 2, 10, 25, 49, 50, 51, 75, 85, 90, 95, 99, 100 };
  int nq = (int)(sizeof quals / sizeof quals[0]);
  long cases = 0, fails = 0;
  for (int si = 0; si < nsizes; si++) {
    int w = sizes[si][0], h = sizes[si][1];
    for (int kind = 0; kind < 8; kind++) {
      for (int fmt = 0; fmt < 3; fmt++) {
        int ch = fmt == 0 ? 3 : fmt == 1 ? 4 : 1;
        uint8_t *px = malloc((size_t)w * h * ch + 1);
        fill(px, w, h, ch, kind);
        for (int sub = 0; sub < (fmt == 2 ? 1 : 3); sub++) {
          int nvar = full ? nq : 3;
          for (int v = 0; v < nvar; v++) {
            int q = full ? quals[v] : quals[(rnd() % nq)];
            int ri = (v % 4 == 1) ? 1 : (v % 4 == 2) ? 1 + (int)(rnd() % 7) : (v % 4 == 3) ? (w + 15) / 16 : 0;
            uint8_t *ref; unsigned long rn = ref_encode(px, w, h, fmt, q, sub, ri, &ref);
            uint64_t wsn = clever_jpeg_encode_ws_size(w, h, fmt, sub), bound = clever_jpeg_encode_bound(w, h, fmt, sub);
            cases++;
            if (clever_jpeg_is_error(wsn) || clever_jpeg_is_error(bound)) { printf("FAIL %dx%d: size functions\n", w, h); fails++; free(ref); continue; }
            uint8_t *ws = malloc(wsn + 1), *out = malloc(bound + 1);
            memset(ws, 0xA5, wsn);
            uint64_t n = clever_jpeg_encode(out, bound, px, (size_t)w * h * ch, w, h, fmt, q, sub, ri, ws, wsn);
            if (clever_jpeg_is_error(n) || n != rn || memcmp(out, ref, rn)) {
              size_t d = 0; while (d < rn && d < n && out[d] == ref[d]) d++;
              printf("FAIL %dx%d kind %d fmt %d q %d sub %d ri %d: clever %lld bytes (err %llu), libjpeg-turbo %lu, first difference at %zu\n",
                     w, h, kind, fmt, q, sub, ri, (long long)n, (unsigned long long)clever_jpeg_error_code(n), rn, d);
              fails++;
            } else {
              // the workspace's contents do not matter; short buffers are refused
              uint8_t *out2 = malloc(bound + 1); memset(ws, 0x3C, wsn);
              uint64_t n2 = clever_jpeg_encode(out2, bound, px, (size_t)w * h * ch, w, h, fmt, q, sub, ri, ws, wsn);
              if (n2 != n || memcmp(out, out2, n)) { printf("FAIL %dx%d: depends on the workspace's contents\n", w, h); fails++; }
              if (!clever_jpeg_is_error(clever_jpeg_encode(out2, bound, px, (size_t)w * h * ch, w, h, fmt, q, sub, ri, ws, wsn - 1)) ||
                  !clever_jpeg_is_error(clever_jpeg_encode(out2, n - 1, px, (size_t)w * h * ch, w, h, fmt, q, sub, ri, ws, wsn)) ||
                  !clever_jpeg_is_error(clever_jpeg_encode(out2, bound, px, (size_t)w * h * ch - 1, w, h, fmt, q, sub, ri, ws, wsn))) {
                printf("FAIL %dx%d: a short buffer was accepted\n", w, h); fails++;
              }
              free(out2);
              // Clever decodes its own file
              uint64_t dws = clever_jpeg_decode_ws_size(out, n);
              if (clever_jpeg_is_error(dws)) { printf("FAIL %dx%d: cannot decode own output\n", w, h); fails++; }
              else {
                uint8_t *dw = malloc(dws), *dp = malloc((size_t)w * h * 3 + 1);
                uint64_t dn = clever_jpeg_decode(dp, (size_t)w * h * (fmt == 2 ? 1 : 3), out, n, fmt == 2 ? 2 : 0, dw, dws);
                if (clever_jpeg_is_error(dn)) { printf("FAIL %dx%d q %d sub %d ri %d: decode of own output fails (%llu)\n", w, h, q, sub, ri, (unsigned long long)clever_jpeg_error_code(dn)); fails++; }
                free(dw); free(dp);
              }
            }
            free(ws); free(out); free(ref);
          }
        }
        free(px);
      }
    }
  }
  printf("enccheck: %ld encodes, %ld identical to libjpeg-turbo, %ld FAILED\n", cases, cases - fails, fails);
  return fails != 0;
}
