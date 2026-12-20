// The soft doubles of src/sf.clvr against the hardware's IEEE operations (round to nearest
// even) on random and edge operands in the package's domain: +0, positive normals, +Infinity.
//   sfcheck [N]
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "passwd.h"

static uint64_t s = 0x9e3779b97f4a7c15ull;
static uint64_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
static uint64_t b(double x) { uint64_t u; memcpy(&u, &x, 8); return u; }
static double d(uint64_t u) { double x; memcpy(&x, &u, 8); return x; }
// a positive double: random bits in a random exponent window, often near integers
static uint64_t pick(void) {
  uint64_t r = rnd();
  switch (r & 7) {
    case 0: return b((double)(rnd() % 100000));
    case 1: return b((double)(rnd() >> (rnd() % 64)));
    case 2: return (rnd() & 0x000fffffffffffffull) | ((uint64_t)(1023 - 60 + rnd() % 120) << 52);
    case 3: return (rnd() & 0x000fffffffffffffull) | ((uint64_t)(1 + rnd() % 2046) << 52);
    case 4: return (rnd() & 0x000000000000000full) | ((uint64_t)(1023 + rnd() % 64) << 52);
    case 5: return 0x7fefffffffffffffull - (rnd() & 0xff);
    case 6: return b(pow(10, (double)(rnd() % 300)));
    default: return (rnd() & 0x000fffffffffffffull) | ((uint64_t)(1000 + rnd() % 100) << 52);
  }
}
static long bad = 0;
static void expect(const char *op, uint64_t a, uint64_t bb, uint64_t got, uint64_t want) {
  if (got != want && bad++ < 10) printf("%s(%016llx, %016llx) = %016llx, want %016llx\n", op,
    (unsigned long long)a, (unsigned long long)bb, (unsigned long long)got, (unsigned long long)want);
}
static int normal_or_zero_inf(uint64_t u) { uint64_t e = u >> 52; return u == 0 || (e >= 1 && e <= 2047 && (u >> 63) == 0 && !(e == 2047 && (u & 0xfffffffffffffull))); }
int main(int argc, char **argv) {
  long n = argc > 1 ? atol(argv[1]) : 2000000;
  long tested = 0;
  for (long i = 0; i < n; i++) {
    uint64_t a = pick(), c = pick();
    if (i % 97 == 0) a = 0; if (i % 89 == 0) c = 0x7ff0000000000000ull;
    double x = d(a), y = d(c);
    uint64_t m = b(x * y), q = b(x / y), p = b(x + y);
    // results below the least normal are flushed to +0 by design (not in the package's domain)
    if (normal_or_zero_inf(m) && !(m != 0 && (m >> 52) == 0)) expect("mul", a, c, clever_passwd_sf(0, a, c), (m >> 52) == 0 && m != 0 ? 0 : m);
    if (c != 0 && normal_or_zero_inf(q)) expect("div", a, c, clever_passwd_sf(1, a, c), q);
    expect("add", a, c, clever_passwd_sf(2, a, c), p);
    uint64_t k = rnd() >> (rnd() % 64);
    expect("fromU64", k, 0, clever_passwd_sf(3, k, 0), b((double)k));
    if (x < 9.2e18) expect("round", a, 0, clever_passwd_sf(4, a, 0), (uint64_t)floor(x + 0.5 == x + 0.5 && x - floor(x) >= 0.5 ? floor(x) + 1 : floor(x)));
    if (x < 1.8e19) expect("trunc", a, 0, clever_passwd_sf(5, a, 0), (uint64_t)x);
    if (x >= 1 && a < 0x7ff0000000000000ull) {
      double l = d(clever_passwd_sf(6, a, 0)), w = log10(x);
      if (fabs(l - w) > 4e-15 * (w > 1 ? w : 1) && bad++ < 10) printf("log10(%.17g) = %.17g, want %.17g\n", x, l, w);
    }
    tested++;
  }
  printf("sfcheck: %ld operand pairs, %ld mismatches\n", tested, bad);
  return bad != 0;
}
