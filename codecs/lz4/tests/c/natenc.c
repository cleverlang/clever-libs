/* Reference outputs for tests/wasm/wcheck.mjs: for each RAW input, OUTDIR/NAME.fast
 * (liblz4's LZ4_compress_fast_extState at acceleration 1), NAME.hc3, NAME.hc9, NAME.hc12
 * (LZ4_compress_HC_extStateHC) and NAME.f1, NAME.f9 (native Clever's frames at levels 1
 * and 9 with every option: independent blocks, both checksums, the content size).
 *
 *   natenc OUTDIR RAW...
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <lz4.h>
#include <lz4hc.h>
#include "clever_lz4.h"

static void put(const char *dir, const char *name, const char *ext, const uint8_t *b, size_t n) {
  char p[4096];
  snprintf(p, sizeof p, "%s/%s.%s", dir, name, ext);
  FILE *f = fopen(p, "wb");
  if (f) { fwrite(b, 1, n, f); fclose(f); }
}

int main(int argc, char **argv) {
  void *st = malloc((size_t)LZ4_sizeofState()), *sthc = malloc((size_t)LZ4_sizeofStateHC());
  for (int a = 2; a < argc; a++) {
    FILE *f = fopen(argv[a], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END);
    size_t n = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *src = malloc(n + 1);
    if (n && fread(src, 1, n, f) != n) return 2;
    fclose(f);
    const char *name = strrchr(argv[a], '/') ? strrchr(argv[a], '/') + 1 : argv[a];
    int bound = LZ4_compressBound((int)n);
    uint8_t *z = malloc((size_t)bound + (1 << 16));
    int zn = LZ4_compress_fast_extState(st, (char *)src, (char *)z, (int)n, bound, 1);
    put(argv[1], name, "fast", z, (size_t)zn);
    static const int lv[] = {3, 9, 12};
    static const char *ext[] = {"hc3", "hc9", "hc12"};
    for (int k = 0; k < 3; k++) {
      zn = LZ4_compress_HC_extStateHC(sthc, (char *)src, (char *)z, (int)n, bound, lv[k]);
      put(argv[1], name, ext[k], z, (size_t)zn);
    }
    for (int k = 0; k < 2; k++) {
      int lvl = k ? 9 : 1;
      uint64_t fb = clever_lz4f_compress_bound(n, 0, 15), wsz = clever_lz4f_ws_size(lvl);
      uint8_t *fz = malloc(fb), *w = malloc(wsz);
      uint64_t fn = clever_lz4f_compress_ws(fz, fb, src, n, lvl, 0, 15, w, wsz);
      put(argv[1], name, k ? "f9" : "f1", fz, (size_t)fn);
      free(fz); free(w);
    }
    free(src); free(z);
  }
  return 0;
}
