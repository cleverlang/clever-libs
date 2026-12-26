/*
 * bench_slhdsa.c — Head-to-head single-thread FIPS 205 (SLH-DSA) benchmark across all 12 parameter
 * sets: Clever (clever-pq) vs fastslhdsa (libfastslhdsa.a, C ABI).
 *
 * Operation pairing:
 *   KeyGen  Clever pq_slhdsa_<set>_keygen_internal(SK.seed, SK.prf, PK.seed)
 *           fastslhdsa_keygen_from_seed(SK.seed || SK.prf || PK.seed)
 *   Sign    pure SLH-DSA, empty context, deterministic (opt_rand = PK.seed), 64-byte messages:
 *           Clever pq_slhdsa_<set>_sign_hardened (--hardened, default) or pq_slhdsa_<set>_sign (--default-sign)
 *           fastslhdsa_signer_sign_deterministic on a signer with thread_count=1, cache_layers=0, built
 *             outside the timed loop (the key is validated once at init, as OpenSSL handles are in bench_pq.c)
 *           fastslhdsa_sign_deterministic one-shot (re-validates the secret key, recomputing PK.root, per call)
 *   Verify  Clever pq_slhdsa_<set>_verify vs fastslhdsa_verify (empty context)
 *
 * Fairness guarantees:
 * - Before any timing, for every parameter set: KeyGen pk/sk are memcmp'd byte-for-byte, every benchmark
 *   message's deterministic signature is memcmp'd across Clever sign, Clever sign_hardened, the fastslhdsa
 *   signer and fastslhdsa one-shot, and both libraries must accept every signature and reject a
 *   tampered signature and a tampered message.
 * - Paired rounds alternate order: even rounds run Clever first, odd rounds run fastslhdsa first.
 *   Each row reports per-implementation medians and the median of per-round paired ratios.
 * - All implementations in a row run the same iteration count, calibrated per set and operation.
 * - Both Clever entry points and the fastslhdsa C ABI run the hardened checks.
 *
 * usage: bench_slhdsa [--set <name>]... [--rounds N] [--hardened|--default-sign] [--target-ms T]
 *
 * Build (repo root; CLEVER_PQ_HEADER defaults to "clever_pq.h"):
 *   F=<scratch>/fastslhdsa
 *   clang -O3 -mcpu=native -I include -I $F/zig-out/include bench/c/bench_slhdsa.c out/dist/clever_pq.c \
 *     $F/zig-out/lib/libfastslhdsa.a -o out/bench/bench_slhdsa
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "fastslhdsa.h"

#ifndef CLEVER_PQ_HEADER
#define CLEVER_PQ_HEADER "clever_pq.h"
#endif
#include CLEVER_PQ_HEADER

/* ------------------------------------------------------------------ parameter sets */

/* X(tag, n, sig_bytes, FASTSLHDSA_ suffix, fips_name) */
#define SLH_SETS(X)                                              \
  X(sha2_128s, 16, 7856, SHA2_128S, "SLH-DSA-SHA2-128s")         \
  X(sha2_128f, 16, 17088, SHA2_128F, "SLH-DSA-SHA2-128f")        \
  X(sha2_192s, 24, 16224, SHA2_192S, "SLH-DSA-SHA2-192s")        \
  X(sha2_192f, 24, 35664, SHA2_192F, "SLH-DSA-SHA2-192f")        \
  X(sha2_256s, 32, 29792, SHA2_256S, "SLH-DSA-SHA2-256s")        \
  X(sha2_256f, 32, 49856, SHA2_256F, "SLH-DSA-SHA2-256f")        \
  X(shake_128s, 16, 7856, SHAKE_128S, "SLH-DSA-SHAKE-128s")      \
  X(shake_128f, 16, 17088, SHAKE_128F, "SLH-DSA-SHAKE-128f")     \
  X(shake_192s, 24, 16224, SHAKE_192S, "SLH-DSA-SHAKE-192s")     \
  X(shake_192f, 24, 35664, SHAKE_192F, "SLH-DSA-SHAKE-192f")     \
  X(shake_256s, 32, 29792, SHAKE_256S, "SLH-DSA-SHAKE-256s")     \
  X(shake_256f, 32, 49856, SHAKE_256F, "SLH-DSA-SHAKE-256f")

typedef void (*keygen_internal_fn)(uint8_t *pk, uint8_t *sk, const uint8_t *sk_seed, const uint8_t *sk_prf,
                                   const uint8_t *pk_seed);
