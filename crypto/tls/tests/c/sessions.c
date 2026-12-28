/* In-memory TLS tests. Run from the package root, no sockets required. */
#include "conn.h"
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>
#include <arpa/inet.h>

#define C "tests/certs/"
#define CHECK(x) do { if (!(x)) { ERR_print_errors_fp(stderr); \
  fprintf(stderr, "line %d: %s, alert %u\n", __LINE__, #x, status_alert(conn_status(&peer))); exit(1); } } while (0)
#define BUFS(p) (p)->st,(p)->sl,(p)->wk,(p)->wl
#define ALL(p) BUFS(p),(p)->ks
#define RESUMED (1ull << 57)
static conn peer;
static uint8_t *ca, *leaf, *client, *seed, skey[64];
static size_t ca_n, leaf_n, client_n;
typedef struct { uint8_t meta[576], psk[32]; size_t n; } cache;

static void init(conn *p, int server, int group, cache *entry, uint64_t ms) {
  uint8_t entropy[160];
  arc4random_buf(entropy, sizeof entropy);
  if (server) {
    CHECK(!tls13_server_new(ALL(p), entropy, sizeof entropy, leaf, leaf_n, skey, group));
    if (entry && entry->n)
      CHECK(!tls13_server_session(ALL(p), entry->meta, entry->n, entry->psk, ms));
  } else if (entry) {
    CHECK(!tls13_client_session_new(ALL(p), entropy, sizeof entropy, (uint8_t *)"localhost", 9,
      ca, ca_n, group, group == 3 || group == 5 ? 1 : group, time(NULL), entry->meta, entry->n, entry->psk, ms));
  } else {
    CHECK(!tls13_client_new(ALL(p), entropy, sizeof entropy, (uint8_t *)"localhost", 9,
      ca, ca_n, group, group, time(NULL)));
  }
}

static void issue(conn *p, cache *e) {
  uint8_t id[32];
  arc4random_buf(id, sizeof id);
  e->n = tls13_server_ticket(ALL(p), id, sizeof id, arc4random(), 600, 1000, e->meta, sizeof e->meta, e->psk);
  CHECK(e->n == 96);
  CHECK(tls13_server_ticket(ALL(p), id, sizeof id, 1, 600, 1000, e->meta, sizeof e->meta, e->psk) >= TLS13_ERR);
}
static void save(conn *p, cache *e) {
  e->n = tls13_client_ticket(ALL(p), e->meta, sizeof e->meta, e->psk);
  CHECK(e->n > 64 && e->n <= sizeof e->meta);
}
static void transfer(conn *a, conn *b, int damage) {
  uint8_t buf[40960];
  size_t n = conn_output(a, buf, sizeof buf);
  CHECK(n && n <= sizeof buf);
  if (damage) buf[n - 1] ^= 1;
  CHECK(conn_feed(b, buf, n) == n);
}
static void erased(conn *p) {
  for (size_t i = 0; i < tls13_keys_size(); ++i) CHECK(!p->ks[i]);
}
static void self_test(int group) {
  cache ce = {0}, se = {0};
  conn other;
  conn_alloc(&other);
  conn *c = &other, *s = &peer;
  for (int i = 0; i < 6; ++i) {
    init(c, 0, i == 1 ? group | 1 : group, &ce, i == 4 ? 601100 : 1100);
    if (i == 3) se.meta[64] ^= 1;
    init(s, 1, group, &se, i == 5 ? 601000 : 1100);
    if (i == 3) se.meta[64] ^= 1; /* restore the cache after loading the unknown ID */
    transfer(c, s, i == 2);
    if (i == 2) {
      CHECK(status_alert(conn_status(s)) == 51);
      erased(s);
      continue;
    }
    if (i == 1) { transfer(s, c, 0); transfer(c, s, 0); }
    transfer(s, c, 0);
    transfer(c, s, 0);
    CHECK(conn_status(c) & conn_status(s) & ST_HS_DONE);
    CHECK(!!(conn_status(c) & RESUMED) == (i == 1));
    CHECK(!!(conn_status(s) & RESUMED) == (i == 1));
    if (!i) {
      issue(s, &se);
      transfer(s, c, 0);
      save(c, &ce);
      CHECK(!memcmp(se.psk, ce.psk, 32));
    }
    CHECK(!conn_close(c));
    transfer(c, s, 0);
    CHECK(!conn_close(s));
    transfer(s, c, 0);
    erased(c);
    erased(s);
  }
  // Corrupt the binder vector length, then the mode extension type. The PSK
  // offer is last, with one 32-byte identity and one 32-byte SHA-256 binder.
  for (int i = 0; i < 2; ++i) {
    init(c, 0, 1, &ce, 1200);
    init(s, 1, 1, &se, 1200);
    uint8_t buf[4096];
    size_t n = conn_output(c, buf, sizeof buf);
    CHECK(n > 85 && n <= sizeof buf && buf[n - 84] == 45 && buf[n - 78] == 41);
    if (i == 0) buf[n - 34] ^= 1;
    else buf[n - 84] = 99;
    CHECK(conn_feed(s, buf, n) == n);
    CHECK(status_alert(conn_status(s)) == (i ? 109 : 50));
    erased(s);
  }
  conn_free(&other);
  printf("PASS group %d: ticket round trip, retry, bad binder, unknown ID, expiry, malformed binder, missing modes, erasure\n", group);
}

static void pump(SSL *ssl) {
  uint8_t buf[40960];
  for (int i = 0; i < 32; ++i) {
    size_t n = conn_output(&peer, buf, sizeof buf);
    CHECK(n <= sizeof buf);
    if (n) CHECK(BIO_write(SSL_get_rbio(ssl), buf, n) == (int)n);
    int r = SSL_do_handshake(ssl);
    CHECK(r == 1 || SSL_get_error(ssl, r) == SSL_ERROR_WANT_READ);
    int count = BIO_read(SSL_get_wbio(ssl), buf, sizeof buf);
    if (count > 0) CHECK(conn_feed(&peer, buf, count) == (unsigned)count || (conn_status(&peer) & ST_FAILED));
    if (conn_status(&peer) & ST_FAILED) return;
    if (r == 1 && (conn_status(&peer) & ST_HS_DONE) && !tls13_pending(BUFS(&peer))) return;
  }
  CHECK(0);
}

// Request optional client authentication. A P-256-issued Ed25519 leaf
// must be withheld if signature_algorithms only permits Ed25519.
static void issuer_selection(void) {
  size_t n;
  uint8_t *identity = read_file(C "client-ed25519-by-p256.der", &n);
  SSL_CTX *ctx = SSL_CTX_new(TLS_method());
  CHECK(ctx && SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION));
  CHECK(SSL_CTX_use_certificate_file(ctx, C "ed25519.pem", SSL_FILETYPE_PEM));
  CHECK(SSL_CTX_use_PrivateKey_file(ctx, C "ed25519.key.pem", SSL_FILETYPE_PEM));
  CHECK(SSL_CTX_load_verify_locations(ctx, C "ca-p256.pem", NULL));
  SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
  SSL_CTX_set_num_tickets(ctx, 0);
  for (int allow = 0; allow <= 1; ++allow) {
    CHECK(SSL_CTX_set1_client_sigalgs_list(ctx, allow ? "ed25519:ecdsa_secp256r1_sha256" : "ed25519"));
    SSL *ssl = SSL_new(ctx);
    CHECK(ssl);
    SSL_set_bio(ssl, BIO_new(BIO_s_mem()), BIO_new(BIO_s_mem()));
    SSL_set_accept_state(ssl);
    init(&peer, 0, 1, NULL, 0);
    CHECK(!tls13_client_identity(ALL(&peer), identity, n, seed));
    pump(ssl);
    CHECK((conn_status(&peer) & (ST_FAILED | ST_HS_DONE)) == ST_HS_DONE);
    CHECK(!!SSL_get0_peer_certificate(ssl) == allow);
    SSL_free(ssl);
  }
  SSL_CTX_free(ctx);
  free(identity);
  puts("PASS OpenSSL BIO client identity withheld or selected by issuer signature");
}

