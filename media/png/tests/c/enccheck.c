/* The PNG encoder: each corpus image, as libpng decodes it (stored layout, palette with
 * tRNS alphas), is encoded by clever_png_encode at levels 0, 1, 6 and 9; libpng must
 * decode the result to the same pixels, palette and alphas, and so must Clever. The
 * output must fit clever_png_encode_bound, and one byte less of destination must fail.
 * Prints the total size against libpng's own encoder (default filters and level 6).
 * With -w DIR it also writes DIR/NAME.png6 (the level-6 output) and, for indexed images,
 * DIR/NAME.pal (the RGBA palette): what the wasm builds must reproduce byte for byte.
 *   enccheck [-w DIR] FILE.png... */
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
typedef struct { uint8_t *p; size_t n, cap; } writer;
static void wr(png_structp png, png_bytep in, png_size_t k) {
  writer *w = png_get_io_ptr(png);
  if (w->n + k > w->cap) { w->cap = (w->n + k) * 2; w->p = realloc(w->p, w->cap); }
  memcpy(w->p + w->n, in, k);
  w->n += k;
}
static void fl(png_structp png) { (void)png; }
static void on_error(png_structp png, png_const_charp msg) { (void)msg; longjmp(png_jmpbuf(png), 1); }
static void on_warning(png_structp png, png_const_charp msg) { (void)png; (void)msg; }

typedef struct { uint32_t w, h; int ct, d; uint8_t *px; size_t rb; uint8_t pal[1024]; int npal; } image;

static int decode(const uint8_t *buf, size_t n, image *im) {
  png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, on_error, on_warning);
  png_infop info = png_create_info_struct(png);
  uint8_t *volatile px = NULL;
  png_bytep *volatile rows = NULL;
  if (setjmp(png_jmpbuf(png))) { free(px); free(rows); png_destroy_read_struct(&png, &info, NULL); return 1; }
  reader r = {buf, n, 0};
  png_set_read_fn(png, &r, rd);
  png_read_info(png, info);
  png_set_interlace_handling(png);
  png_read_update_info(png, info);
  im->w = png_get_image_width(png, info); im->h = png_get_image_height(png, info);
  im->ct = png_get_color_type(png, info); im->d = png_get_bit_depth(png, info);
  im->rb = png_get_rowbytes(png, info);
  px = calloc(im->rb * im->h + 1, 1);
  rows = malloc(sizeof(png_bytep) * im->h);
  for (size_t y = 0; y < im->h; y++) rows[y] = px + y * im->rb;
  png_read_image(png, rows);
  im->npal = 0;
  if (im->ct == PNG_COLOR_TYPE_PALETTE) {
    png_colorp pl; int np; png_bytep ta = NULL; int nt = 0; png_color_16p tc;
    png_get_PLTE(png, info, &pl, &np);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_get_tRNS(png, info, &ta, &nt, &tc);
    for (int i = 0; i < np; i++) {
      im->pal[4 * i] = pl[i].red; im->pal[4 * i + 1] = pl[i].green; im->pal[4 * i + 2] = pl[i].blue;
      im->pal[4 * i + 3] = i < nt ? ta[i] : 255;
    }
    im->npal = np;
  }
  png_read_end(png, NULL);
  free(rows);
  png_destroy_read_struct(&png, &info, NULL);
  im->px = px;
  return 0;
}

