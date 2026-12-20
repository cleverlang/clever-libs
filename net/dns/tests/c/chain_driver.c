// Chain driver: cases [u32 n][anchors][u32 n][chain][u32 now]; one line each: the code
// dns_chain_verify returns.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "clever_dns.h"
static uint8_t work[196608], i0[8224], i1[8224], i2[8224];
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
    uint32_t an, cn, tn;
    uint8_t *a = rd(&an);
    if (!a) break;
    uint8_t *c = rd(&cn), *t = rd(&tn);
    printf("%llu\n", (unsigned long long)dns_chain_verify(a, an, c, cn, le32(t), work, sizeof work, i0, sizeof i0, i1, sizeof i1, i2, sizeof i2));
    free(a); free(c); free(t);
  }
  return 0;
}
