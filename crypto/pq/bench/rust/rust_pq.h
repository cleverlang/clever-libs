/*
 * rust_pq.h — C ABI declarations for bench/rust/target/release/librust_pq.a
 *
 * Crate versions (pinned in bench/rust/Cargo.toml & Cargo.lock):
 *   - ml-kem          = 0.3.4   (RustCrypto FIPS 203, features: alloc, getrandom, hazmat)
 *   - ml-dsa          = 0.1.2   (RustCrypto FIPS 204, features: alloc, getrandom)
 *   - libcrux-ml-kem  = 0.0.11  (Cryspen FIPS 203, NEON simd128 auto-enabled on aarch64)
 *   - getrandom       = 0.3.4
 *
 * Return conventions:
 *   - Operation functions: 0 on success, -1 on error (null pointer, invalid key/ctx).
 *   - Predicates (*_ek_check, *_dk_check, *_verify*): 1 = valid/pass, 0 = invalid/fail,
 *     -1 = null pointer / argument error.
 *   - Handle constructors (*_new): non-NULL opaque pointer on success, NULL on failure.
 */

#ifndef CLEVER_PQ_RUST_PQ_H
#define CLEVER_PQ_RUST_PQ_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * FIPS 203 (ML-KEM) exact buffer sizes in bytes
 * ========================================================================= */
#define MLKEM_SEED_BYTES       32
#define MLKEM_SS_BYTES         32

#define MLKEM768_EK_BYTES      1184
#define MLKEM768_DK_BYTES      2400
#define MLKEM768_CT_BYTES      1088

#define MLKEM1024_EK_BYTES     1568
#define MLKEM1024_DK_BYTES     3168
#define MLKEM1024_CT_BYTES     1568

/* =========================================================================
 * FIPS 204 (ML-DSA) exact buffer sizes in bytes
 * ========================================================================= */
#define MLDSA_SEED_BYTES       32
#define MLDSA_RND_BYTES        32
#define MLDSA_MU_BYTES         64

#define MLDSA44_PK_BYTES       1312
#define MLDSA44_SK_BYTES       2560
#define MLDSA44_SIG_BYTES      2420

#define MLDSA65_PK_BYTES       1952
#define MLDSA65_SK_BYTES       4032
#define MLDSA65_SIG_BYTES      3309

#define MLDSA87_PK_BYTES       2592
#define MLDSA87_SK_BYTES       4896
#define MLDSA87_SIG_BYTES      4627

/* =========================================================================
 * RustCrypto ml-kem 0.3.4 — ML-KEM-768
 * ========================================================================= */
int rustcrypto_mlkem768_keygen_internal(const uint8_t d[32], const uint8_t z[32],
                                        uint8_t ek_out[1184], uint8_t dk_out[2400]);
int rustcrypto_mlkem768_keygen(uint8_t ek_out[1184], uint8_t dk_out[2400]);
int rustcrypto_mlkem768_encaps_internal(const uint8_t ek[1184], const uint8_t m[32],
                                        uint8_t ct_out[1088], uint8_t ss_out[32]);
int rustcrypto_mlkem768_encaps(const uint8_t ek[1184],
                               uint8_t ct_out[1088], uint8_t ss_out[32]);
int rustcrypto_mlkem768_decaps(const uint8_t dk[2400], const uint8_t ct[1088],
                               uint8_t ss_out[32]);
int rustcrypto_mlkem768_ek_check(const uint8_t ek[1184]);
int rustcrypto_mlkem768_dk_check(const uint8_t dk[2400]);

/* Pre-parsed handle API (separates key decoding/validation from encaps/decaps) */
void *rustcrypto_mlkem768_ek_new(const uint8_t ek[1184]);
void  rustcrypto_mlkem768_ek_free(void *handle);
int   rustcrypto_mlkem768_ek_encaps_internal(const void *handle, const uint8_t m[32],
                                             uint8_t ct_out[1088], uint8_t ss_out[32]);
int   rustcrypto_mlkem768_ek_encaps(const void *handle,
                                    uint8_t ct_out[1088], uint8_t ss_out[32]);
void *rustcrypto_mlkem768_dk_new(const uint8_t dk[2400]);
void  rustcrypto_mlkem768_dk_free(void *handle);
int   rustcrypto_mlkem768_dk_decaps(const void *handle, const uint8_t ct[1088],
                                    uint8_t ss_out[32]);

