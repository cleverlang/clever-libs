// The engine against itself and against reference models: rotation, confirmation,
// simultaneous initiation, limits in time and messages, zeroization, TAI64N order, cookies,
// padding, the replay window against a set.
#include "util.h"

static uint8_t msg[148], rsp[92], pkt[70000], out[70000], pl[70000];

enum { CUR = 28, PREV = 29, NEXT = 30, NONE = 4, SLOTS = 64 };
#define SLOT(t, role) ((t)->st + SLOTS + 40 * (t)->st[role])

static void pair(Tun *a, Tun *b, int psk) {
  uint8_t k[32]; rnd_bytes(k, 32);
  tun_keys(a); tun_keys(b);
  CHECK(tun_init(a, b->pk, psk ? k : NULL) == 0);
  CHECK(tun_init(b, a->pk, psk ? k : NULL) == 0);
}
static bool send(Tun *a, Tun *b, size_t n, uint64_t mtu, uint64_t now) {
  if (n) ip_packet(pl, n, 4);
  uint64_t k = wg_encap(a->st, a->ks, pkt, sizeof pkt, pl, n, mtu, now);
  if (k >= WG_ERR) return false;
  uint64_t m = wg_decap(b->st, b->ks, out, sizeof out, pkt, k, now);
  return m == n && memcmp(out, pl, n) == 0;
}
static void handshake(Tun *a, Tun *b, uint64_t now) {
  CHECK(tun_initiate(a, msg, now) == 148);
  CHECK(wg_consume_initiation(b->st, b->ks, msg, 148, now) == 0);
  CHECK(tun_respond(b, rsp, now) == 92);
  CHECK(wg_consume_response(a->st, a->ks, rsp, 92, now) == 0);
}
static bool zero(const void *p, size_t n) { const uint8_t *b = p; for (size_t i = 0; i < n; i++) if (b[i]) return false; return true; }

// the expected padded length
static size_t padded(size_t n, size_t mtu) { size_t p = (n + 15) / 16 * 16; return mtu == 0 || p <= mtu ? p : n > mtu ? n : mtu; }