static const char *group_name(int group) { return group == 1 ? "X25519" : group == 2 ? "X25519MLKEM768" : "P-256"; }

static void openssl_exchange(int server, int group, int auth, int alert, int early) {
  SSL_CTX *ctx = SSL_CTX_new(TLS_method());
  CHECK(ctx && SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION));
  CHECK(SSL_CTX_set_ciphersuites(ctx, group == 2 ? "TLS_CHACHA20_POLY1305_SHA256" : "TLS_AES_128_GCM_SHA256"));
  CHECK(SSL_CTX_set1_groups_list(ctx, group_name(group)));
  CHECK(SSL_CTX_load_verify_locations(ctx, C "ca.pem", NULL));
  SSL_CTX_set_verify(ctx, (server || auth ? SSL_VERIFY_PEER : SSL_VERIFY_NONE) | (auth ? SSL_VERIFY_FAIL_IF_NO_PEER_CERT : 0), NULL);
  if (!server || (auth && alert != 116)) {
    const char *cert = !server ? C "ed25519.der" : auth == 2 ? C "client-p256.der" : C "client-ed25519.der";
    CHECK(SSL_CTX_use_certificate_file(ctx, cert, SSL_FILETYPE_ASN1));
    CHECK(SSL_CTX_use_PrivateKey_file(ctx, auth == 2 ? C "p256.key.pem" : C "ed25519.key.pem", SSL_FILETYPE_PEM));
  }
  SSL_CTX_set_num_tickets(ctx, auth ? 0 : 1);
  SSL_SESSION *session = NULL;
  cache e = {0};
  for (int round = 0; round < (auth ? 1 : 2); ++round) {
    SSL *ssl = SSL_new(ctx);
    CHECK(ssl);
    SSL_set_bio(ssl, BIO_new(BIO_s_mem()), BIO_new(BIO_s_mem()));
    init(&peer, server, group, auth ? NULL : &e, 1000 + round);
    if (server) {
      SSL_set_connect_state(ssl);
      CHECK(SSL_set_tlsext_host_name(ssl, "localhost") && X509_VERIFY_PARAM_set1_host(SSL_get0_param(ssl), "localhost", 0));
      if (session && early) {
        // Test fixture only. Model a cached OpenSSL session that permits 0-RTT.
        // Offer only the X25519 share initially to force a hybrid retry.
        CHECK(SSL_SESSION_set_max_early_data(session, 16384));
        CHECK(SSL_set1_groups_list(ssl, "*X25519:X25519MLKEM768"));
      }
      if (session) CHECK(SSL_set_session(ssl, session));
      if (session && early) {
        size_t sent = 0;
        CHECK(SSL_write_early_data(ssl, "discard", 7, &sent) && sent == 7);
      }
      if (auth) {
        size_t n;
        uint8_t *anchor = read_file(alert == 48 ? C "ca-p256.der" : C "ca.der", &n);
        CHECK(!tls13_server_require_client(BUFS(&peer), anchor, n, time(NULL)));
        free(anchor);
      }
    } else {
      SSL_set_accept_state(ssl);
      if (auth) CHECK(!tls13_client_identity(ALL(&peer), client, client_n, seed));
    }
    pump(ssl);
    if (early && round) {
      CHECK((conn_status(&peer) & ST_HRR) && SSL_get_early_data_status(ssl) == SSL_EARLY_DATA_REJECTED);
      CHECK(!(conn_status(&peer) & ST_APP_WAITING));
    }
    if (alert) {
      CHECK((conn_status(&peer) & ST_FAILED) && status_alert(conn_status(&peer)) == (unsigned)alert);
      erased(&peer);
    } else {
      CHECK(!(conn_status(&peer) & ST_FAILED) && SSL_get_verify_result(ssl) == X509_V_OK);
      CHECK(SSL_session_reused(ssl) == round && !!(conn_status(&peer) & RESUMED) == round);
      if (auth) CHECK(SSL_get0_peer_certificate(ssl));
      if (!round && !auth && server) issue(&peer, &e);
      CHECK(conn_write(&peer, (uint8_t *)"ping", 4) == 4);
      pump(ssl);
      uint8_t msg[4];
      CHECK(SSL_read(ssl, msg, sizeof msg) == 4 && !memcmp(msg, "ping", 4));
      if (!round && !auth) {
        if (server) {
          session = SSL_get1_session(ssl);
          CHECK(session && SSL_SESSION_is_resumable(session));
        } else save(&peer, &e);
      }
      CHECK(SSL_write(ssl, "pong", 4) == 4);
      pump(ssl);
      CHECK(conn_read(&peer, msg, sizeof msg) == 4 && !memcmp(msg, "pong", 4));
      SSL_set_shutdown(ssl, SSL_SENT_SHUTDOWN | SSL_RECEIVED_SHUTDOWN);
    }
    SSL_free(ssl);
  }
  SSL_SESSION_free(session);
  SSL_CTX_free(ctx);
  printf("PASS OpenSSL BIO Clever %s group %d auth %d alert %d %s\n", server ? "server" : "client",
         group, auth, alert, auth ? "" : early ? "resumed HRR with rejected 0-RTT" : "full + resumed");
}

