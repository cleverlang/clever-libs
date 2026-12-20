// Native timing of the deflate encoder and the zip reader (development aid, not the gate's
// benchmark: that is bench-clevertools/bench-zip.mjs, Node wasm against fflate).
//   dbench deflate FILE LEVEL [REPS]      ms per call and the size
//   dbench unzip FILE.zip [REPS]          ms per whole-archive extraction
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "clever_zip.h"
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static uint8_t *slurp(const char *p, size_t *n) { FILE *f = fopen(p, "rb"); if (!f) exit(2); fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t *b = malloc(*n + 1); fread(b, 1, *n, f); fclose(f); return b; }
int main(int argc, char **argv) {
  size_t n; uint8_t *src = slurp(argv[2], &n);
  if (!strcmp(argv[1], "deflate")) {
    int level = atoi(argv[3]), reps = argc > 4 ? atoi(argv[4]) : 5;
    uint64_t cap = clever_zip_deflate_bound(n); uint8_t *dst = malloc(cap), *ws = malloc(clever_zip_deflate_ws_size());
    uint8_t *back = malloc(n + 1024), *iws = malloc(clever_zip_inflate_ws_size());
    double best = 1e9; uint64_t r = 0;
    for (int k = 0; k < reps; k++) { double t0 = now(); r = clever_zip_deflate(dst, cap, src, n, level, ws, clever_zip_deflate_ws_size()); double t = now() - t0; if (t < best) best = t; }
    if (clever_zip_is_error(r)) { printf("error %llu\n", (unsigned long long)clever_zip_error_code(r)); return 1; }
    uint64_t m = clever_zip_inflate(back, n, dst, r, iws, clever_zip_inflate_ws_size());
    if (m != n || memcmp(back, src, n)) { printf("ROUNDTRIP FAILED\n"); return 1; }
    printf("L%d %8.2f ms %10llu bytes (%.4f)\n", level, best, (unsigned long long)r, (double)r / n);
  } else {
    int reps = argc > 3 ? atoi(argv[3]) : 20;
    uint8_t st[64], info[128]; uint8_t *ws = malloc(clever_zip_inflate_ws_size());
    uint64_t count = clever_zip_open(src, n, st, 64);
    size_t cap = 0; uint64_t pos = clever_zip_first(st, 64);
    for (uint64_t i = 0; i < count; i++) { pos = clever_zip_next(src, n, st, 64, pos, 0, info, 128); uint64_t us; memcpy(&us, info + 56, 8); cap += us + 64; }
    uint8_t *dst = malloc(cap + 1024); double best = 1e9;
    for (int k = 0; k < reps; k++) {
      double t0 = now(); pos = clever_zip_first(st, 64); size_t at = 0;
      for (uint64_t i = 0; i < count; i++) {
        pos = clever_zip_next(src, n, st, 64, pos, 0, info, 128);
        uint64_t r = clever_zip_extract(dst + at, cap + 1024 - at, src, n, info, 128, ws, clever_zip_inflate_ws_size());
        if (clever_zip_is_error(r)) { printf("error %llu\n", (unsigned long long)clever_zip_error_code(r)); return 1; }
        at += r + 64;
      }
      double t = now() - t0; if (t < best) best = t;
    }
    printf("unzip %llu entries %8.3f ms\n", (unsigned long long)count, best);
  }
  return 0;
}
