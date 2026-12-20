// Malformed inputs under ASan and UBSan: every buffer is a heap block of exactly its length, so
// a read or write one byte outside is caught. Each case also checks what must hold of any
// outcome (a forged packet never opens, a refused packet is left as it was, what decodes
// re-encodes and decodes the same, offsets stay inside, ranges descend).
//   fuzz [-n CASES] [-s SEED] [-d FILE]     -d: writes inputs and outcomes for tests/wasm
#include "util.h"

static FILE *dump;
static uint64_t hsh;
static void mix(const void *p, size_t n) { const uint8_t *b = p; for (size_t i = 0; i < n; i++) hsh = (hsh ^ b[i]) * 0x100000001B3ull; }
static void mix64(uint64_t v) { mix(&v, 8); }
static uint8_t *dup_(const uint8_t *p, size_t n) { uint8_t *q = malloc(n ? n : 1); memcpy(q, p, n); return q; }

static uint8_t seedb[4096];
// mutates a copy of a valid input, or makes noise
static size_t mutate(uint8_t *b, size_t n, size_t cap) {
  int k = 1 + (int)below(6);
  for (int i = 0; i < k; i++) {
    switch (below(7)) {
      case 0: if (n) b[below(n)] ^= (uint8_t)(1 << below(8)); break;
      case 1: if (n) b[below(n)] = (uint8_t)rnd(); break;
      case 2: if (n) n = below(n + 1); break;                           // truncate
      case 3: if (n && n + 8 < cap) { size_t m = below(8); rnd_bytes(b + n, m); n += m; } break;
      case 4: if (n > 4) { size_t a = below(n - 2), z = 1 + below(n - a - 1); memmove(b + a, b + a + z, n - a - z); n -= z; } break;
      case 5: if (n && n + 16 < cap) { size_t a = below(n), z = 1 + below(16); memmove(b + a + z, b + a, n - a); rnd_bytes(b + a, z); n += z; } break;
      case 6: if (n > 8) { static const uint8_t ff[8] = {255, 255, 255, 255, 255, 255, 255, 255}; memcpy(b + below(n - 8), ff, 1 + below(8)); } break;
    }
  }
  return n;
}
static void rec_case(uint8_t kind, const uint8_t *in, size_t n, uint64_t p1) {
  // wasm replay: kind, p1, length, input, outcome hash
  if (!dump) return;
  uint32_t l = (uint32_t)n;
  fwrite(&kind, 1, 1, dump); fwrite(&p1, 8, 1, dump); fwrite(&l, 4, 1, dump); fwrite(in, 1, n, dump); fwrite(&hsh, 8, 1, dump);
}

