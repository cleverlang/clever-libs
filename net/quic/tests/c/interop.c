// Interop with Cloudflare quiche 0.30.1, in one process. The expected bytes are quiche's.
//   1. packets: ours to quiche and quiche's to ours, byte for byte, both ciphers, every packet
//      type, key updates, Initial keys from connection IDs
//   2. frames: random payloads parsed by both, written by both
//   3. QPACK and HTTP/3 frames: sections encoded by both (byte for byte), decoded by both
//   4. recovery: RTT, losses, window and timer on random traces
//   5. live: a quiche client and server handshake and exchange an HTTP/3 request; every packet
//      they sent is opened here with the logged secrets, every frame parsed, the packet rebuilt
//      byte for byte; then packets made here are delivered to quiche, which reads them
#include "util.h"
#include "quicrust.h"

static uint8_t buf[70000], buf2[70000], out[70000], out2[70000], pl[70000];
static uint64_t ks[KS], recs[8 * 4096], ranges[8192], stop[4], res[8];

// one random valid frame in quiche's own encoding choices, at p
static size_t put_vi(uint8_t *p, uint64_t v) {
  int n = v < 64 ? 1 : v < 16384 ? 2 : v < (1u << 30) ? 4 : 8;
  for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> (8 * (n - 1 - i)));
  p[0] |= (uint8_t)((n == 1 ? 0 : n == 2 ? 1 : n == 4 ? 2 : 3) << 6);
  return n;
}
static size_t put_vi2(uint8_t *p, uint64_t v) { p[0] = (uint8_t)(0x40 | v >> 8); p[1] = (uint8_t)v; return 2; }
static size_t rnd_frame(uint8_t *p, int oner, int canonical) {
  static const uint8_t ih[] = {0, 1, 2, 3, 6, 0x1c};
  unsigned ty = oner ? below(0x1f) : ih[below(6)];
  if (canonical && ty >= 8 && ty < 16) ty = 0x0e | (ty & 1);
  uint8_t *s = p;
  *p++ = (uint8_t)ty;
  size_t n = below(80);
  switch (ty) {
    case 0: { size_t k = below(40); memset(p, 0, k); p += k; if (canonical) { *p++ = 1; } break; }
    case 1: case 0x1e: break;
    case 2: case 3: {
      uint64_t small = rnd_vi();
      p += put_vi(p, small); p += put_vi(p, rnd_vi());
      uint64_t first = below(small + 1 < 1000 ? small + 1 : 1000), k = below(20);
      uint8_t t[512]; size_t tn = 0; uint64_t cnt = 0;
      small -= first;
      for (uint64_t i = 0; i < k; i++) {
        uint64_t gap = below(below(4) ? 10 : 300), len = below(below(4) ? 10 : 300);
        if (small < gap + 2 + len) break;
        small -= gap + 2 + len; cnt++;
        tn += put_vi(t + tn, gap); tn += put_vi(t + tn, len);
      }
      p += put_vi(p, cnt); p += put_vi(p, first); memcpy(p, t, tn); p += tn;
      if (ty == 3) for (int i = 0; i < 3; i++) p += put_vi(p, rnd_vi());
      break;
    }
    case 4: for (int i = 0; i < 3; i++) p += put_vi(p, rnd_vi()); break;
    case 5: case 0x11: case 0x15: for (int i = 0; i < 2; i++) p += put_vi(p, rnd_vi()); break;
    case 6: p += put_vi(p, rnd_vi() >> 2); p += put_vi2(p, n); rnd_bytes(p, n); p += n; break;
    case 7: n++; p += put_vi(p, n); rnd_bytes(p, n); p += n; break;
    case 0x10: case 0x14: case 0x19: p += put_vi(p, rnd_vi()); break;
    case 0x12: case 0x13: case 0x16: case 0x17: p += put_vi(p, rnd_vi() >> 2); break;
    case 0x18: { uint64_t sq = rnd_vi(); p += put_vi(p, sq); p += put_vi(p, below(sq / 2 + 1)); n = 1 + below(20); *p++ = (uint8_t)n; rnd_bytes(p, n + 16); p += n + 16; break; }
    case 0x1a: case 0x1b: rnd_bytes(p, 8); p += 8; break;
    case 0x1c: p += put_vi(p, rnd_vi()); p += put_vi(p, rnd_vi()); p += put_vi(p, n); rnd_bytes(p, n); p += n; break;
    case 0x1d: p += put_vi(p, rnd_vi()); p += put_vi(p, n); rnd_bytes(p, n); p += n; break;
    default: p += put_vi(p, rnd_vi()); p += put_vi(p, rnd_vi() >> 2); p += put_vi2(p, n); rnd_bytes(p, n); p += n; break;
  }
  return (size_t)(p - s);
}

