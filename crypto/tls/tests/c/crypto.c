/* The primitives under the record layer and the handshake, against published vectors
 * and against OpenSSL 4.1.0's libcrypto (the reference; nothing expected comes from the
 * code under test):
 *
 *   ChaCha20-Poly1305 (aead.clvr)    RFC 8439 §2.8.2; EVP at every length 0..1100 and at
 *                                   record sizes; every one-bit tag or ciphertext flip
 *                                   on short messages, and a random one on longer ones, is
 *                                   rejected with the output cleared
 *   inner plaintext scan (record)   a model, on random contents and padding
 *   X25519 public keys (edbase.clvr) RFC 7748 §6.1; crypto's ladder on random keys
 *   Ed25519 signing (sign.clvr)      RFC 8032 §7.1 tests 1-3; EVP signatures of random
 *                                   keys and messages are byte-identical
 *   Ed25519 verification            the same signatures accepted, every flipped one
 *                                   rejected
 *   ECDSA P-256 verification        EVP signatures of random keys and digests accepted,
 *                                   flipped ones rejected
 *   ECDH on P-256 (p256.clvr)        RFC 5903 §8.1 and the first NIST CAVP vector; EC_POINT_mul
 *                                   on random and edge scalars; points of a wrong form, out
 *                                   of range or off the curve refused
 *   P-256 private keys (p256, kex)   BN_mod of random and edge integers; EVP's HKDF of the
 *                                   entropy
 *   ML-KEM-768 (mlkem.clvr)          crypto's mlkem768Keygen/Encaps/Decaps: the same keys,
 *                                   ciphertexts and shared secrets, implicit rejection too
 *   SHA-256 streaming, SHA-512      EVP digests of random messages and splits
 *
 *   crypto [-n ROUNDS]
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/kdf.h>
#include <openssl/objects.h>
#include <openssl/param_build.h>

#include "unit.h"

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

static uint64_t rng = 0x9e3779b97f4a7c15ull;
static uint64_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }
static void fill(uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) p[i] = (uint8_t)rnd(); }

static size_t unhex(uint8_t *out, const char *h) {
  size_t n = 0;
  while (h[0] && h[1]) { unsigned v; sscanf(h, "%2x", &v); out[n++] = (uint8_t)v; h += 2; }
  return n;
}

/* ---- ChaCha20-Poly1305 ---- */

static int evp_seal(uint8_t *ct, uint8_t tag[16], const uint8_t key[32], const uint8_t nonce[12],
                    const uint8_t *aad, size_t aad_len, const uint8_t *pt, size_t n) {
  EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
  int len, ok = EVP_EncryptInit_ex(c, EVP_chacha20_poly1305(), NULL, key, nonce);
  ok = ok && (aad_len == 0 || EVP_EncryptUpdate(c, NULL, &len, aad, (int)aad_len));
  ok = ok && EVP_EncryptUpdate(c, ct, &len, pt, (int)n);
  ok = ok && EVP_EncryptFinal_ex(c, ct + len, &len);
  ok = ok && EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_AEAD_GET_TAG, 16, tag);
  EVP_CIPHER_CTX_free(c);
  return ok;
}

static const uint8_t zero64[64];
static uint8_t zbig[16384 + 300];

