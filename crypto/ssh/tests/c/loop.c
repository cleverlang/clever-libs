/* The engine against itself and against reference models written here from the RFCs. */
#include "pair.h"
static pair P, Q; static uint8_t pay[PKT_MAX], m[PKT_MAX], b[PKT_MAX + 64], big[PKT_MAX];

/* ---- reference models ---- */
static void framing(void) {
  for (int k = 0; k < 2; k++) for (int h = 0; h < 8; h += 4) { uint64_t bl = k ? 16 : 8;
    for (uint64_t n = 0; n < 40000; n++) {
      uint64_t p = 4; while ((h + 1 + n + p) % bl || 5 + n + p < 16) p++;         /* the least that RFC 4253 section 6 allows */
      CHECK(ssh_pad_len(n, bl, h) == p, "n %llu", (unsigned long long)n);
    } }
}
static int ref_mpint(const uint8_t *e, size_t n) {            /* canonical two's complement */
  if (n == 0) return 1;
  if (n == 1) return e[0] != 0;
  return !((e[0] == 0 && !(e[1] & 0x80)) || (e[0] == 0xff && (e[1] & 0x80)));
}
static void mpints(void) {
  uint8_t e[64]; uint64_t v;
  for (int i = 0; i < 200000; i++) {
    size_t n = rnd() % 12; rndbuf(e + 4, n); for (size_t j = 0; j < n && j < 2; j++) { int r = rnd() % 4; if (r == 0) e[4 + j] = 0; if (r == 1) e[4 + j] = 0xff; }
    pbe32(e, n);
    int ok = ref_mpint(e + 4, n);
    CHECK(is_err(ssh_check_mpint(e, 4 + n)) == !ok);
    uint64_t r = ssh_get_mpint_u64(e, 4 + n, &v);
    int fits = ok && (n == 0 || !(e[4] & 0x80)) && (n < 9 || (n == 9 && e[4] == 0));
    CHECK(is_err(r) == !fits);
    if (fits) { uint64_t x = 0; for (size_t j = 0; j < n; j++) x = x << 8 | e[4 + j]; CHECK(x == v); uint8_t f[16]; CHECK(ssh_put_mpint_u64(f, 16, v) == 4 + n && !memcmp(f, e, 4 + n)); }
  }
  for (int i = 0; i < 50000; i++) {                            /* secret and public encoders agree */
    uint8_t k[32], o[40], f[64]; rndbuf(k, 32); int z = rnd() % 34; for (int j = 0; j < z && j < 32; j++) k[j] = 0; if (z < 32 && rnd() & 1) k[z] = 0x80 | k[z];
    uint64_t a = ssh_mpint_secret(o, k), c = ssh_put_mpint(f, 64, k, 32);
    CHECK(a == c && !memcmp(o, f, a) && ssh_check_mpint(f, c) == c);
  }
}
static int ref_names(const uint8_t *s, size_t n) {
  if (!n) return 1;
  size_t run = 0;
  for (size_t i = 0; i <= n; i++) {
    if (i == n || s[i] == ',') { if (run < 1 || run > 64) return 0; run = 0; }
    else { if (s[i] <= 32 || s[i] >= 127) return 0; run++; }
  }
  return 1;
}
static void names(void) {
  uint8_t s[300];
  for (int i = 0; i < 300000; i++) {
    size_t n = rnd() % 200; int dense = rnd() % 20 + 1;
    for (size_t j = 0; j < n; j++) s[j] = rnd() % dense == 0 && dense < 16 ? ',' : 33 + rnd() % 94;
    if (n && rnd() % 3 == 0) s[rnd() % n] = rnd();
    CHECK(ssh_name_list_ok(s, n) == ref_names(s, n));
  }
}
/* the table of kex-strict and RFC 4253 section 7.1, message by message */
static void phases(void) {
  for (int ph = 0; ph < 4; ph++) for (int in = 0; in < 2; in++) for (int dh = 30; dh < 32; dh++) for (int t = 0; t < 256; t++) {
    int want = 255;
    if (ph == 0) want = t == 20 ? 1 : 255;
    else if (ph == 3) want = t == 20 ? 1 : t == 0 || (t >= 21 && t < 50) ? 255 : 3;
    else if (ph == 1 && t == dh) want = 2;
    else if (ph == 2 && t == 21) want = 3;
    else if (!in && t >= 1 && t <= 4) want = ph;
    CHECK(ssh_phase_next(ph, in, dh, t) == (uint64_t)want, "%d %d %d %d", ph, in, dh, t);
  }
}
static void versions(void) {
  static const struct { const char *s; int n; int64_t want; } v[] = {
    { "SSH-2.0-x\r\n", 11, 256 | 11 }, { "SSH-2.0-x\n", 10, 256 | 10 }, { "SSH-2.0-OpenSSH_10.6p1 Ubuntu-3\r\nabc", 36, 256 | 33 }, { "SSH-2.0-x", 9, 0 }, { "", 0, 0 },
    { "hello\r\n", 7, 7 }, { "\n", 1, 1 }, { "SSH-1.5-x\r\n", 11, -E_UNSUPPORTED }, { "SSH-1.99-x\r\n", 12, -E_UNSUPPORTED }, { "SSH-2.0-\r\n", 10, -E_UNSUPPORTED }, { "SSH-2.0- x\r\n", 12, -E_UNSUPPORTED },
    { "SSH-2.0-a\tb\r\n", 13, -E_FORMAT }, { "SSH-2.0-a\0b\r\n", 13, -E_FORMAT }, { "SSH-\r\n", 6, -E_UNSUPPORTED } };
  for (size_t i = 0; i < sizeof v / sizeof *v; i++) { uint64_t r = ssh_version_line((const uint8_t *)v[i].s, v[i].n); CHECK(r == (v[i].want < 0 ? ERR(-v[i].want) : (uint64_t)v[i].want), "%zu: %llx", i, (unsigned long long)r); }
  memset(m, 'a', 400); memcpy(m, "SSH-2.0-", 8);
  for (int n = 11; n <= 300; n++) { m[n - 2] = '\r'; m[n - 1] = '\n'; uint64_t r = ssh_version_line(m, n); CHECK(n <= 255 ? r == (256u | n) : r == ERR(E_FORMAT), "%d %llx", n, (unsigned long long)r); m[n - 2] = m[n - 1] = 'a'; }
  CHECK(ssh_version_line(m, 254) == 0 && ssh_version_line(m, 255) == ERR(E_FORMAT));
}