static void c_frames(void) {
  uint8_t b[1024]; size_t n = 0;
  int k = 1 + (int)below(8);
  for (int i = 0; i < k && n < 700; i++) {
    b[n++] = (uint8_t)below(0x22);
    size_t m = below(24);
    for (size_t j = 0; j < m; j++) b[n++] = below(3) ? (uint8_t)below(64) : (uint8_t)rnd();
  }
  if (below(2)) n = mutate(b, n, 1000);
  uint64_t pt = below(7);
  uint8_t *p = dup_(b, n);
  size_t nr = below(8) ? n + 8 : below(8), nw = below(8) ? 8 * n + 8 : below(40);
  uint64_t *recs = malloc(8 * nw + 8), *rg = malloc(16 * nr + 16), stop[4];
  uint64_t c = quic_frames_decode(p, n, pt, recs, nw, rg, 2 * nr, stop);
  hsh = 14695981039346656037ull; mix64(c); mix(stop, 24);
  if (!ISERR(c)) {
    CHECK(c <= n && 8 * c <= nw);
    for (uint64_t i = 0; i < c; i++) {
      uint64_t *r = recs + 8 * i;
      CHECK(r[0] <= 0x1e);
      if (r[0] == 6 || r[0] == 7 || (r[0] >= 8 && r[0] < 16) || r[0] == 0x1c || r[0] == 0x1d) CHECK(r[3] <= n && r[4] <= n - r[3]);
      if (r[0] == 2 || r[0] == 3) for (uint64_t j = 0; j < r[3]; j++) {
        uint64_t *q = rg + 2 * (r[4] + j);
        CHECK(q[0] <= q[1] && q[1] < (1ull << 62));
        if (j) CHECK(q[1] + 1 < q[-2]);
        mix(q, 16);
      }
      mix64(r[0]);
    }
    uint8_t *o = malloc(2 * n + 64);
    uint64_t w = quic_frames_encode(o, 2 * n + 64, recs, 8 * c, c, p, n, rg, 2 * nr);
    CHECK(!ISERR(w) && w <= n);
    uint64_t *recs2 = malloc(64 * n + 64), *rg2 = malloc(16 * n + 128), st2[4];
    CHECK(quic_frames_decode(o, w, pt, recs2, 8 * n + 8, rg2, 2 * n + 16, st2) == c);
    CHECK(!memcmp(rg, rg2, 16 * stop[1]) && st2[1] == stop[1] && st2[2] == stop[2]);
    mix(o, w);
    size_t z = below(w + 1);                    // a short buffer: an error, nothing past it
    uint8_t *sh = malloc(z ? z : 1);
    uint64_t e = quic_frames_encode(sh, z, recs, 8 * c, c, p, n, rg, 2 * nr);
    CHECK(z == w ? e == w : ISERR(e));
    free(o); free(recs2); free(rg2); free(sh);
  } else CHECK(c == E_FRAME || c == E_PROTOCOL || c == E_SPACE);
  if (nr == n + 8 && nw == 8 * n + 8) rec_case(1, b, n, pt);
  free(p); free(recs); free(rg);
  // a hostile record and ranges to the encoder
  uint64_t r[8], rr[16];
  for (int i = 0; i < 8; i++) r[i] = below(3) ? below(64) : rnd() >> below(64);
  for (int i = 0; i < 16; i++) rr[i] = below(2) ? below(1000) : rnd() >> below(64);
  uint8_t src[64], *oo = malloc(80);
  rnd_bytes(src, 64);
  quic_frame_encode(oo, 80, below(90) , r, src, below(65), rr, below(17));
  free(oo);
}

static void c_varint(void) {
  uint8_t b[64]; size_t n = below(64);
  rnd_bytes(b, n);
  uint8_t *p = dup_(b, n);
  uint64_t *v = malloc(8 * n + 8);
  uint64_t c = quic_varints_decode(p, n, v, n);
  hsh = 14695981039346656037ull; mix64(c);
  if (!ISERR(c)) {
    uint8_t *o = malloc(n + 8);
    uint64_t w = quic_varints_encode(o, n + 8, v, c);
    CHECK(w <= n);
    uint64_t *v2 = malloc(8 * n + 8);
    CHECK(quic_varints_decode(o, w, v2, n) == c && !memcmp(v, v2, 8 * c));
    size_t z = below(w + 1); uint8_t *s = malloc(z ? z : 1);
    uint64_t e = quic_varints_encode(s, z, v, c);
    CHECK(z == w ? e == w : e == E_SPACE);
    mix(v, 8 * c);
    free(o); free(v2); free(s);
  } else CHECK(c == E_TRUNCATED);
  rec_case(2, b, n, 0);
  uint64_t big = rnd(); CHECK(quic_varint_len(big) == (big >> 62 ? 0 : big < 64 ? 1 : big < 16384 ? 2 : big < (1 << 30) ? 4 : 8));
  free(p); free(v);
}

