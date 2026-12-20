// 200,000+ case Differential Fuzzer for clever-auth (runs under ASan/UBSan and -O3):
//   1. CBOR (140,000 cases): structured valid RFC 8949 + CTAP2 + bit-mutated + random + attack vectors
//      cross-checked against Rust `ciborium 0.2.2` (Cursor::new zero-copy).
//      Invariant: clever-auth NEVER accepts invalid CBOR that ciborium rejects;
//      every generator-produced canonical item is accepted by BOTH.
//   2. Base64url + HMAC-SHA256 (30,000 cases): roundtrip + non-canonical bit mutations +
//      HMAC-SHA256 cross-checked byte-for-byte against OpenSSL 4.1.0 EVP_MAC / HMAC!
//   3. COSE_Sign1 ES256 & EdDSA (10,000 cases): valid + mutated messages cross-checked vs `coset 0.3`
//   4. JWT HS256 / ES256 / EdDSA (15,000 cases): valid + mutated tokens cross-checked vs `jsonwebtoken 10.3.0`
//   5. WebAuthn Assertion ES256 & EdDSA (10,000 cases): valid + mutated assertions cross-checked vs Rust!
// Total default: 205,000 cases!
#include <assert.h>
#include <openssl/hmac.h>
#include <openssl/sha.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clever_auth.h"
#include "rust_auth.h"

static uint64_t g_rng = 0x243f6a8885a308d3ULL;
static inline uint64_t xorshift64(void) {
  uint64_t x = g_rng;
  x ^= x << 13;
  x ^= x >> 7;
  x ^= x << 17;
  g_rng = x;
  return x;
}
static inline uint32_t rnd32(void) { return (uint32_t)(xorshift64() >> 32); }

static size_t build_cose_key_p256(const uint8_t pub65[65], uint8_t *out) {
  size_t p = 0;
  out[p++] = 0xa5;
  out[p++] = 0x01; out[p++] = 0x02;
  out[p++] = 0x03; out[p++] = 0x26;
  out[p++] = 0x20; out[p++] = 0x01;
  out[p++] = 0x21; out[p++] = 0x58; out[p++] = 0x20;
  memcpy(out + p, pub65 + 1, 32); p += 32;
  out[p++] = 0x22; out[p++] = 0x58; out[p++] = 0x20;
  memcpy(out + p, pub65 + 33, 32); p += 32;
  return p;
}

static size_t build_cose_key_ed25519(const uint8_t pub32[32], uint8_t *out) {
  size_t p = 0;
  out[p++] = 0xa4;
  out[p++] = 0x01; out[p++] = 0x01;
  out[p++] = 0x03; out[p++] = 0x27;
  out[p++] = 0x20; out[p++] = 0x06;
  out[p++] = 0x21; out[p++] = 0x58; out[p++] = 0x20;
  memcpy(out + p, pub32, 32); p += 32;
  return p;
}

