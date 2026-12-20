/* The decoder against libpng on the corpus: each PNG is decoded by libpng (its default
 * output, and expanded to RGBA8 with png_set_expand + strip_16 + gray_to_rgb + add_alpha)
 * and by clever_png_decode in FMT_RAW and FMT_RGBA8, into exact-size buffers with a
 * workspace of exactly clever_png_decode_ws_size bytes. The pixels must be byte for byte
 * libpng's; one byte less of destination or of workspace must fail.
 *
 *   pngcheck [-q] FILE.png...
 *
 * Exit 1 on any difference. libpng: the Homebrew build (PNG_LIBPNG_VER_STRING).
 */
#include <png.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "png_clever.h"

typedef struct { const uint8_t *p; size_t n, at; } reader;

static void rd(png_structp png, png_bytep out, png_size_t k) {
  reader *r = png_get_io_ptr(png);
  if (k > r->n - r->at) png_error(png, "read past the end");
  memcpy(out, r->p + r->at, k);
  r->at += k;
}

static void on_error(png_structp png, png_const_charp msg) { (void)msg; longjmp(png_jmpbuf(png), 1); }
static void on_warning(png_structp png, png_const_charp msg) { (void)png; (void)msg; }

/* libpng's decode of buf: 0 and *out (malloc'd), *outn; or 1 when libpng rejects it. */
int libpng_decode(const uint8_t *buf, size_t n, int rgba, uint8_t **out, size_t *outn) {
  png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, on_error, on_warning);
  png_infop info = png_create_info_struct(png);
  uint8_t *volatile img = NULL;
  png_bytep *volatile rows = NULL;
  if (setjmp(png_jmpbuf(png))) {
    free(img); free(rows);
    png_destroy_read_struct(&png, &info, NULL);
    return 1;
  }
  reader r = {buf, n, 0};
  png_set_read_fn(png, &r, rd);
  png_read_info(png, info);
  if (rgba) {
    png_set_expand(png);
    png_set_strip_16(png);
    png_set_gray_to_rgb(png);
    png_set_add_alpha(png, 0xff, PNG_FILLER_AFTER);
  }
  png_set_interlace_handling(png);
  png_read_update_info(png, info);
  size_t rb = png_get_rowbytes(png, info), h = png_get_image_height(png, info);
  img = calloc(rb * h + 1, 1);   /* libpng keeps the bits after a row's last pixel: zeros */
  rows = malloc(sizeof(png_bytep) * h);
  for (size_t y = 0; y < h; y++) rows[y] = img + y * rb;
  png_read_image(png, rows);
  png_read_end(png, NULL);
  free(rows);
  png_destroy_read_struct(&png, &info, NULL);
  *out = img;
  *outn = rb * h;
  return 0;
}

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
  int quiet = argc > 1 && strcmp(argv[1], "-q") == 0;
  long ok = 0, bad = 0;
  for (int a = 1 + quiet; a < argc; a++) {
    size_t n;
    uint8_t *src = slurp(argv[a], &n);
    if (!src) { printf("cannot read %s\n", argv[a]); return 2; }
    int fail = 0;
    for (int fmt = 0; fmt < 2; fmt++) {
      uint8_t *want = NULL;
      size_t wn = 0;
      int lerr = libpng_decode(src, n, fmt, &want, &wn);
      uint64_t wsz = clever_png_decode_ws_size(src, n, (uint32_t)fmt);
      if (lerr) {
        if (!clever_png_is_error(wsz)) {
          uint8_t *ws = malloc(wsz), *dst = malloc(1 << 20);
          uint64_t r = clever_png_decode(dst, 1 << 20, src, n, (uint32_t)fmt, ws, wsz);
          if (!clever_png_is_error(r)) { printf("DIFF %s fmt %d: libpng rejects, clever decodes\n", argv[a], fmt); fail = 1; }
          free(ws); free(dst);
        }
        continue;
      }
      if (clever_png_is_error(wsz)) {
        printf("DIFF %s fmt %d: clever rejects (ws size: error %llu)\n", argv[a], fmt, (unsigned long long)clever_png_error_code(wsz));
        fail = 1; free(want); continue;
      }
      uint8_t *ws = malloc(wsz), *dst = malloc(wn + 1);
      uint64_t r = clever_png_decode(dst, wn, src, n, (uint32_t)fmt, ws, wsz);
      if (clever_png_is_error(r)) {
        printf("DIFF %s fmt %d: clever error %llu\n", argv[a], fmt, (unsigned long long)clever_png_error_code(r));
        fail = 1;
      } else if (r != wn || memcmp(dst, want, wn) != 0) {
        size_t at = 0;
        while (at < wn && dst[at] == want[at]) at++;
        printf("DIFF %s fmt %d: %llu bytes (libpng %zu), first difference at %zu\n", argv[a], fmt, (unsigned long long)r, wn, at);
        fail = 1;
      } else {
        if (wn > 0 && !clever_png_is_error(clever_png_decode(dst, wn - 1, src, n, (uint32_t)fmt, ws, wsz))) {
          printf("DIFF %s fmt %d: decoded into one byte less\n", argv[a], fmt); fail = 1;
        }
        if (!clever_png_is_error(clever_png_decode(dst, wn, src, n, (uint32_t)fmt, ws, wsz - 1))) {
          printf("DIFF %s fmt %d: decoded with one byte less of workspace\n", argv[a], fmt); fail = 1;
        }
      }
      free(ws); free(dst); free(want);
    }
    free(src);
    if (fail) bad++; else ok++;
  }
  printf("pngcheck: %ld PNGs identical to libpng %s (RAW and RGBA8), %ld differ\n", ok, PNG_LIBPNG_VER_STRING, bad);
  return bad != 0;
}