static void test_aead(int rounds) {
  uint8_t key[32], nonce[12], aad[12], tag[16], tag2[16];
  for (int i = 0; i < 32; i++) key[i] = (uint8_t)(0x80 + i);
  unhex(nonce, "070000004041424344454647");
  unhex(aad, "50515253c0c1c2c3c4c5c6c7");
  const char *msg = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for "
                    "the future, sunscreen would be it.";
  size_t n = strlen(msg);
  uint8_t ct[200], want[200], pt[200];
  unhex(want, "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d63dbea45e8ca967128"
              "2fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b3692ddbd7f2d778b8c9803aee328091b58fab"
              "324e4fad675945585808b4831d7bc3ff4def08e4b7a9de576d26586cec64b6116");
  uint8_t want_tag[16];
  unhex(want_tag, "1ae10b594f09e26a7e902ecbd0600691");
  unit_aead_seal(ct, n, tag, key, nonce, aad, 12, (const uint8_t *)msg, n);
  CHECK(memcmp(ct, want, n) == 0 && memcmp(tag, want_tag, 16) == 0, "aead: RFC 8439 2.8.2 seal");
  CHECK(unit_aead_open(pt, n, tag, key, nonce, aad, 12, ct, n) && memcmp(pt, msg, n) == 0, "aead: RFC 8439 open");

  static uint8_t big[16384 + 300], bct[16384 + 300], bct2[16384 + 300], bpt[16384 + 300];
  size_t lens[1200]; int nl = 0;
  for (size_t l = 0; l <= 1100; l++) lens[nl++] = l;
  size_t extra[] = {16383, 16384, 16385, 16384 + 256, 4095, 4096, 4097, 8192 + 7};
  for (size_t i = 0; i < sizeof extra / sizeof *extra; i++) lens[nl++] = extra[i];
  for (int r = 0; r < rounds; r++) {
    for (int i = 0; i < nl; i++) {
      size_t l = lens[i];
      fill(key, 32); fill(nonce, 12); fill(aad, 12); fill(big, l);
      size_t al = rnd() % 13;
      unit_aead_seal(bct, l, tag, key, nonce, aad, al, big, l);
      evp_seal(bct2, tag2, key, nonce, aad, al, big, l);
      CHECK(memcmp(bct, bct2, l) == 0 && memcmp(tag, tag2, 16) == 0, "aead: seal == EVP at %zu", l);
      CHECK(unit_aead_open(bpt, l, tag, key, nonce, aad, al, bct, l) && memcmp(bpt, big, l) == 0,
            "aead: open at %zu", l);
      if (l > 64) {
        /* one flipped bit anywhere: refused, and the output left all zeros */
        memcpy(bct2, bct, l);
        size_t b = rnd() % ((l + 16) * 8);
        uint8_t t2[16]; memcpy(t2, tag, 16);
        if (b < l * 8) bct2[b / 8] ^= (uint8_t)(1 << (b % 8)); else t2[(b - l * 8) / 8] ^= (uint8_t)(1 << (b % 8));
        memset(bpt, 0xAA, l);
        CHECK(!unit_aead_open(bpt, l, t2, key, nonce, aad, al, bct2, l) && memcmp(bpt, zbig, l) == 0,
              "aead: flipped bit %zu of %zu accepted or plaintext left", b, l);
      }
      if (l <= 64 && r == 0) {
        for (size_t b = 0; b < (l + 16) * 8; b++) {
          uint8_t t2[16]; memcpy(t2, tag, 16); memcpy(bct2, bct, l);
          if (b < l * 8) bct2[b / 8] ^= (uint8_t)(1 << (b % 8)); else t2[(b - l * 8) / 8] ^= (uint8_t)(1 << (b % 8));
          memset(bpt, 0xAA, l + 1);
          CHECK(!unit_aead_open(bpt, l, t2, key, nonce, aad, al, bct2, l) && !memchr(bpt, 0xAA, l) && (l == 0 || !memcmp(bpt, zero64, l)),
                "aead: flipped bit %zu of %zu accepted or output written", b, l);
        }
      }
    }
  }
}

/* ---- the inner plaintext scan ---- */

static void evp_gcm(uint8_t *ct, uint8_t tag[16], const uint8_t *key, const uint8_t *nonce,
                    const uint8_t *aad, size_t al, const uint8_t *pt, size_t n) {
  EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
  int l; uint8_t end[16];
  EVP_EncryptInit_ex(c, EVP_aes_128_gcm(), NULL, key, nonce);
  if (al) EVP_EncryptUpdate(c, NULL, &l, aad, (int)al);
  if (n) EVP_EncryptUpdate(c, ct, &l, pt, (int)n);
  EVP_EncryptFinal_ex(c, end, &l);
  EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_AEAD_GET_TAG, 16, tag);
  EVP_CIPHER_CTX_free(c);
}

/* AES-128-GCM (gcm.clvr) and both AEADs' typed seals: McGrew and Viega's test case 4, then
 * EVP at every length 0..1100 and around the record sizes, with additional data of 0..40
 * bytes; flipped bits (every one up to 64 bytes) refused with the output cleared; nothing
 * written past the output. One key schedule serves several messages, as in the engine. */