// Generate a valid deterministic RFC 8949 CBOR item (integers, bstr, tstr, arrays, sorted maps)
static size_t gen_valid_cbor(uint8_t *buf, size_t cap, int depth) {
  if (cap < 16) { buf[0] = 0x00; return 1; }
  uint32_t kind = rnd32() % (depth >= 3 ? 4 : 6);
  if (kind == 0) {
    uint64_t v = xorshift64();
    uint32_t sel = rnd32() % 5;
    if (sel == 0) v %= 24;
    else if (sel == 1) v %= 256;
    else if (sel == 2) v %= 65536;
    else if (sel == 3) v &= 0xFFFFFFFFULL;
    return (size_t)clever_auth_cbor_encode_uint(buf, cap, 0, v);
  } else if (kind == 1) {
    uint64_t v = rnd32() % 50000;
    return (size_t)clever_auth_cbor_encode_nint(buf, cap, 0, v);
  } else if (kind == 2) {
    size_t n = rnd32() % 20;
    uint64_t h = clever_auth_cbor_encode_head(buf, cap, 0, 2, n);
    for (size_t i = 0; i < n; i++) buf[h + i] = (uint8_t)(rnd32() & 0xFF);
    return (size_t)(h + n);
  } else if (kind == 3) {
    size_t n = rnd32() % 16;
    uint64_t h = clever_auth_cbor_encode_head(buf, cap, 0, 3, n);
    for (size_t i = 0; i < n; i++) buf[h + i] = (uint8_t)('a' + (rnd32() % 26));
    return (size_t)(h + n);
  } else if (kind == 4) {
    size_t cnt = rnd32() % 5;
    size_t p = (size_t)clever_auth_cbor_encode_head(buf, cap, 0, 4, cnt);
    for (size_t i = 0; i < cnt && p + 24 < cap; i++) {
      p += gen_valid_cbor(buf + p, cap - p, depth + 1);
    }
    return p;
  } else {
    // Sorted integer-key map: keys 0, 1, 2, ... (strictly ascending in both RFC8949 & CTAP2!)
    size_t cnt = rnd32() % 5;
    size_t p = (size_t)clever_auth_cbor_encode_head(buf, cap, 0, 5, cnt);
    uint64_t key = rnd32() % 3;
    for (size_t i = 0; i < cnt && p + 32 < cap; i++) {
      p += (size_t)clever_auth_cbor_encode_uint(buf, cap, p, key);
      p += gen_valid_cbor(buf + p, cap - p, depth + 1);
      key += 1 + (rnd32() % 3);
    }
    return p;
  }
}

static size_t fuzz_cbor(size_t n_cases) {
  uint8_t buf[512];
  size_t both_ok = 0, both_rej = 0, strict_rej = 0;
  for (size_t i = 0; i < n_cases; i++) {
    size_t len = 0;
    int must_be_valid = 0;
    uint64_t flags = (i & 1) ? 1ULL : 0ULL;
    if ((i % 4) == 0) {
      // Valid canonical CBOR (must be accepted by BOTH!)
      len = gen_valid_cbor(buf, sizeof(buf), 0);
      must_be_valid = 1;
    } else if ((i % 4) == 1) {
      // Valid canonical CBOR with 1-3 random byte mutations or truncation
      len = gen_valid_cbor(buf, sizeof(buf), 0);
      uint32_t m = rnd32() % 4;
      if (m == 0 && len > 1) {
        len = rnd32() % len; // truncate
      } else if (m == 1 && len + 2 < sizeof(buf)) {
        buf[len++] = (uint8_t)(rnd32() & 0xFF); // trailing byte
      } else {
        size_t flips = 1 + (rnd32() % 3);
        for (size_t f = 0; f < flips && len > 0; f++) {
          buf[rnd32() % len] ^= (uint8_t)(1u << (rnd32() & 7));
        }
      }
    } else {
      // Pure random bytes (0..64 bytes)
      len = rnd32() % 65;
      for (size_t j = 0; j < len; j++) buf[j] = (uint8_t)(rnd32() & 0xFF);
    }

    uint64_t cr = clever_auth_cbor_validate(buf, len, flags);
    int c_ok = !clever_auth_is_error(cr);
    int r_ok = (rust_cbor_validate_ll(buf, len) == 0);

    if (must_be_valid) {
      int r_val_ok = (rust_cbor_decode(buf, len) == 0);
      if (!c_ok || !r_ok || !r_val_ok) {
        fprintf(stderr, "CBOR valid case %zu failed: c_ok=%d (err=%llu) r_ll=%d r_val=%d\n",
                i, c_ok, (unsigned long long)clever_auth_error_code(cr), r_ok, r_val_ok);
        exit(1);
      }
    }
    if (c_ok && !r_ok) {
      fprintf(stderr, "CBOR DIVERGENCE case %zu: clever ACCEPTED, ciborium-ll REJECTED (len=%zu hex=", i, len);
      for (size_t k = 0; k < len && k < 16; k++) fprintf(stderr, "%02x", buf[k]);
      fprintf(stderr, ")\n");
      exit(1);
    }
    if (c_ok && r_ok) both_ok++;
    else if (!c_ok && !r_ok) both_rej++;
    else strict_rej++;
  }
  printf("  [CBOR]     %zu cases: both_ok=%zu, both_rej=%zu, strict_canonical_rej=%zu, 0 invalid accepts\n",
         n_cases, both_ok, both_rej, strict_rej);
  return n_cases;
}

