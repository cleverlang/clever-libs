/* The engine against itself, in memory: handshakes for every group configuration (every
 * mask of groups, shares and accepted groups, HelloRetryRequests included), the P-256 shares
 * and the hellos each side must refuse, and every trust configuration (a CA, a pinned certificate, an
 * ECDSA P-256 CA), application data of many sizes both ways, KeyUpdate
 * both ways with and without a request, close_notify, the failures a client must detect
 * (unknown CA, wrong name, expired, the server's alert), and the API's state errors.
 *
 *   loop CERTDIR
 */
#include "conn.h"

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

static uint64_t rng = 0x243f6a8885a308d3ull;
static uint64_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }
static void fill(uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) p[i] = (uint8_t)rnd(); }

static uint8_t *ca, *ca_p256, *srv_cert, *srv_by_p256, *seed;
static size_t ca_n, ca_p256_n, srv_n, srv_by_p256_n, seed_n;
static uint8_t skey[64];   /* tls13_server_key of the seed */

/* bytes in flight one way, and what the receiver has read */
typedef struct { uint8_t buf[1 << 18]; size_t n; uint8_t *sink; size_t got, cap; } wire;

static int move(conn *from, conn *to, wire *w) {
  int progress = 0;
  for (;;) {
    uint64_t k = conn_output(from, w->buf + w->n, sizeof w->buf - w->n);
    if (k >= TLS13_ERR) return progress;
    if (k == 0) break;
    w->n += k; progress = 1;
  }
  for (;;) {
    uint64_t used = w->n ? conn_feed(to, w->buf, w->n) : 0;
    if (used >= TLS13_ERR) return progress;
    if (used) { memmove(w->buf, w->buf + used, w->n - used); w->n -= used; progress = 1; }
    uint8_t tmp[20000];
    uint64_t r = conn_read(to, tmp, sizeof tmp);
    if (r && r < TLS13_ERR) {
      if (w->sink && w->got + r <= w->cap) memcpy(w->sink + w->got, tmp, r);
      w->got += r; progress = 1;
      continue;
    }
    if (!used) break;
  }
  return progress;
}

static wire ab, ba;
static void pump(conn *c, conn *s) {
  for (int i = 0; i < 100000; i++) {
    int p = move(c, s, &ab) | move(s, c, &ba);
    /* output the receiver produced while consuming may need moving back */
    if (!p) break;
  }
}

static void reset_wires(void) { ab.n = ba.n = 0; ab.got = ba.got = 0; ab.sink = ba.sink = NULL; }

typedef struct {
  unsigned cgroups, cshares, sgroups;
  const uint8_t *anchor; size_t anchor_n;
  const uint8_t *cert; size_t cert_n;
  const char *name;
  uint64_t now;
  unsigned suites;            /* tls13_server_suites, 0: not called */
} cfg;

/* a handshake; 0 when both sides finished */
static int handshake(conn *c, conn *s, const cfg *g) {
  uint8_t ent[160];
  reset_wires();
  fill(ent, 160);
  uint64_t r = tls13_server_new(s->st, s->sl, s->wk, s->wl, s->ks, ent, 160, g->cert, g->cert_n, skey, g->sgroups);
  if (r) { fprintf(stderr, "server_new %llx\n", (unsigned long long)r); return -1; }
  if (g->suites && tls13_server_suites(s->st, s->sl, s->wk, s->wl, g->suites)) return -3;
  fill(ent, 160);
  r = tls13_client_new(c->st, c->sl, c->wk, c->wl, c->ks, ent, 160, (const uint8_t *)g->name, strlen(g->name),
                       g->anchor, g->anchor_n, g->cshares | g->cgroups, g->cshares, g->now);
  if (r) { fprintf(stderr, "client_new %llx\n", (unsigned long long)r); return -1; }
  pump(c, s);
  return (conn_status(c) & conn_status(s) & ST_HS_DONE) ? 0 : 1;
}

/* n bytes from a to b, checked */
static int transfer(conn *a, conn *b, wire *w, int a_is_client, size_t n) {
  static uint8_t msg[300000], got[300000];
  fill(msg, n);
  w->sink = got; w->got = 0; w->cap = sizeof got;
  size_t sent = 0;
  conn *c = a_is_client ? a : b, *s = a_is_client ? b : a;
  for (int i = 0; i < 100000 && (sent < n || w->got < n); i++) {
    if (sent < n) {
      uint64_t k = conn_write(a, msg + sent, n - sent);
      if (k >= TLS13_ERR) return -1;
      sent += k;
    }
    pump(c, s);
    if (n == 0) break;
  }
  w->sink = NULL;
  return (w->got == n && memcmp(msg, got, n) == 0) ? 0 : 1;
}

/* The suite both sides must agree on (tls13_status bit 56: AES-128-GCM): AES-128-GCM where
 * this build runs it on the AES and carry-less multiply instructions (aesHardware()), else
 * ChaCha20-Poly1305, which is then much faster. run.sh builds this file both ways. */
