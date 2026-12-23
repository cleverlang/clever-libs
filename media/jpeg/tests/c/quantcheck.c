// The encoder's quantizer (src/fdct.clvr, reciprocal and quantRowMag) on every quantizer and
// magnitude: mulHiDblRound(mulHi(x, fq), 2^(15 - k)) = floor((x + 4 q) / (8 q)).
#include <stdio.h>
#include <stdint.h>
int main(void) {
  long bad = 0;
  for (uint32_t q = 1; q <= 255; q++) {
    uint32_t d = 8 * q, k = 31 - __builtin_clz(d - 1), fq = ((1u << (16 + k)) + d - 1) / d, sc = 1u << (15 - k);
    if (fq > 65535) bad++;
    for (uint32_t x = 0; x < 24000; x++) {
      uint32_t t = (x * fq) >> 16;
      if (t > 32767 || ((2 * t * sc + 32768) >> 16) != (x + d / 2) / d) bad++;
    }
  }
  printf("quantcheck: 255 quantizers x 24000 magnitudes, %ld FAILED\n", bad);
  return bad != 0;
}