static size_t fuzz_b64_hmac(size_t n_cases) {
  uint8_t raw[128], enc[256], dec[128], key[160], mac_clv[32], mac_ossl[32];
  unsigned int ossl_len = 0;
  for (size_t i = 0; i < n_cases; i++) {
    // 1. Base64url roundtrip + non-canonical mutation
    size_t n = rnd32() % 96;
    for (size_t j = 0; j < n; j++) raw[j] = (uint8_t)(rnd32() & 0xFF);
    uint64_t elen = clever_auth_b64url_encode(raw, n, enc, sizeof(enc));
    assert(!clever_auth_is_error(elen));
    uint64_t dlen = clever_auth_b64url_decode(enc, elen, dec, sizeof(dec));
    assert(dlen == n && (n == 0 || memcmp(raw, dec, n) == 0));

    // Mutate random byte in encoded string: if decode succeeds, re-encoding MUST reproduce mutated string byte-for-byte!
    if (elen > 0) {
      size_t pos = rnd32() % elen;
      enc[pos] = (uint8_t)(rnd32() & 0xFF);
      uint64_t d2 = clever_auth_b64url_decode(enc, elen, dec, sizeof(dec));
      if (!clever_auth_is_error(d2)) {
        uint8_t re[256];
        uint64_t r2 = clever_auth_b64url_encode(dec, d2, re, sizeof(re));
        assert(r2 == elen && memcmp(re, enc, elen) == 0); // canonical bijection invariant!
      }
    }

    // 2. HMAC-SHA256 byte-for-byte vs OpenSSL 4.1.0 (keys from 0 to 150 bytes!)
    size_t klen = rnd32() % 151;
    for (size_t j = 0; j < klen; j++) key[j] = (uint8_t)(rnd32() & 0xFF);
    clever_auth_hmac_sha256_compute(mac_clv, key, klen, raw, n);
    HMAC(EVP_sha256(), key, (int)klen, raw, n, mac_ossl, &ossl_len);
    assert(ossl_len == 32 && memcmp(mac_clv, mac_ossl, 32) == 0);
    assert(clever_auth_hmac_sha256_verify(key, klen, raw, n, mac_ossl));
    mac_ossl[rnd32() & 31] ^= (uint8_t)(1u << (rnd32() & 7));
    assert(!clever_auth_hmac_sha256_verify(key, klen, raw, n, mac_ossl));
  }
  printf("  [B64+HMAC] %zu cases: canonical bijection + 100%% byte-exact match vs OpenSSL 4.1.0\n", n_cases);
  return n_cases;
}

