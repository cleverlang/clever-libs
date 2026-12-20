// The benchmark: clever-quic, quiche (bench/rust) and ngtcp2 / nghttp3 (bench/c/ng.c) in one
// process, one thread. Every output is checked before anything is timed. A row is timed in
// rounds; in each round every implementation runs once, for about MS milliseconds, the order
// rotating. Output lines: ROW IMPL ROUND NS (nanoseconds per operation).
//   bench VECTORS ROUNDS MS [ROW-PREFIX]
#include "../../tests/c/util.h"
#include "../rust/quicrust.h"
#include "ng.h"
#include <time.h>

static double now(void) { struct timespec t; clock_gettime(CLOCK_UPTIME_RAW, &t); return t.tv_sec * 1e9 + t.tv_nsec; }
#define BARRIER() __asm__ volatile("" : : : "memory")
static void must(int c, const char *w) { if (!c) { fprintf(stderr, "bench: check failed: %s\n", w); exit(1); } }

static uint8_t sec[32], hdr[32], payload[8192], cb[16384], co[16384], qb[16384], nb[16384];
static uint64_t ks[3][KS], res[8];
static Keys *qk[3]; static NgKeys *nk[3];
static uint64_t hl;
#define PN 1000ull
static Hex ini, dcid;
static uint64_t recs[8 * 64], ranges[256], stop[4], vals[1000], vout[1024];
static uint8_t fpay[4096], vbuf[8192]; static size_t fn, vn; static Frames *qf; static NgFrames *nf;
static uint64_t encrecs[24], encranges[64];

// ---- rows: each runs `it` operations
typedef void (*Run)(uint64_t it, int a);
typedef struct { const char *name; int arg; Run f[3]; } Row;

static uint64_t unprot(int alg, uint8_t *pkt, uint64_t n, uint64_t pn) {
  uint64_t h[12];
  if (quic_header_parse(pkt, n, 8, h)) return 0;
  return quic_unprotect(ks[alg], alg, co, sizeof co, pkt, n, h[8], pn - 1, res);
}
static void c_prot(uint64_t it, int a) { int alg = a >> 16, p = a & 0xffff; for (uint64_t i = 0; i < it; i++) { hdr[hl - 2] = (uint8_t)((PN + i) >> 8); hdr[hl - 1] = (uint8_t)(PN + i); quic_protect(ks[alg], alg, cb, sizeof cb, hdr, hl, PN + i, payload, p); BARRIER(); } }
static void q_prot(uint64_t it, int a) { static uint64_t pn[3] = {0, PN, PN}; int alg = a >> 16; qb_protect(it, qk[alg], qb, sizeof qb, hdr, hl, 2, a & 0xffff, pn[alg]); pn[alg] += it; }
static void n_prot(uint64_t it, int a) { ngb_protect(it, nk[a >> 16], nb, hdr, hl, 2, a & 0xffff, PN); }
static void c_rt(uint64_t it, int a) {
  int alg = a >> 16, p = a & 0xffff;
  for (uint64_t i = 0; i < it; i++) {
    hdr[hl - 2] = (uint8_t)((PN + i) >> 8); hdr[hl - 1] = (uint8_t)(PN + i);
    uint64_t t = quic_protect(ks[alg], alg, cb, sizeof cb, hdr, hl, PN + i, payload, p);
    must(unprot(alg, cb, t, PN + i) == (uint64_t)p, "roundtrip");
  }
}
static Keys *qkr[3];
static void q_rt(uint64_t it, int a) { static uint64_t pn[3] = {0, PN, PN}; uint64_t s = pn[a >> 16]; pn[a >> 16] += it; must(qb_roundtrip(it, qkr[a >> 16], qb, sizeof qb, hdr, hl, 2, a & 0xffff, 8, s) == 0, "quiche roundtrip"); }
static void n_rt(uint64_t it, int a) { must(ngb_roundtrip(it, nk[a >> 16], nb, hdr, hl, 2, a & 0xffff, 8, PN) == 0, "ngtcp2 roundtrip"); }

