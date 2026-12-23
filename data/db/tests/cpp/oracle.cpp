// Differential oracle: random operations against std::map, every answer compared.
//   oracle OPS SEED
#define CDB_HARNESS_MAIN
#include "cdb.hpp"
#include <algorithm>

struct Cfg { const char *name; bool mem; uint64_t maxp, frames; int sync; int keys; int maxKey, maxVal; bool append = false; };

static uint64_t counter;
static S rkey(Rng &r, const Cfg &c) {
  if (c.append && r.below(10)) {  // mostly keys near the moving end
    uint64_t id = r.below(3) ? ++counter : counter - std::min<uint64_t>(counter, r.below(60));
    char b[32];
    snprintf(b, sizeof b, "%016llu", (unsigned long long)id);
    return S(b);
  }
  uint64_t id = r.below(c.keys);
  switch (r.below(4)) {
    case 0: { char b[32]; snprintf(b, sizeof b, "%016llu", (unsigned long long)id); return S(b); }
    case 1: {  // long shared prefixes, zero bytes, lengths 0..maxKey
      Rng q(id + 7);
      S k(q.below(3) == 0 ? 0 : q.below(c.maxKey - 8), 'p');
      for (int i = 0; i < 4; i++) k.push_back((char)(q.below(3) ? q.below(2) : 255));
      if (q.below(4) == 0) k.resize(q.below(k.size() + 1));
      return k;
    }
    case 2: { Rng q(id); S k; for (int i = 0; i < 8; i++) k.push_back((char)q.next()); return k; }
    default: { Rng q(id); S k(1 + q.below(c.maxKey), 0); for (auto &x : k) x = (char)(q.below(4)); return k; }
  }
}
static S rval(Rng &r, const Cfg &c, size_t klen) {
  size_t cap = std::min<size_t>(1000 - klen, c.maxVal);
  size_t n = r.below(3) == 0 ? cap - r.below(std::min<size_t>(cap, 8) + 1) : r.below(cap + 1);
  S v(n, 0);
  uint64_t x = r.next();
  for (size_t i = 0; i < n; i++) v[i] = (char)(x >> (i % 8 * 8)) ^ (char)i;
  return v;
}

static uint64_t ops, nGets, nPuts, dels, scans, aborts, ckpts, reopens, snaps, commits, rows, checks;

static void compareScan(DB &db, const Model &m, const S &lo, const S &hi, uint64_t snap, size_t limit) {
  std::vector<std::pair<S, S>> v;
  uint64_t r = db.scan(lo, hi, snap, v, limit);
  CHECK(r == 0, "scan %llx", (unsigned long long)r);
  auto it = m.lower_bound(lo);
  size_t i = 0;
  for (; it != m.end() && (hi.empty() || it->first < hi) && i < limit; ++it, ++i) {
    CHECK(i < v.size(), "scan too short at %zu", i);
    CHECK(v[i].first == it->first && v[i].second == it->second, "scan row %zu", i);
  }
  CHECK(i == v.size(), "scan too long: %zu vs %zu", v.size(), i);
  if (limit > 1000 || i % 4 == 0) {  // the batch cursor gives the same rows
    std::vector<std::pair<S, S>> b;
    r = db.scanB(lo, hi, snap, b, 1 + i % 40);
    CHECK(r == 0, "batch scan %llx", (unsigned long long)r);
    CHECK(b.size() >= v.size() && std::equal(v.begin(), v.end(), b.begin()), "batch scan rows");
    if (limit > 1000) CHECK(b.size() == v.size(), "batch scan length");
  }
  rows += i;
}

