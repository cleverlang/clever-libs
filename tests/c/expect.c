/* The expected results for the wasm checks. For each JPEG:
 *   EXPECTDIR/NAME.verdict   the native C build's verdict: 0, or Clever's error code
 *   EXPECTDIR/NAME.rgb       libjpeg-turbo's RGB pixels (when it decodes without warnings)
 *   EXPECTDIR/NAME.nosmooth  the same without block smoothing, when that differs (a
 *                            progressive file with uncoded coefficient bits)
 *   EXPECTDIR/NAME.enc       libjpeg-turbo's encoding of those pixels at quality 85, 4:2:0
 *                            (images of at most 512 x 512)
 *   expect EXPECTDIR FILE.jpg... */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <jpeglib.h>
#include "clever_jpeg.h"

typedef struct { struct jpeg_error_mgr pub; jmp_buf jb; } errmgr;
static void on_error(j_common_ptr c) { longjmp(((errmgr *)c->err)->jb, 1); }
static void on_message(j_common_ptr c, int level) { if (level < 0) c->err->num_warnings++; }

static int ref_decode(const uint8_t *src, size_t n, uint8_t **out, unsigned *w, unsigned *h, int smooth) {
  struct jpeg_decompress_struct c;
  errmgr em;
  uint8_t *volatile buf = NULL;
  c.err = jpeg_std_error(&em.pub);
  em.pub.error_exit = on_error;
  em.pub.emit_message = on_message;
  if (setjmp(em.jb)) { jpeg_destroy_decompress(&c); free(buf); return 2; }
  jpeg_create_decompress(&c);
  jpeg_mem_src(&c, src, n);
  jpeg_read_header(&c, TRUE);
  c.out_color_space = JCS_RGB;
  if (!smooth) c.do_block_smoothing = FALSE;
  jpeg_start_decompress(&c);
  *w = c.output_width; *h = c.output_height;
  buf = malloc((size_t)*w * *h * 3 + 1);
  while (c.output_scanline < c.output_height) { JSAMPROW row = buf + (size_t)c.output_scanline * *w * 3; jpeg_read_scanlines(&c, &row, 1); }
  jpeg_finish_decompress(&c);
  int warn = em.pub.num_warnings != 0;
  jpeg_destroy_decompress(&c);
  *out = buf;
  return warn;
}

static void put(const char *dir, const char *base, const char *ext, const void *p, size_t n) {
  char path[4096];
  snprintf(path, sizeof path, "%s/%s.%s", dir, base, ext);
  FILE *f = fopen(path, "wb");
  if (!f) { perror(path); exit(2); }
  fwrite(p, 1, n, f);
  fclose(f);
}

int main(int argc, char **argv) {
  int images = 0;
  for (int a = 2; a < argc; a++) {
    FILE *f = fopen(argv[a], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END); size_t n = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(n + 1);
    if (fread(b, 1, n, f) != n) return 2;
    fclose(f);
    const char *base = strrchr(argv[a], '/'); base = base ? base + 1 : argv[a];
    // the native verdict
    uint64_t wsn = clever_jpeg_decode_ws_size(b, n), r = wsn;
    uint8_t info[64];
    if (!clever_jpeg_is_error(wsn) && !clever_jpeg_is_error(clever_jpeg_info(b, n, info, 64))) {
      uint64_t iw, ih; memcpy(&iw, info, 8); memcpy(&ih, info + 8, 8);
      uint8_t *o = malloc(iw * ih * 3 + 1), *ws = malloc(wsn);
      r = clever_jpeg_decode(o, iw * ih * 3, b, n, 0, ws, wsn);
      free(o); free(ws);
    }
    char v[32]; snprintf(v, sizeof v, "%llu", (unsigned long long)clever_jpeg_error_code(r));
    put(argv[1], base, "verdict", v, strlen(v));
    uint8_t *px = NULL, *px2 = NULL; unsigned w = 0, h = 0;
    if (ref_decode(b, n, &px, &w, &h, 1) == 0) {
      put(argv[1], base, "rgb", px, (size_t)w * h * 3);
      if (ref_decode(b, n, &px2, &w, &h, 0) == 0 && memcmp(px, px2, (size_t)w * h * 3)) put(argv[1], base, "nosmooth", px2, (size_t)w * h * 3);
      if (w <= 512 && h <= 512) {
        struct jpeg_compress_struct c; struct jpeg_error_mgr em; unsigned long en = 0; uint8_t *enc = NULL;
        c.err = jpeg_std_error(&em); jpeg_create_compress(&c); jpeg_mem_dest(&c, &enc, &en);
        c.image_width = w; c.image_height = h; c.input_components = 3; c.in_color_space = JCS_RGB;
        jpeg_set_defaults(&c); jpeg_set_quality(&c, 85, TRUE);
        jpeg_start_compress(&c, TRUE);
        while (c.next_scanline < h) { JSAMPROW row = px + (size_t)c.next_scanline * w * 3; jpeg_write_scanlines(&c, &row, 1); }
        jpeg_finish_compress(&c); jpeg_destroy_compress(&c);
        put(argv[1], base, "enc", enc, en);
        free(enc);
      }
      images++;
    }
    free(px); free(px2); free(b);
  }
  printf("expect: %d images from libjpeg-turbo %s\n", images, "3");
  return 0;
}
