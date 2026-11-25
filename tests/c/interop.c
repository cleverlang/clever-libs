// Live interop with Cloudflare's BoringTun 0.7.1 (Rust), in one process, over its public
// Tunn/RateLimiter API: both handshake directions, with and without a pre-shared key,
// transport both ways with byte-for-byte equality, reordering, rekeying, cookies both ways.
//   interop [ROUNDS]
#include "util.h"
#include "wgrust.h"

static uint8_t msg[148], rsp[4096], kal[4096], out[70000], pkt[70000], pl[70000];

// Clever <-> BoringTun, `count` packets each way, sizes 0 and 20..n
static long delivered;
static void traffic(Tun *c, Bt *b, int count, uint64_t now) {
  uint64_t n;
  for (int i = 0; i < count; i++) {
    int v = rnd() & 1 ? 4 : 6;
    size_t len = i == 0 ? 0 : (v == 4 ? 20 : 40) + rnd() % (i % 8 == 0 ? 16384 : 1500);
    if (len) ip_packet(pl, len, v);
    uint64_t mtu = rnd() & 1 ? 1420 : 0;
    uint64_t k = wg_encap(c->st, c->ks, pkt, sizeof pkt, pl, len, mtu, now);
    CHECK(k < WG_ERR && k >= len + 32 && k <= len + 47);
    int kind = bt_decap(b, pkt, k, out, sizeof out, &n);
    CHECK(kind == (len ? v : 0) && n == len && memcmp(out, pl, len) == 0);
    delivered++;
    // replaying it is refused by BoringTun
    CHECK(bt_decap(b, pkt, k, out, sizeof out, &n) == -1);
    v = rnd() & 1 ? 4 : 6;
    len = i == 1 ? 0 : (v == 4 ? 20 : 40) + rnd() % (i % 8 == 0 ? 16384 : 1500);
    if (len) ip_packet(pl, len, v);
    CHECK(bt_encap(b, pl, len, pkt, sizeof pkt, &n) == 1 && n == len + 32);
    k = wg_decap(c->st, c->ks, out, sizeof out, pkt, n, now);
    CHECK(k == len && memcmp(out, pl, len) == 0);
    delivered++;
    CHECK(wg_decap(c->st, c->ks, out, sizeof out, pkt, n, now) == E_REPLAY);
  }
}

// reordered bursts both ways within both windows; each packet accepted once
static void reorder(Tun *c, Bt *b, uint64_t now) {
  enum { N = 200 };
  static uint8_t p[N][160]; static uint64_t l[N]; static uint8_t body[N][100];
  int perm[N];
  for (int dir = 0; dir < 2; dir++) {
    uint64_t n;
    for (int i = 0; i < N; i++) {
      perm[i] = i; ip_packet(body[i], 100, 4);
      if (dir) l[i] = wg_encap(c->st, c->ks, p[i], 160, body[i], 100, 0, now);
      else CHECK(bt_encap(b, body[i], 100, p[i], 160, &l[i]) == 1);
    }
    for (int i = N - 1; i > 0; i--) { int j = rnd() % (i + 1), t = perm[i]; perm[i] = perm[j]; perm[j] = t; }
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < N; i++) {
      int k = perm[i];
      if (dir) {
        int kind = bt_decap(b, p[k], l[k], out, sizeof out, &n);
        CHECK(pass ? kind == -1 : kind == 4 && n == 100 && !memcmp(out, body[k], 100));
      } else {
        uint64_t r = wg_decap(c->st, c->ks, out, sizeof out, p[k], l[k], now);
        CHECK(pass ? r == E_REPLAY : r == 100 && !memcmp(out, body[k], 100));
      }
      if (!pass) delivered++;
    }
  }
}

static void clever_initiates(Tun *c, Bt *b, uint64_t now) {
  uint64_t n, m;
  CHECK(tun_initiate(c, msg, now) == 148);
  CHECK(bt_decap(b, msg, 148, rsp, sizeof rsp, &n) == 1 && n == 92);
  // a tampered response is refused and changes nothing
  uint8_t bad[92]; memcpy(bad, rsp, 92); bad[12 + rnd() % 48] ^= 1 << (rnd() & 7);
  CHECK(wg_consume_response(c->st, c->ks, bad, 92, now) >= WG_ERR);
  CHECK(wg_consume_response(c->st, c->ks, rsp, 92, now) == 0);
  m = wg_encap(c->st, c->ks, kal, sizeof kal, NULL, 0, 0, now);      // confirms the session
  CHECK(m == 32 && bt_decap(b, kal, 32, out, sizeof out, &n) == 0);
}

static void boringtun_initiates(Tun *c, Bt *b, uint64_t now) {
  uint64_t n;
  CHECK(bt_initiate(b, msg, sizeof msg, &n) == 1 && n == 148);
  uint8_t bad[148]; memcpy(bad, msg, 148); bad[rnd() % 132] ^= 1 << (rnd() & 7);
  CHECK(wg_consume_initiation(c->st, c->ks, bad, 148, now) >= WG_ERR);
  uint8_t who[32], bpk[32];
  CHECK(wg_initiation_static(c->st, c->ks, who, msg, 148) == 0);
  for (int i = 0; i < 4; i++) memcpy(bpk + 8 * i, &c->st[13 + i], 8);
  CHECK(memcmp(who, bpk, 32) == 0);
  CHECK(wg_consume_initiation(c->st, c->ks, msg, 148, now) == 0);
  CHECK(wg_consume_initiation(c->st, c->ks, msg, 148, now) == E_TIMESTAMP);   // replayed
  CHECK(tun_respond(c, rsp, now) == 92);
  CHECK(bt_decap(b, rsp, 92, kal, sizeof kal, &n) == 1 && n == 32);           // its keepalive
  CHECK(wg_decap(c->st, c->ks, out, sizeof out, kal, n, now) == 0);
}

