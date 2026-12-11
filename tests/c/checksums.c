/* CRC-32 against zlib's crc32 (from clever-png's test, Adler-32 dropped): every length
 * 0..4200 at every start offset 0..15 of random and all-0xFF bytes, lengths around the
 * 4 x 256 and 4 x 2048-byte tiers, chained calls, and 16 MiB in one call.
 *   checksums */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "clever_zip.h"

static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }

int main(void) {
  size_t big = (size_t)16 << 20;
  uint8_t *b = malloc(big), *ff = malloc(big);
  for (size_t i = 0; i < big; i++) b[i] = (uint8_t)rnd();
  memset(ff, 0xFF, big);
  long checks = 0;
  for (int src = 0; src < 2; src++) {
    uint8_t *p = src ? ff : b;
    for (size_t off = 0; off < 16; off++)
      for (size_t n = 0; n <= 4200; n++) {
        uint32_t zc = (uint32_t)crc32(0, p + off, (uInt)n), cc = clever_zip_crc32(0, p + off, n);
        if (zc != cc) { printf("FAIL src %d off %zu n %zu: crc %08x/%08x\n", src, off, n, zc, cc); return 1; }
        checks++;
      }
    for (size_t base = 1000; base < 70000; base = base * 2 + 24)
      for (size_t n = base; n < base + 40; n++) {
        uint32_t zc = (uint32_t)crc32(0, p + 3, (uInt)n), cc = clever_zip_crc32(0, p + 3, n);
        if (zc != cc) { printf("FAIL tier src %d n %zu\n", src, n); return 1; }
        checks++;
      }
    uint32_t zc = (uint32_t)crc32(0, p, (uInt)big), cc = clever_zip_crc32(0, p, big);
    if (zc != cc) { printf("FAIL 16 MiB src %d\n", src); return 1; }
    /* chained: continue from a running value, in random pieces */
    uint32_t c = 0;
    for (size_t at = 0; at < big;) {
      size_t k = (size_t)(rnd() % 70000);
      if (k > big - at) k = big - at;
      c = clever_zip_crc32(c, p + at, k);
      at += k;
    }
    if (c != zc) { printf("FAIL chained src %d\n", src); return 1; }
    checks += 2;
  }
  printf("crc32: %ld checks agree with zlib\n", checks);
  return 0;
}