static void packets(int rounds) {
  for (int i = 0; i < rounds; i++) {
    int alg = 1 + (int)below(2);
    uint8_t s[32], cid[20], cid2[20], hd[128], tok[40];
    rnd_bytes(s, 32); rnd_bytes(cid, 20); rnd_bytes(cid2, 20); rnd_bytes(tok, 40);
    size_t cl = below(21), n = 1 + below(4), p = below(1400);
    if (p + n < 4) p = 4;
    uint64_t pn = 1 + (rnd_vi() >> (1 + below(40)));   // not 0: quiche's keys have sealed it (BoringSSL's nonces only grow)
    rnd_bytes(pl, p);
    Keys *k;
    if (i % 8 == 0) {                 // Initial keys; we are the client, quiche the server
      uint8_t cs[32], ss[32];
      alg = AES;
      CHECK(quic_initial_secrets(cs, ss, cid, cl) == 0);
      k = q_initial_keys(cid, cl, i % 16 == 0);          // its open key is the peer's
      CHECK(quic_keys_install(ks, AES, i % 16 == 0 ? cs : ss) == 0);
    } else {
      k = q_keys(alg, s); quic_keys_install(ks, alg, s);
    }
    uint64_t hl, ty = below(4);
    if (i % 8 == 0) ty = 0;
    if (ty == 3) hl = quic_short_header(hd, sizeof hd, cid, cl, 0, below(2), pn, n);
    else hl = quic_long_header(hd, sizeof hd, ty, cid, cl, cid2, below(21), tok, ty == 0 ? below(41) : 0, p, pn, n, 0);
    CHECK(!ISERR(hl));
    // ours to quiche
    uint64_t t = quic_protect(ks, alg, out, sizeof out, hd, hl, pn, pl, p);
    CHECK(t == hl + p + 16);
    memcpy(buf, out, t);
    uint64_t lg = pn ? pn - 1 : 0;
    int r = q_unprotect(k, buf, t, cl, lg, res);
    CHECK(r == 0 && res[0] == pn && res[1] == n && res[2] == hl && res[3] == p && !memcmp(buf + hl, pl, p));
    CHECK(res[4] == (ty == 3 ? 5 : ty));
    // quiche's to ours, and the same bytes (Initial: each side seals with its own secret)
    if (i % 8 != 0) {
      memcpy(buf2, hd, hl); memcpy(buf2 + hl, pl, p);
      size_t q = q_protect(k, buf2, sizeof buf2, hl, pn, n, p);
      CHECK(q == t && !memcmp(buf2, out, t));
      uint64_t h[12], rr[4];
      CHECK(quic_header_parse(buf2, q, cl, h) == 0 && h[10] == q);
      CHECK(quic_unprotect(ks, alg, out2, sizeof out2, buf2, q, h[8], pn ? pn - 1 : NO_PN, rr) == p && rr[0] == pn && !memcmp(out2, pl, p));
      // the next key generation
      if (i % 3 == 0) {
        Keys *k2 = q_keys_next(k);
        quic_keys_update(ks, alg);
        uint64_t t2 = quic_protect(ks, alg, out, sizeof out, hd, hl, pn, pl, p);
        memcpy(buf2, hd, hl); memcpy(buf2 + hl, pl, p);
        CHECK(q_protect(k2, buf2, sizeof buf2, hl, pn, n, p) == t2 && !memcmp(buf2, out, t2));
        q_keys_free(k2);
      }
    }
    q_keys_free(k);
    // packet numbers
    uint64_t la = rnd_vi() >> below(40), tr = rnd(), nn = 1 + below(4);
    tr &= (1ull << (8 * nn)) - 1;
    CHECK(quic_pn_decode(la, tr, nn) == q_pn_decode(la, tr, nn));
  }
}