static void run(const Cfg &c, uint64_t nops, uint64_t seed) {
  Rng r(seed);
  Disk d;
  disk = &d;
  auto db = std::make_unique<DB>(c.maxp, c.frames);
  CHECK((c.mem ? db->openMem() : db->open(c.sync, 1 + seed % 3, 65536)) == 0, "open");
  Model base, work;           // committed, open transaction
  bool txn = false;
  struct Snap { uint64_t id; Model m; };
  std::vector<Snap> ss;
  uint64_t done = 0;
  while (done < nops) {
    done++;
    ops++;
    // growing and shrinking phases
    bool shrink = (done / (nops / 6 + 1)) % 2 == 1;
    const Model &cur = txn ? work : base;
    uint64_t p = r.below(1000);
    if (p < 420) {
      if (!txn) { CHECK(db->begin() == 0, "begin"); txn = true; work = base; }
      S k = rkey(r, c);
      if (r.below(100) < (shrink ? 70 : 20)) {
        if (shrink && !work.empty() && r.below(2)) {
          auto it = work.lower_bound(k);
          if (it == work.end()) it = work.begin();
          k = it->first;
        }
        uint64_t x = db->del(k);
        CHECK(x == work.erase(k), "delete %llx", (unsigned long long)x);
        dels++;
      } else {
        S v = rval(r, c, k.size());
        uint64_t x = db->put(k, v);
        CHECK(x == work.count(k), "put %llx", (unsigned long long)x);
        work[k] = v;
        nPuts++;
      }
    } else if (p < 700) {
      S k = rkey(r, c), v;
      uint64_t x = db->get(k, v);
      auto it = cur.find(k);
      CHECK((x == 0) == (it != cur.end()) && (x == 0 || x == E_NOT_FOUND), "get %llx", (unsigned long long)x);
      if (x == 0) CHECK(v == it->second, "value");
      nGets++;
    } else if (p < 780) {
      S lo = r.below(8) ? rkey(r, c) : S(), hi = r.below(8) ? rkey(r, c) : S();
      if (!hi.empty() && hi < lo) std::swap(lo, hi);
      compareScan(*db, cur, lo, hi, 0, r.below(4) ? 200 : 100000);
      scans++;
    } else if (p < 880) {
      if (txn && (!c.append || r.below(60) == 0)) {  // append runs: long transactions
        if (r.below(4) == 0) { CHECK(db->abort() == 0, "abort"); aborts++; }
        else { uint64_t x = db->commit(); CHECK(x == 0, "commit %llx", (unsigned long long)x); base = work; commits++; }
        txn = false;
      }
    } else if (p < 920) {
      if (ss.size() < 8) {
        uint64_t id = db->beginRead();
        CHECK(!isErr(id), "snapshot");
        ss.push_back({id, base});
        snaps++;
      }
    } else if (p < 960) {
      if (!ss.empty()) {
        size_t i = r.below(ss.size());
        if (r.below(2)) compareScan(*db, ss[i].m, rkey(r, c), S(), ss[i].id, 100);
        S k = rkey(r, c), v;
        uint64_t x = db->get(k, v, ss[i].id);
        auto it = ss[i].m.find(k);
        CHECK((x == 0) == (it != ss[i].m.end()), "snapshot get");
        if (x == 0) CHECK(v == it->second, "snapshot value");
        if (r.below(2)) {
          CHECK(db->endRead(ss[i].id) == 0, "end");
          ss.erase(ss.begin() + i);
        }
      }
    } else if (p < 970) {
      if (!txn) { CHECK(db->checkpoint() == 0, "checkpoint"); ckpts++; }
    } else if (p < 973) {
      if (!c.mem) {  // close (or just drop the handle, as a crashed process) and open again
        bool clean = r.below(2);
        if (clean && txn) { txn = false; aborts++; }
        if (clean) CHECK(db->close() == 0, "close");
        else txn = false;
        ss.clear();
        db = std::make_unique<DB>(c.maxp, c.frames);
        uint64_t x = db->open(c.sync, 1 + seed % 3, 65536);
        CHECK(x == 0, "reopen %llx", (unsigned long long)x);
        reopens++;
        compareScan(*db, base, S(), S(), 0, SIZE_MAX);
      }
    } else if (p < 985) {
      CHECK(db->count(0) == cur.size(), "count");
      if (c.frames >= c.maxp) {
        uint64_t x = db->check();
        CHECK(x == base.size(), "check %llx", (unsigned long long)x);
        checks++;
      }
    }
  }
  if (txn) { CHECK(db->commit() == 0, "commit"); base = work; }
  for (auto &s : ss) { compareScan(*db, s.m, S(), S(), s.id, SIZE_MAX); db->endRead(s.id); }
  compareScan(*db, base, S(), S(), 0, SIZE_MAX);
  if (!c.mem) {
    CHECK(db->close() == 0, "close");
    DB big(c.maxp, c.maxp);
    CHECK(big.open() == 0, "open big");
    compareScan(big, base, S(), S(), 0, SIZE_MAX);
    uint64_t x = big.check();
    CHECK(x == base.size(), "final check %llx", (unsigned long long)x);
    checks++;
  } else {
    uint64_t x = db->check();
    CHECK(x == base.size(), "final check %llx", (unsigned long long)x);
    checks++;
  }
  printf("   %-28s %7llu ops, %6zu records at the end, height %llu, %llu evictions\n", c.name, (unsigned long long)nops,
         base.size(), (unsigned long long)db->stat(6), (unsigned long long)db->stat(48));
}