#if (defined(__ARM_FEATURE_AES) || (defined(__AES__) && defined(__PCLMUL__))) && !defined(CLEVER_NO_HW)
#define WANT_AES 1
#else
#define WANT_AES 0
#endif
#define ST_AES (1ull << 56)

/* n bytes from a to b sealed by tls13_seal straight into a buffer of exactly the size
 * tls13_sealed_size gives; fed whole (feed > 0: in pieces of that many bytes) */
static int seal_transfer(conn *a, conn *b, size_t n, size_t feed) {
  static uint8_t msg[300000], got[300000], rec[310000];
  fill(msg, n);
  uint64_t want = tls13_sealed_size(n);
  if (want > sizeof rec - 16) return -1;
  memset(rec + want, 0xAA, 16);
  if (n && tls13_seal(a->st, a->sl, a->wk, a->wl, a->ks, msg, n, rec, want - 1) < TLS13_ERR) return -2;   /* too small: nothing sealed */
  if (tls13_seal(a->st, a->sl, a->wk, a->wl, a->ks, msg, n, rec, want + 16) != want) return -3;
  for (int i = 0; i < 16; i++) if (rec[want + i] != 0xAA) return -4;
  size_t off = 0, r = 0;
  for (long i = 0; i < 1000000 && (off < want || r < n); i++) {
    size_t k = want - off; if (feed && k > feed) k = feed;
    uint64_t u = k ? conn_feed(b, rec + off, k) : 0;
    if (u >= TLS13_ERR) return -5;
    off += u;
    uint64_t g;
    while ((g = conn_read(b, got + r, sizeof got - r)) && g < TLS13_ERR) r += g;
  }
  return r == n && !memcmp(got, msg, n) ? 0 : -6;
}

static void test_config(const char *what, const cfg *g, unsigned want_group, int want_hrr) {
  const int want_aes = g->suites == 1 ? 1 : g->suites == 2 ? 0 : WANT_AES;
  conn c, s;
  conn_alloc(&c); conn_alloc(&s);
  int r = handshake(&c, &s, g);
  uint64_t cs = conn_status(&c), ss = conn_status(&s);
  CHECK(r == 0, "%s: handshake (client %llx server %llx)", what, (unsigned long long)cs, (unsigned long long)ss);
  if (r == 0) {
    CHECK(status_group(cs) == want_group && status_group(ss) == want_group, "%s: group %x/%x, want %x", what,
          status_group(cs), status_group(ss), want_group);
    CHECK(!!(cs & ST_HRR) == want_hrr && !!(ss & ST_HRR) == want_hrr, "%s: HelloRetryRequest", what);
    CHECK(!!(cs & ST_AES) == want_aes && !!(ss & ST_AES) == want_aes, "%s: suite %s/%s, want %s", what,
          (cs & ST_AES) ? "AES-128-GCM" : "ChaCha20-Poly1305", (ss & ST_AES) ? "AES-128-GCM" : "ChaCha20-Poly1305",
          want_aes ? "AES-128-GCM" : "ChaCha20-Poly1305");
    size_t sizes[] = {1, 2, 15, 16, 17, 100, 1000, 16383, 16384, 16385, 40000, 100000, 262144};
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
      CHECK(transfer(&c, &s, &ab, 1, sizes[i]) == 0, "%s: client -> server %zu", what, sizes[i]);
      CHECK(transfer(&s, &c, &ba, 0, sizes[i]) == 0, "%s: server -> client %zu", what, sizes[i]);
    }
    size_t ssizes[] = {0, 1, 111, 112, 113, 127, 128, 1000, 16383, 16384, 16385, 100000, 262144};
    for (size_t i = 0; i < sizeof ssizes / sizeof *ssizes; i++) {
      int e1 = seal_transfer(&c, &s, ssizes[i], 0), e2 = seal_transfer(&s, &c, ssizes[i], i % 2 ? 1000 : 7);
      CHECK(e1 == 0, "%s: tls13_seal client -> server %zu: %d", what, ssizes[i], e1);
      CHECK(e2 == 0, "%s: tls13_seal server -> client %zu in pieces: %d", what, ssizes[i], e2);
    }
    {
      /* records waiting in the output buffer go first: tls13_seal refuses until they are out */
      uint8_t rec[64];
      CHECK(conn_write(&c, (const uint8_t *)"a", 1) == 1 &&
            tls13_seal(c.st, c.sl, c.wk, c.wl, c.ks, (const uint8_t *)"b", 1, rec, sizeof rec) >= TLS13_ERR, "%s: tls13_seal past waiting output", what);
      pump(&c, &s);
      CHECK(seal_transfer(&c, &s, 10, 0) == 0 && transfer(&c, &s, &ab, 1, 10) == 0, "%s: tls13_seal and tls13_write in turn", what);
      CHECK(tls13_sealed_size(~0ull) >= TLS13_ERR, "sealed size of too much");
    }
    /* KeyUpdate: each side, with and without asking the other */
    for (int req = 0; req < 2; req++) {
      CHECK(conn_key_update(&c, req) == 0, "%s: client key update", what);
      CHECK(transfer(&c, &s, &ab, 1, 5000) == 0 && transfer(&s, &c, &ba, 0, 5000) == 0, "%s: after client KU(%d)", what, req);
      CHECK(conn_key_update(&s, req) == 0, "%s: server key update", what);
      CHECK(transfer(&c, &s, &ab, 1, 5000) == 0 && transfer(&s, &c, &ba, 0, 5000) == 0, "%s: after server KU(%d)", what, req);
    }
    for (int k = 0; k < 20; k++) conn_key_update(&c, 1);
    CHECK(transfer(&c, &s, &ab, 1, 777) == 0 && transfer(&s, &c, &ba, 0, 777) == 0, "%s: after 20 KUs", what);
    CHECK(conn_close(&c) == 0, "%s: client close", what);
    pump(&c, &s);
    CHECK(conn_status(&s) & ST_CLOSED_RECV, "%s: server saw close_notify", what);
    static const uint8_t zeros[432] = {0};
    CHECK(!memcmp(c.ks + 192, zeros, 432) && !memcmp(s.ks + 624, zeros, 432) &&
          !memcmp(c.ks + 2880, zeros, 44) && !memcmp(s.ks + 2928, zeros, 44) &&
          !memcmp(c.ks + 2784, zeros, 32) && !memcmp(s.ks + 2784, zeros, 32),
          "%s: closed direction retired", what);
    CHECK(!conn_key_update(&s, 0) && !transfer(&s, &c, &ba, 0, 31),
          "%s: open direction can rekey and send", what);
    CHECK(conn_write(&c, (const uint8_t *)"x", 1) >= TLS13_ERR, "%s: write after close", what);
    { uint8_t rec[64]; CHECK(tls13_seal(c.st, c.sl, c.wk, c.wl, c.ks, (const uint8_t *)"x", 1, rec, 64) >= TLS13_ERR, "%s: tls13_seal after close", what); }
    CHECK(conn_close(&s) == 0, "%s: server close", what);
    pump(&c, &s);
    CHECK(conn_status(&c) & ST_CLOSED_RECV, "%s: client saw close_notify", what);
    CHECK(!(conn_status(&c) & ST_FAILED) && !(conn_status(&s) & ST_FAILED), "%s: no failure", what);
  }
  conn_free(&c); conn_free(&s);
}