typedef bool (*sign_fn)(uint8_t *sig, const uint8_t *sk, const uint8_t *msg, uint64_t msg_len, const uint8_t *ctx,
                        uint64_t ctx_len, const uint8_t *addrnd, bool hedged);
typedef bool (*verify_fn)(const uint8_t *pk, const uint8_t *msg, uint64_t msg_len, const uint8_t *ctx,
                          uint64_t ctx_len, const uint8_t *sig);

typedef struct {
  const char *tag;
  const char *fips_name;
  size_t n, pk_len, sk_len, sig_len;
  int32_t fast_param;
  keygen_internal_fn keygen_internal;
  sign_fn sign;
  sign_fn sign_hardened;
  verify_fn verify;
} BSet;

#define BSET_ENTRY(tag, n, sig, FAST, fips)                                                         \
  {#tag, fips, n, 2 * (n), 4 * (n), sig, FASTSLHDSA_##FAST, pq_slhdsa_##tag##_keygen_internal,      \
   pq_slhdsa_##tag##_sign, pq_slhdsa_##tag##_sign_hardened, pq_slhdsa_##tag##_verify},
static const BSet SETS[] = {SLH_SETS(BSET_ENTRY)};
#undef BSET_ENTRY
#define N_SETS (sizeof SETS / sizeof SETS[0])

/* Catch table/header drift at compile time. */
#define SIZE_CHECK(tag, n, sig, FAST, fips)                                                                   \
  _Static_assert(FASTSLHDSA_##FAST##_SIGNATURE_BYTES == (sig), #tag " signature size");                       \
  _Static_assert(FASTSLHDSA_##FAST##_PUBLIC_KEY_BYTES == 2 * (n), #tag " public key size");                   \
  _Static_assert(FASTSLHDSA_##FAST##_SECRET_KEY_BYTES == 4 * (n), #tag " secret key size");
SLH_SETS(SIZE_CHECK)
#undef SIZE_CHECK

/* ------------------------------------------------------------------ timing helpers */

static inline uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static int cmp_dbl(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

static double median(const double *src, int n) {
  double v[128];
  memcpy(v, src, (size_t)n * sizeof(double));
  qsort(v, (size_t)n, sizeof(double), cmp_dbl);
  return (n & 1) ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

#define MAX_ROUNDS 101
#define MAX_IMPLS 3
#define MAX_MSGS 8
#define MSG_LEN 64

typedef struct {
  const char *name;
  double (*fn)(void *ctx, int iters); /* returns microseconds per operation */
  void *ctx;
} Impl;

/* ------------------------------------------------------------------ per-set context */

typedef struct {
  const BSet *s;
  bool hardened;
  uint8_t seed[96]; /* SK.seed || SK.prf || PK.seed */
  uint8_t pk[64], sk[128];
  int n_msgs;
  uint8_t msgs[MAX_MSGS][MSG_LEN];
  uint8_t *sigs;   /* n_msgs * sig_len, the verified deterministic signatures */
  uint8_t *sigbuf; /* scratch output */
  void *signer;    /* fastslhdsa signer memory */
  uint8_t zero_addrnd[32];
  volatile uint8_t sink;
} SCtx;

static const uint8_t *sig_at(const SCtx *c, int j) { return c->sigs + (size_t)j * c->s->sig_len; }

static void fast_fail(const SCtx *c, const char *what, int32_t st) {
  fprintf(stderr, "fastslhdsa %s failed for %s: %s (%d)\n", what, c->s->fips_name, fastslhdsa_status_string(st), st);
  exit(1);
}

/* KeyGen */
static double keygen_clever(void *v, int iters) {
  SCtx *c = v;
  const size_t n = c->s->n;
  uint8_t seed[96], pk[64], sk[128];
  memcpy(seed, c->seed, 3 * n);
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    seed[0] = (uint8_t)i;
    c->s->keygen_internal(pk, sk, seed, seed + n, seed + 2 * n);
  }
  uint64_t dt = now_ns() - t0;
  c->sink ^= pk[0] ^ sk[0];
  return (double)dt / (double)iters / 1000.0;
}

static double keygen_fast(void *v, int iters) {
  SCtx *c = v;
  const size_t n = c->s->n;
  uint8_t seed[96], pk[64], sk[128];
  memcpy(seed, c->seed, 3 * n);
  int32_t bad = FASTSLHDSA_OK;
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    seed[0] = (uint8_t)i;
    bad |= fastslhdsa_keygen_from_seed(c->s->fast_param, seed, 3 * n, pk, c->s->pk_len, sk, c->s->sk_len);
  }
  uint64_t dt = now_ns() - t0;
  if (bad != FASTSLHDSA_OK) fast_fail(c, "keygen_from_seed", bad);
  c->sink ^= pk[0] ^ sk[0];
  return (double)dt / (double)iters / 1000.0;
}

/* Sign */
static double sign_clever(void *v, int iters) {
  SCtx *c = v;
  sign_fn f = c->hardened ? c->s->sign_hardened : c->s->sign;
  bool ok = true;
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++)
    ok &= f(c->sigbuf, c->sk, c->msgs[i % c->n_msgs], MSG_LEN, NULL, 0, c->zero_addrnd, false);
  uint64_t dt = now_ns() - t0;
  if (!ok) { fprintf(stderr, "Clever sign returned false for %s\n", c->s->fips_name); exit(1); }
  c->sink ^= c->sigbuf[0];
  return (double)dt / (double)iters / 1000.0;
}

static double sign_fast_signer(void *v, int iters) {
  SCtx *c = v;
  size_t out_len = 0;
  int32_t bad = FASTSLHDSA_OK;
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++)
    bad |= fastslhdsa_signer_sign_deterministic(c->signer, c->msgs[i % c->n_msgs], MSG_LEN, NULL, 0, c->sigbuf,
                                                c->s->sig_len, &out_len);
  uint64_t dt = now_ns() - t0;
  if (bad != FASTSLHDSA_OK) fast_fail(c, "signer_sign_deterministic", bad);
  c->sink ^= c->sigbuf[0];
  return (double)dt / (double)iters / 1000.0;
}

static double sign_fast_oneshot(void *v, int iters) {
  SCtx *c = v;
  size_t out_len = 0;
  int32_t bad = FASTSLHDSA_OK;
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++)
    bad |= fastslhdsa_sign_deterministic(c->s->fast_param, c->sk, c->s->sk_len, c->msgs[i % c->n_msgs], MSG_LEN,
                                         NULL, 0, c->sigbuf, c->s->sig_len, &out_len);
  uint64_t dt = now_ns() - t0;
  if (bad != FASTSLHDSA_OK) fast_fail(c, "sign_deterministic", bad);
  c->sink ^= c->sigbuf[0];
  return (double)dt / (double)iters / 1000.0;
}

/* Verify */
static double verify_clever(void *v, int iters) {
  SCtx *c = v;
  bool ok = true;
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    int j = i % c->n_msgs;
    ok &= c->s->verify(c->pk, c->msgs[j], MSG_LEN, NULL, 0, sig_at(c, j));
  }
  uint64_t dt = now_ns() - t0;
  if (!ok) { fprintf(stderr, "Clever verify rejected a valid %s signature\n", c->s->fips_name); exit(1); }
  return (double)dt / (double)iters / 1000.0;
}

