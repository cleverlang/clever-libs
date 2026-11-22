/* Native verdicts for tests/wasm/wfuzz.mjs: reads a batch of inputs, decodes each with
 * native Clever and with liblz4 at the recorded capacity, and prints per input
 * "STATUS SIZE HASH" for Clever (STATUS 0: decoded, 1: rejected; HASH: FNV-1a 32 of the
 * output) that the wasm modules must reproduce. Clever and liblz4 must agree as in
 * tests/c/dfuzz.c (Clever may only be stricter: counted, checked by dfuzz's triage).
 *
 *   replay BATCH        records: u32 kind (0 block, 1 frame), u64 capacity, u32 length, bytes
 * Exit 1 if Clever accepts what liblz4 rejects or decodes differently.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <lz4.h>
#include <lz4frame.h>
#include "clever_lz4.h"

static uint32_t fnv(const uint8_t *p, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}

static long lz4f_dec(const uint8_t *z, size_t zn, uint8_t *out, size_t cap) {
  LZ4F_dctx *d;
  if (LZ4F_isError(LZ4F_createDecompressionContext(&d, LZ4F_VERSION))) return -1;
  size_t ip = 0, op = 0, hint = 0;
  while (ip < zn) {
    size_t sn = zn - ip, dn = cap - op;
    hint = LZ4F_decompress(d, out + op, &dn, z + ip, &sn, NULL);
    if (LZ4F_isError(hint)) { LZ4F_freeDecompressionContext(d); return -1; }
    ip += sn;
    op += dn;
    if (sn == 0 && dn == 0) break;
  }
  LZ4F_freeDecompressionContext(d);
  return (ip == zn && hint == 0) ? (long)op : -1;
}

int main(int argc, char **argv) {
  FILE *f = fopen(argv[1], "rb");
  if (!f) return 2;
  long wrong = 0, stricter = 0, n = 0;
  for (;;) {
    uint32_t kind, len;
    uint64_t cap;
    if (fread(&kind, 4, 1, f) != 1) break;
    if (fread(&cap, 8, 1, f) != 1 || fread(&len, 4, 1, f) != 1) return 2;
    uint8_t *z = malloc(len ? len : 1), *a = malloc(cap + (4 << 20)), *b = malloc(cap ? cap : 1);
    if (len && fread(z, 1, len, f) != len) return 2;
    long r = kind ? lz4f_dec(z, len, a, cap + (4 << 20)) : LZ4_decompress_safe((char *)z, (char *)a, (int)len, (int)cap);
    if (kind && r > (long)cap) r = -1;
    uint64_t c = kind ? clever_lz4f_decompress(b, cap, z, len) : clever_lz4_decompress_safe(z, len, b, cap);
    int ea = r < 0, eb = clever_lz4_is_error(c);
    if (!ea && eb) stricter++;
    else if (ea != eb || (!ea && ((uint64_t)r != c || memcmp(a, b, (size_t)r)))) wrong++;
    printf("%d %llu %08x\n", eb, eb ? 0ull : (unsigned long long)c, eb ? 0u : fnv(b, (size_t)c));
    free(z); free(a); free(b);
    n++;
  }
  fprintf(stderr, "replay: %ld inputs, %ld clever stricter, %ld wrong\n", n, stricter, wrong);
  return wrong != 0;
}
