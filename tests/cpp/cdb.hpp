// Test harness: a wrapper of the host ABI and an in-memory file system that stands in for
// runtime/clever_io.c (the clever_fs_* symbols), records every change, and can fail.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>
extern "C" {
#include "host.h"
}

typedef std::string S;
typedef std::map<S, S> Model;

#define CHECK(x, ...)                                                        \
  do {                                                                       \
    if (!(x)) {                                                              \
      fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #x);           \
      fprintf(stderr, __VA_ARGS__);                                          \
      fprintf(stderr, "\n");                                                 \
      exit(1);                                                               \
    }                                                                        \
  } while (0)

enum : uint64_t {
  E_NOT_FOUND = 0xFFFFFFFFFFFFFF01ull, E_CORRUPT = 0xFFFFFFFFFFFFFF05ull, E_FULL = 0xFFFFFFFFFFFFFF06ull,
  E_CACHE = 0xFFFFFFFFFFFFFF07ull, E_TOO_BIG = 0xFFFFFFFFFFFFFF08ull, E_NO_TXN = 0xFFFFFFFFFFFFFF09ull,
  E_STALE = 0xFFFFFFFFFFFFFF0Dull, E_IO = 0xFFFFFFFFFFFFFF0Eull,
};
static inline bool isErr(uint64_t r) { return r >= 0xFFFFFFFFFFFFFF00ull; }

// ---- the recording file system ----
struct Op {
  int kind;  // 1 write, 2 truncate, 3 sync
  int file;  // 0 db, 1 wal
  uint64_t off;
  S data;
};
struct Disk {
  S f[2];
  std::vector<Op> ops;
  bool record = false;
  int64_t failAfter = -1;  // device calls that still succeed
  bool alive() {
    if (failAfter < 0) return true;
    if (failAfter == 0) return false;
    failAfter--;
    return true;
  }
  static void put(S &f, uint64_t off, const char *p, size_t n) {
    if (!n) return;
    if (f.size() < off + n) f.resize(off + n, 0);
    memcpy(&f[off], p, n);
  }
  static void apply(const Op &o, S f[2], size_t torn = SIZE_MAX) {
    if (o.kind == 1) put(f[o.file], o.off, o.data.data(), o.data.size() < torn ? o.data.size() : torn);
    if (o.kind == 2) f[o.file].resize(o.off, 0);
  }
};
extern Disk *disk;

#ifdef CDB_HARNESS_MAIN
Disk *disk;
static int fileOf(const uint8_t *p, uint64_t n) { return p[n - 1] == 'b' ? 0 : 1; }
extern "C" {
uint64_t clever_fs_open(uint8_t *, uint8_t *p, uint64_t n, uint64_t mode) {
  CHECK(mode == 3, "mode");
  return 1 + fileOf(p, n);
}
uint64_t clever_fs_close(uint8_t *, uint64_t) { return 0; }
uint64_t clever_fs_size(uint8_t *, uint8_t *p, uint64_t n) { return disk->f[fileOf(p, n)].size(); }
uint64_t clever_fs_read_at(uint8_t *, uint64_t h, uint64_t off, uint8_t *b, uint64_t n) {
  if (!disk->alive()) return ~0ull;
  S &f = disk->f[h - 1];
  if (off >= f.size()) return 0;
  if (n > f.size() - off) n = f.size() - off;
  memcpy(b, f.data() + off, n);
  return n;
}
uint64_t clever_fs_write_at(uint8_t *, uint64_t h, uint64_t off, uint8_t *b, uint64_t n) {
  if (!disk->alive()) return ~0ull;
  if (disk->record) disk->ops.push_back({1, (int)h - 1, off, S((char *)b, n)});
  Disk::put(disk->f[h - 1], off, (char *)b, n);
  return n;
}
uint64_t clever_fs_truncate(uint8_t *, uint64_t h, uint64_t len) {
  if (!disk->alive()) return ~0ull;
  if (disk->record) disk->ops.push_back({2, (int)h - 1, len, S()});
  disk->f[h - 1].resize(len, 0);
  return 0;
}
uint64_t clever_fs_sync(uint8_t *, uint64_t h) {
  if (!disk->alive()) return ~0ull;
  if (disk->record) disk->ops.push_back({3, (int)h - 1, 0, S()});
  return 0;
}
uint64_t clever_fs_sync_dir(uint8_t *, uint8_t *, uint64_t) { return 0; }
}
#endif