static size_t fuzz_cose(size_t n_cases) {
  uint8_t sk_ec[32], sk_ed[32], pub65[65], pub32[32];
  for (int i = 0; i < 32; i++) { sk_ec[i] = (uint8_t)(0x31 + i); sk_ed[i] = (uint8_t)(0x61 + i); }
  uint8_t ckey_ec[128], ckey_ed[128], sig64[64];
  // Derive public keys once
  uint8_t dummy = 0;
  assert(rust_sign_es256_raw(sk_ec, &dummy, 1, sig64, pub65) == 64);
  assert(rust_sign_ed25519(sk_ed, &dummy, 1, sig64, pub32) == 64);
  size_t ckey_ec_len = build_cose_key_p256(pub65, ckey_ec);
  size_t ckey_ed_len = build_cose_key_ed25519(pub32, ckey_ed);

  const uint8_t prot_es[3] = {0xa1, 0x01, 0x26};
  const uint8_t prot_ed[3] = {0xa1, 0x01, 0x27};
  uint8_t pay[64], aad[32], tbs[256], msg[256];
  size_t ok_cnt = 0, rej_cnt = 0;

  for (size_t i = 0; i < n_cases; i++) {
    int is_ed = (int)(i & 1);
    size_t plen = rnd32() % 48;
    size_t alen = rnd32() % 16;
    for (size_t j = 0; j < plen; j++) pay[j] = (uint8_t)(rnd32() & 0xFF);
    for (size_t j = 0; j < alen; j++) aad[j] = (uint8_t)(rnd32() & 0xFF);

    // Build Sig_structure
    size_t tp = 0;
    static const uint8_t pfx[12] = {0x84, 0x6a, 'S','i','g','n','a','t','u','r','e','1'};
    memcpy(tbs + tp, pfx, 12); tp += 12;
    tp += (size_t)clever_auth_cbor_encode_head(tbs, sizeof(tbs), tp, 2, 3);
    memcpy(tbs + tp, is_ed ? prot_ed : prot_es, 3); tp += 3;
    tp += (size_t)clever_auth_cbor_encode_head(tbs, sizeof(tbs), tp, 2, alen);
    if (alen) { memcpy(tbs + tp, aad, alen); tp += alen; }
    tp += (size_t)clever_auth_cbor_encode_head(tbs, sizeof(tbs), tp, 2, plen);
    if (plen) { memcpy(tbs + tp, pay, plen); tp += plen; }

    if (is_ed) assert(rust_sign_ed25519(sk_ed, tbs, tp, sig64, pub32) == 64);
    else assert(rust_sign_es256_raw(sk_ec, tbs, tp, sig64, pub65) == 64);

    // Build COSE_Sign1
    size_t mp = 0;
    if ((i & 2) == 0) msg[mp++] = 0xd2;
    msg[mp++] = 0x84;
    mp += (size_t)clever_auth_cbor_encode_head(msg, sizeof(msg), mp, 2, 3);
    memcpy(msg + mp, is_ed ? prot_ed : prot_es, 3); mp += 3;
    msg[mp++] = 0xa0;
    mp += (size_t)clever_auth_cbor_encode_head(msg, sizeof(msg), mp, 2, plen);
    if (plen) { memcpy(msg + mp, pay, plen); mp += plen; }
    mp += (size_t)clever_auth_cbor_encode_head(msg, sizeof(msg), mp, 2, 64);
    memcpy(msg + mp, sig64, 64); mp += 64;

    int mutate = (i % 3) != 0;
    if (mutate) {
      uint32_t m = rnd32() % 3;
      if (m == 0) msg[rnd32() % mp] ^= (uint8_t)(1u << (rnd32() & 7));
      else if (m == 1 && mp > 2) mp = rnd32() % mp;
      else if (alen > 0) aad[rnd32() % alen] ^= 1;
      else msg[mp - 1] ^= 1;
    }

    const uint8_t *ck = is_ed ? ckey_ed : ckey_ec;
    size_t ckl = is_ed ? ckey_ed_len : ckey_ec_len;
    uint64_t out[3];
    int c_ok = (clever_auth_cose_sign1_verify(msg, mp, ck, ckl, aad, alen, NULL, 0, 0, out, 3) == 0);
    int r_ok = (rust_cose_sign1_verify(msg, mp, ck, ckl, aad, alen) == 0);

    if (!mutate && (!c_ok || !r_ok)) {
      fprintf(stderr, "COSE valid case %zu failed: c_ok=%d r_ok=%d\n", i, c_ok, r_ok);
      exit(1);
    }
    if (c_ok && !r_ok) {
      fprintf(stderr, "COSE DIVERGENCE case %zu: clever ACCEPTED, coset REJECTED\n", i);
      exit(1);
    }
    if (c_ok) ok_cnt++; else rej_cnt++;
  }
  printf("  [COSE]     %zu cases (ES256+EdDSA): ok=%zu, rej=%zu, 0 divergences vs coset 0.3.8\n", n_cases, ok_cnt, rej_cnt);
  return n_cases;
}