static double verify_fast(void *v, int iters) {
  SCtx *c = v;
  int32_t bad = FASTSLHDSA_OK;
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    int j = i % c->n_msgs;
    bad |= fastslhdsa_verify(c->s->fast_param, c->pk, c->s->pk_len, c->msgs[j], MSG_LEN, NULL, 0, sig_at(c, j),
                             c->s->sig_len);
  }
  uint64_t dt = now_ns() - t0;
  if (bad != FASTSLHDSA_OK) fast_fail(c, "verify", bad);
  return (double)dt / (double)iters / 1000.0;
}

/* ------------------------------------------------------------------ paired rows */

static double g_target_ms = 100.0;

/* Same iteration count for every implementation: enough that the slowest one runs ~target_ms. */
static int calibrate(Impl *impls, int n_impls) {
  double slowest_us = 0;
  for (int k = 0; k < n_impls; k++) {
    double t = impls[k].fn(impls[k].ctx, 1); /* also serves as warmup */
    if (t > slowest_us) slowest_us = t;
  }
  double iters = g_target_ms * 1000.0 / (slowest_us > 0 ? slowest_us : 1);
  if (iters < 1) iters = 1;
  if (iters > 100000) iters = 100000;
  return (int)iters;
}

static void run_row(const char *op, Impl *impls, int n_impls, int rounds) {
  double times[MAX_IMPLS][MAX_ROUNDS];
  int iters = calibrate(impls, n_impls);
  for (int r = 0; r < rounds; r++) {
    for (int step = 0; step < n_impls; step++) {
      int k = (r & 1) ? (n_impls - 1 - step) : step; /* even: Clever first; odd: fastslhdsa first */
      times[k][r] = impls[k].fn(impls[k].ctx, iters);
    }
  }
  printf("%-26s %6d |", op, iters);
  double m0 = median(times[0], rounds);
  printf(" %12.2f us |", m0);
  for (int k = 1; k < MAX_IMPLS; k++) {
    if (k >= n_impls) {
      printf(" %33s |", "-");
      continue;
    }
    double ratios[MAX_ROUNDS];
    for (int r = 0; r < rounds; r++) ratios[r] = times[k][r] / times[0][r];
    printf(" %12.2f us %6.2fx p%6.2fx |", median(times[k], rounds), median(times[k], rounds) / m0,
           median(ratios, rounds));
  }
  printf("\n");
  fflush(stdout);
}

