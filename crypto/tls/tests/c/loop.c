/* The engine against itself, in memory: handshakes for every group configuration
 * (including both HelloRetryRequest directions) and trust configuration (a CA, a pinned
 * certificate, an ECDSA P-256 CA), application data of many sizes both ways, KeyUpdate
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
  g = base; test_config("both groups, both shares", &g, 0x11ec, 0);
  g = base; g.cgroups = 1; g.cshares = 1; g.sgroups = 1; test_config("X25519 only", &g, 0x001d, 0);
  g = base; g.cgroups = 2; g.cshares = 2; g.sgroups = 2; test_config("X25519MLKEM768 only", &g, 0x11ec, 0);
  g = base; g.cshares = 1; g.sgroups = 3; test_config("X25519 share, server takes it", &g, 0x001d, 0);
  g = base; g.cshares = 1; g.sgroups = 2; test_config("HRR to X25519MLKEM768", &g, 0x11ec, 1);
  g = base; g.cshares = 2; g.sgroups = 1; test_config("HRR to X25519", &g, 0x001d, 1);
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
