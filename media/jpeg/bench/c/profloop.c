// Decodes (or encodes at quality 85) one image in a loop for SECONDS, for bench/prof.sh.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include "clever_jpeg.h"
int main(int argc, char **argv) {
  if (argc < 4) return 2;
  FILE *f = fopen(argv[2], "rb"); if (!f) return 1;
  fseek(f, 0, SEEK_END); size_t n = ftell(f); rewind(f); uint8_t *s = malloc(n), info[64]; if (fread(s, 1, n, f) != n) return 1;
  if (clever_jpeg_is_error(clever_jpeg_info(s, n, info, 64))) return 1;
  uint64_t v[8]; memcpy(v, info, 64);
  int sub = v[4] == 2 ? (v[5] == 2 ? 2 : 1) : 0; uint32_t fmt = v[2] == 1 ? 2 : 0; size_t pn = v[0] * v[1] * (fmt ? 1 : 3);
  size_t cap = clever_jpeg_encode_bound(v[0], v[1], fmt, sub), wn = clever_jpeg_encode_ws_size(v[0], v[1], fmt, sub);
  uint8_t *px = malloc(pn), *ws = malloc(v[6]), *out = malloc(cap), *we = malloc(wn);
  time_t end = time(0) + atoi(argv[3]);
  do { if (argv[1][0] == 'd') clever_jpeg_decode(px, pn, s, n, fmt, ws, v[6]); else { if (!px[0]) clever_jpeg_decode(px, pn, s, n, fmt, ws, v[6]); clever_jpeg_encode(out, cap, px, pn, v[0], v[1], fmt, 85, sub, 0, we, wn); } } while (time(0) < end);
  return 0;
}
