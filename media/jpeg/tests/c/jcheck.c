// jcheck: decodes each JPEG with libjpeg-turbo (default settings) and with Clever, in RGB,
// RGBA and GRAY, and compares byte for byte. Also checks the size functions: the exact
// workspace and destination sizes work and one byte less of either is refused.
//
//   jcheck [-q] [-v] FILE...
//
// A file libjpeg-turbo rejects must be rejected by Clever. A file libjpeg-turbo decodes
// with warnings (damaged data it recovers from) must be rejected by Clever. A file it
// decodes cleanly must decode identically, unless Clever reports ERR_UNSUPPORTED (21) for a
// feature outside its scope (listed with -v) or one of the strict rules (docs/DESIGN.md).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <stdint.h>
#include <jpeglib.h>
#include "clever_jpeg.h"

typedef struct { struct jpeg_error_mgr pub; jmp_buf jb; } errmgr;
static void on_error(j_common_ptr c) { longjmp(((errmgr *)c->err)->jb, 1); }
static void on_message(j_common_ptr c, int level) { if (level < 0) c->err->num_warnings++; }

// libjpeg-turbo's decode: 0 ok (clean), 1 ok with warnings, 2 error. *out malloc'd w*h*bpp.
// *incomplete: a progressive file whose scans leave some coefficient bits uncoded (libjpeg
// then smooths blocks by default; the comparison is made with smoothing off).
static int ref_decode(const uint8_t *src, size_t n, int fmt, uint8_t **out, unsigned *w, unsigned *h, int *unsupported, int smooth) {
  struct jpeg_decompress_struct c;
  errmgr em;
  uint8_t *volatile buf = NULL;
  c.err = jpeg_std_error(&em.pub);
  em.pub.error_exit = on_error;
  em.pub.emit_message = on_message;
  *unsupported = 0;
  if (setjmp(em.jb)) { jpeg_destroy_decompress(&c); free(buf); return 2; }
  jpeg_create_decompress(&c);
  jpeg_mem_src(&c, src, n);
  jpeg_read_header(&c, TRUE);
  if (c.num_components != 1 && c.num_components != 3) *unsupported = 1;
  if (c.arith_code || c.data_precision != 8) *unsupported = 1;
  c.out_color_space = fmt == 0 ? JCS_RGB : fmt == 1 ? JCS_EXT_RGBA : JCS_GRAYSCALE;
  if (!smooth) c.do_block_smoothing = FALSE;
  jpeg_start_decompress(&c);
  int bpp = fmt == 0 ? 3 : fmt == 1 ? 4 : 1;
  *w = c.output_width; *h = c.output_height;
  buf = malloc((size_t)*w * *h * bpp + 1);
  while (c.output_scanline < c.output_height) {
    JSAMPROW row = buf + (size_t)c.output_scanline * *w * bpp;
    jpeg_read_scanlines(&c, &row, 1);
  }
  jpeg_finish_decompress(&c);
  int warn = em.pub.num_warnings != 0;
  jpeg_destroy_decompress(&c);
  *out = buf;
  return warn;
}

static uint8_t *slurp(const char *path, size_t *n) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
  uint8_t *b = malloc(len + 1);
  if (fread(b, 1, len, f) != (size_t)len) { fclose(f); free(b); return NULL; }
  fclose(f); *n = len; return b;
}