static void c_ini(uint64_t it, int derive) {
  static uint64_t k[KS]; uint8_t cs[32], ss[32]; int have = 0; uint64_t h[12];
  for (uint64_t i = 0; i < it; i++) {
    memcpy(cb, ini.p, ini.n); BARRIER();
    must(quic_header_parse(cb, ini.n, 0, h) == 0, "initial");
    if (derive || !have) {
      have = 1;
      quic_initial_secrets(cs, ss, cb + h[2], h[3]);
      quic_keys_install(k, AES, cs);
      if (derive) quic_keys_install(ks[0], AES, ss);       // the sending keys too, as quiche makes
    }
    uint64_t r = quic_unprotect(k, AES, co, sizeof co, cb, h[10], h[8], NO_PN, res);
    must(quic_frames_decode(co, r, 0, recs, 8 * 64, ranges, 256, stop) == 2, "initial frames");
  }
}
static void q_ini(uint64_t it, int d) { must(qb_initial(it, ini.p, ini.n, qb, d) == 2 * it, "quiche initial"); }
static void n_ini(uint64_t it, int d) { must(ngb_initial(it, ini.p, ini.n, nb, d) == 2 * it, "ngtcp2 initial"); }
static void c_ik(uint64_t it, int a) {
  static uint64_t k1[KS], k2[KS]; uint8_t cs[32], ss[32];
  for (uint64_t i = 0; i < it; i++) { quic_initial_secrets(cs, ss, dcid.p, dcid.n); quic_keys_install(k1, AES, cs); quic_keys_install(k2, AES, ss); BARRIER(); }
}
static void q_ik(uint64_t it, int a) { qb_initial_keys(it, dcid.p, dcid.n); }
static void n_ik(uint64_t it, int a) { ngb_initial_keys(it, dcid.p, dcid.n); }

static void c_fp(uint64_t it, int a) { for (uint64_t i = 0; i < it; i++) { must(quic_frames_decode(fpay, fn, 5, recs, 8 * 64, ranges, 256, stop) == 3, "frames"); BARRIER(); } }
static void q_fp(uint64_t it, int a) { must(qb_frames_parse(it, fpay, fn, 5) == 3 * it, "quiche frames"); }
static void n_fp(uint64_t it, int a) { must(ngb_frames_parse(it, fpay, fn) == 3 * it, "ngtcp2 frames"); }
static void c_fw(uint64_t it, int a) { for (uint64_t i = 0; i < it; i++) { quic_frames_encode(cb, sizeof cb, encrecs, 24, 3, fpay, fn, encranges, 64); BARRIER(); } }
static void q_fw(uint64_t it, int a) { qb_frames_write(it, qf, qb, sizeof qb); }
static void n_fw(uint64_t it, int a) { ngb_frames_write(it, nf, nb, sizeof nb); }
static void c_vd(uint64_t it, int a) { for (uint64_t i = 0; i < it; i++) { must(quic_varints_decode(vbuf, vn, vout, 1024) == 1000, "varints"); BARRIER(); } }
static void q_vd(uint64_t it, int a) { qb_varints_decode(it, vbuf, vn, vout, 1024); }
static void n_vd(uint64_t it, int a) { ngb_varints_decode(it, vbuf, vn, vout); }
static void c_ve(uint64_t it, int a) { for (uint64_t i = 0; i < it; i++) { quic_varints_encode(cb, sizeof cb, vals, 1000); BARRIER(); } }
static void q_ve(uint64_t it, int a) { qb_varints_encode(it, qb, sizeof qb, vals, 1000); }
static void n_ve(uint64_t it, int a) { ngb_varints_encode(it, nb, sizeof nb, vals, 1000); }

