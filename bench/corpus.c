/* The synthetic benchmark images, written by libpng with its defaults (zlib level 6, the
 * adaptive filter heuristic, 8 KiB IDAT chunks): deterministic content of the kinds PNG is
 * used for.
 *
 *   corpus OUTDIR
 *
 *   ui-1920x1080-rgba        screenshot-like: flat panels, borders, text-like glyph rows
 *   ui-2560x1440-rgb         the same, RGB
 *   photo-1920x1080-rgb      photographic: smooth fields plus sensor-like noise
 *   photo-3840x2160-rgba     the same at 4K, with an alpha gradient
 *   adam7-1920x1080-rgb      the photo, interlaced
 *   sprite-512x512-pal8      pixel art: 8-bit palette of 48 colors, tRNS
 *   gray16-1024x1024         a smooth 16-bit gray field with noise
 *   icon-256x256-rgba        a small RGBA image (per-call overhead)
 */
#include <math.h>
#include <png.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t rs = 0x2545F4914F6CDD1Dull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 16); }

static void write_png(const char *dir, const char *name, int w, int h, int depth, int ct, int interlace,
                      const uint8_t *px, const png_color *pal, int npal, const uint8_t *trns, int ntrns) {
  char path[4096];
  snprintf(path, sizeof path, "%s/%s.png", dir, name);
  FILE *f = fopen(path, "wb");
  png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
  png_infop info = png_create_info_struct(png);
  png_init_io(png, f);
  png_set_IHDR(png, info, (png_uint_32)w, (png_uint_32)h, depth, ct, interlace, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
  if (pal) png_set_PLTE(png, info, pal, npal);
  if (trns) png_set_tRNS(png, info, trns, ntrns, NULL);
  png_write_info(png, info);
  int ch = ct == 2 ? 3 : ct == 6 ? 4 : ct == 4 ? 2 : 1;
  size_t rb = (size_t)w * (size_t)ch * (size_t)depth / 8;
  png_bytep *rows = malloc(sizeof(png_bytep) * (size_t)h);
  for (int y = 0; y < h; y++) rows[y] = (png_bytep)px + (size_t)y * rb;
  png_write_image(png, rows);
  png_write_end(png, info);
  png_destroy_write_struct(&png, &info);
  fclose(f);
  free(rows);
}

/* a smooth field in [0, 1]: a few low-frequency waves */
static double field(double x, double y, int k) {
  return 0.5 + 0.18 * sin(x * (0.0031 + 0.0007 * k) + y * 0.0023 + k) + 0.14 * cos(y * (0.0041 + 0.0005 * k) - x * 0.0017) +
         0.08 * sin((x + y) * 0.013 + 2 * k) + 0.05 * sin(x * 0.051 - y * 0.037 + k);
}

static uint8_t clamp8(double v) { return v < 0 ? 0 : v > 255 ? 255 : (uint8_t)v; }

static uint8_t *photo(int w, int h, int ch) {
  uint8_t *p = malloc((size_t)w * h * ch);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++)
      for (int c = 0; c < ch; c++) {
        size_t at = ((size_t)y * w + x) * ch + c;
        if (c == 3) p[at] = clamp8(255.0 * (0.6 + 0.4 * (double)x / w) + (rnd() % 3) - 1);
        else p[at] = clamp8(255.0 * field(x, y, c) + (double)(rnd() % 7) - 3.0);
      }
  return p;
}

