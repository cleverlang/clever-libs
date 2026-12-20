#ifndef CLEVER_PQ_SIGNER_H
#define CLEVER_PQ_SIGNER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Signer Signer;

enum {
  CLEVER_SLHDSA_OK = 0,
  CLEVER_SLHDSA_BAD_ARGUMENT = -1,
  CLEVER_SLHDSA_BUSY = -2,
  CLEVER_SLHDSA_NO_MEMORY = -3,
  CLEVER_SLHDSA_THREAD_ERROR = -4,
  CLEVER_SLHDSA_FAULT = -5
};

/* Set IDs 1..6 are SHA2, 7..12 are SHAKE, in order 128s, 128f, 192s,
 * 192f, 256s, 256f. Returns the exact heap allocation (handle, pool state,
 * key, cache and workspace), excluding system thread stacks and allocator
 * overhead. Returns zero for an invalid set or layer count. */
size_t clever_slhdsa_signer_bytes(uint8_t set, uint8_t cached_layers);

/* Copies and validates sk. threads includes the caller (1..18).
 * layers is 0..2. *out is NULL on failure given a valid, disjoint output. */
int clever_slhdsa_signer_new(Signer **out, uint8_t set, const uint8_t *sk, size_t sk_len,
                             unsigned threads, unsigned layers);

/* NULL/0 addrnd selects deterministic signing. Hedged signing requires n
 * random bytes. msg and ctx may be NULL when empty. ctx_len is at most 255.
 * Keep inputs live and immutable for the call. Outputs must be independent
 * of all other arguments and outputs of concurrent calls. Success sets
 * *written to the signature length. FAULT zeroes the full signature and
 * sets *written to zero. Short capacity, an oversized context, or a wrong
 * randomness length also zeroes the available signature bytes.
 * Invalid spans/overlaps are rejected before writing. A concurrent sign
 * on this handle returns BUSY with *written set to zero. */
int clever_slhdsa_signer_sign(Signer *s, const uint8_t *msg, size_t msg_len,
                              const uint8_t *ctx, size_t ctx_len,
                              const uint8_t *addrnd, size_t addrnd_len,
                              uint8_t *sig, size_t capacity, size_t *written);

/* The owner must finish all calls before freeing the handle. NULL is OK. */
void clever_slhdsa_signer_free(Signer *s);

#ifdef __cplusplus
}
#endif
#endif
