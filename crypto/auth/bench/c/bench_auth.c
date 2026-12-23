// Fair 11-round paired head-to-head native benchmark for clever-auth:
//   CleverLang (-O3 -mcpu=native) vs Rust (-C target-cpu=native, fat LTO, opt-level=3) & OpenSSL 4.1.0:
//     - CBOR decode/validate (140 B) vs ciborium 0.2.2 (Cursor::new) & ciborium-ll 0.2.2 (0-alloc)
//     - COSE_Sign1 ES256 & EdDSA verify vs coset 0.3.8 + p256 / ed25519-dalek
//     - JWT HS256 (Secret<..>), ES256, EdDSA verify vs jsonwebtoken 10.4.0 (rust_crypto, prepared DecodingKey+Validation)
//     - Full WebAuthn Assertion ES256 (DER) & EdDSA verify vs Rust stack
//     - P-256 ECDSA (DER) + SHA-256 verify vs OpenSSL 4.1.0 (pre-built EVP_PKEY, reused EVP_MD_CTX)
//   Verifies exact agreement BEFORE timing, genuinely alternates round order (r % 2), reports median us/op & ratio.
#include <assert.h>
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "clever_auth.h"
#include "rust_auth.h"

#ifdef BENCH_CYCLES
// -DBENCH_CYCLES (macOS): this process's CPU cycles instead of wall time, for a loaded host.
#define UNIT "kcyc"  // thousands of cycles per operation
#include <libproc.h>
#include <sys/resource.h>
#include <unistd.h>
static inline uint64_t now_ns(void) {
  struct rusage_info_v4 ri;
  assert(proc_pid_rusage(getpid(), RUSAGE_INFO_V4, (rusage_info_t *)&ri) == 0);
  return ri.ri_cycles;
}
#else
#define UNIT "us"
static inline uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}
#endif