static void test_gcm(int rounds) {
  uint8_t key[32], nonce[12], aad[40], tag[16], tag2[16], k[432], k0[432];
  {
    uint8_t pt[60], want[60], ct[60], back[60], want_tag[16];
    unhex(key, "feffe9928665731c6d6a8f9467308308"); unhex(nonce, "cafebabefacedbaddecaf888");
    unhex(aad, "feedfacedeadbeeffeedfacedeadbeefabaddad2");
    unhex(pt, "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39");
    unhex(want, "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091");
    unhex(want_tag, "5bc94fbc3221a5db94fae95ae7121a47");
    unit_gcm_init(k, key);
    unit_gcm_seal(ct, 60, tag, k, nonce, aad, 20, pt, 60);
    CHECK(!memcmp(ct, want, 60) && !memcmp(tag, want_tag, 16), "gcm: test case 4 seal");
    CHECK(unit_gcm_open(back, 60, tag, k, nonce, aad, 20, ct, 60) && !memcmp(back, pt, 60), "gcm: test case 4 open");
  }
  static uint8_t big[17000], bct[17000], bct2[17000], bpt[17000];
  size_t extra[] = {16255, 16256, 16257, 16382, 16383, 16384, 16385, 16384 + 256, 4095, 4096, 4097, 8192 + 7};
  int nl = 1101 + (int)(sizeof extra / sizeof *extra);
  for (int r = 0; r < rounds; r++)
    for (int i = 0; i < nl; i++) {
      size_t l = i <= 1100 ? (size_t)i : extra[i - 1101];
      if (i % 5 == 0) { fill(key, 32); unit_gcm_init(k, key); memcpy(k0, k, sizeof k); }
      fill(nonce, 12); fill(aad, 40); fill(big, l + 1);
      size_t al = i % 3 ? 5 : rnd() % 41;
      memset(bct, 0xAA, l + 32);
      unit_gcm_seal(bct, l, tag, k, nonce, aad, al, big, l);
      evp_gcm(bct2, tag2, key, nonce, aad, al, big, l);
      CHECK(!memcmp(bct, bct2, l) && !memcmp(tag, tag2, 16), "gcm: seal == EVP at %zu, aad %zu", l, al);
      for (int j = 0; j < 32; j++) if (bct[l + j] != 0xAA) { CHECK(0, "gcm: wrote past %zu", l); break; }
      memset(bpt, 0xAA, l + 32);
      CHECK(unit_gcm_open(bpt, l, tag, k, nonce, aad, al, bct, l) && !memcmp(bpt, big, l), "gcm: open at %zu", l);
      for (int j = 0; j < 32; j++) if (bpt[l + j] != 0xAA) { CHECK(0, "gcm: open wrote past %zu", l); break; }
      size_t bits = (l + 16) * 8, one = rnd() % bits;
      for (size_t b = l <= 64 && r == 0 ? 0 : one; b < bits; b = l <= 64 && r == 0 ? b + 1 : bits) {
        uint8_t t2[16]; memcpy(t2, tag, 16); memcpy(bct2, bct, l);
        if (b < l * 8) bct2[b / 8] ^= (uint8_t)(1 << (b % 8)); else t2[(b - l * 8) / 8] ^= (uint8_t)(1 << (b % 8));
        memset(bpt, 0xAA, l + 1);
        int ok = unit_gcm_open(bpt, l, t2, k, nonce, aad, al, bct2, l), clear = 1;
        for (size_t j = 0; j < l; j++) clear &= bpt[j] == 0;
        CHECK(!ok && clear, "gcm: flipped bit %zu of %zu accepted or plaintext left", b, l);
      }
      if (al) { uint8_t a2[40]; memcpy(a2, aad, 40); a2[rnd() % al] ^= 1;
        CHECK(!unit_gcm_open(bpt, l, tag, k, nonce, a2, al, bct, l), "gcm: changed aad accepted at %zu", l); }
      /* the typed seals: EVP's of content || type, the caller's content untouched */
      uint8_t ty = big[l];
      memset(bct, 0xAA, l + 33);
      unit_gcm_seal_typed(bct, l + 1, tag, k, nonce, aad, al, big, l, ty);
      evp_gcm(bct2, tag2, key, nonce, aad, al, big, l + 1);
      CHECK(!memcmp(bct, bct2, l + 1) && !memcmp(tag, tag2, 16) && bct[l + 1] == 0xAA, "gcm: typed seal at %zu", l);
      memset(bct, 0xAA, l + 33);
      size_t cal = al > 12 ? 12 : al;
      unit_aead_seal_typed(bct, l + 1, tag, key, nonce, aad, cal, big, l, ty);
      evp_seal(bct2, tag2, key, nonce, aad, cal, big, l + 1);
      CHECK(!memcmp(bct, bct2, l + 1) && !memcmp(tag, tag2, 16) && bct[l + 1] == 0xAA, "aead: typed seal at %zu", l);
      CHECK(!memcmp(k, k0, sizeof k), "gcm: the key schedule changed");
    }
}