// Small trees of a few leaves in long transactions: appends, removals at the front that merge
// into the rightmost leaf, insertions in the middle that reuse the freed pages.
static void smallTrees(uint64_t txns, uint64_t seed) {
  Rng r(seed);
  DB db(512, 512);
  CHECK(db.openMem() == 0, "open");
  Model m;
  uint64_t top = 1000000, n = 0;
  for (uint64_t t = 0; t < txns; t++) {
    CHECK(db.begin() == 0, "begin");
    Model w = m;
    for (int i = 0; i < 60; i++) {
      char b[32];
      uint64_t p = r.below(10);
      n++;
      if (p < 4 || w.size() < 6) {
        snprintf(b, sizeof b, "%012llu", (unsigned long long)(top += 1 + r.below(50)));
        S v(250 + r.below(100), (char)i);
        CHECK(db.put(b, v) == 0, "append");
        w[b] = v;
      } else if (p < 7 || w.size() > 40) {
        auto it = w.begin();
        std::advance(it, r.below(std::min<size_t>(w.size(), 8)));
        S k = it->first;
        CHECK(db.del(k) == 1, "remove");
        w.erase(it);
      } else {
        auto it = w.begin();
        std::advance(it, r.below(w.size()));
        S k = it->first + "m", v(200 + r.below(150), (char)i);
        CHECK(db.put(k, v) == w.count(k), "insert");
        w[k] = v;
      }
      bool same;
      CHECK(db.scanAll(w, 0, same) == 0 && same, "small tree, transaction %llu", (unsigned long long)t);
    }
    if (r.below(4) == 0) { CHECK(db.abort() == 0, "abort"); }
    else { CHECK(db.commit() == 0, "commit"); m = w; }
    CHECK(db.check() == m.size(), "check");
  }
  ops += n;
  printf("   %-28s %7llu ops, the whole tree compared after each\n", "small trees", (unsigned long long)n);
}

// Height 3 with few records: long keys that share a prefix (so separators are long too),
// changes near the right edge and reuse of pages freed in the same transaction.
static void rightEdge(uint64_t txns, uint64_t seed) {
  Rng r(seed);
  DB db(2048, 2048);
  CHECK(db.openMem() == 0, "open");
  Model m;
  uint64_t top = 1000000, n = 0;
  auto mk = [](uint64_t x) { char b[32]; snprintf(b, sizeof b, "%012llu", (unsigned long long)x); return S(200, 'k') + b; };
  for (uint64_t t = 0; t < txns; t++) {
    CHECK(db.begin() == 0, "begin");
    Model w = m;
    int len = 1 + r.below(14);
    for (int i = 0; i < len; i++) {
      uint64_t p = r.below(100);
      n++;
      if (w.size() < 70 || (p < 45 && w.size() < 160)) {
        S k = mk(top += 2 + r.below(50)), v(r.below(3) ? 400 + r.below(380) : r.below(100), (char)i);
        CHECK(db.put(k, v) == 0, "append");
        w[k] = v;
      } else if (p < 85) {
        auto it = w.end();
        std::advance(it, -1 - (long)r.below(12));
        S k = it->first;
        CHECK(db.del(k) == 1, "remove");
        w.erase(it);
      } else {
        auto it = w.begin();
        std::advance(it, r.below(w.size()));
        S k = it->first, v(r.below(2) ? it->second.size() : r.below(780), (char)(i + 100));
        CHECK(db.put(k, v) == 1, "replace");
        w[k] = v;
      }
    }
    bool same;
    CHECK(db.scanAll(w, 0, same) == 0 && same, "right edge, transaction %llu", (unsigned long long)t);
    if (r.below(4) == 0) { CHECK(db.abort() == 0, "abort"); }
    else { CHECK(db.commit() == 0, "commit"); m = w; }
    CHECK(db.check() == m.size(), "check");
  }
  ops += n;
  printf("   %-28s %7llu ops, height %llu, the whole tree compared after each transaction\n", "right edge", (unsigned long long)n, (unsigned long long)db.stat(6));
}

