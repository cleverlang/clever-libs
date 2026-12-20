#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_quic.h"

#define QUIC_ERR 0xFFFFFFFFFFFFFF00ull
#define E_ARG (QUIC_ERR + 0x01)
#define E_SPACE (QUIC_ERR + 0x02)
#define E_TRUNCATED (QUIC_ERR + 0x03)
#define E_PACKET (QUIC_ERR + 0x04)
#define E_VERSION (QUIC_ERR + 0x05)
#define E_AUTH (QUIC_ERR + 0x06)
#define E_FRAME (QUIC_ERR + 0x07)
#define E_RANGE (QUIC_ERR + 0x09)
#define E_PROTOCOL (QUIC_ERR + 0x0A)
#define E_H3_FRAME (QUIC_ERR + 0x10)
#define E_H3_MISSING_SETTINGS (QUIC_ERR + 0x18)
#define E_H3_UNEXPECTED (QUIC_ERR + 0x11)
#define E_H3_SETTINGS (QUIC_ERR + 0x12)
#define E_H3_ID (QUIC_ERR + 0x13)
#define E_QPACK (QUIC_ERR + 0x14)
#define E_QPACK_DYNAMIC (QUIC_ERR + 0x15)
#define E_QPACK_FIELD (QUIC_ERR + 0x16)
#define E_STATE (QUIC_ERR + 0x20)
#define ISERR(x) ((x) >= QUIC_ERR)
#define AES 1
#define CHACHA 2
#define NO_PN UINT64_MAX
#define KS 416

// xorshift64*, seeded: every run is reproducible
static uint64_t rng_s = 1;
static inline uint64_t rnd(void) { rng_s ^= rng_s >> 12; rng_s ^= rng_s << 25; rng_s ^= rng_s >> 27; return rng_s * 0x2545F4914F6CDD1Dull; }
static inline uint64_t below(uint64_t n) { return (rnd() >> 11) % n; }
static inline void rnd_bytes(uint8_t *b, size_t n) { for (size_t i = 0; i < n; i++) b[i] = (uint8_t)(rnd() >> 32); }
// a varint-range value of any magnitude
static inline uint64_t rnd_vi(void) { return rnd() >> (2 + below(62)); }

static long fails, total;
// the first failure of each check is printed
#define CHECK(c) do { static long bad_; total++; if (!(c)) { fails++; if (!bad_++) printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
static inline int done(const char *what) {
  printf("   %s: %ld checks, %ld failures\n", what, total, fails);
  return fails != 0;
}

// `name hex` files
typedef struct { uint8_t *p; size_t n; } Hex;
static inline Hex hex_of(const char *s) {
  size_t n = strlen(s) / 2;
  Hex h = { malloc(n + 1), n };
  for (size_t i = 0; i < n; i++) { unsigned v; sscanf(s + 2 * i, "%2x", &v); h.p[i] = (uint8_t)v; }
  return h;
}
static inline Hex vec(const char *file, const char *name) {
  FILE *f = fopen(file, "r");
  static char line[1 << 16];
  size_t k = strlen(name);
  while (f && fgets(line, sizeof line, f)) {
    if (!strncmp(line, name, k) && line[k] == ' ') {
      line[strcspn(line, "\n")] = 0;
      fclose(f);
      return hex_of(line + k + 1);
    }
  }
  printf("no vector %s in %s\n", name, file);
  exit(1);
}
