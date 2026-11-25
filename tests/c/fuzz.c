// Adversarial packets: mutated, truncated, extended, spliced, replayed and random messages
// of every kind against live tunnels, and every export on arbitrary (random) state. Each
// rejected message must leave st and ks exactly as they were; nothing that is not a genuine
// message may be accepted; every buffer is an exact-size heap block (ASan sees any overrun).
//   fuzz -n CASES -s SEED [-d FILE]     (-d: dump the cases for the wasm replay)
#include "util.h"

static FILE *dump;
static long kinds[16], rejected, accepted, forged, index_only;

static uint8_t *dup_exact(const uint8_t *p, size_t n) { uint8_t *b = malloc(n ? n : 1); if (n) memcpy(b, p, n); return b; }

// applies one random mutation; returns the new length (buffer holds 70000)
static size_t mutate(uint8_t *m, size_t n, const uint8_t *other, size_t on) {
  switch (rnd() % 11) {
    case 0: if (n) m[rnd() % n] ^= 1 << (rnd() & 7); return n;
    case 1: for (int i = 1 + rnd() % 8; i-- && n;) m[rnd() % n] = (uint8_t)rnd(); return n;
    case 2: return n ? rnd() % n : 0;                                       // truncate
    case 3: { size_t k = 1 + rnd() % 64; rnd_bytes(m + n, k); return n + k; }   // extend
    case 4: if (n) m[0] = (uint8_t)(rnd() % 6); return n;                     // type
    case 5: if (n > 3) m[1 + rnd() % 3] = (uint8_t)rnd(); return n;           // reserved bytes
    case 6: { size_t k = n < on ? n : on; size_t at = k ? rnd() % k : 0; memcpy(m + at, other + at, k - at); return n; }  // splice
    case 7: if (n > 8) rnd_bytes(m + 4, 4); return n;                        // index
    case 8: if (n > 16) rnd_bytes(m + 8, 8); return n;                       // counter
    case 9: { size_t k = rnd() % 260; rnd_bytes(m, k); if (k > 4 && (rnd() & 1)) { m[0] = 1 + rnd() % 4; m[1] = m[2] = m[3] = 0; } return k; }
    default: if (n >= 48) memset(m + n - 32, (int)(rnd() & 255), 32); return n;   // macs or tag
  }
}

// mac1 as anyone who knows the recipient's public key can make it: the key is public, so an
// attacker's mutation comes with a right mac1
static void remac(uint8_t *m, size_t n, const uint8_t pk[32]) {
  uint8_t b[40], k[32], mac[32];
  if (n != 148 && n != 92) return;
  memcpy(b, "mac1----", 8); memcpy(b + 8, pk, 32);
  wg_blake2s(k, 32, b, 0, b, 40);
  wg_blake2s(mac, 16, k, 32, m, n - 32);
  memcpy(m + n - 32, mac, 16);
}