static uint64_t KSA[KS], KSC[KS];
static void c_packet(void) {
  uint8_t b[2048], cid[20], hd[128], pl[1300];
  int alg = 1 + (int)below(2);
  uint64_t *ks = alg == 1 ? KSA : KSC;
  rnd_bytes(cid, 20);
  size_t cl = below(21), n = 1 + below(4), p = below(300);
  if (p + n < 4) p = 4;
  rnd_bytes(pl, p);
  uint64_t pn = 1 + (rnd_vi() >> 14);
  uint64_t hl = below(2) ? quic_short_header(hd, 128, cid, cl, 0, 0, pn, n) : quic_long_header(hd, 128, below(3), cid, cl, cid, below(21), 0, 0, p, pn, n, 0);
  uint64_t t = quic_protect(ks, alg, b, sizeof b, hd, hl, pn, pl, p);
  CHECK(!ISERR(t));
  uint8_t org[2048]; memcpy(org, b, t);
  size_t m = below(10) == 0 ? below(400) : t;
  if (m != t) rnd_bytes(b, m); else m = mutate(b, m, 2000);
  uint8_t *q = dup_(b, m);
  uint64_t h[12], res[4]; int whole = 1;
  uint64_t e = quic_header_parse(q, m, cl, h);
  hsh = 14695981039346656037ull; mix64(e); mix(h, sizeof h);
  if (e == 0) {
    CHECK(h[0] <= 5 && h[10] <= m && h[2] + h[3] <= m && h[4] + h[5] <= m && h[6] + h[7] <= m && h[8] <= m);
    if (h[0] <= 2 || h[0] == 5) {
      size_t oc = below(6) ? m : below(m + 1);
      whole = oc == m;
      uint8_t *o = malloc(oc ? oc : 1);
      uint64_t len = h[10];
      uint64_t r = quic_unprotect(ks, alg, o, oc, q, len, h[8], pn - 1, res);
      int real = len == t && !memcmp(b, org, t);
      if (ISERR(r)) { CHECK(!memcmp(q, b, m)); CHECK(!real || oc < p); }
      else CHECK(real && r == p && !memcmp(o, pl, p));
      mix64(r);
      free(o);
    }
  }
  if (whole) rec_case(3, b, m, (uint64_t)cl | (uint64_t)alg << 5 | (pn - 1) << 8);
  free(q);
  // hostile offsets and lengths
  size_t z = below(60);
  uint8_t *s = malloc(z ? z : 1); rnd_bytes(s, z);
  uint8_t *o = malloc(64);
  uint64_t r = quic_unprotect(ks, below(4), o, below(64), s, z, below(80), rnd() >> below(64), res);
  CHECK(ISERR(r));
  quic_protect(ks, below(4), o, below(64), s, z, rnd() >> below(64), s, z);
  quic_short_header(o, below(40), s, z, rnd(), rnd(), rnd() >> below(10), below(7));
  quic_long_header(o, below(64), below(6), s, below(z + 1), s, below(z + 1), s, below(z + 1), rnd() >> below(64), rnd() >> below(10), below(7), below(10));
  uint8_t tag[16];
  quic_retry_tag(tag, s, below(z + 1), s, z);
  { uint32_t ver[4] = {1, 2, 3, 4}; quic_version_negotiation(o, below(64), s, below(z + 1), s, below(z + 1), ver, below(5), rnd()); }
  quic_retry_check(s, below(z + 1), s, z);
  uint64_t rl = quic_retry(o, below(64), s, below(z + 1), s, below(z + 1), s, below(z + 1), s, below(z + 1), rnd());
  if (!ISERR(rl)) { uint64_t hh[12]; CHECK(rl <= 64 && quic_header_parse(o, rl, 0, hh) == 0 && hh[0] == 3); }
  free(s); free(o);
}