static int cmp_double(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

static double median(double *arr, int n) {
  double tmp[64];
  memcpy(tmp, arr, (size_t)n * sizeof(double));
  qsort(tmp, (size_t)n, sizeof(double), cmp_double);
  return (n & 1) ? tmp[n / 2] : 0.5 * (tmp[n / 2 - 1] + tmp[n / 2]);
}

static volatile uint64_t g_sink = 0;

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

typedef struct {
  const char *name;
  const char *vs;
  int iters;
  uint64_t (*run_clever)(int iters);
  uint64_t (*run_rust)(int iters);
} BenchCase;

// Shared test fixtures
static uint8_t g_cbor_doc[512];
static size_t  g_cbor_len = 0;

static uint8_t g_ckey_ec[128], g_ckey_ed[128];
static size_t  g_ckey_ec_len, g_ckey_ed_len;
static uint8_t g_cose_es[256], g_cose_ed[256];
static size_t  g_cose_es_len, g_cose_ed_len;
static const uint8_t g_aad[] = "cose-bench-aad";

static uint8_t g_hkey[32], g_pub65[65], g_pub32[32];
static void   *g_rv_hs = NULL, *g_rv_es = NULL, *g_rv_ed = NULL;
static EVP_PKEY *g_ossl_p256 = NULL, *g_ossl_ed = NULL;
static EVP_MD_CTX *g_ossl_ctx_ec = NULL, *g_ossl_ctx_ed = NULL;
static uint8_t g_wa_signed[69];
static uint8_t g_jwt_hs[512], g_jwt_es[512], g_jwt_ed[512];
static size_t  g_jwt_hs_len, g_jwt_es_len, g_jwt_ed_len;

static uint8_t g_wa_ad[37], g_wa_cd[256], g_wa_chal[32], g_wa_sig_ec[80], g_wa_sig_ed[64];
static size_t  g_wa_cd_len, g_wa_sig_ec_len;
static const char *g_rp = "passkey.example.com";
static const char *g_orig = "https://passkey.example.com";

static void init_fixtures(void) {
  uint8_t sk_ec[32], sk_ed[32], sig64[64];
  for (int i = 0; i < 32; i++) {
    g_hkey[i] = (uint8_t)(0x90 + i);
    sk_ec[i]  = (uint8_t)(0x15 + i);
    sk_ed[i]  = (uint8_t)(0x45 + i);
    g_wa_chal[i] = (uint8_t)(0x70 + i);
  }
  uint8_t d0 = 0;
  assert(rust_sign_es256_raw(sk_ec, &d0, 1, sig64, g_pub65) == 64);
  assert(rust_sign_ed25519(sk_ed, &d0, 1, sig64, g_pub32) == 64);
  g_ckey_ec_len = build_cose_key_p256(g_pub65, g_ckey_ec);
  g_ckey_ed_len = build_cose_key_ed25519(g_pub32, g_ckey_ed);

  // Fixture 1: Realistic 140-byte canonical CBOR WebAuthn/COSE nested map document
  {
    size_t p = 0;
    g_cbor_doc[p++] = 0xa4; // 4-key map: 1: COSE_Key, 2: tstr, 3: array of 4 ints, 4: nested map
    g_cbor_doc[p++] = 0x01;
    memcpy(g_cbor_doc + p, g_ckey_ec, g_ckey_ec_len); p += g_ckey_ec_len;
    g_cbor_doc[p++] = 0x02;
    const char *s = "https://passkey.example.com";
    p += (size_t)clever_auth_cbor_encode_head(g_cbor_doc, sizeof(g_cbor_doc), p, 3, strlen(s));
    memcpy(g_cbor_doc + p, s, strlen(s)); p += strlen(s);
    g_cbor_doc[p++] = 0x03; g_cbor_doc[p++] = 0x84;
    p += (size_t)clever_auth_cbor_encode_uint(g_cbor_doc, sizeof(g_cbor_doc), p, 1700000000ULL);
    p += (size_t)clever_auth_cbor_encode_uint(g_cbor_doc, sizeof(g_cbor_doc), p, 1700003600ULL);
    p += (size_t)clever_auth_cbor_encode_nint(g_cbor_doc, sizeof(g_cbor_doc), p, 6);
    p += (size_t)clever_auth_cbor_encode_nint(g_cbor_doc, sizeof(g_cbor_doc), p, 7);
    g_cbor_doc[p++] = 0x04; g_cbor_doc[p++] = 0xa2;
    g_cbor_doc[p++] = 0x62; g_cbor_doc[p++] = 'r'; g_cbor_doc[p++] = 'p';
    g_cbor_doc[p++] = 0x67; memcpy(g_cbor_doc + p, "example", 7); p += 7;
    g_cbor_doc[p++] = 0x62; g_cbor_doc[p++] = 'u'; g_cbor_doc[p++] = 'v';
    g_cbor_doc[p++] = 0xf5; // true
    g_cbor_len = p;
    assert(g_cbor_len == 140);
    assert(clever_auth_cbor_validate(g_cbor_doc, g_cbor_len, 0) == 0);
    assert(rust_cbor_decode(g_cbor_doc, g_cbor_len) == 0);
  }

  // Fixture 2 & 3: COSE_Sign1 ES256 & EdDSA (64-byte payload + AAD)
  {
    const uint8_t prot_es[3] = {0xa1, 0x01, 0x26};
    const uint8_t prot_ed[3] = {0xa1, 0x01, 0x27};
    const uint8_t pay[] = "{\"sub\":\"user-42\",\"scope\":\"admin read write\",\"nonce\":\"9f8e7d6c5b\"}";
    size_t plen = sizeof(pay) - 1, alen = sizeof(g_aad) - 1;
    uint8_t tbs[256];
    static const uint8_t pfx[12] = {0x84, 0x6a, 'S','i','g','n','a','t','u','r','e','1'};

    for (int is_ed = 0; is_ed < 2; is_ed++) {
      size_t tp = 0;
      memcpy(tbs + tp, pfx, 12); tp += 12;
      tp += (size_t)clever_auth_cbor_encode_head(tbs, sizeof(tbs), tp, 2, 3);
      memcpy(tbs + tp, is_ed ? prot_ed : prot_es, 3); tp += 3;
      tp += (size_t)clever_auth_cbor_encode_head(tbs, sizeof(tbs), tp, 2, alen);
      memcpy(tbs + tp, g_aad, alen); tp += alen;
      tp += (size_t)clever_auth_cbor_encode_head(tbs, sizeof(tbs), tp, 2, plen);
      memcpy(tbs + tp, pay, plen); tp += plen;

      if (is_ed) assert(rust_sign_ed25519(sk_ed, tbs, tp, sig64, g_pub32) == 64);
      else assert(rust_sign_es256_raw(sk_ec, tbs, tp, sig64, g_pub65) == 64);

      uint8_t *dst = is_ed ? g_cose_ed : g_cose_es;
      size_t mp = 0;
      dst[mp++] = 0xd2;
      dst[mp++] = 0x84;
      mp += (size_t)clever_auth_cbor_encode_head(dst, 256, mp, 2, 3);
      memcpy(dst + mp, is_ed ? prot_ed : prot_es, 3); mp += 3;
      dst[mp++] = 0xa0;
      mp += (size_t)clever_auth_cbor_encode_head(dst, 256, mp, 2, plen);
      memcpy(dst + mp, pay, plen); mp += plen;
      mp += (size_t)clever_auth_cbor_encode_head(dst, 256, mp, 2, 64);
      memcpy(dst + mp, sig64, 64); mp += 64;
      if (is_ed) g_cose_ed_len = mp; else g_cose_es_len = mp;
    }
    uint64_t out[3];
    assert(clever_auth_cose_sign1_verify(g_cose_es, g_cose_es_len, g_ckey_ec, g_ckey_ec_len, g_aad, alen, NULL, 0, 1, out, 3) == 0);
    assert(rust_cose_sign1_verify(g_cose_es, g_cose_es_len, g_ckey_ec, g_ckey_ec_len, g_aad, alen) == 0);
    assert(clever_auth_cose_sign1_verify(g_cose_ed, g_cose_ed_len, g_ckey_ed, g_ckey_ed_len, g_aad, alen, NULL, 0, 1, out, 3) == 0);
    assert(rust_cose_sign1_verify(g_cose_ed, g_cose_ed_len, g_ckey_ed, g_ckey_ed_len, g_aad, alen) == 0);
  }

  // Fixture 4, 5, 6: JWT HS256, ES256, EdDSA (prepared DecodingKey + Validation handles for Rust!)
  {
    g_rv_hs = rust_jwt_verifier_new(0, g_hkey, 32, 0, (const uint8_t *)"auth.clever.dev", 15, (const uint8_t *)"api.clever.dev", 14, 0);
    g_rv_es = rust_jwt_verifier_new(1, g_pub65, 65, 0, (const uint8_t *)"auth.clever.dev", 15, (const uint8_t *)"api.clever.dev", 14, 0);
    g_rv_ed = rust_jwt_verifier_new(2, g_pub32, 32, 0, (const uint8_t *)"auth.clever.dev", 15, (const uint8_t *)"api.clever.dev", 14, 0);
    assert(g_rv_hs && g_rv_es && g_rv_ed);
    const char *pay = "{\"iss\":\"auth.clever.dev\",\"aud\":\"api.clever.dev\",\"sub\":\"usr_987654\",\"iat\":1700000000,\"nbf\":1700000000,\"exp\":1900000000}";
    uint8_t pb[256], hb[64], sb[128];
    uint64_t pl = clever_auth_b64url_encode((const uint8_t *)pay, strlen(pay), pb, sizeof(pb));
    const char *hdrs[3] = {"{\"alg\":\"HS256\",\"typ\":\"JWT\"}", "{\"alg\":\"ES256\",\"typ\":\"JWT\"}", "{\"alg\":\"EdDSA\",\"typ\":\"JWT\"}"};
    uint8_t *dsts[3] = {g_jwt_hs, g_jwt_es, g_jwt_ed};
    size_t *lens[3] = {&g_jwt_hs_len, &g_jwt_es_len, &g_jwt_ed_len};
    for (int m = 0; m < 3; m++) {
      uint64_t hl = clever_auth_b64url_encode((const uint8_t *)hdrs[m], strlen(hdrs[m]), hb, sizeof(hb));
      size_t si = (size_t)snprintf((char *)dsts[m], 512, "%.*s.%.*s", (int)hl, (char *)hb, (int)pl, (char *)pb);
      uint64_t sl = 0;
      if (m == 0) {
        uint8_t mac[32];
        clever_auth_hmac_sha256_compute(mac, g_hkey, 32, dsts[m], si);
        sl = clever_auth_b64url_encode(mac, 32, sb, sizeof(sb));
      } else if (m == 1) {
        assert(rust_sign_es256_raw(sk_ec, dsts[m], si, sig64, g_pub65) == 64);
        sl = clever_auth_b64url_encode(sig64, 64, sb, sizeof(sb));
      } else {
        assert(rust_sign_ed25519(sk_ed, dsts[m], si, sig64, g_pub32) == 64);
        sl = clever_auth_b64url_encode(sig64, 64, sb, sizeof(sb));
      }
      dsts[m][si] = '.';
      memcpy(dsts[m] + si + 1, sb, sl);
      *lens[m] = si + 1 + sl;
    }
    uint8_t po[256]; uint64_t cl[5]; uint64_t rexp = 0;
    assert(clever_auth_jwt_verify_hs256(g_jwt_hs, g_jwt_hs_len, g_hkey, 32, 1750000000ULL, 0, (const uint8_t *)"auth.clever.dev", 15, (const uint8_t *)"api.clever.dev", 14, 1, po, sizeof(po), cl, 5) == 0);
    assert(rust_jwt_verifier_verify(g_rv_hs, g_jwt_hs, g_jwt_hs_len, 1750000000ULL, &rexp) == 0 && cl[1] == rexp);
    assert(clever_auth_jwt_verify_es256(g_jwt_es, g_jwt_es_len, g_pub65, 1750000000ULL, 0, (const uint8_t *)"auth.clever.dev", 15, (const uint8_t *)"api.clever.dev", 14, 1, po, sizeof(po), cl, 5) == 0);
    assert(rust_jwt_verifier_verify(g_rv_es, g_jwt_es, g_jwt_es_len, 1750000000ULL, &rexp) == 0 && cl[1] == rexp);
    assert(clever_auth_jwt_verify_eddsa(g_jwt_ed, g_jwt_ed_len, g_pub32, 1750000000ULL, 0, (const uint8_t *)"auth.clever.dev", 15, (const uint8_t *)"api.clever.dev", 14, 1, po, sizeof(po), cl, 5) == 0);
    assert(rust_jwt_verifier_verify(g_rv_ed, g_jwt_ed, g_jwt_ed_len, 1750000000ULL, &rexp) == 0 && cl[1] == rexp);
  }

  // Fixture 7 & 8: WebAuthn Assertion ES256 (DER) & EdDSA + OpenSSL 4.1.0 pre-built EVP_PKEYs
  {
    uint8_t cb[64];
    uint64_t cbl = clever_auth_b64url_encode(g_wa_chal, 32, cb, sizeof(cb));
    g_wa_cd_len = (size_t)snprintf((char *)g_wa_cd, sizeof(g_wa_cd),
      "{\"type\":\"webauthn.get\",\"challenge\":\"%.*s\",\"origin\":\"%s\",\"crossOrigin\":false}",
      (int)cbl, (char *)cb, g_orig);
    clever_auth_sha256(g_wa_ad, (const uint8_t *)g_rp, strlen(g_rp));
    g_wa_ad[32] = 0x1D; // UP|UV|BE|BS
    g_wa_ad[33] = 0; g_wa_ad[34] = 0; g_wa_ad[35] = 0; g_wa_ad[36] = 100;
    uint8_t cdh[32];
    clever_auth_sha256(cdh, g_wa_cd, g_wa_cd_len);
    memcpy(g_wa_signed, g_wa_ad, 37);
    memcpy(g_wa_signed + 37, cdh, 32);
    g_wa_sig_ec_len = rust_sign_es256_der(sk_ec, g_wa_signed, 69, g_wa_sig_ec, sizeof(g_wa_sig_ec), g_pub65);
    assert(rust_sign_ed25519(sk_ed, g_wa_signed, 69, g_wa_sig_ed, g_pub32) == 64);

    // Pre-build OpenSSL 4.1.0 P-256 & Ed25519 EVP_PKEYs + reusable EVP_MD_CTX
    OSSL_PARAM_BLD *bld = OSSL_PARAM_BLD_new();
    assert(bld && OSSL_PARAM_BLD_push_utf8_string(bld, OSSL_PKEY_PARAM_GROUP_NAME, "prime256v1", 0));
    assert(OSSL_PARAM_BLD_push_octet_string(bld, OSSL_PKEY_PARAM_PUB_KEY, g_pub65, 65));
    OSSL_PARAM *params = OSSL_PARAM_BLD_to_param(bld);
    EVP_PKEY_CTX *pctx = EVP_PKEY_CTX_new_from_name(NULL, "EC", NULL);
    assert(params && pctx && EVP_PKEY_fromdata_init(pctx) == 1 && EVP_PKEY_fromdata(pctx, &g_ossl_p256, EVP_PKEY_PUBLIC_KEY, params) == 1);
    EVP_PKEY_CTX_free(pctx); OSSL_PARAM_free(params); OSSL_PARAM_BLD_free(bld);
    g_ossl_ed = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, NULL, g_pub32, 32);
    g_ossl_ctx_ec = EVP_MD_CTX_new();
    g_ossl_ctx_ed = EVP_MD_CTX_new();
    assert(g_ossl_p256 && g_ossl_ed && g_ossl_ctx_ec && g_ossl_ctx_ed);
    assert(EVP_DigestVerifyInit(g_ossl_ctx_ec, NULL, EVP_sha256(), NULL, g_ossl_p256) == 1 &&
           EVP_DigestVerify(g_ossl_ctx_ec, g_wa_sig_ec, g_wa_sig_ec_len, g_wa_signed, 69) == 1);
    assert(EVP_DigestVerifyInit(g_ossl_ctx_ed, NULL, NULL, NULL, g_ossl_ed) == 1 &&
           EVP_DigestVerify(g_ossl_ctx_ed, g_wa_sig_ed, 64, g_wa_signed, 69) == 1);

    uint64_t out[3]; uint32_t rsc = 0;
    assert(clever_auth_webauthn_verify_assertion(g_wa_ad, 37, g_wa_cd, g_wa_cd_len, g_wa_sig_ec, g_wa_sig_ec_len, g_ckey_ec, g_ckey_ec_len, (const uint8_t *)g_rp, strlen(g_rp), g_wa_chal, 32, (const uint8_t *)g_orig, strlen(g_orig), 99, 1, out, 3) == 0);
    assert(rust_webauthn_verify_assertion(g_wa_ad, 37, g_wa_cd, g_wa_cd_len, g_wa_sig_ec, g_wa_sig_ec_len, g_ckey_ec, g_ckey_ec_len, (const uint8_t *)g_rp, strlen(g_rp), g_wa_chal, 32, (const uint8_t *)g_orig, strlen(g_orig), 99, 1, &rsc) == 0 && out[1] == rsc);
    assert(clever_auth_webauthn_verify_assertion(g_wa_ad, 37, g_wa_cd, g_wa_cd_len, g_wa_sig_ed, 64, g_ckey_ed, g_ckey_ed_len, (const uint8_t *)g_rp, strlen(g_rp), g_wa_chal, 32, (const uint8_t *)g_orig, strlen(g_orig), 99, 1, out, 3) == 0);
    assert(rust_webauthn_verify_assertion(g_wa_ad, 37, g_wa_cd, g_wa_cd_len, g_wa_sig_ed, 64, g_ckey_ed, g_ckey_ed_len, (const uint8_t *)g_rp, strlen(g_rp), g_wa_chal, 32, (const uint8_t *)g_orig, strlen(g_orig), 99, 1, &rsc) == 0 && out[1] == rsc);
  }
}

