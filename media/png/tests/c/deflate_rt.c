/* The compressor: inputs of several kinds and sizes at levels 0..9, raw and zlib-wrapped.
 * Each stream must decode to its input through zlib (uncompress / inflate with
 * windowBits -15) and through Clever's inflater; it must fit clever_deflate_bound, and one
 * byte less of destination than the stream's size must fail. The output must not depend
 * on the workspace's previous contents (each input is compressed twice, the workspace
 * filled with different garbage).
 *   deflate_rt */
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
      case 0: b[i] = (uint8_t)rnd(); break;
      case 1: b[i] = (uint8_t)(rnd() % 4); break;
      case 2: b[i] = i ? (rnd() % 16 ? b[i - 1] : (uint8_t)rnd()) : 0; break;
      case 3: b[i] = (uint8_t)"the quick brown fox jumps over the lazy dog "[(i * 7 + rnd() % 3) % 44]; break;
      case 4: b[i] = (uint8_t)((i % 3 == 0 ? i / 3 : i % 251) + (rnd() % 8 == 0)); break;
      case 5: b[i] = 0; break;
      default: b[i] = i >= 7 && rnd() % 4 ? b[i - 1 - rnd() % 7] : (uint8_t)rnd(); break;
    }
  }
}

static int zlib_check(const uint8_t *z, size_t zn, int raw, const uint8_t *in, size_t n, uint8_t *out) {
  z_stream s; memset(&s, 0, sizeof s);
  inflateInit2(&s, raw ? -15 : 15);
  s.next_in = (uint8_t *)z; s.avail_in = (uInt)zn; s.next_out = out; s.avail_out = (uInt)(n + 16);
  int r = inflate(&s, Z_FINISH);
  size_t got = s.total_out;
  inflateEnd(&s);
  return r == Z_STREAM_END && got == n && memcmp(out, in, n) == 0 && s.avail_in == 0;
}

int main(void) {
  size_t sizes[] = {0, 1, 2, 3, 4, 7, 100, 258, 259, 1000, 4096, 32768, 32771, 70000, 300000, 1 << 21};
  int ns = sizeof sizes / sizeof sizes[0];
  size_t ewsz = clever_deflate_ws_size(), iwsz = clever_inflate_ws_size();
  uint8_t *ew = malloc(ewsz), *iw = malloc(iwsz);
  long streams = 0, bad = 0;
  for (int si = 0; si < ns; si++) {
    size_t n = sizes[si], cap = (size_t)clever_deflate_bound(n);
    uint8_t *in = malloc(n + 1), *z = malloc(cap), *z2 = malloc(cap), *out = malloc(n + 16);
    for (int kind = 0; kind < 7; kind++) {
      fill(in, n, kind);
      for (int lv = 0; lv <= 9; lv++)
        for (int raw = 0; raw < 2; raw++) {
          memset(ew, 0x5A, ewsz);
          uint64_t r = raw ? clever_deflate_compress(z, cap, in, n, (uint32_t)lv, ew, ewsz) : clever_zlib_compress(z, cap, in, n, (uint32_t)lv, ew, ewsz);
          memset(ew, 0xC3, ewsz);
          uint64_t r2 = raw ? clever_deflate_compress(z2, cap, in, n, (uint32_t)lv, ew, ewsz) : clever_zlib_compress(z2, cap, in, n, (uint32_t)lv, ew, ewsz);
          streams++;
          int fail = 0;
          if (clever_png_is_error(r)) { printf("FAIL kind %d level %d %s n=%zu: error %llu\n", kind, lv, raw ? "raw" : "zlib", n, (unsigned long long)clever_png_error_code(r)); bad++; continue; }
          if (r2 != r || memcmp(z, z2, r)) fail |= 1;
          if (!zlib_check(z, r, raw, in, n, out)) fail |= 2;
          memset(out, 0, n + 16);
          uint64_t d = raw ? clever_deflate_decompress(out, n, z, r, iw, iwsz) : clever_zlib_decompress(out, n, z, r, iw, iwsz);
          if (d != n || memcmp(out, in, n)) fail |= 4;
          if (r > 0) {
            uint64_t s = raw ? clever_deflate_compress(z2, r - 1, in, n, (uint32_t)lv, ew, ewsz) : clever_zlib_compress(z2, r - 1, in, n, (uint32_t)lv, ew, ewsz);
            if (!clever_png_is_error(s)) fail |= 8;
          }
          if (fail) { printf("FAIL kind %d level %d %s n=%zu: %s%s%s%s\n", kind, lv, raw ? "raw" : "zlib", n, fail & 1 ? "workspace-dependent " : "", fail & 2 ? "zlib-rejects " : "", fail & 4 ? "clever-rejects " : "", fail & 8 ? "fits-one-short" : ""); bad++; }
        }
    }
    free(in); free(z); free(z2); free(out);
  }
  printf("deflate: %ld streams, %ld failures\n", streams, bad);
  return bad != 0;
}