static void test_inner(int rounds) {
  static uint8_t p[16384 + 260];
  for (int r = 0; r < rounds * 2000; r++) {
    size_t n = rnd() % (r < 1000 ? 70 : sizeof p);
    fill(p, n);
    size_t keep = n ? rnd() % (n + 1) : 0;
    for (size_t i = keep; i < n; i++) p[i] = 0;
    if (rnd() % 3 == 0) for (size_t i = 0; i < keep; i++) if (rnd() % 2) p[i] = 0;
    size_t want = 0;
    for (size_t i = 0; i < n; i++) if (p[i]) want = i + 1;
    CHECK(unit_inner_end(p, n) == want, "inner end of %zu bytes", n);
  }
  /* one non-zero byte at every position: either side of each 8-byte word and 64-byte block
     edge, all-zero inputs, and a whole 2^14 + 1 byte inner plaintext */
  static const size_t lens[] = {0, 1, 7, 8, 9, 63, 64, 65, 71, 72, 127, 128, 129, 191, 192, 200, 16385};
  for (size_t li = 0; li < sizeof lens / sizeof lens[0]; li++) {
    size_t n = lens[li];
    memset(p, 0, n);
    CHECK(unit_inner_end(p, n) == 0, "inner end of %zu zero bytes", n);
    for (size_t k = 0; k < n; k++) {
      memset(p, 0, n);
      p[k] = (uint8_t)(1u << (k % 8));
      if (k >= 64) p[k - 64] = 0x17;          /* an earlier non-zero block */
      CHECK(unit_inner_end(p, n) == k + 1, "inner end of %zu bytes, last non-zero at %zu", n, k);
    }
  }
}

/* ---- Ed25519 ---- */

static void test_ed25519(int rounds) {
  static const char *v[][4] = {
    {"9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60",
     "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", "",
     "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b"},
    {"4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb",
     "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", "72",
     "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00"},
    {"c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7",
     "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025", "af82",
     "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a"},
  };
  for (int i = 0; i < 3; i++) {
    uint8_t seed[32], pk[32], wpk[32], msg[8], sig[64], wsig[64];
    unhex(seed, v[i][0]); unhex(wpk, v[i][1]); size_t ml = unhex(msg, v[i][2]); unhex(wsig, v[i][3]);
    unit_ed_sign(sig, pk, seed, msg, ml);
    CHECK(memcmp(pk, wpk, 32) == 0, "ed25519: RFC 8032 test %d public key", i + 1);
    CHECK(memcmp(sig, wsig, 64) == 0, "ed25519: RFC 8032 test %d signature", i + 1);
    CHECK(unit_ed_verify(wpk, wsig, msg, ml), "ed25519: RFC 8032 test %d verifies", i + 1);
  }
  for (int r = 0; r < rounds * 40; r++) {
    uint8_t seed[32], pk[32], sig[64], osig[64], msg[300];
    size_t ml = rnd() % sizeof msg;
    fill(seed, 32); fill(msg, ml);
    unit_ed_sign(sig, pk, seed, msg, ml);
    EVP_PKEY *k = EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, NULL, seed, 32);
    uint8_t opk[32]; size_t opl = 32, osl = 64;
    EVP_PKEY_get_raw_public_key(k, opk, &opl);
    EVP_MD_CTX *m = EVP_MD_CTX_new();
    EVP_DigestSignInit(m, NULL, NULL, NULL, k);
    EVP_DigestSign(m, osig, &osl, msg, ml);
    EVP_MD_CTX_free(m); EVP_PKEY_free(k);
    CHECK(memcmp(pk, opk, 32) == 0 && memcmp(sig, osig, 64) == 0, "ed25519: sign == EVP (msg %zu)", ml);
    CHECK(unit_ed_verify(pk, sig, msg, ml), "ed25519: verify own signature");
    uint8_t bad[64]; memcpy(bad, sig, 64); bad[rnd() % 64] ^= (uint8_t)(1 << (rnd() % 8));
    CHECK(!unit_ed_verify(pk, bad, msg, ml), "ed25519: flipped signature accepted");
    if (ml) { msg[rnd() % ml] ^= 1; CHECK(!unit_ed_verify(pk, sig, msg, ml), "ed25519: changed message accepted"); }
  }
}

/* ---- X25519 public keys: the comb against crypto's ladder and the RFC 7748 vectors ---- */

