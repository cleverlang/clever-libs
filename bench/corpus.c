/* The synthetic benchmark images, written by libjpeg-turbo: deterministic content of the
 * kinds JPEG is used for, at the settings cameras, phones and the web use.
 *
 *   corpus OUTDIR
 *
 *   photo-1080p-q85-420        photographic (smooth fields, edges, sensor-like noise), the common web setting
 *   photo-1080p-q95-444        high quality, no subsampling
 *   photo-1080p-q75-422        4:2:2
 *   photo-1080p-q50-420        low quality: sparse blocks
 *   photo-1080p-q85-420-prog   progressive (libjpeg's default scan script)
 *   photo-1080p-q85-420-rst    a restart marker after every MCU row
 *   photo-4k-q90-420           3840x2160
 *   ui-1080p-q90-444           screenshot-like: flat panels, borders, text-like glyph rows
 *   ui-1080p-q85-420
 *   gray-2048-q85              one component
 *   thumb-256-q85-420          a small image (per-call overhead)
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <jpeglib.h>

static uint64_t rs = 0x2545F4914F6CDD1Dull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 16); }
static uint8_t clamp8(double v) { return v < 0 ? 0 : v > 255 ? 255 : (uint8_t)v; }

/* a smooth field in [0, 1]: a few low-frequency waves */
static double field(double x, double y, int k) {
  return 0.5 + 0.18 * sin(x * (0.0031 + 0.0007 * k) + y * 0.0023 + k) + 0.14 * cos(y * (0.0041 + 0.0005 * k) - x * 0.0017) +
         0.08 * sin((x + y) * 0.013 + 2 * k) + 0.05 * sin(x * 0.051 - y * 0.037 + k);
}

/* photographic: smooth color fields, some hard edges (objects), fine texture in places, noise */
static uint8_t *photo(int w, int h, int ch) {
  uint8_t *p = malloc((size_t)w * h * ch);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      double edge = ((x / 97 + y / 61) % 5 == 0) ? 0.22 : 0.0;
      double tex = ((x / 311 + y / 173) % 3 == 0) ? 0.06 * sin(x * 1.3) * cos(y * 1.7) : 0.0;
      for (int c = 0; c < ch; c++) {
        double v = field(x, y, c) + edge * (c == 1 ? -1 : 1) + tex;
        double noise = ((int)(rnd() % 13) - 6) / 255.0;
        p[((size_t)y * w + x) * ch + c] = clamp8((v + noise) * 255.0);
      }
    }
  return p;
}

/* screenshot-like: panels of flat color, 1-pixel borders, rows of text-like glyphs */
static uint8_t *ui(int w, int h) {
  uint8_t *p = malloc((size_t)w * h * 3);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      int px = x / 240, py = y / 135;
      uint8_t r = (uint8_t)(235 - 9 * ((px + py) % 4)), g = (uint8_t)(238 - 7 * ((px * 3 + py) % 5)), b = (uint8_t)(242 - 5 * (py % 3));
      if (x % 240 == 0 || y % 135 == 0) { r = g = b = 180; }
      int gx = x % 240, gy = y % 135;
      if (gy > 20 && gy < 120 && (gy - 20) % 16 < 9 && gx > 16 && gx < 220) {
        uint32_t hsh = (uint32_t)((x / 7) * 2654435761u) ^ (uint32_t)((y / 16) * 40503u) ^ (uint32_t)(px * 97 + py * 13);
        int col = x % 7, row = (gy - 20) % 16;
        if (col < 5 && ((hsh >> ((col + row * 5) % 23)) & 1)) { r = 40; g = 44; b = 52; }
      }
      uint8_t *q = p + ((size_t)y * w + x) * 3;
      q[0] = r; q[1] = g; q[2] = b;
    }
  return p;
}

static void write_jpeg(const char *dir, const char *name, int w, int h, int ch, const uint8_t *px, int quality, int hs, int vs,
                       int progressive, int restart_rows) {
  char path[4096];
  snprintf(path, sizeof path, "%s/%s.jpg", dir, name);
  FILE *f = fopen(path, "wb");
  if (!f) { perror(path); exit(1); }
  struct jpeg_compress_struct c;
  struct jpeg_error_mgr em;
  c.err = jpeg_std_error(&em);
  jpeg_create_compress(&c);
  jpeg_stdio_dest(&c, f);
  c.image_width = w; c.image_height = h; c.input_components = ch;
  c.in_color_space = ch == 3 ? JCS_RGB : JCS_GRAYSCALE;
  jpeg_set_defaults(&c);
  jpeg_set_quality(&c, quality, TRUE);
  if (ch == 3) { c.comp_info[0].h_samp_factor = hs; c.comp_info[0].v_samp_factor = vs; }
  if (progressive) jpeg_simple_progression(&c);
  if (restart_rows) c.restart_in_rows = restart_rows;
  jpeg_start_compress(&c, TRUE);
  while (c.next_scanline < c.image_height) {
    JSAMPROW row = (JSAMPROW)(px + (size_t)c.next_scanline * w * ch);
    jpeg_write_scanlines(&c, &row, 1);
  }
  jpeg_finish_compress(&c);
  jpeg_destroy_compress(&c);
  fclose(f);
  printf("%s\n", path);
}

int main(int argc, char **argv) {
  if (argc != 2) { fprintf(stderr, "usage: corpus OUTDIR\n"); return 2; }
  const char *d = argv[1];
  uint8_t *p = photo(1920, 1080, 3);
  write_jpeg(d, "photo-1080p-q85-420", 1920, 1080, 3, p, 85, 2, 2, 0, 0);
  write_jpeg(d, "photo-1080p-q95-444", 1920, 1080, 3, p, 95, 1, 1, 0, 0);
  write_jpeg(d, "photo-1080p-q75-422", 1920, 1080, 3, p, 75, 2, 1, 0, 0);
  write_jpeg(d, "photo-1080p-q50-420", 1920, 1080, 3, p, 50, 2, 2, 0, 0);
  write_jpeg(d, "photo-1080p-q85-420-prog", 1920, 1080, 3, p, 85, 2, 2, 1, 0);
  write_jpeg(d, "photo-1080p-q85-420-rst", 1920, 1080, 3, p, 85, 2, 2, 0, 1);
  free(p);
  p = photo(3840, 2160, 3);
  write_jpeg(d, "photo-4k-q90-420", 3840, 2160, 3, p, 90, 2, 2, 0, 0);
  free(p);
  p = ui(1920, 1080);
  write_jpeg(d, "ui-1080p-q90-444", 1920, 1080, 3, p, 90, 1, 1, 0, 0);
  write_jpeg(d, "ui-1080p-q85-420", 1920, 1080, 3, p, 85, 2, 2, 0, 0);
  free(p);
  p = photo(2048, 2048, 1);
  write_jpeg(d, "gray-2048-q85", 2048, 2048, 1, p, 85, 1, 1, 0, 0);
  free(p);
  p = photo(256, 256, 3);
  write_jpeg(d, "thumb-256-q85-420", 256, 256, 3, p, 85, 2, 2, 0, 0);
  free(p);
  return 0;
}