// ---- the database ----
struct DB {
  std::vector<uint64_t> ctl, marks;
  std::unique_ptr<uint8_t[]> cache;
  std::vector<uint8_t> wal, io;
  uint64_t maxp, frames, cacheLen;
  uint64_t fsw[3] = {0, 0, 0};
  struct FsAt *fs() { return (struct FsAt *)fsw; }
  DB(uint64_t maxPages, uint64_t fr, size_t walBytes = 4096, size_t ioBytes = 16384)
      : wal(walBytes), io(ioBytes), maxp(maxPages), frames(fr) {
    ctl.resize(cdb_ctl_words(maxp, frames));
    cacheLen = cdb_cache_bytes(frames);
    cache.reset(new uint8_t[cacheLen]);
    memset(cache.get(), 0xAB, cacheLen);
  }
#define CTL ctl.data(), ctl.size()
#define MEM cache.get(), cacheLen
#define WAL wal.data(), wal.size()
#define IOB io.data(), io.size()
#define KEY(k) (const uint8_t *)(k).data(), (k).size()
  uint64_t open(int sync = 2, uint64_t group = 1, uint64_t ckpt = 1 << 20) {
    return cdb_open(CTL, MEM, WAL, IOB, fs(), (const uint8_t *)"t", 1, maxp, frames, sync, group, ckpt);
  }
  uint64_t openMem() { return cdb_mem_open(CTL, MEM, maxp, frames); }
  uint64_t begin() { return cdb_begin_write(CTL, MEM, WAL, fs()); }
  uint64_t put(const S &k, const S &v) { return cdb_put(CTL, MEM, WAL, fs(), KEY(k), KEY(v)); }
  uint64_t del(const S &k) { return cdb_delete(CTL, MEM, WAL, fs(), KEY(k)); }
  uint64_t commit() { return cdb_commit(CTL, MEM, WAL, IOB, fs()); }
  uint64_t abort() { return cdb_rollback(CTL); }
  uint64_t sync() { return cdb_sync(CTL, WAL, fs()); }
  uint64_t checkpoint() { return cdb_checkpoint(CTL, MEM, WAL, IOB, fs()); }
  uint64_t close() { return cdb_close(CTL, MEM, WAL, IOB, fs()); }
  uint64_t beginRead() { return cdb_begin_read(CTL); }
  uint64_t endRead(uint64_t s) { return cdb_end_read(CTL, s); }
  uint64_t count(uint64_t s = 0) { return cdb_count(CTL, s); }
  uint64_t stat(uint64_t i) { return cdb_stat(CTL, i); }
  uint64_t check() {
    marks.resize(maxp);
    return cdb_check(CTL, MEM, WAL, fs(), marks.data(), marks.size());
  }
  // 0 found, else the code
  uint64_t get(const S &k, S &v, uint64_t snap = 0) {
    uint64_t r = cdb_get(CTL, MEM, WAL, fs(), snap, KEY(k));
    if (isErr(r)) return r;
    v.assign((char *)cache.get() + (r >> 16), r & 0xFFFF);
    return 0;
  }
  // all of [lo, hi) (at most `limit`), 0 or an error
  uint64_t scan(const S &lo, const S &hi, uint64_t snap, std::vector<std::pair<S, S>> &out, size_t limit = SIZE_MAX) {
    uint64_t cur[48] = {0};
    out.clear();
    uint64_t r = cdb_scan_seek(CTL, MEM, WAL, fs(), cur, 48, snap, KEY(lo));
    if (r) return r;
    while (out.size() < limit) {
      r = cdb_scan_next(CTL, MEM, WAL, fs(), cur, 48, KEY(hi));
      if (r == E_NOT_FOUND) return 0;
      if (r) return r;
      out.push_back({S((char *)cache.get() + cur[4], cur[5]), S((char *)cache.get() + cur[6], cur[7])});
    }
    return 0;
  }
  // the same through the batch cursor
  uint64_t scanB(const S &lo, const S &hi, uint64_t snap, std::vector<std::pair<S, S>> &out, size_t batch) {
    uint64_t cur[48] = {0};
    std::vector<uint64_t> v(2 * batch);
    out.clear();
    uint64_t r = cdb_scan_seek(CTL, MEM, WAL, fs(), cur, 48, snap, KEY(lo));
    if (r) return r;
    for (;;) {
      r = cdb_scan_batch(CTL, MEM, WAL, fs(), cur, 48, KEY(hi), v.data(), v.size());
      if (r == E_NOT_FOUND) return 0;
      if (isErr(r) || r == 0 || r > batch) return isErr(r) ? r : E_CORRUPT;
      for (uint64_t j = 0; j < r; j++)
        out.push_back({S((char *)cache.get() + (v[2 * j] >> 16), v[2 * j] & 0xFFFF),
                       S((char *)cache.get() + (v[2 * j + 1] >> 16), v[2 * j + 1] & 0xFFFF)});
    }
  }
  // does the whole state equal `m`?
  uint64_t scanAll(const Model &m, uint64_t snap, bool &same) {
    std::vector<std::pair<S, S>> v;
    uint64_t r = scan("", "", snap, v);
    same = false;
    if (r) return r;
    same = v.size() == m.size() && count(snap) == m.size();
    if (same) {
      size_t i = 0;
      for (auto &kv : m) {
        if (v[i].first != kv.first || v[i].second != kv.second) same = false;
        i++;
      }
    }
    return 0;
  }
};

struct Rng {
  uint64_t s;
  explicit Rng(uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 1) {}
  uint64_t next() {
    s ^= s << 13; s ^= s >> 7; s ^= s << 17;
    return s * 0x2545F4914F6CDD1Dull;
  }
  uint64_t below(uint64_t n) { return (next() >> 20) % n; }
};