static void test_x25519_base(int rounds) {
  static const char *v[][2] = {   /* RFC 7748 §6.1: Alice's and Bob's private and public keys */
    {"77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a"},
    {"5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f"},
  };
  for (int i = 0; i < 2; i++) {
    uint8_t k[32], want[32], got[32];
    unhex(k, v[i][0]); unhex(want, v[i][1]);
    unit_x25519_base(got, k);
    CHECK(memcmp(got, want, 32) == 0, "x25519 base: RFC 7748 key %d", i);
  }
  for (int r = 0; r < rounds * 300; r++) {
    uint8_t k[32], a[32], b[32];
    fill(k, 32);
    unit_x25519_base(a, k);
    ref_x25519_base(b, k);
    CHECK(memcmp(a, b, 32) == 0, "x25519 base: comb == ladder");
  }
}

/* ---- ECDSA P-256 ---- */

static void test_p256(int rounds) {
  for (int r = 0; r < rounds * 20; r++) {
    EVP_PKEY *k = EVP_PKEY_Q_keygen(NULL, NULL, "EC", "P-256");
    uint8_t pub[65]; size_t pl = 0;
    EVP_PKEY_get_octet_string_param(k, OSSL_PKEY_PARAM_ENCODED_PUBLIC_KEY, pub, sizeof pub, &pl);
    uint8_t e[32]; fill(e, 32);
    uint8_t der[80]; size_t dl = sizeof der;
    EVP_PKEY_CTX *c = EVP_PKEY_CTX_new(k, NULL);
    EVP_PKEY_sign_init(c);
    EVP_PKEY_sign(c, der, &dl, e, 32);
    EVP_PKEY_CTX_free(c);
    const uint8_t *q = der;
    ECDSA_SIG *s = d2i_ECDSA_SIG(NULL, &q, (long)dl);
    uint8_t rb[32], sb[32];
    BN_bn2binpad(ECDSA_SIG_get0_r(s), rb, 32);
    BN_bn2binpad(ECDSA_SIG_get0_s(s), sb, 32);
    ECDSA_SIG_free(s); EVP_PKEY_free(k);
    CHECK(pl == 65 && unit_p256_verify(pub, e, rb, sb), "p256: EVP signature rejected");
    uint8_t e2[32]; memcpy(e2, e, 32); e2[rnd() % 32] ^= (uint8_t)(1 << (rnd() % 8));
    CHECK(!unit_p256_verify(pub, e2, rb, sb), "p256: changed digest accepted");
    uint8_t s2[32]; memcpy(s2, sb, 32); s2[rnd() % 32] ^= (uint8_t)(1 << (rnd() % 8));
    CHECK(!unit_p256_verify(pub, e, rb, s2), "p256: changed s accepted");
    uint8_t p2[65]; memcpy(p2, pub, 65); p2[1 + rnd() % 64] ^= 1;
    CHECK(!unit_p256_verify(p2, e, rb, sb), "p256: changed key accepted");
  }
}

/* ---- ECDH on P-256 ---- */

static const char *P256_N = "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551";
static const char *P256_P = "ffffffff00000001000000000000000000000000ffffffffffffffffffffffff";

/* OpenSSL's [d] Q (Q = NULL: the generator), uncompressed */
static int ref_p256_mul(uint8_t out[65], const uint8_t d[32], const uint8_t *q) {
  EC_GROUP *g = EC_GROUP_new_by_curve_name(NID_X9_62_prime256v1);
  EC_POINT *p = EC_POINT_new(g), *r = EC_POINT_new(g);
  BIGNUM *k = BN_bin2bn(d, 32, NULL);
  int ok = (!q || EC_POINT_oct2point(g, p, q, 65, NULL)) &&
           (q ? EC_POINT_mul(g, r, NULL, p, k, NULL) : EC_POINT_mul(g, r, k, NULL, NULL, NULL)) &&
           EC_POINT_point2oct(g, r, POINT_CONVERSION_UNCOMPRESSED, out, 65, NULL) == 65;
  BN_free(k); EC_POINT_free(p); EC_POINT_free(r); EC_GROUP_free(g);
  return ok;
}

/* wide mod n, 1 for 0, by BN_mod */
static void ref_p256_scalar(uint8_t d[32], const uint8_t wide[48]) {
  BN_CTX *c = BN_CTX_new();
  BIGNUM *w = BN_bin2bn(wide, 48, NULL), *n = NULL, *r = BN_new();
  BN_hex2bn(&n, P256_N);
  BN_mod(r, w, n, c);
  if (BN_is_zero(r)) BN_one(r);
  BN_bn2binpad(r, d, 32);
  BN_free(w); BN_free(n); BN_free(r); BN_CTX_free(c);
}

