// clever-wg, BoringTun and wireguard-go in one process, alternating. Each row and round times
// every implementation in turn (the order rotates each round) over a count calibrated to about
// MS milliseconds; every loop checks every result. Prints one line per row, implementation and
// round: `row impl round ns_per_op`. bench/report.py makes the tables.
//   bench ROUNDS MS [ROWPREFIX]
// The generated C is included, as a Rust or Go caller gets its implementation in one crate or
// package (Rust with fat LTO): a static inline call can cross it.
#include "clever_wg.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include "wgrust.h"
#include "libwggo.h"

#define ERR 0xFFFFFFFFFFFFFF00ull
static uint64_t ns_now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
static uint64_t ms_now(void) { return clock_gettime_nsec_np(CLOCK_MONOTONIC) / 1000000; }
#define MUST(c) do { if (!(c)) { fprintf(stderr, "bench: %s:%d %s\n", __FILE__, __LINE__, #c); abort(); } } while (0)
#define KEEP(p) __asm__ volatile("" : : "r"(p) : "memory")

typedef struct { uint64_t st[256]; uint8_t ks[704], sk[32], pk[32]; uint64_t tai; uint32_t idx; } T;
typedef struct { T a, b; } P;

static void tai(T *t, uint8_t o[12]) {                  // the clock, made strictly increasing
  struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
  uint64_t x = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
  if (x <= t->tai) x = t->tai + 1;
  t->tai = x;
  uint64_t s = (1ull << 62) + 37 + x / 1000000000ull; uint32_t n = (uint32_t)(x % 1000000000ull);
  s = __builtin_bswap64(s); n = __builtin_bswap32(n);
  memcpy(o, &s, 8); memcpy(o + 8, &n, 4);
}
static void pair(P *p) {
  uint8_t psk[32] = {0};
  memset(p, 0, sizeof *p);
  MUST(getentropy(p->a.sk, 32) == 0 && getentropy(p->b.sk, 32) == 0);
  wg_public_key(p->a.pk, p->a.sk); wg_public_key(p->b.pk, p->b.sk);
  MUST(wg_init(p->a.st, p->a.ks, p->a.sk, p->b.pk, psk) == 0 && wg_init(p->b.st, p->b.ks, p->b.sk, p->a.pk, psk) == 0);
  p->a.idx = 256; p->b.idx = 512;
}
static void initiate(T *t, uint8_t m[148], uint64_t now) {
  uint8_t e[32], ts[12];
  MUST(getentropy(e, 32) == 0);
  tai(t, ts);
  MUST(wg_initiate(t->st, t->ks, m, 148, e, t->idx++, ts, now) == 148);
}
static void respond(T *t, const uint8_t m[148], uint8_t r[92], uint64_t now) {
  uint8_t e[32];
  MUST(wg_consume_initiation(t->st, t->ks, m, 148, now) == 0);
  MUST(getentropy(e, 32) == 0);
  MUST(wg_respond(t->st, t->ks, r, 92, e, t->idx++, now) == 92);
}
static void handshake(P *p, uint64_t d[3]) {
  static uint8_t m[148], r[92], k[2048], o[2048];
  uint64_t t0 = ns_now();
  initiate(&p->a, m, ms_now());
  uint64_t t1 = ns_now();
  respond(&p->b, m, r, ms_now());
  uint64_t t2 = ns_now();
  uint64_t now = ms_now();
  MUST(wg_consume_response(p->a.st, p->a.ks, r, 92, now) == 0);
  MUST(wg_encap(p->a.st, p->a.ks, k, sizeof k, o, 0, 0, now) == 32);
  uint64_t t3 = ns_now();
  d[0] += t1 - t0; d[1] += t2 - t1; d[2] += t3 - t2;
  MUST(wg_decap(p->b.st, p->b.ks, o, sizeof o, k, 32, now) == 0);
}
static uint64_t cl_handshake(uint64_t n, uint32_t stage) {
  P *p = malloc(sizeof *p); pair(p);
  uint64_t d[3] = {0};
  for (uint64_t i = 0; i < n; i++) handshake(p, d);
  free(p);
  return stage == 0 ? d[0] + d[1] + d[2] : d[stage - 1];
}
static void ip_packet(uint8_t *p, size_t n) {
  for (size_t i = 0; i < n; i++) p[i] = (uint8_t)(i * 7 + 3);
  p[0] = 0x45; p[2] = (uint8_t)(n >> 8); p[3] = (uint8_t)n;
  memcpy(p + 12, (uint8_t[]){10, 0, 0, 1, 10, 0, 0, 2}, 8);
}
static uint64_t cl_transport(uint64_t size, uint64_t n, uint32_t what) {
  P *p = malloc(sizeof *p); pair(p);
  uint64_t d[3] = {0}; handshake(p, d);
  uint64_t now = ms_now(), mtu = size < 1420 ? 1420 : size;
  uint8_t *pt = malloc(size), *out = malloc(size + 64), *dst = malloc(size + 64);
  ip_packet(pt, size);
  MUST(wg_encap(p->a.st, p->a.ks, out, size + 64, pt, size, mtu, now) == size + 32);
  MUST(wg_decap(p->b.st, p->b.ks, dst, size + 64, out, size + 32, now) == size && !memcmp(dst, pt, size));
  uint64_t r;
  if (what == 0) {
    uint64_t t = ns_now();
    for (uint64_t i = 0; i < n; i++) { KEEP(pt); MUST(wg_encap(p->a.st, p->a.ks, out, size + 64, pt, size, mtu, now) == size + 32); KEEP(out); }
    r = ns_now() - t;
  } else if (what == 1) {
    uint64_t batch = n < 64 ? n : 64, done = 0, ns = 0;
    uint8_t **store = malloc(batch * sizeof *store);
    for (uint64_t j = 0; j < batch; j++) store[j] = malloc(size + 64);
    while (done < n) {
      for (uint64_t j = 0; j < batch; j++) MUST(wg_encap(p->a.st, p->a.ks, store[j], size + 64, pt, size, mtu, now) == size + 32);
      uint64_t t = ns_now();
      for (uint64_t j = 0; j < batch; j++) MUST(wg_decap(p->b.st, p->b.ks, dst, size + 64, store[j], size + 32, now) == size);
      ns += ns_now() - t;
      MUST(!memcmp(dst, pt, size));
      done += batch;
    }
    for (uint64_t j = 0; j < batch; j++) free(store[j]);
    free(store);
    r = (uint64_t)((double)ns * (double)n / (double)done);
  } else {
    uint64_t t = ns_now();
    for (uint64_t i = 0; i < n; i++) {
      KEEP(pt);
      MUST(wg_encap(p->a.st, p->a.ks, out, size + 64, pt, size, mtu, now) == size + 32);
      MUST(wg_decap(p->b.st, p->b.ks, dst, size + 64, out, size + 32, now) == size);
    }
    r = ns_now() - t;
  }
  free(pt); free(out); free(dst); free(p);
  return r;
}
static uint64_t cl_mac(uint64_t n, uint32_t what) {
  P *p = malloc(sizeof *p); pair(p);
  uint8_t m[148], sec[32], nk[32], ck[64], src[6] = {192, 0, 2, 7, 1, 2}, none[1];
  MUST(getentropy(sec, 32) == 0 && getentropy(nk, 32) == 0);
  wg_cookie_secret(p->b.st, p->b.ks, sec, ms_now());
  initiate(&p->a, m, ms_now());
  uint64_t t = 0;
  if (what == 0) {
    t = ns_now();
    for (uint64_t i = 0; i < n; i++) { KEEP(m); MUST(wg_check_macs(p->b.st, p->b.ks, m, 148, src, 6, 0, 0) == 0); }
  } else if (what == 1) {                                // the nonce as BoringTun derives it: keyed BLAKE2s of a counter
    t = ns_now();
    for (uint64_t i = 0; i < n; i++) {
      KEEP(m);
      uint64_t now = ms_now(); uint8_t nonce[32];
      MUST(wg_blake2s(nonce, 24, nk, 32, (const uint8_t *)&i, 8));
      MUST(wg_under_load(p->b.st, p->b.ks, ck, 64, m, 148, src, 6, nonce, now) == 64);
    }
  } else if (what == 2 || what == 3) {
    uint8_t nonce[24] = {1, 2, 3};
    MUST(wg_under_load(p->b.st, p->b.ks, ck, 64, m, 148, src, 6, nonce, ms_now()) == 64);
    if (what == 3) {
      t = ns_now();
      for (uint64_t i = 0; i < n; i++) { KEEP(ck); p->a.st[23] = 1; MUST(wg_consume_cookie(p->a.st, p->a.ks, ck, 64, ms_now()) == 0); }
    } else {
      MUST(wg_consume_cookie(p->a.st, p->a.ks, ck, 64, ms_now()) == 0);
      initiate(&p->a, m, ms_now());
      t = ns_now();
      for (uint64_t i = 0; i < n; i++) { KEEP(m); MUST(wg_check_macs(p->b.st, p->b.ks, m, 148, src, 6, 1, ms_now()) == 0); }
    }
  } else {
    uint8_t key[32], o[32]; memset(key, 9, 32);
    t = ns_now();
    for (uint64_t i = 0; i < n; i++) { KEEP(key); KEEP(m); MUST(wg_blake2s(o, 16, key, 32, m, 116)); KEEP(o); }
  }
  (void)none;
  t = ns_now() - t;
  free(p);
  return t;
}