static uint64_t b_cbor_clv(int it) {
  uint64_t acc = 0;
  for (int i = 0; i < it; i++) acc += clever_auth_cbor_validate(g_cbor_doc, g_cbor_len, 0);
  return acc;
}
static uint64_t b_cbor_rs(int it) {
  uint64_t acc = 0;
  for (int i = 0; i < it; i++) acc += (uint64_t)rust_cbor_decode(g_cbor_doc, g_cbor_len);
  return acc;
}
static uint64_t b_cbor_ll_rs(int it) {
  uint64_t acc = 0;
  for (int i = 0; i < it; i++) acc += (uint64_t)rust_cbor_validate_ll(g_cbor_doc, g_cbor_len);
  return acc;
}

static uint64_t b_cose_es_clv(int it) {
  uint64_t acc = 0, out[3];
  for (int i = 0; i < it; i++)
    acc += clever_auth_cose_sign1_verify(g_cose_es, g_cose_es_len, g_ckey_ec, g_ckey_ec_len, g_aad, sizeof(g_aad) - 1, NULL, 0, 1, out, 3);
  return acc;
}
static uint64_t b_cose_es_rs(int it) {
  uint64_t acc = 0;
  for (int i = 0; i < it; i++)
    acc += (uint64_t)rust_cose_sign1_verify(g_cose_es, g_cose_es_len, g_ckey_ec, g_ckey_ec_len, g_aad, sizeof(g_aad) - 1);
  return acc;
}