// Many cursors open at once, stepped by row or by batch in between changes, lookups that evict
// their pages (64 frames), checkpoints and the end of their snapshots: every record compared, a
// cursor over a changed tree refused, one over an ended snapshot too.
static void cursors(uint64_t steps, uint64_t seed, bool mem) {
  struct C { uint64_t w[48]; uint64_t snap; Model m; S at, hi; uint64_t seq; bool done, ended; };
  Rng r(seed);
  Disk d;
  disk = &d;
  DB db(8192, mem ? 8192 : 64);
  CHECK((mem ? db.openMem() : db.open(1, 1, 65536)) == 0, "open");
  Model base, work;
  bool txn = false;
  uint64_t seq = 0, stepped = 0, refused = 0, n = 0;
  std::vector<C> cs;
  auto key = [&] { char b[32]; snprintf(b, sizeof b, "%08llu", (unsigned long long)r.below(6000)); return S(b); };
  for (uint64_t t = 0; t < steps; t++, n++) {
    uint64_t p = r.below(100);
    if (p < 12) {
      if (!txn) { CHECK(db.begin() == 0, "begin"); txn = true; work = base; seq++; }
      for (int i = 0, k = 1 + r.below(t < 60 ? 400 : 20); i < k; i++) {
        S a = key(), v(r.below(200), (char)t);
        if (r.below(3) == 0) {  // removing nothing changes nothing: cursors go on
          size_t had = work.erase(a);
          CHECK(db.del(a) == had, "del");
          seq += had;
        } else { CHECK(db.put(a, v) == work.count(a), "put"); work[a] = v; seq++; }
      }
    } else if (p < 16) {
      if (txn) {
        if (r.below(3)) { CHECK(db.commit() == 0, "commit"); base = work; }
        else { CHECK(db.abort() == 0, "abort"); seq++; }
        txn = false;
      }
    } else if (p < 17) {
      if (!txn) CHECK(db.checkpoint() == 0, "checkpoint");
    } else if (p < 25) {
      for (int i = 0, k = r.below(80); i < k; i++) {  // evicts
        const Model &m = txn ? work : base;
        S a = key(), v;
        uint64_t x = db.get(a, v);
        CHECK((x == 0) == (m.count(a) == 1) && (x != 0 || v == m.at(a)), "get");
      }
    } else if (p < 35 && cs.size() < 8) {
      C c{};
      c.snap = r.below(4) ? db.beginRead() : 0;
      CHECK(!isErr(c.snap), "snapshot");
      c.m = c.snap || !txn ? base : work;
      c.at = r.below(3) ? key() : S();
      c.hi = r.below(3) ? S() : key();
      c.seq = seq;
      CHECK(cdb_scan_seek(db.ctl.data(), db.ctl.size(), db.cache.get(), db.cacheLen, db.wal.data(), db.wal.size(), db.fs(), c.w, 48, c.snap, KEY(c.at)) == 0, "seek");
      cs.push_back(c);
    } else if (p < 39 && !cs.empty()) {
      size_t i = r.below(cs.size());
      if (cs[i].snap && !cs[i].ended) { CHECK(db.endRead(cs[i].snap) == 0, "end"); cs[i].ended = true; }
      else cs.erase(cs.begin() + i);
    } else if (!cs.empty()) {
      C &c = cs[r.below(cs.size())];
      // the slot of an ended snapshot may be another one's by now
      if (c.ended) for (auto &d : cs) if (&d != &c && !d.ended && d.snap == c.snap) goto next;
      for (int i = 0, k = 1 + r.below(60); i < k; i++) {
        uint64_t v[2 * 40], x;
        bool batch = r.below(4) == 0;
        if (batch) x = cdb_scan_batch(db.ctl.data(), db.ctl.size(), db.cache.get(), db.cacheLen, db.wal.data(), db.wal.size(), db.fs(), c.w, 48, KEY(c.hi), v, 2 * (1 + r.below(40)));
        else {
          x = cdb_scan_next(db.ctl.data(), db.ctl.size(), db.cache.get(), db.cacheLen, db.wal.data(), db.wal.size(), db.fs(), c.w, 48, KEY(c.hi));
          v[0] = c.w[4] << 16 | c.w[5];
          v[1] = c.w[6] << 16 | c.w[7];
          if (x == 0) x = 1;
        }
        if (c.ended) { CHECK(x == 0xFFFFFFFFFFFFFF0Cull, "ended snapshot: %llx", (unsigned long long)x); refused++; break; }
        if (!c.snap && c.seq != seq) { CHECK(x == 0xFFFFFFFFFFFFFF0Dull, "changed tree: %llx", (unsigned long long)x); refused++; break; }
        auto it = c.done ? c.m.end() : c.m.lower_bound(c.at);
        if (it == c.m.end() || (!c.hi.empty() && it->first >= c.hi)) {
          CHECK(x == E_NOT_FOUND, "cursor past the end: %llx", (unsigned long long)x);
          c.done = true;
          break;
        }
        CHECK(!isErr(x) && x > 0, "cursor: %llx", (unsigned long long)x);
        for (uint64_t j = 0; j < x; j++, ++it) {
          CHECK(it != c.m.end() && (c.hi.empty() || it->first < c.hi), "cursor too long");
          CHECK(S((char *)db.cache.get() + (v[2 * j] >> 16), v[2 * j] & 0xFFFF) == it->first &&
                S((char *)db.cache.get() + (v[2 * j + 1] >> 16), v[2 * j + 1] & 0xFFFF) == it->second, "cursor row");
          c.at = it->first + S(1, 0);
          stepped++;
        }
      }
    }
  next:;
  }
  ops += n;
  printf("   %-28s %7llu ops, %llu rows, %llu refusals, %llu evictions\n", mem ? "open cursors, memory" : "open cursors, 64 frames",
         (unsigned long long)n, (unsigned long long)stepped, (unsigned long long)refused, (unsigned long long)db.stat(48));
}

