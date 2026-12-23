// x25519Pair (the two ladders and one inversion of a handshake message) against two calls of
// wg_x25519, which tests/vectors covers. It is not exported: this includes the generated C, and
// -DPAIR names the function (tests/pair.sh finds it). A quarter of the points are of low order
// or not reduced, so that either result, or both, are zero: a zero must not spoil the other.
#include "clever_wg.c"
#include <stdio.h>
#include <string.h>
static uint64_t s = 88172645463325252ull;
static uint8_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s >> 24; }
static const uint8_t low[4][32] = { {0}, {1},
  {0xe0,0xeb,0x7a,0x7c,0x3b,0x41,0xb8,0xae,0x16,0x56,0xe3,0xfa,0xf1,0x9f,0xc4,0x6a,0xda,0x09,0x8d,0xeb,0x9c,0x32,0xb1,0xfd,0x86,0x62,0x05,0x16,0x5f,0x49,0xb8,0x00},
  {0x5f,0x9c,0x95,0xbc,0xa3,0x50,0x8c,0x24,0xb1,0xd0,0xb1,0x55,0x9c,0x83,0xef,0x5b,0x04,0x44,0x5c,0xc4,0x58,0x1c,0x8e,0x86,0xd8,0x22,0x4e,0xdd,0xd0,0x9f,0x11,0x57} };
static void point(uint8_t *u) {
  int r = rnd();
  if (r < 40) { memcpy(u, low[r & 3], 32); return; }
  for (int i = 0; i < 32; i++) u[i] = r < 64 ? 0xff : rnd();
  if (r < 64) { u[0] = 0xec + (r & 3); u[31] = 0x7f; }          // p - 1, p, p + 1, p + 2
}
int main(void) {
  static const uint8_t zero[32];
  int bad = 0, one = 0, both = 0, n = 4000;
  for (int k = 0; k < n; k++) {
    uint8_t ka[32], kb[32], ua[32], ub[32], a[32], b[32], pa[32], pb[32];
    for (int i = 0; i < 32; i++) { ka[i] = rnd(); kb[i] = rnd(); }
    if (k % 16 == 0) memset(ka, k & 16 ? 255 : 0, 32);
    point(ua); point(ub);
    wg_x25519(a, ka, ua); wg_x25519(b, kb, ub);
    PAIR(pa, pb, ka, ua, kb, ub);
    bad += !!memcmp(a, pa, 32) + !!memcmp(b, pb, 32);
    int za = !memcmp(a, zero, 32), zb = !memcmp(b, zero, 32);
    one += za != zb; both += za && zb;
  }
  if (!one || !both) bad++;
  printf("x25519 pair: %d pairs (%d with one zero result, %d with two), %d failed\n", n, one, both, bad);
  return bad != 0;
}
