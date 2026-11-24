// DNSSEC driver: cases on stdin, each [u32 n][msg][u32 n][key message][u32 n][DS message][u32 now]
// (little-endian lengths). Per case one line: for every RRSIG record s of msg and every DNSKEY
// record k of the key message "s:k=code", then for every DS record d of the DS message and
// every DNSKEY k "d~k=code", then each DNSKEY's key tag.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_dns.h"

static uint8_t ix[8224], kx[8224], dx[8224];
static uint8_t work[196608];
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static uint8_t *rd(uint32_t *n) {
  uint8_t h[4];
  if (fread(h, 1, 4, stdin) != 4) return NULL;
  *n = (uint32_t)h[0] | ((uint32_t)h[1] << 8) | ((uint32_t)h[2] << 16) | ((uint32_t)h[3] << 24);
  uint8_t *b = malloc(*n ? *n : 1);
  if (*n && fread(b, 1, *n, stdin) != *n) { fprintf(stderr, "bad input\n"); exit(2); }
  return b;
}

int main(void) {
  for (;;) {
    uint32_t mn, kn, dn, nown;
    uint8_t *m = rd(&mn);
    if (!m) break;
    uint8_t *k = rd(&kn), *d = rd(&dn), *nw = rd(&nown);
    uint32_t now = nown == 4 ? (uint32_t)nw[0] | ((uint32_t)nw[1] << 8) | ((uint32_t)nw[2] << 16) | ((uint32_t)nw[3] << 24) : 0;
    uint64_t r1 = dns_parse(m, mn, ix, sizeof ix), r2 = dns_parse(k, kn, kx, sizeof kx), r3 = dns_parse(d, dn, dx, sizeof dx);
    if ((r1 | r2 | r3) >> 63) { printf("P %llx %llx %llx\n", (unsigned long long)r1, (unsigned long long)r2, (unsigned long long)r3); goto next; }
    printf("V");
    for (uint64_t s = 0; s < r1; s++) {
      if (le16(ix + 32 + 16 * s + 2) != 46) continue;
      for (uint64_t j = 0; j < r2; j++) {
        if (le16(kx + 32 + 16 * j + 2) != 48) continue;
        printf(" %llu:%llu=%llu", (unsigned long long)s, (unsigned long long)j,
               (unsigned long long)dns_verify_rrsig(m, mn, ix, sizeof ix, s, k, kn, kx, sizeof kx, j, now, work, sizeof work));
      }
    }
    for (uint64_t s = 0; s < r3; s++) {
      if (le16(dx + 32 + 16 * s + 2) != 43) continue;
      for (uint64_t j = 0; j < r2; j++) {
        if (le16(kx + 32 + 16 * j + 2) != 48) continue;
        printf(" %llu~%llu=%llu", (unsigned long long)s, (unsigned long long)j,
               (unsigned long long)dns_ds_match(d, dn, dx, sizeof dx, s, k, kn, kx, sizeof kx, j, work, sizeof work));
      }
    }
    for (uint64_t j = 0; j < r2; j++) {
      if (le16(kx + 32 + 16 * j + 2) != 48) continue;
      const uint8_t *e = kx + 32 + 16 * j;
      printf(" t%llu", (unsigned long long)dns_key_tag(k + le16(e + 12), le16(e + 6)));
    }
    printf("\n");
  next:
    free(m); free(k); free(d); free(nw);
  }
  return 0;
}
