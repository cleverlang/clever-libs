/* The Clever side, behind the interface of refs.h: decode into an arena of exactly the bound
 * the library gives, re-encode, move the result to the start of `out`. */
#include "refs.h"
#include "clever_proto.h"
#include <stdlib.h>
#include <string.h>

typedef uint64_t (*dec_fn)(const uint8_t *, uint64_t, uint64_t *, uint64_t);
typedef uint64_t (*enc_fn)(uint8_t *, uint64_t, const uint8_t *, uint64_t, const uint64_t *, uint64_t, uint64_t);
typedef uint64_t (*bound_fn)(uint64_t);
const dec_fn clv_dec[T_COUNT] = {
    clever_proto_decode_TestAll, clever_proto_decode_LogBatch, clever_proto_decode_Envelope,
    clever_proto_decode_AddressBook, clever_proto_decode_AddressBookLite, clever_proto_decode_Nothing};
const enc_fn clv_enc[T_COUNT] = {
    clever_proto_encode_TestAll, clever_proto_encode_LogBatch, clever_proto_encode_Envelope,
    clever_proto_encode_AddressBook, clever_proto_encode_AddressBookLite, clever_proto_encode_Nothing};
const bound_fn clv_bound[T_COUNT] = {
    clever_proto_arena_bound_TestAll, clever_proto_arena_bound_LogBatch, clever_proto_arena_bound_Envelope,
    clever_proto_arena_bound_AddressBook, clever_proto_arena_bound_AddressBookLite, clever_proto_arena_bound_Nothing};

/* -1000 - code: decode error; -2000 - code: encode error */
ptrdiff_t clv_canon(int ty, const uint8_t *p, size_t n, uint8_t *out, size_t cap) {
  size_t words = clv_bound[ty](n);
  uint64_t *a = malloc(words * 8);
  memset(a, 0xA5, words * 8);
  uint64_t r = clv_dec[ty](p, n, a, words);
  ptrdiff_t res;
  if (clever_proto_is_error(r)) res = -1000 - (ptrdiff_t)clever_proto_error_code(r);
  else if (r > words) res = -3000;
  else {
    uint64_t *exact = malloc(r * 8); /* the arena's used part, exactly */
    memcpy(exact, a, r * 8);
    uint64_t s = clv_enc[ty](out, cap, p, n, exact, r, 1);
    if (clever_proto_is_error(s)) res = -2000 - (ptrdiff_t)clever_proto_error_code(s);
    else { res = (ptrdiff_t)(cap - s); memmove(out, out + s, (size_t)res); }
    free(exact);
  }
  free(a);
  return res;
}
