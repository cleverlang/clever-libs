// Comprehensive official RFC & attack-vector test suite for clever-auth:
//   - RFC 8949 Appendix A Deterministic & CTAP2 Canonical CBOR + duplicate/unsorted/non-minimal attacks
//   - RFC 4648 §5 Canonical Base64url + trailing-bit malleability attacks
//   - RFC 4231 HMAC-SHA256 KATs (constant-time Secret<..>)
//   - RFC 9052 / 9053 COSE_Key & COSE_Sign1 (ES256 & EdDSA) + auth-bypass attacks
//   - RFC 7515 Appendix A.1 (HS256) & A.3 (ES256) + RFC 8037 (EdDSA) + RFC 7519 JWT claim/attack vectors
//   - WebAuthn / FIDO2 Level 2/3 AuthenticatorData & Assertion vectors (ES256 DER & EdDSA) + attacks
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clever_auth.h"
#include "rust_auth.h"

#define E_OK              0ULL
#define E_TRUNCATED       1ULL
#define E_TRAILING        2ULL
#define E_INDEFINITE      3ULL
#define E_NON_CANONICAL   4ULL
#define E_UNSORTED_KEYS   5ULL
#define E_DUPLICATE_KEY   6ULL
#define E_DEPTH           7ULL
#define E_CAPACITY        8ULL
#define E_BAD_TYPE        9ULL
#define E_BAD_UTF8        10ULL
#define E_BAD_BASE64      11ULL
#define E_BAD_JSON        12ULL
#define E_BAD_HEADER      13ULL
#define E_ALG_NONE        14ULL
#define E_ALG_MISMATCH    15ULL
#define E_KEY_MISMATCH    16ULL
#define E_BAD_SIG         17ULL
#define E_EXPIRED         18ULL
#define E_NOT_YET_VALID   19ULL
#define E_BAD_ISS         20ULL
#define E_BAD_AUD         21ULL
#define E_BAD_CRIT        22ULL
#define E_BAD_RP_ID       23ULL
#define E_BAD_FLAGS       24ULL
#define E_SIGN_COUNT      25ULL
#define E_BAD_CHALLENGE   26ULL
#define E_BAD_ORIGIN      27ULL
#define E_BAD_AUTH_TYPE   28ULL
#define E_BAD_KEY         29ULL
#define E_UNSUPPORTED     30ULL
#define E_BAD_IAT         31ULL

#define CBOR_F_RFC8949_DET 0ULL
#define CBOR_F_CTAP2       1ULL
#define COSE_F_DEFAULT     0ULL
#define COSE_F_REQUIRE_TAG 1ULL
#define COSE_F_DETACHED    4ULL
#define JWT_F_DEFAULT      0ULL
#define JWT_F_REQUIRE_EXP  1ULL
#define JWT_F_CHECK_IAT    2ULL
#define JWT_F_IGNORE_EXP   4ULL
#define WA_F_DEFAULT       0ULL
#define WA_F_REQUIRE_UV    1ULL
#define WA_F_REQUIRE_SC    2ULL
#define WA_F_ALLOW_CROSS   4ULL

static int g_checks = 0;

