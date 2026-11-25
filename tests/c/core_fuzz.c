/* The core on damaged buffers: whatever the control block, the cache and the cursor hold, no
 * export may touch memory outside its buffers (run under ASan/UBSan). Answers do not matter.
 * Also: exact-size heap buffers for every key and value, empty keys, the size limits, the
 * argument checks, and CRC32C against a bitwise reference.      core_fuzz ROUNDS SEED */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_db_core.h"

static uint64_t s;
static uint64_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s * 0x2545F4914F6CDD1Dull; }
static uint64_t below(uint64_t n) { return (rnd() >> 20) % n; }
#define REQ(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

#define PAGES 256
static uint64_t *ctl, cw, *marks;
static uint8_t *cache, *wal;
static uint64_t cb;

static uint8_t *exact(uint64_t n) { uint8_t *p = malloc(n ? n : 1); for (uint64_t i = 0; i < n; i++) p[i] = (uint8_t)(rnd() >> 40) & (below(2) ? 3 : 255); return p; }

static uint64_t crc_ref(const uint8_t *p, uint64_t n) {
  uint32_t c = ~0u;
  for (uint64_t i = 0; i < n; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0x82F63B78u & -(c & 1)); }
  return (uint32_t)~c;
}

static void ops(int n, uint64_t *cur, uint64_t *out) {
  uint64_t snap = 0;
  for (int i = 0; i < n; i++) {
    uint64_t kn = below(300), vn = below(1100);
    if (below(3)) { kn = below(20); vn = below(60); }
    uint8_t *k = exact(kn), *v = exact(vn);
    switch (below(14)) {
      case 0: clever_db_begin_write(ctl, cw, wal, 4096); break;
      case 1: case 2: case 3: case 4: clever_db_put(ctl, cw, cache, cb, wal, 4096, k, kn, v, vn); break;
      case 5: clever_db_delete(ctl, cw, cache, cb, wal, 4096, k, kn); break;
      case 6: clever_db_prepare(ctl, cw, wal, 4096); clever_db_publish(ctl, cw); break;
      case 7: if (!below(4)) clever_db_rollback(ctl, cw); break;
      case 8: { uint64_t r = clever_db_begin_read(ctl, cw); if (!CDB_IS_ERROR(r)) snap = r; break; }
      case 9: clever_db_end_read(ctl, cw, snap); break;
      case 10: clever_db_get(ctl, cw, cache, cb, below(3) ? 0 : snap, k, kn); break;
      case 11: clever_db_scan_seek(ctl, cw, cache, cb, cur, 48, below(2) ? 0 : snap, k, kn); break;
      case 12: clever_db_scan_next(ctl, cw, cache, cb, cur, 48, v, vn > 256 ? 0 : vn); break;
      default: clever_db_scan_batch(ctl, cw, cache, cb, cur, 48, v, vn > 256 ? 0 : vn, out, 64); break;
    }
    free(k); free(v);
  }
}