// ---- header blocks
typedef struct { const char *n, *v; } F;
static const F REST[] = {{":method", "POST"}, {":scheme", "https"}, {":authority", "api.example.com"}, {":path", "/v1/orders/8812?expand=items"},
  {"content-type", "application/json"}, {"accept", "application/json"}, {"authorization", "Bearer eyJhbGciOiJFUzI1NiIsImtpZCI6IjE3In0.eyJzdWIiOiI0MiJ9.c2lnbmF0dXJl"},
  {"content-length", "431"}, {"user-agent", "orders-client/3.2"}, {"x-request-id", "7f1c4a52-7a27-4d3c-9d0e-0b0f1ad22a10"}};
static const F BROWSER[] = {{":method", "GET"}, {":scheme", "https"}, {":authority", "www.example.com"}, {":path", "/assets/app/index-4c81e2.js"},
  {"sec-ch-ua", "\"Chromium\";v=\"140\", \"Not=A?Brand\";v=\"24\""}, {"sec-ch-ua-mobile", "?0"}, {"sec-ch-ua-platform", "\"macOS\""},
  {"user-agent", "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/140.0.0.0 Safari/537.36"},
  {"accept", "*/*"}, {"sec-fetch-site", "same-origin"}, {"sec-fetch-mode", "no-cors"}, {"sec-fetch-dest", "script"}, {"referer", "https://www.example.com/"},
  {"accept-encoding", "gzip, deflate, br"}, {"accept-language", "en-US,en;q=0.9"}, {"cookie", "session=0f3a9c2be1d84d1b8a7c; theme=dark; consent=1; _ga=GA1.1.1234567890.1700000000"},
  {"if-none-match", "\"65f2a1c4-1f3a\""}, {"priority", "u=1, i"}};
static const F RESP[] = {{":status", "200"}, {"date", "Wed, 25 Nov 2026 10:00:00 GMT"}, {"content-type", "text/html; charset=utf-8"}, {"content-encoding", "br"},
  {"cache-control", "public, max-age=31536000"}, {"vary", "accept-encoding"}, {"x-content-type-options", "nosniff"}, {"x-frame-options", "sameorigin"},
  {"strict-transport-security", "max-age=31536000; includesubdomains; preload"}, {"server", "edge/7.1"}, {"etag", "\"65f2a1c4-1f3a\""}, {"content-length", "18231"}, {"alt-svc", "h3=\":443\"; ma=86400"}};
