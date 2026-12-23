// Every vector of vectors.py against p256Verify (built from tests/p256/api.clvr).
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "vectors.h"
bool auth_test_p256_verify(const uint8_t *, const uint8_t *, const uint8_t *, const uint8_t *);
static void unhex(const char *h, uint8_t *o) {
  for (; *h; h += 2) { unsigned v; sscanf(h, "%2x", &v); *o++ = (uint8_t)v; }
}
int main(void) {
  int n = sizeof V / sizeof *V, bad = 0;
  uint8_t q[65], e[32], r[32], s[32];
  for (int i = 0; i < n; i++) {
    unhex(V[i].q, q); unhex(V[i].e, e); unhex(V[i].r, r); unhex(V[i].s, s);
    if (auth_test_p256_verify(q, e, r, s) != V[i].ok) { bad++; printf("vector %d: want %d\n", i, V[i].ok); }
  }
  printf("p256: %d edge vectors, %d wrong\n", n, bad);
  return n < 800 || bad != 0;
}
