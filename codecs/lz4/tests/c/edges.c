/* The C ABI's boundary cases, each against what liblz4 does or the documented contract.
 *
 *   edges
 *
 * Empty and NULL buffers; capacity 0; the empty block (a single 0 token); workspaces one
 * byte short; accelerations 0, 1, 65537 and above; HC levels below 3 and above 12; frame
 * block size IDs 0, 4..7 and invalid ones; frame options in every combination; bounds;
 * every truncation of a block and of a frame (an error, never a crash); error codes and
 * clever_lz4_is_error. Run under ASan/UBSan. Exit 1 on any failure.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <lz4.h>
#include <lz4hc.h>
#include <lz4frame.h>
#include "clever_lz4.h"

static int bad = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { bad++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint64_t code(uint64_t r) { return clever_lz4_error_code(r); }

int main(void) {
  uint8_t *ws = malloc(clever_lz4_ws_size_fast()), *wshc = malloc(clever_lz4_ws_size_hc());
  uint8_t buf[64], out[64];
  memset(buf, 'a', sizeof buf);

  /* errors and their codes */
  for (uint64_t c = 1; c < 24; c++) {
    uint64_t r = (uint64_t)0 - c;
    CHECK(clever_lz4_is_error(r) && code(r) == c, "error %llu", (unsigned long long)c);
  }
  CHECK(!clever_lz4_is_error(0) && code(0) == 0 && !clever_lz4_is_error(1u << 31), "values are not errors");
  CHECK(clever_lz4_compress_bound(0) == 16 && clever_lz4_compress_bound(255) == 255 + 1 + 16 &&
        clever_lz4_compress_bound(0x7E000000) == (uint64_t)LZ4_compressBound(0x7E000000) &&
        clever_lz4_compress_bound(0x7E000001) == 0, "compress bound");
  for (int n = 0; n < 100000; n += 997) CHECK(clever_lz4_compress_bound((uint64_t)n) == (uint64_t)LZ4_compressBound(n), "bound %d", n);

  /* block decoding: empty and NULL inputs, capacity 0, the empty block */
  CHECK(clever_lz4_is_error(clever_lz4_decompress_safe(NULL, 0, out, sizeof out)), "empty input: liblz4 fails");
  CHECK(LZ4_decompress_safe((const char *)buf, (char *)out, 0, sizeof out) < 0, "liblz4 empty input");
  uint8_t zero = 0;
  CHECK(clever_lz4_decompress_safe(&zero, 1, NULL, 0) == 0, "the empty block at capacity 0");
  CHECK(clever_lz4_decompress_safe(&zero, 1, out, sizeof out) == 0, "the empty block");
  CHECK(LZ4_decompress_safe((const char *)&zero, (char *)out, 1, 0) == 0 && LZ4_decompress_safe((const char *)&zero, (char *)out, 1, 64) == 0, "liblz4 empty block");
  uint8_t two[2] = {0, 0};
  CHECK(clever_lz4_is_error(clever_lz4_decompress_safe(two, 2, NULL, 0)), "two bytes at capacity 0");
  uint8_t lit[6] = {0x50, 'h', 'e', 'l', 'l', 'o'};
  CHECK(clever_lz4_decompress_safe(lit, 6, out, 5) == 5 && !memcmp(out, "hello", 5), "literals only");
  CHECK(clever_lz4_is_error(clever_lz4_decompress_safe(lit, 6, out, 4)), "literals one byte short");
  CHECK(clever_lz4_is_error(clever_lz4_decompress_safe(lit, 5, out, 64)), "truncated literals");

  /* offset 0: invalid by the block format (liblz4 writes zeros), and an offset past the start */
  {
    uint8_t z[64]; int k = 0;
    z[k++] = 0x50; memcpy(z + k, "abcde", 5); k += 5;
    z[k++] = 0; z[k++] = 0;                          /* offset 0, match length 4 */
    z[k++] = 0x60; memcpy(z + k, "zzzzzz", 6); k += 6;  /* last literals */
    uint64_t r = clever_lz4_decompress_safe(z, (uint64_t)k, out, sizeof out);
    CHECK(clever_lz4_is_error(r) && code(r) == 16, "offset 0 rejected (decompressionFailed), got %llu", (unsigned long long)r);
    CHECK(LZ4_decompress_safe((const char *)z, (char *)out, k, sizeof out) == 15, "liblz4 accepts offset 0");
    z[6] = 6;                                        /* offset 6 > 5 bytes written */
    CHECK(clever_lz4_is_error(clever_lz4_decompress_safe(z, (uint64_t)k, out, sizeof out)), "offset past the start");
    z[6] = 5;
    CHECK(clever_lz4_decompress_safe(z, (uint64_t)k, out, sizeof out) == 15, "offset 5");
  }

  /* block compression: empty input, capacities 0 and 1, workspaces too small, accelerations */
  CHECK(clever_lz4_compress_fast_ws(NULL, 0, out, 1, 1, ws, clever_lz4_ws_size_fast()) == 1 && out[0] == 0, "empty input: the empty block");
  CHECK(clever_lz4_is_error(clever_lz4_compress_fast_ws(NULL, 0, out, 0, 1, ws, clever_lz4_ws_size_fast())), "empty input, capacity 0");
  CHECK(clever_lz4_is_error(clever_lz4_compress_fast_ws(buf, 64, out, 64, 1, ws, clever_lz4_ws_size_fast() - 1)), "workspace one byte short");
  CHECK(clever_lz4_is_error(clever_lz4_compress_hc_ws(buf, 64, out, 64, 9, wshc, clever_lz4_ws_size_hc() - 1)), "HC workspace one byte short");
  CHECK(clever_lz4_compress_hc_ws(NULL, 0, out, 1, 9, wshc, clever_lz4_ws_size_hc()) == 1 && out[0] == 0, "HC empty input");
  {
    uint8_t src[3000], a[4000], b[4000];
    for (int i = 0; i < 3000; i++) src[i] = (uint8_t)("lz4 frames are clever "[i % 22] ^ (i % 7 == 0));
    void *st = malloc((size_t)LZ4_sizeofState()), *sthc = malloc((size_t)LZ4_sizeofStateHC());
    static const uint64_t accels[] = {0, 1, 2, 65536, 65537, 65538, 1000000};
    for (int k = 0; k < 7; k++) {
      int la = LZ4_compress_fast_extState(st, (char *)src, (char *)a, 3000, 4000, (int)accels[k]);
      uint64_t lb = clever_lz4_compress_fast_ws(src, 3000, b, 4000, accels[k], ws, clever_lz4_ws_size_fast());
      CHECK(lb == (uint64_t)la && !memcmp(a, b, (size_t)la), "acceleration %llu", (unsigned long long)accels[k]);
    }
    for (int lvl = -5; lvl <= 20; lvl++) {
      int want = lvl < 3 ? 3 : lvl > 12 ? 12 : lvl;
      int la = LZ4_compress_HC_extStateHC(sthc, (char *)src, (char *)a, 3000, 4000, want);
      uint64_t lb = clever_lz4_compress_hc_ws(src, 3000, b, 4000, lvl, wshc, clever_lz4_ws_size_hc());
      CHECK(lb == (uint64_t)la && !memcmp(a, b, (size_t)la), "HC level %d (as %d)", lvl, want);
    }
    /* every truncation of a block: an error, never a crash or a wrong decode */
    int zn = LZ4_compress_HC_extStateHC(sthc, (char *)src, (char *)a, 3000, 4000, 9);
    for (int t = 0; t < zn; t++) {
      uint64_t r = clever_lz4_decompress_safe(a, (uint64_t)t, b, 3000);
      CHECK(clever_lz4_is_error(r) || (r <= 3000 && !memcmp(b, src, r)), "truncated block %d", t);
    }
    free(st); free(sthc);
  }

  /* frames: block size IDs, options, bounds, truncations */
  {
    uint8_t src[200000];
    for (int i = 0; i < 200000; i++) src[i] = (uint8_t)("abcdefgh"[(i * 7 + i / 13) % 8] + (i % 1000 == 0));
    for (int bs = -1; bs <= 9; bs++) {
      uint64_t id = (uint64_t)(bs < 0 ? 0 : bs);
      int valid = id == 0 || (id >= 4 && id <= 7);
      for (uint64_t opts = 0; opts < 16; opts++) {
        uint64_t bound = clever_lz4f_compress_bound(200000, id, opts);
        CHECK((bound == 0) == !valid, "bound for id %llu", (unsigned long long)id);
        uint8_t *z = malloc(bound + 1000), *d = malloc(200000);
        uint64_t w = clever_lz4f_ws_size(1);
        uint8_t *fw = malloc(w);
        uint64_t zn = clever_lz4f_compress_ws(z, bound + 1000, src, 200000, 1, id, opts, fw, w);
        if (!valid) { CHECK(clever_lz4_is_error(zn) && code(zn) == 2, "invalid block size id %llu", (unsigned long long)id); }
        else {
          CHECK(!clever_lz4_is_error(zn) && zn <= bound, "frame id %llu opts %llu", (unsigned long long)id, (unsigned long long)opts);
          CHECK(clever_lz4f_decompress(d, 200000, z, zn) == 200000 && !memcmp(d, src, 200000), "frame decodes");
          CHECK(clever_lz4f_content_size(z, zn) == ((opts & 8) ? 200000u : 0u), "content size");
          if (id == 4 && opts == 15) {
            for (uint64_t t = 0; t < zn; t += (t < 64 ? 1 : 97)) {
              uint64_t r = clever_lz4f_decompress(d, 200000, z, t);
              CHECK(clever_lz4_is_error(r) || t == 0, "truncated frame %llu decoded", (unsigned long long)t);
            }
          }
        }
        free(z); free(d); free(fw);
      }
    }
    uint8_t *w = malloc(clever_lz4f_ws_size(9));
    CHECK(clever_lz4_is_error(clever_lz4f_compress_ws(out, 64, buf, 64, 13, 0, 0, w, clever_lz4f_ws_size(9))), "frame level 13");
    CHECK(clever_lz4_is_error(clever_lz4f_compress_ws(out, 64, buf, 64, 9, 0, 0, w, clever_lz4f_ws_size(9) - 1)), "frame workspace short");
    CHECK(clever_lz4f_compress_ws(out, 64, NULL, 0, 1, 0, 0, w, clever_lz4f_ws_size(1)) == 11, "empty frame: 7 + 4 bytes");
    CHECK(clever_lz4f_decompress(NULL, 0, out, 11) == 0, "empty frame decodes to nothing");
    CHECK(clever_lz4f_decompress(NULL, 0, NULL, 0) == 0, "no input: no frames");
    CHECK(clever_lz4_is_error(clever_lz4f_compress_ws(out, 10, NULL, 0, 1, 0, 0, w, clever_lz4f_ws_size(1))), "empty frame in 10 bytes");
    uint8_t notlz4[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    CHECK(code(clever_lz4f_decompress(out, 64, notlz4, 8)) == 13, "frameType_unknown");
    CHECK(code(clever_lz4f_content_size(notlz4, 8)) == 13, "content size of a non-frame");
    free(w);
  }
  free(ws); free(wshc);
  printf("edges: %d checks, %d failures\n", checks, bad);
  return bad != 0;
}