/* =========================================================================
 * RustCrypto ml-kem 0.3.4 — ML-KEM-1024
 * ========================================================================= */
int rustcrypto_mlkem1024_keygen_internal(const uint8_t d[32], const uint8_t z[32],
                                         uint8_t ek_out[1568], uint8_t dk_out[3168]);
int rustcrypto_mlkem1024_keygen(uint8_t ek_out[1568], uint8_t dk_out[3168]);
int rustcrypto_mlkem1024_encaps_internal(const uint8_t ek[1568], const uint8_t m[32],
                                         uint8_t ct_out[1568], uint8_t ss_out[32]);
int rustcrypto_mlkem1024_encaps(const uint8_t ek[1568],
                                uint8_t ct_out[1568], uint8_t ss_out[32]);
int rustcrypto_mlkem1024_decaps(const uint8_t dk[3168], const uint8_t ct[1568],
                                uint8_t ss_out[32]);
int rustcrypto_mlkem1024_ek_check(const uint8_t ek[1568]);
int rustcrypto_mlkem1024_dk_check(const uint8_t dk[3168]);

void *rustcrypto_mlkem1024_ek_new(const uint8_t ek[1568]);
void  rustcrypto_mlkem1024_ek_free(void *handle);
int   rustcrypto_mlkem1024_ek_encaps_internal(const void *handle, const uint8_t m[32],
                                              uint8_t ct_out[1568], uint8_t ss_out[32]);
int   rustcrypto_mlkem1024_ek_encaps(const void *handle,
                                     uint8_t ct_out[1568], uint8_t ss_out[32]);
void *rustcrypto_mlkem1024_dk_new(const uint8_t dk[3168]);
void  rustcrypto_mlkem1024_dk_free(void *handle);
int   rustcrypto_mlkem1024_dk_decaps(const void *handle, const uint8_t ct[1568],
                                     uint8_t ss_out[32]);

/* =========================================================================
 * Cryspen libcrux-ml-kem 0.0.11 — ML-KEM-768 & ML-KEM-1024
 * ========================================================================= */
int libcrux_mlkem768_keygen_internal(const uint8_t d[32], const uint8_t z[32],
                                     uint8_t ek_out[1184], uint8_t dk_out[2400]);
int libcrux_mlkem768_keygen(uint8_t ek_out[1184], uint8_t dk_out[2400]);
int libcrux_mlkem768_encaps_internal(const uint8_t ek[1184], const uint8_t m[32],
                                     uint8_t ct_out[1088], uint8_t ss_out[32]);
int libcrux_mlkem768_encaps(const uint8_t ek[1184],
                            uint8_t ct_out[1088], uint8_t ss_out[32]);
int libcrux_mlkem768_decaps(const uint8_t dk[2400], const uint8_t ct[1088],
                            uint8_t ss_out[32]);
int libcrux_mlkem768_ek_check(const uint8_t ek[1184]);
int libcrux_mlkem768_dk_check(const uint8_t dk[2400]);

int libcrux_mlkem1024_keygen_internal(const uint8_t d[32], const uint8_t z[32],
                                      uint8_t ek_out[1568], uint8_t dk_out[3168]);
int libcrux_mlkem1024_keygen(uint8_t ek_out[1568], uint8_t dk_out[3168]);
int libcrux_mlkem1024_encaps_internal(const uint8_t ek[1568], const uint8_t m[32],
                                      uint8_t ct_out[1568], uint8_t ss_out[32]);
int libcrux_mlkem1024_encaps(const uint8_t ek[1568],
                             uint8_t ct_out[1568], uint8_t ss_out[32]);
int libcrux_mlkem1024_decaps(const uint8_t dk[3168], const uint8_t ct[1568],
                             uint8_t ss_out[32]);
int libcrux_mlkem1024_ek_check(const uint8_t ek[1568]);
int libcrux_mlkem1024_dk_check(const uint8_t dk[3168]);

/* =========================================================================
 * RustCrypto ml-dsa 0.1.2 — ML-DSA-44
 * ========================================================================= */
int rustcrypto_mldsa44_keygen_internal(const uint8_t seed[32],
                                       uint8_t pk_out[1312], uint8_t sk_out[2560]);
int rustcrypto_mldsa44_keygen(uint8_t pk_out[1312], uint8_t sk_out[2560]);
int rustcrypto_mldsa44_sign_internal(const uint8_t sk[2560],
                                     const uint8_t *msg, size_t msg_len,
                                     const uint8_t rnd[32], uint8_t sig_out[2420]);
