/*
 * bench_pq.c — Head-to-head single-thread benchmark (-O3 -mcpu=native):
 *   Clever (clever-pq) vs OpenSSL 4.1 vs liboqs 0.16.0
 *   vs RustCrypto (ml-kem 0.3.4 / ml-dsa 0.1.2) vs Cryspen libcrux-ml-kem 0.0.11.
 *
 * Fairness guarantees:
 * - Every implementation is verified byte-for-byte (or cross-verified) BEFORE timing.
 * - ML-DSA Sign cycles over 64 distinct 64-byte messages in deterministic mode
 *   (all-zero rnd via OQS_randombytes_custom_algorithm for liboqs, deterministic=1 for
 *   OpenSSL, zero rnd for Clever & RustCrypto) so every implementation executes the
 *   EXACT same number of rejection attempts and outputs byte-identical signatures!
 * - OpenSSL EVP_PKEY handles are constructed outside the timed loop (giving OpenSSL
 *   its fastest idiomatic path without key-deserialization overhead).
 * - Paired rounds alternate implementation order to eliminate thermal/frequency drift.
 */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#include <oqs/oqs.h>

#include "clever_pq.h"
#ifdef PQ_BENCH_BASELINE
#include "clever_pq_baseline.h"
#endif
#include "rust_pq.h"
/* rscrypto 0.14.0 */
int rsc_mlkem768_keygen(const uint8_t*,const uint8_t*,uint8_t*,uint8_t*);
int rsc_mlkem768_encaps(const uint8_t*,const uint8_t*,uint8_t*,uint8_t*);
int rsc_mlkem768_decaps(const uint8_t*,const uint8_t*,uint8_t*);
void*rsc_mlkem768_pek_new(const uint8_t*); void*rsc_mlkem768_pdk_new(const uint8_t*);
int rsc_mlkem768_pek_encaps(const void*,const uint8_t*,uint8_t*,uint8_t*);
int rsc_mlkem768_pdk_decaps(const void*,const uint8_t*,uint8_t*);
int rsc_mlkem1024_keygen(const uint8_t*,const uint8_t*,uint8_t*,uint8_t*);
int rsc_mlkem1024_encaps(const uint8_t*,const uint8_t*,uint8_t*,uint8_t*);
int rsc_mlkem1024_decaps(const uint8_t*,const uint8_t*,uint8_t*);
void*rsc_mlkem1024_pek_new(const uint8_t*); void*rsc_mlkem1024_pdk_new(const uint8_t*);
int rsc_mlkem1024_pek_encaps(const void*,const uint8_t*,uint8_t*,uint8_t*);
int rsc_mlkem1024_pdk_decaps(const void*,const uint8_t*,uint8_t*);
void rsc_mlkem768_pek_free(void*); void rsc_mlkem768_pdk_free(void*);
void rsc_mlkem1024_pek_free(void*); void rsc_mlkem1024_pdk_free(void*);
void rsc_mldsa44_psk_free(void*); void rsc_mldsa44_ppk_free(void*);
void rsc_mldsa65_psk_free(void*); void rsc_mldsa65_ppk_free(void*);
void rsc_mldsa87_psk_free(void*); void rsc_mldsa87_ppk_free(void*);
#define RSC_DSA(L) int rsc_mldsa##L##_keygen(const uint8_t*,uint8_t*,uint8_t*); \
 int rsc_mldsa##L##_sign(const uint8_t*,const uint8_t*,size_t,uint8_t*); \
 int rsc_mldsa##L##_verify(const uint8_t*,const uint8_t*,size_t,const uint8_t*); \
 void*rsc_mldsa##L##_psk_new(const uint8_t*); void*rsc_mldsa##L##_ppk_new(const uint8_t*); \
 int rsc_mldsa##L##_psk_sign(const void*,const uint8_t*,size_t,uint8_t*); \
 int rsc_mldsa##L##_ppk_verify(const void*,const uint8_t*,size_t,const uint8_t*);
RSC_DSA(44) RSC_DSA(65) RSC_DSA(87)
#define RSC_KT(N) void*rsc_mlkem##N##_tek_new(const uint8_t*); void*rsc_mlkem##N##_tdk_new(const uint8_t*); \
 int rsc_mlkem##N##_tek_encaps(const void*,const uint8_t*,uint8_t*,uint8_t*); int rsc_mlkem##N##_tdk_decaps(const void*,const uint8_t*,uint8_t*); \
 int rsc_mlkem##N##_kex_plain(const uint8_t*,const uint8_t*,uint8_t*); int rsc_mlkem##N##_kex_prep(const uint8_t*,const uint8_t*,uint8_t*);
RSC_KT(768) RSC_KT(1024)
#define RSC_DT(L) void*rsc_mldsa##L##_tsk_new(const uint8_t*); void*rsc_mldsa##L##_tpk_new(const uint8_t*); \
 int rsc_mldsa##L##_tsk_sign(const void*,const uint8_t*,size_t,uint8_t*); int rsc_mldsa##L##_tpk_verify(const void*,const uint8_t*,size_t,const uint8_t*);
RSC_DT(44) RSC_DT(65) RSC_DT(87)

static inline uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void zero_rng(uint8_t *buf, size_t n) { memset(buf, 0, n); }

static uint8_t g_oqs_seed_buf[64];
static void fixed_seed_rng(uint8_t *buf, size_t n) {
  for (size_t i = 0; i < n; i++) buf[i] = g_oqs_seed_buf[i % 64];
}