static void c_qpack(void) {
  uint8_t b[1024]; size_t n = 0;
  if (below(3)) {
    b[n++] = 0; b[n++] = 0;
    int k = (int)below(8);
    for (int i = 0; i < k && n < 800; i++) {
      unsigned t = below(4);
      if (t == 0) b[n++] = (uint8_t)(0xC0 | below(64));
      else if (t == 1) { b[n++] = (uint8_t)(0x50 | below(16) | (below(2) << 5)); size_t m = below(20); b[n++] = (uint8_t)(m | (below(2) << 7)); rnd_bytes(b + n, m); n += m; }
      else if (t == 2) { size_t a = below(7); b[n++] = (uint8_t)(0x20 | a | (below(2) << 3)); for (size_t j = 0; j < a; j++) b[n++] = (uint8_t)(97 + below(26)); size_t m = below(20); b[n++] = (uint8_t)m; for (size_t j = 0; j < m; j++) b[n++] = (uint8_t)(32 + below(95)); }
      else b[n++] = (uint8_t)rnd();
    }
  } else { n = below(80); rnd_bytes(b, n); if (below(2) && n > 1) b[0] = b[1] = 0; }
  if (below(3) == 0) n = mutate(b, n, 1000);
  uint8_t *p = dup_(b, n);
  size_t oc = below(6) ? 8192 : below(200), fc = below(6) ? 4 * (n + 1) : below(20);
  uint8_t *o = malloc(oc ? oc : 1); uint32_t *f = malloc(4 * fc + 4); uint64_t used[2];
  uint64_t fl = below(2);
  uint64_t c = quic_qpack_decode(p, n, o, oc, f, fc, fl, used);
  hsh = 14695981039346656037ull; mix64(c);
  if (!ISERR(c)) {
    CHECK(used[0] <= oc && 4 * c <= fc && used[1] == used[0] + 32 * c);
    for (uint64_t i = 0; i < c; i++) {
      uint32_t *x = f + 4 * i;
      CHECK(x[0] + (uint64_t)(x[1] & 0x7fffffff) == x[2] && (uint64_t)x[2] + x[3] <= used[0]);
      if (fl) CHECK((x[1] & 0x7fffffff) != 0);
    }
    mix(o, used[0]); mix(f, 16 * c);
    size_t wc = 4 * used[0] + 16 * c + 16;
    uint8_t *w = malloc(wc);
    uint64_t e = quic_qpack_encode(w, wc, o, used[0], f, 4 * c, c);
    CHECK(!ISERR(e));
    uint8_t *o2 = malloc(used[0] + 1); uint32_t *f2 = malloc(16 * c + 4); uint64_t u2[2];
    uint8_t *w2 = dup_(w, e);
    CHECK(quic_qpack_decode(w2, e, o2, used[0], f2, 4 * c, 0, u2) == c);
    CHECK(u2[0] == used[0] && !memcmp(o, o2, used[0]) && !memcmp(f, f2, 16 * c));
    mix(w, e);
    size_t z = below(e + 1); uint8_t *s = malloc(z ? z : 1);
    uint64_t r = quic_qpack_encode(s, z, o, used[0], f, 4 * c, c);
    CHECK(z == e ? r == e : r == E_SPACE);
    free(w); free(w2); free(o2); free(f2); free(s);
  } else CHECK(c == E_QPACK || c == E_QPACK_DYNAMIC || c == E_QPACK_FIELD || c == E_SPACE);
  if (oc == 8192 && fc == 4 * (n + 1)) rec_case(4, b, n, fl);
  free(p); free(o); free(f);
  // hostile field words
  uint32_t g[16]; uint8_t src[32], *oo = malloc(64);
  rnd_bytes(src, 32);
  for (int i = 0; i < 16; i++) g[i] = below(2) ? (uint32_t)below(40) : (uint32_t)rnd();
  quic_qpack_encode(oo, below(65), src, below(33), g, below(17), below(6));
  quic_h3_headers(oo, below(65), below(70), src, below(33), g, below(17), below(6));
  free(oo);
}

static void c_h3(void) {
  uint8_t b[256]; size_t n = 0;
  static const uint8_t ty[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 13, 33, 0x40};
  b[n++] = ty[below(13)];
  size_t m = below(40);
  b[n++] = (uint8_t)m;
  for (size_t j = 0; j < m; j++) b[n++] = below(3) ? (uint8_t)below(64) : (uint8_t)rnd();
  if (below(2)) n = mutate(b, n, 200);
  uint8_t *p = dup_(b, n);
  uint64_t rec[8], set[64]; uint64_t st = below(5), sc = below(5) ? 64 : below(10);
  uint64_t *ss = malloc(8 * sc + 8);
  uint64_t e = quic_h3_decode(p, n, 0, st, rec, ss, sc);
  hsh = 14695981039346656037ull; mix64(e); mix(rec, sizeof rec);
  if (!ISERR(e)) {
    CHECK(e <= n && rec[1] + rec[2] == e);
    if (rec[0] == 4) {
      CHECK(st == 2 && 2 * rec[4] <= sc);
      uint8_t o[256]; uint64_t r2[8];
      uint64_t w = quic_h3_settings(o, 256, 0, ss, 2 * rec[4], rec[4]);
      CHECK(!ISERR(w) && quic_h3_decode(o, w, 0, 2, r2, set, 64) == w && r2[4] == rec[4] && !memcmp(set, ss, 16 * rec[4]));
    }
    if (rec[0] == 3 || rec[0] == 7 || rec[0] == 13) {
      uint8_t o[32]; uint64_t r2[8];
      uint64_t w = quic_h3_id_frame(o, 32, 0, rec[0], rec[3]);
      CHECK(!ISERR(w) && quic_h3_decode(o, w, 0, 3, r2, set, 64) == w && r2[3] == rec[3]);
    }
  }
  if (sc == 64) rec_case(5, b, n, st);
  free(p); free(ss);
}