/* out = n * mul + add, 48 bytes */
static void n_times(uint8_t out[48], const char *mul_hex, long add) {
  BN_CTX *c = BN_CTX_new();
  BIGNUM *n = NULL, *m = NULL, *r = BN_new();
  BN_hex2bn(&n, P256_N); BN_hex2bn(&m, mul_hex);
  BN_mul(r, n, m, c);
  if (add < 0) BN_sub_word(r, (BN_ULONG)-add); else BN_add_word(r, (BN_ULONG)add);
  BN_bn2binpad(r, out, 48);
  BN_free(n); BN_free(m); BN_free(r); BN_CTX_free(c);
}

static void test_p256_ecdh(int rounds) {
  static const char *v[][4] = {   /* our private key, our public key, the peer's, the shared x */
    {"c88f01f510d9ac3f70a292daa2316de544e9aab8afe84049c62a9c57862d1433",   /* RFC 5903 §8.1, initiator */
     "04dad0b65394221cf9b051e1feca5787d098dfe637fc90b9ef945d0c37725811805271a0461cdb8252d61f1c456fa3e59ab1f45b33accf5f58389e0577b8990bb3",
     "04d12dfb5289c8d4f81208b70270398c342296970a0bccb74c736fc7554494bf6356fbf3ca366cc23e8157854c13c58d6aac23f046ada30f8353e74f33039872ab",
     "d6840f6b42f6edafd13116e0e12565202fef8e9ece7dce03812464d04b9442de"},
    {"c6ef9c5d78ae012a011164acb397ce2088685d8f06bf9be0b283ab46476bee53",   /* responder */
     "04d12dfb5289c8d4f81208b70270398c342296970a0bccb74c736fc7554494bf6356fbf3ca366cc23e8157854c13c58d6aac23f046ada30f8353e74f33039872ab",
     "04dad0b65394221cf9b051e1feca5787d098dfe637fc90b9ef945d0c37725811805271a0461cdb8252d61f1c456fa3e59ab1f45b33accf5f58389e0577b8990bb3",
     "d6840f6b42f6edafd13116e0e12565202fef8e9ece7dce03812464d04b9442de"},
    {"7d7dc5f71eb29ddaf80d6214632eeae03d9058af1fb6d22ed80badb62bc1a534",   /* NIST CAVP ECC CDH, P-256, COUNT 0 */
     "04ead218590119e8876b29146ff89ca61770c4edbbf97d38ce385ed281d8a6b23028af61281fd35e2fa7002523acc85a429cb06ee6648325389f59edfce1405141",
     "04700c48f77f56584c5cc632ca65640db91b6bacce3a4df6b42ce7cc838833d287db71e509e3fd9b060ddb20ba5c51dcc5948d46fbf640dfe0441782cab85fa4ac",
     "46fc62106420ff012e54a434fbdd2d25ccc5852060561e68040dd7778997bd7b"},
  };
  uint8_t d[32], pub[65], want[65], peer[65], ss[32];
  for (int i = 0; i < 3; i++) {
    unhex(d, v[i][0]); unhex(want, v[i][1]); unhex(peer, v[i][2]);
    CHECK(unit_p256_public(pub, d) && !memcmp(pub, want, 65), "p256 ecdh: vector %d public key", i);
    unhex(want, v[i][3]);
    CHECK(unit_p256_ecdh(ss, d, peer) && !memcmp(ss, want, 32), "p256 ecdh: vector %d shared secret", i);
  }

  /* the scalars at the windows' edges and near the order, then random ones */
  static const char *edge[] = {"01", "02", "0f", "10", "11", "1f", "20", "21", "0200", "0210", "03ff",
    "8000000000000000000000000000000000000000000000000000000000000000",
    "7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff",
    "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632550",
    "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc63254f",
    "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632541",
    "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632531",
    "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632530"};
  const int ne = (int)(sizeof edge / sizeof *edge);
  for (int r = 0; r < ne + rounds * 100; r++) {
    uint8_t q[65], k[32], wide[48];
    memset(d, 0, 32);
    if (r < ne) { size_t n = strlen(edge[r]) / 2; unhex(d + 32 - n, edge[r]); }
    else { fill(wide, 48); unit_p256_scalar(d, wide); }
    fill(k, 32); k[0] = 1;
    CHECK(ref_p256_mul(q, k, NULL) && ref_p256_mul(want, d, NULL), "p256 ecdh: reference");
    CHECK(unit_p256_public(pub, d) && !memcmp(pub, want, 65), "p256 ecdh: public key == EC_POINT_mul (%d)", r);
    CHECK(ref_p256_mul(want, d, q), "p256 ecdh: reference");
    CHECK(unit_p256_ecdh(ss, d, q) && !memcmp(ss, want + 1, 32), "p256 ecdh: shared secret == EC_POINT_mul (%d)", r);
  }

  /* points with a small coordinate: taken as they are, refused with p added to it */
  static const char *small[][2] = {   /* the point, and the same with x + p or y + p */
    {"040000000000000000000000000000000000000000000000000000000000000005459243b9aa581806fe913bce99817ade11ca503c64d9a3c533415c083248fbcc",
     "04ffffffff00000001000000000000000000000001000000000000000000000004459243b9aa581806fe913bce99817ade11ca503c64d9a3c533415c083248fbcc"},
    {"0409e78d4ef60d05f750f6636209092bc43cbdd6b47e11a9de20a9feb2a50bb96c0000000000000000000000000000000000000000000000000000000000000001",
     "0409e78d4ef60d05f750f6636209092bc43cbdd6b47e11a9de20a9feb2a50bb96cffffffff00000001000000000000000000000001000000000000000000000000"},
    {"04000000000000000000000000000000000000000000000000000000000000000066485c780e2f83d72433bd5d84a06bb6541c2af31dae871728bf856a174f93f4",
     "04ffffffff00000001000000000000000000000000ffffffffffffffffffffffff66485c780e2f83d72433bd5d84a06bb6541c2af31dae871728bf856a174f93f4"},
  };
  unhex(d, v[0][0]);
  for (int i = 0; i < 3; i++) {
    unhex(peer, small[i][0]);
    CHECK(unit_p256_ecdh(ss, d, peer) && ref_p256_mul(want, d, peer) && !memcmp(ss, want + 1, 32), "p256 ecdh: small coordinate %d", i);
    unhex(peer, small[i][1]);
    memset(ss, 0xAA, 32); memset(want, 0xAA, 32);
    CHECK(!unit_p256_ecdh(ss, d, peer) && !memcmp(ss, want, 32), "p256 ecdh: coordinate + p accepted (%d)", i);
  }
  /* every other first byte, a changed coordinate, zeros */
  for (int i = 0; i < 256 + 200; i++) {
    unhex(peer, v[0][2]);
    if (i == 4) memset(peer, 0, 65);
    else if (i < 256) peer[0] = (uint8_t)i;
    else if (i == 256) memset(peer + 1, 0, 64);
    else if (i == 257) memset(peer + 1, 0xff, 64);
    else peer[1 + rnd() % 64] ^= (uint8_t)(1 << (rnd() % 8));
    memset(ss, 0xAA, 32); memset(want, 0xAA, 32);
    CHECK(!unit_p256_ecdh(ss, d, peer) && !memcmp(ss, want, 32), "p256 ecdh: wrong point %d accepted", i);
  }
  memset(d, 0, 32);
  unhex(peer, v[0][2]);
  CHECK(!unit_p256_public(pub, d) && !unit_p256_ecdh(ss, d, peer), "p256 ecdh: private key 0");
}