static int cmp_dbl(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

static double median(double *v, int n) {
  qsort(v, (size_t)n, sizeof(double), cmp_dbl);
  return (n & 1) ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

#define MAX_ROUNDS 25
#define N_MSGS 64

typedef struct {
  const char *name;
  double (*fn)(void *ctx, int iters);
  void *ctx;
} Impl;

static void run_bench_row(const char *op, Impl *impls, int n_impls, int iters, int rounds) {
  double times[10][MAX_ROUNDS];
  /* Warmup */
  for (int k = 0; k < n_impls; k++) (void)impls[k].fn(impls[k].ctx, iters / 8 + 1);
  for (int r = 0; r < rounds; r++) {
    for (int step = 0; step < n_impls; step++) {
      int k = (r & 1) ? (n_impls - 1 - step) : step;
      times[k][r] = impls[k].fn(impls[k].ctx, iters);
    }
  }
#ifdef PQ_BENCH_BASELINE
  double ratios[MAX_ROUNDS];
  for (int r = 0; r < rounds; r++) ratios[r] = times[1][r] / times[0][r];
  double paired = median(ratios, rounds);
#endif
  double meds[10];
  for (int k = 0; k < n_impls; k++) meds[k] = median(times[k], rounds);
  printf("%-22s", op);
  for (int k = 0; k < n_impls; k++) {
    if (k == 0) printf(" | %8.2f us", meds[k]);
    else printf(" | %s %8.2f us (%5.2fx)", impls[k].name, meds[k], meds[k] / meds[0]);
  }
#ifdef PQ_BENCH_BASELINE
  printf(" | paired baseline/candidate %.4fx", paired);
#endif
  printf("\n");
  fflush(stdout);
}

/* ---------------- OpenSSL helpers ---------------- */

static EVP_PKEY *ossl_load_raw_key(const char *alg, const uint8_t *pub, size_t pub_len,
                                   const uint8_t *priv, size_t priv_len) {
  EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_from_name(NULL, alg, NULL);
  if (!ctx) return NULL;
  OSSL_PARAM_BLD *bld = OSSL_PARAM_BLD_new();
  if (pub) OSSL_PARAM_BLD_push_octet_string(bld, OSSL_PKEY_PARAM_PUB_KEY, pub, pub_len);
  if (priv) OSSL_PARAM_BLD_push_octet_string(bld, OSSL_PKEY_PARAM_PRIV_KEY, priv, priv_len);
  OSSL_PARAM *params = OSSL_PARAM_BLD_to_param(bld);
  EVP_PKEY *pkey = NULL;
  int sel = priv ? EVP_PKEY_KEYPAIR : EVP_PKEY_PUBLIC_KEY;
  if (EVP_PKEY_fromdata_init(ctx) != 1 || EVP_PKEY_fromdata(ctx, &pkey, sel, params) != 1) {
    pkey = NULL;
  }
  OSSL_PARAM_free(params);
  OSSL_PARAM_BLD_free(bld);
  EVP_PKEY_CTX_free(ctx);
  return pkey;
}

/* ---------------- ML-KEM benchmark contexts ---------------- */

typedef struct {
  int is1024;
  uint8_t d[32], z[32], dz[64], m[32];
  uint8_t ek[1568], dk[3168], ct[1568], ss[32];
  EVP_PKEY *ossl_ek;
  EVP_PKEY *ossl_dk;
  void *rek, *rdk, *tek, *tdk;
  uint8_t cpek[2 * 5136], cpdk[2 * 1040];
} KemCtx;

typedef struct {
  int level;
  uint8_t seed[32];
  uint8_t pk[2592], sk[4896];
  uint8_t msgs[N_MSGS][64];
  uint8_t sigs[N_MSGS][4627];
  uint8_t zero_rnd[32];
  EVP_PKEY *ossl_pk;
  EVP_PKEY *ossl_sk;
  uint8_t sink;
  void *rsk, *rpk, *tsk, *tpk;
  uint8_t cppk[4 * 16400], cpsk[4 * 5896];
} DsaCtx;

#define BENCH_CALLBACK(name) name##_clever
#define BENCH_EXPORT(name) name
#include "clever_ops.inc"
#undef BENCH_CALLBACK
#undef BENCH_EXPORT

#ifdef PQ_BENCH_BASELINE
#define BENCH_CALLBACK(name) name##_baseline
#define BENCH_EXPORT(name) baseline_##name
#include "clever_ops.inc"
#undef BENCH_CALLBACK
#undef BENCH_EXPORT
#define BENCH_BASELINE(name) {"Baseline", name##_baseline, &c},
#else
#define BENCH_BASELINE(name)
#endif

static double kem_keygen_ossl(void *v, int iters) {
  KemCtx *c = v;
  const char *alg = c->is1024 ? "ML-KEM-1024" : "ML-KEM-768";
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    EVP_PKEY *k = EVP_PKEY_Q_keygen(NULL, NULL, alg);
    if (!k) abort();
    EVP_PKEY_free(k);
  }
  return (double)(now_ns() - t0) / (double)iters / 1000.0;
}

static double kem_keygen_oqs(void *v, int iters) {
  KemCtx *c = v;
  uint8_t ek[1568], dk[3168];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    c->dz[0] = (uint8_t)i;
    if (c->is1024) OQS_KEM_ml_kem_1024_keypair_derand(ek, dk, c->dz);
    else OQS_KEM_ml_kem_768_keypair_derand(ek, dk, c->dz);
  }
  uint64_t dt = now_ns() - t0;
  c->ss[0] ^= ek[0] ^ dk[0];
  return (double)dt / (double)iters / 1000.0;
}

static double kem_keygen_rustcrypto(void *v, int iters) {
  KemCtx *c = v;
  uint8_t ek[1568], dk[3168];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    c->d[0] = (uint8_t)i;
    if (c->is1024) rustcrypto_mlkem1024_keygen_internal(c->d, c->z, ek, dk);
    else rustcrypto_mlkem768_keygen_internal(c->d, c->z, ek, dk);
  }
  uint64_t dt = now_ns() - t0;
  c->ss[0] ^= ek[0] ^ dk[0];
  return (double)dt / (double)iters / 1000.0;
}

static double kem_keygen_libcrux(void *v, int iters) {
  KemCtx *c = v;
  uint8_t ek[1568], dk[3168];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    c->d[0] = (uint8_t)i;
    if (c->is1024) libcrux_mlkem1024_keygen_internal(c->d, c->z, ek, dk);
    else libcrux_mlkem768_keygen_internal(c->d, c->z, ek, dk);
  }
  uint64_t dt = now_ns() - t0;
  c->ss[0] ^= ek[0] ^ dk[0];
  return (double)dt / (double)iters / 1000.0;
}

static double kem_encaps_ossl(void *v, int iters) {
  KemCtx *c = v;
  uint8_t ct[1568], ss[32];
  size_t ct_len = c->is1024 ? 1568 : 1088, ss_len = 32;
  EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_from_pkey(NULL, c->ossl_ek, NULL);
  if (!ctx || EVP_PKEY_encapsulate_init(ctx, NULL) != 1) abort();
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    ct_len = c->is1024 ? 1568 : 1088;
    ss_len = 32;
    if (EVP_PKEY_encapsulate(ctx, ct, &ct_len, ss, &ss_len) != 1) abort();
  }
  uint64_t dt = now_ns() - t0;
  EVP_PKEY_CTX_free(ctx);
  c->ss[0] ^= ct[0] ^ ss[0];
  return (double)dt / (double)iters / 1000.0;
}

static double kem_encaps_oqs(void *v, int iters) {
  KemCtx *c = v;
  uint8_t ct[1568], ss[32];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    c->m[0] = (uint8_t)i;
    if (c->is1024) OQS_KEM_ml_kem_1024_encaps_derand(ct, ss, c->ek, c->m);
    else OQS_KEM_ml_kem_768_encaps_derand(ct, ss, c->ek, c->m);
  }
  uint64_t dt = now_ns() - t0;
  c->ss[0] ^= ct[0] ^ ss[0];
  return (double)dt / (double)iters / 1000.0;
}

static double kem_encaps_rustcrypto(void *v, int iters) {
  KemCtx *c = v;
  uint8_t ct[1568], ss[32];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    c->m[0] = (uint8_t)i;
    if (c->is1024) rustcrypto_mlkem1024_encaps_internal(c->ek, c->m, ct, ss);
    else rustcrypto_mlkem768_encaps_internal(c->ek, c->m, ct, ss);
  }
  uint64_t dt = now_ns() - t0;
  c->ss[0] ^= ct[0] ^ ss[0];
  return (double)dt / (double)iters / 1000.0;
}

static double kem_encaps_libcrux(void *v, int iters) {
  KemCtx *c = v;
  uint8_t ct[1568], ss[32];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    c->m[0] = (uint8_t)i;
    if (c->is1024) libcrux_mlkem1024_encaps_internal(c->ek, c->m, ct, ss);
    else libcrux_mlkem768_encaps_internal(c->ek, c->m, ct, ss);
  }
  uint64_t dt = now_ns() - t0;
  c->ss[0] ^= ct[0] ^ ss[0];
  return (double)dt / (double)iters / 1000.0;
}

static double kem_decaps_ossl(void *v, int iters) {
  KemCtx *c = v;
  uint8_t ss[32];
  size_t ct_len = c->is1024 ? 1568 : 1088, ss_len = 32;
  EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_from_pkey(NULL, c->ossl_dk, NULL);
  if (!ctx || EVP_PKEY_decapsulate_init(ctx, NULL) != 1) abort();
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    ss_len = 32;
    if (EVP_PKEY_decapsulate(ctx, ss, &ss_len, c->ct, ct_len) != 1) abort();
  }
  uint64_t dt = now_ns() - t0;
  EVP_PKEY_CTX_free(ctx);
  c->ss[0] ^= ss[0];
  return (double)dt / (double)iters / 1000.0;
}

static double kem_decaps_oqs(void *v, int iters) {
  KemCtx *c = v;
  uint8_t ss[32];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    if (c->is1024) OQS_KEM_ml_kem_1024_decaps(ss, c->ct, c->dk);
    else OQS_KEM_ml_kem_768_decaps(ss, c->ct, c->dk);
  }
  uint64_t dt = now_ns() - t0;
  c->ss[0] ^= ss[0];
  return (double)dt / (double)iters / 1000.0;
}

static double kem_decaps_rustcrypto(void *v, int iters) {
  KemCtx *c = v;
  uint8_t ss[32];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    if (c->is1024) rustcrypto_mlkem1024_decaps(c->dk, c->ct, ss);
    else rustcrypto_mlkem768_decaps(c->dk, c->ct, ss);
  }
  uint64_t dt = now_ns() - t0;
  c->ss[0] ^= ss[0];
  return (double)dt / (double)iters / 1000.0;
}