static uint8_t *ui(int w, int h, int ch) {
  uint8_t *p = malloc((size_t)w * h * ch);
  const uint8_t bg[4] = {236, 238, 241, 255}, panel[4] = {255, 255, 255, 255}, border[4] = {200, 204, 210, 255},
                ink[4] = {34, 38, 46, 255}, accent[4] = {0, 122, 255, 255};
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const uint8_t *c = bg;
      int pxl = x % 640, pyl = y % 400;
      if (pxl > 20 && pxl < 620 && pyl > 30 && pyl < 380) {
        c = panel;
        if (pxl == 21 || pxl == 619 || pyl == 31 || pyl == 379) c = border;
        else if (pyl > 40 && pyl < 64) c = pyl > 44 && pyl < 60 && pxl > 30 && pxl < 30 + (y / 400 * 97 + x / 640 * 53) % 400 ? accent : panel;
        else if ((pyl - 70) % 18 < 12 && pyl > 70 && pxl > 36 && pxl < 560) {
          /* a text line: glyphs of 7 px with 2 px gaps, pseudo-random strokes */
          int gx = (pxl - 36) / 9, gy = (pyl - 70) % 18, line = (pyl - 70) / 18;
          uint32_t g = (uint32_t)(gx * 2654435761u ^ line * 40503u ^ (x / 640) * 97u ^ (y / 400) * 31u);
          int col = (pxl - 36) % 9;
          if (col < 7 && ((g >> ((gy * 3 + col) % 29)) & 1) && (g % 11 != 0)) c = ink;
        }
      }
      for (int k = 0; k < ch; k++) p[((size_t)y * w + x) * ch + k] = c[k];
    }
  /* a gradient bar */
  for (int y = h - 60; y < h - 20 && y >= 0; y++)
    for (int x = 0; x < w; x++)
      for (int k = 0; k < (ch < 3 ? ch : 3); k++) p[((size_t)y * w + x) * ch + k] = (uint8_t)(x * 255 / w * (k + 1) / 3);
  return p;
}

int main(int argc, char **argv) {
  const char *d = argv[1];
  uint8_t *p;
  p = ui(1920, 1080, 4); write_png(d, "ui-1920x1080-rgba", 1920, 1080, 8, PNG_COLOR_TYPE_RGBA, 0, p, NULL, 0, NULL, 0); free(p);
  p = ui(2560, 1440, 3); write_png(d, "ui-2560x1440-rgb", 2560, 1440, 8, PNG_COLOR_TYPE_RGB, 0, p, NULL, 0, NULL, 0); free(p);
  p = photo(1920, 1080, 3);
  write_png(d, "photo-1920x1080-rgb", 1920, 1080, 8, PNG_COLOR_TYPE_RGB, 0, p, NULL, 0, NULL, 0);
  write_png(d, "adam7-1920x1080-rgb", 1920, 1080, 8, PNG_COLOR_TYPE_RGB, PNG_INTERLACE_ADAM7, p, NULL, 0, NULL, 0);
  free(p);
  p = photo(3840, 2160, 4); write_png(d, "photo-3840x2160-rgba", 3840, 2160, 8, PNG_COLOR_TYPE_RGBA, 0, p, NULL, 0, NULL, 0); free(p);
  p = photo(256, 256, 4); write_png(d, "icon-256x256-rgba", 256, 256, 8, PNG_COLOR_TYPE_RGBA, 0, p, NULL, 0, NULL, 0); free(p);
  {
    png_color pal[48];
    uint8_t trns[48];
    for (int i = 0; i < 48; i++) {
      pal[i].red = (uint8_t)(rnd()); pal[i].green = (uint8_t)(rnd()); pal[i].blue = (uint8_t)(rnd());
      trns[i] = i == 0 ? 0 : 255;
    }
    p = malloc(512 * 512);
    for (int y = 0; y < 512; y++)
      for (int x = 0; x < 512; x++) {
        int tile = (x / 32) + (y / 32) * 16, cx = x % 32, cy = y % 32;
        uint32_t s = (uint32_t)tile * 2654435761u;
        int inside = (cx - 16) * (cx - 16) + (cy - 16) * (cy - 16) < (int)(60 + s % 140);
        p[y * 512 + x] = inside ? (uint8_t)(1 + (s >> 8) % 47 + ((cx / 4 + cy / 4) % 2)) % 48 : 0;
      }
    write_png(d, "sprite-512x512-pal8", 512, 512, 8, PNG_COLOR_TYPE_PALETTE, 0, p, pal, 48, trns, 48);
    free(p);
  }
  {
    p = malloc(1024 * 1024 * 2);
    for (int y = 0; y < 1024; y++)
      for (int x = 0; x < 1024; x++) {
        int v = (int)(65535.0 * field(x * 2, y * 2, 1)) + (int)(rnd() % 64) - 32;
        v = v < 0 ? 0 : v > 65535 ? 65535 : v;
        p[(y * 1024 + x) * 2] = (uint8_t)(v >> 8);
        p[(y * 1024 + x) * 2 + 1] = (uint8_t)v;
      }
    write_png(d, "gray16-1024x1024", 1024, 1024, 16, PNG_COLOR_TYPE_GRAY, 0, p, NULL, 0, NULL, 0);
    free(p);
  }
  printf("corpus: 8 PNGs in %s\n", d);
  return 0;
}