// recovery: hostile calls on a live state, then on a corrupted one; a reference set of
// received numbers beside the range set
static void c_recovery(void) {
  size_t cap = 64u << below(3), nw = 448 + 3 * cap;
  uint64_t *st = malloc(8 * nw), *a = malloc(8 * cap), *l = malloc(8 * cap), res[4], now = 1 + below(1000000);
  CHECK(quic_rec_size(cap) == nw);
  CHECK(quic_rec_init(st, nw - 1, cap, 1200, 0, 0, 0) == E_SPACE || nw - 1 >= nw);
  CHECK(quic_rec_init(st, nw, cap, 1200 + below(300), below(2), below(30) * 1000000, below(2)) == 0);
  uint64_t pn[3] = {0}, inflight = 0;
  for (int i = 0; i < 60; i++) {
    now += below(20000000);
    uint64_t s = below(3);
    switch (below(8)) {
      case 0: case 1: case 2: {
        pn[s] += below(4) ? 0 : below(3);
        uint64_t f = below(4), sz = below(1500);
        uint64_t e = quic_rec_sent(st, nw, s, pn[s], sz, f, now);
        CHECK(e == 0 || e == E_SPACE);
        if (e == 0) pn[s]++;
        break;
      }
      case 3: case 4: {
        uint64_t rg[12], n = 0, hi = pn[s] ? pn[s] - 1 - below(pn[s] < 4 ? pn[s] : 4) : 0;
        while (n < 6) {
          uint64_t lo = hi - below((hi < 5 ? hi : 5) + 1);
          rg[2 * n] = lo; rg[2 * n + 1] = hi; n++;
          if (lo < 8) break;
          hi = lo - 2 - below(4);
        }
        uint64_t e = quic_rec_ack(st, nw, s, rg, 2 * n, 0, n, below(50000000), below(3), now, a, cap, l, cap, res);
        CHECK(e == 0 || (e == E_PROTOCOL && pn[s] == 0));
        if (!e) { CHECK(res[0] + res[1] <= cap); for (uint64_t k = 1; k < res[0]; k++) CHECK(a[k] < a[k - 1]); for (uint64_t k = 1; k < res[1]; k++) CHECK(l[k] > l[k - 1]); }
        break;
      }
      case 5: quic_rec_timer(st, nw, now); { uint64_t e = quic_rec_timeout(st, nw, now, l, cap, res); CHECK(e == 0); CHECK(res[0] == 1 || res[0] == 2); } break;
      case 6: if (below(6) == 0) { CHECK(quic_rec_discard(st, nw, below(2)) == 0); } else quic_rec_flags(st, nw, below(64), below(64)); break;
      case 7: CHECK(quic_rec_ack(st, nw, s, (uint64_t[]){0, pn[s] + below(100)}, 2, 0, 1, 0, 0, now, a, cap, l, cap, res) == E_PROTOCOL); break;
    }
    CHECK(st[10] >= 2 * 1200 && st[10] <= (1u << 30));
    // bytes in flight are the sum over the tracked packets
    inflight = 0;
    for (size_t k = 64; k < nw; k += 3) if (st[k] && ((st[k + 2] >> 32) & 2)) inflight += st[k + 2] & 0xffffffff;
    CHECK(st[11] == inflight);
  }
  for (int i = 0; i < 12; i++) {
    st[2 + below(nw - 2)] = below(2) ? rnd() : below(200);
    if (below(3) == 0) st[2 + below(60)] = rnd() >> below(64);
    uint64_t rg[6]; for (int k = 0; k < 6; k++) rg[k] = below(2) ? below(300) : rnd() >> below(64);
    quic_rec_sent(st, nw, below(4), rnd() >> below(64), below(70000), below(5), rnd() >> below(64));
    quic_rec_ack(st, nw, below(4), rg, below(7), below(4), rnd() >> below(64), rnd(), rnd(), rnd() >> below(64), a, below(cap + 1), l, below(cap + 1), res);
    quic_rec_timer(st, nw, rnd() >> below(64)); quic_rec_timeout(st, nw, rnd() >> below(64), l, below(cap + 1), res);
    quic_rec_discard(st, nw, below(3));
  }
  st[0] ^= 1; CHECK(quic_rec_timeout(st, nw, 1, l, cap, res) == E_STATE);
  free(st); free(a); free(l);
  // the set of received numbers against a bitmap
  size_t rn = 2 * (4 + below(12)) ; uint64_t *rs = calloc(rn, 8); uint8_t seen[256] = {0};
  for (int i = 0; i < 120; i++) {
    uint64_t x = below(200);
    if (below(30) == 0) { CHECK(quic_ackset_forget(rs, rn, x) == 0); for (uint64_t k = 0; k <= x; k++) seen[k] = 1; }
    else {
      uint64_t r = quic_ackset_insert(rs, rn, x);
      CHECK(r == !seen[x]);
      seen[x] = 1;
      for (uint64_t k = 0; k < rs[1] && k < 200; k++) seen[k] = 1;
    }
    for (uint64_t k = 0; k < rs[0]; k++) {
      uint64_t *q = rs + 2 + 2 * k;
      CHECK(q[0] <= q[1] && q[0] >= rs[1]); if (k) CHECK(q[1] + 1 < q[-2]);
      for (uint64_t j = q[0]; j <= q[1]; j++) CHECK(seen[j]);
    }
    uint64_t cnt = 0, want = 0;
    for (uint64_t k = 0; k < rs[0]; k++) cnt += rs[3 + 2 * k] - rs[2 + 2 * k] + 1;
    for (uint64_t k = rs[1]; k < 200; k++) want += seen[k];
    CHECK(cnt == want);
  }
  for (int i = 0; i < 4; i++) { rs[below(rn)] = rnd() >> below(64); quic_ackset_insert(rs, rn, rnd() >> below(64)); quic_ackset_forget(rs, rn, rnd() >> below(64)); }
  free(rs);
}