/* the reduction of 48 bytes to a private key, and the derivation of those from the entropy */
static void test_p256_private(int rounds) {
  uint8_t wide[48], d[32], want[32];
  static const char *mul[] = {"00", "01", "02", "80000000000000000000000000000000", "ffffffffffffffffffffffffffffffff",
                              "0100000000ffffffff00000000000000", "01000000000000000000000000000000"};
  for (int i = 0; i < 7; i++)
    for (long a = i ? -2 : 0; a <= 2; a++) {
      n_times(wide, mul[i], a);
      unit_p256_scalar(d, wide); ref_p256_scalar(want, wide);
      CHECK(!memcmp(d, want, 32), "p256 scalar: n * %s + %ld", mul[i], a);
    }
  for (int r = 0; r < 4 + rounds * 2000; r++) {
    fill(wide, 48);
    if (r == 0) memset(wide, 0xff, 48);
    if (r == 1) { memset(wide, 0, 16); memset(wide + 16, 0xff, 32); }
    if (r == 2) { memset(wide, 0xff, 16); memset(wide + 16, 0, 32); }
    if (r == 3) { memset(wide, 0, 48); wide[15] = 1; }
    unit_p256_scalar(d, wide); ref_p256_scalar(want, wide);
    CHECK(!memcmp(d, want, 32), "p256 scalar == BN_mod (%d)", r);
  }
  for (int r = 0; r < rounds * 50; r++) {
    uint8_t ent[160];
    fill(ent, 160);
    /* HKDF-SHA256, no salt, the info RFC 8446's HkdfLabel: 48 bytes, "tls13 secp256r1", "" */
    uint8_t info[19] = {0, 48, 15};
    memcpy(info + 3, "tls13 secp256r1", 15); info[18] = 0;
    EVP_KDF *kdf = EVP_KDF_fetch(NULL, "HKDF", NULL);
    EVP_KDF_CTX *c = EVP_KDF_CTX_new(kdf);
    OSSL_PARAM p[] = {
      OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, "SHA256", 0),
      OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_KEY, ent, 160),
      OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_INFO, info, 19), OSSL_PARAM_construct_end()};
    CHECK(EVP_KDF_derive(c, wide, 48, p) == 1, "p256 private key: EVP HKDF");
    EVP_KDF_CTX_free(c); EVP_KDF_free(kdf);
    ref_p256_scalar(want, wide);
    unit_p256_private(d, ent);
    CHECK(!memcmp(d, want, 32), "p256 private key == HKDF of the entropy mod n");
  }
}