/* ------------------------------------------------------------------ pre-verification */

static void mismatch(const SCtx *c, const char *what, int j) {
  fprintf(stderr, "PRE-VERIFY FAILED %s: %s", c->s->fips_name, what);
  if (j >= 0) fprintf(stderr, " (message %d)", j);
  fprintf(stderr, "\n");
  exit(1);
}

static void preverify(SCtx *c) {
  const BSet *s = c->s;
  const size_t n = s->n;
  uint8_t pk2[64], sk2[128];
  int32_t st;

  /* KeyGen: byte-identical pk and sk from the same seed. */
  s->keygen_internal(c->pk, c->sk, c->seed, c->seed + n, c->seed + 2 * n);
  st = fastslhdsa_keygen_from_seed(s->fast_param, c->seed, 3 * n, pk2, s->pk_len, sk2, s->sk_len);
  if (st != FASTSLHDSA_OK) fast_fail(c, "keygen_from_seed", st);
  if (memcmp(c->pk, pk2, s->pk_len) != 0) mismatch(c, "KeyGen pk differs", -1);
  if (memcmp(c->sk, sk2, s->sk_len) != 0) mismatch(c, "KeyGen sk differs", -1);

  /* Signer handle: single thread, no cache; it must agree on the public key. */
  size_t sz = fastslhdsa_signer_size(s->fast_param, 0);
  c->signer = malloc(sz);
  if (!c->signer) { perror("malloc"); exit(1); }
  st = fastslhdsa_signer_init(c->signer, sz, s->fast_param, c->sk, s->sk_len, 1, 0);
  if (st != FASTSLHDSA_OK) fast_fail(c, "signer_init", st);
  st = fastslhdsa_signer_public_key(c->signer, pk2, s->pk_len);
  if (st != FASTSLHDSA_OK) fast_fail(c, "signer_public_key", st);
  if (memcmp(c->pk, pk2, s->pk_len) != 0) mismatch(c, "signer public key differs", -1);

  /* Sign: deterministic signatures byte-identical across all four signing paths. */
  uint8_t *tmp = malloc(s->sig_len);
  if (!tmp) { perror("malloc"); exit(1); }
  for (int j = 0; j < c->n_msgs; j++) {
    uint8_t *ref = c->sigs + (size_t)j * s->sig_len;
    size_t out_len = 0;
    if (!s->sign(ref, c->sk, c->msgs[j], MSG_LEN, NULL, 0, c->zero_addrnd, false))
      mismatch(c, "Clever sign returned false", j);
    if (!s->sign_hardened(tmp, c->sk, c->msgs[j], MSG_LEN, NULL, 0, c->zero_addrnd, false))
      mismatch(c, "Clever sign_hardened returned false", j);
    if (memcmp(tmp, ref, s->sig_len) != 0) mismatch(c, "Clever sign_hardened != Clever sign", j);
    st = fastslhdsa_signer_sign_deterministic(c->signer, c->msgs[j], MSG_LEN, NULL, 0, tmp, s->sig_len, &out_len);
    if (st != FASTSLHDSA_OK) fast_fail(c, "signer_sign_deterministic", st);
    if (out_len != s->sig_len || memcmp(tmp, ref, s->sig_len) != 0)
      mismatch(c, "fastslhdsa signer signature != Clever signature", j);
    st = fastslhdsa_sign_deterministic(s->fast_param, c->sk, s->sk_len, c->msgs[j], MSG_LEN, NULL, 0, tmp,
                                       s->sig_len, &out_len);
    if (st != FASTSLHDSA_OK) fast_fail(c, "sign_deterministic", st);
    if (out_len != s->sig_len || memcmp(tmp, ref, s->sig_len) != 0)
      mismatch(c, "fastslhdsa one-shot signature != Clever signature", j);

    /* Verify: both accept the signature and reject a tampered signature and a tampered message. */
    if (!s->verify(c->pk, c->msgs[j], MSG_LEN, NULL, 0, ref)) mismatch(c, "Clever verify rejected valid sig", j);
    st = fastslhdsa_verify(s->fast_param, c->pk, s->pk_len, c->msgs[j], MSG_LEN, NULL, 0, ref, s->sig_len);
    if (st != FASTSLHDSA_OK) mismatch(c, "fastslhdsa verify rejected valid sig", j);
    memcpy(tmp, ref, s->sig_len);
    tmp[((size_t)j * 997u + 13u) % s->sig_len] ^= 0x01;
    if (s->verify(c->pk, c->msgs[j], MSG_LEN, NULL, 0, tmp)) mismatch(c, "Clever verify accepted tampered sig", j);
    st = fastslhdsa_verify(s->fast_param, c->pk, s->pk_len, c->msgs[j], MSG_LEN, NULL, 0, tmp, s->sig_len);
    if (st != FASTSLHDSA_ERR_INVALID_SIGNATURE) mismatch(c, "fastslhdsa verify accepted tampered sig", j);
    uint8_t m2[MSG_LEN];
    memcpy(m2, c->msgs[j], MSG_LEN);
    m2[j % MSG_LEN] ^= 0x80;
    if (s->verify(c->pk, m2, MSG_LEN, NULL, 0, ref)) mismatch(c, "Clever verify accepted tampered message", j);
    st = fastslhdsa_verify(s->fast_param, c->pk, s->pk_len, m2, MSG_LEN, NULL, 0, ref, s->sig_len);
    if (st != FASTSLHDSA_ERR_INVALID_SIGNATURE) mismatch(c, "fastslhdsa verify accepted tampered message", j);
  }
  free(tmp);
}

