/* Exercise the release gate on private staged state from a real Signer.
 * Include the C scheduler so the fixture can check and perturb its workspace
 * after a completed request without exposing that workspace through the ABI. */
#include "../../bindings/c/clever_pq_signer.c"

#include <assert.h>
#include <stdio.h>

static const uint8_t msg[] = {1, 2, 3, 4};
static const uint8_t ctx[] = {5, 6};
static const uint8_t rnd[16] = {7};

static void expect_byte(const uint8_t *bytes, size_t n, uint8_t value) {
  for (size_t i = 0; i < n; ++i) assert(bytes[i] == value);
}

static bool check_staged(Signer *s, uint8_t *sig) {
  const Layout *l = &s->l;
  const size_t n = l->shape->n;
  const unsigned slots = l->shape->d + 1;
  memset(s->diffs, 1, slots);
  if (!slhdsa_verify_prepare(s->set, true, s->sk, 4*n, msg, sizeof msg, ctx, sizeof ctx,
                             rnd, n, s->plan, PLAN_BYTES, s->stage, l->sig_bytes, s->digest)
      || !dispatch(s, SIGN_VERIFY, slots)) {
    wipe(sig, l->sig_bytes);
    return false;
  }
  return slhdsa_release(s->set, s->diffs, slots, s->stage, l->sig_bytes, sig, l->sig_bytes);
}

static void reject_change(Signer *s, uint8_t *where, uint8_t *sig) {
  *where ^= 1;
  memset(sig, 0xa5, s->l.sig_bytes);
  assert(!check_staged(s, sig));
  expect_byte(sig, s->l.sig_bytes, 0);
  *where ^= 1;
}

static void check_signer(uint8_t set, const uint8_t *sk, const uint8_t *expected) {
  Signer *s = NULL;
  assert(clever_slhdsa_signer_new(&s, set, sk, 64, 4, set == 2 ? 2 : 0) == CLEVER_SLHDSA_OK);
  const Layout *l = &s->l;
  const size_t n = l->shape->n;
  uint8_t *sig = malloc(l->sig_bytes + 1);
  assert(sig);
  sig[l->sig_bytes] = 0xa5;
  size_t written = 0;
  assert(clever_slhdsa_signer_sign(s, msg, sizeof msg, ctx, sizeof ctx, rnd, n,
                                 sig, l->sig_bytes, &written) == CLEVER_SLHDSA_OK);
  assert(written == l->sig_bytes && !memcmp(sig, expected, written));
  expect_byte(s->plan, l->work_bytes, 0);

  assert(sign_request(s, msg, sizeof msg, ctx, sizeof ctx, rnd, sig));
  assert(!memcmp(sig, expected, l->sig_bytes));
  reject_change(s, s->plan + 4, sig);                    /* plan randomizer */
  reject_change(s, s->plan + 36, sig);                   /* plan digest */
  reject_change(s, s->stage, sig);                       /* staged randomizer */
  reject_change(s, s->stage + n, sig);                   /* FORS element */
  reject_change(s, s->stage + 2*n, sig);                 /* FORS auth */
  for (unsigned layer = 0; layer < l->shape->d; ++layer) {
    const size_t off = l->ht_offset + layer*l->layer_bytes;
    reject_change(s, s->inputs + layer*n, sig);
    reject_change(s, s->stage + off, sig);               /* includes the cached WOTS link */
    reject_change(s, s->stage + off + l->wots_bytes, sig);
  }
  reject_change(s, s->sk + 3*n, sig);
  assert(sig[l->sig_bytes] == 0xa5);
  assert(check_staged(s, sig) && !memcmp(sig, expected, l->sig_bytes));
  clever_slhdsa_signer_free(s);
  free(sig);
}

#define CHECK_SET(tag, id, size) do {                                                       \
  uint8_t sk[64], pk[32], seed[16] = {12}, prf[16] = {34}, public_seed[16] = {56};             \
  uint8_t expected[size], sig[size], too_long[256] = {0};                                  \
  pq_slhdsa_##tag##_keygen_internal(pk, sk, seed, prf, public_seed);                          \
  assert(pq_slhdsa_##tag##_sign(expected, sk, msg, sizeof msg, ctx, sizeof ctx, rnd, true));  \
  assert(pq_slhdsa_##tag##_sign_hardened(sig, sk, msg, sizeof msg, ctx, sizeof ctx, rnd, true)); \
  assert(!memcmp(sig, expected, size));                                                     \
  check_signer(id, sk, expected);                                                          \
  memset(sig, 0xa5, size);                                                                 \
  assert(!pq_slhdsa_##tag##_sign(sig, sk, msg, sizeof msg, too_long, sizeof too_long, rnd, true)); \
  expect_byte(sig, size, 0);                                                               \
  memset(sig, 0xa5, size);                                                                 \
  assert(!pq_slhdsa_##tag##_sign_prehash(sig, sk, msg, sizeof msg, ctx, sizeof ctx, 13, rnd, true)); \
  expect_byte(sig, size, 0);                                                               \
  sk[sizeof sk - 1] ^= 1;                                                                  \
  memset(sig, 0xa5, size);                                                                 \
  assert(!pq_slhdsa_##tag##_sign(sig, sk, msg, sizeof msg, ctx, sizeof ctx, rnd, true));      \
  expect_byte(sig, size, 0);                                                               \
  memset(sig, 0xa5, size);                                                                 \
  assert(!pq_slhdsa_##tag##_sign_prehash(sig, sk, msg, sizeof msg, ctx, sizeof ctx, 1, rnd, true)); \
  expect_byte(sig, size, 0);                                                               \
  memset(sig, 0xa5, size);                                                                 \
  pq_slhdsa_##tag##_sign_internal(sig, sk, msg, sizeof msg, rnd, true);                      \
  expect_byte(sig, size, 0);                                                               \
} while (0)

int main(void) {
  CHECK_SET(sha2_128s, 1, 7856);
  CHECK_SET(sha2_128f, 2, 17088);
  CHECK_SET(shake_128s, 7, 7856);
  CHECK_SET(shake_128f, 8, 17088);
  puts("PASS SLH-DSA fault detection and zero-fill for f/s sets and parallel release");
}