static double kem_decaps_libcrux(void *v, int iters) {
  KemCtx *c = v;
  uint8_t ss[32];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    if (c->is1024) libcrux_mlkem1024_decaps(c->dk, c->ct, ss);
    else libcrux_mlkem768_decaps(c->dk, c->ct, ss);
  }
  uint64_t dt = now_ns() - t0;
  c->ss[0] ^= ss[0];
  return (double)dt / (double)iters / 1000.0;
}


static double kem_keygen_rsc(void *v, int iters) {
  KemCtx *c = v; uint8_t ek[1568], dk[3168]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { c->d[0] = (uint8_t)i;
    if (c->is1024) rsc_mlkem1024_keygen(c->d, c->z, ek, dk); else rsc_mlkem768_keygen(c->d, c->z, ek, dk); }
  uint64_t dt = now_ns() - t0; c->ss[0] ^= ek[0] ^ dk[0]; return (double)dt / iters / 1000.0; }
static double kem_encaps_rsc(void *v, int iters) {
  KemCtx *c = v; uint8_t ct[1568], ss[32]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { c->m[0] = (uint8_t)i;
    if (c->is1024) rsc_mlkem1024_encaps(c->ek, c->m, ct, ss); else rsc_mlkem768_encaps(c->ek, c->m, ct, ss); }
  uint64_t dt = now_ns() - t0; c->ss[0] ^= ct[0] ^ ss[0]; return (double)dt / iters / 1000.0; }
static double kem_decaps_rsc(void *v, int iters) {
  KemCtx *c = v; uint8_t ss[32]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    if (c->is1024) rsc_mlkem1024_decaps(c->dk, c->ct, ss); else rsc_mlkem768_decaps(c->dk, c->ct, ss); }
  uint64_t dt = now_ns() - t0; c->ss[0] ^= ss[0]; return (double)dt / iters / 1000.0; }
static double kem_encaps_rscp(void *v, int iters) {
  KemCtx *c = v; uint8_t ct[1568], ss[32]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { c->m[0] = (uint8_t)i;
    if (c->is1024) rsc_mlkem1024_pek_encaps(c->rek, c->m, ct, ss); else rsc_mlkem768_pek_encaps(c->rek, c->m, ct, ss); }
  uint64_t dt = now_ns() - t0; c->ss[0] ^= ct[0] ^ ss[0]; return (double)dt / iters / 1000.0; }
static double kem_decaps_rscp(void *v, int iters) {
  KemCtx *c = v; uint8_t ss[32]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    if (c->is1024) rsc_mlkem1024_pdk_decaps(c->rdk, c->ct, ss); else rsc_mlkem768_pdk_decaps(c->rdk, c->ct, ss); }
  uint64_t dt = now_ns() - t0; c->ss[0] ^= ss[0]; return (double)dt / iters / 1000.0; }
#define DSEL(L,f) ((L)==44 ? rsc_mldsa44_##f : (L)==65 ? rsc_mldsa65_##f : rsc_mldsa87_##f)
static double dsa_keygen_rsc(void *v, int iters) {
  DsaCtx *c = v; uint8_t pk[2592], sk[4896]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { c->seed[0] = (uint8_t)i; DSEL(c->level, keygen)(c->seed, pk, sk); }
  uint64_t dt = now_ns() - t0; c->sink ^= pk[0] ^ sk[0]; return (double)dt / iters / 1000.0; }
static double dsa_sign_rsc(void *v, int iters) {
  DsaCtx *c = v; uint8_t sig[4627]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) DSEL(c->level, sign)(c->sk, c->msgs[i % N_MSGS], 64, sig);
  uint64_t dt = now_ns() - t0; c->sink ^= sig[0]; return (double)dt / iters / 1000.0; }
static double dsa_verify_rsc(void *v, int iters) {
  DsaCtx *c = v; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { int j = i % N_MSGS; if (DSEL(c->level, verify)(c->pk, c->msgs[j], 64, c->sigs[j]) != 1) abort(); }
  return (double)(now_ns() - t0) / iters / 1000.0; }
static double dsa_sign_rscp(void *v, int iters) {
  DsaCtx *c = v; uint8_t sig[4627]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) DSEL(c->level, psk_sign)(c->rsk, c->msgs[i % N_MSGS], 64, sig);
  uint64_t dt = now_ns() - t0; c->sink ^= sig[0]; return (double)dt / iters / 1000.0; }
static double dsa_verify_rscp(void *v, int iters) {
  DsaCtx *c = v; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { int j = i % N_MSGS; if (DSEL(c->level, ppk_verify)(c->rpk, c->msgs[j], 64, c->sigs[j]) != 1) abort(); }
  return (double)(now_ns() - t0) / iters / 1000.0; }

static double kem_encaps_rsct(void *v, int iters) {
  KemCtx *c = v; uint8_t ct[1568], ss[32]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { c->m[0] = (uint8_t)i;
    if (c->is1024) rsc_mlkem1024_tek_encaps(c->tek, c->m, ct, ss); else rsc_mlkem768_tek_encaps(c->tek, c->m, ct, ss); }
  uint64_t dt = now_ns() - t0; c->ss[0] ^= ct[0] ^ ss[0]; return (double)dt / iters / 1000.0; }
static double kem_decaps_rsct(void *v, int iters) {
  KemCtx *c = v; uint8_t ss[32]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    if (c->is1024) rsc_mlkem1024_tdk_decaps(c->tdk, c->ct, ss); else rsc_mlkem768_tdk_decaps(c->tdk, c->ct, ss); }
  uint64_t dt = now_ns() - t0; c->ss[0] ^= ss[0]; return (double)dt / iters / 1000.0; }
/* full ephemeral exchange: keygen, ek validation on the receiving side, encaps, decaps */
static double kex_clever(void *v, int iters) {
  KemCtx *c = v; uint8_t ek[1568], dk[3168], ct[1568], s1[32], s2[32]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { c->d[0] = (uint8_t)i; c->m[0] = (uint8_t)i;
    if (c->is1024) { pq_mlkem1024_keygen_internal(ek, dk, c->d, c->z); if (!pq_mlkem1024_check_ek(ek)) abort();
      pq_mlkem1024_encaps_internal(ct, s1, ek, c->m); pq_mlkem1024_decaps(s2, dk, ct); }
    else { pq_mlkem768_keygen_internal(ek, dk, c->d, c->z); if (!pq_mlkem768_check_ek(ek)) abort();
      pq_mlkem768_encaps_internal(ct, s1, ek, c->m); pq_mlkem768_decaps(s2, dk, ct); }
    if (memcmp(s1, s2, 32)) abort(); }
  uint64_t dt = now_ns() - t0; c->ss[0] ^= s2[0]; return (double)dt / iters / 1000.0; }
static double kex_rsc(void *v, int iters) {
  KemCtx *c = v; uint8_t s[32]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { c->dz[0] = (uint8_t)i; c->m[0] = (uint8_t)i;
    if ((c->is1024 ? rsc_mlkem1024_kex_plain : rsc_mlkem768_kex_plain)(c->dz, c->m, s)) abort(); }
  uint64_t dt = now_ns() - t0; c->ss[0] ^= s[0]; return (double)dt / iters / 1000.0; }
static double kex_rscp(void *v, int iters) {
  KemCtx *c = v; uint8_t s[32]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { c->dz[0] = (uint8_t)i; c->m[0] = (uint8_t)i;
    if ((c->is1024 ? rsc_mlkem1024_kex_prep : rsc_mlkem768_kex_prep)(c->dz, c->m, s)) abort(); }
  uint64_t dt = now_ns() - t0; c->ss[0] ^= s[0]; return (double)dt / iters / 1000.0; }
static double dsa_sign_rsct(void *v, int iters) {
  DsaCtx *c = v; uint8_t sig[4627]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) DSEL(c->level, tsk_sign)(c->tsk, c->msgs[i % N_MSGS], 64, sig);
  uint64_t dt = now_ns() - t0; c->sink ^= sig[0]; return (double)dt / iters / 1000.0; }
static double dsa_verify_rsct(void *v, int iters) {
  DsaCtx *c = v; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { int j = i % N_MSGS; if (DSEL(c->level, tpk_verify)(c->tpk, c->msgs[j], 64, c->sigs[j]) != 1) abort(); }
  return (double)(now_ns() - t0) / iters / 1000.0; }

