// Power-loss torture. A workload of transactions runs on a recording file system; the state
// after every committed transaction is kept. Then crash images are built and opened:
//
//   cut      the log of a finished workload cut at every byte
//   flip     every byte of the log damaged
//   ordered  a crash after every device operation, and inside every write at every byte of
//            small writes and at many of large ones
//   reorder  writes since the last sync of their file applied in any subset, torn at sectors
//   again    a crash inside the recovery of a crash image, then recovery again
//   dbflip   every byte of a checkpointed database file damaged, every length cut
//   fail     the device stops working at every call
//
// After opening, the state must be exactly one the workload committed: at least every
// transaction acknowledged as durable, at most the one that was in flight, the structure
// checked, the file usable (a commit, a close, an open).   crash [SEED] [--quick]
#define CDB_HARNESS_MAIN
#include "cdb.hpp"
#include <algorithm>

struct Ack { size_t ops; size_t txn; };          // after `ops` device operations, `txn` commits were acknowledged
struct Run {
  std::vector<Model> states;                     // states[j]: after j commits
  std::vector<Ack> acks;                         // in order
  std::vector<Ack> durable;                      // acknowledged as durable (sync level full), or checkpointed
  std::vector<uint64_t> walEnd;                  // file end of the log after commit j (in the last generation)
  std::vector<size_t> walGen0;                   // commits before the last checkpoint
  Disk d;
  int sync;
};

static uint64_t seedG;
static bool quick;
static uint64_t nImages, nCuts, nFlips, nOrdered, nTorn, nReorder, nAgain, nDbFlip, nDbCut, nFail, nLeft, nGroup, nRejected;

static const uint64_t MAXP = 512, FR = 512;

static S key(Rng &r) {
  char b[40];
  uint64_t id = r.below(150);
  if (id % 3 == 0) snprintf(b, sizeof b, "user:%08llu", (unsigned long long)id);
  else snprintf(b, sizeof b, "%llu", (unsigned long long)(id * 7919));
  return S(b);
}
static S val(Rng &r, size_t cap) {
  S v(r.below(cap + 1), 0);
  for (auto &c : v) c = (char)r.next();
  return v;
}

// `ckptEvery`: an explicit checkpoint every so many transactions (0 never)
static void workload(Run &run, uint64_t seed, int sync, int txns, int ckptEvery, size_t valCap, uint64_t frames,
                     uint64_t group = 1, bool flushMid = false) {
  Rng r(seed);
  disk = &run.d;
  run.d.record = true;
  run.sync = sync;
  DB db(MAXP, frames, 4096, 16384);
  CHECK(db.open(sync, group, 1 << 20) == 0, "open");
  Model m;
  run.states.push_back(m);
  run.acks.push_back({run.d.ops.size(), 0});
  run.durable.push_back({run.d.ops.size(), 0});
  for (int t = 0; t < txns; t++) {
    if (ckptEvery && t % ckptEvery == ckptEvery - 1) {
      CHECK(db.checkpoint() == 0, "checkpoint");
      run.durable.push_back({run.d.ops.size(), run.states.size() - 1});
    }
    Model w = m;
    CHECK(db.begin() == 0, "begin");
    int n = 1 + r.below(flushMid ? 40 : 6);
    bool changed = false;
    for (int i = 0; i < n; i++) {
      S k = key(r);
      if (r.below(3) == 0) {
        uint64_t x = db.del(k);
        CHECK(x == w.erase(k), "del");
        changed |= x == 1;
      } else {
        S v = val(r, valCap);
        CHECK(!isErr(db.put(k, v)), "put");
        w[k] = v;
        changed = true;
      }
    }
    if (r.below(5) == 0) {
      CHECK(db.abort() == 0, "abort");
      continue;
    }
    CHECK(db.commit() == 0, "commit");
    if (!changed) continue;
    m = w;
    run.states.push_back(m);
    run.acks.push_back({run.d.ops.size(), run.states.size() - 1});
    if (group > 1 && r.below(6) == 0) CHECK(db.sync() == 0, "sync");
    if (sync == 2 && db.stat(42) == 0) run.durable.push_back({run.d.ops.size(), run.states.size() - 1});
    run.walEnd.push_back(db.stat(34) + db.stat(33));
  }
}