static size_t libpng_encode(image *im, writer *w) {
  png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
  png_infop info = png_create_info_struct(png);
  w->n = 0;
  png_set_write_fn(png, w, wr, fl);
  png_set_IHDR(png, info, im->w, im->h, im->d, im->ct, 0, 0, 0);
  if (im->npal) {
    png_color pl[256]; uint8_t ta[256]; int nt = 0;
    for (int i = 0; i < im->npal; i++) { pl[i].red = im->pal[4 * i]; pl[i].green = im->pal[4 * i + 1]; pl[i].blue = im->pal[4 * i + 2]; ta[i] = im->pal[4 * i + 3]; if (ta[i] != 255) nt = i + 1; }
    png_set_PLTE(png, info, pl, im->npal);
    if (nt) png_set_tRNS(png, info, ta, nt, NULL);
  }
  png_write_info(png, info);
  png_bytep *rows = malloc(sizeof(png_bytep) * im->h);
  for (size_t y = 0; y < im->h; y++) rows[y] = im->px + y * im->rb;
  png_write_image(png, rows);
  png_write_end(png, info);
  png_destroy_write_struct(&png, &info);
  free(rows);
  return w->n;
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

static void dump(const char *dir, const char *png, const char *ext, const uint8_t *b, size_t n) {
  char path[4096];
  const char *base = strrchr(png, '/');
  snprintf(path, sizeof path, "%s/%s.%s", dir, base ? base + 1 : png, ext);
  FILE *f = fopen(path, "wb");
  if (f) { fwrite(b, 1, n, f); fclose(f); }
}

int main(int argc, char **argv) {
  long ok = 0, bad = 0;
  const char *wdir = NULL;
  int first = 1;
  if (argc > 2 && strcmp(argv[1], "-w") == 0) { wdir = argv[2]; first = 3; }
  double sizes[4] = {0}, lib = 0;
  int levels[4] = {0, 1, 6, 9};
  writer w = {malloc(1 << 20), 0, 1 << 20};
  for (int a = first; a < argc; a++) {
    size_t n;
    uint8_t *src = slurp(argv[a], &n);
    image im;
    if (!src || decode(src, n, &im)) { free(src); continue; }
    lib += (double)libpng_encode(&im, &w);
    uint64_t wsz = clever_png_encode_ws_size(im.w, im.h, (uint32_t)im.ct, (uint32_t)im.d);
    uint64_t cap = clever_png_encode_bound(im.w, im.h, (uint32_t)im.ct, (uint32_t)im.d, (uint32_t)im.npal);
    uint8_t *ws = malloc(wsz), *out = malloc(cap), *dws = NULL;
    int fail = 0;
    for (int li = 0; li < 4; li++) {
      uint64_t r = clever_png_encode(out, cap, im.px, im.rb * im.h, im.w, im.h, (uint32_t)im.ct, (uint32_t)im.d, im.pal, (uint64_t)im.npal * 4, (uint32_t)levels[li], ws, wsz);
      if (clever_png_is_error(r)) { printf("FAIL %s level %d: error %llu\n", argv[a], levels[li], (unsigned long long)clever_png_error_code(r)); fail = 1; continue; }
      sizes[li] += (double)r;
      if (wdir && levels[li] == 6) {
        dump(wdir, argv[a], "png6", out, r);
        if (im.npal) dump(wdir, argv[a], "pal", im.pal, (size_t)im.npal * 4);
      }
      image back;
      if (decode(out, r, &back) || back.w != im.w || back.h != im.h || back.ct != im.ct || back.d != im.d ||
          memcmp(back.px, im.px, im.rb * im.h) || back.npal != im.npal || memcmp(back.pal, im.pal, (size_t)im.npal * 4)) {
        printf("FAIL %s level %d: libpng decodes it differently\n", argv[a], levels[li]); fail = 1;
      } else free(back.px);
      uint64_t dsz = clever_png_decode_ws_size(out, r, 0);
      dws = realloc(dws, dsz);
      uint8_t *dec = malloc(im.rb * im.h + 1);
      if (clever_png_decode(dec, im.rb * im.h, out, r, 0, dws, dsz) != im.rb * im.h || memcmp(dec, im.px, im.rb * im.h)) {
        printf("FAIL %s level %d: clever decodes it differently\n", argv[a], levels[li]); fail = 1;
      }
      free(dec);
      if (!clever_png_is_error(clever_png_encode(out, r - 1, im.px, im.rb * im.h, im.w, im.h, (uint32_t)im.ct, (uint32_t)im.d, im.pal, (uint64_t)im.npal * 4, (uint32_t)levels[li], ws, wsz))) {
        printf("FAIL %s level %d: fits one byte less\n", argv[a], levels[li]); fail = 1;
      }
    }
    free(ws); free(out); free(dws); free(im.px); free(src);
    if (fail) bad++; else ok++;
  }
  printf("enccheck: %ld images round-trip through libpng and Clever at levels 0, 1, 6, 9; %ld fail\n", ok, bad);
  printf("   total bytes: libpng (level 6) %.0f; clever level 0 %.0f, 1 %.0f, 6 %.0f (%+.2f%%), 9 %.0f\n", lib, sizes[0], sizes[1], sizes[2], 100.0 * (sizes[2] / lib - 1), sizes[3]);
  return bad != 0;
}
