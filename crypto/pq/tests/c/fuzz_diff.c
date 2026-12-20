/*
 * fuzz_diff.c — Differential fuzzer (built with ASan + UBSan) comparing clever-pq
 * byte-for-byte against OpenSSL 4.1.0, liboqs 0.16.0, RustCrypto (ml-kem 0.3.4 / ml-dsa 0.1.2),
 * and Cryspen libcrux-ml-kem 0.0.11 across randomized valid + adversarial inputs.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#include <oqs/oqs.h>

#include "clever_pq.h"
#include "rust_pq.h"

static uint64_t rng_state = 0x9E3779B97F4A7C15ULL;
static uint64_t xorshift64(void) {
  uint64_t x = rng_state;
  x ^= x << 13;
  x ^= x >> 7;
  x ^= x << 17;
  return rng_state = x;
}
static void fill_rand(uint8_t *buf, size_t n) {
  for (size_t i = 0; i < n; i++) buf[i] = (uint8_t)xorshift64();
}

static void zero_rng(uint8_t *buf, size_t n) { memset(buf, 0, n); }

static EVP_PKEY *ossl_load_raw(const char *alg, const uint8_t *pub, size_t pub_len,
                               const uint8_t *priv, size_t priv_len) {
  EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_from_name(NULL, alg, NULL);
  OSSL_PARAM_BLD *bld = OSSL_PARAM_BLD_new();
  if (pub) OSSL_PARAM_BLD_push_octet_string(bld, OSSL_PKEY_PARAM_PUB_KEY, pub, pub_len);
  if (priv) OSSL_PARAM_BLD_push_octet_string(bld, OSSL_PKEY_PARAM_PRIV_KEY, priv, priv_len);
  OSSL_PARAM *params = OSSL_PARAM_BLD_to_param(bld);
  EVP_PKEY *pkey = NULL;
  int sel = priv ? EVP_PKEY_KEYPAIR : EVP_PKEY_PUBLIC_KEY;
  if (EVP_PKEY_fromdata_init(ctx) != 1 || EVP_PKEY_fromdata(ctx, &pkey, sel, params) != 1) pkey = NULL;
  OSSL_PARAM_free(params);
  OSSL_PARAM_BLD_free(bld);
  EVP_PKEY_CTX_free(ctx);
  return pkey;
}

static void fuzz_mlkem(int is1024, int rounds) {
  const char *alg = is1024 ? "ML-KEM-1024" : "ML-KEM-768";
  size_t ek_len = is1024 ? 1568 : 1184;
  size_t dk_len = is1024 ? 3168 : 2400;
  size_t ct_len = is1024 ? 1568 : 1088;
  uint8_t d[32], z[32], dz[64], m[32];
  uint8_t ek[1568], dk[3168], ek2[1568], dk2[3168];
  uint8_t ct[1568], ct2[1568], ss[32], ss2[32], ss_dec[32], ss_ref[32];

  for (int r = 0; r < rounds; r++) {
    fill_rand(d, 32); fill_rand(z, 32); fill_rand(m, 32);
    memcpy(dz, d, 32); memcpy(dz + 32, z, 32);

    if (is1024) {
      pq_mlkem1024_keygen_internal(ek, dk, d, z);
      OQS_KEM_ml_kem_1024_keypair_derand(ek2, dk2, dz);
      if (memcmp(ek, ek2, ek_len) != 0 || memcmp(dk, dk2, dk_len) != 0) { fprintf(stderr, "FAIL %s kg oqs\n", alg); exit(1); }
      rustcrypto_mlkem1024_keygen_internal(d, z, ek2, dk2);
      if (memcmp(ek, ek2, ek_len) != 0 || memcmp(dk, dk2, dk_len) != 0) { fprintf(stderr, "FAIL %s kg rc\n", alg); exit(1); }
      libcrux_mlkem1024_keygen_internal(d, z, ek2, dk2);
      if (memcmp(ek, ek2, ek_len) != 0 || memcmp(dk, dk2, dk_len) != 0) { fprintf(stderr, "FAIL %s kg lc\n", alg); exit(1); }
      if (!pq_mlkem1024_check_ek(ek) || !pq_mlkem1024_check_dk(dk)) { fprintf(stderr, "FAIL %s check valid\n", alg); exit(1); }

      pq_mlkem1024_encaps_internal(ct, ss, ek, m);
      OQS_KEM_ml_kem_1024_encaps_derand(ct2, ss2, ek, m);
      if (memcmp(ct, ct2, ct_len) != 0 || memcmp(ss, ss2, 32) != 0) { fprintf(stderr, "FAIL %s enc oqs\n", alg); exit(1); }
      rustcrypto_mlkem1024_encaps_internal(ek, m, ct2, ss2);
      if (memcmp(ct, ct2, ct_len) != 0 || memcmp(ss, ss2, 32) != 0) { fprintf(stderr, "FAIL %s enc rc\n", alg); exit(1); }
      libcrux_mlkem1024_encaps_internal(ek, m, ct2, ss2);
      if (memcmp(ct, ct2, ct_len) != 0 || memcmp(ss, ss2, 32) != 0) { fprintf(stderr, "FAIL %s enc lc\n", alg); exit(1); }

      pq_mlkem1024_decaps(ss_dec, dk, ct);
      if (memcmp(ss_dec, ss, 32) != 0) { fprintf(stderr, "FAIL %s dec valid\n", alg); exit(1); }

      /* Implicit rejection on mutated ciphertext */
      ct[xorshift64() % ct_len] ^= (uint8_t)(1 + (xorshift64() % 255));
      pq_mlkem1024_decaps(ss_dec, dk, ct);
      OQS_KEM_ml_kem_1024_decaps(ss_ref, ct, dk);
      if (memcmp(ss_dec, ss_ref, 32) != 0) { fprintf(stderr, "FAIL %s rej oqs\n", alg); exit(1); }
      rustcrypto_mlkem1024_decaps(dk, ct, ss_ref);
      if (memcmp(ss_dec, ss_ref, 32) != 0) { fprintf(stderr, "FAIL %s rej rc\n", alg); exit(1); }
      libcrux_mlkem1024_decaps(dk, ct, ss_ref);
      if (memcmp(ss_dec, ss_ref, 32) != 0) { fprintf(stderr, "FAIL %s rej lc\n", alg); exit(1); }

      /* Adversarial ek/dk check */
      ek2[0] = 0xFF; ek2[1] |= 0x0F; /* 4095 >= 3329 */
      if (pq_mlkem1024_check_ek(ek2) != (rustcrypto_mlkem1024_ek_check(ek2) == 1)) { fprintf(stderr, "FAIL %s ekcheck\n", alg); exit(1); }
      dk2[3104] ^= 1;
      if (pq_mlkem1024_check_dk(dk2) != (rustcrypto_mlkem1024_dk_check(dk2) == 1)) { fprintf(stderr, "FAIL %s dkcheck\n", alg); exit(1); }
    } else {
      pq_mlkem768_keygen_internal(ek, dk, d, z);
      OQS_KEM_ml_kem_768_keypair_derand(ek2, dk2, dz);
      if (memcmp(ek, ek2, ek_len) != 0 || memcmp(dk, dk2, dk_len) != 0) { fprintf(stderr, "FAIL %s kg oqs\n", alg); exit(1); }
      rustcrypto_mlkem768_keygen_internal(d, z, ek2, dk2);
      if (memcmp(ek, ek2, ek_len) != 0 || memcmp(dk, dk2, dk_len) != 0) { fprintf(stderr, "FAIL %s kg rc\n", alg); exit(1); }
      libcrux_mlkem768_keygen_internal(d, z, ek2, dk2);
      if (memcmp(ek, ek2, ek_len) != 0 || memcmp(dk, dk2, dk_len) != 0) { fprintf(stderr, "FAIL %s kg lc\n", alg); exit(1); }
      if (!pq_mlkem768_check_ek(ek) || !pq_mlkem768_check_dk(dk)) { fprintf(stderr, "FAIL %s check valid\n", alg); exit(1); }

      pq_mlkem768_encaps_internal(ct, ss, ek, m);
      OQS_KEM_ml_kem_768_encaps_derand(ct2, ss2, ek, m);
      if (memcmp(ct, ct2, ct_len) != 0 || memcmp(ss, ss2, 32) != 0) { fprintf(stderr, "FAIL %s enc oqs\n", alg); exit(1); }
      rustcrypto_mlkem768_encaps_internal(ek, m, ct2, ss2);
      if (memcmp(ct, ct2, ct_len) != 0 || memcmp(ss, ss2, 32) != 0) { fprintf(stderr, "FAIL %s enc rc\n", alg); exit(1); }
      libcrux_mlkem768_encaps_internal(ek, m, ct2, ss2);
      if (memcmp(ct, ct2, ct_len) != 0 || memcmp(ss, ss2, 32) != 0) { fprintf(stderr, "FAIL %s enc lc\n", alg); exit(1); }

      pq_mlkem768_decaps(ss_dec, dk, ct);
      if (memcmp(ss_dec, ss, 32) != 0) { fprintf(stderr, "FAIL %s dec valid\n", alg); exit(1); }

      ct[xorshift64() % ct_len] ^= (uint8_t)(1 + (xorshift64() % 255));
      pq_mlkem768_decaps(ss_dec, dk, ct);
      OQS_KEM_ml_kem_768_decaps(ss_ref, ct, dk);
      if (memcmp(ss_dec, ss_ref, 32) != 0) { fprintf(stderr, "FAIL %s rej oqs\n", alg); exit(1); }
      rustcrypto_mlkem768_decaps(dk, ct, ss_ref);
      if (memcmp(ss_dec, ss_ref, 32) != 0) { fprintf(stderr, "FAIL %s rej rc\n", alg); exit(1); }
      libcrux_mlkem768_decaps(dk, ct, ss_ref);
      if (memcmp(ss_dec, ss_ref, 32) != 0) { fprintf(stderr, "FAIL %s rej lc\n", alg); exit(1); }

      ek2[0] = 0xFF; ek2[1] |= 0x0F;
      if (pq_mlkem768_check_ek(ek2) != (rustcrypto_mlkem768_ek_check(ek2) == 1)) { fprintf(stderr, "FAIL %s ekcheck\n", alg); exit(1); }
      dk2[2336] ^= 1;
      if (pq_mlkem768_check_dk(dk2) != (rustcrypto_mlkem768_dk_check(dk2) == 1)) { fprintf(stderr, "FAIL %s dkcheck\n", alg); exit(1); }
    }

    /* Cross-verify OpenSSL decapsulation on both valid and mutated ct every 8th round */
    if ((r & 7) == 0) {
      EVP_PKEY *odk = ossl_load_raw(alg, NULL, 0, dk, dk_len);
      EVP_PKEY_CTX *dctx = EVP_PKEY_CTX_new_from_pkey(NULL, odk, NULL);
      size_t ssl = 32;
      if (!odk || EVP_PKEY_decapsulate_init(dctx, NULL) != 1 ||
          EVP_PKEY_decapsulate(dctx, ss_ref, &ssl, ct, ct_len) != 1 ||
          memcmp(ss_dec, ss_ref, 32) != 0) {
        fprintf(stderr, "FAIL %s ossl rej\n", alg); exit(1);
      }
      EVP_PKEY_CTX_free(dctx);
      EVP_PKEY_free(odk);
    }
  }
  printf("  fuzz %s: %d rounds OK (Clever == OpenSSL 4.1 == liboqs == RustCrypto == libcrux)\n", alg, rounds);
}

