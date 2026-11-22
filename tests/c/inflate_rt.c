/* The inflater on zlib's streams: inputs of several kinds and sizes compressed by zlib at
 * levels 0..9 with each strategy (default, filtered, Huffman only, RLE, fixed), raw and
 * zlib-wrapped, and memLevel 1 (many small blocks); each must decode to the input into an
 * exact-size buffer and fail one byte short.
 *   inflate_rt [--quick]     (--quick: inputs up to 100,000 bytes) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "png_clever.h"

static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }

static void fill(uint8_t *b, size_t n, int kind) {
  for (size_t i = 0; i < n; i++) {
    switch (kind) {
      case 0: b[i] = (uint8_t)rnd(); break;                                  /* incompressible */
      case 1: b[i] = (uint8_t)(rnd() % 4); break;                            /* few symbols */
      case 2: b[i] = i ? (rnd() % 16 ? b[i - 1] : (uint8_t)rnd()) : 0; break; /* runs */
      case 3: b[i] = (uint8_t)"the quick brown fox jumps over the lazy dog "[(i * 7 + rnd() % 3) % 44]; break;
      case 4: b[i] = (uint8_t)((i % 3 == 0 ? i / 3 : i % 251) + (rnd() % 8 == 0)); break; /* pixel-like */
      default: b[i] = i >= 7 && rnd() % 4 ? b[i - 1 - rnd() % 7] : (uint8_t)rnd(); break; /* short distances */
    }
  }
}

static int check(const uint8_t *in, size_t n, const uint8_t *z, size_t zn, int raw, uint8_t *out, uint8_t *ws, size_t wsz, const char *what) {
  uint64_t r = raw ? clever_deflate_decompress(out, n, z, zn, ws, wsz) : clever_zlib_decompress(out, n, z, zn, ws, wsz);
  if (clever_png_is_error(r) || r != n || memcmp(out, in, n)) {
    printf("FAIL %s n=%zu: %s %llu\n", what, n, clever_png_is_error(r) ? "error" : "size", (unsigned long long)(clever_png_is_error(r) ? clever_png_error_code(r) : r));
    return 1;
  }
  if (n > 0) {
    r = raw ? clever_deflate_decompress(out, n - 1, z, zn, ws, wsz) : clever_zlib_decompress(out, n - 1, z, zn, ws, wsz);
    if (!clever_png_is_error(r)) { printf("FAIL %s n=%zu: one byte short decoded\n", what, n); return 1; }
  }
  return 0;
}

int main(int argc, char **argv) {
  size_t sizes[] = {0, 1, 2, 3, 7, 15, 16, 17, 100, 258, 259, 1000, 4096, 32768, 32769, 65536, 100000, 1 << 20, 3 << 20};
  int nsizes = sizeof sizes / sizeof sizes[0];
  if (argc > 1 && strcmp(argv[1], "--quick") == 0) nsizes -= 2;
  size_t wsz = clever_inflate_ws_size();
  uint8_t *ws = malloc(wsz);
  int strategies[] = {Z_DEFAULT_STRATEGY, Z_FILTERED, Z_HUFFMAN_ONLY, Z_RLE, Z_FIXED};
  long streams = 0, bad = 0;
  for (int si = 0; si < nsizes; si++) {
    size_t n = sizes[si];
    size_t zcap = 2 * n + 4096; uint8_t *in = malloc(n + 1), *out = malloc(n + 1), *z = malloc(zcap);
    for (int kind = 0; kind < 6; kind++) {
      fill(in, n, kind);
      for (int lv = 0; lv <= 9; lv++)
        for (int st = 0; st < 5; st++)
          for (int raw = 0; raw < 2; raw++)
            for (int mem = 0; mem < 2; mem++) {
              if (mem && (lv % 3 != 1 || st != 0)) continue;
              z_stream s; memset(&s, 0, sizeof s);
              deflateInit2(&s, lv, Z_DEFLATED, raw ? -15 : 15, mem ? 1 : 8, strategies[st]);
              s.next_in = in; s.avail_in = (uInt)n; s.next_out = z; s.avail_out = (uInt)zcap;
              if (deflate(&s, Z_FINISH) != Z_STREAM_END) { printf("zlib failed\n"); return 2; }
              size_t zn = s.total_out;
              deflateEnd(&s);
              char what[96];
              snprintf(what, sizeof what, "kind %d level %d strategy %d %s mem %d", kind, lv, st, raw ? "raw" : "zlib", mem ? 1 : 8);
              bad += check(in, n, z, zn, raw, out, ws, wsz, what);
              streams++;
            }
    }
    free(in); free(out); free(z);
  }
  printf("inflate: %ld streams, %ld failures\n", streams, bad);
  return bad != 0;
}
