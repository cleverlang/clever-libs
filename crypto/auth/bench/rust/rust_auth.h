#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// CBOR decode & validate using ciborium (Cursor::new zero-copy, checks no trailing bytes).
// Returns 0 on valid CBOR, non-zero on error.
int32_t rust_cbor_decode(const uint8_t *buf, size_t len);

// Low-level RFC 8949 wire-level CBOR validator using ciborium-ll (supports all RFC 8949 simple values).
int32_t rust_cbor_validate_ll(const uint8_t *buf, size_t len);

// COSE_Sign1 verify using coset + p256 / ed25519-dalek.
// Returns 0 on valid signature, non-zero on error.
int32_t rust_cose_sign1_verify(
    const uint8_t *msg, size_t msg_len,
    const uint8_t *cose_key, size_t key_len,
    const uint8_t *aad, size_t aad_len);

// JWT/JWS verify using jsonwebtoken 10.3.0 (rust_crypto).
// Returns 0 on valid token, non-zero on error; writes exp to *out_exp if non-NULL.
int32_t rust_jwt_verify_hs256(
    const uint8_t *token, size_t token_len,
    const uint8_t *secret, size_t secret_len,
    uint64_t now_sec, uint64_t leeway_sec,
    const uint8_t *iss, size_t iss_len,
    const uint8_t *aud, size_t aud_len,
    uint64_t ignore_exp,
    uint64_t *out_exp);

// For ES256/EdDSA, opaque pre-built DecodingKey handles avoid penalizing Rust for
// SPKI DER re-encoding on every benchmark iteration.
void *rust_jwt_es256_key_new(const uint8_t *pub65);
void  rust_jwt_es256_key_free(void *handle);
int32_t rust_jwt_verify_es256(
    const uint8_t *token, size_t token_len,
    const void *key_handle,
    uint64_t now_sec, uint64_t leeway_sec,
    const uint8_t *iss, size_t iss_len,
    const uint8_t *aud, size_t aud_len,
    uint64_t ignore_exp,
    uint64_t *out_exp);

void *rust_jwt_eddsa_key_new(const uint8_t *pub32);
void  rust_jwt_eddsa_key_free(void *handle);
int32_t rust_jwt_verify_eddsa(
    const uint8_t *token, size_t token_len,
    const void *key_handle,
    uint64_t now_sec, uint64_t leeway_sec,
    const uint8_t *iss, size_t iss_len,
    const uint8_t *aud, size_t aud_len,
    uint64_t ignore_exp,
    uint64_t *out_exp);

// Prepared JWT verifier handle holding pre-built DecodingKey + Validation (zero setup allocs per call).
// alg: 0 = HS256 (secret bytes), 1 = ES256 (65B uncompressed SEC1), 2 = EdDSA (32B Ed25519).
void *rust_jwt_verifier_new(
    uint32_t alg,
    const uint8_t *key_bytes, size_t key_len,
    uint64_t leeway_sec,
    const uint8_t *iss, size_t iss_len,
    const uint8_t *aud, size_t aud_len,
    uint64_t ignore_exp);
void  rust_jwt_verifier_free(void *handle);
int32_t rust_jwt_verifier_verify(
    const void *handle,
    const uint8_t *token, size_t token_len,
    uint64_t now_sec,
    uint64_t *out_exp);

// Full WebAuthn assertion verifier in Rust (coset + serde_json + base64 + sha2 + p256/ed25519-dalek).
// Returns 0 on valid assertion, non-zero on error.
int32_t rust_webauthn_verify_assertion(
    const uint8_t *auth_data, size_t auth_data_len,
    const uint8_t *client_data_json, size_t client_data_len,
    const uint8_t *signature, size_t sig_len,
    const uint8_t *cose_key, size_t key_len,
    const uint8_t *rp_id, size_t rp_id_len,
    const uint8_t *challenge, size_t challenge_len,
    const uint8_t *origin, size_t origin_len,
    uint32_t stored_sign_count,
    uint64_t require_uv,
    uint32_t *out_sign_count);

// Signing helpers (for generating valid fuzz & benchmark test vectors in C!)
// Returns signature bytes written (64 for raw r||s, or DER len <= 72), 0 on error.
size_t rust_sign_es256_raw(const uint8_t *sk32, const uint8_t *msg, size_t msg_len, uint8_t *sig64_out, uint8_t *pub65_out);
size_t rust_sign_es256_der(const uint8_t *sk32, const uint8_t *msg, size_t msg_len, uint8_t *der_out, size_t der_cap, uint8_t *pub65_out);
size_t rust_sign_ed25519(const uint8_t *sk32, const uint8_t *msg, size_t msg_len, uint8_t *sig64_out, uint8_t *pub32_out);

#ifdef __cplusplus
}
#endif