int rustcrypto_mldsa44_sign_deterministic(const uint8_t sk[2560],
                                          const uint8_t *msg, size_t msg_len,
                                          const uint8_t *ctx, size_t ctx_len,
                                          uint8_t sig_out[2420]);
int rustcrypto_mldsa44_sign_hedged(const uint8_t sk[2560],
                                   const uint8_t *msg, size_t msg_len,
                                   const uint8_t *ctx, size_t ctx_len,
                                   const uint8_t rnd[32], uint8_t sig_out[2420]);
int rustcrypto_mldsa44_sign(const uint8_t sk[2560],
                            const uint8_t *msg, size_t msg_len,
                            const uint8_t *ctx, size_t ctx_len,
                            uint8_t sig_out[2420]);
int rustcrypto_mldsa44_sign_mu(const uint8_t sk[2560], const uint8_t mu[64],
                               const uint8_t rnd[32], uint8_t sig_out[2420]);
int rustcrypto_mldsa44_verify_internal(const uint8_t pk[1312],
                                       const uint8_t *msg, size_t msg_len,
                                       const uint8_t sig[2420]);
int rustcrypto_mldsa44_verify(const uint8_t pk[1312],
                              const uint8_t *msg, size_t msg_len,
                              const uint8_t *ctx, size_t ctx_len,
                              const uint8_t sig[2420]);
int rustcrypto_mldsa44_verify_mu(const uint8_t pk[1312], const uint8_t mu[64],
                                 const uint8_t sig[2420]);

void *rustcrypto_mldsa44_sk_new(const uint8_t sk[2560]);
void  rustcrypto_mldsa44_sk_free(void *handle);
int   rustcrypto_mldsa44_sk_sign_deterministic(const void *handle,
                                               const uint8_t *msg, size_t msg_len,
                                               const uint8_t *ctx, size_t ctx_len,
                                               uint8_t sig_out[2420]);
int   rustcrypto_mldsa44_sk_sign(const void *handle,
                                 const uint8_t *msg, size_t msg_len,
                                 const uint8_t *ctx, size_t ctx_len,
                                 uint8_t sig_out[2420]);
void *rustcrypto_mldsa44_pk_new(const uint8_t pk[1312]);
void  rustcrypto_mldsa44_pk_free(void *handle);
int   rustcrypto_mldsa44_pk_verify(const void *handle,
                                   const uint8_t *msg, size_t msg_len,
                                   const uint8_t *ctx, size_t ctx_len,
                                   const uint8_t sig[2420]);

/* =========================================================================
 * RustCrypto ml-dsa 0.1.2 — ML-DSA-65
 * ========================================================================= */
int rustcrypto_mldsa65_keygen_internal(const uint8_t seed[32],
                                       uint8_t pk_out[1952], uint8_t sk_out[4032]);
int rustcrypto_mldsa65_keygen(uint8_t pk_out[1952], uint8_t sk_out[4032]);
int rustcrypto_mldsa65_sign_internal(const uint8_t sk[4032],
                                     const uint8_t *msg, size_t msg_len,
                                     const uint8_t rnd[32], uint8_t sig_out[3309]);
int rustcrypto_mldsa65_sign_deterministic(const uint8_t sk[4032],
                                          const uint8_t *msg, size_t msg_len,
                                          const uint8_t *ctx, size_t ctx_len,
                                          uint8_t sig_out[3309]);
int rustcrypto_mldsa65_sign_hedged(const uint8_t sk[4032],
                                   const uint8_t *msg, size_t msg_len,
                                   const uint8_t *ctx, size_t ctx_len,
                                   const uint8_t rnd[32], uint8_t sig_out[3309]);
int rustcrypto_mldsa65_sign(const uint8_t sk[4032],
                            const uint8_t *msg, size_t msg_len,
                            const uint8_t *ctx, size_t ctx_len,
                            uint8_t sig_out[3309]);
int rustcrypto_mldsa65_sign_mu(const uint8_t sk[4032], const uint8_t mu[64],
                               const uint8_t rnd[32], uint8_t sig_out[3309]);
int rustcrypto_mldsa65_verify_internal(const uint8_t pk[1952],
                                       const uint8_t *msg, size_t msg_len,
                                       const uint8_t sig[3309]);
int rustcrypto_mldsa65_verify(const uint8_t pk[1952],
                              const uint8_t *msg, size_t msg_len,
                              const uint8_t *ctx, size_t ctx_len,
                              const uint8_t sig[3309]);