/* ---- sessions ---- */
static void traffic(pair *p, int rounds) {
  for (int i = 0; i < rounds; i++) {
    sess *f = rnd() & 1 ? &p->c : &p->s, *t = f == &p->c ? &p->s : &p->c;
    size_t n = i % 64 == 0 ? 200000 + rnd() % 62000 : i % 8 == 0 ? rnd() % 33000 + 1 : rnd() % 1500 + 1;
    for (size_t j = 0; j < n; j += 8) { uint64_t r = rnd(); memcpy(m + j, &r, 8); }
    m[0] = 80 + rnd() % 3;
    CHECK(p_send(f, t, m, n, pay) == n && !memcmp(pay, m, n));
  }
}
static void sessions(void) {
  for (int i = 0; i < 12; i++) {
    p_up(&P);
    uint64_t v[8]; ssh_info(P.c.st, v); CHECK(v[0] == 1 && v[1] == 1 && v[2] == 1);
    uint8_t s1[32], s2[32]; CHECK(ssh_session_id(P.c.st, P.c.pb, s1) == 0 && ssh_session_id(P.s.st, P.s.pb, s2) == 0 && !memcmp(s1, s2, 32));
    traffic(&P, 60);
    for (int r = 0; r < 3; r++) { ssh_rekey(i & 1 ? P.c.st : P.s.st); if (r == 2) { ssh_rekey(P.c.st); ssh_rekey(P.s.st); } p_kex(&P); traffic(&P, 20); }
    CHECK(ssh_session_id(P.c.st, P.c.pb, s2) == 0 && !memcmp(s1, s2, 32));     /* the session id stays the first one */
  }
}
/* both peers' KEXINIT name-lists rewritten: every kex and cipher combination, over the engine */
static size_t strput(uint8_t *o, const char *s) { pbe32(o, strlen(s)); memcpy(o + 4, s, strlen(s)); return 4 + strlen(s); }
static void negotiation(void) {
  static const char *kx[] = { "mlkem768x25519-sha256", "curve25519-sha256", "curve25519-sha256@libssh.org" }, *ci[] = { "chacha20-poly1305@openssh.com", "aes128-gcm@openssh.com" };
  uint64_t ki[128], r[8];
  for (int server = 0; server < 2; server++) for (int i = 0; i < 4000; i++) {
    char k[400] = "", c1[200] = "", c2[200] = ""; int ko[3] = { 0 }, co[2][2] = { { 0 } }, pos = 0;
    /* a random order of names, known and not */
    int strict = rnd() % 4 != 0, wrong = rnd() % 4 == 0;
    for (int j = 0; j < 6; j++) { int w = rnd() % 5; const char *nm = w < 3 ? kx[w] : w == 3 ? "ecdh-sha2-nistp256" : "curve25519-sha256x"; if (*k) strcat(k, ","); strcat(k, nm); if (w < 3 && !ko[w]) ko[w] = j + 1; }
    if (strict) strcat(k, server ? ",kex-strict-c-v00@openssh.com" : ",kex-strict-s-v00@openssh.com");
    if (wrong) strcat(k, server ? ",kex-strict-s-v00@openssh.com" : ",kex-strict-c-v00@openssh.com");
    for (int d = 0; d < 2; d++) for (int j = 0; j < 3; j++) { char *c = d ? c2 : c1; int w = rnd() % 3; if (*c) strcat(c, ","); strcat(c, w < 2 ? ci[w] : "aes256-ctr"); if (w < 2 && !co[d][w]) co[d][w] = j + 1; }
    int hk = rnd() % 8 != 0, z = rnd() % 8 != 0;
    m[0] = 20; rndbuf(m + 1, 16); pos = 17;
    pos += strput(m + pos, k); pos += strput(m + pos, hk ? "rsa-sha2-512,ssh-ed25519" : "ssh-ed25519x"); pos += strput(m + pos, c1); pos += strput(m + pos, c2);
    pos += strput(m + pos, "hmac-sha1"); pos += strput(m + pos, ""); pos += strput(m + pos, z ? "zlib,none" : "zlib"); pos += strput(m + pos, "none"); pos += strput(m + pos, ""); pos += strput(m + pos, "en");
    m[pos++] = rnd() & 1; pbe32(m + pos, 0); pos += 4;
    CHECK(ssh_kexinit_parse(m, pos, ki) == 0);
    for (int cut = 0; cut < 3; cut++) CHECK(is_err(ssh_kexinit_parse(m, rnd() % pos, ki + 0))); 
    CHECK(is_err(ssh_kexinit_parse(m, pos + 1, ki))); CHECK(ssh_kexinit_parse(m, pos, ki) == 0);
    int wk = 0, wc[2] = { 0 };
    if (server) { int best = 99; for (int w = 0; w < 3; w++) if (ko[w] && ko[w] < best) { best = ko[w]; wk = w + 1; } } else for (int w = 2; w >= 0; w--) if (ko[w]) wk = w + 1;
    for (int d = 0; d < 2; d++) { if (server) { int best = 99; for (int w = 0; w < 2; w++) if (co[d][w] && co[d][w] < best) { best = co[d][w]; wc[d] = w + 1; } } else for (int w = 1; w >= 0; w--) if (co[d][w]) wc[d] = w + 1; }
    uint64_t g = ssh_negotiate(ki, server, r);
    if (!wk || !wc[0] || !wc[1] || !hk || !z) CHECK(g == ERR(E_NEGOTIATE));
    else CHECK(g == 0 && r[0] == (uint64_t)wk && r[1] == (uint64_t)wc[0] && r[2] == (uint64_t)wc[1] && r[3] == (uint64_t)strict && r[4] == (m[pos - 5] != 0));
  }
}
static void refusals(void) {
  uint64_t ev[8], n; uint8_t pk[32], e[96], pad[32];
  /* nothing but the key exchange before it is done; nothing of it by hand */
  p_init(&P); p_versions(&P);
  for (int t = 0; t < 256; t++) { m[0] = t; CHECK(s_seal(&P.c, b, sizeof b, m, 5) == ERR(E_STATE)); }
  p_kex(&P);
  for (int t = 0; t < 256; t++) { m[0] = t; memcpy(&Q, &P, sizeof P); n = s_seal(&Q.c, b, sizeof b, m, 5); CHECK(is_err(n) == (t == 0 || (t >= 20 && t < 50)), "%d", t); }
  /* channels only after authentication, on both sides */
  CHECK(ssh_channel_open(P.c.st, m, 100, (const uint8_t *)"session", 7, 1000, 1000, ev) == ERR(E_STATE));
  m[0] = 90; memcpy(&Q, &P, sizeof P); CHECK(p_send(&Q.c, &Q.s, m, 30, pay) == ERR(E_STATE) && ssh_dead(Q.s.st) == ERR(E_STATE));
  /* USERAUTH_SUCCESS that nobody asked for */
  m[0] = 52; memcpy(&Q, &P, sizeof P); CHECK(p_send(&Q.s, &Q.c, m, 1, pay) == ERR(E_STATE) && ssh_dead(Q.c.st));
  /* a dead session keeps no key and does nothing */
  for (size_t i = 0; i < sizeof Q.c.ks; i++) CHECK(!Q.c.ks[i]);
  CHECK(s_seal(&Q.c, b, sizeof b, m, 5) == ERR(E_DEAD) && s_recv(&Q.c, pay, sizeof pay, b, 40) == ERR(E_DEAD) && s_next(&Q.c, b, sizeof b) == ERR(E_DEAD) && s_len(&Q.c, b) == ERR(E_DEAD));
  CHECK(!ssh_open(Q.c.st) && ssh_auth_request(Q.c.st, Q.c.pb, m, 1000, P.useed, m, 2) == ERR(E_STATE));
  /* the peer's signature for another session */
  p_up(&P); p_init(&Q); p_versions(&Q); p_kex(&Q);
  n = ssh_auth_request(Q.c.st, Q.c.pb, m, sizeof m, Q.useed, (const uint8_t *)"me", 2);
  CHECK(ssh_auth_check(P.s.st, P.s.pb, m, n, pk, ev) == ERR(E_SIG) && ssh_auth_check(Q.s.st, Q.s.pb, m, n, pk, ev) == 0);
  /* a host key that is not the pinned one */
  p_init(&P); uint8_t other[32]; rndbuf(other, 32); p_versions(&P);
  CHECK(ssh_pin_host_key(P.c.st, P.c.pb, other) == 0);
  for (;;) { n = s_next(&P.c, b, sizeof b); if (n) { CHECK(!is_err(n)); CHECK(s_len(&P.s, b) == n && !is_err(s_recv(&P.s, pay, sizeof pay, b, n))); }
    uint64_t k = s_next(&P.s, b, sizeof b); if (k) { CHECK(!is_err(k)); s_len(&P.c, b); uint64_t g = s_recv(&P.c, pay, sizeof pay, b, k); if (is_err(g)) { CHECK(g == ERR(E_HOSTKEY)); break; } } CHECK(n || k); }
  /* an unpinned one waits for the host's decision */
  p_init(&P); ssh_session_init(P.c.st, P.c.pb, P.c.ks, false); p_versions(&P);
  for (int i = 0; i < 4; i++) { p_move(&P.c, &P.s, pay); if (ssh_host_key(P.c.st, P.c.pb, pk)) p_move(&P.s, &P.c, pay); }
  CHECK(ssh_host_key(P.c.st, P.c.pb, pk) == 0 && !memcmp(pk, P.hpk, 32));
  CHECK(s_next(&P.c, b, sizeof b) == ERR(E_HOSTKEY) && !ssh_open(P.c.st));
  m[0] = 5; CHECK(s_seal(&P.c, b, sizeof b, m, 5) == ERR(E_STATE));
  CHECK(ssh_accept_host_key(P.c.st) == 0); p_kex(&P);
  /* sequence numbers never wrap: the last usable one, then refusal (the counters set by hand) */
  p_up(&P); P.c.st[8] = P.s.st[7] = 0xFFFFFFFE; m[0] = 2;
  CHECK(p_send(&P.c, &P.s, m, 9, pay) == 9);
  CHECK(p_send(&P.c, &P.s, m, 9, pay) == ERR(E_SEQ));
  rndbuf(b, 100); P.s.st[31] = 0; CHECK(s_recv(&P.s, pay, sizeof pay, b, 100) == ERR(E_SEQ) && ssh_dead(P.s.st));
  p_up(&P); P.c.st[12] = P.s.st[11] = 0x80000000; CHECK(ssh_rekey_due(P.c.st) && ssh_rekey_due(P.s.st));
  ssh_rekey(P.c.st); p_kex(&P); CHECK(!ssh_rekey_due(P.c.st) && !ssh_rekey_due(P.s.st));
  ssh_info(P.c.st, ev); CHECK(ev[3] == 0 && ev[4] == 0);              /* both sequence numbers were reset */
  /* during a re-exchange: transport messages may still be sent, nothing else */
  p_up(&P); ssh_rekey(P.c.st); n = s_next(&P.c, b, sizeof b); CHECK(!is_err(n) && s_len(&P.s, b) == n && !is_err(s_recv(&P.s, pay, sizeof pay, b, n)));
  m[0] = 80; CHECK(s_seal(&P.c, b, sizeof b, m, 5) == ERR(E_STATE)); m[0] = 5; CHECK(s_seal(&P.c, b, sizeof b, m, 5) == ERR(E_STATE));
  m[0] = 2; CHECK(p_send(&P.c, &P.s, m, 5, pay) == 5);
  m[0] = 80; CHECK(p_send(&P.s, &P.c, m, 5, pay) == 5);              /* the server has not sent its KEXINIT */
  p_kex(&P); traffic(&P, 10);
  (void)e; (void)pad;
}
/* a window model beside the engine's: random data, adjustments and limits */
static void windows(void) {
  for (int it = 0; it < 40; it++) {
    p_up(&P); uint64_t ci, si, ev[8], v[8]; uint64_t win = rnd() % 100000 + 1, max = rnd() % 5000 + 1, left = win, n;
    p_channel(&P, win, max, &ci, &si);
    for (int i = 0; i < 400; i++) {
      size_t want = rnd() % 9000 + 1, carry = want < left ? want : left; if (carry > max) carry = max;
      rndbuf(big, 32);
      n = ssh_channel_data(P.c.st, m, sizeof m, ci, big, want, ev);
      if (!carry) CHECK(n == ERR(E_WINDOW));
      else { CHECK(n == 9 + carry && ev[0] == carry); left -= carry; CHECK(p_send(&P.c, &P.s, m, n, pay) == n && ssh_channel_in(P.s.st, P.s.ks, pay, n, ev) == 0 && ev[0] == 94 && ev[1] == si && ev[2] == 9 && ev[3] == carry && !memcmp(pay + 9, big, carry < 32 ? carry : 32)); }
      if (rnd() % 3 == 0) {
        uint64_t add = rnd() % 8 == 0 ? 0xFFFFFFFF - left + rnd() % 2 : rnd() % 20000 + 1;
        if (rnd() % 40 == 0) add = 0xFFFFFFFF;
        n = ssh_channel_adjust(P.s.st, m, sizeof m, si, add);
        if (left + add > 0xFFFFFFFF || add == 0) CHECK(n == ERR(E_WINDOW));
        else { CHECK(n == 9); left += add; CHECK(p_send(&P.s, &P.c, m, n, pay) == 9 && ssh_channel_in(P.c.st, P.c.ks, pay, 9, ev) == 0 && ev[4] == add); if (left > 2000000) { P.c.st[64 + ci * 8 + 3] = P.s.st[64 + si * 8 + 2] = left = rnd() % 30000; } }
      }
      ssh_channel_info(P.c.st, ci, v); CHECK(v[1] == left); ssh_channel_info(P.s.st, si, v); CHECK(v[0] == left);
    }
    /* a peer that ignores the window, the maximum, or overflows ours */
    memcpy(&Q, &P, sizeof P); m[0] = 94; pbe32(m + 1, si); n = left < max ? left + 1 : max + 1; pbe32(m + 5, n);
    CHECK(p_send(&Q.c, &Q.s, m, 9 + n, pay) == 9 + n && ssh_channel_in(Q.s.st, Q.s.ks, pay, 9 + n, ev) == ERR(E_WINDOW) && ssh_dead(Q.s.st));
    memcpy(&Q, &P, sizeof P); m[0] = 93; pbe32(m + 1, ci); pbe32(m + 5, (uint32_t)(0xFFFFFFFF - left + 1));
    if (left) CHECK(p_send(&Q.s, &Q.c, m, 9, pay) == 9 && ssh_channel_in(Q.c.st, Q.c.ks, pay, 9, ev) == ERR(E_WINDOW));
    /* EOF, CLOSE: nothing after them */
    memcpy(&Q, &P, sizeof P); n = ssh_channel_signal(Q.c.st, m, sizeof m, ci, 96); CHECK(n == 5 && p_send(&Q.c, &Q.s, m, n, pay) == 5 && ssh_channel_in(Q.s.st, Q.s.ks, pay, 5, ev) == 0);
    CHECK(ssh_channel_data(Q.c.st, m, sizeof m, ci, big, 1, ev) == ERR(E_STATE) && ssh_channel_signal(Q.c.st, m, sizeof m, ci, 96) == ERR(E_STATE));
    m[0] = 94; pbe32(m + 1, si); pbe32(m + 5, 0); pair *R = malloc(sizeof *R); memcpy(R, &Q, sizeof Q); CHECK(p_send(&R->c, &R->s, m, 9, pay) == 9 && ssh_channel_in(R->s.st, R->s.ks, pay, 9, ev) == ERR(E_CHANNEL)); free(R);
    n = ssh_channel_signal(Q.s.st, m, sizeof m, si, 97); CHECK(n == 5 && p_send(&Q.s, &Q.c, m, 5, pay) == 5 && ssh_channel_in(Q.c.st, Q.c.ks, pay, 5, ev) == 0);
    n = ssh_channel_signal(Q.c.st, m, sizeof m, ci, 97); CHECK(n == 5 && p_send(&Q.c, &Q.s, m, 5, pay) == 5 && ssh_channel_in(Q.s.st, Q.s.ks, pay, 5, ev) == 0);
    ssh_channel_info(Q.c.st, ci, v); CHECK(v[4] == 0); ssh_channel_info(Q.s.st, si, v); CHECK(v[4] == 0);
  }
  /* sixteen channels, the seventeenth refused */
  p_up(&P); uint64_t a, c, ev[8], n;
  for (int i = 0; i < 16; i++) { p_channel(&P, 1000, 1000, &a, &c); CHECK(a == (uint64_t)i && c == (uint64_t)i); }
  CHECK(ssh_channel_open(P.c.st, m, 100, (const uint8_t *)"session", 7, 1000, 1000, ev) == ERR(E_CHANNEL));
  m[0] = 90; n = 1 + strput(m + 1, "session"); pbe32(m + n, 77); pbe32(m + n + 4, 5); pbe32(m + n + 8, 5); n += 12;
  CHECK(p_send(&P.c, &P.s, m, n, pay) == n && ssh_channel_in(P.s.st, P.s.ks, pay, n, ev) == 0 && ev[1] == 16);
  n = ssh_channel_refuse(P.s.st, m, sizeof m, 16, 4); CHECK(n == 17 && be32(m + 1) == 77 && be32(m + 5) == 4);
}
/* the peer does not announce strict kex (an old implementation, not an attack): refused at once;
   and framing that only a hostile peer sends */