static uint64_t b_cose_ed_clv(int it) {
  uint64_t acc = 0, out[3];
  for (int i = 0; i < it; i++)
    acc += clever_auth_cose_sign1_verify(g_cose_ed, g_cose_ed_len, g_ckey_ed, g_ckey_ed_len, g_aad, sizeof(g_aad) - 1, NULL, 0, 1, out, 3);
  return acc;
}
static uint64_t b_cose_ed_rs(int it) {
  uint64_t acc = 0;
  for (int i = 0; i < it; i++)
    acc += (uint64_t)rust_cose_sign1_verify(g_cose_ed, g_cose_ed_len, g_ckey_ed, g_ckey_ed_len, g_aad, sizeof(g_aad) - 1);
  return acc;
}

static uint64_t b_jwt_hs_clv(int it) {
  uint64_t acc = 0, cl[5]; uint8_t po[256];
  for (int i = 0; i < it; i++)
    acc += clever_auth_jwt_verify_hs256(g_jwt_hs, g_jwt_hs_len, g_hkey, 32, 1750000000ULL, 0, (const uint8_t *)"auth.clever.dev", 15, (const uint8_t *)"api.clever.dev", 14, 1, po, sizeof(po), cl, 5);
  return acc;
}
static uint64_t b_jwt_hs_rs(int it) {
  uint64_t acc = 0, rexp = 0;
  for (int i = 0; i < it; i++)
    acc += (uint64_t)rust_jwt_verifier_verify(g_rv_hs, g_jwt_hs, g_jwt_hs_len, 1750000000ULL, &rexp);
  return acc;
}