// Open the files and require a state j with lo <= j <= hi; answers j, or -1 when the files
// were refused and `mayRefuse`.
static long verify(const S f[2], const Run &run, size_t lo, size_t hi, const char *what, size_t at, bool mayRefuse = false,
                   Disk *outRecording = nullptr, uint64_t frames = FR) {
  nImages++;
  Disk d;
  d.f[0] = f[0];
  d.f[1] = f[1];
  d.record = outRecording != nullptr;
  disk = &d;
  DB db(MAXP, frames, 4096, 16384);
  uint64_t r = db.open(2);
  if (r == E_CORRUPT && mayRefuse) { nRejected++; return -1; }
  CHECK(r == 0, "%s at %zu: open %llx", what, at, (unsigned long long)r);
  if (outRecording) *outRecording = d;
  long found = -1;
  for (size_t j = hi + 1; j-- > lo;) {
    bool same;
    uint64_t s = db.scanAll(run.states[j], 0, same);
    if (s == E_CORRUPT && mayRefuse) { nRejected++; return -1; }
    CHECK(s == 0, "%s at %zu: scan %llx", what, at, (unsigned long long)s);
    if (same) { found = j; break; }
  }
  if (found < 0 && mayRefuse) CHECK(false, "%s at %zu: WRONG DATA accepted", what, at);
  CHECK(found >= 0, "%s at %zu: state is none of %zu..%zu (count %llu)", what, at, lo, hi, (unsigned long long)db.count());
  if (frames >= MAXP) {
    uint64_t c = db.check();
    if (c == E_CORRUPT && mayRefuse) { nRejected++; return -1; }
    CHECK(c == run.states[found].size(), "%s at %zu: structure %llx", what, at, (unsigned long long)c);
  }
  // still usable
  if ((nImages & 7) == 0 && !mayRefuse) {
    Model m = run.states[found];
    CHECK(db.begin() == 0 && db.put("after", "crash") == 0 && db.commit() == 0, "commit after recovery");
    m["after"] = "crash";
    CHECK(db.close() == 0, "close after recovery");
    DB db2(MAXP, FR, 4096, 16384);
    CHECK(db2.open(2) == 0, "open again");
    bool same;
    CHECK(db2.scanAll(m, 0, same) == 0 && same, "%s at %zu: state after a commit", what, at);
    CHECK(db2.check() == m.size(), "structure after a commit");
  }
  return found;
}

static size_t ackedAt(const std::vector<Ack> &a, size_t ops) {
  size_t j = 0;
  for (auto &x : a) if (x.ops <= ops) j = std::max(j, x.txn);
  return j;
}

static void cutsAndFlips(uint64_t seed) {
  // no checkpoint: every commit is in the log
  Run run;
  workload(run, seed, 2, quick ? 12 : 40, 0, 60, FR);
  S f[2] = {run.d.f[0], run.d.f[1]};
  uint64_t end = run.walEnd.back();
  for (size_t cut = 0; cut <= f[1].size(); cut++) {
    S g[2] = {f[0], f[1].substr(0, cut)};
    size_t j = 0;
    for (size_t k = 0; k < run.walEnd.size(); k++) if (run.walEnd[k] <= cut) j = k + 1;
    verify(g, run, j, j, "cut", cut);
    nCuts++;
  }
  for (size_t b = 0; b < f[1].size(); b++) {
    S g[2] = {f[0], f[1]};
    g[1][b] ^= (char)(1 + (b * 37 + seed) % 255);
    size_t j = run.states.size() - 1;
    if (b >= 32) {
      j = 0;
      for (size_t k = 0; k < run.walEnd.size(); k++) if (run.walEnd[k] <= b) j = k + 1;
    }
    verify(g, run, j, j, "flip", b);
    nFlips++;
  }
  (void)end;
}

// images of the history: operations [0, k) and the first `torn` bytes of operation k
static void ordered(const Run &run, const char *name) {
  S f[2];
  for (size_t k = 0; k <= run.d.ops.size(); k++) {
    // acknowledged before operation k ran
    size_t lo = ackedAt(run.acks, k), hi = std::min(lo + 1, run.states.size() - 1);
    long j = verify(f, run, lo, hi, name, k);
    (void)j;
    nOrdered++;
    if (k == run.d.ops.size()) break;
    const Op &o = run.d.ops[k];
    if (o.kind == 1) {
      size_t n = o.data.size(), step = n <= 600 ? 1 : n / 64 + 13;
      if (quick) step = n <= 600 ? 5 : n / 8 + 13;
      for (size_t t = 1; t < n; t += step) {
        S g[2] = {f[0], f[1]};
        Disk::apply(o, g, t);
        verify(g, run, lo, hi, name, k);
        nTorn++;
      }
    }
    Disk::apply(o, f);
  }
}

