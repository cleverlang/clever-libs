/* Adversarial cases against the engine. Each must be refused (the session dead, its keys gone, no
 * payload left in the output) or change nothing; an accepted forgery or edit fails the run.
 *
 *   fuzz -n CASES -s SEED [-d FILE]        -d: dump the recv cases for the wasm replay
 *
 * Kinds: tampered, truncated, extended, replayed, reordered and dropped packets under both ciphers;
 * lying length fields; Terrapin prefix injections, deletions and marker stripping on live key
 * exchanges; malformed and truncated key shares, replies and signatures; sequence numbers at the
 * wrap; authentication requests and key files with edits; channel messages; raw bytes to every parser. */
#include "pair.h"

static pair BASE[3];                  /* 0: versions exchanged; 1, 2: authenticated, channel 0 open, chacha / gcm */
static pair W; static uint8_t pay[PKT_MAX], m[PKT_MAX], b[4][PKT_MAX + 64];
static long kinds[16], refused, forgeries, terrapin, terrapin_refused, stalled, padding; static FILE *dump;

static void dead(sess *s, uint64_t r, const char *what) {
  CHECK(is_err(r), "%s", what); CHECK(ssh_dead(s->st), "%s: alive", what);
  uint8_t o = 0; for (size_t i = 0; i < sizeof s->ks; i++) o |= s->ks[i];
  CHECK(!o, "%s: keys kept", what);
  refused++;
}
static void put(const void *p, uint32_t n) { fwrite(p, 1, n, dump); }
/* recv with a canary-filled output; the failed output must hold no byte of the payload region */
static uint64_t rx(sess *s, const uint8_t *pkt, size_t n) {
  memset(pay, 0, n < 4096 ? n : 4096);
  sess before; if (dump) before = *s;
  uint64_t r = s_recv(s, pay, sizeof pay, pkt, n);
  if (is_err(r) && r != ERR(E_SPACE)) { size_t k = n < 4096 ? n : 4096; uint8_t o = 0; for (size_t i = 0; i < k; i++) o |= pay[i]; CHECK(!o, "plaintext left behind"); }
  if (dump && n < 6000) { uint32_t nn = n; put(&before, sizeof before); put(&nn, 4); put(pkt, nn); put(&r, 8); uint64_t h = s_hash(s); put(&h, 8); if (!is_err(r)) put(pay, (uint32_t)r); }
  return r;
}
static size_t body(void) { size_t r = rnd() % 16; return r == 0 ? 1 + rnd() % 60000 : r < 4 ? 1 + rnd() % 4000 : 1 + rnd() % 300; }
/* a small plaintext packet with message t */
static size_t plain(uint8_t *o, int t, size_t n) {
  size_t p = 4; while ((5 + n + p) % 8 || 5 + n + p < 16) p++;
  pbe32(o, 1 + n + p); o[4] = p; rndbuf(o + 5, n + p); o[5] = t; return 5 + n + p;
}