int main(void) {
  rng_s = 42;
  for (int r = 0; r < 20; r++) {
    Tun a, b; pair(&a, &b, r & 1);
    uint64_t now = 5000;
    CHECK(wg_encap(a.st, a.ks, pkt, sizeof pkt, pl, 0, 0, now) == E_STATE);
    CHECK(wg_tick(a.st, a.ks, now) == 2);
    handshake(&a, &b, now);
    // the responder may not send before the initiator confirms
    CHECK(b.st[CUR] == NONE && b.st[NEXT] != NONE);
    CHECK(wg_encap(b.st, b.ks, pkt, sizeof pkt, pl, 0, 0, now) == E_STATE);
    CHECK(send(&a, &b, 0, 0, now));
    CHECK(b.st[CUR] != NONE && b.st[NEXT] == NONE);
    CHECK(send(&b, &a, 100, 0, now));
    // ephemeral key, chaining key and hash are erased on both sides
    CHECK(zero(a.ks + 96, 96) && zero(b.ks + 96, 96));
    for (size_t n = 20; n < 1500; n += 1 + rnd() % 37) { CHECK(send(&a, &b, n, 0, now)); CHECK(send(&b, &a, n, 1420, now)); }
    // rekey while packets of the old session are in flight
    ip_packet(pl, 300, 4);
    uint8_t old[400]; uint64_t k = wg_encap(a.st, a.ks, old, 400, pl, 300, 0, now);
    handshake(&a, &b, now + 1);
    CHECK(send(&a, &b, 40, 0, now + 1));
    CHECK(wg_decap(b.st, b.ks, out, sizeof out, old, k, now + 1) == 300);
    CHECK(wg_decap(b.st, b.ks, out, sizeof out, old, k, now + 1) == E_REPLAY);
    // two sessions later the old one is gone
    handshake(&a, &b, now + 2); CHECK(send(&a, &b, 40, 0, now + 2));
    CHECK(wg_decap(b.st, b.ks, out, sizeof out, old, k, now + 2) == E_INDEX);
    // both initiate at once: each answers the other's and a session results
    uint8_t ma[148], mb[148], ra[92], rb[92];
    CHECK(tun_initiate(&a, ma, now + 3) == 148); CHECK(tun_initiate(&b, mb, now + 3) == 148);
    CHECK(wg_consume_initiation(b.st, b.ks, ma, 148, now + 3) == 0);
    CHECK(tun_respond(&b, rb, now + 3) == 92);
    CHECK(wg_consume_initiation(a.st, a.ks, mb, 148, now + 3) == 0);
    CHECK(tun_respond(&a, ra, now + 3) == 92);
    CHECK(wg_consume_response(a.st, a.ks, rb, 92, now + 3) == E_STATE);     // abandoned by the crossing
    CHECK(wg_consume_response(b.st, b.ks, ra, 92, now + 3) == E_STATE);
    handshake(&b, &a, now + 4); CHECK(send(&b, &a, 99, 0, now + 4)); CHECK(send(&a, &b, 99, 0, now + 4));
    // TAI64N: replayed, equal and older initiations are refused; a sender never goes back
    CHECK(tun_initiate(&a, msg, now + 5) == 148);
    CHECK(wg_consume_initiation(b.st, b.ks, msg, 148, now + 5) == 0);
    CHECK(wg_consume_initiation(b.st, b.ks, msg, 148, now + 5) == E_TIMESTAMP);
    uint8_t e[32], ts[12]; rnd_bytes(e, 32);
    tai_bytes(ts, a.tai - 1); CHECK(wg_initiate(a.st, a.ks, msg, 148, e, 77, ts, now) == E_TIMESTAMP);
    tai_bytes(ts, a.tai - 2); CHECK(wg_initiate(a.st, a.ks, msg, 148, e, 77, ts, now) == E_TIMESTAMP);
    a.tai += 5; CHECK(tun_initiate(&a, msg, now + 5) == 148);
    uint8_t newer[148]; memcpy(newer, msg, 148);
    a.st[19] = 0; a.st[20] = 0; a.tai -= 3;                                   // a clock that went back
    CHECK(tun_initiate(&a, msg, now + 5) == 148);
    CHECK(wg_consume_initiation(b.st, b.ks, newer, 148, now + 5) == 0);
    Tun was = b;
    CHECK(wg_consume_initiation(b.st, b.ks, msg, 148, now + 5) == E_TIMESTAMP);
    CHECK(!memcmp(was.st, b.st, sizeof b.st) && !memcmp(was.ks, b.ks, sizeof b.ks));
    a.tai += 10;
    handshake(&a, &b, now + 6); CHECK(send(&a, &b, 50, 0, now + 6)); CHECK(send(&b, &a, 50, 0, now + 6));
    // time limits: rekey asked at 120 s (the initiator only), refused and erased at 180 s
    uint64_t t0 = now + 6;
    CHECK(wg_tick(a.st, a.ks, t0 + 119999) == 0 && wg_tick(a.st, a.ks, t0 + 120000) == 1);
    CHECK(wg_tick(b.st, b.ks, t0 + 120000) == 0);
    CHECK(send(&a, &b, 60, 0, t0 + 179999));
    CHECK(wg_encap(a.st, a.ks, pkt, sizeof pkt, pl, 60, 0, t0 + 180000) == E_EXPIRED);
    k = wg_encap(a.st, a.ks, pkt, sizeof pkt, pl, 60, 0, t0 + 179999);
    CHECK(wg_decap(b.st, b.ks, out, sizeof out, pkt, k, t0 + 180000) == E_EXPIRED);
    CHECK((wg_tick(a.st, a.ks, t0 + 180000) & 6) == 6);
    CHECK(a.st[CUR] == NONE && zero(a.ks + 448, 256) && zero(a.st + SLOTS, 8 * 160));
    wg_tick(b.st, b.ks, t0 + 180000); CHECK(zero(b.ks + 448, 256));
    // an unanswered handshake is erased after 90 s
    CHECK(tun_initiate(&a, msg, t0) == 148 && !zero(a.ks + 160, 32));
    CHECK((wg_tick(a.st, a.ks, t0 + 89999) & 8) == 0 && (wg_tick(a.st, a.ks, t0 + 90000) & 8) == 8 && zero(a.ks + 96, 96));
    // message limits: rekey asked at 2^60, refused at 2^64 - 2^13 - 1
    handshake(&a, &b, t0); CHECK(send(&a, &b, 60, 0, t0));
    SLOT(&a, CUR)[3] = (1ull << 60) - 1; CHECK(wg_tick(a.st, a.ks, t0) == 0);
    CHECK(send(&a, &b, 60, 0, t0)); CHECK(wg_tick(a.st, a.ks, t0) == 1);
    SLOT(&a, CUR)[3] = 0xFFFFFFFFFFFFDFFEull; CHECK(send(&a, &b, 60, 0, t0));
    CHECK(wg_encap(a.st, a.ks, pkt, sizeof pkt, pl, 60, 0, t0) == E_EXPIRED);
    // forging the forbidden counter on the wire is refused before any decryption
    CHECK(send(&b, &a, 60, 0, t0));
    k = wg_encap(b.st, b.ks, pkt, sizeof pkt, pl, 60, 0, t0);
    memset(pkt + 8, 0xFF, 8); CHECK(wg_decap(a.st, a.ks, out, sizeof out, pkt, k, t0) == E_REPLAY);
    // cookies: expiry on both sides
    uint8_t sec[32], nonce[24], src[18], ck[64]; rnd_bytes(sec, 32); rnd_bytes(nonce, 24); rnd_bytes(src, 18);
    CHECK(tun_initiate(&a, msg, t0) == 148);
    CHECK(wg_under_load(b.st, b.ks, ck, 64, msg, 148, src, 18, nonce, t0) == E_STATE);      // no secret yet
    CHECK(wg_cookie_secret(b.st, b.ks, sec, t0) == 0);
    CHECK(wg_under_load(b.st, b.ks, ck, 64, msg, 148, src, 18, nonce, t0 + 120000) == E_EXPIRED);
    CHECK(wg_under_load(b.st, b.ks, ck, 64, msg, 148, src, 18, nonce, t0) == 64);
    ck[4] ^= 1; CHECK(wg_consume_cookie(a.st, a.ks, ck, 64, t0) == E_INDEX); ck[4] ^= 1;
    CHECK(wg_consume_cookie(a.st, a.ks, ck, 64, t0) == 0);
    CHECK(wg_consume_cookie(a.st, a.ks, ck, 64, t0) == E_STATE);               // one per message sent
    CHECK(tun_initiate(&a, msg, t0 + 119999) == 148 && !zero(msg + 132, 16));
    CHECK(wg_check_macs(b.st, b.ks, msg, 148, src, 18, 1, t0 + 119999) == 0);
    CHECK(wg_check_macs(b.st, b.ks, msg, 148, src, 18, 1, t0 + 120000) == E_MAC2);             // secret too old
    CHECK(tun_initiate(&a, msg, t0 + 120000) == 148 && zero(msg + 132, 16));   // cookie too old
    wg_tick(a.st, a.ks, t0 + 120000); CHECK(zero(a.ks + 384, 16));
    // the peer check: an initiation from another key
    Tun c; tun_keys(&c); CHECK(tun_init(&c, b.pk, NULL) == 0);
    CHECK(tun_initiate(&c, msg, t0) == 148);
    uint8_t who[32]; CHECK(wg_initiation_static(b.st, b.ks, who, msg, 148) == 0 && !memcmp(who, c.pk, 32));
    was = b;
    CHECK(wg_consume_initiation(b.st, b.ks, msg, 148, t0) == E_PEER);
    CHECK(!memcmp(was.st, b.st, sizeof b.st) && !memcmp(was.ks, b.ks, sizeof b.ks));
    // buffers too small, indexes in use or out of range
    CHECK(wg_initiate(a.st, a.ks, msg, 147, e, 1, ts, t0) == E_ARG);
    tai_bytes(ts, 1000000); CHECK(wg_initiate(a.st, a.ks, msg, 148, e, 1ull << 32, ts, t0) == E_ARG);
    CHECK(wg_initiate(a.st, a.ks, msg, 148, e, SLOT(&a, CUR)[1], ts, t0) == E_ARG);
    CHECK(wg_encap(b.st, b.ks, pkt, 91, pl, 60, 0, t0) == E_ARG);
    CHECK(wg_encap(b.st, b.ks, pkt, sizeof pkt, pl, 65536, 0, t0) == E_ARG);
    // padding and IP length handling over every size, against the reference
    handshake(&a, &b, t0); CHECK(send(&a, &b, 0, 0, t0));
    for (size_t n = 0; n < 1600; n++) {
      size_t mtu = r % 3 == 0 ? 0 : r % 3 == 1 ? 1420 : 1280 + rnd() % 300;
      rnd_bytes(pl, n); if (n) pl[0] = 0x45; if (n >= 20) { pl[2] = n >> 8; pl[3] = n; }
      k = wg_encap(a.st, a.ks, pkt, sizeof pkt, pl, n, mtu, t0);
      CHECK(k == padded(n, mtu) + 32);
      memset(out, 0xAA, n + 32);
      uint64_t m = wg_decap(b.st, b.ks, out, sizeof out, pkt, k, t0);
      CHECK(m == (n == 0 ? 0 : n < 20 ? E_IP : n));
      CHECK(!memcmp(out, pl, n) && zero(out + n, padded(n, mtu) - n));
    }
    // wipe
    wg_wipe(a.st, a.ks); CHECK(zero(a.ks, 704) && zero(a.st, 2048));
    CHECK(wg_tick(a.st, a.ks, t0) == E_STATE && wg_encap(a.st, a.ks, pkt, 100, pl, 0, 0, t0) == E_STATE);
  }
  // the replay window against a reference: a set of accepted counters and the top
  for (int mode = 0; mode < 6; mode++) {
    enum { SPAN = 1 << 22 };
    static uint8_t seen[SPAN]; memset(seen, 0, SPAN);
    uint64_t w[34] = {0}, top = 0, base = mode == 5 ? 0xFFFFFFFFFFFFDFFFull - SPAN : 0;
    bool any = false;
    for (int i = 0; i < 300000; i++) {
      uint64_t c, jump = mode == 0 ? 1 : mode == 1 ? rnd() % 130 : mode == 2 ? rnd() % 4000 : mode == 3 ? (rnd() % 64) * 64 : rnd() % 20;
      if (rnd() % 3) c = top + jump; else { uint64_t back = rnd() % 2200; c = back > top ? 0 : top - back; }
      if (c >= SPAN - 1) break;
      bool expect = !seen[c] && (c >= top || top - c <= 1984);
      if (base + c >= 0xFFFFFFFFFFFFDFFFull) expect = false;
      // the window's own origin is counter 0: with base > 0 the first counter jumps ahead
      if (!any && base) { c = 0; expect = true; }
      bool fresh = wg_replay_fresh(w, base + c), got = wg_replay_accept(w, base + c);
      CHECK(fresh == expect && got == expect);
      if (expect) { seen[c] = 1; if (c > top || !any) top = c; any = true; }
    }
    if (mode == 5) { for (uint64_t c = 0xFFFFFFFFFFFFDFF0ull; c != 0; c++) CHECK(wg_replay_accept(w, c) == (c < 0xFFFFFFFFFFFFDFFFull)); }
  }
  printf("engine: %ld checks, %ld failed\n", total, fails);
  return fails != 0;
}