// crash after operation k, the unsynced writes applied in a random subset, each torn at a
// random 512-byte sector set
static void reorder(const Run &run, uint64_t seed, int rounds, const char *name) {
  Rng r(seed);
  for (int round = 0; round < rounds; round++) {
    size_t k = r.below(run.d.ops.size() + 1);
    size_t lastSync[2] = {0, 0};
    for (size_t i = 0; i < k; i++) if (run.d.ops[i].kind == 3) lastSync[run.d.ops[i].file] = i + 1;
    S f[2];
    int mode = r.below(4);
    for (size_t i = 0; i < k; i++) {
      const Op &o = run.d.ops[i];
      if (o.kind == 3) continue;
      if (i < lastSync[o.file]) { Disk::apply(o, f); continue; }
      if (mode == 0 ? r.below(2) : mode == 1 ? r.below(8) == 0 : mode == 2 ? r.below(8) != 0 : true) {
        if (o.kind == 1 && o.data.size() > 512 && r.below(2)) {
          // some sectors only
          for (size_t s = 0; s < o.data.size(); s += 512) {
            if (r.below(2)) Disk::put(f[o.file], o.off + s, o.data.data() + s, std::min<size_t>(512, o.data.size() - s));
          }
        } else {
          Disk::apply(o, f);
        }
      }
    }
    // only what was acknowledged as durable must survive; a checkpoint still in flight may
    // already have published every commit, so anything up to the acknowledged ones + 1 is legal
    size_t lo = ackedAt(run.durable, k);
    size_t hi = std::min(ackedAt(run.acks, k) + 1, run.states.size() - 1);
    verify(f, run, lo, hi, name, round);
    nReorder++;
  }
}

// a crash inside recovery
static void again(const Run &run, uint64_t seed, int rounds, const char *name) {
  Rng r(seed);
  for (int round = 0; round < rounds; round++) {
    size_t k = r.below(run.d.ops.size() + 1);
    S f[2];
    for (size_t i = 0; i < k; i++) Disk::apply(run.d.ops[i], f);
    size_t lo = ackedAt(run.acks, k), hi = std::min(lo + 1, run.states.size() - 1);
    Disk rec;
    long j = verify(f, run, lo, hi, name, k, false, &rec);
    // recovery's own operations cut at each, with a torn write
    S g[2] = {f[0], f[1]};
    for (size_t i = 0; i <= rec.ops.size(); i++) {
      verify(g, run, j, j, name, i);
      nAgain++;
      if (i == rec.ops.size()) break;
      const Op &o = rec.ops[i];
      if (o.kind == 1) {
        S h[2] = {g[0], g[1]};
        Disk::apply(o, h, 1 + r.below(o.data.size()));
        verify(h, run, j, j, name, i);
        nAgain++;
      }
      Disk::apply(o, g);
    }
  }
}

static void dbFlips(uint64_t seed) {
  Run run;
  workload(run, seed, 2, quick ? 8 : 30, 7, 300, FR);
  // a clean close: everything in the database file
  {
    disk = &run.d;
    DB db(MAXP, FR, 4096, 16384);
    CHECK(db.open(2) == 0 && db.close() == 0, "close");
  }
  S f[2] = {run.d.f[0], run.d.f[1]};
  size_t last = run.states.size() - 1;
  verify(f, run, last, last, "closed", 0);
  size_t step = quick ? 17 : 1;
  for (size_t b = 0; b < f[0].size(); b += step) {
    S g[2] = {f[0], f[1]};
    g[0][b] ^= (char)(1 + (b * 101 + seed) % 255);
    verify(g, run, last, last, "dbflip", b, true);
    nDbFlip++;
  }
  for (size_t n = 0; n < f[0].size(); n += quick ? 293 : 61) {
    S g[2] = {f[0].substr(0, n), f[1]};
    verify(g, run, last, last, "dbcut", n, true);
    nDbCut++;
  }
}

// the device fails from call k on: no call may report a commit that is not there, and the
// files must open to a committed state
static void failures(uint64_t seed) {
  for (int k = 0; k < (quick ? 60 : 400); k++) {
    Rng r(seed);
    Disk d;
    disk = &d;
    d.failAfter = k;
    Run run;
    Model m;
    run.states.push_back(m);
    {
      DB db(MAXP, 64, 4096, 8192);
      uint64_t o = db.open(2, 1, 65536);
      if (o == 0) {
        for (int t = 0; t < 60; t++) {
          if (t % 9 == 8) db.checkpoint();
          if (db.begin() != 0) break;
          Model w = m;
          bool bad = false;
          for (int i = 0; i < 4 && !bad; i++) {
            S key1 = key(r), v = val(r, 200);
            uint64_t x = db.put(key1, v);
            if (isErr(x)) bad = true; else w[key1] = v;
          }
          if (bad) { db.abort(); break; }
          uint64_t c = db.commit();
          if (c == 0) { m = w; run.states.push_back(m); } else {
            run.states.push_back(w);   // in flight: may be there after a reopen
            // in memory it is rolled back, reads go on
            break;
          }
        }
      }
    }
    d.failAfter = -1;
    S f[2] = {d.f[0], d.f[1]};
    size_t hi = run.states.size() - 1;
    size_t acked = 0;
    for (size_t j = 0; j < run.states.size(); j++) if (run.states[j] == m) acked = j;
    verify(f, run, acked, hi, "fail", k);
    nFail++;
  }
}