static void packets(void) {                                /* 0: one edit to a keyed packet stream */
  int g = rnd() & 1; pair *p = &W; memcpy(p, &BASE[1 + g], sizeof W);
  sess *f = rnd() & 1 ? &p->c : &p->s, *t = f == &p->c ? &p->s : &p->c;
  size_t n[4], l[4]; int cnt = 2 + rnd() % 2;
  for (int i = 0; i < cnt; i++) { n[i] = body(); if (i == 0 && n[i] > 5000) n[i] %= 5000; for (size_t j = 0; j < n[i]; j += 8) { uint64_t r = rnd(); memcpy(m + j, &r, 8); } m[0] = 2 + (rnd() % 2) * 78; n[i] += n[i] < 9 ? 9 : 0; l[i] = s_seal(f, b[i], sizeof b[i], m, n[i]); CHECK(!is_err(l[i])); }
  uint64_t r; size_t at;
  switch (rnd() % 9) {
    case 0: at = rnd() % 4 == 0 ? rnd() % 4 : rnd() % l[0]; b[0][at] ^= 1 << (rnd() & 7); r = rx(t, b[0], l[0]); break;       /* tampered */
    case 1: at = l[0] - 1 - rnd() % 16; b[0][at] += 1 + rnd() % 255; r = rx(t, b[0], l[0]); break;                              /* tag */
    case 2: r = rx(t, b[0], rnd() % l[0]); break;                                                                                /* truncated */
    case 3: rndbuf(b[0] + l[0], 64); r = rx(t, b[0], l[0] + 1 + rnd() % 64); break;                                              /* extended */
    case 4: r = rx(t, b[1], l[1]); break;                                                                                        /* dropped */
    case 5: CHECK(!is_err(rx(t, b[0], l[0]))); r = rx(t, b[0], l[0]); break;                                                     /* replayed */
    case 6: CHECK(!is_err(rx(t, b[0], l[0]))); if (cnt > 2) r = rx(t, b[2], l[2]); else r = rx(t, b[0], l[0]); break;            /* reordered */
    case 7: rndbuf(b[0], l[0] < 4096 ? l[0] : 4096); r = rx(t, b[0], l[0]); break;                                               /* garbage */
    default: r = rx(f, b[0], l[0]); break;                                                                                       /* reflected */
  }
  if (!is_err(r)) { forgeries++; CHECK(0, "a forgery was accepted"); }
  dead(t->st[2] ? t : f, r, "packet");
}
static void lengths(void) {                                /* 1: lying length fields */
  int k = rnd() % 3; memcpy(&W, &BASE[k], sizeof W); sess *t = rnd() & 1 ? &W.c : &W.s;
  uint8_t h[4]; rndbuf(h, 4);
  if (k != 1 && rnd() & 1) { h[0] = h[1] = 0; if (rnd() & 1) h[2] = 0; }
  uint32_t v = be32(h); uint64_t r = s_len(t, h);
  if (k == 1) { if (is_err(r)) dead(t, r, "length"); else CHECK(r >= 26 && r <= PKT_MAX); }
  else { uint32_t bl = k == 2 ? 16 : 8, hd = k == 0 ? 4 : 0, want = v >= 6 && v <= 262144 && (v + hd) % bl == 0;
    CHECK(is_err(r) == !want); if (want) CHECK(r == v + (k == 0 ? 4 : 20)); else dead(t, r, "length"); }
  if (!is_err(r)) { size_t n = rnd() % 200; rndbuf(b[0], n + 8); uint64_t q = rx(t, b[0], n); dead(t, q, "other size"); }
}
/* 2: a live key exchange with an attacker on the wire who may insert, delete, duplicate and rewrite
 * plaintext packets in either direction (CVE-2023-48795 needs an insertion and a deletion) */