/* Set the next record number in a test fixture (layout.clvr, little endian). */
static void set_seq(conn *p, int writing, uint64_t seq) {
  size_t at = writing ? 56 : 48;
  for (int i = 0; i < 8; i++) p->st[at + i] = (uint8_t)(seq >> (8 * i));
}

static void record_edges(const cfg *g) {
  conn c, s;
  conn_alloc(&c); conn_alloc(&s);
  CHECK(!handshake(&c, &s, g), "record limit handshake");
  uint64_t limit = (conn_status(&c) >> 56 & 1) ? (1ull << 24) : UINT64_MAX - 1;
  static const uint8_t msg[16385] = {1}, empty[] = {23, 3, 3, 0, 0};
  static const uint8_t zeros[3072] = {0};
  CHECK(!memcmp(c.ks, zeros, 192) && !memcmp(s.ks, zeros, 192) &&
        !memcmp(c.ks + 1056, zeros, 1728) && !memcmp(s.ks + 1056, zeros, 1728) &&
        !memcmp(s.ks + 2848, zeros, 32), "retired handshake material");
  set_seq(&c, 1, limit - 2);
  set_seq(&s, 0, limit - 2);
  CHECK(conn_write(&c, msg, sizeof msg) == 16384, "partial write at per-key limit");
  pump(&c, &s);
  CHECK(ab.got == 16384 && conn_write(&c, msg, 1) == TLS13_ERR + 4, "rekey required");
  CHECK(!conn_key_update(&c, 0), "final record reserved for key update");
  pump(&c, &s);
  CHECK(!transfer(&c, &s, &ab, 1, 20), "new key usable");
  set_seq(&c, 1, limit);
  CHECK(conn_write(&c, msg, 1) == TLS13_ERR + 4 && (conn_status(&c) & ST_FAILED) &&
        !memcmp(c.ks, zeros, sizeof zeros), "hard limit terminal");
  CHECK(conn_write(&s, msg, 4) == 4, "queued local data");
  CHECK(conn_feed(&s, empty, sizeof empty) == sizeof empty && status_alert(conn_status(&s)) == 20,
        "empty outer record rejected immediately");
  CHECK(conn_output(&s, ba.buf, sizeof ba.buf) == 24, "only local fatal alert retained");

  CHECK(!handshake(&c, &s, g), "read limit handshake");
  set_seq(&s, 0, limit);
  CHECK(conn_write(&c, msg, 1) == 1, "record for exhausted reader");
  pump(&c, &s);
  CHECK((conn_status(&s) & ST_FAILED) && status_alert(conn_status(&s)) == 80 &&
        !memcmp(s.ks, zeros, sizeof zeros), "read limit terminal");
  conn_free(&c); conn_free(&s);
}