static uint64_t b_jwt_es_clv(int it) {
  uint64_t acc = 0, cl[5]; uint8_t po[256];
  for (int i = 0; i < it; i++)
    acc += clever_auth_jwt_verify_es256(g_jwt_es, g_jwt_es_len, g_pub65, 1750000000ULL, 0, (const uint8_t *)"auth.clever.dev", 15, (const uint8_t *)"api.clever.dev", 14, 1, po, sizeof(po), cl, 5);
  return acc;
}
static uint64_t b_jwt_es_rs(int it) {
  uint64_t acc = 0, rexp = 0;
  for (int i = 0; i < it; i++)
    acc += (uint64_t)rust_jwt_verifier_verify(g_rv_es, g_jwt_es, g_jwt_es_len, 1750000000ULL, &rexp);
  return acc;
}

static uint64_t b_jwt_ed_clv(int it) {
  uint64_t acc = 0, cl[5]; uint8_t po[256];
  for (int i = 0; i < it; i++)
    acc += clever_auth_jwt_verify_eddsa(g_jwt_ed, g_jwt_ed_len, g_pub32, 1750000000ULL, 0, (const uint8_t *)"auth.clever.dev", 15, (const uint8_t *)"api.clever.dev", 14, 1, po, sizeof(po), cl, 5);
  return acc;
}
static uint64_t b_jwt_ed_rs(int it) {
  uint64_t acc = 0, rexp = 0;
  for (int i = 0; i < it; i++)
    acc += (uint64_t)rust_jwt_verifier_verify(g_rv_ed, g_jwt_ed, g_jwt_ed_len, 1750000000ULL, &rexp);
  return acc;
}