/* ---- clever-pq prepared keys ---- */
static double kem_encaps_cprep(void *v, int iters) {
  KemCtx *c = v; uint8_t ct[1568], ss[32]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { c->m[0] = (uint8_t)i;
    if (c->is1024) pq_mlkem1024_encaps_prepared_internal(ct, ss, c->cpek, c->m); else pq_mlkem768_encaps_prepared_internal(ct, ss, c->cpek, c->m); }
  uint64_t dt = now_ns() - t0; c->ss[0] ^= ct[0] ^ ss[0]; return (double)dt / iters / 1000.0; }
static double kem_decaps_cprep(void *v, int iters) {
  KemCtx *c = v; uint8_t ss[32]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    if (c->is1024) pq_mlkem1024_decaps_prepared(ss, c->cpek, c->cpdk, c->ct); else pq_mlkem768_decaps_prepared(ss, c->cpek, c->cpdk, c->ct); }
  uint64_t dt = now_ns() - t0; c->ss[0] ^= ss[0]; return (double)dt / iters / 1000.0; }
static double kem_prep_ek_clever(void *v, int iters) {
  KemCtx *c = v; static uint8_t t[2 * 5136]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { if (!(c->is1024 ? pq_mlkem1024_prepare_ek(t, c->ek) : pq_mlkem768_prepare_ek(t, c->ek))) abort(); }
  uint64_t dt = now_ns() - t0; c->ss[0] ^= (uint8_t)t[0]; return (double)dt / iters / 1000.0; }
static double kem_prep_dk_clever(void *v, int iters) {
  KemCtx *c = v; static uint8_t t[2 * 5136], u[2 * 1040]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { if (!(c->is1024 ? pq_mlkem1024_prepare_dk(t, u, c->dk) : pq_mlkem768_prepare_dk(t, u, c->dk))) abort(); }
  uint64_t dt = now_ns() - t0; c->ss[0] ^= (uint8_t)u[0]; return (double)dt / iters / 1000.0; }
static double kem_prep_ek_rsc(void *v, int iters) {
  KemCtx *c = v; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    void *h = c->is1024 ? rsc_mlkem1024_pek_new(c->ek) : rsc_mlkem768_pek_new(c->ek); if (!h) abort();
    if (c->is1024) rsc_mlkem1024_pek_free(h); else rsc_mlkem768_pek_free(h); }
  return (double)(now_ns() - t0) / iters / 1000.0; }
static double kem_prep_dk_rsc(void *v, int iters) {
  KemCtx *c = v; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    void *h = c->is1024 ? rsc_mlkem1024_pdk_new(c->dk) : rsc_mlkem768_pdk_new(c->dk); if (!h) abort();
    if (c->is1024) rsc_mlkem1024_pdk_free(h); else rsc_mlkem768_pdk_free(h); }
  return (double)(now_ns() - t0) / iters / 1000.0; }
#define CDSA(L, f) ((L)==44 ? pq_mldsa44_##f : (L)==65 ? pq_mldsa65_##f : pq_mldsa87_##f)
static double dsa_sign_cprep(void *v, int iters) {
  DsaCtx *c = v; uint8_t sig[4627]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) CDSA(c->level, sign_prepared)(sig, c->cppk, c->cpsk, c->msgs[i % N_MSGS], 64, NULL, 0, c->zero_rnd);
  uint64_t dt = now_ns() - t0; c->sink ^= sig[0]; return (double)dt / iters / 1000.0; }
static double dsa_verify_cprep(void *v, int iters) {
  DsaCtx *c = v; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { int j = i % N_MSGS; if (!CDSA(c->level, verify_prepared)(c->cppk, c->msgs[j], 64, NULL, 0, c->sigs[j])) abort(); }
  return (double)(now_ns() - t0) / iters / 1000.0; }
static double dsa_prep_pk_clever(void *v, int iters) {
  DsaCtx *c = v; static uint8_t t[4 * 16400]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) CDSA(c->level, prepare_pk)(t, c->pk);
  uint64_t dt = now_ns() - t0; c->sink ^= (uint8_t)t[0]; return (double)dt / iters / 1000.0; }
static double dsa_prep_sk_clever(void *v, int iters) {
  DsaCtx *c = v; static uint8_t t[4 * 16400], u[4 * 5896]; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) if (!CDSA(c->level, prepare_sk)(t, u, c->sk)) abort();
  uint64_t dt = now_ns() - t0; c->sink ^= (uint8_t)u[0]; return (double)dt / iters / 1000.0; }
static double dsa_prep_pk_rsc(void *v, int iters) {
  DsaCtx *c = v; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { void *h = DSEL(c->level, ppk_new)(c->pk); if (!h) abort(); DSEL(c->level, ppk_free)(h); }
  return (double)(now_ns() - t0) / iters / 1000.0; }
static double dsa_prep_sk_rsc(void *v, int iters) {
  DsaCtx *c = v; uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) { void *h = DSEL(c->level, psk_new)(c->sk); if (!h) abort(); DSEL(c->level, psk_free)(h); }
  return (double)(now_ns() - t0) / iters / 1000.0; }