int main(int argc, char **argv) {
  int rounds = argc > 1 ? atoi(argv[1]) : 2000;
  s = (argc > 2 ? strtoull(argv[2], 0, 10) : 1) * 0x9E3779B97F4A7C15ull + 1;
  cw = clever_db_ctl_words(PAGES, PAGES);
  cb = clever_db_cache_bytes(PAGES);
  ctl = calloc(cw, 8); marks = calloc(PAGES, 8);
  cache = malloc(cb); wal = malloc(4096);
  uint64_t *cur = calloc(48, 8), *out = calloc(64, 8);
  /* checksums */
  for (int n = 0; n < 600; n++) { uint8_t *p = exact(n); REQ(clever_db_crc32c(p, n) == crc_ref(p, n)); free(p); }
  REQ(clever_db_crc32c((const uint8_t *)"123456789", 9) == 0xE3069283u);
  /* arguments */
  REQ(clever_db_ctl_words(1ull << 60, 64) == 0);
  REQ(CDB_IS_ERROR(clever_db_mem_open(ctl, cw - 1, cache, cb, PAGES, PAGES)));
  REQ(CDB_IS_ERROR(clever_db_mem_open(ctl, cw, cache, cb - 1, PAGES, PAGES)));
  REQ(CDB_IS_ERROR(clever_db_mem_open(ctl, cw, cache, cb, PAGES, PAGES - 1)));
  REQ(CDB_IS_ERROR(clever_db_get(ctl, 0, cache, 0, 0, cache, 0)));
  REQ(CDB_IS_ERROR(clever_db_begin_write(ctl, 10, wal, 0)));
  /* limits: empty keys and values, the largest ones, the full database */
  REQ(clever_db_mem_open(ctl, cw, cache, cb, PAGES, PAGES) == 0);
  REQ(clever_db_put(ctl, cw, cache, cb, wal, 4096, cache, 0, cache, 0) == CDB_NO_TXN);
  REQ(clever_db_begin_write(ctl, cw, wal, 4096) == 0);
  REQ(clever_db_begin_write(ctl, cw, wal, 4096) == CDB_TXN_OPEN);
  uint8_t *k = exact(257), *v = exact(1001);
  REQ(clever_db_put(ctl, cw, cache, cb, wal, 4096, k, 0, v, 0) == 0);
  REQ(clever_db_put(ctl, cw, cache, cb, wal, 4096, k, 0, v, 1000) == 1);
  REQ(clever_db_put(ctl, cw, cache, cb, wal, 4096, k, 256, v, 744) == 0);
  REQ(clever_db_put(ctl, cw, cache, cb, wal, 4096, k, 257, v, 1) == CDB_TOO_BIG);
  REQ(clever_db_put(ctl, cw, cache, cb, wal, 4096, k, 256, v, 745) == CDB_TOO_BIG);
  REQ((clever_db_get(ctl, cw, cache, cb, 0, k, 0) & 0xFFFF) == 1000);
  REQ((clever_db_get(ctl, cw, cache, cb, 0, k, 256) & 0xFFFF) == 744);
  uint64_t r = 0, n = 2;
  for (uint32_t i = 0; i < 100000; i++) {
    uint8_t key[4] = {1, (uint8_t)(i >> 16), (uint8_t)(i >> 8), (uint8_t)i};
    r = clever_db_put(ctl, cw, cache, cb, wal, 4096, key, 4, v, 900);
    if (r) break;
    n++;
  }
  REQ(r == CDB_FULL);
  REQ(clever_db_count(ctl, cw, 0) == n);
  REQ(clever_db_rollback(ctl, cw) == 0);
  REQ(clever_db_count(ctl, cw, 0) == 0);
  REQ(clever_db_check(ctl, cw, cache, cb, marks, PAGES) == 0);
  /* a big delete after a full database: everything comes back */
  for (int lap = 0; lap < 20; lap++) {
    REQ(clever_db_begin_write(ctl, cw, wal, 4096) == 0);
    for (uint32_t i = 0; i < 600; i++) { uint8_t key[2] = {(uint8_t)(i >> 8), (uint8_t)i}; REQ(clever_db_put(ctl, cw, cache, cb, wal, 4096, key, 2, v, 500) == 0); }
    REQ(clever_db_prepare(ctl, cw, wal, 4096) == 0 && clever_db_publish(ctl, cw) == 0);
    REQ(clever_db_check(ctl, cw, cache, cb, marks, PAGES) == 600);
    REQ(clever_db_begin_write(ctl, cw, wal, 4096) == 0);
    for (uint32_t i = 0; i < 600; i++) { uint8_t key[2] = {(uint8_t)(i >> 8), (uint8_t)i}; REQ(clever_db_delete(ctl, cw, cache, cb, wal, 4096, key, 2) == 1); }
    REQ(clever_db_prepare(ctl, cw, wal, 4096) == 0 && clever_db_publish(ctl, cw) == 0);
    REQ(clever_db_check(ctl, cw, cache, cb, marks, PAGES) == 0);
  }
  /* damaged state */
  for (int round = 0; round < rounds; round++) {
    memset(cache, (int)below(256), cb);
    REQ(clever_db_mem_open(ctl, cw, cache, cb, PAGES, PAGES) == 0);
    ops(60, cur, out);
    int hits = 1 + (int)below(12);
    for (int i = 0; i < hits; i++) {
      switch (below(4)) {
        case 0: ctl[below(cw)] = below(1 << 16); break;
        case 1: ctl[1 + below(140)] = below(4) ? below(600) : rnd() >> 44; break;
        case 2: cache[below(PAGES) % 24 * 4096 + below(4096)] = (uint8_t)rnd(); break;
        default: cache[below(16) * 4096 + below(60)] = (uint8_t)rnd(); cur[below(48)] = below(2) ? below(300) : rnd(); break;
      }
    }
    ops(40, cur, out);
  }
  printf("core fuzz: checksums, limits, a full database, %d damaged states: no access outside the buffers\n", rounds);
  return 0;
}
