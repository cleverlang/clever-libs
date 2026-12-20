/* Every line of tests/vectors/{openssh,published}.txt, and what must be refused near it. */
#include "util.h"
static uint8_t buf[16][70000]; static size_t len[16]; static char *word[16]; static int nw;
static int nib(int c) { return c <= '9' ? c - '0' : c - 'a' + 10; }
static void split(char *l) {
  nw = 0;
  for (char *p = strtok(l, " \n"); p && nw < 16; p = strtok(0, " \n"), nw++) {
    word[nw] = p; len[nw] = 0;
    if (*p == '-') continue;
    size_t n = strlen(p);
    int ok = n % 2 == 0; for (size_t i = 0; i < n; i++) ok = ok && ((p[i] >= '0' && p[i] <= '9') || (p[i] >= 'a' && p[i] <= 'f'));
    if (ok && n / 2 <= sizeof buf[0]) { for (size_t i = 0; i < n; i += 2) buf[nw][i / 2] = nib(p[i]) << 4 | nib(p[i + 1]); len[nw] = n / 2; }
  }
}
static uint8_t o[70000], q[70000];
static void one(int line) {
  const char *t = word[0];
#define EQ(p, i) CHECK(!memcmp(p, buf[i], len[i]), "%s line %d", t, line)
  if (!strcmp(t, "mpint")) {
    uint64_t n = ssh_put_mpint(o, sizeof o, buf[1], len[1]); CHECK(n == len[2], "%s line %d", t, line); EQ(o, 2);
    CHECK(ssh_check_mpint(o, n) == n);
    CHECK(is_err(ssh_put_mpint(o, n - 1, buf[1], len[1])));
  } else if (!strcmp(t, "mpint64")) {
    uint64_t x = strtoull(word[1], 0, 10), v = 1;
    uint64_t n = ssh_put_mpint_u64(o, sizeof o, x); CHECK(n == len[2]); EQ(o, 2);
    CHECK(ssh_get_mpint_u64(o, n, &v) == n && v == x);
  } else if (!strcmp(t, "mpcheck")) {
    uint64_t r = ssh_check_mpint(buf[1], len[1]); CHECK(is_err(r) == (word[2][0] == '0'), "line %d", line);
  } else if (!strcmp(t, "sha256")) { ssh_sha256(o, buf[1], len[1]); EQ(o, 2); }
  else if (!strcmp(t, "sha512")) { ssh_sha512(o, buf[1], len[1]); EQ(o, 2); }
  else if (!strcmp(t, "x25519")) { ssh_x25519(o, buf[1], buf[2]); EQ(o, 3); }
  else if (!strcmp(t, "x25519base")) { ssh_x25519_base(o, buf[1]); EQ(o, 2); }
  else if (!strcmp(t, "lowpoint")) {
    uint8_t e[96], k[40], r[1120], dk[2400] = { 0 }; rndbuf(e, 96);
    CHECK(ssh_kex_server(2, r, k, buf[1], 32, e) == ERR(E_KEX), "line %d", line);
    CHECK(ssh_kex_client_finish(2, k, e, dk, buf[1], 32) == ERR(E_KEX));
    uint8_t cq[1216], d2[32]; static uint8_t dk2[2400]; CHECK(ssh_kex_client_init(1, cq, d2, dk2, e) == 1216);
    memcpy(cq + 1184, buf[1], 32); CHECK(ssh_kex_server(1, r, k, cq, 1216, e) == ERR(E_KEX));
  } else if (!strcmp(t, "ed25519")) {
    uint8_t p[32]; ssh_ed25519_public(p, buf[1]); EQ(p, 2);
    ssh_ed25519_sign(o, buf[1], buf[2], buf[3], len[3]); EQ(o, 4);
    CHECK(ssh_ed25519_verify(buf[2], buf[4], buf[3], len[3]));
    for (int i = 0; i < 64; i++) { memcpy(q, buf[4], 64); q[i] ^= 1 << (i & 7); CHECK(!ssh_ed25519_verify(buf[2], q, buf[3], len[3])); }
  } else if (!strcmp(t, "mlkeygen")) { ssh_mlkem768_keygen(o, q, buf[1], buf[2]); EQ(o, 3); EQ(q, 4); }
  else if (!strcmp(t, "mlenc")) { ssh_mlkem768_encaps(o, q, buf[1], buf[2]); EQ(o, 3); EQ(q, 4); }
  else if (!strcmp(t, "mldec")) { ssh_mlkem768_decaps(q, buf[1], buf[2]); EQ(q, 3); }
  else if (!strcmp(t, "mlcheck")) {
    uint8_t e[96], k[40], r[1120]; rndbuf(e, 96); memcpy(q, buf[1], len[1]); ssh_x25519_base(q + 1184, e);
    uint64_t n = ssh_kex_server(1, r, k, q, len[1] + 32, e); CHECK((n == 36) == (word[2][0] == '1'), "line %d", line);
  } else if (!strcmp(t, "chacha")) {
    uint32_t seq = strtoul(word[2], 0, 10); size_t n = len[3];
    uint64_t m = ssh_cp_seal(o, sizeof o, buf[1], seq, buf[3], n, buf[4]); CHECK(m == len[5], "line %d", line); EQ(o, 5);
    CHECK(ssh_cp_length(buf[1], seq, o) == m - 20);
    CHECK(ssh_cp_open(q, m - 21, buf[1], seq, o, m) == n && !memcmp(q, buf[3], n));
    CHECK(is_err(ssh_cp_seal(q, m - 1, buf[1], seq, buf[3], n, buf[4])));
    CHECK(ssh_cp_open(q, m - 22, buf[1], seq, o, m) == ERR(E_SPACE));
    CHECK(ssh_cp_open(q, m - 21, buf[1], seq + 1, o, m) == ERR(E_MAC));
    for (int i = 0; i < 40; i++) { size_t at = i < 4 ? i : i < 20 ? m - 1 - (i - 4) : rnd() % m; memcpy(q, o, m); q[at] ^= 1 << (rnd() & 7); memset(o + 40000, 7, m); CHECK(ssh_cp_open(o + 40000, m - 21, buf[1], seq, q, m) == ERR(E_MAC)); for (size_t j = 0; j + 21 < m; j++) CHECK(!o[40000 + j]); }
  } else if (!strcmp(t, "gcm")) {
    static uint8_t ctx[1552]; uint64_t count = strtoull(word[3], 0, 10); size_t n = len[4];
    ssh_gcm_init(ctx, buf[1], buf[2]);
    uint64_t m = ssh_gcm_seal(o, sizeof o, ctx, count, buf[4], n, buf[5]); CHECK(m == len[6], "line %d", line); EQ(o, 6);
    CHECK(ssh_gcm_open(q, m - 21, ctx, count, o, m) == n && !memcmp(q, buf[4], n));
    CHECK(is_err(ssh_gcm_seal(q, m - 1, ctx, count, buf[4], n, buf[5])));
    CHECK(ssh_gcm_open(q, m - 21, ctx, count + 1, o, m) == ERR(E_MAC));
    for (int i = 0; i < 40; i++) { size_t at = i < 4 ? i : i < 20 ? m - 1 - (i - 4) : rnd() % m; memcpy(q, o, m); q[at] ^= 1 << (rnd() & 7); CHECK(is_err(ssh_gcm_open(o + 40000, m - 21, ctx, count, q, m))); }
  } else if (!strcmp(t, "kex")) {
    int alg = atoi(word[1]); uint8_t k[40];
    CHECK(ssh_kex_client_finish(alg, k, buf[2], buf[3], buf[5], len[5]) == len[6], "line %d", line); EQ(k, 6);
    CHECK(ssh_kex_client_finish(alg, k, buf[2], buf[3], buf[5], len[5] - 1) == ERR(E_KEX));
  } else if (!strcmp(t, "hash")) {
    uint8_t h[32], k[40] = { 0 }; memcpy(k, buf[8], len[8]);
    ssh_exchange_hash(h, buf[1], len[1], buf[2], len[2], buf[3], len[3], buf[4], len[4], buf[5], len[5], buf[6], len[6], buf[7], len[7], k, len[8]); EQ(h, 9);
  } else if (!strcmp(t, "kdf")) {
    uint8_t k[40] = { 0 }, d[64]; memcpy(k, buf[1], len[1]);
    for (int i = 0; i < 6; i++) { ssh_kdf(d, k, len[1], buf[2], 'A' + i, buf[3]); EQ(d, 4 + i); }
  } else if (!strcmp(t, "auth")) {
    uint8_t p[32]; uint64_t ev[8];
    uint64_t n = ssh_auth_sign(o, sizeof o, buf[1], buf[2], buf[3], len[3]); CHECK(n == len[4], "line %d", line); EQ(o, 4);
    CHECK(ssh_auth_read(o, n, buf[1], p, ev) == 0 && ev[0] == 1 && ev[1] == 5 && ev[2] == len[3] && ev[3] == 1);
    for (size_t i = 0; i < n; i++) { memcpy(q, o, n); q[i] ^= 1 << (rnd() & 7); uint64_t r = ssh_auth_read(q, n, buf[1], p, ev); CHECK(r || ev[0] != 1, "byte %zu", i); }
    for (int i = 0; i < 32; i++) { buf[1][i] ^= 1; CHECK(ssh_auth_read(o, n, buf[1], p, ev) == ERR(E_SIG)); buf[1][i] ^= 1; }
    for (size_t i = 0; i < n; i++) CHECK(is_err(ssh_auth_read(o, i, buf[1], p, ev)) || ev[0] != 1);
  } else if (!strcmp(t, "keyfile") || !strcmp(t, "keyenc")) {
    uint8_t s[32], p[32]; uint64_t r = ssh_keyfile_parse(s, p, buf[1], len[1]);
    if (t[3] == 'e') { CHECK(r == ERR(E_ENCRYPTED), "line %d r %llx", line, (unsigned long long)r); EQ(p, 3); for (int i = 0; i < 32; i++) CHECK(!s[i]); return; }
    CHECK(r == 0, "line %d", line); CHECK(!memcmp(s, buf[2], 32)); EQ(p, 3);
    for (size_t i = 0; i < len[1] - 34; i++) { memset(s, 1, 32); CHECK(is_err(ssh_keyfile_parse(s, p, buf[1], i)), "truncated to %zu", i); for (int j = 0; j < 32; j++) CHECK(!s[j]); }
  } else CHECK(0, "unknown line kind %s", t);
}
int main(int argc, char **argv) {
  static char l[300000]; long lines = 0;
  for (int i = 1; i < argc; i++) {
    FILE *f = fopen(argv[i], "r"); if (!f) { perror(argv[i]); return 2; }
    for (int n = 1; fgets(l, sizeof l, f); n++) if (l[0] != '#' && l[0] != '\n') { split(l); one(n); lines++; }
    fclose(f);
  }
  printf("   vectors: %ld lines, %ld checks\n", lines, checks);
  return 0;
}