static void bench_mlkem(int is1024, int iters, int rounds) {
  KemCtx c = {0};
  c.is1024 = is1024;
  for (int i = 0; i < 32; i++) {
    c.d[i] = (uint8_t)(i * 7 + 1);
    c.z[i] = (uint8_t)(i * 11 + 3);
    c.m[i] = (uint8_t)(i * 13 + 5);
  }
  memcpy(c.dz, c.d, 32);
  memcpy(c.dz + 32, c.z, 32);
  size_t ek_len = is1024 ? 1568 : 1184;
  size_t dk_len = is1024 ? 3168 : 2400;
  size_t ct_len = is1024 ? 1568 : 1088;

  /* Verify all 5 implementations agree byte-for-byte BEFORE timing */
  uint8_t ek2[1568], dk2[3168], ct2[1568], ss2[32], ss_dec[32];
  if (is1024) {
    pq_mlkem1024_keygen_internal(c.ek, c.dk, c.d, c.z);
    OQS_KEM_ml_kem_1024_keypair_derand(ek2, dk2, c.dz);
    if (memcmp(c.ek, ek2, ek_len) != 0 || memcmp(c.dk, dk2, dk_len) != 0) abort();
    rustcrypto_mlkem1024_keygen_internal(c.d, c.z, ek2, dk2);
    if (memcmp(c.ek, ek2, ek_len) != 0 || memcmp(c.dk, dk2, dk_len) != 0) abort();
    libcrux_mlkem1024_keygen_internal(c.d, c.z, ek2, dk2);
    if (memcmp(c.ek, ek2, ek_len) != 0 || memcmp(c.dk, dk2, dk_len) != 0) abort();
    pq_mlkem1024_encaps_internal(c.ct, c.ss, c.ek, c.m);
    OQS_KEM_ml_kem_1024_encaps_derand(ct2, ss2, c.ek, c.m);
    if (memcmp(c.ct, ct2, ct_len) != 0 || memcmp(c.ss, ss2, 32) != 0) abort();
    rustcrypto_mlkem1024_encaps_internal(c.ek, c.m, ct2, ss2);
    if (memcmp(c.ct, ct2, ct_len) != 0 || memcmp(c.ss, ss2, 32) != 0) abort();
    libcrux_mlkem1024_encaps_internal(c.ek, c.m, ct2, ss2);
    if (memcmp(c.ct, ct2, ct_len) != 0 || memcmp(c.ss, ss2, 32) != 0) abort();
    pq_mlkem1024_decaps(ss_dec, c.dk, c.ct);
    if (memcmp(ss_dec, c.ss, 32) != 0) abort();
    OQS_KEM_ml_kem_1024_decaps(ss_dec, c.ct, c.dk);
    if (memcmp(ss_dec, c.ss, 32) != 0) abort();
    rustcrypto_mlkem1024_decaps(c.dk, c.ct, ss_dec);
    if (memcmp(ss_dec, c.ss, 32) != 0) abort();
    libcrux_mlkem1024_decaps(c.dk, c.ct, ss_dec);
    if (memcmp(ss_dec, c.ss, 32) != 0) abort();
  } else {
    pq_mlkem768_keygen_internal(c.ek, c.dk, c.d, c.z);
    OQS_KEM_ml_kem_768_keypair_derand(ek2, dk2, c.dz);
    if (memcmp(c.ek, ek2, ek_len) != 0 || memcmp(c.dk, dk2, dk_len) != 0) abort();
    rustcrypto_mlkem768_keygen_internal(c.d, c.z, ek2, dk2);
    if (memcmp(c.ek, ek2, ek_len) != 0 || memcmp(c.dk, dk2, dk_len) != 0) abort();
    libcrux_mlkem768_keygen_internal(c.d, c.z, ek2, dk2);
    if (memcmp(c.ek, ek2, ek_len) != 0 || memcmp(c.dk, dk2, dk_len) != 0) abort();
    pq_mlkem768_encaps_internal(c.ct, c.ss, c.ek, c.m);
    OQS_KEM_ml_kem_768_encaps_derand(ct2, ss2, c.ek, c.m);
    if (memcmp(c.ct, ct2, ct_len) != 0 || memcmp(c.ss, ss2, 32) != 0) abort();
    rustcrypto_mlkem768_encaps_internal(c.ek, c.m, ct2, ss2);
    if (memcmp(c.ct, ct2, ct_len) != 0 || memcmp(c.ss, ss2, 32) != 0) abort();
    libcrux_mlkem768_encaps_internal(c.ek, c.m, ct2, ss2);
    if (memcmp(c.ct, ct2, ct_len) != 0 || memcmp(c.ss, ss2, 32) != 0) abort();
    pq_mlkem768_decaps(ss_dec, c.dk, c.ct);
    if (memcmp(ss_dec, c.ss, 32) != 0) abort();
    OQS_KEM_ml_kem_768_decaps(ss_dec, c.ct, c.dk);
    if (memcmp(ss_dec, c.ss, 32) != 0) abort();
    rustcrypto_mlkem768_decaps(c.dk, c.ct, ss_dec);
    if (memcmp(ss_dec, c.ss, 32) != 0) abort();
    libcrux_mlkem768_decaps(c.dk, c.ct, ss_dec);
    if (memcmp(ss_dec, c.ss, 32) != 0) abort();
  }
  {
    uint8_t e3[1568], d3[3168], c3[1568], s3[32];
    if (is1024) { rsc_mlkem1024_keygen(c.d, c.z, e3, d3); } else { rsc_mlkem768_keygen(c.d, c.z, e3, d3); }
    if (memcmp(c.ek, e3, ek_len) || memcmp(c.dk, d3, dk_len)) { fprintf(stderr, "rscrypto keygen mismatch\n"); abort(); }
    if (is1024) rsc_mlkem1024_encaps(c.ek, c.m, c3, s3); else rsc_mlkem768_encaps(c.ek, c.m, c3, s3);
    if (memcmp(c.ct, c3, ct_len) || memcmp(c.ss, s3, 32)) { fprintf(stderr, "rscrypto encaps mismatch\n"); abort(); }
    if (is1024) rsc_mlkem1024_decaps(c.dk, c.ct, s3); else rsc_mlkem768_decaps(c.dk, c.ct, s3);
    if (memcmp(c.ss, s3, 32)) { fprintf(stderr, "rscrypto decaps mismatch\n"); abort(); }
    c.rek = is1024 ? rsc_mlkem1024_pek_new(c.ek) : rsc_mlkem768_pek_new(c.ek);
    c.rdk = is1024 ? rsc_mlkem1024_pdk_new(c.dk) : rsc_mlkem768_pdk_new(c.dk);
    if (!c.rek || !c.rdk) abort();
    c.tek = is1024 ? rsc_mlkem1024_tek_new(c.ek) : rsc_mlkem768_tek_new(c.ek);
    c.tdk = is1024 ? rsc_mlkem1024_tdk_new(c.dk) : rsc_mlkem768_tdk_new(c.dk);
    if (!c.tek || !c.tdk) abort();
    if (is1024) rsc_mlkem1024_tek_encaps(c.tek, c.m, c3, s3); else rsc_mlkem768_tek_encaps(c.tek, c.m, c3, s3);
    if (memcmp(c.ct, c3, ct_len) || memcmp(c.ss, s3, 32)) { fprintf(stderr, "rscrypto typed encaps mismatch\n"); abort(); }
    if (is1024) rsc_mlkem1024_tdk_decaps(c.tdk, c.ct, s3); else rsc_mlkem768_tdk_decaps(c.tdk, c.ct, s3);
    if (memcmp(c.ss, s3, 32)) { fprintf(stderr, "rscrypto typed decaps mismatch\n"); abort(); }
    /* exchange variants agree with clever on shared secret for the base seed */
    if ((is1024 ? rsc_mlkem1024_kex_plain : rsc_mlkem768_kex_plain)(c.dz, c.m, s3) || memcmp(s3, c.ss, 32)) { fprintf(stderr, "kex_plain mismatch\n"); abort(); }
    if ((is1024 ? rsc_mlkem1024_kex_prep : rsc_mlkem768_kex_prep)(c.dz, c.m, s3) || memcmp(s3, c.ss, 32)) { fprintf(stderr, "kex_prep mismatch\n"); abort(); }
    if (is1024) rsc_mlkem1024_pek_encaps(c.rek, c.m, c3, s3); else rsc_mlkem768_pek_encaps(c.rek, c.m, c3, s3);
    if (memcmp(c.ct, c3, ct_len) || memcmp(c.ss, s3, 32)) { fprintf(stderr, "rscrypto prepared encaps mismatch\n"); abort(); }
    if (is1024) rsc_mlkem1024_pdk_decaps(c.rdk, c.ct, s3); else rsc_mlkem768_pdk_decaps(c.rdk, c.ct, s3);
    if (memcmp(c.ss, s3, 32)) { fprintf(stderr, "rscrypto prepared decaps mismatch\n"); abort(); }
    if (!(is1024 ? pq_mlkem1024_prepare_ek(c.cpek, c.ek) : pq_mlkem768_prepare_ek(c.cpek, c.ek))) abort();
    static uint8_t chk[2 * 5136];
    if (!(is1024 ? pq_mlkem1024_prepare_dk(chk, c.cpdk, c.dk) : pq_mlkem768_prepare_dk(chk, c.cpdk, c.dk))) abort();
    if (memcmp(chk, c.cpek, sizeof chk)) { fprintf(stderr, "clever pek mismatch\n"); abort(); }
    if (is1024) pq_mlkem1024_encaps_prepared_internal(c3, s3, c.cpek, c.m); else pq_mlkem768_encaps_prepared_internal(c3, s3, c.cpek, c.m);
    if (memcmp(c.ct, c3, ct_len) || memcmp(c.ss, s3, 32)) { fprintf(stderr, "clever prepared encaps mismatch\n"); abort(); }
    if (is1024) pq_mlkem1024_decaps_prepared(s3, c.cpek, c.cpdk, c.ct); else pq_mlkem768_decaps_prepared(s3, c.cpek, c.cpdk, c.ct);
    if (memcmp(c.ss, s3, 32)) { fprintf(stderr, "clever prepared decaps mismatch\n"); abort(); }
  }
  const char *alg = is1024 ? "ML-KEM-1024" : "ML-KEM-768";
  c.ossl_ek = ossl_load_raw_key(alg, c.ek, ek_len, NULL, 0);
  c.ossl_dk = ossl_load_raw_key(alg, NULL, 0, c.dk, dk_len);
  if (!c.ossl_ek || !c.ossl_dk) { fprintf(stderr, "OpenSSL load %s failed\n", alg); abort(); }
  /* Cross-verify OpenSSL decaps on Clever's ct */
  EVP_PKEY_CTX *dctx = EVP_PKEY_CTX_new_from_pkey(NULL, c.ossl_dk, NULL);
  size_t sslen = 32;
  if (EVP_PKEY_decapsulate_init(dctx, NULL) != 1 ||
      EVP_PKEY_decapsulate(dctx, ss_dec, &sslen, c.ct, ct_len) != 1 ||
      memcmp(ss_dec, c.ss, 32) != 0) {
    fprintf(stderr, "OpenSSL decaps cross-verify failed\n"); abort();
  }
  EVP_PKEY_CTX_free(dctx);

  Impl kg[] = {
    {"Clever", kem_keygen_clever, &c},
    BENCH_BASELINE(kem_keygen)
    {"OpenSSL", kem_keygen_ossl, &c},
    {"liboqs", kem_keygen_oqs, &c},
    {"RustCrypto", kem_keygen_rustcrypto, &c},
    {"libcrux", kem_keygen_libcrux, &c},
    {"rscrypto", kem_keygen_rsc, &c},
  };
  Impl en[] = {
    {"Clever", kem_encaps_clever, &c},
    BENCH_BASELINE(kem_encaps)
    {"OpenSSL", kem_encaps_ossl, &c},
    {"liboqs", kem_encaps_oqs, &c},
    {"RustCrypto", kem_encaps_rustcrypto, &c},
    {"libcrux", kem_encaps_libcrux, &c},
    {"rscrypto", kem_encaps_rsc, &c},
    {"rscrypto-typed", kem_encaps_rsct, &c},
    {"rscrypto-prep", kem_encaps_rscp, &c},
    {"Clever-prep", kem_encaps_cprep, &c},
  };
  Impl de[] = {
    {"Clever", kem_decaps_clever, &c},
    BENCH_BASELINE(kem_decaps)
    {"OpenSSL", kem_decaps_ossl, &c},
    {"liboqs", kem_decaps_oqs, &c},
    {"RustCrypto", kem_decaps_rustcrypto, &c},
    {"libcrux", kem_decaps_libcrux, &c},
    {"rscrypto", kem_decaps_rsc, &c},
    {"rscrypto-typed", kem_decaps_rsct, &c},
    {"rscrypto-prep", kem_decaps_rscp, &c},
    {"Clever-prep", kem_decaps_cprep, &c},
  };
  char lbl[64];
  snprintf(lbl, sizeof lbl, "%s KeyGen", alg);
  run_bench_row(lbl, kg, sizeof kg / sizeof kg[0], iters, rounds);
  snprintf(lbl, sizeof lbl, "%s Encaps", alg);
  run_bench_row(lbl, en, sizeof en / sizeof en[0], iters, rounds);
  snprintf(lbl, sizeof lbl, "%s Decaps", alg);
  run_bench_row(lbl, de, sizeof de / sizeof de[0], iters, rounds);
  { Impl kx[] = { {"Clever", kex_clever, &c}, {"rscrypto", kex_rsc, &c}, {"rscrypto-prep", kex_rscp, &c} };
    char l2[64]; snprintf(l2, sizeof l2, "%s Exchange", is1024 ? "ML-KEM-1024" : "ML-KEM-768");
    run_bench_row(l2, kx, 3, iters, rounds); }
  { Impl pe[] = { {"Clever", kem_prep_ek_clever, &c}, {"rscrypto", kem_prep_ek_rsc, &c} };
    Impl pd[] = { {"Clever", kem_prep_dk_clever, &c}, {"rscrypto", kem_prep_dk_rsc, &c} };
    snprintf(lbl, sizeof lbl, "%s Prepare ek", alg); run_bench_row(lbl, pe, 2, iters, rounds);
    snprintf(lbl, sizeof lbl, "%s Prepare dk", alg); run_bench_row(lbl, pd, 2, iters, rounds); }

  EVP_PKEY_free(c.ossl_ek);
  EVP_PKEY_free(c.ossl_dk);
}

