// RFC 9001 Appendix A, every value, byte for byte (tests/vectors/rfc9001.txt, extracted from
// the RFC's text), then random inputs against OpenSSL's libcrypto: HKDF, AES-128-GCM,
// ChaCha20-Poly1305, both header protection masks.
#include "util.h"
#include <openssl/evp.h>
#include <openssl/hmac.h>

static const char *F;
#define V(n) vec(F, n)
static int eq(const void *a, Hex h) { return !memcmp(a, h.p, h.n); }

static void ossl_label(uint8_t *out, size_t n, const uint8_t *secret, const char *label) {
  uint8_t info[64], d[32]; unsigned dl;
  size_t l = strlen(label);
  info[0] = 0; info[1] = (uint8_t)n; info[2] = (uint8_t)(6 + l);
  memcpy(info + 3, "tls13 ", 6); memcpy(info + 9, label, l);
  info[9 + l] = 0; info[10 + l] = 1;
  HMAC(EVP_sha256(), secret, 32, info, 11 + l, d, &dl);
  memcpy(out, d, n);
}
static size_t ossl_seal(int alg, uint8_t *out, const uint8_t *key, const uint8_t *nonce, const uint8_t *aad, size_t an, const uint8_t *pt, size_t pn) {
  EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new(); int l = 0, l2 = 0;
  EVP_EncryptInit_ex(c, alg == AES ? EVP_aes_128_gcm() : EVP_chacha20_poly1305(), 0, key, nonce);
  if (an) EVP_EncryptUpdate(c, 0, &l, aad, (int)an);
  l = 0;
  if (pn) EVP_EncryptUpdate(c, out, &l, pt, (int)pn);
  EVP_EncryptFinal_ex(c, out + l, &l2);
  EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_AEAD_GET_TAG, 16, out + pn);
  EVP_CIPHER_CTX_free(c);
  return pn + 16;
}
static void ossl_mask(int alg, uint8_t mask[5], const uint8_t *hp, const uint8_t *sample) {
  EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new(); int l; uint8_t o[32], z[5] = {0};
  if (alg == AES) { EVP_EncryptInit_ex(c, EVP_aes_128_ecb(), 0, hp, 0); EVP_EncryptUpdate(c, o, &l, sample, 16); }
  else { EVP_EncryptInit_ex(c, EVP_chacha20(), 0, hp, sample); EVP_EncryptUpdate(c, o, &l, z, 5); }
  memcpy(mask, o, 5);
  EVP_CIPHER_CTX_free(c);
}
// the reference packet: key material from the secret, sealed and masked by OpenSSL
static size_t ossl_protect(int alg, uint8_t *out, const uint8_t *secret, const uint8_t *hdr, size_t h, uint64_t pn, const uint8_t *pl, size_t p) {
  uint8_t key[32], iv[12], hp[32], mask[5];
  size_t kl = alg == AES ? 16 : 32;
  ossl_label(key, kl, secret, "quic key"); ossl_label(iv, 12, secret, "quic iv"); ossl_label(hp, kl, secret, "quic hp");
  for (int i = 0; i < 8; i++) iv[11 - i] ^= (uint8_t)(pn >> (8 * i));
  memcpy(out, hdr, h);
  ossl_seal(alg, out + h, key, iv, hdr, h, pl, p);
  size_t n = (hdr[0] & 3) + 1;
  ossl_mask(alg, mask, hp, out + h - n + 4);
  out[0] ^= mask[0] & (hdr[0] & 0x80 ? 0x0f : 0x1f);
  for (size_t i = 0; i < n; i++) out[h - n + i] ^= mask[1 + i];
  return h + p + 16;
}