static void directed(void) {
  uint64_t n;
  for (int server = 0; server < 2; server++) {
    p_init(&P); p_versions(&P);
    sess *f = server ? &P.c : &P.s, *t = server ? &P.s : &P.c;
    n = s_next(f, b, sizeof b); CHECK(!is_err(n));
    int hit = 0; for (size_t i = 0; i + 11 < n; i++) if (!memcmp(b + i, "kex-strict-", 11)) { b[i] = 'x'; hit = 1; }
    CHECK(hit && s_len(t, b) == n && s_recv(t, pay, sizeof pay, b, n) == ERR(E_STRICT) && ssh_dead(t->st) == ERR(E_STRICT));
    for (size_t i = 0; i < sizeof t->ks; i++) CHECK(!t->ks[i]);
  }
  for (int pad = 0; pad < 8; pad++) {                                  /* padding below 4 (RFC 4253 section 6) */
    p_init(&P); p_versions(&P); n = s_next(&P.c, b, sizeof b); size_t pl = n - 5 - b[4];
    /* the same KEXINIT with a language name as long as makes the packet aligned with this padding */
    size_t l = 0; while ((5 + pl + l + pad) % 8) l++;
    memcpy(m, b + 5, pl - 5); pbe32(m + pl - 9, l); memset(m + pl - 5, 'x', l); memset(m + pl - 5 + l, 0, 5); size_t k = pl + l;
    pbe32(b, 1 + k + pad); b[4] = pad; memcpy(b + 5, m, k); memset(b + 5 + k, 0, pad);
    CHECK(s_len(&P.s, b) == 5 + k + pad); uint64_t r = s_recv(&P.s, pay, sizeof pay, b, 5 + k + pad);
    CHECK(pad < 4 ? r == ERR(E_FORMAT) && ssh_dead(P.s.st) == ERR(E_FORMAT) : r == k, "%d: %llx", pad, (unsigned long long)r);
  }
  /* the size announced by the header binds the packet that may be opened */
  p_init(&P); p_versions(&P); p_move(&P.c, &P.s, pay); p_move(&P.s, &P.c, pay);
  P.c.st[14] = P.c.st[15] = P.s.st[14] = P.s.st[15] = 2; p_kex(&P); m[0] = 2;
  n = s_seal(&P.c, b, sizeof b, m, 60); uint8_t h[4]; pbe32(h, 160); CHECK(s_len(&P.s, h) == 180);
  CHECK(s_recv(&P.s, pay, sizeof pay, b, n) == ERR(E_SIZE) && ssh_dead(P.s.st));
  /* data far beyond the window, below the maximum message */
  uint64_t ci, si, ev[8];
  for (uint64_t over = 1; over < 4000; over += 1 + over / 3) {
    p_up(&P); p_channel(&P, 100, 5000, &ci, &si); m[0] = 94; pbe32(m + 1, si); pbe32(m + 5, 100 + over);
    CHECK(p_send(&P.c, &P.s, m, 109 + over, pay) == 109 + over && ssh_channel_in(P.s.st, P.s.ks, pay, 109 + over, ev) == ERR(E_WINDOW) && ssh_dead(P.s.st));
  }
}
/* a key file whose binary is edited and encoded again: every consistency rule on its own */
static void keyfiles(void) {
  static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  uint8_t d[512], e[512], t[1200], seed[32], pk[32], s[32], p[32]; size_t n = 0;
  rndbuf(seed, 32); ssh_ed25519_public(pk, seed);
  memcpy(d, "openssh-key-v1", 15); n = 15;
#define STR(x, l) do { pbe32(d + n, l); memcpy(d + n + 4, x, l); n += 4 + (l); } while (0)
  STR("none", 4); STR("none", 4); STR("", 0); pbe32(d + n, 1); n += 4;
  uint8_t blob[51]; pbe32(blob, 11); memcpy(blob + 4, "ssh-ed25519", 11); pbe32(blob + 15, 32); memcpy(blob + 19, pk, 32); STR(blob, 51);
  size_t lenat = n; n += 4; size_t p0 = n; pbe32(d + n, 0x12345678); pbe32(d + n + 4, 0x12345678); n += 8;
  STR("ssh-ed25519", 11); STR(pk, 32); uint8_t sk[64]; memcpy(sk, seed, 32); memcpy(sk + 32, pk, 32); size_t skat = n + 4; STR(sk, 64); STR("cc", 2);
  size_t padat = n; for (int i = 1; (n - p0) % 8; i++) d[n++] = i;
  CHECK(n > padat); pbe32(d + lenat, n - p0);
  for (size_t at = 0; at <= n; at++) for (int bit = 0; bit < (at == n ? 1 : 8); bit++) {
    memcpy(e, d, n); if (at < n) e[at] ^= 1 << bit;
    size_t k = 0; k += sprintf((char *)t, "-----BEGIN OPENSSH PRIVATE KEY-----\n"); int col = 0;
    for (size_t i = 0; i < n; i += 3) { uint32_t v = e[i] << 16 | (i + 1 < n ? e[i + 1] : 0) << 8 | (i + 2 < n ? e[i + 2] : 0);
      t[k++] = A[v >> 18]; t[k++] = A[v >> 12 & 63]; t[k++] = i + 1 < n ? A[v >> 6 & 63] : '='; t[k++] = i + 2 < n ? A[v & 63] : '='; if ((col += 4) >= 70) { t[k++] = '\n'; col = 0; } }
    k += sprintf((char *)t + k, "\n-----END OPENSSH PRIVATE KEY-----\n");
    uint64_t r = ssh_keyfile_parse(s, p, t, k);
    /* only the comment's text may change */
    int comment = at >= padat - 2 && at < padat;
    if (at == n) CHECK(r == 0 && !memcmp(s, seed, 32) && !memcmp(p, pk, 32));
    else if (comment) CHECK(r == 0 && !memcmp(s, seed, 32));
    else { CHECK(is_err(r), "byte %zu bit %d", at, bit); for (int i = 0; i < 32; i++) CHECK(!s[i]); }
  }
}
int main(void) {
  framing(); mpints(); names(); phases(); versions(); negotiation(); sessions(); refusals(); windows(); directed(); keyfiles();
  printf("   engine: %ld checks\n", checks);
  return 0;
}