int main(int argc, char **argv) {
  long n = 200000; uint64_t seed = 1;
  for (int i = 1; i + 1 < argc; i += 2) {
    if (!strcmp(argv[i], "-n")) n = atol(argv[i + 1]);
    if (!strcmp(argv[i], "-s")) seed = strtoull(argv[i + 1], 0, 10);
    if (!strcmp(argv[i], "-d")) dump = fopen(argv[i + 1], "wb");
  }
  rng_s = seed * 0x9E3779B97F4A7C15ull + 1;
  uint8_t s[32]; for (int i = 0; i < 32; i++) s[i] = (uint8_t)(i * 7 + 1);
  quic_keys_install(KSA, AES, s); quic_keys_install(KSC, CHACHA, s);
  long by[6] = {0};
  for (long i = 0; i < n; i++) {
    int k = (int)(i % 6);
    by[k]++;
    if (k == 0) c_frames(); else if (k == 1) c_varint(); else if (k == 2) c_packet(); else if (k == 3) c_qpack(); else if (k == 4) c_h3(); else c_recovery();
  }
  printf("   %ld cases (%ld frames, %ld varints, %ld packets, %ld QPACK, %ld HTTP/3, %ld recovery), seed %llu\n", n, by[0], by[1], by[2], by[3], by[4], by[5], (unsigned long long)seed);
  if (dump) fclose(dump);
  return done("fuzz");
}