/* ------------------------------------------------------------------ driver */

static void bench_set(const BSet *s, bool hardened, int rounds) {
  SCtx *c = calloc(1, sizeof *c);
  if (!c) { perror("calloc"); exit(1); }
  c->s = s;
  c->hardened = hardened;
  /* 's' (small) sets sign ~10-30x slower than 'f' sets: fewer distinct messages keeps pre-verify short. */
  c->n_msgs = s->tag[strlen(s->tag) - 1] == 's' ? 4 : MAX_MSGS;
  for (size_t i = 0; i < 3 * s->n; i++) c->seed[i] = (uint8_t)(i * 9 + 2);
  for (int j = 0; j < c->n_msgs; j++)
    for (int b = 0; b < MSG_LEN; b++) c->msgs[j][b] = (uint8_t)(j * 37 + b * 13 + 7);
  c->sigs = malloc((size_t)c->n_msgs * s->sig_len);
  c->sigbuf = malloc(s->sig_len);
  if (!c->sigs || !c->sigbuf) { perror("malloc"); exit(1); }

  uint64_t t0 = now_ns();
  preverify(c);
  printf("%s: pre-verified KeyGen pk/sk, %d deterministic signatures x 4 signing paths, verify accept/reject "
         "(%.2f s)\n", s->fips_name, c->n_msgs, (double)(now_ns() - t0) / 1e9);

  Impl kg[] = {{"Clever", keygen_clever, c}, {"fastslhdsa", keygen_fast, c}};
  Impl sg[] = {{"Clever", sign_clever, c}, {"fastslhdsa-signer", sign_fast_signer, c},
               {"fastslhdsa-oneshot", sign_fast_oneshot, c}};
  Impl vf[] = {{"Clever", verify_clever, c}, {"fastslhdsa", verify_fast, c}};
  char lbl[64];
  snprintf(lbl, sizeof lbl, "%s KeyGen", s->fips_name + 8);
  run_row(lbl, kg, 2, rounds);
  snprintf(lbl, sizeof lbl, "%s Sign%s", s->fips_name + 8, hardened ? "" : "*");
  run_row(lbl, sg, 3, rounds);
  snprintf(lbl, sizeof lbl, "%s Verify", s->fips_name + 8);
  run_row(lbl, vf, 2, rounds);

  int32_t st = fastslhdsa_signer_destroy(c->signer);
  if (st != FASTSLHDSA_OK) fast_fail(c, "signer_destroy", st);
  free(c->signer);
  free(c->sigs);
  free(c->sigbuf);
  free(c);
}