static void frames(int rounds) {
  for (int i = 0; i < rounds; i++) {
    int oner = (int)below(2);
    size_t n = 0, k = 1 + below(12);
    for (size_t j = 0; j < k; j++) n += rnd_frame(pl + n, oner, 1);
    uint64_t pt = oner ? 5 : 2 * below(2);
    uint64_t c = quic_frames_decode(pl, n, pt, recs, 8 * 4096, ranges, 8192, stop);
    CHECK(!ISERR(c));
    CHECK(q_frames_parse(pl, n, pt) == c);
    // quiche writes what it read; we write what we read: the same bytes, quiche always
    // writing 2-byte lengths, as this generator does
    size_t e = q_frames_echo(pl, n, pt, out, sizeof out);
    CHECK(e == n && !memcmp(out, pl, n));
    uint64_t w = quic_frames_encode(out2, sizeof out2, recs, 8 * c, c, pl, n, ranges, 8192);
    CHECK(!ISERR(w) && w <= n);
    uint64_t c2 = quic_frames_decode(out2, w, pt, recs, 8 * 4096, ranges, 8192, stop);
    CHECK(c2 == c);
    e = q_frames_echo(out2, w, pt, out, sizeof out);      // quiche reads ours as the same frames
    CHECK(e == n && !memcmp(out, pl, n));
    // varints
    uint64_t v[64], v2[64];
    for (int j = 0; j < 64; j++) v[j] = rnd_vi();
    uint64_t a = quic_varints_encode(out, sizeof out, v, 64);
    CHECK(a == q_varints_encode(out2, sizeof out2, v, 64) && !memcmp(out, out2, a));
    CHECK(quic_varints_decode(out2, a, v2, 64) == 64 && !memcmp(v, v2, sizeof v));
  }
}

static const char *NAMES[] = {":authority", ":path", ":method", ":scheme", ":status", "accept", "user-agent", "cookie", "x-request-id", "content-type",
  "content-length", "cache-control", "strict-transport-security", "x-frame-options", "a", "zz-top", "accept-encoding", "server", "vary", "etag"};
static const char *VALS[] = {"/", "GET", "https", "200", "404", "text/html; charset=utf-8", "gzip, deflate, br", "0", "", "nosniff", "*", "*/*",
  "max-age=31536000; includesubdomains; preload", "PUT", "POST", "application/json", "sameorigin", "none"};
