// The workload of Blood's benches/wireguard (`wireguard bench N SIZE`) on clever-wg: the same
// keys, ephemerals, timestamp, indices and payloads, one handshake, then N times encapsulate
// and decapsulate. It prints Blood's line: an equal digest is equal keys, plaintexts and tags.
//   race bench N SIZE     both directions, as Blood's
//   race seal|open N SIZE one direction, ns per packet
//   race both N SIZE      N packets sealed and opened in turn, ns for the two
//   race hs N 0           N full handshakes, ns each
#include "clever_wg.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define MUST(c) do { if (!(c)) { fprintf(stderr, "race: line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
#define REPORT(x) do { double x_ = (x); if (out) *out = x_; else printf("%.1f\n", x_); } while (0)
#define KEEP(p) __asm__ volatile("" : : "r"(p) : "memory")
static uint64_t ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000ull + t.tv_nsec; }
typedef struct { uint64_t st[256]; uint8_t ks[704]; } T;
static T a, b;
#define ST(t) ((void *)(t).st)                         // the C takes bytes, the header words
static uint8_t si[32], sr[32], ei[32], er[32], psk[32], ts[12];
static void stamp(uint64_t sec) {
  uint64_t s = __builtin_bswap64(0x400000000000000aull + sec); uint32_t n = __builtin_bswap32(123456789);
  memcpy(ts, &s, 8); memcpy(ts + 8, &n, 4);
}
static void handshake(uint32_t i, uint32_t j) {
  uint8_t m[148], r[92];
  MUST(wg_initiate(ST(a), a.ks, m, 148, ei, i, ts, 1000) == 148);
  MUST(wg_consume_initiation(ST(b), b.ks, m, 148, 1000) == 0);
  MUST(wg_respond(ST(b), b.ks, r, 92, er, j, 1000) == 92);
  MUST(wg_consume_response(ST(a), a.ks, r, 92, 1000) == 0);
}
// The timed commands' figure goes to *out, or to stdout when out is null.
int race_main(int c, char **v, double *out) {
  const char *cmd = c > 1 ? v[1] : "bench";
  uint64_t n = c > 2 ? strtoull(v[2], 0, 10) : 100000, z = c > 3 ? strtoull(v[3], 0, 10) : 1420;
  for (int i = 0; i < 32; i++) { si[i] = i ? 0x30 + i : 0x40; sr[i] = 0x60 + i; ei[i] = 0x80 + i; er[i] = 0xa0 + i; psk[i] = i; }
  si[0] = 0x40; ei[31] = er[31] = 0x5f; si[31] = 0x4f;
  memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
  uint8_t pa[32], pb[32];
  wg_public_key(pa, si); wg_public_key(pb, sr);
  MUST(wg_init(ST(a), a.ks, si, pb, psk) == 0 && wg_init(ST(b), b.ks, sr, pa, psk) == 0);
  stamp(1700000000);
  if (!strcmp(cmd, "hs")) {
    uint64_t t = ns();
    for (uint64_t i = 0; i < n; i++) { stamp(1700000000 + i); handshake(1000 + 2 * i, 1001 + 2 * i); }
    REPORT((double)(ns() - t) / n);
    return 0;
  }
  handshake(0x11223344, 0x55667788);
  uint8_t *p = malloc(z + 64), *w = malloc(z + 64), *o = malloc(z + 64);
  for (uint64_t j = 0; j < z; j++) p[j] = (uint8_t)(j * 31 + 7);
  uint64_t mtu = z ? z : 0, acc = 0;
  if (!strcmp(cmd, "seal")) {
    uint64_t t = ns();
    for (uint64_t i = 0; i < n; i++) { KEEP(p); MUST(wg_encap(ST(a), a.ks, w, z + 64, p, z, mtu, 1000) == z + 32); KEEP(w); }
    REPORT((double)(ns() - t) / n);
    free(p); free(w); free(o);
    return 0;
  }
  if (!strcmp(cmd, "both")) {                          // each packet sealed, then opened
    uint64_t t = ns();
    for (uint64_t i = 0; i < n; i++) {
      KEEP(p); MUST(wg_encap(ST(a), a.ks, w, z + 64, p, z, mtu, 1000) == z + 32 || z % 16);
      KEEP(w); MUST(wg_decap_raw(ST(b), b.ks, o, z + 64, w, (z == 1420 ? z : (z + 15) / 16 * 16) + 32, 1000) >= z); KEEP(o);
    }
    REPORT((double)(ns() - t) / n);
    free(p); free(w); free(o);
    return 0;
  }
  if (!strcmp(cmd, "open")) {
    enum { B = 64 };
    uint8_t *s[B]; uint64_t t = 0, done = 0;
    for (int j = 0; j < B; j++) s[j] = malloc(z + 64);
    for (; done < n; done += B) {
      for (int j = 0; j < B; j++) MUST(wg_encap(ST(a), a.ks, s[j], z + 64, p, z, mtu, 1000) == z + 32);
      uint64_t t0 = ns();
      for (int j = 0; j < B; j++) MUST(wg_decap_raw(ST(b), b.ks, o, z + 64, s[j], z + 32, 1000) == z);
      t += ns() - t0;
    }
    REPORT((double)t / done);
    for (int j = 0; j < B; j++) free(s[j]);
    free(p); free(w); free(o);
    return 0;
  }
  for (uint64_t i = 0; i < n; i++) {
    uint32_t k = (uint32_t)i;
    if (z >= 4) memcpy(p, &k, 4);
    MUST(wg_encap(ST(a), a.ks, w, z + 64, p, z, mtu, 1000) == z + 32);
    MUST(wg_decap_raw(ST(b), b.ks, o, z + 64, w, z + 32, 1000) == z);
    uint64_t pw = z, tw;
    if (z >= 8) memcpy(&pw, o, 8);
    memcpy(&tw, w + 16 + z, 8);
    uint64_t x = acc ^ pw ^ (tw << 17 | tw >> 47);
    acc = x * 0x9e3779b97f4a7c15ull + 0x517cc1b727220a95ull;
  }
  uint64_t key; memcpy(&key, a.ks + 448 + 64 * a.st[28], 8);
  printf("ok packets=%llu size=%llu key=%016llx digest=%016llx\n", (unsigned long long)n, (unsigned long long)z,
    (unsigned long long)__builtin_bswap64(key), (unsigned long long)acc);
  return 0;
}
int main(int c, char **v) { return race_main(c, v, 0); }