// Groups that differ: ours (with shares, for a client) against OpenSSL's list, the group both
// must settle on and whether it takes a HelloRetryRequest. A byte each way under the keys.
static void openssl_groups(int server, int groups, int shares, const char *list, unsigned want, int retry) {
  SSL_CTX *ctx = SSL_CTX_new(TLS_method());
  CHECK(ctx && SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION) && SSL_CTX_set1_groups_list(ctx, list));
  CHECK(SSL_CTX_load_verify_locations(ctx, C "ca.pem", NULL));
  CHECK(SSL_CTX_use_certificate_file(ctx, C "ed25519.pem", SSL_FILETYPE_PEM));
  CHECK(SSL_CTX_use_PrivateKey_file(ctx, C "ed25519.key.pem", SSL_FILETYPE_PEM));
  SSL *ssl = SSL_new(ctx);
  CHECK(ssl);
  SSL_set_bio(ssl, BIO_new(BIO_s_mem()), BIO_new(BIO_s_mem()));
  if (server) {
    init(&peer, 1, groups, NULL, 0);
    SSL_set_verify(ssl, SSL_VERIFY_PEER, NULL);
    SSL_set_connect_state(ssl);
  } else {
    uint8_t entropy[160];
    arc4random_buf(entropy, sizeof entropy);
    CHECK(!tls13_client_new(ALL(&peer), entropy, sizeof entropy, (uint8_t *)"localhost", 9, ca, ca_n, groups, shares, time(NULL)));
    SSL_set_accept_state(ssl);
  }
  pump(ssl);
  uint64_t st = conn_status(&peer);
  CHECK((st & (ST_FAILED | ST_HS_DONE)) == ST_HS_DONE && status_group(st) == want && !!(st & ST_HRR) == retry);
  uint8_t msg[4];
  CHECK(conn_write(&peer, (uint8_t *)"ping", 4) == 4);
  pump(ssl);
  CHECK(SSL_read(ssl, msg, sizeof msg) == 4 && !memcmp(msg, "ping", 4) && SSL_write(ssl, "pong", 4) == 4);
  pump(ssl);
  CHECK(conn_read(&peer, msg, sizeof msg) == 4 && !memcmp(msg, "pong", 4));
  SSL_free(ssl);
  SSL_CTX_free(ctx);
  printf("PASS OpenSSL BIO Clever %s groups %d against %s: group 0x%04x%s\n", server ? "server" : "client", groups, list, want,
         retry ? " after HelloRetryRequest" : "");
}

