#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_wg.h"

#define WG_ERR 0xFFFFFFFFFFFFFF00ull
#define E_ARG (WG_ERR + 1)
#define E_STATE (WG_ERR + 2)
#define E_FORMAT (WG_ERR + 3)
#define E_MAC1 (WG_ERR + 4)
#define E_MAC2 (WG_ERR + 5)
#define E_AUTH (WG_ERR + 6)
#define E_REPLAY (WG_ERR + 7)
#define E_TIMESTAMP (WG_ERR + 8)
#define E_PEER (WG_ERR + 9)
#define E_INDEX (WG_ERR + 10)
#define E_EXPIRED (WG_ERR + 11)
#define E_IP (WG_ERR + 12)

// xorshift64*, seeded: every run is reproducible
static uint64_t rng_s = 1;
static uint64_t rnd(void) { rng_s ^= rng_s >> 12; rng_s ^= rng_s << 25; rng_s ^= rng_s >> 27; return rng_s * 0x2545F4914F6CDD1Dull; }
static void rnd_bytes(uint8_t *b, size_t n) { for (size_t i = 0; i < n; i++) b[i] = (uint8_t)(rnd() >> 32); }

typedef struct { uint64_t st[256]; uint8_t ks[704]; uint8_t sk[32], pk[32]; uint64_t tai; uint32_t idx; } Tun;

static void tai_bytes(uint8_t out[12], uint64_t t) {      // seconds 2^62 + t, nanoseconds t
  uint64_t s = (1ull << 62) + t;
  for (int i = 0; i < 8; i++) out[i] = (uint8_t)(s >> (56 - 8 * i));
  for (int i = 0; i < 4; i++) out[8 + i] = (uint8_t)((uint32_t)t >> (24 - 8 * i));
}
static void tun_keys(Tun *t) { rnd_bytes(t->sk, 32); wg_public_key(t->pk, t->sk); t->tai = 1; t->idx = (uint32_t)rnd(); }
static uint64_t tun_init(Tun *t, const uint8_t *peer, const uint8_t *psk) {
  static const uint8_t zero[32];
  return wg_init(t->st, t->ks, t->sk, peer, psk ? psk : zero);
}
static uint64_t tun_initiate(Tun *t, uint8_t out[148], uint64_t now) {
  uint8_t e[32], ts[12];
  rnd_bytes(e, 32); tai_bytes(ts, t->tai++);
  return wg_initiate(t->st, t->ks, out, 148, e, ++t->idx, ts, now);
}
static uint64_t tun_respond(Tun *t, uint8_t out[92], uint64_t now) {
  uint8_t e[32]; rnd_bytes(e, 32);
  return wg_respond(t->st, t->ks, out, 92, e, ++t->idx, now);
}
// an IPv4 (v = 4) or IPv6 packet of n bytes (n >= 20, 40)
static void ip_packet(uint8_t *p, size_t n, int v) {
  rnd_bytes(p, n);
  if (v == 4) { p[0] = 0x45; p[2] = (uint8_t)(n >> 8); p[3] = (uint8_t)n; }
  else { p[0] = 0x60; p[4] = (uint8_t)((n - 40) >> 8); p[5] = (uint8_t)(n - 40); }
}

static long fails, total;
#define CHECK(c) do { total++; if (!(c)) { fails++; if (fails < 20) printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