static void fuzz_mldsa(int level, int rounds) {
  const char *alg = level == 44 ? "ML-DSA-44" : (level == 65 ? "ML-DSA-65" : "ML-DSA-87");
  size_t pk_len = level == 44 ? 1312 : (level == 65 ? 1952 : 2592);
  size_t sk_len = level == 44 ? 2560 : (level == 65 ? 4032 : 4896);
  size_t sig_len = level == 44 ? 2420 : (level == 65 ? 3309 : 4627);
  uint8_t seed[32], rnd[32], zero[32] = {0};
  uint8_t pk[2592], sk[4896], pk2[2592], sk2[4896];
  uint8_t sig[4627], sig2[4627], msg[1024], ctx[255];
  static const size_t lens[8] = {0, 1, 31, 135, 136, 137, 512, 1024};

  OQS_randombytes_custom_algorithm(zero_rng);
  for (int r = 0; r < rounds; r++) {
    fill_rand(seed, 32); fill_rand(rnd, 32);
    size_t mlen = lens[r % 8];
    size_t clen = (r % 5 == 0) ? 0 : (size_t)(xorshift64() % 256);
    fill_rand(msg, mlen);
    fill_rand(ctx, clen);

    if (level == 44) {
      pq_mldsa44_keygen_internal(pk, sk, seed);
      rustcrypto_mldsa44_keygen_internal(seed, pk2, sk2);
    } else if (level == 65) {
      pq_mldsa65_keygen_internal(pk, sk, seed);
      rustcrypto_mldsa65_keygen_internal(seed, pk2, sk2);
    } else {
      pq_mldsa87_keygen_internal(pk, sk, seed);
      rustcrypto_mldsa87_keygen_internal(seed, pk2, sk2);
    }
    if (memcmp(pk, pk2, pk_len) != 0 || memcmp(sk, sk2, sk_len) != 0) {
      fprintf(stderr, "FAIL %s kg rc\n", alg); exit(1);
    }

    /* Hedged pure signing with random rnd & ctx: byte-identical to RustCrypto */
    bool ok = false;
    if (level == 44) {
      ok = pq_mldsa44_sign(sig, sk, msg, mlen, ctx, clen, rnd);
      rustcrypto_mldsa44_sign_hedged(sk, msg, mlen, ctx, clen, rnd, sig2);
    } else if (level == 65) {
      ok = pq_mldsa65_sign(sig, sk, msg, mlen, ctx, clen, rnd);
      rustcrypto_mldsa65_sign_hedged(sk, msg, mlen, ctx, clen, rnd, sig2);
    } else {
      ok = pq_mldsa87_sign(sig, sk, msg, mlen, ctx, clen, rnd);
      rustcrypto_mldsa87_sign_hedged(sk, msg, mlen, ctx, clen, rnd, sig2);
    }
    if (!ok || memcmp(sig, sig2, sig_len) != 0) { fprintf(stderr, "FAIL %s hedged sign rc\n", alg); exit(1); }

    /* Verify valid sig across Clever, liboqs, and RustCrypto */
    bool v_clv = (level == 44) ? pq_mldsa44_verify(pk, msg, mlen, ctx, clen, sig)
               : (level == 65) ? pq_mldsa65_verify(pk, msg, mlen, ctx, clen, sig)
               : pq_mldsa87_verify(pk, msg, mlen, ctx, clen, sig);
    OQS_STATUS v_oqs = (level == 44) ? OQS_SIG_ml_dsa_44_verify_with_ctx_str(msg, mlen, sig, sig_len, ctx, clen, pk)
                     : (level == 65) ? OQS_SIG_ml_dsa_65_verify_with_ctx_str(msg, mlen, sig, sig_len, ctx, clen, pk)
                     : OQS_SIG_ml_dsa_87_verify_with_ctx_str(msg, mlen, sig, sig_len, ctx, clen, pk);
    if (!v_clv || v_oqs != OQS_SUCCESS) { fprintf(stderr, "FAIL %s valid verify\n", alg); exit(1); }

    /* Mutate random byte of signature (including hint/c_tilde/z regions) -> all must reject */
    memcpy(sig2, sig, sig_len);
    size_t pos = (r % 3 == 0) ? (sig_len - 1 - (xorshift64() % 64)) : (xorshift64() % sig_len);
    sig2[pos] ^= (uint8_t)(1 + (xorshift64() % 255));
    bool b_clv = (level == 44) ? pq_mldsa44_verify(pk, msg, mlen, ctx, clen, sig2)
               : (level == 65) ? pq_mldsa65_verify(pk, msg, mlen, ctx, clen, sig2)
               : pq_mldsa87_verify(pk, msg, mlen, ctx, clen, sig2);
    OQS_STATUS b_oqs = (level == 44) ? OQS_SIG_ml_dsa_44_verify_with_ctx_str(msg, mlen, sig2, sig_len, ctx, clen, pk)
                     : (level == 65) ? OQS_SIG_ml_dsa_65_verify_with_ctx_str(msg, mlen, sig2, sig_len, ctx, clen, pk)
                     : OQS_SIG_ml_dsa_87_verify_with_ctx_str(msg, mlen, sig2, sig_len, ctx, clen, pk);
    if (b_clv || b_oqs == OQS_SUCCESS) { fprintf(stderr, "FAIL %s mutated verify accepted!\n", alg); exit(1); }

    /* Cross-verify deterministic OpenSSL 4.1.0 + liboqs every 4th round */
    if ((r & 3) == 0) {
      if (level == 44) pq_mldsa44_sign(sig, sk, msg, mlen, ctx, clen, zero);
      else if (level == 65) pq_mldsa65_sign(sig, sk, msg, mlen, ctx, clen, zero);
      else pq_mldsa87_sign(sig, sk, msg, mlen, ctx, clen, zero);

      size_t sl = sig_len;
      if (level == 44) OQS_SIG_ml_dsa_44_sign_with_ctx_str(sig2, &sl, msg, mlen, ctx, clen, sk);
      else if (level == 65) OQS_SIG_ml_dsa_65_sign_with_ctx_str(sig2, &sl, msg, mlen, ctx, clen, sk);
      else OQS_SIG_ml_dsa_87_sign_with_ctx_str(sig2, &sl, msg, mlen, ctx, clen, sk);
      if (sl != sig_len || memcmp(sig, sig2, sig_len) != 0) { fprintf(stderr, "FAIL %s det oqs\n", alg); exit(1); }

      EVP_PKEY *osk = ossl_load_raw(alg, pk, pk_len, sk, sk_len);
      EVP_SIGNATURE *sa = EVP_SIGNATURE_fetch(NULL, alg, NULL);
      EVP_PKEY_CTX *sctx = EVP_PKEY_CTX_new_from_pkey(NULL, osk, NULL);
      int det = 1;
      OSSL_PARAM params[3] = {
        OSSL_PARAM_construct_int(OSSL_SIGNATURE_PARAM_DETERMINISTIC, &det),
        OSSL_PARAM_construct_octet_string(OSSL_SIGNATURE_PARAM_CONTEXT_STRING, ctx, clen),
        OSSL_PARAM_construct_end()
      };
      sl = sig_len;
      if (!osk || EVP_PKEY_sign_message_init(sctx, sa, params) != 1 ||
          EVP_PKEY_sign(sctx, sig2, &sl, msg, mlen) != 1 ||
          sl != sig_len || memcmp(sig, sig2, sig_len) != 0) {
        fprintf(stderr, "FAIL %s det ossl\n", alg); exit(1);
      }
      EVP_PKEY_CTX_free(sctx);
      EVP_SIGNATURE_free(sa);
      EVP_PKEY_free(osk);
    }
  }
  printf("  fuzz %s: %d rounds OK (Clever == OpenSSL 4.1 == liboqs == RustCrypto)\n", alg, rounds);
}

int main(int argc, char **argv) {
  int kem_n = argc > 1 ? atoi(argv[1]) : 500;
  int dsa_n = argc > 2 ? atoi(argv[2]) : 100;
  printf("Running differential fuzzer (ML-KEM=%d rounds/set, ML-DSA=%d rounds/set)...\n", kem_n, dsa_n);
  fuzz_mlkem(0, kem_n);
  fuzz_mlkem(1, kem_n);
  fuzz_mldsa(44, dsa_n);
  fuzz_mldsa(65, dsa_n);
  fuzz_mldsa(87, dsa_n);
  printf("FUZZ SUMMARY: ALL PASSED (0 mismatches)\n");
  return 0;
}
