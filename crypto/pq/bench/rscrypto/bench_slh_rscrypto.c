/* Paired single-thread SLH-DSA: clever-pq (shipped, fault-hardened sign_hardened and sign) vs rscrypto 0.14.0
 * (no fault self-checks). Pure, empty context, deterministic, 64-byte messages. Outputs are memcmp'd first. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "clever_pq.h"

#define RSC(T) int rsc_##T##_keygen(const uint8_t*,uint8_t*,uint8_t*); void*rsc_##T##_sk_new(const uint8_t*); \
  int rsc_##T##_sign(const void*,const uint8_t*,size_t,uint8_t*); void*rsc_##T##_pk_new(const uint8_t*); \
  int rsc_##T##_verify(const void*,const uint8_t*,size_t,const uint8_t*);
RSC(slh128s) RSC(slh128f)

static uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec; }
static int cmpd(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static double med(double *v, int n) { qsort(v, n, sizeof *v, cmpd); return n & 1 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]); }

typedef void (*kg_c)(uint8_t*, uint8_t*, const uint8_t*, const uint8_t*, const uint8_t*);
typedef bool (*sg_c)(uint8_t*, const uint8_t*, const uint8_t*, uint64_t, const uint8_t*, uint64_t, const uint8_t*, bool);
typedef bool (*vf_c)(const uint8_t*, const uint8_t*, uint64_t, const uint8_t*, uint64_t, const uint8_t*);
typedef int (*kg_r)(const uint8_t*, uint8_t*, uint8_t*);
typedef void *(*new_r)(const uint8_t*);
typedef int (*sg_r)(const void*, const uint8_t*, size_t, uint8_t*);
typedef int (*vf_r)(const void*, const uint8_t*, size_t, const uint8_t*);

typedef struct { const char *name; int siglen; kg_c ckg; sg_c csg, csh; vf_c cvf; kg_r rkg; new_r rskn; sg_r rsg; new_r rpkn; vf_r rvf;
  int it_kg, it_sg, it_vf; } Set;

#define NM 8
static uint8_t seeds[48], pk[32], sk[64], pk2[32], sk2[64], msgs[NM][64], sigs[NM][17088], tmp[17088], zero[16];
static void *rsk, *rpk;
static volatile uint8_t sink;

enum { CKG, RKG, CSH, CSG, RSG, CVF, RVF };
static double run(const Set *s, int which, int iters) {
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    int j = i % NM;
    switch (which) {
      case CKG: seeds[0] = (uint8_t)i; s->ckg(pk2, sk2, seeds, seeds + 16, seeds + 32); break;
      case RKG: seeds[0] = (uint8_t)i; s->rkg(seeds, pk2, sk2); break;
      case CSH: if (!s->csh(tmp, sk, msgs[j], 64, NULL, 0, zero, false)) abort(); break;
      case CSG: if (!s->csg(tmp, sk, msgs[j], 64, NULL, 0, zero, false)) abort(); break;
      case RSG: if (s->rsg(rsk, msgs[j], 64, tmp)) abort(); break;
      case CVF: if (!s->cvf(pk, msgs[j], 64, NULL, 0, sigs[j])) abort(); break;
      case RVF: if (s->rvf(rpk, msgs[j], 64, sigs[j]) != 1) abort(); break;
    }
  }
  uint64_t dt = now_ns() - t0; sink ^= tmp[0] ^ pk2[0];
  return (double)dt / iters / 1000.0;
}

static void row(const Set *s, const char *op, int a, int b, int c, int iters, int rounds) {
  int ids[3] = {a, b, c}, n = c < 0 ? 2 : 3; double t[3][32];
  for (int k = 0; k < n; k++) run(s, ids[k], iters / 4 + 1);
  for (int r = 0; r < rounds; r++)
    for (int st = 0; st < n; st++) { int k = (r & 1) ? n - 1 - st : st; t[k][r] = run(s, ids[k], iters); }
  double m[3]; for (int k = 0; k < n; k++) m[k] = med(t[k], rounds);
  const char *nm[] = {"clever keygen", "rscrypto keygen", "clever sign_hardened", "clever sign", "rscrypto sign", "clever verify", "rscrypto verify"};
  printf("%-18s %-7s", s->name, op);
  for (int k = 0; k < n; k++) printf(" | %s %10.1f us (%.2fx)", nm[ids[k]], m[k], m[k] / m[0]);
  printf("\n"); fflush(stdout);
}

int main(int argc, char **argv) {
  int rounds = argc > 1 ? atoi(argv[1]) : 9; if (rounds > 31) rounds = 31;
  Set sets[] = {
    {"SLH-DSA-SHA2-128s", 7856, pq_slhdsa_sha2_128s_keygen_internal, pq_slhdsa_sha2_128s_sign, pq_slhdsa_sha2_128s_sign_hardened,
     pq_slhdsa_sha2_128s_verify, rsc_slh128s_keygen, rsc_slh128s_sk_new, rsc_slh128s_sign, rsc_slh128s_pk_new, rsc_slh128s_verify, 12, 4, 1500},
    {"SLH-DSA-SHA2-128f", 17088, pq_slhdsa_sha2_128f_keygen_internal, pq_slhdsa_sha2_128f_sign, pq_slhdsa_sha2_128f_sign_hardened,
     pq_slhdsa_sha2_128f_verify, rsc_slh128f_keygen, rsc_slh128f_sk_new, rsc_slh128f_sign, rsc_slh128f_pk_new, rsc_slh128f_verify, 400, 40, 400},
  };
  for (int si = 0; si < 2; si++) {
    const Set *s = &sets[si];
    for (int i = 0; i < 48; i++) seeds[i] = (uint8_t)(i * 5 + 1);
    for (int j = 0; j < NM; j++) for (int i = 0; i < 64; i++) msgs[j][i] = (uint8_t)(i * 3 + j * 17);
    s->ckg(pk, sk, seeds, seeds + 16, seeds + 32);
    s->rkg(seeds, pk2, sk2);
    if (memcmp(pk, pk2, 32) || memcmp(sk, sk2, 64)) { fprintf(stderr, "%s keygen mismatch\n", s->name); return 1; }
    rsk = s->rskn(sk); rpk = s->rpkn(pk); if (!rsk || !rpk) return 1;
    for (int j = 0; j < NM; j++) {
      if (!s->csh(sigs[j], sk, msgs[j], 64, NULL, 0, zero, false)) return 1;
      if (!s->csg(tmp, sk, msgs[j], 64, NULL, 0, zero, false) || memcmp(tmp, sigs[j], s->siglen)) { fprintf(stderr, "clever sign != sign_hardened\n"); return 1; }
      if (s->rsg(rsk, msgs[j], 64, tmp) || memcmp(tmp, sigs[j], s->siglen)) { fprintf(stderr, "%s rscrypto sig mismatch\n", s->name); return 1; }
      if (!s->cvf(pk, msgs[j], 64, NULL, 0, sigs[j]) || s->rvf(rpk, msgs[j], 64, sigs[j]) != 1) return 1;
    }
    memcpy(tmp, sigs[0], s->siglen); tmp[100] ^= 1;
    if (s->cvf(pk, msgs[0], 64, NULL, 0, tmp) || s->rvf(rpk, msgs[0], 64, tmp) == 1) { fprintf(stderr, "tampered sig accepted\n"); return 1; }
    row(s, "KeyGen", CKG, RKG, -1, s->it_kg, rounds);
    row(s, "Sign", CSH, CSG, RSG, s->it_sg, rounds);
    row(s, "Verify", CVF, RVF, -1, s->it_vf, rounds);
  }
  return 0;
}