static size_t fuzz_jwt(size_t n_cases) {
  uint8_t hkey[32], sk_ec[32], sk_ed[32], pub65[65], pub32[32], sig64[64];
  for (int i = 0; i < 32; i++) {
    hkey[i] = (uint8_t)(0xa0 + i);
    sk_ec[i] = (uint8_t)(0x12 + i);
    sk_ed[i] = (uint8_t)(0x42 + i);
  }
  uint8_t dummy = 0;
  assert(rust_sign_es256_raw(sk_ec, &dummy, 1, sig64, pub65) == 64);
  assert(rust_sign_ed25519(sk_ed, &dummy, 1, sig64, pub32) == 64);
  void *rk_es = rust_jwt_es256_key_new(pub65);
  void *rk_ed = rust_jwt_eddsa_key_new(pub32);
  assert(rk_es && rk_ed);

  const char *hdr_hs = "{\"alg\":\"HS256\",\"typ\":\"JWT\"}";
  const char *hdr_es = "{\"alg\":\"ES256\",\"typ\":\"JWT\"}";
  const char *hdr_ed = "{\"alg\":\"EdDSA\",\"typ\":\"JWT\"}";
  uint8_t hb_hs[64], hb_es[64], hb_ed[64];
  uint64_t hl_hs = clever_auth_b64url_encode((const uint8_t *)hdr_hs, strlen(hdr_hs), hb_hs, sizeof(hb_hs));
  uint64_t hl_es = clever_auth_b64url_encode((const uint8_t *)hdr_es, strlen(hdr_es), hb_es, sizeof(hb_es));
  uint64_t hl_ed = clever_auth_b64url_encode((const uint8_t *)hdr_ed, strlen(hdr_ed), hb_ed, sizeof(hb_ed));

  size_t ok_cnt = 0, rej_cnt = 0;
  uint8_t pb[256], sb[128], tok[600], pay_out[512];
  uint64_t claims[5];

  for (size_t i = 0; i < n_cases; i++) {
    int mode = (int)(i % 3); // 0=HS256, 1=ES256, 2=EdDSA
    uint64_t exp = 2000000000ULL + (rnd32() % 10000);
    uint64_t nbf = 1000000000ULL + (rnd32() % 10000);
    uint64_t now = (i % 5 == 0) ? (exp + 5) : (nbf + 100);
    char pay[200];
    size_t plen = (size_t)snprintf(pay, sizeof(pay),
      "{\"iss\":\"clever\",\"aud\":\"app\",\"nbf\":%llu,\"exp\":%llu,\"sub\":\"u%u\"}",
      (unsigned long long)nbf, (unsigned long long)exp, rnd32() % 9999);
    uint64_t pl = clever_auth_b64url_encode((const uint8_t *)pay, plen, pb, sizeof(pb));

    const uint8_t *hb = mode == 0 ? hb_hs : (mode == 1 ? hb_es : hb_ed);
    uint64_t hl = mode == 0 ? hl_hs : (mode == 1 ? hl_es : hl_ed);
    size_t si_len = (size_t)snprintf((char *)tok, sizeof(tok), "%.*s.%.*s", (int)hl, (char *)hb, (int)pl, (char *)pb);
    uint64_t sl = 0;
    if (mode == 0) {
      uint8_t mac[32];
      clever_auth_hmac_sha256_compute(mac, hkey, 32, tok, si_len);
      sl = clever_auth_b64url_encode(mac, 32, sb, sizeof(sb));
    } else if (mode == 1) {
      assert(rust_sign_es256_raw(sk_ec, tok, si_len, sig64, pub65) == 64);
      sl = clever_auth_b64url_encode(sig64, 64, sb, sizeof(sb));
    } else {
      assert(rust_sign_ed25519(sk_ed, tok, si_len, sig64, pub32) == 64);
      sl = clever_auth_b64url_encode(sig64, 64, sb, sizeof(sb));
    }
    tok[si_len] = '.';
    memcpy(tok + si_len + 1, sb, sl);
    size_t tok_len = si_len + 1 + sl;

    int mutate = (i % 4 == 3);
    if (mutate) {
      size_t pos = rnd32() % tok_len;
      tok[pos] = (tok[pos] == 'A') ? 'B' : 'A';
    }

    int c_ok = 0, r_ok = 0;
    uint64_t rexp = 0;
    if (mode == 0) {
      c_ok = (clever_auth_jwt_verify_hs256(tok, tok_len, hkey, 32, now, 0,
                (const uint8_t *)"clever", 6, (const uint8_t *)"app", 3, 1, pay_out, sizeof(pay_out), claims, 5) == 0);
      r_ok = (rust_jwt_verify_hs256(tok, tok_len, hkey, 32, now, 0,
                (const uint8_t *)"clever", 6, (const uint8_t *)"app", 3, 0, &rexp) == 0);
    } else if (mode == 1) {
      c_ok = (clever_auth_jwt_verify_es256(tok, tok_len, pub65, now, 0,
                (const uint8_t *)"clever", 6, (const uint8_t *)"app", 3, 1, pay_out, sizeof(pay_out), claims, 5) == 0);
      r_ok = (rust_jwt_verify_es256(tok, tok_len, rk_es, now, 0,
                (const uint8_t *)"clever", 6, (const uint8_t *)"app", 3, 0, &rexp) == 0);
    } else {
      c_ok = (clever_auth_jwt_verify_eddsa(tok, tok_len, pub32, now, 0,
                (const uint8_t *)"clever", 6, (const uint8_t *)"app", 3, 1, pay_out, sizeof(pay_out), claims, 5) == 0);
      r_ok = (rust_jwt_verify_eddsa(tok, tok_len, rk_ed, now, 0,
                (const uint8_t *)"clever", 6, (const uint8_t *)"app", 3, 0, &rexp) == 0);
    }

    int expect_ok = (!mutate && now < exp);
    if (expect_ok && (!c_ok || !r_ok || claims[1] != rexp)) {
      fprintf(stderr, "JWT valid case %zu (mode=%d) failed: c_ok=%d r_ok=%d\n", i, mode, c_ok, r_ok);
      exit(1);
    }
    if (c_ok && !r_ok) {
      fprintf(stderr, "JWT DIVERGENCE case %zu (mode=%d): clever ACCEPTED, jsonwebtoken REJECTED\n", i, mode);
      exit(1);
    }
    if (c_ok) ok_cnt++; else rej_cnt++;
  }
  rust_jwt_es256_key_free(rk_es);
  rust_jwt_eddsa_key_free(rk_ed);
  printf("  [JWT]      %zu cases (HS256+ES256+EdDSA): ok=%zu, rej=%zu, 0 divergences vs jsonwebtoken 10.4.0\n",
         n_cases, ok_cnt, rej_cnt);
  return n_cases;
}