static void mitm(void) {
  pair *p = &W; memcpy(p, &BASE[0], sizeof W);
  int dir = rnd() & 1, at = rnd() % 3, act = rnd() % 7, seen[2] = { 0, 0 }, edited = 0; uint64_t r = 0;
  static const uint8_t inj[] = { 2, 2, 2, 4, 3, 7, 1, 20, 21, 30, 31, 5, 6, 50, 52, 80, 90, 94, 0, 192, 255 };
  terrapin++;
  for (int step = 0; step < 40; step++) {
    int moved = 0;
    for (int d = 0; d < 2; d++) {
      sess *f = d ? &p->s : &p->c, *t = d ? &p->c : &p->s; uint8_t *k = b[0];
      uint64_t n = s_next(f, k, sizeof b[0]);
      if (!n) continue;
      if (is_err(n)) { CHECK(edited, "honest %llx", (unsigned long long)n); terrapin_refused++; dead(f, n, "own"); return; }
      moved = 1; int now = d == dir && seen[d]++ == at; uint64_t q;
      if (now) {
        edited = 1;
        if (act == 0 || act == 1) {                                             /* insert before */
          size_t z = plain(b[1], inj[rnd() % sizeof inj], 1 + rnd() % 60); q = s_len(t, b[1]); CHECK(q == z);
          r = rx(t, b[1], z); if (is_err(r)) { terrapin_refused++; dead(t, r, "inserted"); return; }
          /* only a NEWKEYS just where NEWKEYS is due can be taken (it is the genuine packet's double,
             sent in the clear); then the genuine one arrives, and must be refused under the new keys */
          CHECK(at == 2 && pay[0] == 21 && r == 1, "an inserted packet was accepted");
          q = s_len(t, k); r = is_err(q) ? q : rx(t, k, n); if (!is_err(r)) { forgeries++; CHECK(0, "NEWKEYS twice"); }
          terrapin_refused++; dead(t, r, "NEWKEYS twice"); return;
        }
        if (act == 2) continue;                                                  /* deleted: the next one must be refused */
        if (act == 3) { s_len(t, k); r = rx(t, k, n); CHECK(!is_err(r)); q = s_len(t, k); r = is_err(q) ? q : rx(t, k, n);   /* duplicated */
          if (is_err(r)) { terrapin_refused++; dead(t, r, "duplicate"); return; } CHECK(0, "a duplicate was accepted"); }
        if (act == 4 && at == 0) {                                               /* the strict marker stripped (same length) */
          for (size_t i = 0; i + 11 < n; i++) if (!memcmp(k + i, "kex-strict-", 11)) k[i + rnd() % 11] ^= 1;
        } else if (act == 4 && at == 1 && rnd() & 1) { for (int z = 0; z < 8; z++) k[10 + rnd() % (n - 20)] ^= 1 << (rnd() & 7); }  /* the shares rewritten */
        else { size_t z = 5 + rnd() % (n - 5); k[z] ^= 1 << (rnd() & 7); }        /* any byte: must break the exchange (or be padding) */
      }
      q = s_len(t, k); r = is_err(q) ? q : rx(t, k, q < n ? q : n);
      if (is_err(r)) { CHECK(edited, "honest packet refused %llx", (unsigned long long)r); terrapin_refused++; dead(t, r, "edited"); return; }
    }
    if (!moved) break;
  }
out:
  if (is_err(r)) return;                                   /* refused, counted above */
  CHECK(edited, "the attacker did nothing");
  if (ssh_open(p->c.st) && ssh_open(p->s.st)) {
    /* both open: the edit hit padding bytes, which nothing authenticates before the first NEWKEYS;
       the two must agree on everything, and it was not an attack on the stream */
    uint8_t x[32], y[32]; ssh_session_id(p->c.st, p->c.pb, x); ssh_session_id(p->s.st, p->s.pb, y);
    CHECK(!memcmp(x, y, 32) && act >= 4, "an edited exchange completed");
    uint64_t v[8]; ssh_info(p->c.st, v); CHECK(v[3] == 0 && v[4] == 0); ssh_info(p->s.st, v); CHECK(v[3] == 0 && v[4] == 0);
    CHECK(!memcmp(p->c.pb + 512, p->s.pb + 1536, p->c.st[18]) && !memcmp(p->s.pb + 512, p->c.pb + 1536, p->s.st[18]));
    padding++; terrapin--;
    return;
  }
  /* a deletion that left both waiting: whatever the sender may still send must be refused */
  CHECK(act == 2, "a stall without a deletion");
  sess *f = dir ? &p->s : &p->c, *t = dir ? &p->c : &p->s;
  m[0] = 2; uint64_t n = s_seal(f, b[0], sizeof b[0], m, 30);
  if (is_err(n)) { stalled++; terrapin--; return; }
  uint64_t q = s_len(t, b[0]); r = is_err(q) ? q : rx(t, b[0], n);
  if (!is_err(r)) { forgeries++; CHECK(0, "accepted after a deleted packet"); }
  terrapin_refused++; dead(t, r, "after a deletion");
}
/* 3: prefix truncation after NEWKEYS: the first d packets are cut; with and without the insertions
 * that would have kept the old sequence numbers in step */
