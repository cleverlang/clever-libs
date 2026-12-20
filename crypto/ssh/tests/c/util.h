/* What the tests share: checks, a seeded generator, and a host around the engine. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_ssh.h"

#define SSH_ERR 0xFFFFFFFFFFFFFF00ull
#define ERR(n) (SSH_ERR + (n))
enum { E_SIZE = 1, E_SPACE, E_MAC, E_FORMAT, E_STRICT, E_STATE, E_SEQ, E_NEGOTIATE, E_KEX, E_SIG, E_WINDOW, E_CHANNEL,
       E_DEAD, E_HOSTKEY, E_ENCRYPTED, E_UNSUPPORTED, E_DISCONNECT };
static inline bool is_err(uint64_t x) { return x >= SSH_ERR; }

static long checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #c); \
  fprintf(stderr, "" __VA_ARGS__); fputc('\n', stderr); exit(1); } } while (0)

static uint64_t rng_s = 0x9E3779B97F4A7C15ull;
static inline uint64_t rnd(void) {                 /* splitmix64 */
  uint64_t z = (rng_s += 0x9E3779B97F4A7C15ull);
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
  return z ^ (z >> 31);
}
static inline void rndbuf(void *p, size_t n) { uint8_t *b = p; for (size_t i = 0; i < n; i++) b[i] = (uint8_t)(rnd() >> 24); }

static inline uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static inline void pbe32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

#define PKT_MAX 262164
typedef struct { uint64_t st[256]; uint8_t pb[12288]; uint8_t ks[5728]; } sess;

static inline uint64_t s_next(sess *s, uint8_t *out, size_t cap) {
  uint8_t e[96], pad[32];
  rndbuf(e, 96); rndbuf(pad, 32);
  return ssh_next(s->st, s->pb, s->ks, out, cap, e, pad);
}
static inline uint64_t s_seal(sess *s, uint8_t *out, size_t cap, const uint8_t *m, size_t n) {
  uint8_t pad[32];
  rndbuf(pad, 32);
  return ssh_seal(s->st, s->ks, out, cap, m, n, pad);
}
static inline uint64_t s_recv(sess *s, uint8_t *out, size_t cap, const uint8_t *pkt, size_t n) {
  return ssh_recv(s->st, s->pb, s->ks, out, cap, pkt, n);
}
static inline uint64_t s_len(sess *s, const uint8_t *hdr) { return ssh_packet_length(s->st, s->ks, hdr); }