int main(int argc, char **argv) {
  uint64_t n = argc > 1 ? strtoull(argv[1], 0, 10) : 60000, seed = argc > 2 ? strtoull(argv[2], 0, 10) : 1;
  Cfg cfgs[] = {
      {"memory, mixed sizes", true, 8192, 8192, 0, 3000, 256, 1000},
      {"memory, small records", true, 8192, 8192, 0, 20000, 24, 20},
      {"disk, large cache", false, 8192, 8192, 2, 3000, 256, 700},
      {"disk, 64-frame cache", false, 8192, 64, 1, 4000, 128, 400},
      {"disk, 64 frames, long keys", false, 8192, 64, 0, 2000, 256, 60},
      {"disk, 96 frames, large", false, 8192, 96, 1, 2500, 64, 1000},
      {"memory, append and trim", true, 8192, 8192, 0, 100, 24, 200, true},
      {"disk, append and trim", false, 8192, 128, 1, 100, 24, 400, true},
  };
  for (auto &c : cfgs) run(c, n / 8 + 1, seed);
  smallTrees(n / 600 + 10, seed);
  rightEdge(n / 10 + 10, seed);
  cursors(n / 4 + 2000, seed, true);
  cursors(n / 4 + 2000, seed + 1, false);
  printf("oracle: %llu operations (%llu get, %llu put, %llu delete, %llu scans of %llu rows, %llu commits, %llu aborts, "
         "%llu snapshots, %llu checkpoints, %llu reopens, %llu structure checks): all equal\n",
         (unsigned long long)ops, (unsigned long long)nGets, (unsigned long long)nPuts, (unsigned long long)dels,
         (unsigned long long)scans, (unsigned long long)rows, (unsigned long long)commits, (unsigned long long)aborts,
         (unsigned long long)snaps, (unsigned long long)ckpts, (unsigned long long)reopens, (unsigned long long)checks);
}