int main(int argc, char **argv) {
  long cases = 100000;
  for (int i = 1; i + 1 < argc; i += 2) {
    if (!strcmp(argv[i], "-n")) cases = atol(argv[i + 1]);
    if (!strcmp(argv[i], "-s")) rng_s = strtoull(argv[i + 1], NULL, 10) * 0x9E3779B97F4A7C15ull | 1;
    if (!strcmp(argv[i], "-d")) dump = fopen(argv[i + 1], "wb");
  }
  static uint8_t m[80000], other[80000], orig[80000], body[2000], o[80000];
  Tun a, b;
  uint64_t now = 1000000;
  long fresh_at = 0;
  for (long c = 0; c < cases; c++) {
    if (c >= fresh_at) {                                       // a new pair with a session
      uint8_t psk[32]; rnd_bytes(psk, 32);
      tun_keys(&a); tun_keys(&b);
      CHECK(tun_init(&a, b.pk, psk) == 0 && tun_init(&b, a.pk, psk) == 0);
      uint8_t sec[32]; rnd_bytes(sec, 32);
      wg_cookie_secret(b.st, b.ks, sec, now); wg_cookie_secret(a.st, a.ks, sec, now);
      CHECK(tun_initiate(&a, m, now) == 148 && wg_consume_initiation(b.st, b.ks, m, 148, now) == 0);
      CHECK(tun_respond(&b, o, now) == 92 && wg_consume_response(a.st, a.ks, o, 92, now) == 0);
      CHECK(wg_encap(a.st, a.ks, m, 32, body, 0, 0, now) == 32 && wg_decap(b.st, b.ks, o, 0, m, 32, now) == 0);
      fresh_at = c + 200;
    }
    int kind = rnd() % 8;
    kinds[kind]++;
    size_t n = 0; uint8_t src[6] = {1, 2, 3, 4, 5, 6}, nonce[24];
    rnd_bytes(nonce, 24);
    size_t bl = 20 + rnd() % 600; ip_packet(body, bl, 4);
    size_t on = wg_encap(a.st, a.ks, other, sizeof other, body, bl, 0, now);
    Tun ta = a;                                                // the handshake probes use copies of a
    if (kind == 6) {
      // every export on arbitrary state and exact-size buffers: no crash, no overrun
      Tun x; rnd_bytes((uint8_t *)x.st, sizeof x.st); rnd_bytes(x.ks, sizeof x.ks);
      if (rnd() & 1) x.st[0] = 0x31307677635F6C63ull;
      for (int i = 28; i <= 30; i++) if (rnd() & 1) x.st[i] = rnd() % 6;
      for (int s = 0; s < 4; s++) if (rnd() & 1) { x.st[64 + 40 * s] = 1; x.st[68 + 40 * s] = rnd() & 1 ? now : rnd(); }
      x.st[1] = rnd() & 1 ? rnd() % 4 : rnd();
      size_t ln = rnd() & 1 ? rnd() % 200 : (size_t[]){148, 92, 64, 32, 48}[rnd() % 5], lo = rnd() % 260;
      rnd_bytes(m, ln); if (ln >= 4 && (rnd() & 1)) { m[0] = 1 + rnd() % 4; m[1] = m[2] = m[3] = 0; }
      if (ln >= 8 && (rnd() & 1)) { uint32_t i = (uint32_t)x.st[65 + 40 * (rnd() & 3)]; memcpy(m + 4, &i, 4); }
      uint8_t *in = dup_exact(m, ln), *ou = malloc(lo ? lo : 1), e[32], ts[12]; rnd_bytes(e, 32); rnd_bytes(ts, 12); rnd_bytes(ou, lo);
      uint64_t t = rnd() & 1 ? now : rnd(), idx = rnd() & 1 ? (uint32_t)rnd() : rnd(), r = 0, mtu = rnd() & 1 ? rnd() % 2000 : rnd();
      switch (rnd() % 16) {
        case 0: r = wg_initiate(x.st, x.ks, ou, lo, e, idx, ts, t); break;
        case 1: r = wg_consume_initiation(x.st, x.ks, in, ln, t); break;
        case 2: r = wg_respond(x.st, x.ks, ou, lo, e, idx, t); break;
        case 3: r = wg_consume_response(x.st, x.ks, in, ln, t); break;
        case 4: r = wg_consume_cookie(x.st, x.ks, in, ln, t); break;
        case 5: r = wg_under_load(x.st, x.ks, ou, lo, in, ln, src, 6, nonce, t); break;
        case 6: r = wg_check_macs(x.st, x.ks, in, ln, src, 6, rnd() & 1, t); break;
        case 7: r = wg_encap(x.st, x.ks, ou, lo, in, ln, mtu, t); break;
        case 8: r = wg_decap(x.st, x.ks, ou, lo, in, ln, t); break;
        case 9: r = wg_decap_raw(x.st, x.ks, ou, lo, in, ln, t); break;
        case 10: r = wg_tick(x.st, x.ks, t); break;
        case 11: r = wg_initiation_static(x.st, x.ks, e, in, ln); break;
        case 12: wg_kind(in, ln); wg_receiver(in, ln); break;
        case 13: wg_replay_accept(x.st, rnd()); wg_replay_fresh(x.st, rnd()); break;
        case 14: wg_blake2s(e, rnd() % 40, in, ln, ou, lo); wg_hmac(e, x.ks, in, ln); break;
        default: { uint8_t tag[16]; wg_aead_open(ou, lo, in, x.ks, nonce, src, 6, ou, 0); wg_aead_seal(ou, lo, tag, x.ks, nonce, in, ln, m, lo); wg_poly1305(tag, x.ks, in, ln); } break;
      }
      (void)r;
      free(in); free(ou);
      total++;
      continue;
    }
    // a genuine message of the kind, then a mutation of it
    Tun *to = &b; uint64_t r; bool genuine;
    Tun peer;
    if (kind == 0 || kind == 5) { n = tun_initiate(&ta, m, now); a.tai = ta.tai; }
    else if (kind == 1) {
      tun_initiate(&ta, m, now); a.tai = ta.tai;
      Tun tb = b; CHECK(wg_consume_initiation(tb.st, tb.ks, m, 148, now) == 0);
      n = tun_respond(&tb, m, now); peer = ta; to = &peer;
    } else if (kind == 2) {
      tun_initiate(&ta, m, now); a.tai = ta.tai;
      n = wg_under_load(b.st, b.ks, o, 64, m, 148, src, 6, nonce, now); memcpy(m, o, 64); peer = ta; to = &peer;
      CHECK(n == 64);
    } else n = wg_encap(a.st, a.ks, m, sizeof m, body, bl, rnd() & 1 ? 1420 : 0, now);
    CHECK(n < WG_ERR);
    memcpy(orig, m, n);
    size_t k = n;
    int muts = kind == 7 ? 0 : 1 + rnd() % 3;
    for (int i = 0; i < muts; i++) k = mutate(m, k, other, on);
    genuine = k == n && memcmp(m, orig, n) == 0;
    // mac2 is not checked without load: a change there alone is not a forgery
    if ((kind == 0 || kind == 1 || kind == 5) && rnd() % 4) remac(m, k, kind == 1 ? a.pk : b.pk);
    genuine = k == n && memcmp(m, orig, n) == 0;
    bool only_mac2 = k == n && (kind == 0 || kind == 1 || kind == 5) && memcmp(m, orig, n - 16) == 0;
    uint8_t *in = dup_exact(m, k);
    size_t lo = k >= 32 ? k - 32 : 0; uint8_t *ou = malloc(lo ? lo : 1);
    Tun before = *to;
    if (kind == 0 || kind == 5) r = kind == 5 ? wg_check_macs(to->st, to->ks, in, k, src, 6, 1, now) : wg_consume_initiation(to->st, to->ks, in, k, now);
    else if (kind == 1) r = wg_consume_response(to->st, to->ks, in, k, now);
    else if (kind == 2) r = wg_consume_cookie(to->st, to->ks, in, k, now);
    else r = wg_decap(to->st, to->ks, ou, lo, in, k, now);
    Tun after = *to;
    total++;
    // a splice of the previous genuine packet is genuine too (kind 3, 4: other was never sent)
    bool other_whole = (kind == 3 || kind == 4) && k == on && memcmp(m, other, on) == 0;
    if (r < WG_ERR) {
      accepted++;
      bool ok = genuine || only_mac2 || other_whole;
      if (kind == 5) ok = false;                                // no valid mac2 was ever sent here
      // bytes 4..8 of a handshake message, the sender index, are covered by mac1 alone (the
      // whitepaper's transcript hash does not include them), and anyone can make a mac1: a
      // change there, and in the macs, is all that may differ in an accepted message
      if (!ok && k == n && (kind == 0 || kind == 1) && !memcmp(m, orig, 4) && !memcmp(m + 8, orig + 8, n - 8 - 32)) {
        uint8_t right[148]; memcpy(right, m, n); remac(right, n, kind == 1 ? a.pk : b.pk);
        ok = !memcmp(m + n - 32, right + n - 32, 16);           // and mac1 must be right
        index_only += ok;
      }
      if (!ok) { forged++; fails++; if (forged < 20) printf("FORGERY kind %d seed case %ld\n", kind, c); }
      if (kind >= 3 && kind != 5) { CHECK(r == bl && memcmp(ou, body, bl) == 0);
        // the same packet again is a replay
        CHECK(wg_decap(to->st, to->ks, ou, lo, in, k, now) == E_REPLAY); }
      if (kind == 0) CHECK(wg_consume_initiation(to->st, to->ks, in, k, now) == E_TIMESTAMP);
    } else {
      rejected++;
      if (memcmp(before.st, to->st, sizeof before.st) || memcmp(before.ks, to->ks, sizeof before.ks)) { fails++; printf("STATE CHANGED kind %d case %ld result %llx\n", kind, c, (unsigned long long)r); }
      if (genuine && kind != 5) { fails++; printf("GENUINE REFUSED kind %d case %ld result %llx\n", kind, c, (unsigned long long)r); }
      if (r == E_AUTH && kind >= 3 && kind != 5) for (size_t i = 0; i < lo; i++) if (ou[i]) { fails++; printf("PLAINTEXT LEFT case %ld\n", c); break; }
    }
    if (dump && k < 4096) {     // before state, message, expected result, for tests/wasm/wasm.mjs
      uint32_t h[3] = {(uint32_t)(kind == 0 ? 0 : kind == 1 ? 1 : kind == 2 ? 2 : kind == 5 ? 5 : 3), (uint32_t)k, (uint32_t)lo};
      fwrite(h, 4, 3, dump); fwrite(&now, 8, 1, dump); fwrite(&r, 8, 1, dump);
      fwrite(before.st, 2048, 1, dump); fwrite(before.ks, 704, 1, dump); fwrite(in, 1, k, dump);
      fwrite(after.st, 2048, 1, dump); fwrite(after.ks, 704, 1, dump);
    }
    free(in); free(ou);
    if (kind == 0 && r < WG_ERR) b = before;                    // keep the tunnel as it was
  }
  if (dump) fclose(dump);
  printf("fuzz: %ld cases (", cases);
  for (int i = 0; i < 8; i++) printf("%s%ld", i ? "/" : "", kinds[i]);
  printf(" by kind), %ld rejected, %ld accepted (%ld with only the unauthenticated sender index changed), %ld forgeries, %ld checks, %ld failed\n", rejected, accepted, index_only, forged, total, fails);
  return fails != 0;
}