static void openssl_test(int server, int group, int auth, int alert) {
  openssl_exchange(server, group, auth, alert, 0);
}

static void rustls_test(int server, int group, int auth) {
  int to[2], from[2];
  CHECK(!pipe(to) && !pipe(from));
  pid_t pid = fork();
  CHECK(pid >= 0);
  if (!pid) {
    dup2(to[0], STDIN_FILENO);
    dup2(from[1], STDOUT_FILENO);
    close(to[0]); close(to[1]); close(from[0]); close(from[1]);
    setenv("BENCH_SUITE", group == 1 ? "aes" : "chacha", 1);
    execl("bench/rust/target/release/tls_pipe", "tls_pipe", server ? "client" : "server",
          auth ? "auth" : "resume", group == 1 ? "x25519" : "x25519mlkem768", (char *)NULL);
    _exit(127);
  }
  close(to[0]); close(from[1]);
  FILE *in = fdopen(from[0], "rb"), *out = fdopen(to[1], "wb");
  CHECK(in && out);
  cache e = {0};
  for (int round = 0; round < (auth ? 1 : 2); ++round) {
    init(&peer, server, group, auth ? NULL : &e, 1000 + round);
    if (auth && server) CHECK(!tls13_server_require_client(BUFS(&peer), ca, ca_n, time(NULL)));
    if (auth && !server) CHECK(!tls13_client_identity(ALL(&peer), client, client_n, seed));
    int sent = 0, pong = 0;
    for (int i = 0; i < 16; ++i) {
      uint32_t len;
      uint8_t buf[40960];
      CHECK(fread(&len, 4, 1, in) == 1);
      size_t n = ntohl(len);
      CHECK(n <= sizeof buf && fread(buf, 1, n, in) == n);
      CHECK(conn_feed(&peer, buf, n) == n && !(conn_status(&peer) & ST_FAILED));
      if (conn_status(&peer) & ST_HS_DONE) {
        CHECK(!!(conn_status(&peer) & RESUMED) == round);
        if (!sent) {
          if (!round && !auth && server) issue(&peer, &e);
          CHECK(conn_write(&peer, (uint8_t *)"ping", 4) == 4);
          sent = 1;
        } else if (conn_status(&peer) & ST_APP_WAITING) {
          CHECK(conn_read(&peer, buf, sizeof buf) == 4 && !memcmp(buf, "pong", 4));
          if (!round && !auth && !server) save(&peer, &e);
          pong = 1;
          break;
        }
      }
      n = conn_output(&peer, buf, sizeof buf);
      CHECK(n > 0 && n <= sizeof buf);
      len = htonl(n);
      CHECK(fwrite(&len, 4, 1, out) == 1 && fwrite(buf, 1, n, out) == n && !fflush(out));
    }
    CHECK(pong);
  }
  fclose(in); fclose(out);
  int status;
  CHECK(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
  printf("PASS rustls pipe Clever %s group %d %s\n", server ? "server" : "client",
         group, auth ? "mTLS" : "full + resumed");
}

static void bad_signature(void) {
  conn c;
  conn_alloc(&c);
  c.sl += client_n + leaf_n;
  c.st = realloc(c.st, c.sl);
  CHECK(c.st);
  init(&c, 0, 1, NULL, 0);
  init(&peer, 1, 1, NULL, 0);
  CHECK(!tls13_server_require_client(BUFS(&peer), ca, ca_n, time(NULL)));
  CHECK(tls13_client_identity(ALL(&c), leaf, leaf_n, seed) == TLS13_ERR + 3); // server-only EKU
  CHECK(!tls13_client_identity(ALL(&c), client, client_n, seed));
  c.ks[2848] ^= 1; // test-only fault at KS_SIGN, after checking the key matches the certificate
  transfer(&c, &peer, 0);
  transfer(&peer, &c, 0);
  transfer(&c, &peer, 0);
  CHECK(status_alert(conn_status(&peer)) == 51);
  erased(&peer);
  conn_free(&c);
  puts("PASS wrong EKU and invalid client CertificateVerify");
}

int main(void) {
  size_t n;
  ca = read_file(C "ca.der", &ca_n);
  leaf = read_file(C "ed25519.der", &leaf_n);
  client = read_file(C "client-ed25519.der", &client_n);
  seed = read_file(C "ed25519.seed", &n);
  tls13_server_key(skey, seed);
  conn_alloc(&peer);
  peer.sl += 12288;
  peer.st = realloc(peer.st, peer.sl);
  CHECK(peer.st && tls13_session_size() == 576);
  CHECK(tls13_state_size() == 123392 && tls13_work_size() == 37888 && tls13_keys_size() == 3072);
  self_test(2);
  self_test(4);
  bad_signature();
  issuer_selection();
  for (int server = 0; server < 2; ++server)
    for (int g = 1; g <= 4; g *= 2)
      for (int auth = 0; auth <= 1; ++auth) {
        openssl_test(server, g, auth, 0);
        if (g <= 2) rustls_test(server, g, auth);
      }
  openssl_groups(0, 5, 1, "P-256", 0x0017, 1);
  openssl_groups(0, 7, 7, "P-256", 0x0017, 0);
  openssl_groups(0, 7, 4, "X25519", 0x001d, 1);
  openssl_groups(1, 4, 0, "X25519:P-256", 0x0017, 1);
  openssl_groups(1, 7, 0, "P-256", 0x0017, 0);
  openssl_groups(1, 7, 0, "*P-256:*X25519", 0x001d, 0);
  openssl_groups(1, 3, 0, "P-256:X25519", 0x001d, 1);
  openssl_exchange(1, 2, 0, 0, 1);
  openssl_test(1, 1, 2, 0);
  openssl_test(1, 1, 1, 116);
  openssl_test(1, 1, 1, 48);
  conn_free(&peer);
  free(ca); free(leaf); free(client); free(seed);
}