static uint64_t b_wa_es_ossl(int it) {
  uint64_t acc = 0;
  for (int i = 0; i < it; i++) {
    int ok = (EVP_DigestVerifyInit(g_ossl_ctx_ec, NULL, EVP_sha256(), NULL, g_ossl_p256) == 1 &&
              EVP_DigestVerify(g_ossl_ctx_ec, g_wa_sig_ec, g_wa_sig_ec_len, g_wa_signed, 69) == 1);
    acc += (uint64_t)(ok ? 0 : 1);
  }
  return acc;
}

static uint64_t b_wa_ed_ossl(int it) {
  uint64_t acc = 0;
  for (int i = 0; i < it; i++) {
    int ok = (EVP_DigestVerifyInit(g_ossl_ctx_ed, NULL, NULL, NULL, g_ossl_ed) == 1 &&
              EVP_DigestVerify(g_ossl_ctx_ed, g_wa_sig_ed, 64, g_wa_signed, 69) == 1);
    acc += (uint64_t)(ok ? 0 : 1);
  }
  return acc;
}

static uint64_t b_wa_es_clv(int it) {
  uint64_t acc = 0, out[3];
  for (int i = 0; i < it; i++)
    acc += clever_auth_webauthn_verify_assertion(g_wa_ad, 37, g_wa_cd, g_wa_cd_len, g_wa_sig_ec, g_wa_sig_ec_len, g_ckey_ec, g_ckey_ec_len, (const uint8_t *)g_rp, strlen(g_rp), g_wa_chal, 32, (const uint8_t *)g_orig, strlen(g_orig), 99, 1, out, 3);
  return acc;
}
static uint64_t b_wa_es_rs(int it) {
  uint64_t acc = 0; uint32_t sc = 0;
  for (int i = 0; i < it; i++)
    acc += (uint64_t)rust_webauthn_verify_assertion(g_wa_ad, 37, g_wa_cd, g_wa_cd_len, g_wa_sig_ec, g_wa_sig_ec_len, g_ckey_ec, g_ckey_ec_len, (const uint8_t *)g_rp, strlen(g_rp), g_wa_chal, 32, (const uint8_t *)g_orig, strlen(g_orig), 99, 1, &sc);
  return acc;
}