static struct Blk { uint8_t src[2048]; uint32_t f[128]; size_t n, sl, fl; Headers *q; uint8_t frame[2048]; size_t flen; } blk[3];
static uint8_t hb[4096], ht[4096], dec[8192]; static uint32_t df[256];
static void mk(struct Blk *b, const F *x, size_t n) {
  b->n = n;
  for (size_t i = 0; i < n; i++) for (int j = 0; j < 2; j++) {
    const char *s = j ? x[i].v : x[i].n; size_t l = strlen(s);
    b->f[4 * i + 2 * j] = (uint32_t)b->sl; b->f[4 * i + 2 * j + 1] = (uint32_t)l; memcpy(b->src + b->sl, s, l); b->sl += l;
  }
  b->q = q_headers(b->src, b->f, n);
  b->flen = quic_h3_headers(b->frame, sizeof b->frame, 0, b->src, b->sl, b->f, 4 * n, n);
  must(!ISERR(b->flen), "h3");
  // all three write sections that all three read as these fields
  uint8_t want[4096], got[4096]; size_t wl = 0, gl = 0;
  for (size_t i = 0; i < 2 * n; i++) { size_t l = b->f[2 * i + 1]; memcpy(want + wl, b->src + b->f[2 * i], l); wl += l; want[wl++] = '\n'; }
  for (int w = 0; w < 3; w++) {
    size_t l = w == 0 ? (memcpy(hb, b->frame, b->flen), b->flen) : w == 1 ? q_headers_frame(b->q, ht, sizeof ht, hb, sizeof hb) : ng_headers_frame(b->src, b->f, n, hb, sizeof hb);
    uint64_t rec[8], used[2];
    must(quic_h3_decode(hb, l, 0, 0, rec, vout, 8) == l, "h3 frame");
    must(quic_qpack_decode(hb + rec[1], rec[2], dec, sizeof dec, df, 256, 1, used) == n, "qpack fields");
    size_t o = 0; for (size_t i = 0; i < 2 * n; i++) { memcpy(got + o, dec + df[2 * i], df[2 * i + 1]); o += df[2 * i + 1]; got[o++] = '\n'; }
    must(o == wl && !memcmp(got, want, wl), "clever reads it");
    must(q_qpack_decode(hb + rec[1], rec[2], got, sizeof got, &gl) == n && gl == wl && !memcmp(got, want, wl), "quiche reads it");
    must(ng_headers_decode(hb, l, got, &gl) == n && gl == wl && !memcmp(got, want, wl), "nghttp3 reads it");
  }
}
static void c_he(uint64_t it, int a) { struct Blk *b = &blk[a]; for (uint64_t i = 0; i < it; i++) { quic_h3_headers(hb, sizeof hb, 0, b->src, b->sl, b->f, 4 * b->n, b->n); BARRIER(); } }
static void q_he(uint64_t it, int a) { qb_headers_frame(it, blk[a].q, ht, sizeof ht, hb, sizeof hb); }
static void n_he(uint64_t it, int a) { ngb_headers_frame(it, blk[a].src, blk[a].f, blk[a].n, hb, sizeof hb); }
static void c_hd(uint64_t it, int a) {
  struct Blk *b = &blk[a]; uint64_t rec[8], used[2];
  for (uint64_t i = 0; i < it; i++) {
    quic_h3_decode(b->frame, b->flen, 0, 0, rec, vout, 8);
    must(quic_qpack_decode(b->frame + rec[1], rec[2], dec, sizeof dec, df, 256, 0, used) == b->n, "qpack"); BARRIER();
  }
}
static void q_hd(uint64_t it, int a) { must(qb_headers_decode(it, blk[a].frame, blk[a].flen) == it * blk[a].n, "quiche qpack"); }
static void n_hd(uint64_t it, int a) { ngb_headers_decode(it, blk[a].frame, blk[a].flen); }

// ---- recovery: 64 steps of 16 packets sent and one ACK of 15 of them (the 9th is lost) per
// operation; the report divides by 64
#define RN (448 + 3 * 256)
static const uint64_t REL[4] = {9, 15, 0, 7};
static uint64_t rst[RN];
static uint64_t rec_run(uint64_t it, int cc, uint64_t *lostn) {
  uint64_t acked[256], lost[256], r[4], acc = 0, nl = 0;
  for (uint64_t i = 0; i < it; i++) {
    quic_rec_init(rst, RN, 256, 1200, cc, 25000000, 0);
    quic_rec_flags(rst, RN, 2 | 4, 0);
    uint64_t t = 1000000000, pn = 0;
    for (int s = 0; s < 64; s++) {
      for (int k = 0; k < 16; k++) { t += 10000; quic_rec_sent(rst, RN, 2, pn + k, 1200, 3, t); }
      t += 20000000;
      uint64_t rg[4] = {pn + REL[0], pn + REL[1], pn + REL[2], pn + REL[3]};
      quic_rec_ack(rst, RN, 2, rg, 4, 0, 2, 1000000, 0, t, acked, 256, lost, 256, r);
      nl += r[1];
      pn += 16;
    }
    acc += rst[10];
    BARRIER();
  }
  if (lostn) *lostn = nl;
  return acc;
}
static void c_rc(uint64_t it, int cc) { rec_run(it, cc, 0); }
static void q_rc(uint64_t it, int cc) { must(qb_rec(it, 64, 16, 1200, REL, 2, cc) != 0, "quiche rec"); }

