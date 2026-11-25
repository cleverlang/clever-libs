/* clever_proto_utf8_valid against RFC 3629's table, written out: every 1-, 2- and 3-byte string
 * and every 4-byte one with a lead of E0..FF... at three alignments of the 16-byte blocks. */
#include "clever_proto.h"
#include <stdio.h>
#include <string.h>

static int in(uint8_t x, int a, int b) { return x >= a && x <= b; }
static int valid(const uint8_t *s, size_t n) {
  for (size_t i = 0; i < n;) {
    uint8_t c = s[i];
    size_t l = c < 0x80 ? 1 : in(c, 0xC2, 0xDF) ? 2 : in(c, 0xE0, 0xEF) ? 3 : in(c, 0xF0, 0xF4) ? 4 : 0;
    if (!l || i + l > n) return 0;
    int lo = c == 0xE0 ? 0xA0 : c == 0xF0 ? 0x90 : 0x80, hi = c == 0xED ? 0x9F : c == 0xF4 ? 0x8F : 0xBF;
    for (size_t k = 1; k < l; k++) if (!in(s[i + k], k == 1 ? lo : 0x80, k == 1 ? hi : 0xBF)) return 0;
    i += l;
  }
  return 1;
}
int main(void) {
  static const size_t pads[] = {0, 13, 29};
  unsigned long long count = 0, bad = 0;
  uint8_t buf[64];
  for (int p = 0; p < 3; p++) {
    size_t at = pads[p];
    memset(buf, 'a', sizeof buf);
    for (int len = 1; len <= 4; len++)
      for (uint32_t x = 0; x < (len == 4 ? 0x40000000u : 1u << (8 * len)); x += 1) {
        uint8_t s[4];
        if (len < 4) { for (int k = 0; k < len; k++) s[k] = (uint8_t)(x >> (8 * k)); }
        else { /* leads E0..FF, the second byte in full, the others over their boundaries */
          static const uint8_t B[] = {0x00, 0x41, 0x7F, 0x80, 0x8F, 0x90, 0x9F, 0xA0, 0xBF, 0xC0, 0xC2, 0xDF, 0xE0, 0xF0, 0xF4, 0xFF};
          if (x >= 32u * 256 * 16 * 16) break;
          s[0] = (uint8_t)(0xE0 + x / (256 * 16 * 16)); s[1] = (uint8_t)(x / 256); s[2] = B[x / 16 % 16]; s[3] = B[x % 16];
        }
        memcpy(buf + at, s, (size_t)len);
        count++;
        if (clever_proto_utf8_valid(buf, at + (size_t)len) != valid(buf, at + (size_t)len)) bad++;
        if (x % 7 == 0) { buf[at + (size_t)len] = 'z'; count++; if (clever_proto_utf8_valid(buf, at + (size_t)len + 1) != valid(buf, at + (size_t)len + 1)) bad++; }
      }
  }
  printf("utf8: %llu strings, %llu differ from RFC 3629\n", count, bad);
  return bad != 0;
}