static uint64_t b_wa_ed_clv(int it) {
  uint64_t acc = 0, out[3];
  for (int i = 0; i < it; i++)
    acc += clever_auth_webauthn_verify_assertion(g_wa_ad, 37, g_wa_cd, g_wa_cd_len, g_wa_sig_ed, 64, g_ckey_ed, g_ckey_ed_len, (const uint8_t *)g_rp, strlen(g_rp), g_wa_chal, 32, (const uint8_t *)g_orig, strlen(g_orig), 99, 1, out, 3);
  return acc;
}
static uint64_t b_wa_ed_rs(int it) {
  uint64_t acc = 0; uint32_t sc = 0;
  for (int i = 0; i < it; i++)
    acc += (uint64_t)rust_webauthn_verify_assertion(g_wa_ad, 37, g_wa_cd, g_wa_cd_len, g_wa_sig_ed, 64, g_ckey_ed, g_ckey_ed_len, (const uint8_t *)g_rp, strlen(g_rp), g_wa_chal, 32, (const uint8_t *)g_orig, strlen(g_orig), 99, 1, &sc);
  return acc;
}

int main(int argc, char **argv) {
  int rounds = (argc > 1) ? atoi(argv[1]) : 11;
  if (rounds < 1 || rounds > 64) rounds = 11;
  init_fixtures();

  BenchCase cases[] = {
    {"CBOR Validate vs Value (140B)", "ciborium 0.2.2 (Cursor)",     50000, b_cbor_clv,    b_cbor_rs},
    {"CBOR Validate vs Wire (140B)",  "ciborium-ll 0.2.2 (0-alloc)", 50000, b_cbor_clv,    b_cbor_ll_rs},
    {"COSE_Sign1 ES256 Verify",       "coset 0.3.8 + p256",           1000, b_cose_es_clv, b_cose_es_rs},
    {"COSE_Sign1 EdDSA Verify",       "coset 0.3.8 + ed25519-dalek",  1000, b_cose_ed_clv, b_cose_ed_rs},
    {"JWT HS256 Verify (Secret CT)",  "jsonwebtoken 10.4.0 (prep)",  20000, b_jwt_hs_clv,  b_jwt_hs_rs},
    {"JWT ES256 Verify",              "jsonwebtoken 10.4.0 (prep)",   1000, b_jwt_es_clv,  b_jwt_es_rs},
    {"JWT EdDSA Verify",              "jsonwebtoken 10.4.0 (prep)",   1000, b_jwt_ed_clv,  b_jwt_ed_rs},
    {"WebAuthn Assertion (ES256)",    "Rust (coset+serde+p256)",      1000, b_wa_es_clv,   b_wa_es_rs},
    {"WebAuthn Assertion (EdDSA)",    "Rust (coset+serde+dalek)",     1000, b_wa_ed_clv,   b_wa_ed_rs},
    {"WebAuthn ES256 vs OpenSSL*",    "OpenSSL 4.1.0 (sig only)",     1000, b_wa_es_clv,   b_wa_es_ossl},
    {"WebAuthn EdDSA vs OpenSSL*",    "OpenSSL 4.1.0 (sig only)",     1000, b_wa_ed_clv,   b_wa_ed_ossl},
  };
  int n = (int)(sizeof(cases) / sizeof(cases[0]));

  printf("Native Paired Benchmark (%d alternating rounds; Clever -O3 -mcpu=native vs Rust -C target-cpu=native LTO & OpenSSL 4.1.0)\n", rounds);
  printf("%-30s %-28s %12s %12s %10s\n", "Workload", "Baseline", "Clever (" UNIT ")", "Base (" UNIT ")", "Speedup");
  printf("-------------------------------------------------------------------------------------------------\n");

  for (int c = 0; c < n; c++) {
    // Warmup + exactness check
    uint64_t w1 = cases[c].run_clever(10);
    uint64_t w2 = cases[c].run_rust(10);
    assert(w1 == 0 && w2 == 0);
    g_sink += w1 + w2;

    double clv_us[64], rs_us[64];
    for (int r = 0; r < rounds; r++) {
      if ((r & 1) == 0) {
        uint64_t t0 = now_ns(); g_sink += cases[c].run_clever(cases[c].iters); uint64_t t1 = now_ns();
        uint64_t t2 = now_ns(); g_sink += cases[c].run_rust(cases[c].iters);   uint64_t t3 = now_ns();
        clv_us[r] = (double)(t1 - t0) / (1000.0 * cases[c].iters);
        rs_us[r]  = (double)(t3 - t2) / (1000.0 * cases[c].iters);
      } else {
        uint64_t t2 = now_ns(); g_sink += cases[c].run_rust(cases[c].iters);   uint64_t t3 = now_ns();
        uint64_t t0 = now_ns(); g_sink += cases[c].run_clever(cases[c].iters); uint64_t t1 = now_ns();
        clv_us[r] = (double)(t1 - t0) / (1000.0 * cases[c].iters);
        rs_us[r]  = (double)(t3 - t2) / (1000.0 * cases[c].iters);
      }
    }
    double m_clv = median(clv_us, rounds);
    double m_rs  = median(rs_us, rounds);
    double ratio = m_rs / m_clv;
    printf("%-30s %-28s %10.3f " UNIT " %10.3f " UNIT " %9.2fx\n",
           cases[c].name, cases[c].vs, m_clv, m_rs, ratio);
  }

  rust_jwt_verifier_free(g_rv_hs);
  rust_jwt_verifier_free(g_rv_es);
  rust_jwt_verifier_free(g_rv_ed);
  EVP_MD_CTX_free(g_ossl_ctx_ec);
  EVP_MD_CTX_free(g_ossl_ctx_ed);
  EVP_PKEY_free(g_ossl_p256);
  EVP_PKEY_free(g_ossl_ed);
  return 0;
}