static size_t rnd_fields(uint8_t *src, uint32_t *f, size_t n) {
  size_t o = 0;
  for (size_t k = 0; k < n; k++) {
    const char *nm = NAMES[below(20)];
    f[4 * k] = (uint32_t)o; f[4 * k + 1] = (uint32_t)strlen(nm);
    memcpy(src + o, nm, strlen(nm)); o += strlen(nm);
    f[4 * k + 2] = (uint32_t)o;
    if (below(2)) { const char *v = VALS[below(18)]; f[4 * k + 3] = (uint32_t)strlen(v); memcpy(src + o, v, strlen(v)); o += strlen(v); }
    else { size_t m = below(below(8) ? 60 : 700); f[4 * k + 3] = (uint32_t)m; for (size_t j = 0; j < m; j++) src[o++] = below(6) ? (uint8_t)(33 + below(94)) : (uint8_t)(128 + below(128)); }
  }
  return o;
}
static void lines(uint8_t *o, size_t *n, const uint8_t *src, const uint32_t *f, size_t k) {
  *n = 0;
  for (size_t i = 0; i < k; i++) for (int j = 0; j < 2; j++) {
    size_t m = f[4 * i + 2 * j + 1] & 0x7fffffff;
    memcpy(o + *n, src + f[4 * i + 2 * j], m); *n += m; o[(*n)++] = '\n';
  }
}
static void qpack(int rounds) {
  static uint8_t a[70000], b[70000], tmp[70000];
  uint32_t f[4 * 64], g[4 * 64];
  long same = 0;
  for (int i = 0; i < rounds; i++) {
    size_t n = below(24), sn = rnd_fields(pl, f, n);
    Headers *h = q_headers(pl, f, n);
    uint64_t e = quic_qpack_encode(out, sizeof out, pl, sn, f, 4 * n, n);
    size_t q = q_qpack_encode(h, out2, sizeof out2);
    CHECK(!ISERR(e) && q != SIZE_MAX);
    // the same bytes, but that an entry with an empty value is sent here as the whole entry
    // (one byte) where quiche sends its name and an empty string (two)
    size_t empty = 0;
    for (size_t k = 0; k < n; k++) empty += f[4 * k + 3] == 0;
    if (empty == 0) { CHECK(e == q && !memcmp(out, out2, e)); same++; }
    CHECK(e <= q && q - e <= 2 * empty);
    // each decodes the other's
    uint64_t used[2]; size_t ln, ln2, u2;
    uint64_t c = quic_qpack_decode(out2, q, buf, sizeof buf, g, 4 * 64, 0, used);
    CHECK(c == n);
    lines(a, &ln, pl, f, n); lines(b, &ln2, buf, g, n);
    CHECK(ln == ln2 && !memcmp(a, b, ln));
    CHECK(q_qpack_decode(out, e, tmp, sizeof tmp, &u2) == n && u2 == ln && !memcmp(tmp, a, ln));
    // the HEADERS frame
    if (e < 16384) {
      uint64_t w = quic_h3_headers(buf, sizeof buf, 0, pl, sn, f, 4 * n, n);
      uint64_t rec[8];
      CHECK(quic_h3_decode(buf, w, 0, 0, rec, recs, 64) == w && rec[0] == 1 && rec[2] == e && !memcmp(buf + rec[1], out, e));
      size_t qf = q_headers_frame(h, tmp, sizeof tmp, buf2, sizeof buf2);
      CHECK(quic_h3_decode(buf2, qf, 0, 0, rec, recs, 64) == qf && rec[0] == 1 && rec[2] == q && !memcmp(buf2 + rec[1], out2, q));
      if (e >= 64 && empty == 0) CHECK(qf == w && !memcmp(buf, buf2, w));
    }
    uint64_t id = rnd_vi();
    uint64_t w = quic_h3_id_frame(out, sizeof out, 0, 7, id);
    CHECK(w == q_h3_goaway(id, out2, sizeof out2) && !memcmp(out, out2, w));
    w = quic_h3_id_frame(out, sizeof out, 0, 13, id);
    CHECK(w == q_h3_max_push(id, out2, sizeof out2) && !memcmp(out, out2, w));
    uint64_t set[6] = {6, rnd_vi(), 1, rnd_vi(), 7, rnd_vi()}, sr[3], rec[8];
    w = quic_h3_settings(out, sizeof out, 0, set, 6, 3);
    CHECK(quic_h3_decode(out, w, 0, 2, rec, recs, 64) == w && rec[4] == 3 && !memcmp(recs, set, sizeof set));
    CHECK(q_h3_settings_parse(out + rec[1], rec[2], sr) == 0 && sr[0] == set[1] && sr[1] == set[3] && sr[2] == set[5]);
  }
  printf("   QPACK: %ld sections byte for byte the same\n", same);
}