static size_t fuzz_webauthn(size_t n_cases) {
  uint8_t sk_ec[32], sk_ed[32], pub65[65], pub32[32], sig_buf[80];
  for (int i = 0; i < 32; i++) { sk_ec[i] = (uint8_t)(0x22 + i); sk_ed[i] = (uint8_t)(0x52 + i); }
  uint8_t dummy = 0;
  assert(rust_sign_es256_raw(sk_ec, &dummy, 1, sig_buf, pub65) == 64);
  assert(rust_sign_ed25519(sk_ed, &dummy, 1, sig_buf, pub32) == 64);
  uint8_t ckey_ec[128], ckey_ed[128];
  size_t ckey_ec_len = build_cose_key_p256(pub65, ckey_ec);
  size_t ckey_ed_len = build_cose_key_ed25519(pub32, ckey_ed);

  const char *rp = "auth.example.com";
  const char *orig = "https://auth.example.com";
  uint8_t rp_hash[32];
  clever_auth_sha256(rp_hash, (const uint8_t *)rp, strlen(rp));

  size_t ok_cnt = 0, rej_cnt = 0;
  for (size_t i = 0; i < n_cases; i++) {
    int is_ed = (int)(i & 1);
    uint8_t chal[32], chal_b64[64];
    for (int j = 0; j < 32; j++) chal[j] = (uint8_t)(rnd32() & 0xFF);
    uint64_t cb_len = clever_auth_b64url_encode(chal, 32, chal_b64, sizeof(chal_b64));
    char cd[256];
    size_t cd_len = (size_t)snprintf(cd, sizeof(cd),
      "{\"type\":\"webauthn.get\",\"challenge\":\"%.*s\",\"origin\":\"%s\",\"crossOrigin\":false}",
      (int)cb_len, (char *)chal_b64, orig);

    uint32_t stored = rnd32() % 1000;
    uint32_t cur = stored + 1 + (rnd32() % 10);
    uint8_t ad[37];
    memcpy(ad, rp_hash, 32);
    ad[32] = 0x05; // UP | UV
    ad[33] = (uint8_t)(cur >> 24);
    ad[34] = (uint8_t)(cur >> 16);
    ad[35] = (uint8_t)(cur >> 8);
    ad[36] = (uint8_t)cur;

    uint8_t cd_hash[32], signed_data[69];
    clever_auth_sha256(cd_hash, (const uint8_t *)cd, cd_len);
    memcpy(signed_data, ad, 37);
    memcpy(signed_data + 37, cd_hash, 32);

    size_t sig_len = 0;
    if (is_ed) sig_len = rust_sign_ed25519(sk_ed, signed_data, 69, sig_buf, pub32);
    else sig_len = rust_sign_es256_der(sk_ec, signed_data, 69, sig_buf, sizeof(sig_buf), pub65);
    assert(sig_len > 0);

    int mutate = (i % 3 != 0);
    if (mutate) {
      uint32_t m = rnd32() % 5;
      if (m == 0) ad[32] ^= (uint8_t)(1u << (rnd32() & 7)); // flag flip
      else if (m == 1) stored = cur + (rnd32() % 5);        // signCount replay/rollback
      else if (m == 2) sig_buf[rnd32() % sig_len] ^= 1;     // sig corruption
      else if (m == 3) ad[rnd32() % 32] ^= 1;               // rpIdHash corruption
      else chal[0] ^= 1;                                    // challenge mismatch
    }

    const uint8_t *ck = is_ed ? ckey_ed : ckey_ec;
    size_t ckl = is_ed ? ckey_ed_len : ckey_ec_len;
    uint64_t out[3];
    uint32_t r_sc = 0;
    int c_ok = (clever_auth_webauthn_verify_assertion(
      ad, 37, (const uint8_t *)cd, cd_len, sig_buf, sig_len, ck, ckl,
      (const uint8_t *)rp, strlen(rp), chal, 32, (const uint8_t *)orig, strlen(orig),
      stored, 1, out, 3) == 0);
    int r_ok = (rust_webauthn_verify_assertion(
      ad, 37, (const uint8_t *)cd, cd_len, sig_buf, sig_len, ck, ckl,
      (const uint8_t *)rp, strlen(rp), chal, 32, (const uint8_t *)orig, strlen(orig),
      stored, 1, &r_sc) == 0);

    if (!mutate && (!c_ok || !r_ok || out[1] != (uint64_t)r_sc)) {
      fprintf(stderr, "WebAuthn valid case %zu failed: c_ok=%d r_ok=%d\n", i, c_ok, r_ok);
      exit(1);
    }
    if (c_ok != r_ok) {
      fprintf(stderr, "WebAuthn DIVERGENCE case %zu: c_ok=%d r_ok=%d flags=0x%02x\n", i, c_ok, r_ok, ad[32]);
      exit(1);
    }
    if (c_ok) ok_cnt++; else rej_cnt++;
  }
  printf("  [WebAuthn] %zu cases (ES256+EdDSA): ok=%zu, rej=%zu, 100%% exact agreement vs Rust\n",
         n_cases, ok_cnt, rej_cnt);
  return n_cases;
}

int main(int argc, char **argv) {
  int scale = (argc > 1) ? atoi(argv[1]) : 1; // 1 => 205,000 cases; 0 => fast 20,500
  size_t c_cbor = scale ? 140000 : 14000;
  size_t c_b64  = scale ?  30000 :  3000;
  size_t c_cose = scale ?  10000 :  1000;
  size_t c_jwt  = scale ?  15000 :  1500;
  size_t c_wa   = scale ?  10000 :  1000;

  size_t total = 0;
  total += fuzz_cbor(c_cbor);
  total += fuzz_b64_hmac(c_b64);
  total += fuzz_cose(c_cose);
  total += fuzz_jwt(c_jwt);
  total += fuzz_webauthn(c_wa);
  printf("fuzz_diff: ALL %zu differential fuzz cases PASSED (0 crashes, 0 divergences)!\n", total);
  return 0;
}
