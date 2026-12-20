/* Two engines, a client and a server, and the wire between them. */
#pragma once
#include "util.h"
typedef struct { uint8_t b[2 * PKT_MAX]; size_t n; } wire;
typedef struct { sess c, s; uint8_t hseed[32], hpk[32], useed[32], upk[32]; } pair;

static void p_versions(pair *p) {
  uint8_t v[256];
  uint64_t n = ssh_version_write(p->c.st, v, sizeof v);
  CHECK(ssh_version_read(p->s.st, p->s.pb, p->s.ks, v, n) == n && ssh_version_done(p->s.st));
  n = ssh_version_write(p->s.st, v, sizeof v);
  CHECK(ssh_version_read(p->c.st, p->c.pb, p->c.ks, v, n) == n && ssh_version_done(p->c.st));
}
static void p_init(pair *p) {
  rndbuf(p->hseed, 32); rndbuf(p->useed, 32);
  ssh_ed25519_public(p->hpk, p->hseed); ssh_ed25519_public(p->upk, p->useed);
  ssh_session_init(p->c.st, p->c.pb, p->c.ks, false);
  ssh_session_init(p->s.st, p->s.pb, p->s.ks, true);
  CHECK(ssh_set_host_key(p->s.st, p->s.pb, p->s.ks, p->hseed) == 0);
  CHECK(ssh_pin_host_key(p->c.st, p->c.pb, p->hpk) == 0);
}
/* one packet of `from` (or 0) delivered to `to`; the payload */
static uint64_t p_move(sess *from, sess *to, uint8_t *pay) {
  static uint8_t b[PKT_MAX + 64];
  uint64_t n = s_next(from, b, sizeof b);
  if (n == 0 || is_err(n)) return n;
  uint64_t t = s_len(to, b);
  CHECK(t == n, "%llx", (unsigned long long)t);
  uint64_t m = s_recv(to, pay, PKT_MAX, b, n);
  CHECK(!is_err(m), "%llx", (unsigned long long)m);
  return m;
}
/* both sides' key exchange packets until neither has any */
static void p_kex(pair *p) {
  static uint8_t pay[PKT_MAX];
  for (int quiet = 0; quiet < 2;) {
    quiet = 0;
    uint64_t a = p_move(&p->c, &p->s, pay), b = p_move(&p->s, &p->c, pay);
    CHECK(!is_err(a) && !is_err(b), "%llx %llx", (unsigned long long)a, (unsigned long long)b);
    if (!a && !b) break;
  }
  CHECK(ssh_open(p->c.st) && ssh_open(p->s.st));
}
static uint64_t p_send(sess *from, sess *to, const uint8_t *m, size_t n, uint8_t *pay) {
  static uint8_t b[PKT_MAX + 64];
  uint64_t k = s_seal(from, b, sizeof b, m, n);
  if (is_err(k)) return k;
  CHECK(s_len(to, b) == k);
  return s_recv(to, pay, PKT_MAX, b, k);
}
static void p_auth(pair *p) {
  static uint8_t m[2048], pay[PKT_MAX]; uint64_t ev[8]; uint8_t pk[32];
  uint64_t n = ssh_auth_request(p->c.st, p->c.pb, m, sizeof m, p->useed, (const uint8_t *)"me", 2);
  CHECK(!is_err(n));
  CHECK(p_send(&p->c, &p->s, m, n, pay) == n && !memcmp(pay, m, n));
  CHECK(ssh_auth_check(p->s.st, p->s.pb, pay, n, pk, ev) == 0 && ev[0] == 1 && ev[2] == 2 && !memcmp(pk, p->upk, 32));
  CHECK(!ssh_authenticated(p->s.st));
  n = ssh_auth_accept(p->s.st, m, sizeof m); CHECK(n == 1);
  CHECK(p_send(&p->s, &p->c, m, n, pay) == 1 && ssh_authenticated(p->c.st) && ssh_authenticated(p->s.st));
}
static void p_up(pair *p) { p_init(p); p_versions(p); p_kex(p); p_auth(p); }
/* a channel: the client's number and the server's */
static void p_channel(pair *p, uint64_t win, uint64_t max, uint64_t *ci, uint64_t *si) {
  static uint8_t m[256], pay[PKT_MAX]; uint64_t ev[8], n;
  n = ssh_channel_open(p->c.st, m, sizeof m, (const uint8_t *)"session", 7, win, max, ev); CHECK(!is_err(n)); *ci = ev[0];
  CHECK(p_send(&p->c, &p->s, m, n, pay) == n && ssh_channel_in(p->s.st, p->s.ks, pay, n, ev) == 0 && ev[0] == 90 && ev[3] == 7); *si = ev[1];
  n = ssh_channel_accept(p->s.st, m, sizeof m, *si, win, max); CHECK(!is_err(n));
  CHECK(p_send(&p->s, &p->c, m, n, pay) == n && ssh_channel_in(p->c.st, p->c.ks, pay, n, ev) == 0 && ev[0] == 91 && ev[1] == *ci);
}
/* a session's public and secret state as one value */
static uint64_t s_hash(const sess *s) { uint64_t h = 1469598103934665603ull; const uint8_t *b = (const uint8_t *)s; for (size_t i = 0; i < sizeof *s; i++) h = (h ^ b[i]) * 1099511628211ull; return h; }