// a random sending and acknowledgment trace, NewReno: every state word the two share
static void recovery(int rounds) {
  static uint64_t st[448 + 3 * 1024], acked[1024], lost[1024];
  long steps = 0, losses = 0, apart = 0;
  for (int t = 0; t < rounds; t++) {
    uint64_t mds = 1200 + below(200), now = 1000000000, pn = 0, mad = below(50) * 1000000;
    Rec *r = q_rec_new(0, mds, mad);
    CHECK(quic_rec_init(st, 448 + 3 * 1024, 1024, mds, 0, mad, 1) == 0);
    quic_rec_flags(st, 448 + 3 * 1024, 2 | 4, 0);
    uint8_t dead[4096] = {0};
    for (int s = 0; s < 40; s++) {
      uint64_t burst = 1 + below(24), base = pn;
      for (uint64_t k = 0; k < burst; k++, pn++) {
        now += 1 + below(200000);
        q_rec_sent(r, pn, mds, now);
        CHECK(quic_rec_sent(st, 448 + 3 * 1024, 2, pn, mds, 3, now) == 0);
      }
      // as quiche decides it: more could have been sent
      quic_rec_flags(st, 448 + 3 * 1024, st[11] < st[10] ? 32 : 0, st[11] < st[10] ? 0 : 32);
      now += 5000000 + below(40000000);
      // acknowledge some of the burst, in descending ranges; a packet skipped is lost by the
      // packet threshold or by time, and not acknowledged later
      uint64_t rg[64], n = 0; int64_t x = (int64_t)pn - 1 - (int64_t)below(2);
      while (x >= (int64_t)base && n < 30) {
        int64_t len = (int64_t)below(6), lo = x - len; if (lo < (int64_t)base) lo = (int64_t)base;
        rg[2 * n] = (uint64_t)lo; rg[2 * n + 1] = (uint64_t)x; n++;
        x = lo - 2 - (int64_t)(below(3) == 0 ? below(3) : 0);
        if (below(2)) break;
      }
      if (!n) continue;
      uint64_t du = below(30000), a[4], g[6], rr[2];
      CHECK(quic_rec_ack(st, 448 + 3 * 1024, 2, rg, 2 * n, 0, n, du * 1000, 0, now, acked, 1024, lost, 1024, a) == 0);
      CHECK(q_rec_ack(r, rg, n, du, now, rr) == 0);
      steps++; losses += (long)a[1];
      for (uint64_t k = 0; k < a[1]; k++) dead[lost[k]] = 1;
      q_rec_get(r, g);
      CHECK(a[1] == rr[0]);                       // losses declared
      CHECK(a[0] * mds == rr[1]);                 // bytes acknowledged
      CHECK(st[3] == g[0]); CHECK(st[4] == g[1]); CHECK(st[5] == g[2]);      // srtt, rttvar, min
      CHECK(st[11] == g[4]);                      // bytes in flight
      // the window: the same in slow start and right after a reduction; in congestion avoidance
      // each counts acknowledged bytes from its own start, so up to a datagram or two apart
      uint64_t df = st[10] > g[3] ? st[10] - g[3] : g[3] - st[10];
      CHECK(df <= 2 * mds); if (df) apart++;
      uint64_t tm = quic_rec_timer(st, 448 + 3 * 1024, now);
      CHECK(tm == g[5] || (tm && g[5] && llabs((long long)tm - (long long)g[5]) <= 2));
    }
    q_rec_free(r);
  }
  printf("   recovery: %ld acknowledgments, %ld losses; the windows equal at %ld\n", steps, losses, steps - apart);
}

// ---- live ----------------------------------------------------------------------------------

typedef struct { uint8_t s[48]; size_t n; } Sec;
static Sec keylog(const char *log, const char *label) {
  Sec r = {{0}, 0};
  const char *p = strstr(log, label);
  if (!p) return r;
  p = strchr(strchr(p, ' ') + 1, ' ') + 1;
  while (r.n < 48 && p[0] > ' ' && p[1] > ' ') { unsigned v; sscanf(p, "%2x", &v); r.s[r.n++] = (uint8_t)v; p += 2; }
  return r;
}
typedef struct { uint64_t ks[KS]; int alg; uint64_t largest; int have; } Lvl;
static const char *LBL[2][2] = {{"CLIENT_HANDSHAKE_TRAFFIC_SECRET ", "CLIENT_TRAFFIC_SECRET_0 "}, {"SERVER_HANDSHAKE_TRAFFIC_SECRET ", "SERVER_TRAFFIC_SECRET_0 "}};