int main(int argc, char **argv) {
  F = argv[1];
  static uint64_t ks[KS], ks2[KS];
  static uint8_t buf[70000], out[70000], ref[70000], pl[70000];
  uint64_t h[12], res[4];
  uint8_t cs[32], ss[32];
  // A.1
  Hex dcid = V("dcid");
  CHECK(quic_initial_secrets(cs, ss, dcid.p, dcid.n) == 0);
  CHECK(eq(cs, V("client_secret"))); CHECK(eq(ss, V("server_secret")));
  const char *who[] = {"client", "server"};
  for (int w = 0; w < 2; w++) {
    char nm[32]; uint8_t o[32];
    const uint8_t *s = w ? ss : cs;
    snprintf(nm, 32, "%s_key", who[w]); ossl_label(o, 16, s, "quic key"); CHECK(eq(o, V(nm)));   // the reference itself
    snprintf(nm, 32, "%s_hp", who[w]); ossl_label(o, 16, s, "quic hp"); CHECK(eq(o, V(nm)));
    CHECK(quic_keys_install(ks, AES, s) == 0);
    snprintf(nm, 32, "%s_iv", who[w]); CHECK(eq(&ks[384], V(nm)));
  }
  // A.2, A.3: our header, our protection, our parse, our unprotection
  for (int w = 0; w < 2; w++) {
    Hex fr = V(w ? "server_frames" : "client_frames"), hd = V(w ? "server_header" : "client_header"), pk = V(w ? "server_packet" : "client_packet");
    size_t p = w ? fr.n : 1162;
    memset(pl, 0, p); memcpy(pl, fr.p, fr.n);
    uint64_t pn = w ? 1 : 2, pnl = w ? 2 : 4;
    uint8_t hdr[64];
    uint64_t hl = w ? quic_long_header(hdr, 64, 0, 0, 0, dcid.p, 0, 0, 0, p, pn, pnl, 2) : quic_long_header(hdr, 64, 0, dcid.p, dcid.n, 0, 0, 0, 0, p, pn, pnl, 2);
    if (w) { Hex x = hex_of("f067a5502a4262b5"); hl = quic_long_header(hdr, 64, 0, 0, 0, x.p, 8, 0, 0, p, pn, pnl, 2); }
    CHECK(hl == hd.n && eq(hdr, hd));
    CHECK(quic_keys_install(ks, AES, w ? ss : cs) == 0);
    uint64_t r = quic_protect(ks, AES, out, sizeof out, hdr, hl, pn, pl, p);
    CHECK(r == pk.n); CHECK(eq(out, pk));
    memcpy(buf, pk.p, pk.n);
    CHECK(quic_header_parse(buf, pk.n, 0, h) == 0);
    CHECK(h[0] == 0 && h[1] == 1 && h[10] == pk.n && h[8] == hl - pnl);
    CHECK(h[3] == (w ? 0 : 8) && h[5] == (w ? 8 : 0) && h[7] == 0);
    uint64_t q = quic_unprotect(ks, AES, out, sizeof out, buf, pk.n, h[8], NO_PN, res);
    CHECK(q == p && !memcmp(out, pl, p)); CHECK(res[0] == pn && res[1] == pnl && res[3] == hl);
    CHECK(!memcmp(buf, hdr, hl));
  }
  // A.4
  Hex rt = V("retry_packet");
  uint8_t tag[16];
  CHECK(quic_header_parse(rt.p, rt.n, 0, h) == 0 && h[0] == 3 && h[7] == 5 && !memcmp(rt.p + h[6], "token", 5));
  CHECK(quic_retry_tag(tag, dcid.p, dcid.n, rt.p, rt.n - 16) == 0); CHECK(!memcmp(tag, rt.p + rt.n - 16, 16));
  { Hex sc = hex_of("f067a5502a4262b5");
    CHECK(quic_retry(out, sizeof out, dcid.p, dcid.n, 0, 0, sc.p, sc.n, (uint8_t *)"token", 5, 15) == rt.n && eq(out, rt));
    CHECK(quic_retry(out, rt.n - 1, dcid.p, dcid.n, 0, 0, sc.p, sc.n, (uint8_t *)"token", 5, 15) == E_SPACE);
    CHECK(quic_retry_check(dcid.p, dcid.n, rt.p, rt.n) == 0);
    for (size_t k = 0; k < rt.n; k++) { memcpy(buf, rt.p, rt.n); buf[k] ^= 1; CHECK(quic_retry_check(dcid.p, dcid.n, buf, rt.n) == E_AUTH); }
    CHECK(quic_retry_check(dcid.p, dcid.n - 1, rt.p, rt.n) == E_AUTH); }
  // A.5
  Hex sec = V("chacha_secret"), ch = V("chacha_header"), cp = V("chacha_packet");
  CHECK(quic_keys_install(ks, CHACHA, sec.p) == 0);
  CHECK(eq(&ks[384], V("chacha_iv"))); CHECK(eq(&ks[386], V("chacha_key"))); CHECK(eq(&ks[390], V("chacha_hp")));
  uint8_t hdr[64];
  CHECK(quic_short_header(hdr, 64, 0, 0, 0, 0, 654360564, 3) == 4 && eq(hdr, ch));
  CHECK(quic_protect(ks, CHACHA, out, sizeof out, hdr, 4, 654360564, (uint8_t *)"\x01", 1) == cp.n && eq(out, cp));
  memcpy(buf, cp.p, cp.n);
  CHECK(quic_header_parse(buf, cp.n, 0, h) == 0 && h[0] == 5 && h[8] == 1);
  CHECK(quic_unprotect(ks, CHACHA, out, sizeof out, buf, cp.n, 1, 654360563, res) == 1 && out[0] == 1 && res[0] == 654360564);
  CHECK(quic_keys_update(ks, CHACHA) == 0); CHECK(eq(&ks[394], V("chacha_ku"))); CHECK(eq(&ks[390], V("chacha_hp")));
  // RFC 9000 A.3's example
  CHECK(quic_pn_decode(0xa82f30ea, 0x9b32, 2) == 0xa82f9b32);
  // RFC 9000 A.2's examples
  CHECK(quic_pn_len(0xac5c02, 0xabe8b3) == 2); CHECK(quic_pn_len(0xace8fe, 0xabe8b3) == 3);
  long nv = total;
  printf("   RFC 9001 Appendix A, RFC 9000 A.2 and A.3: %ld checks, %ld failures\n", nv, fails);
  // random packets against OpenSSL
  int rounds = argc > 2 ? atoi(argv[2]) : 4000;
  for (int i = 0; i < rounds; i++) {
    int alg = 1 + (int)below(2);
    uint8_t s[32];
    rnd_bytes(s, 32);
    quic_keys_install(ks, alg, s);
    uint64_t pn = rnd() >> (2 + below(62));
    size_t p = i < 700 ? (size_t)i : i % 50 == 0 ? below(65000) : below(3000), n = 1 + below(4);
    if (p + n < 4) p = 4;
    rnd_bytes(pl, p);
    uint8_t hd[128], cid[20];
    rnd_bytes(cid, 20);
    size_t cl = below(21);
    uint64_t hl;
    if (below(2)) hl = quic_short_header(hd, sizeof hd, cid, cl, below(2), below(2), pn, n);
    else hl = quic_long_header(hd, sizeof hd, 1 + below(2), cid, cl, cid, below(21), 0, 0, p, pn, n, 0);
    CHECK(!ISERR(hl));
    size_t rl = ossl_protect(alg, ref, s, hd, hl, pn, pl, p);
    memset(out, 0xEE, rl + 8);
    uint64_t r = quic_protect(ks, alg, out, rl, hd, hl, pn, pl, p);
    CHECK(r == rl && !memcmp(out, ref, rl)); CHECK(out[rl] == 0xEE);
    CHECK(quic_protect(ks, alg, out, rl - 1, hd, hl, pn, pl, p) == E_SPACE);
    memcpy(buf, ref, rl);
    CHECK(quic_header_parse(buf, rl, cl, h) == 0 && h[10] == rl);
    uint64_t q = quic_unprotect(ks, alg, out, p, buf, rl, h[8], pn ? pn - 1 : NO_PN, res);
    CHECK(q == p && !memcmp(out, pl, p) && res[0] == pn && res[3] == hl);
    // one flipped bit: refused, the packet as it was, no plaintext left
    memcpy(buf, ref, rl);
    size_t at = below(rl); buf[at] ^= (uint8_t)(1 << below(8));
    memcpy(ks2, buf, 64);
    uint8_t *save = malloc(rl); memcpy(save, buf, rl);
    if (quic_header_parse(buf, rl, cl, h) == 0 && h[10] == rl) {
      uint64_t e = quic_unprotect(ks, alg, out, sizeof out, buf, rl, h[8], pn ? pn - 1 : NO_PN, res);
      CHECK(ISERR(e)); CHECK(!memcmp(save, buf, rl));
      if (e == E_AUTH) { size_t z = 0; for (size_t k = 0; k < rl - h[8] - 20; k++) z += out[k] != 0; CHECK(z == 0); }
    }
    free(save);
    // a key update
    uint8_t s2[32];
    quic_keys_update(ks, alg); ossl_label(s2, 32, s, "quic ku");
    uint8_t k2[32]; ossl_label(k2, 12, s2, "quic iv"); CHECK(!memcmp(&ks[384], k2, 12)); CHECK(!memcmp(&ks[394], s2, 32));
  }
  printf("   against OpenSSL: %ld checks\n", total - nv);
  return done("vectors");
}