#define CHECK(cond) do { \
  if (!(cond)) { \
    fprintf(stderr, "FAIL at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    exit(1); \
  } \
  g_checks++; \
} while (0)

static size_t from_hex(const char *hex, uint8_t *out, size_t cap) {
  size_t n = strlen(hex);
  assert((n % 2) == 0 && (n / 2) <= cap);
  for (size_t i = 0; i < n / 2; i++) {
    unsigned int v = 0;
    sscanf(hex + 2 * i, "%02x", &v);
    out[i] = (uint8_t)v;
  }
  return n / 2;
}

static void check_cbor_ok(const char *hex, uint64_t flags) {
  uint8_t buf[512];
  size_t n = from_hex(hex, buf, sizeof(buf));
  uint64_t r = clever_auth_cbor_validate(buf, n, flags);
  if (clever_auth_is_error(r)) {
    fprintf(stderr, "CBOR expected OK for %s (flags=%llu), got err=%llu\n",
            hex, (unsigned long long)flags, (unsigned long long)clever_auth_error_code(r));
    exit(1);
  }
  g_checks++;
}

static void check_cbor_err(const char *hex, uint64_t flags, uint64_t want_err) {
  uint8_t buf[512];
  size_t n = from_hex(hex, buf, sizeof(buf));
  uint64_t r = clever_auth_cbor_validate(buf, n, flags);
  if (!clever_auth_is_error(r) || (want_err != 0 && clever_auth_error_code(r) != want_err)) {
    fprintf(stderr, "CBOR expected err=%llu for %s (flags=%llu), got is_err=%d code=%llu\n",
            (unsigned long long)want_err, hex, (unsigned long long)flags,
            (int)clever_auth_is_error(r), (unsigned long long)clever_auth_error_code(r));
    exit(1);
  }
  g_checks++;
}

// Build CTAP2 canonical COSE_Key for EC2 P-256 (pub65 = 04 || x || y)
static size_t build_cose_key_p256(const uint8_t pub65[65], uint8_t *out) {
  // Map of 5 entries sorted canonically: 1:2, 3:-7, -1:1, -2:bstr(x), -3:bstr(y)
  size_t p = 0;
  out[p++] = 0xa5;
  out[p++] = 0x01; out[p++] = 0x02; // 1 (kty): 2 (EC2)
  out[p++] = 0x03; out[p++] = 0x26; // 3 (alg): -7 (ES256)
  out[p++] = 0x20; out[p++] = 0x01; // -1 (crv): 1 (P-256)
  out[p++] = 0x21; out[p++] = 0x58; out[p++] = 0x20; // -2 (x): 32 bytes
  memcpy(out + p, pub65 + 1, 32); p += 32;
  out[p++] = 0x22; out[p++] = 0x58; out[p++] = 0x20; // -3 (y): 32 bytes
  memcpy(out + p, pub65 + 33, 32); p += 32;
  return p;
}

// Build CTAP2 canonical COSE_Key for OKP Ed25519 (pub32)
static size_t build_cose_key_ed25519(const uint8_t pub32[32], uint8_t *out) {
  // Map of 4 entries sorted canonically: 1:1, 3:-8, -1:6, -2:bstr(x)
  size_t p = 0;
  out[p++] = 0xa4;
  out[p++] = 0x01; out[p++] = 0x01; // 1 (kty): 1 (OKP)
  out[p++] = 0x03; out[p++] = 0x27; // 3 (alg): -8 (EdDSA)
  out[p++] = 0x20; out[p++] = 0x06; // -1 (crv): 6 (Ed25519)
  out[p++] = 0x21; out[p++] = 0x58; out[p++] = 0x20; // -2 (x): 32 bytes
  memcpy(out + p, pub32, 32); p += 32;
  return p;
}

// Build COSE_Sign1 Sig_structure = ["Signature1", prot, aad, payload]
static size_t build_sig_structure(const uint8_t *prot, size_t prot_len,
                                  const uint8_t *aad, size_t aad_len,
                                  const uint8_t *pay, size_t pay_len,
                                  uint8_t *out, size_t cap) {
  size_t p = 0;
  static const uint8_t prefix[12] = {0x84, 0x6a, 'S','i','g','n','a','t','u','r','e','1'};
  memcpy(out + p, prefix, 12); p += 12;
  uint64_t w = clever_auth_cbor_encode_head(out, cap, p, 2, prot_len);
  CHECK(!clever_auth_is_error(w)); p += w;
  memcpy(out + p, prot, prot_len); p += prot_len;
  w = clever_auth_cbor_encode_head(out, cap, p, 2, aad_len);
  CHECK(!clever_auth_is_error(w)); p += w;
  if (aad_len) { memcpy(out + p, aad, aad_len); p += aad_len; }
  w = clever_auth_cbor_encode_head(out, cap, p, 2, pay_len);
  CHECK(!clever_auth_is_error(w)); p += w;
  if (pay_len) { memcpy(out + p, pay, pay_len); p += pay_len; }
  return p;
}

static size_t build_cose_sign1(int tagged, const uint8_t *prot, size_t prot_len,
                               const uint8_t *unprot, size_t unprot_len,
                               const uint8_t *pay, size_t pay_len, int detached,
                               const uint8_t sig64[64], uint8_t *out, size_t cap) {
  size_t p = 0;
  if (tagged) out[p++] = 0xd2; // Tag 18
  out[p++] = 0x84; // 4-element array
  uint64_t w = clever_auth_cbor_encode_head(out, cap, p, 2, prot_len);
  CHECK(!clever_auth_is_error(w)); p += w;
  memcpy(out + p, prot, prot_len); p += prot_len;
  memcpy(out + p, unprot, unprot_len); p += unprot_len;
  if (detached) {
    out[p++] = 0xf6; // null
  } else {
    w = clever_auth_cbor_encode_head(out, cap, p, 2, pay_len);
    CHECK(!clever_auth_is_error(w)); p += w;
    if (pay_len) { memcpy(out + p, pay, pay_len); p += pay_len; }
  }
  w = clever_auth_cbor_encode_head(out, cap, p, 2, 64);
  CHECK(!clever_auth_is_error(w)); p += w;
  memcpy(out + p, sig64, 64); p += 64;
  return p;
}

static void test_cbor_rfc8949(void) {
  // RFC 8949 Appendix A valid deterministic CBOR items
  const char *valid_det[] = {
    "00", "01", "0a", "17", "1818", "1819", "1864", "1903e8", "1a000f4240",
    "1b000000e8d4a51000", "1bffffffffffffffff",
    "20", "29", "3863", "3903e7", "3bffffffffffffffff",
    "f4", "f5", "f6", "f7", "f0", "f8ff",
    "f90000", "f98000", "f93c00", "fb3ff199999999999a", "f93e00", "f97bff",
    "fa47c35000", "fa7f7fffff", "fb7e37e43c8800759c", "f90001", "f90400",
    "f9c400", "fbc010666666666666", "f97c00", "f97e00", "f9fc00",
    "40", "4401020304",
    "60", "6161", "6449455446", "62225c", "62c3bc", "63e6b0b4", "64f0908591",
    "80", "83010203", "8301820203820405",
    "a0", "a201020304", "a26161016162820203",
    "a56161614161626142616361436164614461656145",
    "d28443a10126a0405840" // tag 18 handled separately below
  };
  for (size_t i = 0; i < sizeof(valid_det) / sizeof(valid_det[0]) - 1; i++) {
    check_cbor_ok(valid_det[i], CBOR_F_RFC8949_DET);
  }
  // Tag 18 valid in RFC8949_DET, rejected in strict CTAP2
  check_cbor_ok("d200", CBOR_F_RFC8949_DET);
  check_cbor_err("d200", CBOR_F_CTAP2, E_BAD_TYPE);

  // Classic RFC 8949 vs CTAP2 key ordering separation: key -1 (0x20) vs key 24 (0x18 0x18)
  check_cbor_ok("a21818012002", CBOR_F_RFC8949_DET);  // 0x1818 < 0x20 in RFC8949
  check_cbor_err("a22002181801", CBOR_F_RFC8949_DET, E_UNSORTED_KEYS);
  check_cbor_ok("a22002181801", CBOR_F_CTAP2);        // len(0x20)=1 < len(0x1818)=2 in CTAP2
  check_cbor_err("a21818012002", CBOR_F_CTAP2, E_UNSORTED_KEYS);

  // Duplicate map keys (auth-bypass attack vectors!)
  check_cbor_err("a201020103", CBOR_F_RFC8949_DET, E_DUPLICATE_KEY);
  check_cbor_err("a201020103", CBOR_F_CTAP2, E_DUPLICATE_KEY);
  check_cbor_err("a2616101616102", CBOR_F_RFC8949_DET, E_DUPLICATE_KEY);
  check_cbor_err("a101a201020103", CBOR_F_RFC8949_DET, E_DUPLICATE_KEY); // nested duplicate!

  // Non-minimal integers & lengths
  check_cbor_err("1800", CBOR_F_RFC8949_DET, E_NON_CANONICAL);
  check_cbor_err("1817", CBOR_F_RFC8949_DET, E_NON_CANONICAL);
  check_cbor_err("1900ff", CBOR_F_RFC8949_DET, E_NON_CANONICAL);
  check_cbor_err("1a0000ffff", CBOR_F_RFC8949_DET, E_NON_CANONICAL);
  check_cbor_err("1b00000000ffffffff", CBOR_F_RFC8949_DET, E_NON_CANONICAL);
  check_cbor_err("5801aa", CBOR_F_RFC8949_DET, E_NON_CANONICAL); // non-minimal bstr length 1

  // Indefinite lengths & stray break
  check_cbor_err("5fff", CBOR_F_RFC8949_DET, E_INDEFINITE);
  check_cbor_err("7fff", CBOR_F_RFC8949_DET, E_INDEFINITE);
  check_cbor_err("9fff", CBOR_F_RFC8949_DET, E_INDEFINITE);
  check_cbor_err("bfff", CBOR_F_RFC8949_DET, E_INDEFINITE);
  check_cbor_err("ff",   CBOR_F_RFC8949_DET, E_INDEFINITE);

  // Non-canonical floats & NaN
  check_cbor_err("fa00000000", CBOR_F_RFC8949_DET, E_NON_CANONICAL);         // f32 0.0
  check_cbor_err("fa3f800000", CBOR_F_RFC8949_DET, E_NON_CANONICAL);         // f32 1.0
  check_cbor_err("fb3ff0000000000000", CBOR_F_RFC8949_DET, E_NON_CANONICAL); // f64 1.0
  check_cbor_err("f97e01", CBOR_F_RFC8949_DET, E_NON_CANONICAL);             // non-canonical NaN
  check_cbor_err("fa7fc00000", CBOR_F_RFC8949_DET, E_NON_CANONICAL);         // f32 NaN

  // Invalid simple values, reserved ai, invalid UTF-8, trailing garbage, truncated, max depth
  check_cbor_err("f814", CBOR_F_RFC8949_DET, E_NON_CANONICAL);
  check_cbor_err("1c", CBOR_F_RFC8949_DET, E_NON_CANONICAL);
  check_cbor_err("62c0af", CBOR_F_RFC8949_DET, E_BAD_UTF8);       // overlong UTF-8
  check_cbor_err("63eda080", CBOR_F_RFC8949_DET, E_BAD_UTF8);     // UTF-16 surrogate
  check_cbor_err("64f4908080", CBOR_F_RFC8949_DET, E_BAD_UTF8);   // > U+10FFFF
  check_cbor_err("0000", CBOR_F_RFC8949_DET, E_TRAILING);
  check_cbor_err("18", CBOR_F_RFC8949_DET, E_TRUNCATED);
  {
    uint8_t deep[40];
    for (int i = 0; i < 33; i++) deep[i] = 0x81;
    deep[33] = 0x00;
    uint64_t r = clever_auth_cbor_validate(deep, 34, CBOR_F_RFC8949_DET);
    CHECK(clever_auth_is_error(r) && clever_auth_error_code(r) == E_DEPTH);
    // Depth 32 exact should succeed
    for (int i = 0; i < 32; i++) deep[i] = 0x81;
    deep[32] = 0x00;
    CHECK(!clever_auth_is_error(clever_auth_cbor_validate(deep, 33, CBOR_F_RFC8949_DET)));
  }

  // CBOR encoder + map lookup tests
  uint8_t enc[16];
  CHECK(clever_auth_cbor_encode_uint(enc, sizeof(enc), 0, 23) == 1 && enc[0] == 0x17);
  CHECK(clever_auth_cbor_encode_uint(enc, sizeof(enc), 0, 24) == 2 && enc[0] == 0x18 && enc[1] == 0x18);
  CHECK(clever_auth_cbor_encode_uint(enc, sizeof(enc), 0, 1000) == 3 && enc[0] == 0x19 && enc[1] == 0x03 && enc[2] == 0xe8);
  CHECK(clever_auth_cbor_encode_nint(enc, sizeof(enc), 0, 6) == 1 && enc[0] == 0x26); // -7

  uint8_t map[16];
  size_t mn = from_hex("a201020304", map, sizeof(map));
  uint64_t span[2] = {0, 0};
  CHECK(clever_auth_cbor_map_find_int(map, mn, false, 3, CBOR_F_RFC8949_DET, span, 2) == 1);
  CHECK(span[0] == 4 && span[1] == 5 && map[span[0]] == 0x04);
}

static void test_b64url_and_hmac(void) {
  // RFC 4648 base64url roundtrip
  const char *inputs[] = {"", "f", "fo", "foo", "foob", "fooba", "foobar"};
  const char *expect[] = {"", "Zg", "Zm8", "Zm9v", "Zm9vYg", "Zm9vYmE", "Zm9vYmFy"};
  uint8_t out[64], back[64];
  for (size_t i = 0; i < 7; i++) {
    uint64_t n = clever_auth_b64url_encode((const uint8_t *)inputs[i], strlen(inputs[i]), out, sizeof(out));
    CHECK(n == strlen(expect[i]) && memcmp(out, expect[i], n) == 0);
    uint64_t m = clever_auth_b64url_decode(out, n, back, sizeof(back));
    CHECK(m == strlen(inputs[i]) && memcmp(back, inputs[i], m) == 0);
  }
  // Canonical trailing-bit rejections & padding/std rejections
  const char *bad_b64[] = {"Zg==", "Zh", "Zm9", "A", "ab+c", "ab/c", "ab c", "Zm9v\n"};
  for (size_t i = 0; i < sizeof(bad_b64) / sizeof(bad_b64[0]); i++) {
    uint64_t r = clever_auth_b64url_decode((const uint8_t *)bad_b64[i], strlen(bad_b64[i]), back, sizeof(back));
    CHECK(clever_auth_is_error(r) && clever_auth_error_code(r) == E_BAD_BASE64);
  }

  // RFC 4231 HMAC-SHA256 Test Case 1, 2, 6 (>64-byte key!)
  {
    uint8_t k1[20]; memset(k1, 0x0b, 20);
    const char *d1 = "Hi There";
    uint8_t exp1[32], got[32];
    from_hex("b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7", exp1, 32);
    clever_auth_hmac_sha256_compute(got, k1, 20, (const uint8_t *)d1, 8);
    CHECK(memcmp(got, exp1, 32) == 0);
    CHECK(clever_auth_hmac_sha256_verify(k1, 20, (const uint8_t *)d1, 8, exp1));
    exp1[31] ^= 1;
    CHECK(!clever_auth_hmac_sha256_verify(k1, 20, (const uint8_t *)d1, 8, exp1));
  }
  {
    const char *k2 = "Jefe";
    const char *d2 = "what do ya want for nothing?";
    uint8_t exp2[32];
    from_hex("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843", exp2, 32);
    CHECK(clever_auth_hmac_sha256_verify((const uint8_t *)k2, 4, (const uint8_t *)d2, strlen(d2), exp2));
  }
  {
    // Test Case 6: 131-byte key (tests SHA-256 key compression path in Secret<..> HMAC!)
    uint8_t k6[131]; memset(k6, 0xaa, 131);
    const char *d6 = "Test Using Larger Than Block-Size Key - Hash Key First";
    uint8_t exp6[32];
    from_hex("60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54", exp6, 32);
    CHECK(clever_auth_hmac_sha256_verify(k6, 131, (const uint8_t *)d6, strlen(d6), exp6));
  }
}

static void test_cose_sign1(void) {
  uint8_t sk_ec[32], sk_ed[32], pub65[65], pub32[32];
  for (int i = 0; i < 32; i++) { sk_ec[i] = (uint8_t)(0x11 + i); sk_ed[i] = (uint8_t)(0x41 + i); }

  const uint8_t prot_es256[3] = {0xa1, 0x01, 0x26}; // {1: -7}
  const uint8_t prot_eddsa[3] = {0xa1, 0x01, 0x27}; // {1: -8}
  const uint8_t empty_map[1] = {0xa0};
  const uint8_t payload[] = "This is the content.";
  const uint8_t aad[] = "external-aad-ctx";

  // 1. Valid ES256 COSE_Sign1 (tagged + untagged + detached + external AAD)
  uint8_t tbs[512], sig64[64], cose_key_ec[128], msg[512];
  size_t tbs_len = build_sig_structure(prot_es256, 3, aad, sizeof(aad) - 1, payload, sizeof(payload) - 1, tbs, sizeof(tbs));
  CHECK(rust_sign_es256_raw(sk_ec, tbs, tbs_len, sig64, pub65) == 64);
  size_t ckey_ec_len = build_cose_key_p256(pub65, cose_key_ec);

  size_t msg_len = build_cose_sign1(1, prot_es256, 3, empty_map, 1, payload, sizeof(payload) - 1, 0, sig64, msg, sizeof(msg));
  uint64_t out[3] = {0, 0, 0};
  CHECK(clever_auth_cose_sign1_verify(msg, msg_len, cose_key_ec, ckey_ec_len, aad, sizeof(aad) - 1, NULL, 0, COSE_F_REQUIRE_TAG, out, 3) == E_OK);
  CHECK(out[0] == 1 && out[2] == sizeof(payload) - 1);
  CHECK(rust_cose_sign1_verify(msg, msg_len, cose_key_ec, ckey_ec_len, aad, sizeof(aad) - 1) == 0);

  // Detached payload mode
  size_t det_len = build_cose_sign1(1, prot_es256, 3, empty_map, 1, NULL, 0, 1, sig64, msg, sizeof(msg));
  CHECK(clever_auth_cose_sign1_verify(msg, det_len, cose_key_ec, ckey_ec_len, aad, sizeof(aad) - 1, payload, sizeof(payload) - 1, COSE_F_DETACHED, out, 3) == E_OK);

  // Tampered AAD or signature must fail
  CHECK(clever_auth_error_code(clever_auth_cose_sign1_verify(msg, det_len, cose_key_ec, ckey_ec_len, (const uint8_t *)"wrong", 5, payload, sizeof(payload) - 1, COSE_F_DETACHED, out, 3)) == E_BAD_SIG);

  // 2. Valid EdDSA COSE_Sign1
  uint8_t cose_key_ed[128];
  tbs_len = build_sig_structure(prot_eddsa, 3, NULL, 0, payload, sizeof(payload) - 1, tbs, sizeof(tbs));
  CHECK(rust_sign_ed25519(sk_ed, tbs, tbs_len, sig64, pub32) == 64);
  size_t ckey_ed_len = build_cose_key_ed25519(pub32, cose_key_ed);
  msg_len = build_cose_sign1(1, prot_eddsa, 3, empty_map, 1, payload, sizeof(payload) - 1, 0, sig64, msg, sizeof(msg));
  CHECK(clever_auth_cose_sign1_verify(msg, msg_len, cose_key_ed, ckey_ed_len, NULL, 0, NULL, 0, COSE_F_REQUIRE_TAG, out, 3) == E_OK);
  CHECK(out[0] == 2);
  CHECK(rust_cose_sign1_verify(msg, msg_len, cose_key_ed, ckey_ed_len, NULL, 0) == 0);

  // 3. Attack vectors: key confusion (EC2 key on EdDSA message, OKP key on ES256 message)
  CHECK(clever_auth_error_code(clever_auth_cose_sign1_verify(msg, msg_len, cose_key_ec, ckey_ec_len, NULL, 0, NULL, 0, 0, out, 3)) == E_KEY_MISMATCH);

  // 4. Attack vector: unprotected header containing `alg` (label 1)
  const uint8_t bad_unprot[3] = {0xa1, 0x01, 0x27};
  size_t bad_len = build_cose_sign1(1, prot_eddsa, 3, bad_unprot, 3, payload, sizeof(payload) - 1, 0, sig64, msg, sizeof(msg));
  CHECK(clever_auth_error_code(clever_auth_cose_sign1_verify(msg, bad_len, cose_key_ed, ckey_ed_len, NULL, 0, NULL, 0, 0, out, 3)) == E_BAD_HEADER);

  // 5. Attack vector: duplicate key in protected header ({1: -8, 1: -7})
  const uint8_t dup_prot[5] = {0xa2, 0x01, 0x27, 0x01, 0x26};
  bad_len = build_cose_sign1(1, dup_prot, 5, empty_map, 1, payload, sizeof(payload) - 1, 0, sig64, msg, sizeof(msg));
  CHECK(clever_auth_error_code(clever_auth_cose_sign1_verify(msg, bad_len, cose_key_ed, ckey_ed_len, NULL, 0, NULL, 0, 0, out, 3)) == E_DUPLICATE_KEY);
}

static void test_jwt_rfc7515(void) {
  uint8_t pay_out[2048];
  uint64_t claims[5];

  // 1. Official RFC 7515 Appendix A.1 HS256 JWS test vector!
  const char *rfc_a1_tok =
    "eyJ0eXAiOiJKV1QiLA0KICJhbGciOiJIUzI1NiJ9"
    "."
    "eyJpc3MiOiJqb2UiLA0KICJleHAiOjEzMDA4MTkzODAsDQogImh0dHA6Ly9leGFtcGxlLmNvbS9pc19yb290Ijp0cnVlfQ"
    "."
    "dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk";
  const char *rfc_a1_key_b64 =
    "AyM1SysPpbyDfgZld3umj1qzKObwVMkoqQ-EstJQLr_T-1qS0gZH75aKtMN3Yj0iPS4hcgUuTwjAzZr1Z9CAow";
  uint8_t rfc_a1_key[64];
  uint64_t klen = clever_auth_b64url_decode((const uint8_t *)rfc_a1_key_b64, strlen(rfc_a1_key_b64), rfc_a1_key, sizeof(rfc_a1_key));
  CHECK(klen == 64);

  // Before exp (now=1300819379 < 1300819380) with iss="joe" -> OK!
  CHECK(clever_auth_jwt_verify_hs256(
    (const uint8_t *)rfc_a1_tok, strlen(rfc_a1_tok),
    rfc_a1_key, klen, 1300819379, 0,
    (const uint8_t *)"joe", 3, NULL, 0, JWT_F_REQUIRE_EXP,
    pay_out, sizeof(pay_out), claims, 5) == E_OK);
  CHECK(claims[1] == 1300819380ULL);
  CHECK(rust_jwt_verify_hs256(
    (const uint8_t *)rfc_a1_tok, strlen(rfc_a1_tok),
    rfc_a1_key, klen, 1300819379, 0,
    (const uint8_t *)"joe", 3, NULL, 0, 0, NULL) == 0);

  // At exp (now=1300819380 >= exp) -> E_EXPIRED!
  CHECK(clever_auth_error_code(clever_auth_jwt_verify_hs256(
    (const uint8_t *)rfc_a1_tok, strlen(rfc_a1_tok),
    rfc_a1_key, klen, 1300819380, 0,
    (const uint8_t *)"joe", 3, NULL, 0, JWT_F_REQUIRE_EXP,
    pay_out, sizeof(pay_out), claims, 5)) == E_EXPIRED);
  // With 1s leeway -> OK!
  CHECK(clever_auth_jwt_verify_hs256(
    (const uint8_t *)rfc_a1_tok, strlen(rfc_a1_tok),
    rfc_a1_key, klen, 1300819380, 1,
    (const uint8_t *)"joe", 3, NULL, 0, JWT_F_REQUIRE_EXP,
    pay_out, sizeof(pay_out), claims, 5) == E_OK);
  // Wrong issuer -> E_BAD_ISS!
  CHECK(clever_auth_error_code(clever_auth_jwt_verify_hs256(
    (const uint8_t *)rfc_a1_tok, strlen(rfc_a1_tok),
    rfc_a1_key, klen, 1300819379, 0,
    (const uint8_t *)"bob", 3, NULL, 0, 0,
    pay_out, sizeof(pay_out), claims, 5)) == E_BAD_ISS);

  // 2. Official RFC 7515 Appendix A.3 ES256 JWS test vector!
  const char *rfc_a3_tok =
    "eyJhbGciOiJFUzI1NiJ9"
    "."
    "eyJpc3MiOiJqb2UiLA0KICJleHAiOjEzMDA4MTkzODAsDQogImh0dHA6Ly9leGFtcGxlLmNvbS9pc19yb290Ijp0cnVlfQ"
    "."
    "DtEhU3ljbEg8L38VWAfUAqOyKAM6-Xx-F4GawxaepmXFCgfTjDxw5djxLa8ISlSApmWQxfKTUJqPP3-Kg6NU1Q";
  const char *rfc_a3_x = "f83OJ3D2xF1Bg8vub9tLe1gHMzV76e8Tus9uPHvRVEU";
  const char *rfc_a3_y = "x_FEzRu9m36HLN_tue659LNpXW6pCyStikYjKIWI5a0";
  uint8_t pub65[65];
  pub65[0] = 0x04;
  CHECK(clever_auth_b64url_decode((const uint8_t *)rfc_a3_x, strlen(rfc_a3_x), pub65 + 1, 32) == 32);
  CHECK(clever_auth_b64url_decode((const uint8_t *)rfc_a3_y, strlen(rfc_a3_y), pub65 + 33, 32) == 32);
  CHECK(clever_auth_jwt_verify_es256(
    (const uint8_t *)rfc_a3_tok, strlen(rfc_a3_tok),
    pub65, 1300819379, 0,
    (const uint8_t *)"joe", 3, NULL, 0, JWT_F_REQUIRE_EXP,
    pay_out, sizeof(pay_out), claims, 5) == E_OK);
  void *rk_es = rust_jwt_es256_key_new(pub65);
  CHECK(rk_es != NULL);
  CHECK(rust_jwt_verify_es256(
    (const uint8_t *)rfc_a3_tok, strlen(rfc_a3_tok),
    rk_es, 1300819379, 0,
    (const uint8_t *)"joe", 3, NULL, 0, 0, NULL) == 0);
  rust_jwt_es256_key_free(rk_es);

  // 3. Algorithm confusion attacks!
  // ES256 token handed to HS256 verifier (using pub65 as HMAC secret) -> E_ALG_MISMATCH!
  CHECK(clever_auth_error_code(clever_auth_jwt_verify_hs256(
    (const uint8_t *)rfc_a3_tok, strlen(rfc_a3_tok),
    pub65, 65, 1300819379, 0, NULL, 0, NULL, 0, 0,
    pay_out, sizeof(pay_out), claims, 5)) == E_ALG_MISMATCH);
  // HS256 token handed to ES256 verifier -> E_ALG_MISMATCH!
  CHECK(clever_auth_error_code(clever_auth_jwt_verify_es256(
    (const uint8_t *)rfc_a1_tok, strlen(rfc_a1_tok),
    pub65, 1300819379, 0, NULL, 0, NULL, 0, 0,
    pay_out, sizeof(pay_out), claims, 5)) == E_ALG_MISMATCH);

  // 4. `alg: "none"` attack variants (lowercase, mixed case, JSON-escaped \u006eone)
  const char *none_hdrs[] = {
    "{\"alg\":\"none\"}",
    "{\"alg\":\"None\"}",
    "{\"alg\":\"NONE\"}",
    "{\"alg\":\"\\u006eone\"}"
  };
  for (size_t i = 0; i < 4; i++) {
    uint8_t hb[128], tok[256];
    uint64_t hl = clever_auth_b64url_encode((const uint8_t *)none_hdrs[i], strlen(none_hdrs[i]), hb, sizeof(hb));
    size_t tl = (size_t)snprintf((char *)tok, sizeof(tok), "%.*s.e30.AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", (int)hl, (char *)hb);
    CHECK(clever_auth_error_code(clever_auth_jwt_verify_hs256(
      tok, tl, rfc_a1_key, klen, 0, 0, NULL, 0, NULL, 0, JWT_F_IGNORE_EXP,
      pay_out, sizeof(pay_out), claims, 5)) == E_ALG_NONE);
  }

  // 5. Duplicate JSON key in header ({"alg":"HS256","\u0061lg":"HS256"}) & crit header rejection
  {
    const char *dup_h = "{\"alg\":\"HS256\",\"\\u0061lg\":\"HS256\"}";
    uint8_t hb[128], tok[256];
    uint64_t hl = clever_auth_b64url_encode((const uint8_t *)dup_h, strlen(dup_h), hb, sizeof(hb));
    size_t tl = (size_t)snprintf((char *)tok, sizeof(tok), "%.*s.e30.AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", (int)hl, (char *)hb);
    CHECK(clever_auth_error_code(clever_auth_jwt_verify_hs256(
      tok, tl, rfc_a1_key, klen, 0, 0, NULL, 0, NULL, 0, JWT_F_IGNORE_EXP,
      pay_out, sizeof(pay_out), claims, 5)) == E_DUPLICATE_KEY);

    const char *crit_h = "{\"alg\":\"HS256\",\"crit\":[\"exp\"]}";
    hl = clever_auth_b64url_encode((const uint8_t *)crit_h, strlen(crit_h), hb, sizeof(hb));
    tl = (size_t)snprintf((char *)tok, sizeof(tok), "%.*s.e30.AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", (int)hl, (char *)hb);
    CHECK(clever_auth_error_code(clever_auth_jwt_verify_hs256(
      tok, tl, rfc_a1_key, klen, 0, 0, NULL, 0, NULL, 0, JWT_F_IGNORE_EXP,
      pay_out, sizeof(pay_out), claims, 5)) == E_BAD_CRIT);
  }

  // 6. EdDSA JWT with aud array + nbf + iat + exp
  {
    uint8_t sk_ed[32], pub32[32], sig64[64];
    for (int i = 0; i < 32; i++) sk_ed[i] = (uint8_t)(0x70 + i);
    const char *hdr = "{\"alg\":\"EdDSA\",\"typ\":\"JWT\"}";
    const char *pay = "{\"iss\":\"auth.clever.dev\",\"aud\":[\"api-a\",\"api-b\"],\"nbf\":1000,\"iat\":1000,\"exp\":2000}";
    uint8_t hb[128], pb[256], sb[128], tok[600];
    uint64_t hl = clever_auth_b64url_encode((const uint8_t *)hdr, strlen(hdr), hb, sizeof(hb));
    uint64_t pl = clever_auth_b64url_encode((const uint8_t *)pay, strlen(pay), pb, sizeof(pb));
    size_t si_len = (size_t)snprintf((char *)tok, sizeof(tok), "%.*s.%.*s", (int)hl, (char *)hb, (int)pl, (char *)pb);
    CHECK(rust_sign_ed25519(sk_ed, tok, si_len, sig64, pub32) == 64);
    uint64_t sl = clever_auth_b64url_encode(sig64, 64, sb, sizeof(sb));
    tok[si_len] = '.';
    memcpy(tok + si_len + 1, sb, sl);
    size_t tok_len = si_len + 1 + sl;

    CHECK(clever_auth_jwt_verify_eddsa(
      tok, tok_len, pub32, 1500, 0,
      (const uint8_t *)"auth.clever.dev", 15, (const uint8_t *)"api-b", 5,
      JWT_F_REQUIRE_EXP | JWT_F_CHECK_IAT, pay_out, sizeof(pay_out), claims, 5) == E_OK);
    // nbf failure
    CHECK(clever_auth_error_code(clever_auth_jwt_verify_eddsa(
      tok, tok_len, pub32, 999, 0,
      (const uint8_t *)"auth.clever.dev", 15, (const uint8_t *)"api-b", 5,
      JWT_F_REQUIRE_EXP, pay_out, sizeof(pay_out), claims, 5)) == E_NOT_YET_VALID);
    // aud mismatch
    CHECK(clever_auth_error_code(clever_auth_jwt_verify_eddsa(
      tok, tok_len, pub32, 1500, 0,
      (const uint8_t *)"auth.clever.dev", 15, (const uint8_t *)"api-c", 5,
      JWT_F_REQUIRE_EXP, pay_out, sizeof(pay_out), claims, 5)) == E_BAD_AUD);
    // Non-canonical base64url trailing bit in signature (86 chars, 86%4==2 => low 4 bits of last char must be 0)
    // Flip bit 0 of the 6-bit value of the last signature char -> MUST be rejected!
    uint8_t bad_tok[600];
    memcpy(bad_tok, tok, tok_len);
    bad_tok[tok_len - 1] = (bad_tok[tok_len - 1] == 'A') ? 'B' : 'A';
    // Even if signature bytes were unchanged by low-bit flip, canonical b64url MUST reject!
    uint64_t r_nc = clever_auth_jwt_verify_eddsa(
      bad_tok, tok_len, pub32, 1500, 0,
      (const uint8_t *)"auth.clever.dev", 15, (const uint8_t *)"api-b", 5,
      JWT_F_REQUIRE_EXP, pay_out, sizeof(pay_out), claims, 5);
    CHECK(clever_auth_is_error(r_nc) && clever_auth_error_code(r_nc) == E_BAD_SIG);
  }
}

static void test_webauthn(void) {
  const char *rp_id = "example.com";
  const char *origin = "https://example.com";
  const uint8_t chal[32] = {
    0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f,0x10,
    0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1a,0x1b,0x1c,0x1d,0x1e,0x1f,0x20
  };
  uint8_t chal_b64[64];
  uint64_t chal_b64_len = clever_auth_b64url_encode(chal, 32, chal_b64, sizeof(chal_b64));

  char cd_json[256];
  size_t cd_len = (size_t)snprintf(cd_json, sizeof(cd_json),
    "{\"type\":\"webauthn.get\",\"challenge\":\"%.*s\",\"origin\":\"%s\",\"crossOrigin\":false}",
    (int)chal_b64_len, (char *)chal_b64, origin);
  uint8_t cd_hash[32];
  clever_auth_sha256(cd_hash, (const uint8_t *)cd_json, cd_len);

  // Build valid 37-byte authenticatorData (UP | UV | BE | BS = 0x1D, signCount = 42)
  uint8_t ad[37];
  clever_auth_sha256(ad, (const uint8_t *)rp_id, strlen(rp_id));
  ad[32] = 0x1D; // UP | UV | BE | BS
  ad[33] = 0; ad[34] = 0; ad[35] = 0; ad[36] = 42;

  uint8_t signed_data[37 + 32];
  memcpy(signed_data, ad, 37);
  memcpy(signed_data + 37, cd_hash, 32);

  // 1. Valid ES256 (DER ECDSA) WebAuthn assertion
  uint8_t sk_ec[32], pub65[65], der_sig[72], ckey_ec[128];
  for (int i = 0; i < 32; i++) sk_ec[i] = (uint8_t)(0x21 + i);
  size_t der_len = rust_sign_es256_der(sk_ec, signed_data, sizeof(signed_data), der_sig, sizeof(der_sig), pub65);
  CHECK(der_len >= 68 && der_len <= 72);
  size_t ckey_ec_len = build_cose_key_p256(pub65, ckey_ec);

  uint64_t out[3] = {0, 0, 0};
  uint32_t r_sc = 0;
  CHECK(clever_auth_webauthn_verify_assertion(
    ad, 37, (const uint8_t *)cd_json, cd_len, der_sig, der_len,
    ckey_ec, ckey_ec_len, (const uint8_t *)rp_id, strlen(rp_id),
    chal, 32, (const uint8_t *)origin, strlen(origin),
    41, WA_F_REQUIRE_UV | WA_F_REQUIRE_SC, out, 3) == E_OK);
  CHECK(out[0] == 0x1D && out[1] == 42 && out[2] == 1);
  CHECK(rust_webauthn_verify_assertion(
    ad, 37, (const uint8_t *)cd_json, cd_len, der_sig, der_len,
    ckey_ec, ckey_ec_len, (const uint8_t *)rp_id, strlen(rp_id),
    chal, 32, (const uint8_t *)origin, strlen(origin),
    41, 1, &r_sc) == 0 && r_sc == 42);

  // 2. Valid EdDSA WebAuthn assertion
  uint8_t sk_ed[32], pub32[32], ed_sig[64], ckey_ed[128];
  for (int i = 0; i < 32; i++) sk_ed[i] = (uint8_t)(0x51 + i);
  CHECK(rust_sign_ed25519(sk_ed, signed_data, sizeof(signed_data), ed_sig, pub32) == 64);
  size_t ckey_ed_len = build_cose_key_ed25519(pub32, ckey_ed);
  CHECK(clever_auth_webauthn_verify_assertion(
    ad, 37, (const uint8_t *)cd_json, cd_len, ed_sig, 64,
    ckey_ed, ckey_ed_len, (const uint8_t *)rp_id, strlen(rp_id),
    chal, 32, (const uint8_t *)origin, strlen(origin),
    0, WA_F_REQUIRE_UV, out, 3) == E_OK);
  CHECK(out[2] == 2);

  // 3. WebAuthn attack vectors
  // Sign-count replay (stored=42, cur=42) -> E_SIGN_COUNT
  CHECK(clever_auth_error_code(clever_auth_webauthn_verify_assertion(
    ad, 37, (const uint8_t *)cd_json, cd_len, der_sig, der_len,
    ckey_ec, ckey_ec_len, (const uint8_t *)rp_id, strlen(rp_id),
    chal, 32, (const uint8_t *)origin, strlen(origin),
    42, WA_F_DEFAULT, out, 3)) == E_SIGN_COUNT);
  // Sign-count rollback (stored=100, cur=42) -> E_SIGN_COUNT
  CHECK(clever_auth_error_code(clever_auth_webauthn_verify_assertion(
    ad, 37, (const uint8_t *)cd_json, cd_len, der_sig, der_len,
    ckey_ec, ckey_ec_len, (const uint8_t *)rp_id, strlen(rp_id),
    chal, 32, (const uint8_t *)origin, strlen(origin),
    100, WA_F_DEFAULT, out, 3)) == E_SIGN_COUNT);
  // Illegal BS=1 with BE=0 (0x15 = UP|UV|BS, no BE!) -> E_BAD_FLAGS
  {
    uint8_t bad_ad[37]; memcpy(bad_ad, ad, 37); bad_ad[32] = 0x15;
    CHECK(clever_auth_error_code(clever_auth_webauthn_verify_assertion(
      bad_ad, 37, (const uint8_t *)cd_json, cd_len, der_sig, der_len,
      ckey_ec, ckey_ec_len, (const uint8_t *)rp_id, strlen(rp_id),
      chal, 32, (const uint8_t *)origin, strlen(origin),
      0, WA_F_DEFAULT, out, 3)) == E_BAD_FLAGS);
    // Reserved bit RFU1 (0x02) -> E_BAD_FLAGS
    bad_ad[32] = 0x03;
    CHECK(clever_auth_error_code(clever_auth_webauthn_verify_assertion(
      bad_ad, 37, (const uint8_t *)cd_json, cd_len, der_sig, der_len,
      ckey_ec, ckey_ec_len, (const uint8_t *)rp_id, strlen(rp_id),
      chal, 32, (const uint8_t *)origin, strlen(origin),
      0, WA_F_DEFAULT, out, 3)) == E_BAD_FLAGS);
    // Missing UP (0x04 = UV only) -> E_BAD_FLAGS
    bad_ad[32] = 0x04;
    CHECK(clever_auth_error_code(clever_auth_webauthn_verify_assertion(
      bad_ad, 37, (const uint8_t *)cd_json, cd_len, der_sig, der_len,
      ckey_ec, ckey_ec_len, (const uint8_t *)rp_id, strlen(rp_id),
      chal, 32, (const uint8_t *)origin, strlen(origin),
      0, WA_F_DEFAULT, out, 3)) == E_BAD_FLAGS);
    // Missing UV when WA_F_REQUIRE_UV set -> E_BAD_FLAGS
    bad_ad[32] = 0x01;
    CHECK(clever_auth_error_code(clever_auth_webauthn_verify_assertion(
      bad_ad, 37, (const uint8_t *)cd_json, cd_len, der_sig, der_len,
      ckey_ec, ckey_ec_len, (const uint8_t *)rp_id, strlen(rp_id),
      chal, 32, (const uint8_t *)origin, strlen(origin),
      0, WA_F_REQUIRE_UV, out, 3)) == E_BAD_FLAGS);
  }
  // Wrong RP ID -> E_BAD_RP_ID
  CHECK(clever_auth_error_code(clever_auth_webauthn_verify_assertion(
    ad, 37, (const uint8_t *)cd_json, cd_len, der_sig, der_len,
    ckey_ec, ckey_ec_len, (const uint8_t *)"evil.com", 8,
    chal, 32, (const uint8_t *)origin, strlen(origin),
    0, WA_F_DEFAULT, out, 3)) == E_BAD_RP_ID);
  // Duplicate key in clientDataJSON -> E_DUPLICATE_KEY
  {
    char dup_cd[320];
    size_t dlen = (size_t)snprintf(dup_cd, sizeof(dup_cd),
      "{\"type\":\"webauthn.get\",\"type\":\"webauthn.create\",\"challenge\":\"%.*s\",\"origin\":\"%s\"}",
      (int)chal_b64_len, (char *)chal_b64, origin);
    CHECK(clever_auth_error_code(clever_auth_webauthn_verify_assertion(
      ad, 37, (const uint8_t *)dup_cd, dlen, der_sig, der_len,
      ckey_ec, ckey_ec_len, (const uint8_t *)rp_id, strlen(rp_id),
      chal, 32, (const uint8_t *)origin, strlen(origin),
      0, WA_F_DEFAULT, out, 3)) == E_DUPLICATE_KEY);
  }
  // Cross-origin rejected by default -> E_BAD_ORIGIN
  {
    char x_cd[256];
    size_t xlen = (size_t)snprintf(x_cd, sizeof(x_cd),
      "{\"type\":\"webauthn.get\",\"challenge\":\"%.*s\",\"origin\":\"%s\",\"crossOrigin\":true}",
      (int)chal_b64_len, (char *)chal_b64, origin);
    CHECK(clever_auth_error_code(clever_auth_webauthn_verify_assertion(
      ad, 37, (const uint8_t *)x_cd, xlen, der_sig, der_len,
      ckey_ec, ckey_ec_len, (const uint8_t *)rp_id, strlen(rp_id),
      chal, 32, (const uint8_t *)origin, strlen(origin),
      0, WA_F_DEFAULT, out, 3)) == E_BAD_ORIGIN);
  }
  // AuthenticatorData with AT flag (attested credential data containing CTAP2 COSE_Key) + ED flag
  {
    uint8_t ad_at[37 + 16 + 2 + 4 + 128 + 16];
    size_t p = 0;
    memcpy(ad_at, ad, 37);
    ad_at[32] = 0xC5; // UP | UV | AT | ED
    p = 37;
    memset(ad_at + p, 0xaa, 16); p += 16; // aaguid
    ad_at[p++] = 0x00; ad_at[p++] = 0x04; // credIdLen = 4
    ad_at[p++] = 0xde; ad_at[p++] = 0xad; ad_at[p++] = 0xbe; ad_at[p++] = 0xef;
    memcpy(ad_at + p, ckey_ed, ckey_ed_len); p += ckey_ed_len;
    // Extension map: {"a": 1} -> a1 61 61 01
    ad_at[p++] = 0xa1; ad_at[p++] = 0x61; ad_at[p++] = 0x61; ad_at[p++] = 0x01;
    uint64_t ad_out[8] = {0};
    CHECK(clever_auth_webauthn_parse_authdata(ad_at, p, WA_F_DEFAULT, ad_out, 8) == E_OK);
    CHECK(ad_out[0] == 0xC5 && ad_out[1] == 42 && ad_out[3] == 4 && ad_out[5] == ckey_ed_len && ad_out[7] == 4);
  }
}

int main(void) {
  test_cbor_rfc8949();
  test_b64url_and_hmac();
  test_cose_sign1();
  test_jwt_rfc7515();
  test_webauthn();
  printf("test_vectors: ALL %d assertions PASSED!\n", g_checks);
  return 0;
}
