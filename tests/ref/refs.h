// The reference implementations behind one interface: decode `p[0..n)` as message type `ty`,
// drop unknown fields, re-encode into out. Result: the length, -1 rejected, -2 no room.
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { T_TESTALL, T_LOGBATCH, T_ENVELOPE, T_ADDRESSBOOK, T_ADDRESSBOOKLITE, T_NOTHING, T_COUNT };
ptrdiff_t ref_cpp(int ty, const uint8_t *p, size_t n, uint8_t *out, size_t cap);
ptrdiff_t ref_upb(int ty, const uint8_t *p, size_t n, uint8_t *out, size_t cap);
ptrdiff_t clv_canon(int ty, const uint8_t *p, size_t n, uint8_t *out, size_t cap);
ptrdiff_t ref_prost(int ty, const uint8_t *p, size_t n, uint8_t *out, size_t cap);
#ifdef __cplusplus
}
#endif