static Row rows[] = {
  {"initial/decrypt+frames-1200", 0, {c_ini, q_ini, n_ini}},
  {"initial/derive+decrypt+frames-1200", 1, {c_ini, q_ini, n_ini}},
  {"initial/keys", 0, {c_ik, q_ik, n_ik}},
#define SIZES(nm, alg) \
  {"1rtt-" nm "/protect-64", alg << 16 | 64, {c_prot, q_prot, n_prot}}, {"1rtt-" nm "/protect-1200", alg << 16 | 1200, {c_prot, q_prot, n_prot}}, \
  {"1rtt-" nm "/protect-4096", alg << 16 | 4096, {c_prot, q_prot, n_prot}}, {"1rtt-" nm "/protect+unprotect-64", alg << 16 | 64, {c_rt, q_rt, n_rt}}, \
  {"1rtt-" nm "/protect+unprotect-1200", alg << 16 | 1200, {c_rt, q_rt, n_rt}}, {"1rtt-" nm "/protect+unprotect-4096", alg << 16 | 4096, {c_rt, q_rt, n_rt}}
  SIZES("chacha20", 2), SIZES("aes128", 1),
  {"frames/parse", 0, {c_fp, q_fp, n_fp}}, {"frames/encode", 0, {c_fw, q_fw, n_fw}},
  {"varints/decode-1000", 0, {c_vd, q_vd, n_vd}}, {"varints/encode-1000", 0, {c_ve, q_ve, n_ve}},
  {"h3/encode-rest", 0, {c_he, q_he, n_he}}, {"h3/decode-rest", 0, {c_hd, q_hd, n_hd}},
  {"h3/encode-browser", 1, {c_he, q_he, n_he}}, {"h3/decode-browser", 1, {c_hd, q_hd, n_hd}},
  {"h3/encode-response", 2, {c_he, q_he, n_he}}, {"h3/decode-response", 2, {c_hd, q_hd, n_hd}},
  {"recovery/ack-step-newreno", 0, {c_rc, q_rc, 0}}, {"recovery/ack-step-cubic", 1, {c_rc, q_rc, 0}},
};
static const char *IMPL[3] = {"clever", "quiche", "ngtcp2"};