static void live(const char *cert, const char *key, int rounds) {
  long pkts[6] = {0}, nframes = 0, injected = 0, heads = 0; int skipped = 0, ciphers[3] = {0};
  for (int t = 0; t < rounds; t++) {
    Pair *p = q_pair(cert, key, rnd());
    int rc = q_pair_run(p);
    CHECK(rc == 0);
    if (rc) continue;
    static char log[8192]; size_t ln = q_pair_keylog(p, (uint8_t *)log, 8191); log[ln] = 0;
    static Lvl lv[2][3];               // [server?][Initial, Handshake, application]
    memset(lv, 0, sizeof lv);
    size_t nd = q_pair_datagrams(p);
    uint64_t srv, h[12], rr[4];
    uint8_t cid_c[20], cid_s[20];      // the connection IDs the packets to client, server carry
    for (size_t d = 0; d < nd; d++) {
      size_t n = q_pair_datagram(p, d, &srv, buf), at = 0;
      while (at < n) {
        if (buf[at] == 0) { break; }
        uint64_t e = quic_header_parse(buf + at, n - at, 16, h);
        CHECK(e == 0);
        if (e) break;
        if (d == 0 && at == 0) {
          uint8_t cs[32], ss[32];
          CHECK(quic_initial_secrets(cs, ss, buf + h[2], h[3]) == 0);
          quic_keys_install(lv[0][0].ks, AES, cs); quic_keys_install(lv[1][0].ks, AES, ss);
          for (int w = 0; w < 2; w++) {
            lv[w][0].alg = AES; lv[w][0].have = 1;
            for (int l = 0; l < 3; l++) lv[w][l].largest = NO_PN;
            for (int l = 0; l < 2; l++) {
              Sec s = keylog(log, LBL[w][l]);
              if (s.n != 32) continue;                           // a SHA-384 suite
              // the suite is not in the key log: BoringSSL negotiates AES-128-GCM with hardware
              // AES; the trial below settles it
              lv[w][l + 1].have = 2;
              lv[w][l + 1].alg = 0;
              memcpy(&lv[w][l + 1].ks[394], s.s, 32);
            }
          }
        }
        int l = h[0] == 0 ? 0 : h[0] == 2 ? 1 : h[0] == 5 ? 2 : -1;
        CHECK(l >= 0);
        if (l < 0) break;
        Lvl *L = &lv[srv][l];
        if (!L->have) { skipped++; at += h[10]; continue; }
        uint64_t plen = h[10];
        static uint8_t orig[2000], work[2000];
        memcpy(orig, buf + at, plen);
        uint64_t q = E_AUTH;
        if (L->alg == 0) {
          uint8_t s[32]; memcpy(s, &L->ks[394], 32);
          for (int a = 1; a <= 2 && q == E_AUTH; a++) {
            quic_keys_install(L->ks, a, s);
            memcpy(work, orig, plen);
            q = quic_unprotect(L->ks, a, out, sizeof out, work, plen, h[8], L->largest, rr);
            if (!ISERR(q)) { L->alg = a; ciphers[a]++; }
          }
        } else { memcpy(work, orig, plen); q = quic_unprotect(L->ks, L->alg, out, sizeof out, work, plen, h[8], L->largest, rr); }
        CHECK(!ISERR(q));
        if (ISERR(q)) break;
        if (L->largest == NO_PN || rr[0] > L->largest) L->largest = rr[0];
        pkts[h[0]]++;
        if (l == 2) memcpy(srv ? cid_c : cid_s, orig + 1, 16);
        // every frame, by us and by quiche
        uint64_t c = quic_frames_decode(out, q, h[0], recs, 8 * 4096, ranges, 8192, stop);
        CHECK(!ISERR(c) && c == q_frames_parse(out, q, h[0]));
        nframes += (long)c;
        // rebuilt: our protection of the clear header and payload gives quiche's packet
        uint64_t m = quic_protect(L->ks, L->alg, out2, sizeof out2, work, rr[3], rr[0], out, q);
        CHECK(m == plen && !memcmp(out2, orig, plen));
        // HEADERS on request streams
        for (uint64_t k = 0; l == 2 && k < c; k++) {
          uint64_t *f = recs + 8 * k;
          uint64_t x = 0;
          while (f[0] >= 8 && f[0] < 16 && f[1] == 0 && f[2] == 0 && x < f[4]) {       // HTTP/3 frames (some unknown)
            uint64_t rec[8], used[2]; uint32_t fl[256];
            x = quic_h3_decode(out + f[3], f[4], x, 0, rec, ranges, 8);
            CHECK(!ISERR(x));
            if (ISERR(x) || rec[0] != 1) continue;
            uint64_t nf = quic_qpack_decode(out + f[3] + rec[1], rec[2], buf2, sizeof buf2, fl, 256, 1, used);
            CHECK(nf == (srv ? 3 : 7) && fl[3] == 3u);
            CHECK(!memcmp(buf2 + fl[0], srv ? ":status200" : ":methodGET", 10));
            heads++;
          }
        }
        at += plen;
      }
    }
    // our own 1-RTT packets to the quiche server: an HTTP/3 request on stream 4, then a DATA
    Lvl *C = &lv[0][2];
    if (C->alg) {
      static const char *RQ[][2] = {{":method", "POST"}, {":scheme", "https"}, {":authority", "quic.tech"}, {":path", "/from-clever"}, {"x-made-by", "clever-quic"}};
      uint8_t src[512]; uint32_t f[20]; size_t o = 0;
      for (int k = 0; k < 5; k++) for (int j = 0; j < 2; j++) {
        size_t m = strlen(RQ[k][j]); f[4 * k + 2 * j] = (uint32_t)o; f[4 * k + 2 * j + 1] = (uint32_t)m; memcpy(src + o, RQ[k][j], m); o += m;
      }
      uint64_t hn = quic_h3_headers(pl, sizeof pl, 0, src, o, f, 20, 5);
      CHECK(!ISERR(hn));
      uint64_t rec[8] = {0x0e, 4, 0, 0, hn, 0, 0, 0};
      uint64_t fn = quic_frame_encode(out, sizeof out, 0, rec, pl, hn, ranges, 0);
      // and an ACK of the server's packets 0 .. largest
      uint64_t rs[32] = {0};
      for (uint64_t x = 0; x <= lv[1][2].largest; x++) quic_ackset_insert(rs, 32, x);
      uint64_t arec[8] = {2, lv[1][2].largest, 10, rs[0], 1, 0, 0, 0};
      fn = quic_frame_encode(out, sizeof out, fn, arec, pl, 0, rs, 32);
      CHECK(!ISERR(fn));
      uint64_t pn = C->largest + 1, pnl = quic_pn_len(pn, NO_PN);
      uint8_t hd[64];
      uint64_t hl = quic_short_header(hd, 64, cid_s, 16, 0, 0, pn, pnl);
      uint64_t tn = quic_protect(C->ks, C->alg, buf, sizeof buf, hd, hl, pn, out, fn);
      CHECK(!ISERR(tn));
      CHECK(q_pair_deliver(p, 1, buf, tn) == 0);
      size_t k = q_pair_request(p, buf2, sizeof buf2);
      const char *want = ":method\nPOST\n:scheme\nhttps\n:authority\nquic.tech\n:path\n/from-clever\nx-made-by\nclever-quic\n";
      CHECK(k == strlen(want) && !memcmp(buf2, want, k));
      // raw stream data on a unidirectional stream of our own
      uint8_t msg[700]; rnd_bytes(msg, 700);
      uint64_t rec2[8] = {0x0f, 8, 0, 0, 700, 1, 0, 0};
      fn = quic_frame_encode(out, sizeof out, 0, rec2, msg, 700, ranges, 0);
      pn++;
      hl = quic_short_header(hd, 64, cid_s, 16, 0, 0, pn, 2);
      tn = quic_protect(C->ks, C->alg, buf, sizeof buf, hd, hl, pn, out, fn);
      uint8_t bad[2000]; memcpy(bad, buf, tn); bad[tn - 1] ^= 1;
      q_pair_deliver(p, 1, bad, tn);              // forged: dropped, nothing readable
      uint64_t fin = 0;
      CHECK(q_pair_stream(p, 8, buf2, sizeof buf2, &fin) == SIZE_MAX);
      CHECK(q_pair_deliver(p, 1, buf, tn) == 0);
      k = q_pair_stream(p, 8, buf2, sizeof buf2, &fin);
      CHECK(k == 700 && fin == 1 && !memcmp(buf2, msg, 700));
      injected += 2;
    }
  }
  printf("   live: %d handshakes; %ld Initial, %ld Handshake, %ld 1-RTT packets opened and rebuilt byte for byte (%d skipped), %ld frames,\n"
         "         %ld header sections; %ld packets of ours read by quiche; keys: AES-128-GCM %d, ChaCha20-Poly1305 %d\n",
         rounds, pkts[0], pkts[2], pkts[5], skipped, nframes, heads, injected, ciphers[1], ciphers[2]);
}

int main(int argc, char **argv) {
  int rounds = argc > 3 ? atoi(argv[3]) : 2000;
  rng_s = 20001;
  packets(rounds); long a = total; printf("   packets: %ld checks, %ld failures\n", a, fails);
  frames(rounds); printf("   frames: %ld checks, %ld failures\n", total - a, fails); a = total;
  qpack(rounds); printf("   QPACK and HTTP/3: %ld checks, %ld failures\n", total - a, fails); a = total;
  recovery(rounds / 20 + 1); printf("   recovery: %ld checks, %ld failures\n", total - a, fails); a = total;
  live(argv[1], argv[2], rounds / 100 + 1); printf("   live: %ld checks, %ld failures\n", total - a, fails);
  return done("interop with quiche");
}
