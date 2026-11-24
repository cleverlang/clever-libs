// The differential driver: reads cases from stdin ([u32 little-endian length][bytes]...)
// and prints one line per case: Clever's parse of the message (tests/difftest.py compares
// it with tests/model.py and with the reference libraries' lines, which the same driver
// prints when built with them: see tools/build_test.sh).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_dns.h"

static uint8_t idx[8224];
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

#ifdef WITH_REFS
void refs_line(const uint8_t *m, size_t n, FILE *out);
#endif

static void clever_line(const uint8_t *m, size_t n) {
  memset(idx, 0xAA, sizeof idx);
  uint64_t r = dns_parse(m, n, idx, sizeof idx);
  if (r >> 63) {
    printf("E %u %u\n", (unsigned)(r & 0xFF), (unsigned)((r >> 8) & 0xFFFFFF));
    return;
  }
  printf("K %llu", (unsigned long long)r);
  static const int hf[] = {0, 2, 4, 6, 8, 10, 12, 14};
  for (int i = 0; i < 8; i++) printf(" %u", le16(idx + hf[i]));
  printf(" %u %u %u %u %u %u %u", idx[16], idx[17], idx[18], le16(idx + 20), le16(idx + 22), le16(idx + 24), le16(idx + 26));
  for (uint64_t i = 0; i < r; i++) {
    const uint8_t *e = idx + 32 + 16 * i;
    printf(" %u,%u,%u,%u,%u,%u,%u,%u", le16(e), le16(e + 2), le16(e + 4), le16(e + 6), le32(e + 8), le16(e + 12), e[14], e[15] + 1u);
  }
  // every owner name, decompressed and lowercased
  uint8_t nb[256];
  for (uint64_t i = 0; i < r; i++) {
    uint64_t w = dns_name_read(m, n, le16(idx + 32 + 16 * i), nb, sizeof nb, 1);
    printf(i ? ":" : " N ");
    if (w >> 63) { printf("ERR"); continue; }
    for (uint64_t k = 0; k < w; k++) printf("%02x", nb[k]);
  }
  printf("\n");
}

int main(int argc, char **argv) {
  int refs = argc > 1 && strcmp(argv[1], "--refs") == 0;
  static uint8_t buf[70000];
  for (;;) {
    uint8_t h[4];
    if (fread(h, 1, 4, stdin) != 4) break;
    uint32_t n = le32(h);
    if (n > sizeof buf || fread(buf, 1, n, stdin) != n) { fprintf(stderr, "driver: bad input\n"); return 2; }
    // a copy of exactly n bytes on the heap, so ASan sees any read past the end
    uint8_t *m = malloc(n ? n : 1);
    memcpy(m, buf, n);
    clever_line(m, n);
#ifdef WITH_REFS
    if (refs) refs_line(m, n, stdout);
#else
    (void)refs;
#endif
    free(m);
  }
  return 0;
}