// An aborted transaction larger than the log buffer leaves its records in the file. Committed
// records of the same sizes then overwrite them, so that the left-overs continue the new ones
// byte for byte, with the right sequence numbers: only the crc chain tells them apart.
static void leftovers(uint64_t seed) {
  Rng r(seed);
  for (int round = 0; round < (quick ? 4 : 40); round++) {
    Disk d;
    disk = &d;
    Run run;
    Model m;
    run.states.push_back(m);
    DB db(MAXP, FR, 4096, 16384);
    CHECK(db.open(1) == 0, "open");
    size_t vl = 10;  // records of 40 bytes, the size of COMMIT
    int nth = 0;
    for (int t = 0; t < 25; t++) {
      CHECK(db.begin() == 0, "begin");
      if (t % 5 == 1) {
        for (int i = 0; i < 150; i++) {
          char k[16];
          snprintf(k, sizeof k, "%010d", nth++ % 200);
          CHECK(!isErr(db.put(k, S(vl, 'x'))), "put");
        }
        CHECK(db.abort() == 0, "abort");
        continue;
      }
      Model w = m;
      int n = 1 + r.below(2);
      for (int i = 0; i < n; i++) {
        char k[16];
        snprintf(k, sizeof k, "%010d", nth++ % 200);
        CHECK(!isErr(db.put(k, S(vl, 'y'))), "put");
        w[k] = S(vl, 'y');
      }
      CHECK(db.commit() == 0, "commit");
      m = w;
      run.states.push_back(m);
      S f[2] = {d.f[0], d.f[1]};
      size_t j = run.states.size() - 1;
      verify(f, run, j, j, "leftover", t);
      disk = &d;
      nLeft++;
    }
  }
}

// group commit: up to group - 1 acknowledged commits may be lost, never the order
static void groups(uint64_t seed) {
  Run run;
  workload(run, seed, 2, 30, 0, 60, FR, 4);
  size_t n = run.states.size() - 1;
  reorder(run, seed + 1, quick ? 60 : 600, "group");
  nGroup += quick ? 60 : 600;
  (void)n;
}

int main(int argc, char **argv) {
  seedG = argc > 1 ? strtoull(argv[1], 0, 10) : 1;
  for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--quick")) quick = true;
  uint64_t s = seedG * 1000;
  cutsAndFlips(s + 1);
  if (!quick) cutsAndFlips(s + 2);
  { Run run; workload(run, s + 3, 2, quick ? 10 : 40, 6, 80, FR); ordered(run, "ordered full"); again(run, s, quick ? 5 : 60, "again"); reorder(run, s, quick ? 100 : 2000, "reorder full"); }
  { Run run; workload(run, s + 4, 1, quick ? 10 : 40, 9, 300, 64); ordered(run, "ordered normal"); reorder(run, s, quick ? 100 : 2000, "reorder normal"); }
  // transactions larger than the log buffer: records reach the file before their commit
  { Run run; workload(run, s + 5, 2, quick ? 6 : 20, 5, 500, 64, 1, true); ordered(run, "ordered mid-flush"); again(run, s + 1, quick ? 4 : 30, "again mid-flush"); reorder(run, s, quick ? 100 : 1000, "reorder mid-flush"); }
  groups(s + 6);
  dbFlips(s + 7);
  failures(s + 8);
  leftovers(s + 9);
  printf("crash: %llu images opened: %llu log cuts (every byte), %llu log byte flips (every byte), %llu crash points in order "
         "(%llu torn writes), %llu reordered, %llu inside recovery, %llu database byte flips, %llu database cuts, "
         "%llu device failures, %llu after aborted left-overs\n",
         (unsigned long long)nImages, (unsigned long long)nCuts, (unsigned long long)nFlips, (unsigned long long)nOrdered + nTorn,
         (unsigned long long)nTorn, (unsigned long long)nReorder, (unsigned long long)nAgain, (unsigned long long)nDbFlip,
         (unsigned long long)nDbCut, (unsigned long long)nFail, (unsigned long long)nLeft);
  printf("crash: 0 committed transactions lost, 0 uncommitted leaked, 0 structure violations, %llu damaged files refused "
         "(E_CORRUPT), 0 wrong answers\n", (unsigned long long)nRejected);
}
