/* Checks with Clever's internal error codes (tests/unit: the block decoder as the package
 * has it, before the exports map ERR_OFFSET_ZERO to decompressionFailed).
 *
 *   triage block|frame FILE...   every FILE (dfuzz's stricter-N-CAP.bin: decoded at
 *                                capacity CAP) must fail with ERR_OFFSET_ZERO (32): the
 *                                only rejection where Clever is stricter than liblz4
 *   triage xxh32                 prints XXH32 (clever_lz4_xxh32) of xxhsum's sanity
 *                                buffer, every length 0..2367, seeds 0 and 2654435761
 *                                (tests/check_xxh32.py)
 * Exit 1 when a file fails with another code or decodes.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "unit.h"
#include "clever_lz4.h"

static uint8_t *slurp(const char *path, size_t *n) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long len = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t *b = malloc(len > 0 ? (size_t)len : 1);
  if (len > 0 && fread(b, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(b); return NULL; }
  fclose(f);
  *n = (size_t)len;
  return b;
}

static uint64_t le32(const uint8_t *p) { return (uint64_t)p[0] | (uint64_t)p[1] << 8 | (uint64_t)p[2] << 16 | (uint64_t)p[3] << 24; }

/* the frames of z (as tests/c/dfuzz.c's frame mode keeps them: checksums and header
 * already valid, so only blocks can be what Clever rejects), each compressed block
 * decoded with unit_decode_block as src/frame.clvr does: 1 if one fails with
 * ERR_OFFSET_ZERO, 0 if none does, -1 on a malformed walk */
static int frame_offset_zero(const uint8_t *z, size_t zn, size_t cap) {
  uint8_t *d = malloc(cap + 1);
  size_t ip = 0, op = 0;
  int found = 0;
  while (ip + 4 <= zn && !found) {
    uint64_t magic = le32(z + ip);
    if ((magic & 0xFFFFFFF0u) == 0x184D2A50u) { if (ip + 8 > zn) break; ip += 8 + le32(z + ip + 4); continue; }
    if (magic != 0x184D2204u || ip + 7 > zn) break;
    uint8_t flg = z[ip + 4], bd = z[ip + 5];
    size_t hs = 7 + ((flg & 8) ? 8 : 0) + ((flg & 1) ? 4 : 0);
    size_t bmax = (size_t)1 << (8 + 2 * ((bd >> 4) & 7));
    size_t crc = (flg & 16) ? 4 : 0, f0 = op;
    ip += hs;
    while (ip + 4 <= zn) {
      uint64_t bh = le32(z + ip), size = bh & 0x7FFFFFFFu;
      ip += 4;
      if (bh == 0) { ip += (flg & 4) ? 4 : 0; break; }
      if (ip + size > zn) { free(d); return -1; }
      if (bh & 0x80000000u) { if (op + size > cap) break; memcpy(d + op, z + ip, size); op += size; }
      else {
        uint64_t r = unit_decode_block(z, zn, d, cap, ip, ip + size, op, (flg & 32) ? op : f0, op + bmax);
        if (r == (uint64_t)0 - 32u) { found = 1; break; }
        if (r > (uint64_t)0 - 128u) break;
        op = r;
      }
      ip += size + crc;
    }
  }
  free(d);
  return found;
}

int main(int argc, char **argv) {
  if (argc >= 2 && !strcmp(argv[1], "xxh32")) {
    uint8_t buf[2367];
    uint64_t g = 2654435761u;
    for (int i = 0; i < 2367; i++) { buf[i] = (uint8_t)(g >> 56); g *= 11400714785074694797ull; }
    for (int n = 0; n <= 2367; n++)
      printf("%d %08x %08x\n", n, clever_lz4_xxh32(buf, (uint64_t)n, 0), clever_lz4_xxh32(buf, (uint64_t)n, 2654435761u));
    return 0;
  }
  if (argc < 2) { fprintf(stderr, "usage: triage block|frame FILE... | triage xxh32\n"); return 2; }
  int frame = !strcmp(argv[1], "frame");
  int bad = 0, n = 0;
  for (int i = 2; i < argc; i++, n++) {
    size_t zn;
    uint8_t *z = slurp(argv[i], &zn);
    const char *dash = strrchr(argv[i], '-');
    size_t cap = dash ? (size_t)strtoull(dash + 1, NULL, 10) : 0;
    int ok;
    if (frame) ok = frame_offset_zero(z, zn, cap) == 1;
    else {
      uint8_t *d = malloc(cap ? cap : 1);
      ok = unit_decode_block(z, zn, d, cap, 0, zn, 0, 0, cap) == (uint64_t)0 - 32u;
      free(d);
    }
    if (!ok) { printf("%s: not an offset-0 rejection\n", argv[i]); bad++; }
    free(z);
  }
  printf("triage: %d inputs only Clever rejects, every one an offset of 0%s\n", n, bad ? " EXCEPT the above" : "");
  return bad != 0;
}
