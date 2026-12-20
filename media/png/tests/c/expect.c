/* The expected outputs for the wasm checks, from libpng: for each PNG, EXPECTDIR/NAME.raw
 * (libpng's default output, deinterlaced, padding bits 0) and EXPECTDIR/NAME.rgba (expand,
 * strip_16, gray_to_rgb, add_alpha). A PNG libpng rejects gets neither file.
 *   expect EXPECTDIR FILE.png... */
#include <png.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int libpng_decode(const uint8_t *buf, size_t n, int rgba, uint8_t **out, size_t *outn);  /* pngcheck.c */

int main(int argc, char **argv) {
  int written = 0;
  for (int a = 2; a < argc; a++) {
    FILE *f = fopen(argv[a], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END);
    size_t n = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(n + 1);
    if (fread(b, 1, n, f) != n) return 2;
    fclose(f);
    const char *base = strrchr(argv[a], '/');
    base = base ? base + 1 : argv[a];
    for (int fmt = 0; fmt < 2; fmt++) {
      uint8_t *o; size_t on;
      if (libpng_decode(b, n, fmt, &o, &on)) continue;
      char path[4096];
      snprintf(path, sizeof path, "%s/%s.%s", argv[1], base, fmt ? "rgba" : "raw");
      FILE *w = fopen(path, "wb");
      fwrite(o, 1, on, w);
      fclose(w);
      free(o);
      written++;
    }
    free(b);
  }
  printf("expect: %d files from libpng %s\n", written, PNG_LIBPNG_VER_STRING);
  return 0;
}