/* ---------------- ML-DSA benchmark contexts ---------------- */

static double dsa_keygen_ossl(void *v, int iters) {
  DsaCtx *c = v;
  const char *alg = c->level == 44 ? "ML-DSA-44" : (c->level == 65 ? "ML-DSA-65" : "ML-DSA-87");
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    EVP_PKEY *k = EVP_PKEY_Q_keygen(NULL, NULL, alg);
    if (!k) abort();
    EVP_PKEY_free(k);
  }
  return (double)(now_ns() - t0) / (double)iters / 1000.0;
}

static double dsa_keygen_oqs(void *v, int iters) {
  DsaCtx *c = v;
  uint8_t pk[2592], sk[4896];
  OQS_randombytes_custom_algorithm(fixed_seed_rng);
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    g_oqs_seed_buf[0] = (uint8_t)i;
    if (c->level == 44) OQS_SIG_ml_dsa_44_keypair(pk, sk);
    else if (c->level == 65) OQS_SIG_ml_dsa_65_keypair(pk, sk);
    else OQS_SIG_ml_dsa_87_keypair(pk, sk);
  }
  uint64_t dt = now_ns() - t0;
  c->sink ^= pk[0] ^ sk[0];
  return (double)dt / (double)iters / 1000.0;
}

static double dsa_keygen_rustcrypto(void *v, int iters) {
  DsaCtx *c = v;
  uint8_t pk[2592], sk[4896];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    c->seed[0] = (uint8_t)i;
    if (c->level == 44) rustcrypto_mldsa44_keygen_internal(c->seed, pk, sk);
    else if (c->level == 65) rustcrypto_mldsa65_keygen_internal(c->seed, pk, sk);
    else rustcrypto_mldsa87_keygen_internal(c->seed, pk, sk);
  }
  uint64_t dt = now_ns() - t0;
  c->sink ^= pk[0] ^ sk[0];
  return (double)dt / (double)iters / 1000.0;
}

static double dsa_sign_ossl(void *v, int iters) {
  DsaCtx *c = v;
  uint8_t sig[4627];
  const char *alg = c->level == 44 ? "ML-DSA-44" : (c->level == 65 ? "ML-DSA-65" : "ML-DSA-87");
  size_t sig_len = c->level == 44 ? 2420 : (c->level == 65 ? 3309 : 4627);
  EVP_SIGNATURE *sigalg = EVP_SIGNATURE_fetch(NULL, alg, NULL);
  EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_from_pkey(NULL, c->ossl_sk, NULL);
  int det = 1;
  OSSL_PARAM params[2] = {
    OSSL_PARAM_construct_int(OSSL_SIGNATURE_PARAM_DETERMINISTIC, &det),
    OSSL_PARAM_construct_end()
  };
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    size_t sl = sig_len;
    if (EVP_PKEY_sign_message_init(ctx, sigalg, params) != 1 ||
        EVP_PKEY_sign(ctx, sig, &sl, c->msgs[i % N_MSGS], 64) != 1) abort();
  }
  uint64_t dt = now_ns() - t0;
  EVP_PKEY_CTX_free(ctx);
  EVP_SIGNATURE_free(sigalg);
  c->sink ^= sig[0];
  return (double)dt / (double)iters / 1000.0;
}

static double dsa_sign_oqs(void *v, int iters) {
  DsaCtx *c = v;
  uint8_t sig[4627];
  size_t sl = 0;
  OQS_randombytes_custom_algorithm(zero_rng);
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    const uint8_t *m = c->msgs[i % N_MSGS];
    if (c->level == 44) OQS_SIG_ml_dsa_44_sign(sig, &sl, m, 64, c->sk);
    else if (c->level == 65) OQS_SIG_ml_dsa_65_sign(sig, &sl, m, 64, c->sk);
    else OQS_SIG_ml_dsa_87_sign(sig, &sl, m, 64, c->sk);
  }
  uint64_t dt = now_ns() - t0;
  c->sink ^= sig[0];
  return (double)dt / (double)iters / 1000.0;
}

static double dsa_sign_rustcrypto(void *v, int iters) {
  DsaCtx *c = v;
  uint8_t sig[4627];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    const uint8_t *m = c->msgs[i % N_MSGS];
    if (c->level == 44) rustcrypto_mldsa44_sign_deterministic(c->sk, m, 64, NULL, 0, sig);
    else if (c->level == 65) rustcrypto_mldsa65_sign_deterministic(c->sk, m, 64, NULL, 0, sig);
    else rustcrypto_mldsa87_sign_deterministic(c->sk, m, 64, NULL, 0, sig);
  }
  uint64_t dt = now_ns() - t0;
  c->sink ^= sig[0];
  return (double)dt / (double)iters / 1000.0;
}