static int find_set(const char *name) {
  char norm[64];
  size_t j = 0;
  if (strncasecmp(name, "slh-dsa-", 8) == 0 || strncasecmp(name, "slh_dsa_", 8) == 0) name += 8;
  for (; *name && j + 1 < sizeof norm; name++) norm[j++] = (*name == '-') ? '_' : *name;
  norm[j] = '\0';
  for (size_t i = 0; i < N_SETS; i++)
    if (strcasecmp(SETS[i].tag, norm) == 0) return (int)i;
  return -1;
}

static void usage(const char *argv0) {
  fprintf(stderr, "usage: %s [--set <name>]... [--rounds N] [--hardened|--default-sign] [--target-ms T]\n", argv0);
  fprintf(stderr, "sets:");
  for (size_t i = 0; i < N_SETS; i++) fprintf(stderr, " %s", SETS[i].tag);
  fprintf(stderr, "\n");
  exit(2);
}

int main(int argc, char **argv) {
  int rounds = 7;
  bool hardened = true;
  bool selected[N_SETS];
  bool any_selected = false;
  memset(selected, 0, sizeof selected);
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--set") == 0 && i + 1 < argc) {
      int k = find_set(argv[++i]);
      if (k < 0) {
        fprintf(stderr, "unknown parameter set '%s'\n", argv[i]);
        usage(argv[0]);
      }
      selected[k] = any_selected = true;
    } else if (strcmp(argv[i], "--rounds") == 0 && i + 1 < argc) {
      rounds = atoi(argv[++i]);
      if (rounds < 1 || rounds > MAX_ROUNDS) {
        fprintf(stderr, "--rounds must be 1..%d\n", MAX_ROUNDS);
        exit(2);
      }
    } else if (strcmp(argv[i], "--target-ms") == 0 && i + 1 < argc) {
      g_target_ms = atof(argv[++i]);
      if (!(g_target_ms > 0)) usage(argv[0]);
    } else if (strcmp(argv[i], "--hardened") == 0) {
      hardened = true;
    } else if (strcmp(argv[i], "--default-sign") == 0 || strcmp(argv[i], "--unhardened") == 0) {
      hardened = false;
    } else {
      usage(argv[0]);
    }
  }
  if (!any_selected) memset(selected, 1, sizeof selected);

  if (fastslhdsa_check_abi(FASTSLHDSA_ABI_VERSION) != FASTSLHDSA_OK) {
    fprintf(stderr, "fastslhdsa ABI mismatch: header %d, library %d\n", FASTSLHDSA_ABI_VERSION,
            fastslhdsa_abi_version());
    return 1;
  }
  printf("SLH-DSA (FIPS 205) single-thread: Clever vs fastslhdsa %s (sha256 path: %s) [%d paired rounds, "
         "~%.0f ms per measurement]\n",
         fastslhdsa_version(), fastslhdsa_cpu_variant(), rounds, g_target_ms);
  printf("Sign: pure, empty ctx, deterministic, 64-byte messages. Clever = %s.\n",
         hardened ? "pq_slhdsa_<set>_sign_hardened (fault-hardened, like fastslhdsa)"
                  : "pq_slhdsa_<set>_sign (fault-hardened by default)");
  printf("Columns: iterations | Clever median | fastslhdsa median, ratio of medians, p = median of paired ratios.\n");
  printf("Ratio > 1.00x = Clever faster. Sign rows: col 2 = fastslhdsa signer (1 thread, 0 cache layers, key\n"
         "validated once), col 3 = fastslhdsa one-shot (re-validates the key per call).\n\n");
  printf("%-26s %6s | %15s | %33s | %33s |\n", "Operation", "iters", "Clever", "fastslhdsa (signer for Sign)",
         "fastslhdsa one-shot (Sign)");
  for (size_t i = 0; i < N_SETS; i++)
    if (selected[i]) bench_set(&SETS[i], hardened, rounds);
  return 0;
}