// ---- replay sequences: every implementation must give the same verdicts (checked first) ----
enum { RN = 65536 };
static uint64_t seqs[3][RN];
static uint64_t rs = 88172645463325252ull;
static uint64_t xr(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static void make_seqs(void) {
  for (int i = 0; i < RN; i++) seqs[0][i] = seqs[1][i] = (uint64_t)i;
  for (int b = 0; b < RN; b += 256) for (int i = 255; i > 0; i--) { int j = xr() % (i + 1); uint64_t t = seqs[1][b + i]; seqs[1][b + i] = seqs[1][b + j]; seqs[1][b + j] = t; }
  for (int i = 0; i < RN / 2; i++) seqs[2][i] = seqs[2][RN / 2 + i] = 0;
  for (int b = 0; b < RN; b += 256) {                     // each counter twice, shuffled in bursts of 256
    for (int i = 0; i < 256; i++) seqs[2][b + i] = (uint64_t)(b / 2 + i / 2);
    for (int i = 255; i > 0; i--) { int j = xr() % (i + 1); uint64_t t = seqs[2][b + i]; seqs[2][b + i] = seqs[2][b + j]; seqs[2][b + j] = t; }
  }
  static uint8_t v[3][RN];
  for (int s = 0; s < 3; s++) {
    uint64_t w[34] = {0};
    for (int i = 0; i < RN; i++) v[0][i] = wg_replay_accept(w, seqs[s][i]);
    bt_replay_verdicts(seqs[s], RN, v[1]);
    go_replay_verdicts((unsigned long long *)seqs[s], RN, v[2]);
    MUST(!memcmp(v[0], v[1], RN) && !memcmp(v[0], v[2], RN));
  }
}
static uint64_t cl_replay(const uint64_t *c, uint64_t n, uint64_t reps) {
  uint64_t acc = 0;
  for (uint64_t r = 0; r < reps; r++) {
    uint64_t w[34] = {0};
    for (uint64_t i = 0; i < n; i++) acc += wg_replay_accept(w, c[i]);
    KEEP(w);
  }
  return acc;
}
static uint64_t accepted[3];
static uint64_t t_replay(int impl, int s, uint64_t n) {
  uint64_t reps = n / RN + 1, t = ns_now(), a;
  a = impl == 0 ? cl_replay(seqs[s], RN, reps) : impl == 1 ? bt_bench_replay(seqs[s], RN, reps) : go_bench_replay((unsigned long long *)seqs[s], RN, reps);
  t = ns_now() - t;
  MUST(a == reps * (s == 2 ? RN / 2 : RN));
  return (uint64_t)((double)t * (double)n / (double)(reps * RN));
}

typedef struct { const char *name; int kind; uint64_t arg; uint32_t what; } Row;
static uint64_t run(const Row *r, int impl, uint64_t n) {
  switch (r->kind) {
    case 0: return impl == 0 ? cl_handshake(n, r->what) : impl == 1 ? bt_bench_handshake(n, r->what) : go_bench_handshake(n, r->what);
    case 1: return impl == 0 ? cl_transport(r->arg, n, r->what) : impl == 1 ? bt_bench_transport(r->arg, n, r->what) : go_bench_transport(r->arg, n, r->what);
    case 2: return t_replay(impl, (int)r->what, n);
    default: return impl == 0 ? cl_mac(n, r->what) : impl == 1 ? bt_bench_mac(n, r->what) : go_bench_mac(n, r->what);
  }
}

int main(int argc, char **argv) {
  int rounds = argc > 1 ? atoi(argv[1]) : 15; double ms = argc > 2 ? atof(argv[2]) : 100;
  const char *only = argc > 3 ? argv[3] : "";
  static const Row rows[] = {
    {"handshake/full", 0, 0, 0}, {"handshake/initiator-create", 0, 0, 1}, {"handshake/responder-consume+create", 0, 0, 2}, {"handshake/initiator-consume+keepalive", 0, 0, 3},
    {"encap+decap/64", 1, 64, 2}, {"encap+decap/512", 1, 512, 2}, {"encap+decap/1420", 1, 1420, 2}, {"encap+decap/4096", 1, 4096, 2}, {"encap+decap/16384", 1, 16384, 2},
    {"encap/64", 1, 64, 0}, {"encap/512", 1, 512, 0}, {"encap/1420", 1, 1420, 0}, {"encap/4096", 1, 4096, 0}, {"encap/16384", 1, 16384, 0},
    {"decap/64", 1, 64, 1}, {"decap/512", 1, 512, 1}, {"decap/1420", 1, 1420, 1}, {"decap/4096", 1, 4096, 1}, {"decap/16384", 1, 16384, 1},
    {"replay/in-order", 2, 0, 0}, {"replay/out-of-order-256", 2, 0, 1}, {"replay/out-of-order+duplicates", 2, 0, 2},
    {"mac/mac1-verify", 3, 0, 0}, {"mac/mac1-verify+cookie-reply", 3, 0, 1}, {"mac/mac1+mac2-verify", 3, 0, 2}, {"mac/cookie-reply-consume", 3, 0, 3}, {"mac/mac1-generate", 3, 0, 4},
  };
  static const char *impls[3] = {"clever", "boringtun", "wireguard-go"};
  make_seqs();
  for (size_t k = 0; k < sizeof rows / sizeof *rows; k++) {
    if (strncmp(rows[k].name, only, strlen(only))) continue;
    uint64_t n[3];
    for (int i = 0; i < 3; i++) {                        // calibrate (and warm up)
      n[i] = 4;
      for (;;) { uint64_t t = run(&rows[k], i, n[i]); if (t > 4000000 || n[i] > 1ull << 32) { n[i] = (uint64_t)((double)n[i] * ms * 1e6 / (double)t) + 1; break; } n[i] *= 4; }
    }
    for (int r = 0; r < rounds; r++) for (int j = 0; j < 3; j++) {
      int i = (r + j) % 3;
      uint64_t t = run(&rows[k], i, n[i]);
      printf("%s %s %d %.3f\n", rows[k].name, impls[i], r, (double)t / (double)n[i]);
      fflush(stdout);
    }
  }
  return 0;
}