int rustcrypto_mldsa65_verify_mu(const uint8_t pk[1952], const uint8_t mu[64],
                                 const uint8_t sig[3309]);

void *rustcrypto_mldsa65_sk_new(const uint8_t sk[4032]);
void  rustcrypto_mldsa65_sk_free(void *handle);
int   rustcrypto_mldsa65_sk_sign_deterministic(const void *handle,
                                               const uint8_t *msg, size_t msg_len,
                                               const uint8_t *ctx, size_t ctx_len,
                                               uint8_t sig_out[3309]);
int   rustcrypto_mldsa65_sk_sign(const void *handle,
                                 const uint8_t *msg, size_t msg_len,
                                 const uint8_t *ctx, size_t ctx_len,
                                 uint8_t sig_out[3309]);
void *rustcrypto_mldsa65_pk_new(const uint8_t pk[1952]);
void  rustcrypto_mldsa65_pk_free(void *handle);
int   rustcrypto_mldsa65_pk_verify(const void *handle,
                                   const uint8_t *msg, size_t msg_len,
                                   const uint8_t *ctx, size_t ctx_len,
                                   const uint8_t sig[3309]);

/* =========================================================================
 * RustCrypto ml-dsa 0.1.2 — ML-DSA-87
 * ========================================================================= */
int rustcrypto_mldsa87_keygen_internal(const uint8_t seed[32],
                                       uint8_t pk_out[2592], uint8_t sk_out[4896]);
int rustcrypto_mldsa87_keygen(uint8_t pk_out[2592], uint8_t sk_out[4896]);
int rustcrypto_mldsa87_sign_internal(const uint8_t sk[4896],
                                     const uint8_t *msg, size_t msg_len,
                                     const uint8_t rnd[32], uint8_t sig_out[4627]);
int rustcrypto_mldsa87_sign_deterministic(const uint8_t sk[4896],
                                          const uint8_t *msg, size_t msg_len,
                                          const uint8_t *ctx, size_t ctx_len,
                                          uint8_t sig_out[4627]);
int rustcrypto_mldsa87_sign_hedged(const uint8_t sk[4896],
                                   const uint8_t *msg, size_t msg_len,
                                   const uint8_t *ctx, size_t ctx_len,
                                   const uint8_t rnd[32], uint8_t sig_out[4627]);
int rustcrypto_mldsa87_sign(const uint8_t sk[4896],
                            const uint8_t *msg, size_t msg_len,
                            const uint8_t *ctx, size_t ctx_len,
                            uint8_t sig_out[4627]);
int rustcrypto_mldsa87_sign_mu(const uint8_t sk[4896], const uint8_t mu[64],
                               const uint8_t rnd[32], uint8_t sig_out[4627]);
int rustcrypto_mldsa87_verify_internal(const uint8_t pk[2592],
                                       const uint8_t *msg, size_t msg_len,
                                       const uint8_t sig[4627]);
int rustcrypto_mldsa87_verify(const uint8_t pk[2592],
                              const uint8_t *msg, size_t msg_len,
                              const uint8_t *ctx, size_t ctx_len,
                              const uint8_t sig[4627]);
int rustcrypto_mldsa87_verify_mu(const uint8_t pk[2592], const uint8_t mu[64],
                                 const uint8_t sig[4627]);

void *rustcrypto_mldsa87_sk_new(const uint8_t sk[4896]);
void  rustcrypto_mldsa87_sk_free(void *handle);
int   rustcrypto_mldsa87_sk_sign_deterministic(const void *handle,
                                               const uint8_t *msg, size_t msg_len,
                                               const uint8_t *ctx, size_t ctx_len,
                                               uint8_t sig_out[4627]);
int   rustcrypto_mldsa87_sk_sign(const void *handle,
                                 const uint8_t *msg, size_t msg_len,
                                 const uint8_t *ctx, size_t ctx_len,
                                 uint8_t sig_out[4627]);
void *rustcrypto_mldsa87_pk_new(const uint8_t pk[2592]);
void  rustcrypto_mldsa87_pk_free(void *handle);
int   rustcrypto_mldsa87_pk_verify(const void *handle,
                                   const uint8_t *msg, size_t msg_len,
                                   const uint8_t *ctx, size_t ctx_len,
                                   const uint8_t sig[4627]);

#ifdef __cplusplus
}
#endif

#endif /* CLEVER_PQ_RUST_PQ_H */