int main(int argc, char **argv) {
  int rounds = argc > 1 ? atoi(argv[1]) : 40;
  rng_s = 0x9E3779B97F4A7C15ull;
  for (int r = 0; r < rounds; r++) {
    Tun c; uint8_t bsk[32], bpk[32], psk[32], x[32];
    tun_keys(&c); rnd_bytes(bsk, 32); rnd_bytes(psk, 32); bt_public(bpk, bsk);
    wg_public_key(x, bsk);
    CHECK(memcmp(x, bpk, 32) == 0);                  // the comb agrees with x25519-dalek
    const uint8_t *k = r & 1 ? psk : NULL;
    uint64_t now = 1000 + r;
    Bt *b = bt_new(bsk, c.pk, k, (uint32_t)rnd() >> 8, UINT64_MAX);
    CHECK(tun_init(&c, bpk, k) == 0);
    if (r & 2) boringtun_initiates(&c, b, now); else clever_initiates(&c, b, now);
    traffic(&c, b, 12, now);
    reorder(&c, b, now);
    // rekey in the other direction, then again, on the same tunnel
    if (r & 2) clever_initiates(&c, b, now); else boringtun_initiates(&c, b, now);
    traffic(&c, b, 6, now);
    clever_initiates(&c, b, now);
    boringtun_initiates(&c, b, now);
    traffic(&c, b, 6, now);
    bt_free(b);
    // a wrong pre-shared key: the handshake fails at the initiator
    b = bt_new(bsk, c.pk, psk, 7, UINT64_MAX);
    uint64_t n;
    if (!k) {
      CHECK(tun_initiate(&c, msg, now) == 148);
      CHECK(bt_decap(b, msg, 148, rsp, sizeof rsp, &n) == 1);
      CHECK(wg_consume_response(c.st, c.ks, rsp, 92, now) == E_AUTH);
    }
    bt_free(b);
    // cookies: BoringTun under load answers Clever with one, then accepts mac2
    b = bt_new(bsk, c.pk, k, 9, 0);
    CHECK(tun_init(&c, bpk, k) == 0);
    CHECK(tun_initiate(&c, msg, now) == 148);
    CHECK(bt_decap(b, msg, 148, rsp, sizeof rsp, &n) == 1 && n == 64 && wg_kind(rsp, 64) == 3);
    rsp[40] ^= 1;
    CHECK(wg_consume_cookie(c.st, c.ks, rsp, 64, now) == E_AUTH);
    rsp[40] ^= 1;
    CHECK(wg_consume_cookie(c.st, c.ks, rsp, 64, now) == 0);
    CHECK(tun_initiate(&c, msg, now) == 148);
    CHECK(bt_decap(b, msg, 148, rsp, sizeof rsp, &n) == 1 && n == 92);
    CHECK(wg_consume_response(c.st, c.ks, rsp, 92, now) == 0);
    bt_free(b);
    // and Clever under load answers BoringTun with one, then accepts its mac2
    b = bt_new(bsk, c.pk, k, 11, UINT64_MAX);
    CHECK(tun_init(&c, bpk, k) == 0);
    uint8_t sec[32], nonce[24], src[6], ck[64];
    rnd_bytes(sec, 32); rnd_bytes(nonce, 24); rnd_bytes(src, 6);
    CHECK(wg_cookie_secret(c.st, c.ks, sec, now) == 0);
    CHECK(bt_initiate(b, msg, sizeof msg, &n) == 1);
    CHECK(wg_check_macs(c.st, c.ks, msg, 148, src, 6, 0, now) == 0);
    CHECK(wg_check_macs(c.st, c.ks, msg, 148, src, 6, 1, now) == E_MAC2);
    CHECK(wg_cookie_reply(c.st, c.ks, ck, 64, msg, 148, src, 6, nonce, now) == 64);
    CHECK(bt_decap(b, ck, 64, out, sizeof out, &n) == 0);
    CHECK(bt_initiate(b, msg, sizeof msg, &n) == 1);
    CHECK(wg_check_macs(c.st, c.ks, msg, 148, src, 6, 1, now) == 0);
    src[0] ^= 1;
    CHECK(wg_check_macs(c.st, c.ks, msg, 148, src, 6, 1, now) == E_MAC2);      // another address
    CHECK(wg_consume_initiation(c.st, c.ks, msg, 148, now) == 0);
    CHECK(tun_respond(&c, rsp, now) == 92);
    CHECK(bt_decap(b, rsp, 92, kal, sizeof kal, &n) == 1);
    CHECK(wg_decap(c.st, c.ks, out, sizeof out, kal, n, now) == 0);
    bt_free(b);
  }
  // the replay decisions, against BoringTun's validator on the counters both windows cover
  enum { N = 200000 };
  uint64_t *cs = malloc(8 * N); uint8_t *va = malloc(N);
  uint64_t top = 0;
  for (int i = 0; i < N; i++) {
    uint64_t r = rnd() % 10;
    if (r < 5) top += 1 + (r == 0 ? rnd() % 700 : 0);
    cs[i] = r < 5 ? top : top - (top > 1000 ? rnd() % 1000 : top ? rnd() % top : 0);
  }
  bt_replay_verdicts(cs, N, va);
  uint64_t w[34] = {0};
  for (int i = 0; i < N; i++) CHECK(wg_replay_accept(w, cs[i]) == va[i]);
  printf("interop with BoringTun 0.7.1: %d rounds, %ld packets byte for byte, %ld checks, %ld failed\n", rounds, delivered, total, fails);
  return fails != 0;
}