static void truncation(void) {
  memcpy(&W, &BASE[1 + (rnd() & 1)], sizeof W); sess *f = &W.s, *t = &W.c; terrapin++;
  ssh_rekey(f->st); p_kex(&W);                             /* fresh keys: both counters are 0 again */
  CHECK(t->st[7] == 0 && f->st[8] == 0);
  int d = 1 + rnd() % 3; uint64_t n = 0;
  for (int i = 0; i <= d; i++) { m[0] = 80; n = s_seal(f, b[0], sizeof b[0], m, 1 + rnd() % 200); }
  uint64_t r = rx(t, b[0], n); if (!is_err(r)) { forgeries++; CHECK(0, "a truncated prefix was accepted"); }
  terrapin_refused++; dead(t, r, "truncation");
}
static void shares(void) {                                 /* 4: malformed KEX_INIT and KEX_REPLY payloads, well framed */
  memcpy(&W, &BASE[0], sizeof W); pair *p = &W; static uint8_t pk[PKT_MAX];
  p_move(&p->c, &p->s, pk); p_move(&p->s, &p->c, pk);
  uint64_t n = s_next(&p->c, b[0], sizeof b[0]); CHECK(!is_err(n) && n);
  size_t pad = b[0][4], plen = n - 5 - pad; sess *t = &p->s; uint64_t r;
  if (rnd() & 1) {                                         /* let it through and attack the reply */
    s_len(t, b[0]); CHECK(!is_err(rx(t, b[0], n)));
    n = s_next(&p->s, b[0], sizeof b[0]); CHECK(!is_err(n) && n); pad = b[0][4]; plen = n - 5 - pad; t = &p->c;
  }
  uint8_t *q = b[1] + 5; memcpy(q, b[0] + 5, plen);
  switch (rnd() % 5) {
    case 0: plen = 1 + rnd() % (plen - 1); break;
    case 1: { size_t e = 1 + rnd() % 100; rndbuf(q + plen, e); plen += e; break; }
    case 2: { size_t a = 1 + rnd() % (plen - 1); q[a] ^= 1 << (rnd() & 7); break; }
    case 3: pbe32(q + 1, rnd() & 1 ? rnd() : be32(q + 1) + (rnd() % 64) - 32); break;
    default: memset(q + 5 + rnd() % (plen - 40), rnd() & 1 ? 0 : 0xff, 32); break;
  }
  if (!memcmp(q, b[0] + 5, plen) && plen == n - 5 - pad) return;
  size_t z = 4; while ((5 + plen + z) % 8 || 5 + plen + z < 16) z++;
  pbe32(b[1], 1 + plen + z); b[1][4] = z; memset(q + plen, 0, z);
  uint64_t k = s_len(t, b[1]); CHECK(k == 5 + plen + z);
  r = rx(t, b[1], k);
  if (!is_err(r) && t == &p->s) {                          /* a well-formed but different share: the two sides must not agree */
    n = s_next(&p->s, b[2], sizeof b[2]);
    if (is_err(n)) { refused++; return; }
    s_len(&p->c, b[2]); r = rx(&p->c, b[2], n); t = &p->c;
  }
  if (!is_err(r)) { forgeries++; CHECK(0, "a rewritten key exchange was accepted"); }
  dead(t, r, "share");
}
static void wrap(void) {                                   /* 5: sequence numbers and counters at their ends */
  int g = rnd() & 1; memcpy(&W, &BASE[1 + g], sizeof W); uint64_t s = 0xFFFFFFFF - rnd() % 3; int which = g ? rnd() & 1 : 0;
  if (which) { W.c.st[12] = W.s.st[11] = s; } else { W.c.st[8] = W.s.st[7] = s; }
  m[0] = 2;
  for (int i = 0; i < 4; i++) {
    uint64_t n = s_seal(&W.c, b[0], sizeof b[0], m, 20);
    if (s + i >= 0xFFFFFFFF) { CHECK(n == ERR(E_SEQ)); rndbuf(b[0], 200); uint64_t r = rx(&W.s, b[0], 100); CHECK(r == ERR(E_SEQ)); dead(&W.s, r, "wrap"); return; }
    CHECK(!is_err(n)); CHECK(s_len(&W.s, b[0]) == n && rx(&W.s, b[0], n) == 20);
  }
}
static void auths(void) {                                  /* 6: an edited signed request */
  memcpy(&W, &BASE[0], sizeof W); static pair K; static int made; if (!made) { p_init(&K); p_versions(&K); p_kex(&K); made = 1; }
  uint64_t ev[8]; uint8_t pk[32]; uint64_t n = ssh_auth_request(K.c.st, K.c.pb, m, sizeof m, K.useed, (const uint8_t *)"user", 1 + rnd() % 4);
  memcpy(b[0], m, n); size_t l = n;
  switch (rnd() % 4) { case 0: m[rnd() % n] ^= 1 << (rnd() & 7); break; case 1: l = rnd() % n; break; case 2: l = n + 1 + rnd() % 50; break; default: { size_t a = rnd() % n; pbe32(m + (a < n - 4 ? a : n - 4), rnd()); } }
  if (l == n && !memcmp(m, b[0], n)) return;
  uint64_t r = ssh_auth_check(K.s.st, K.s.pb, m, l, pk, ev);
  if (r == 0 && ev[0] == 1) { forgeries++; CHECK(0, "an edited request was accepted"); }
  refused++;
}
static char keytext[1024]; static size_t keyn; static uint8_t kseed[32], kpk[32];
static void keys(void) {                                   /* 7: an edited key file */
  memcpy(m, keytext, keyn); size_t l = keyn; uint8_t s[32], p[32];
  switch (rnd() % 5) { case 0: m[rnd() % l] ^= 1 << (rnd() & 7); break; case 1: l = rnd() % l; break; case 2: m[rnd() % l] = rnd(); m[rnd() % l] = rnd(); break;
    case 3: { size_t a = rnd() % l, k = rnd() % 40; memmove(m + a, m + a + (a + k < l ? k : 0), l - a - (a + k < l ? k : 0)); l -= a + k < l ? k : 0; break; }
    default: rndbuf(m + 36, rnd() % (l - 36)); }
  uint64_t r = ssh_keyfile_parse(s, p, m, l);
  if (is_err(r)) { for (int i = 0; i < 32; i++) CHECK(!s[i]); refused++; } else CHECK(r == 0);
}
static void channels(void) {                               /* 8: channel messages, random and nearly right */
  memcpy(&W, &BASE[1], sizeof W); sess *t = &W.s; uint64_t ev[8], v[8], w[8]; 
  for (int i = 0; i < 6 && !ssh_dead(t->st); i++) {
    size_t n = 1 + rnd() % 80; rndbuf(m, n); m[0] = 88 + rnd() % 15; if (n > 5 && rnd() & 3) pbe32(m + 1, rnd() % 3); if (n > 9 && rnd() & 1) pbe32(m + 5, rnd() & 1 ? n - 9 : rnd() % 100); if (rnd() % 4 == 0) pbe32(m + 5, rnd());
    ssh_channel_info(t->st, 0, v);
    uint64_t r = ssh_channel_in(t->st, t->ks, m, n, ev);
    if (is_err(r)) { dead(t, r, "channel"); break; }
    ssh_channel_info(t->st, 0, w);
    CHECK(w[0] <= v[0] || v[4] != 2, "the window grew"); CHECK(w[0] <= 0xFFFFFFFF && w[1] <= 0xFFFFFFFF);
    if (ev[0] == 94 || ev[0] == 95) CHECK(ev[2] + ev[3] == n && (ev[1] != 0 || w[0] + ev[3] == v[0]));
    if (ev[0] == 90 || ev[0] == 98) CHECK(ev[2] + ev[3] <= n);
  }
}
static void raw(void) {                                    /* 9: raw bytes to every parser */
  size_t n = rnd() % 600; rndbuf(m, n); uint64_t ki[128], ev[8], r[8]; uint8_t pk[32], s[32], sid[32] = { 0 };
  if (rnd() & 1) m[0] = 20; if (rnd() & 1) for (size_t i = 0; i + 4 < n; i += 4 + rnd() % 30) pbe32(m + i, rnd() % 40);
  if (ssh_kexinit_parse(m, n, ki) == 0) ssh_negotiate(ki, rnd() & 1, r);
  ssh_version_line(m, n); ssh_name_list_ok(m, n); ssh_check_mpint(m, n); m[0] = 50; ssh_auth_read(m, n, sid, pk, ev); ssh_keyfile_parse(s, pk, m, n);
  memcpy(&W, &BASE[0], sizeof W);
  sess *t = rnd() & 1 ? &W.c : &W.s; uint64_t q = rx(t, m, n); dead(t, q, "raw");
  ssh_session_init(W.c.st, W.c.pb, W.c.ks, rnd() & 1); for (size_t i = 0; i < n; i++) if (rnd() % 3 == 0) m[i] = "SSH-2.0-\r\n\0x"[rnd() % 12];
  size_t at = 0; for (int i = 0; i < 50; i++) { uint64_t k = ssh_version_read(W.c.st, W.c.pb, W.c.ks, m + at, n - at); if (is_err(k) || k == 0) break; CHECK(k <= n - at && k <= 255); at += k; }
  /* state words from a hostile or corrupted host: no crash, whatever they say */
  if (rnd() % 8 == 0) { memcpy(&W, &BASE[rnd() % 3], sizeof W); for (int i = 0; i < 8; i++) W.c.st[rnd() % 192] = rnd() >> (rnd() % 64); W.c.st[0] = BASE[0].c.st[0]; s_len(&W.c, m); s_recv(&W.c, pay, sizeof pay, m, n); s_next(&W.c, b[0], sizeof b[0]); m[0] = 94; s_seal(&W.c, b[0], sizeof b[0], m, n ? n : 1); ssh_channel_in(W.c.st, W.c.ks, m, n, ev); ssh_channel_info(W.c.st, rnd(), r); }
}
int main(int argc, char **argv) {
  long n = 20000; uint64_t seed = 1;
  for (int i = 1; i + 1 < argc; i += 2) { if (!strcmp(argv[i], "-n")) n = atol(argv[i + 1]); if (!strcmp(argv[i], "-s")) seed = strtoull(argv[i + 1], 0, 10); if (!strcmp(argv[i], "-d")) dump = fopen(argv[i + 1], "wb"); }
  rng_s = seed; { uint64_t x = rnd(); rng_s = x ^ seed * 0x2545F4914F6CDD1Dull; rng_s ^= rnd() << 1; }   /* unrelated streams per seed */
  { FILE *f = fopen("tests/vectors/openssh.txt", "r"); static char l[300000]; if (!f) { perror("openssh.txt"); return 2; }
    while (fgets(l, sizeof l, f)) if (!strncmp(l, "keyfile ", 8)) { char *p = l + 8; keyn = 0; for (; p[0] != ' '; p += 2) { unsigned x; sscanf(p, "%2x", &x); keytext[keyn++] = x; } break; }
    fclose(f); CHECK(ssh_keyfile_parse(kseed, kpk, (uint8_t *)keytext, keyn) == 0); }
  FILE *keep = dump; dump = 0;
  p_init(&BASE[0]); p_versions(&BASE[0]);
  for (int g = 0; g < 2; g++) {
    uint64_t a, c; p_init(&BASE[1 + g]); p_versions(&BASE[1 + g]);
    if (g) {                                               /* make both sides negotiate GCM: their choice is set before the shares */
      pair *p = &BASE[2]; p_move(&p->c, &p->s, pay); p_move(&p->s, &p->c, pay);
      p->c.st[14] = p->c.st[15] = p->s.st[14] = p->s.st[15] = 2;
    }
    p_kex(&BASE[1 + g]); p_auth(&BASE[1 + g]); p_channel(&BASE[1 + g], 1 << 20, 32768, &a, &c);
    CHECK(BASE[1 + g].c.st[9] == (uint64_t)(1 + g));
  }
  dump = keep;
  for (long i = 0; i < n; i++) {
    int k = rnd() % 64; k = k < 22 ? 0 : k < 26 ? 1 : k < 32 ? 2 : k < 34 ? 3 : k < 37 ? 4 : k < 40 ? 5 : k < 43 ? 6 : k < 50 ? 7 : k < 56 ? 8 : 9;
    if (dump && (k == 2 || k == 3 || k == 4) && rnd() % 8) continue;
    kinds[k]++;
    switch (k) { case 0: packets(); break; case 1: lengths(); break; case 2: mitm(); break; case 3: truncation(); break; case 4: shares(); break; case 5: wrap(); break; case 6: auths(); break; case 7: keys(); break; case 8: channels(); break; default: raw(); }
  }
  long total = 0; for (int i = 0; i < 10; i++) total += kinds[i];
  printf("   fuzz seed %llu: %ld cases (packets %ld, lengths %ld, terrapin %ld + %ld, shares %ld, wrap %ld, auth %ld, keyfiles %ld, channels %ld, raw %ld), %ld checks, 0 crashes, %ld accepted forgeries; Terrapin: %ld of %ld attacks refused, %ld deletions left both sides waiting, %ld edits hit padding and changed nothing\n",
         (unsigned long long)seed, total, kinds[0], kinds[1], kinds[2], kinds[3], kinds[4], kinds[5], kinds[6], kinds[7], kinds[8], kinds[9], checks, forgeries, terrapin_refused, terrapin, stalled, padding);
  CHECK(forgeries == 0 && terrapin_refused == terrapin, "terrapin %ld of %ld", terrapin_refused, terrapin);
  if (dump) fclose(dump);
  return 0;
}
