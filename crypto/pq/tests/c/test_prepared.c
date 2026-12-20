/*
 * test_prepared.c: the prepared-key API must agree byte for byte with the plain API.
 *
 * For every ML-KEM and ML-DSA parameter set and many random keys it checks that:
 *   - encaps/decaps and sign/verify through prepared keys give exactly the plain outputs,
 *   - tampered ciphertexts take the same implicit-rejection key as plain decaps,
 *   - tampered signatures and contexts are rejected,
 *   - prepare_ek rejects an out-of-range key, prepare_dk a key with a wrong H(ek),
 *     and prepare_sk a key whose t0 or tr does not match,
 *   - the caches work at any byte alignment (odd rounds use buffers at an odd address).
 *
 * Usage: test_prepared [rounds]   (default 200)
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clever_pq.h"

static uint64_t rng_state = 0xD1B54A32D192ED03ULL;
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

static long checks = 0;
#define CHECK(cond, ...)                                     \
  do {                                                       \
    checks++;                                                \
    if (!(cond)) {                                           \
      fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);   \
      fprintf(stderr, __VA_ARGS__);                          \
      fputc('\n', stderr);                                   \
      exit(1);                                               \
    }                                                        \
  } while (0)

/* ---- ML-KEM ---- */

#define MLKEM_TEST(N, EK, DK, CT, PEK, PDK)                                                     \
  static void test_mlkem##N(int rounds) {                                                      \
    static uint8_t ek[EK], dk[DK], ct[CT], ct2[CT], bad[DK];                                   \
    static uint8_t pek_buf[2 * PEK + 1], pek2[2 * PEK], pdk_buf[2 * PDK + 1];                \
    uint8_t d[32], z[32], m[32], ss[32], ss2[32];                                              \
    for (int r = 0; r < rounds; r++) {                                                         \
      uint8_t *pek = pek_buf + (r & 1), *pdk = pdk_buf + (r & 1);                              \
      fill_rand(d, 32); fill_rand(z, 32); fill_rand(m, 32);                                    \
      pq_mlkem##N##_keygen_internal(ek, dk, d, z);                                             \
      CHECK(pq_mlkem##N##_prepare_ek(pek, ek), "ML-KEM-" #N " prepare_ek valid");              \
      CHECK(pq_mlkem##N##_prepare_dk(pek2, pdk, dk), "ML-KEM-" #N " prepare_dk valid");        \
      CHECK(memcmp(pek, pek2, 2 * PEK) == 0, "ML-KEM-" #N " pek from ek == pek from dk");      \
      pq_mlkem##N##_encaps_internal(ct, ss, ek, m);                                            \
      pq_mlkem##N##_encaps_prepared_internal(ct2, ss2, pek, m);                                \
      CHECK(memcmp(ct, ct2, CT) == 0 && memcmp(ss, ss2, 32) == 0, "ML-KEM-" #N " encaps");     \
      pq_mlkem##N##_decaps(ss, dk, ct);                                                        \
      pq_mlkem##N##_decaps_prepared(ss2, pek, pdk, ct);                                        \
      CHECK(memcmp(ss, ss2, 32) == 0, "ML-KEM-" #N " decaps");                                 \
      /* implicit rejection: flip one ciphertext bit */                                        \
      ct[xorshift64() % CT] ^= (uint8_t)(1u << (xorshift64() % 8));                            \
      pq_mlkem##N##_decaps(ss, dk, ct);                                                        \
      pq_mlkem##N##_decaps_prepared(ss2, pek, pdk, ct);                                        \
      CHECK(memcmp(ss, ss2, 32) == 0, "ML-KEM-" #N " decaps rejection");                       \
      /* out-of-range coefficient in ek: 0xFFF >= q */                                         \
      memcpy(bad, ek, EK);                                                                     \
      size_t i = 3 * (xorshift64() % ((EK - 32) / 3));                                         \
      bad[i] = 0xFF; bad[i + 1] |= 0x0F;                                                       \
      CHECK(!pq_mlkem##N##_check_ek(bad), "ML-KEM-" #N " check_ek bad");                       \
      CHECK(!pq_mlkem##N##_prepare_ek(pek2, bad), "ML-KEM-" #N " prepare_ek bad");             \
      /* wrong H(ek) in dk */                                                                  \
      memcpy(bad, dk, DK);                                                                     \
      bad[DK - 64 + (xorshift64() % 32)] ^= 1;                                                 \
      CHECK(!pq_mlkem##N##_prepare_dk(pek2, pdk, bad), "ML-KEM-" #N " prepare_dk bad hash");   \
      CHECK(pq_mlkem##N##_prepare_dk(pek2, pdk, dk), "ML-KEM-" #N " prepare_dk again");        \
    }                                                                                          \
  }

MLKEM_TEST(768, 1184, 2400, 1088, 3088, 784)
MLKEM_TEST(1024, 1568, 3168, 1568, 5136, 1040)

/* ---- ML-DSA ---- */

#define MLDSA_TEST(N, PK, SK, SIG, PPK, PSK, T0OFF)                                             \
  static void test_mldsa##N(int rounds) {                                                      \
    static uint8_t pk[PK], sk[SK], sig[SIG], sig2[SIG], bad[SK];                               \
    static uint8_t ppk_buf[4 * PPK + 1], ppk2[4 * PPK], psk_buf[4 * PSK + 3];                \
    uint8_t xi[32], rnd[32], msg[200], ctx[40];                                                \
    for (int r = 0; r < rounds; r++) {                                                         \
      uint8_t *ppk = ppk_buf + (r & 1), *psk = psk_buf + 3 * (r & 1);                          \
      fill_rand(xi, 32);                                                                       \
      size_t mlen = xorshift64() % sizeof msg, clen = xorshift64() % sizeof ctx;               \
      fill_rand(msg, mlen); fill_rand(ctx, clen);                                              \
      if (r & 1) fill_rand(rnd, 32); else memset(rnd, 0, 32);                                  \
      pq_mldsa##N##_keygen_internal(pk, sk, xi);                                               \
      pq_mldsa##N##_prepare_pk(ppk, pk);                                                       \
      CHECK(pq_mldsa##N##_prepare_sk(ppk2, psk, sk), "ML-DSA-" #N " prepare_sk valid");        \
      CHECK(memcmp(ppk, ppk2, 4 * PPK) == 0, "ML-DSA-" #N " ppk from pk == ppk from sk");      \
      CHECK(pq_mldsa##N##_sign(sig, sk, msg, mlen, ctx, clen, rnd), "ML-DSA-" #N " sign");     \
      CHECK(pq_mldsa##N##_sign_prepared(sig2, ppk, psk, msg, mlen, ctx, clen, rnd),            \
            "ML-DSA-" #N " sign_prepared");                                                    \
      CHECK(memcmp(sig, sig2, SIG) == 0, "ML-DSA-" #N " signatures equal");                    \
      CHECK(pq_mldsa##N##_verify_prepared(ppk, msg, mlen, ctx, clen, sig), "ML-DSA-" #N " vp");\
      CHECK(pq_mldsa##N##_verify(pk, msg, mlen, ctx, clen, sig), "ML-DSA-" #N " verify");      \
      /* wrong context */                                                                      \
      uint8_t ctx2[41];                                                                        \
      memcpy(ctx2, ctx, clen); ctx2[clen] = 7;                                                 \
      CHECK(!pq_mldsa##N##_verify_prepared(ppk, msg, mlen, ctx2, clen + 1, sig),               \
            "ML-DSA-" #N " wrong ctx");                                                        \
      /* flipped signature bit: both APIs must agree (and reject) */                           \
      sig2[xorshift64() % SIG] ^= (uint8_t)(1u << (xorshift64() % 8));                         \
      bool vp = pq_mldsa##N##_verify(pk, msg, mlen, ctx, clen, sig2);                          \
      bool vq = pq_mldsa##N##_verify_prepared(ppk, msg, mlen, ctx, clen, sig2);                \
      CHECK(vp == vq, "ML-DSA-" #N " tampered verify agrees");                                 \
      CHECK(!vq, "ML-DSA-" #N " tampered sig rejected");                                       \
      /* context longer than 255 bytes */                                                      \
      static uint8_t longctx[256];                                                             \
      CHECK(!pq_mldsa##N##_sign_prepared(sig2, ppk, psk, msg, mlen, longctx, 256, rnd),        \
            "ML-DSA-" #N " long ctx sign");                                                    \
      CHECK(!pq_mldsa##N##_verify_prepared(ppk, msg, mlen, longctx, 256, sig),                 \
            "ML-DSA-" #N " long ctx verify");                                                  \
      /* inconsistent secret keys */                                                           \
      memcpy(bad, sk, SK);                                                                     \
      bad[64 + xorshift64() % 64] ^= 1; /* tr */                                               \
      CHECK(!pq_mldsa##N##_prepare_sk(ppk2, psk, bad), "ML-DSA-" #N " prepare_sk bad tr");     \
      memcpy(bad, sk, SK);                                                                     \
      bad[T0OFF + xorshift64() % (SK - T0OFF)] ^= 1; /* t0 */                                  \
      CHECK(!pq_mldsa##N##_prepare_sk(ppk2, psk, bad), "ML-DSA-" #N " prepare_sk bad t0");     \
      CHECK(pq_mldsa##N##_prepare_sk(ppk2, psk, sk), "ML-DSA-" #N " prepare_sk again");        \
    }                                                                                          \
  }

MLDSA_TEST(44, 1312, 2560, 2420, 5136, 3080, 896)
MLDSA_TEST(65, 1952, 4032, 3309, 9232, 4360, 1536)
MLDSA_TEST(87, 2592, 4896, 4627, 16400, 5896, 1568)

int main(int argc, char **argv) {
  int rounds = argc > 1 ? atoi(argv[1]) : 200;
  test_mlkem768(rounds);
  test_mlkem1024(rounds);
  test_mldsa44(rounds);
  test_mldsa65(rounds);
  test_mldsa87(rounds);
  printf("PREPARED SUMMARY: %ld assertions passed, 0 failed\n", checks);
  return 0;
}