static void test_reject(const char *what, const cfg *g, unsigned want_alert) {
  conn c, s;
  conn_alloc(&c); conn_alloc(&s);
  int r = handshake(&c, &s, g);
  uint64_t cs = conn_status(&c), ss = conn_status(&s);
  CHECK(r != 0 && (cs & ST_FAILED) && status_alert(cs) == want_alert, "%s: client alert %u (status %llx), want %u",
        what, status_alert(cs), (unsigned long long)cs, want_alert);
  CHECK((ss & ST_FAILED) && status_alert(ss) == 256 + want_alert, "%s: server received alert %u, want %u", what,
        status_alert(ss), 256 + want_alert);
  conn_free(&c); conn_free(&s);
}

/* Every pair of masks: the group the server takes is the client's first share it accepts,
 * else (HelloRetryRequest) the first accepted group the client names, in the client's order
 * X25519MLKEM768, X25519, secp256r1; none in common: handshake_failure. */
static void every_mask(const cfg *base) {
  static const unsigned bit[3] = {2, 1, 4}, code[3] = {0x11ec, 0x001d, 0x0017};
  for (unsigned cg = 1; cg < 8; cg++)
    for (unsigned sh = 1; sh < 8; sh++)
      for (unsigned sg = 1; sg < 8; sg++) {
        if (sh & ~cg) continue;
        unsigned want = 0;
        int hrr = !(sh & sg);
        for (int i = 2; i >= 0; i--) if (bit[i] & sg & (hrr ? cg : sh)) want = code[i];
        cfg g = *base;
        g.cgroups = cg; g.cshares = sh; g.sgroups = sg;
        conn c, s;
        conn_alloc(&c); conn_alloc(&s);
        int r = handshake(&c, &s, &g);
        uint64_t cs = conn_status(&c), ss = conn_status(&s);
        if (want) {
          CHECK(r == 0 && status_group(cs) == want && status_group(ss) == want && !!(cs & ST_HRR) == hrr && !!(ss & ST_HRR) == hrr,
                "groups %u, shares %u, server %u: status %llx/%llx, want group %x, retry %d", cg, sh, sg,
                (unsigned long long)cs, (unsigned long long)ss, want, hrr);
          CHECK(!transfer(&c, &s, &ab, 1, 100) && !transfer(&s, &c, &ba, 0, 100), "groups %u, shares %u, server %u: data", cg, sh, sg);
        } else {
          CHECK(r != 0 && status_alert(ss) == 40 && status_alert(cs) == 256 + 40, "groups %u, server %u: no common group", cg, sg);
        }
        conn_free(&c); conn_free(&s);
      }
}

