// Denial driver: cases [u32 n][msg][u32 n][qname, uncompressed][u32 qtype]; one line each:
// the code dns_denial returns (or "P" and the parse error).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "clever_dns.h"
static uint8_t ix[8224];
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint8_t *rd(uint32_t *n) {
  uint8_t h[4];
  if (fread(h, 1, 4, stdin) != 4) return NULL;
  *n = le32(h);
  uint8_t *b = malloc(*n ? *n : 1);
  if (*n && fread(b, 1, *n, stdin) != *n) exit(2);
  return b;
}
int main(void) {
  for (;;) {
    uint32_t mn, qn, tn;
    uint8_t *m = rd(&mn);
    if (!m) break;
    uint8_t *q = rd(&qn), *t = rd(&tn);
    uint64_t r = dns_parse(m, mn, ix, sizeof ix);
    if (r >> 63) printf("P %llx\n", (unsigned long long)r);
    else printf("%llu\n", (unsigned long long)dns_denial(m, mn, ix, sizeof ix, q, qn, le32(t)));
    free(m); free(q); free(t);
  }
  return 0;
}