static double dsa_verify_ossl(void *v, int iters) {
  DsaCtx *c = v;
  const char *alg = c->level == 44 ? "ML-DSA-44" : (c->level == 65 ? "ML-DSA-65" : "ML-DSA-87");
  size_t sig_len = c->level == 44 ? 2420 : (c->level == 65 ? 3309 : 4627);
  EVP_SIGNATURE *sigalg = EVP_SIGNATURE_fetch(NULL, alg, NULL);
  EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_from_pkey(NULL, c->ossl_pk, NULL);
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    int j = i % N_MSGS;
    if (EVP_PKEY_verify_message_init(ctx, sigalg, NULL) != 1 ||
        EVP_PKEY_verify(ctx, c->sigs[j], sig_len, c->msgs[j], 64) != 1) abort();
  }
  uint64_t dt = now_ns() - t0;
  EVP_PKEY_CTX_free(ctx);
  EVP_SIGNATURE_free(sigalg);
  return (double)dt / (double)iters / 1000.0;
}

static double dsa_verify_oqs(void *v, int iters) {
  DsaCtx *c = v;
  size_t sig_len = c->level == 44 ? 2420 : (c->level == 65 ? 3309 : 4627);
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    int j = i % N_MSGS;
    OQS_STATUS st;
    if (c->level == 44) st = OQS_SIG_ml_dsa_44_verify(c->msgs[j], 64, c->sigs[j], sig_len, c->pk);
    else if (c->level == 65) st = OQS_SIG_ml_dsa_65_verify(c->msgs[j], 64, c->sigs[j], sig_len, c->pk);
    else st = OQS_SIG_ml_dsa_87_verify(c->msgs[j], 64, c->sigs[j], sig_len, c->pk);
    if (st != OQS_SUCCESS) abort();
  }
  return (double)(now_ns() - t0) / (double)iters / 1000.0;
}

static double dsa_verify_rustcrypto(void *v, int iters) {
  DsaCtx *c = v;
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    int j = i % N_MSGS;
    int ok;
    if (c->level == 44) ok = rustcrypto_mldsa44_verify(c->pk, c->msgs[j], 64, NULL, 0, c->sigs[j]);
    else if (c->level == 65) ok = rustcrypto_mldsa65_verify(c->pk, c->msgs[j], 64, NULL, 0, c->sigs[j]);
    else ok = rustcrypto_mldsa87_verify(c->pk, c->msgs[j], 64, NULL, 0, c->sigs[j]);
    if (ok != 1) abort();
  }
  return (double)(now_ns() - t0) / (double)iters / 1000.0;
}