int main(int argc, char **argv) {
  int quiet = 0, verbose = 0, fails = 0, same = 0, both_reject = 0, strict = 0, unsup = 0, files = 0;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-q")) { quiet = 1; continue; }
    if (!strcmp(argv[i], "-v")) { verbose = 1; continue; }
    size_t n; uint8_t *src = slurp(argv[i], &n);
    if (!src) { printf("cannot read %s\n", argv[i]); fails++; continue; }
    files++;
    uint8_t info[64];
    uint64_t ir = clever_jpeg_info(src, n, info, 64);
    uint64_t wsn = clever_jpeg_decode_ws_size(src, n);
    for (int fmt = 0; fmt < 3; fmt++) {
      int bpp = fmt == 0 ? 3 : fmt == 1 ? 4 : 1;
      uint8_t *ref = NULL; unsigned w = 0, h = 0; int unsupported = 0;
      int rr = ref_decode(src, n, fmt, &ref, &w, &h, &unsupported, 1);
      uint64_t cr; uint8_t *out = NULL; uint8_t *ws = NULL; size_t on = 0;
      if (clever_jpeg_is_error(wsn)) cr = wsn;
      else {
        uint64_t iw, ih; memcpy(&iw, info, 8); memcpy(&ih, info + 8, 8);
        if (clever_jpeg_is_error(ir)) { printf("FAIL %s: ws_size ok but info fails\n", argv[i]); fails++; free(ref); break; }
        on = (size_t)iw * ih * bpp;
        out = malloc(on + 1); ws = malloc(wsn + 1);
        memset(ws, 0xA5, wsn);
        cr = clever_jpeg_decode(out, on, src, n, fmt, ws, wsn);
        if (!clever_jpeg_is_error(cr)) {
          if (cr != on) { printf("FAIL %s fmt %d: returned %llu, expected %zu\n", argv[i], fmt, (unsigned long long)cr, on); fails++; }
          // one byte less of either buffer is refused; the workspace's contents do not matter
          uint8_t *out2 = malloc(on + 1); memset(ws, 0x3C, wsn);
          if (!clever_jpeg_is_error(clever_jpeg_decode(out2, on, src, n, fmt, ws, wsn - 1)) ||
              (on > 0 && !clever_jpeg_is_error(clever_jpeg_decode(out2, on - 1, src, n, fmt, ws, wsn)))) {
            printf("FAIL %s fmt %d: a short buffer was accepted\n", argv[i], fmt); fails++;
          }
          uint64_t c2 = clever_jpeg_decode(out2, on, src, n, fmt, ws, wsn);
          if (c2 != cr || memcmp(out, out2, on)) { printf("FAIL %s fmt %d: depends on the workspace's contents\n", argv[i], fmt); fails++; }
          free(out2);
        }
      }
      int cerr = clever_jpeg_is_error(cr);
      unsigned code = (unsigned)clever_jpeg_error_code(cr);
      if (rr == 2) {
        if (!cerr) { printf("FAIL %s fmt %d: libjpeg-turbo rejects, Clever accepts\n", argv[i], fmt); fails++; }
        else if (fmt == 0) both_reject++;
      } else if (cerr) {
        if (code == 21 && unsupported) { if (fmt == 0) { unsup++; if (verbose) printf("unsupported: %s\n", argv[i]); } }
        else if (rr == 1 || code != 21) { if (fmt == 0) { strict++; if (verbose) printf("strict (%u, libjpeg %s): %s\n", code, rr ? "warns" : "clean", argv[i]); } }
        else { printf("FAIL %s fmt %d: Clever says unsupported (21) for a file libjpeg-turbo decodes\n", argv[i], fmt); fails++; }
      } else if (rr == 1) {
        printf("FAIL %s fmt %d: libjpeg-turbo warns, Clever accepts\n", argv[i], fmt); fails++;
      } else {
        int ok = on == (size_t)w * h * bpp && !memcmp(out, ref, on);
        if (!ok && on == (size_t)w * h * bpp) {
          // an incomplete progression: libjpeg smooths blocks unless told not to
          uint8_t *ref2 = NULL; int u2;
          if (ref_decode(src, n, fmt, &ref2, &w, &h, &u2, 0) == 0 && !memcmp(out, ref2, on)) ok = 1;
          free(ref2);
        }
        if (ok) { if (fmt == 0) same++; }
        else {
          fails++;
          size_t d = 0; while (d < on && out[d] == ref[d]) d++;
          size_t nd = 0; int maxd = 0;
          for (size_t k = 0; k < on && on == (size_t)w * h * bpp; k++) if (out[k] != ref[k]) { nd++; int e = abs(out[k] - ref[k]); if (e > maxd) maxd = e; }
          printf("FAIL %s fmt %d: differs (%ux%u) first at byte %zu = pixel (%zu, %zu) ch %zu: clever %d ref %d; %zu bytes differ, max %d\n",
                 argv[i], fmt, w, h, d, w ? (d / bpp) % w : 0, w ? (d / bpp) / w : 0, d % bpp, d < on ? out[d] : -1, d < on ? ref[d] : -1, nd, maxd);
        }
      }
      free(ref); free(out); free(ws);
    }
    free(src);
  }
  printf("jcheck: %d files: %d identical to libjpeg-turbo, %d rejected by both, %d strict rejections, %d unsupported, %d FAILED\n",
         files, same, both_reject, strict, unsup, fails);
  (void)quiet;
  return fails != 0;
}