int main(int argc, char **argv) {
  int rounds = atoi(argv[2]); double ms = atof(argv[3]); const char *pre = argc > 4 ? argv[4] : "";
  rng_s = 77;
  rnd_bytes(sec, 32); rnd_bytes(payload, sizeof payload);
  uint8_t cid[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  hl = quic_short_header(hdr, sizeof hdr, cid, 8, 0, 0, PN, 2);
  ini = vec(argv[1], "client_packet"); dcid = vec(argv[1], "dcid");
  // packets: the same bytes from all three, read by all three
  for (int alg = 1; alg <= 2; alg++) {
    quic_keys_install(ks[alg], alg, sec); qk[alg] = q_keys(alg, sec); qkr[alg] = q_keys(alg, sec); nk[alg] = ng_keys(alg, sec);
    for (int i = 0; i < 3; i++) {
      size_t p = (size_t[]){64, 1200, 4096}[i]; uint64_t r[8];
      Keys *k = q_keys(alg, sec);
      uint64_t t = quic_protect(ks[alg], alg, cb, sizeof cb, hdr, hl, PN, payload, p);
      memcpy(qb, hdr, hl); memcpy(qb + hl, payload, p); must(q_protect(k, qb, sizeof qb, hl, PN, 2, p) == t && !memcmp(qb, cb, t), "quiche packet");
      memcpy(nb, hdr, hl); memcpy(nb + hl, payload, p); must(ng_protect(nk[alg], nb, hl, PN, 2, p) == t && !memcmp(nb, cb, t), "ngtcp2 packet");
      must(q_unprotect(k, qb, t, 8, PN - 1, r) == 0 && r[0] == PN && !memcmp(qb + hl, payload, p), "quiche open");
      must(unprot(alg, cb, t, PN) == p && !memcmp(co, payload, p), "open");
      must(ngb_roundtrip(1, nk[alg], nb, hdr, hl, 2, p, 8, PN) == 0, "ngtcp2 open");
      q_keys_free(k);
    }
  }
  c_ini(2, 1); q_ini(2, 1); n_ini(2, 1); c_ini(2, 0); q_ini(2, 0); n_ini(2, 0);
  // STREAM (700 bytes), ACK with 16 ranges, CRYPTO (300 bytes), written by quiche's rules
  {
    uint64_t rg[32]; uint64_t hi = 500000;
    for (int i = 0; i < 16; i++) { rg[2 * i + 1] = hi; rg[2 * i] = hi - 3 - i; hi = rg[2 * i] - 2 - (i % 5); }
    uint64_t rr[24] = {0x0e, 44, 1 << 20, 0, 700, 0, 0, 0, 2, 500000, 25, 16, 0, 0, 0, 0, 6, 0, 4096, 700, 300, 0, 0, 0};
    fn = quic_frames_encode(fpay, sizeof fpay, rr, 24, 3, payload, 1000, rg, 32);
    must(!ISERR(fn), "frames");
    qf = q_frames(fpay, fn, 5); nf = ng_frames(fpay, fn);
    must(q_frames_write(qf, qb, sizeof qb) == fn && !memcmp(qb, fpay, fn), "quiche writes the frames");
    must(ng_frames_write(nf, nb, sizeof nb) == fn && !memcmp(nb, fpay, fn), "ngtcp2 writes the frames");
    must(quic_frames_decode(fpay, fn, 5, recs, 8 * 64, ranges, 256, stop) == 3 && !memcmp(ranges, rg, sizeof rg), "frames back");
    memcpy(encrecs, recs, sizeof encrecs); memcpy(encranges, ranges, 32 * 8);
    must(quic_frames_encode(cb, sizeof cb, encrecs, 24, 3, fpay, fn, encranges, 64) == fn && !memcmp(cb, fpay, fn), "frames again");
  }
  for (int i = 0; i < 1000; i++) vals[i] = rnd() >> (2 + (uint64_t[]){0, 33, 49, 57}[below(4)]) ;
  vn = quic_varints_encode(vbuf, sizeof vbuf, vals, 1000);
  must(q_varints_encode(qb, sizeof qb, vals, 1000) == vn && !memcmp(qb, vbuf, vn), "quiche varints");
  must(ng_varints_encode(nb, sizeof nb, vals, 1000) == vn && !memcmp(nb, vbuf, vn), "ngtcp2 varints");
  ngb_varints_decode(1, vbuf, vn, vout); must(!memcmp(vout, vals, sizeof vals), "ngtcp2 varints back");
  q_varints_decode(vbuf, vn, vout, 1024); must(!memcmp(vout, vals, sizeof vals), "quiche varints back");
  mk(&blk[0], REST, sizeof REST / sizeof *REST); mk(&blk[1], BROWSER, sizeof BROWSER / sizeof *BROWSER); mk(&blk[2], RESP, sizeof RESP / sizeof *RESP);
  q_rc(1, 0);                              // quiche's configuration is made now, not in a timed call
  uint64_t nl; rec_run(1, 0, &nl); must(nl == 64, "one loss a step");
  fprintf(stderr, "bench: all outputs agree; frame payload %zu B, varints %zu B, HEADERS %zu %zu %zu B\n", fn, vn, blk[0].flen, blk[1].flen, blk[2].flen);
  for (size_t r = 0; r < sizeof rows / sizeof *rows; r++) {
    Row *w = &rows[r];
    if (strncmp(w->name, pre, strlen(pre))) continue;
    double div = !strncmp(w->name, "recovery", 8) ? 64 : 1;
    uint64_t it[3] = {0};
    for (int i = 0; i < 3; i++) if (w->f[i]) {          // calibrate
      uint64_t n = 1; double t;
      for (;;) { double a = now(); w->f[i](n, w->arg); t = now() - a; if (t > 2e6) break; n *= 4; }
      it[i] = (uint64_t)(n * ms * 1e6 / t) + 1;
    }
    for (int k = 0; k < rounds; k++) for (int j = 0; j < 3; j++) {
      int i = (j + k) % 3;
      if (!w->f[i]) continue;
      double a = now(); w->f[i](it[i], w->arg); double t = now() - a;
      printf("%s %s %d %.3f\n", w->name, IMPL[i], k, t / (double)it[i] / div);
    }
    fflush(stdout);
  }
  return 0;
}