static void bench_mldsa(int level, int iters, int rounds) {
  DsaCtx c = {0};
  c.level = level;
  for (int i = 0; i < 32; i++) c.seed[i] = (uint8_t)(i * 9 + 2);
  size_t pk_len = level == 44 ? 1312 : (level == 65 ? 1952 : 2592);
  size_t sk_len = level == 44 ? 2560 : (level == 65 ? 4032 : 4896);
  size_t sig_len = level == 44 ? 2420 : (level == 65 ? 3309 : 4627);
  const char *alg = level == 44 ? "ML-DSA-44" : (level == 65 ? "ML-DSA-65" : "ML-DSA-87");

  uint8_t pk2[2592], sk2[4896], sig2[4627];
  if (level == 44) {
    pq_mldsa44_keygen_internal(c.pk, c.sk, c.seed);
    rustcrypto_mldsa44_keygen_internal(c.seed, pk2, sk2);
  } else if (level == 65) {
    pq_mldsa65_keygen_internal(c.pk, c.sk, c.seed);
    rustcrypto_mldsa65_keygen_internal(c.seed, pk2, sk2);
  } else {
    pq_mldsa87_keygen_internal(c.pk, c.sk, c.seed);
    rustcrypto_mldsa87_keygen_internal(c.seed, pk2, sk2);
  }
  if (memcmp(c.pk, pk2, pk_len) != 0 || memcmp(c.sk, sk2, sk_len) != 0) abort();

  c.ossl_pk = ossl_load_raw_key(alg, c.pk, pk_len, NULL, 0);
  c.ossl_sk = ossl_load_raw_key(alg, c.pk, pk_len, c.sk, sk_len);
  if (!c.ossl_pk || !c.ossl_sk) { fprintf(stderr, "OpenSSL load %s failed\n", alg); abort(); }

  /* Generate 64 messages & verify ALL 4 implementations produce byte-identical deterministic sigs! */
  OQS_randombytes_custom_algorithm(zero_rng);
  EVP_SIGNATURE *sigalg = EVP_SIGNATURE_fetch(NULL, alg, NULL);
  EVP_PKEY_CTX *sctx = EVP_PKEY_CTX_new_from_pkey(NULL, c.ossl_sk, NULL);
  int det = 1;
  OSSL_PARAM params[2] = {
    OSSL_PARAM_construct_int(OSSL_SIGNATURE_PARAM_DETERMINISTIC, &det),
    OSSL_PARAM_construct_end()
  };
  for (int j = 0; j < N_MSGS; j++) {
    for (int b = 0; b < 64; b++) c.msgs[j][b] = (uint8_t)(j * 37 + b * 13 + 7);
    if (level == 44) pq_mldsa44_sign(c.sigs[j], c.sk, c.msgs[j], 64, NULL, 0, c.zero_rnd);
    else if (level == 65) pq_mldsa65_sign(c.sigs[j], c.sk, c.msgs[j], 64, NULL, 0, c.zero_rnd);
    else pq_mldsa87_sign(c.sigs[j], c.sk, c.msgs[j], 64, NULL, 0, c.zero_rnd);

    /* Verify byte-exact match against OpenSSL, liboqs, and RustCrypto! */
    size_t sl = sig_len;
    if (EVP_PKEY_sign_message_init(sctx, sigalg, params) != 1 ||
        EVP_PKEY_sign(sctx, sig2, &sl, c.msgs[j], 64) != 1 ||
        sl != sig_len || memcmp(sig2, c.sigs[j], sig_len) != 0) {
      fprintf(stderr, "OpenSSL deterministic sig mismatch %s msg %d\n", alg, j); abort();
    }
    if (level == 44) OQS_SIG_ml_dsa_44_sign(sig2, &sl, c.msgs[j], 64, c.sk);
    else if (level == 65) OQS_SIG_ml_dsa_65_sign(sig2, &sl, c.msgs[j], 64, c.sk);
    else OQS_SIG_ml_dsa_87_sign(sig2, &sl, c.msgs[j], 64, c.sk);
    if (sl != sig_len || memcmp(sig2, c.sigs[j], sig_len) != 0) {
      fprintf(stderr, "liboqs deterministic sig mismatch %s msg %d\n", alg, j); abort();
    }
    if (level == 44) rustcrypto_mldsa44_sign_deterministic(c.sk, c.msgs[j], 64, NULL, 0, sig2);
    else if (level == 65) rustcrypto_mldsa65_sign_deterministic(c.sk, c.msgs[j], 64, NULL, 0, sig2);
    else rustcrypto_mldsa87_sign_deterministic(c.sk, c.msgs[j], 64, NULL, 0, sig2);
    if (memcmp(sig2, c.sigs[j], sig_len) != 0) {
      fprintf(stderr, "RustCrypto deterministic sig mismatch %s msg %d\n", alg, j); abort();
    }
    DSEL(level, sign)(c.sk, c.msgs[j], 64, sig2);
    if (memcmp(sig2, c.sigs[j], sig_len) != 0) { fprintf(stderr, "rscrypto sig mismatch %s msg %d\n", alg, j); abort(); }
    if (DSEL(level, verify)(c.pk, c.msgs[j], 64, c.sigs[j]) != 1) { fprintf(stderr, "rscrypto verify fail\n"); abort(); }
  }
  EVP_PKEY_CTX_free(sctx);
  EVP_SIGNATURE_free(sigalg);
  {
    uint8_t pk3[2592], sk3[4896];
    DSEL(level, keygen)(c.seed, pk3, sk3);
    if (memcmp(pk3, c.pk, pk_len) || memcmp(sk3, c.sk, sk_len)) { fprintf(stderr, "rscrypto dsa keygen mismatch\n"); abort(); }
    c.rsk = DSEL(level, psk_new)(c.sk); c.rpk = DSEL(level, ppk_new)(c.pk);
    if (!c.rsk || !c.rpk) abort();
    c.tsk = DSEL(level, tsk_new)(c.sk); c.tpk = DSEL(level, tpk_new)(c.pk);
    if (!c.tsk || !c.tpk) abort();
    for (int j = 0; j < N_MSGS; j++) {
      DSEL(level, tsk_sign)(c.tsk, c.msgs[j], 64, sig2);
      if (memcmp(sig2, c.sigs[j], sig_len)) { fprintf(stderr, "rscrypto typed sig mismatch\n"); abort(); }
      if (DSEL(level, tpk_verify)(c.tpk, c.msgs[j], 64, c.sigs[j]) != 1) abort();
    }
    /* negative test: one flipped byte must be rejected by every rscrypto verify path and by clever */
    for (int pos = 0; pos < 3; pos++) {
      uint8_t bad[4627]; memcpy(bad, c.sigs[0], sig_len);
      size_t at = pos == 0 ? 5 : pos == 1 ? sig_len / 2 : sig_len - 3; bad[at] ^= 0x01;
      int r1 = DSEL(level, verify)(c.pk, c.msgs[0], 64, bad), r2 = DSEL(level, tpk_verify)(c.tpk, c.msgs[0], 64, bad),
          r3 = DSEL(level, ppk_verify)(c.rpk, c.msgs[0], 64, bad);
      bool rc = level == 44 ? pq_mldsa44_verify(c.pk, c.msgs[0], 64, NULL, 0, bad) : level == 65 ? pq_mldsa65_verify(c.pk, c.msgs[0], 64, NULL, 0, bad) : pq_mldsa87_verify(c.pk, c.msgs[0], 64, NULL, 0, bad);
      if (r1 == 1 || r2 == 1 || r3 == 1 || rc) { fprintf(stderr, "flipped sig accepted at %zu: %d %d %d clever=%d\n", at, r1, r2, r3, rc); abort(); }
    }
    for (int j = 0; j < N_MSGS; j++) {
      DSEL(level, psk_sign)(c.rsk, c.msgs[j], 64, sig2);
      if (memcmp(sig2, c.sigs[j], sig_len)) { fprintf(stderr, "rscrypto prepared sig mismatch\n"); abort(); }
      if (DSEL(level, ppk_verify)(c.rpk, c.msgs[j], 64, c.sigs[j]) != 1) abort();
    }
    static uint8_t chk[4 * 16400];
    CDSA(level, prepare_pk)(c.cppk, c.pk);
    if (!CDSA(level, prepare_sk)(chk, c.cpsk, c.sk)) abort();
    if (memcmp(chk, c.cppk, sizeof chk)) { fprintf(stderr, "clever ppk mismatch\n"); abort(); }
    for (int j = 0; j < N_MSGS; j++) {
      if (!CDSA(level, sign_prepared)(sig2, c.cppk, c.cpsk, c.msgs[j], 64, NULL, 0, c.zero_rnd) || memcmp(sig2, c.sigs[j], sig_len)) {
        fprintf(stderr, "clever prepared sig mismatch\n"); abort(); }
      if (!CDSA(level, verify_prepared)(c.cppk, c.msgs[j], 64, NULL, 0, c.sigs[j])) abort();
    }
    for (int pos = 0; pos < 3; pos++) {
      uint8_t bad[4627]; memcpy(bad, c.sigs[0], sig_len);
      size_t at = pos == 0 ? 5 : pos == 1 ? sig_len / 2 : sig_len - 3; bad[at] ^= 0x01;
      if (CDSA(level, verify_prepared)(c.cppk, c.msgs[0], 64, NULL, 0, bad)) { fprintf(stderr, "clever prepared accepted flipped sig\n"); abort(); }
    }
  }

  Impl kg[] = {
    {"Clever", dsa_keygen_clever, &c},
    BENCH_BASELINE(dsa_keygen)
    {"OpenSSL", dsa_keygen_ossl, &c},
    {"liboqs", dsa_keygen_oqs, &c},
    {"RustCrypto", dsa_keygen_rustcrypto, &c},
    {"rscrypto", dsa_keygen_rsc, &c},
  };
  Impl sg[] = {
    {"Clever", dsa_sign_clever, &c},
    BENCH_BASELINE(dsa_sign)
    {"OpenSSL", dsa_sign_ossl, &c},
    {"liboqs", dsa_sign_oqs, &c},
    {"RustCrypto", dsa_sign_rustcrypto, &c},
    {"rscrypto", dsa_sign_rsc, &c},
    {"rscrypto-typed", dsa_sign_rsct, &c},
    {"rscrypto-prep", dsa_sign_rscp, &c},
    {"Clever-prep", dsa_sign_cprep, &c},
  };
  Impl vf[] = {
    {"Clever", dsa_verify_clever, &c},
    BENCH_BASELINE(dsa_verify)
    {"OpenSSL", dsa_verify_ossl, &c},
    {"liboqs", dsa_verify_oqs, &c},
    {"RustCrypto", dsa_verify_rustcrypto, &c},
    {"rscrypto", dsa_verify_rsc, &c},
    {"rscrypto-typed", dsa_verify_rsct, &c},
    {"rscrypto-prep", dsa_verify_rscp, &c},
    {"Clever-prep", dsa_verify_cprep, &c},
  };
  char lbl[64];
  snprintf(lbl, sizeof lbl, "%s KeyGen", alg);
  run_bench_row(lbl, kg, sizeof kg / sizeof kg[0], iters, rounds);
  snprintf(lbl, sizeof lbl, "%s Sign", alg);
  run_bench_row(lbl, sg, sizeof sg / sizeof sg[0], iters, rounds);
  snprintf(lbl, sizeof lbl, "%s Verify", alg);
  run_bench_row(lbl, vf, sizeof vf / sizeof vf[0], iters, rounds);
  { Impl pp[] = { {"Clever", dsa_prep_pk_clever, &c}, {"rscrypto", dsa_prep_pk_rsc, &c} };
    Impl ps[] = { {"Clever", dsa_prep_sk_clever, &c}, {"rscrypto", dsa_prep_sk_rsc, &c} };
    snprintf(lbl, sizeof lbl, "%s Prepare pk", alg); run_bench_row(lbl, pp, 2, iters, rounds);
    snprintf(lbl, sizeof lbl, "%s Prepare sk", alg); run_bench_row(lbl, ps, 2, iters, rounds); }

  EVP_PKEY_free(c.ossl_pk);
  EVP_PKEY_free(c.ossl_sk);
}

static void print_columns(const char *rustcrypto, bool kem) {
  printf("%-22s | %-11s", "Operation", "Clever");
#ifdef PQ_BENCH_BASELINE
  printf(" | %-20s", "Baseline");
#endif
  printf(" | %-20s | %-20s | %-20s", OpenSSL_version(OPENSSL_VERSION), "liboqs 0.16.0", rustcrypto);
  if (kem) printf(" | %-20s", "libcrux 0.0.11");
  printf(" | %-20s | %-20s | %-20s | %-20s", "rscrypto 0.14.0", "rscrypto typed", "rscrypto prepared", "Clever prepared");
  putchar('\n');
}

int main(int argc, char **argv) {
  int rounds = argc > 1 ? atoi(argv[1]) : 7;
  if (rounds < 1) rounds = 1;
  if (rounds > MAX_ROUNDS) rounds = MAX_ROUNDS;

  printf("ML-KEM (ratio > 1.00x = Clever faster) [%d rounds]\n", rounds);
  print_columns("RustCrypto 0.3.4", true);
  bench_mlkem(0, 400, rounds);
  bench_mlkem(1, 300, rounds);

  printf("\nML-DSA (ratio > 1.00x = Clever faster, 64 deterministic messages) [%d rounds]\n", rounds);
  print_columns("RustCrypto 0.1.2", false);
  bench_mldsa(44, 128, rounds);
  bench_mldsa(65, 128, rounds);
  bench_mldsa(87, 128, rounds);
  return 0;
}