static void add16(uint8_t *p, int d) { int v = (p[0] << 8 | p[1]) + d; p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

/* In the ClientHello (server 0) or ServerHello (server 1) that starts b, whose last field is a
 * P-256 share of 65 bytes, a ClientHello's only one: that share replaced by share[0, k), every length around it
 * corrected. The new length of b. */
static size_t put_share(uint8_t *b, size_t n, int server, const uint8_t *share, size_t k) {
  size_t end = 5 + ((size_t)b[3] << 8 | b[4]), at = end - 65;
  int d = (int)k - 65;
  CHECK(b[at - 4] == 0 && b[at - 3] == 0x17 && b[at - 2] == 0 && b[at - 1] == 65, "a P-256 share ends the hello");
  add16(b + 3, d); add16(b + 7, d);              /* record, message */
  add16(b + (server ? 79 : 84), d);              /* extensions */
  if (!server) add16(b + at - 8, d);             /* key_share: the extension */
  add16(b + at - 6, d);                          /* ... the list of shares, or the server's extension */
  add16(b + at - 2, d);                          /* ... the share */
  memmove(b + at + k, b + end, n - end);
  memcpy(b + at, share, k);
  return n + k - 65;
}

/* what one side has to send, given to the other as it is or changed */
static size_t take(conn *a, uint8_t *b, size_t cap) { uint64_t n = conn_output(a, b, cap); return n < TLS13_ERR ? n : 0; }

/* a client and a server with fresh entropy, nothing sent yet */
static void pair(conn *c, conn *s, unsigned groups, unsigned shares, unsigned accepts) {
  uint8_t ent[160];
  conn_alloc(c); conn_alloc(s);
  fill(ent, 160);
  CHECK(!tls13_server_new(s->st, s->sl, s->wk, s->wl, s->ks, ent, 160, srv_cert, srv_n, skey, accepts), "server");
  fill(ent, 160);
  CHECK(!tls13_client_new(c->st, c->sl, c->wk, c->wl, c->ks, ent, 160, (const uint8_t *)"localhost", 9, ca, ca_n, groups, shares, 0), "client");
}

/* A P-256 share of a wrong length or form, out of range or off the curve ends the handshake
 * with illegal_parameter (RFC 8446 §4.2.8.2), on either side, in the first flight and after
 * a HelloRetryRequest; the key store is erased. */
static void wrong_shares(void) {
  static const uint8_t p[32] = {0xff, 0xff, 0xff, 0xff, 0, 0, 0, 1, [20] = 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
  static const uint8_t y5[32] = {   /* (5, y5) is on the curve */
    0x45, 0x92, 0x43, 0xb9, 0xaa, 0x58, 0x18, 0x06, 0xfe, 0x91, 0x3b, 0xce, 0x99, 0x81, 0x7a, 0xde,
    0x11, 0xca, 0x50, 0x3c, 0x64, 0xd9, 0xa3, 0xc5, 0x33, 0x41, 0x5c, 0x08, 0x32, 0x48, 0xfb, 0xcc};
  static const uint8_t y0[32] = {   /* (0, y0) is on the curve */
    0x66, 0x48, 0x5c, 0x78, 0x0e, 0x2f, 0x83, 0xd7, 0x24, 0x33, 0xbd, 0x5d, 0x84, 0xa0, 0x6b, 0xb6,
    0x54, 0x1c, 0x2a, 0xf3, 0x1d, 0xae, 0x87, 0x17, 0x28, 0xbf, 0x85, 0x6a, 0x17, 0x4f, 0x93, 0xf4};
  static const uint8_t x1[32] = {   /* (x1, 1) is on the curve */
    0x09, 0xe7, 0x8d, 0x4e, 0xf6, 0x0d, 0x05, 0xf7, 0x50, 0xf6, 0x63, 0x62, 0x09, 0x09, 0x2b, 0xc4,
    0x3c, 0xbd, 0xd6, 0xb4, 0x7e, 0x11, 0xa9, 0xde, 0x20, 0xa9, 0xfe, 0xb2, 0xa5, 0x0b, 0xb9, 0x6c};
  static const char *name[] = {"unchanged", "64 bytes", "66 bytes", "1 byte", "compressed", "x alone", "form 0", "form 2", "form 3",
    "hybrid form", "y changed", "x changed", "x + p", "y + p", "x = p", "zeros", "(0, 0)", "all ones"};
  static uint8_t b[1 << 16];
  for (int server = 0; server < 2; server++)      /* whose share is wrong */
    for (int retry = 0; retry < 2; retry++)
      for (int k = 0; k < (int)(sizeof name / sizeof *name); k++) {
        uint8_t v[66];
        conn c, s;
        pair(&c, &s, retry ? 5 : 4, retry ? 1 : 4, 4);
        if (retry) {
          size_t n = take(&c, b, sizeof b);
          CHECK(conn_feed(&s, b, n) == n, "first ClientHello");
          n = take(&s, b, sizeof b);
          CHECK(conn_feed(&c, b, n) == n && (conn_status(&c) & ST_HRR), "HelloRetryRequest");
        }
        size_t n = take(&c, b, sizeof b), skip = 0;
        if (retry) { skip = 6; CHECK(b[0] == 20, "ChangeCipherSpec first"); }   /* before the second ClientHello */
        if (server) { CHECK(conn_feed(&s, b, n) == n, "ClientHello"); n = take(&s, b, sizeof b); skip = 0; }
        uint8_t *m = b + skip;
        size_t len = 65;
        memcpy(v, m + 5 + (m[3] << 8 | m[4]) - 65, 65); v[65] = 0;
        switch (k) {
          case 1: len = 64; break;
          case 2: len = 66; break;
          case 3: len = 1; v[0] = 0; break;                      /* SEC 1's point at infinity */
          case 4: len = 33; v[0] = (uint8_t)(2 + (v[64] & 1)); break;
          case 5: len = 32; memmove(v, v + 1, 32); break;
          case 6: v[0] = 0; break;
          case 7: v[0] = 2; break;
          case 8: v[0] = 3; break;
          case 9: v[0] = (uint8_t)(6 + (v[64] & 1)); break;
          case 10: v[64] ^= 1; break;
          case 11: v[32] ^= 1; break;
          case 12: memcpy(v + 1, p, 32); v[20] = 1; memset(v + 21, 0, 12); v[32] = 4; memcpy(v + 33, y5, 32); break;
          case 13: memcpy(v + 1, x1, 32); memcpy(v + 33, p, 32); v[52] = 1; memset(v + 53, 0, 12); break;
          case 14: memcpy(v + 1, p, 32); memcpy(v + 33, y0, 32); break;   /* the point (0, y0), if p were taken for 0 */
          case 15: memset(v, 0, 65); break;
          case 16: memset(v + 1, 0, 64); break;
          case 17: memset(v + 1, 0xff, 64); break;
        }
        n = skip + put_share(m, n - skip, server, v, len);
        conn *to = server ? &c : &s, *from = server ? &s : &c;
        uint64_t used = conn_feed(to, b, n), st = conn_status(to);
        if (k == 0) {
          CHECK(used == n && !(st & ST_FAILED), "the unchanged share is taken (server's %d, retry %d)", server, retry);
        } else {
          uint8_t acc = 0;
          for (int i = 0; i < 3072; i++) acc |= to->ks[i];
          CHECK((st & ST_FAILED) && status_alert(st) == 47 && !acc, "share %s (server's %d, retry %d): status %llx", name[k], server, retry,
                (unsigned long long)st);
          n = take(to, b, sizeof b);
          conn_feed(from, b, n);
          if (!server) CHECK(status_alert(conn_status(from)) == 256 + 47, "share %s: the alert arrives", name[k]);
        }
        conn_free(&c); conn_free(&s);
      }
}

/* A client that names secp256r1 before X25519: the server still takes X25519, from the
 * shares and in a HelloRetryRequest. (The hello is changed in flight, so nothing more than
 * the server's choice comes of it.) */
static void p256_last(void) {
  for (int retry = 0; retry < 2; retry++) {
    static uint8_t b[1 << 16];
    uint8_t t[69];
    conn c, s;
    pair(&c, &s, 7, retry ? 2 : 5, 5);
    size_t n = take(&c, b, sizeof b), at = 0;
    for (size_t i = 0; i + 6 <= n; i++) if (!memcmp(b + i, "\x11\xec\x00\x1d\x00\x17", 6)) at = i;
    CHECK(at, "supported_groups");
    memcpy(b + at + 2, "\x00\x17\x00\x1d", 4);
    if (!retry) {   /* the two shares, 36 and 69 bytes, end the message */
      memcpy(t, b + n - 69, 69);
      memmove(b + n - 36, b + n - 105, 36);
      memcpy(b + n - 105, t, 69);
    }
    CHECK(conn_feed(&s, b, n) == n && status_group(conn_status(&s)) == 0x001d && !!(conn_status(&s) & ST_HRR) == retry,
          "secp256r1 comes last (retry %d): status %llx", retry, (unsigned long long)conn_status(&s));
    conn_free(&c); conn_free(&s);
  }
}

/* What only a peer gone wrong sends, made from the engine's own hellos (RFC 8446 §4.1.4,
 * §4.2.8): a HelloRetryRequest for secp256r1 to a client that did not name it or has sent its
 * share, the share of a group the server did not ask for, a group's share twice: all
 * illegal_parameter. A server without secp256r1 ignores its shares, twice or not. */
static void wrong_hellos(void) {
  static uint8_t b[1 << 16];
  static const struct { unsigned groups, shares, accepts; const char *what; } r[3] = {
    {3, 1, 2, "retry to a group never named"}, {5, 4, 1, "retry to a group whose share was sent"}, {7, 2, 5, "share of a group not asked for"}};
  for (int i = 0; i < 3; i++) {
    conn c, s;
    pair(&c, &s, r[i].groups, r[i].shares, r[i].accepts);
    size_t n = take(&c, b, sizeof b);
    CHECK(conn_feed(&s, b, n) == n, "first ClientHello");
    n = take(&s, b, sizeof b);
    size_t end = 5 + ((size_t)b[3] << 8 | b[4]);
    CHECK((conn_status(&s) & ST_HRR) && b[end - 5] == 51, "the group ends the HelloRetryRequest");
    b[end - 2] = 0; b[end - 1] = 0x17;
    conn_feed(&c, b, n);
    if (i == 2) { n = take(&c, b, sizeof b); CHECK(n > 65 && b[n - 65] == 4, "second ClientHello"); conn_feed(&s, b, n); }
    uint64_t st = conn_status(i == 2 ? &s : &c);
    CHECK((st & ST_FAILED) && status_alert(st) == 47, "%s: status %llx", r[i].what, (unsigned long long)st);
    conn_free(&c); conn_free(&s);
  }
  for (unsigned accepts = 1; accepts < 8; accepts++) {
    uint8_t v[134] = {0};
    conn c, s;
    pair(&c, &s, 7, 4, accepts);
    size_t n = take(&c, b, sizeof b), at = n - 65;
    memcpy(v, b + at, 65); memcpy(v + 65, b + at - 4, 4); memcpy(v + 69, v, 65);
    n = put_share(b, n, 0, v, sizeof v);
    b[at - 2] = 0; b[at - 1] = 65;
    conn_feed(&s, b, n);
    uint64_t st = conn_status(&s);
    CHECK(accepts & 4 ? (st & ST_FAILED) && status_alert(st) == 47 : !(st & ST_FAILED) && (st & ST_HRR),
          "two secp256r1 shares, server %u: status %llx", accepts, (unsigned long long)st);
    conn_free(&c); conn_free(&s);
  }
}

/* A HelloRetryRequest with a cookie and no group: the second ClientHello is the first with the
 * same P-256 share, and the cookie after it. */
static void cookie_retry(void) {
  static uint8_t h[1 << 16], b[1 << 16];
  uint8_t cookie[46] = {0, 44, 0, 42, 0, 40};
  fill(cookie + 6, 40);
  conn c, s;
  pair(&c, &s, 5, 4, 1);
  size_t n = take(&c, h, sizeof h);
  CHECK(conn_feed(&s, h, n) == n && take(&s, b, sizeof b), "HelloRetryRequest");
  size_t end = 5 + ((size_t)b[3] << 8 | b[4]);
  memcpy(b + end - 6, cookie, 46);               /* in the place of key_share */
  add16(b + 3, 40); add16(b + 7, 40); add16(b + 79, 40);
  CHECK(conn_feed(&c, b, end + 40) == end + 40 && !(conn_status(&c) & ST_FAILED), "cookie taken");
  size_t m = take(&c, b, sizeof b);              /* after a ChangeCipherSpec, 6 bytes */
  CHECK(m == 6 + n + 46 && !memcmp(b + 6 + n - 65, h + n - 65, 65) && !memcmp(b + 6 + n, cookie, 46), "the same share, and the cookie");
  conn_free(&c); conn_free(&s);
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: loop CERTDIR\n"); return 2; }
  char p[1024];
  snprintf(p, sizeof p, "%s/ca.der", argv[1]); ca = read_file(p, &ca_n);
  snprintf(p, sizeof p, "%s/ca-p256.der", argv[1]); ca_p256 = read_file(p, &ca_p256_n);
  snprintf(p, sizeof p, "%s/ed25519.der", argv[1]); srv_cert = read_file(p, &srv_n);
  snprintf(p, sizeof p, "%s/ed25519-by-p256.der", argv[1]); srv_by_p256 = read_file(p, &srv_by_p256_n);
  snprintf(p, sizeof p, "%s/ed25519.seed", argv[1]); seed = read_file(p, &seed_n);
  tls13_server_key(skey, seed);

  cfg base = {3, 3, 3, ca, ca_n, srv_cert, srv_n, "localhost", 0};
  record_edges(&base);
  cfg g;
  g = base; g.cgroups = g.cshares = g.sgroups = 4; record_edges(&g);
  every_mask(&base);
  wrong_shares();
  p256_last();
  wrong_hellos();
  cookie_retry();
  g = base; test_config("both groups, both shares", &g, 0x11ec, 0);
  g = base; g.cgroups = 1; g.cshares = 1; g.sgroups = 1; test_config("X25519 only", &g, 0x001d, 0);
  g = base; g.cgroups = 2; g.cshares = 2; g.sgroups = 2; test_config("X25519MLKEM768 only", &g, 0x11ec, 0);
  g = base; g.cshares = 1; g.sgroups = 3; test_config("X25519 share, server takes it", &g, 0x001d, 0);
  g = base; g.cshares = 1; g.sgroups = 2; test_config("HRR to X25519MLKEM768", &g, 0x11ec, 1);
  g = base; g.cshares = 2; g.sgroups = 1; test_config("HRR to X25519", &g, 0x001d, 1);
  g = base; g.cgroups = g.cshares = g.sgroups = 4; test_config("secp256r1 only", &g, 0x0017, 0);
  g = base; g.cgroups = 5; g.cshares = 1; g.sgroups = 4; test_config("HRR to secp256r1", &g, 0x0017, 1);
  g = base; g.cgroups = 7; g.cshares = 2; g.sgroups = 4; test_config("HRR from X25519MLKEM768 to secp256r1", &g, 0x0017, 1);
  g = base; g.cgroups = 5; g.cshares = 4; g.sgroups = 1; test_config("HRR from secp256r1 to X25519", &g, 0x001d, 1);
  g = base; g.cgroups = 7; g.cshares = 7; g.sgroups = 4; g.suites = 2; test_config("all shares, secp256r1, ChaCha20-Poly1305 only", &g, 0x0017, 0);
  g = base; g.anchor = srv_cert; g.anchor_n = srv_n; test_config("pinned certificate", &g, 0x11ec, 0);
  g = base; g.anchor = ca_p256; g.anchor_n = ca_p256_n; g.cert = srv_by_p256; g.cert_n = srv_by_p256_n;
  test_config("ECDSA P-256 CA", &g, 0x11ec, 0);
  g = base; g.name = "LocalHost"; test_config("name case", &g, 0x11ec, 0);
  g = base; g.name = ""; test_config("no server name", &g, 0x11ec, 0);
  g = base; g.now = 1800000000; test_config("within validity", &g, 0x11ec, 0);
  /* tls13_server_suites: the server takes only the suite it is given, with either group */
  g = base; g.suites = 2; test_config("server: ChaCha20-Poly1305 only", &g, 0x11ec, 0);
  g = base; g.cgroups = 1; g.cshares = 1; g.sgroups = 1; g.suites = 2; test_config("X25519, ChaCha20-Poly1305 only", &g, 0x001d, 0);
  g = base; g.suites = 1; test_config("server: AES-128-GCM only", &g, 0x11ec, 0);
  g = base; g.cshares = 1; g.sgroups = 2; g.suites = 2; test_config("HRR, ChaCha20-Poly1305 only", &g, 0x11ec, 1);
  {
    conn c, s;
    uint8_t ent[160];
    conn_alloc(&c); conn_alloc(&s);
    fill(ent, 160);
    CHECK(tls13_server_new(s.st, s.sl, s.wk, s.wl, s.ks, ent, 160, srv_cert, srv_n, skey, 3) == 0, "server_new for tls13_server_suites");
    CHECK(tls13_server_suites(s.st, s.sl, s.wk, s.wl, 0) == TLS13_ERR + 1 && tls13_server_suites(s.st, s.sl, s.wk, s.wl, 4) == TLS13_ERR + 1,
          "tls13_server_suites: 0 and 4 refused");
    CHECK(tls13_server_suites(c.st, c.sl, c.wk, c.wl, 1) >= TLS13_ERR, "tls13_server_suites: not a connection");
    fill(ent, 160);
    CHECK(tls13_client_new(c.st, c.sl, c.wk, c.wl, c.ks, ent, 160, (const uint8_t *)"localhost", 9, ca, ca_n, 3, 3, 0) == 0 &&
          tls13_server_suites(c.st, c.sl, c.wk, c.wl, 1) >= TLS13_ERR, "tls13_server_suites: a client refused");
    reset_wires(); pump(&c, &s);
    CHECK(tls13_server_suites(s.st, s.sl, s.wk, s.wl, 2) >= TLS13_ERR, "tls13_server_suites: after the ClientHello refused");
    conn_free(&c); conn_free(&s);
  }

  g = base; g.anchor = ca_p256; g.anchor_n = ca_p256_n; test_reject("unknown CA", &g, 48);
  g = base; g.name = "example.com"; test_reject("wrong name", &g, 42);
  g = base; g.name = "localhost.evil"; test_reject("longer name", &g, 42);
  g = base; g.now = 4102444800ull * 2; test_reject("expired", &g, 45);
  g = base; g.now = 100; test_reject("not yet valid", &g, 45);
  g = base; g.cgroups = 1; g.cshares = 1; g.sgroups = 2;
  {
    conn c, s;
    conn_alloc(&c); conn_alloc(&s);
    int r = handshake(&c, &s, &g);
    CHECK(r != 0 && status_alert(conn_status(&s)) == 40 && status_alert(conn_status(&c)) == 256 + 40,
          "no common group: server handshake_failure (%llx / %llx)", (unsigned long long)conn_status(&s),
          (unsigned long long)conn_status(&c));
    conn_free(&c); conn_free(&s);
  }

  /* API errors */
  {
    conn c;
    conn_alloc(&c);
    uint8_t ent[160] = {0};
    CHECK(tls13_client_new(c.st, c.sl - 1, c.wk, c.wl, c.ks, ent, 160, NULL, 0, ca, ca_n, 3, 3, 0) >= TLS13_ERR, "small state");
    CHECK(tls13_client_new(c.st, c.sl, c.wk, c.wl, c.ks, ent, 159, NULL, 0, ca, ca_n, 3, 3, 0) >= TLS13_ERR, "short entropy");
    CHECK(tls13_client_new(c.st, c.sl, c.wk, c.wl, c.ks, ent, 160, NULL, 0, ca, ca_n, 1, 2, 0) >= TLS13_ERR, "shares outside groups");
    CHECK(tls13_client_new(c.st, c.sl, c.wk, c.wl, c.ks, ent, 160, NULL, 0, ca, ca_n, 3, 4, 0) >= TLS13_ERR, "secp256r1 share outside groups");
    CHECK(tls13_client_new(c.st, c.sl, c.wk, c.wl, c.ks, ent, 160, NULL, 0, ca, ca_n, 8, 8, 0) >= TLS13_ERR &&
          tls13_client_new(c.st, c.sl, c.wk, c.wl, c.ks, ent, 160, NULL, 0, ca, ca_n, 15, 1, 0) >= TLS13_ERR &&
          tls13_server_new(c.st, c.sl, c.wk, c.wl, c.ks, ent, 160, srv_cert, srv_n, skey, 8) >= TLS13_ERR &&
          tls13_server_new(c.st, c.sl, c.wk, c.wl, c.ks, ent, 160, srv_cert, srv_n, skey, 0) >= TLS13_ERR, "groups out of range");
    CHECK(tls13_client_new(c.st, c.sl, c.wk, c.wl, c.ks, ent, 160, NULL, 0, ca, 10, 3, 3, 0) >= TLS13_ERR, "bad anchor");
    CHECK(conn_status(&c) >= TLS13_ERR && conn_feed(&c, ent, 10) >= TLS13_ERR, "not a connection");
    CHECK(tls13_server_new(c.st, c.sl, c.wk, c.wl, c.ks, ent, 160, ca, ca_n, skey, 3) >= TLS13_ERR, "certificate of another key");
    { uint8_t k2[64]; memcpy(k2, skey, 64); k2[40] ^= 1;
      CHECK(tls13_server_new(c.st, c.sl, c.wk, c.wl, c.ks, ent, 160, srv_cert, srv_n, k2, 3) >= TLS13_ERR, "key not the certificate's"); }
    CHECK(tls13_client_new(c.st, c.sl, c.wk, c.wl, c.ks, ent, 160, NULL, 0, ca, ca_n, 3, 3, 0) == 0, "client ok");
    CHECK(conn_write(&c, ent, 1) >= TLS13_ERR && conn_key_update(&c, 0) >= TLS13_ERR, "write before handshake");
    { uint8_t rec[64]; CHECK(tls13_seal(c.st, c.sl, c.wk, c.wl, c.ks, ent, 1, rec, 64) >= TLS13_ERR, "tls13_seal before handshake"); }
    conn_free(&c);
  }
  printf("loop: %d checks, %d failures\n", checks, failures);
  return failures != 0;
}