/* ---- ML-KEM-768 ---- */

static void test_mlkem(int rounds) {
  static uint8_t ek[1184], ek2[1184], dk[2400], dk2[2400], ct[1088], ct2[1088];
  for (int r = 0; r < rounds * 20; r++) {
    uint8_t d[32], z[32], m[32], ss[32], ss2[32], ss3[32];
    fill(d, 32); fill(z, 32); fill(m, 32);
    unit_mlkem_keygen(ek, dk, d, z);
    ref_mlkem_keygen(ek2, dk2, d, z);
    CHECK(memcmp(ek, ek2, 1184) == 0 && memcmp(dk, dk2, 2400) == 0, "mlkem: keygen == crypto's");
    unit_mlkem_encaps(ct, ss, ek, m);
    ref_mlkem_encaps(ct2, ss2, ek, m);
    CHECK(memcmp(ct, ct2, 1088) == 0 && memcmp(ss, ss2, 32) == 0, "mlkem: encaps == crypto's");
    unit_mlkem_decaps(ss3, dk, ct);
    CHECK(memcmp(ss3, ss, 32) == 0, "mlkem: decaps recovers the secret");
    ct[rnd() % 1088] ^= (uint8_t)(1 << (rnd() % 8));
    unit_mlkem_decaps(ss3, dk, ct);
    ref_mlkem_decaps(ss2, dk, ct);
    CHECK(memcmp(ss3, ss2, 32) == 0 && memcmp(ss3, ss, 32) != 0, "mlkem: implicit rejection == crypto's");
  }
}

/* ---- SHA-256 streaming, SHA-512 ---- */

static void test_hashes(int rounds) {
  static uint8_t buf[5000];
  for (int r = 0; r < rounds * 300; r++) {
    size_t n = rnd() % sizeof buf, k = n ? rnd() % (n + 1) : 0;
    fill(buf, n);
    uint8_t a[32], b[32], w[32], x[64], wx[64];
    unit_th(a, b, buf, k, buf + k, n - k);
    EVP_Digest(buf, n, w, NULL, EVP_sha256(), NULL);
    CHECK(memcmp(a, w, 32) == 0 && memcmp(b, w, 32) == 0, "sha256 of %zu split at %zu", n, k);
    size_t k2 = k + (n - k ? rnd() % (n - k + 1) : 0);
    unit_sha512_pub(x, buf, k, buf + k, k2 - k, buf + k2, n - k2);
    EVP_Digest(buf, n, wx, NULL, EVP_sha512(), NULL);
    CHECK(memcmp(x, wx, 64) == 0, "sha512 of %zu", n);
  }
}

int main(int argc, char **argv) {
  int rounds = 1;
  if (argc > 2 && strcmp(argv[1], "-n") == 0) rounds = atoi(argv[2]);
  test_aead(rounds);
  test_gcm(rounds);
  test_inner(rounds);
  test_ed25519(rounds);
  test_x25519_base(rounds);
  test_p256(rounds);
  test_p256_ecdh(rounds);
  test_p256_private(rounds);
  test_mlkem(rounds);
  test_hashes(rounds);
  printf("crypto: %d checks, %d failures\n", checks, failures);
  return failures != 0;
}
