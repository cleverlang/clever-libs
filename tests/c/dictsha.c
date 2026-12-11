// Writes the static dictionary as clever_brotli_dictionary gives it to stdout (the gate
// compares its SHA-256 with RFC 7932's and with libbrotlicommon's).
#include <stdio.h>
#include <stdlib.h>
#include "clever_brotli.h"
int main(void) {
  static uint8_t d[200000];
  uint64_t n = clever_brotli_dictionary(d, sizeof d);
  if (clever_brotli_is_error(n)) return 1;
  fwrite(d, 1, n, stdout);
  return 0;
}
