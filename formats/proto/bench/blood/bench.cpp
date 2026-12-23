// C++ protobuf on the workloads of bench.c, with its command line and checksums.
//   decode         a new message on an arena whose first block is kept, every time
//   decode-fresh   a new message on the heap, freed every time
//   decode-reuse   one message object, parsed into again and again
//   encode, encode-fresh, roundtrip, parse, verify   as bench.c (roundtrip and parse: arena)
#include <google/protobuf/arena.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include "logs.pb.h"
typedef uint64_t u64;
using bench::logs::LogBatch;
static const u64 FNV = 0xcbf29ce484222325;
static inline u64 mix(u64 h, u64 v) { u64 x = h ^ v; return ((x << 13 | x >> 51) * 0x9e3779b97f4a7c15) ^ (x >> 7); }
static inline u64 mixs(u64 h, const std::string &s, bool full) {
  u64 n = s.size(); const uint8_t *p = (const uint8_t *)s.data(); h = mix(h, n);
  if (full) for (u64 i = 0; i < n; i++) h = mix(h, p[i]);
  else if (n) { h = mix(h, p[0]); h = mix(h, p[n >> 1]); h = mix(h, p[n - 1]); }
  return h;
}
static u64 dbits(double d) { u64 w; memcpy(&w, &d, 8); return w; }
static u64 fold(const LogBatch &b, bool full) {
  u64 h = mixs(mix(FNV, b.batch_id()), b.collector(), full); h = mix(h, b.records_size());
  for (const auto &r : b.records()) {
    h = mix(h, r.seq_id()); h = mix(h, r.timestamp_ns()); h = mix(h, (u64)r.clock_delta_ns()); h = mix(h, r.trace_id_hi()); h = mix(h, r.trace_id_lo());
    h = mix(h, r.flags()); h = mix(h, (uint32_t)r.severity()); h = mix(h, (uint32_t)r.status_code()); h = mix(h, r.sampled());
    h = mixs(h, r.logger(), full); h = mixs(h, r.message(), full); h = mixs(h, r.payload(), full);
    h = mix(h, r.buckets_size()); for (int32_t v : r.buckets()) h = mix(h, (uint32_t)v);
    h = mix(h, r.metrics_size()); for (double v : r.metrics()) h = mix(h, dbits(v));
    if (r.has_source()) { const auto &s = r.source(); h = mix(h, 1); h = mixs(h, s.service(), full); h = mixs(h, s.host(), full); h = mix(h, (uint32_t)s.pid()); h = mix(h, s.port()); h = mixs(h, s.region(), full); }
    else h = mix(h, 0);
    h = mix(h, r.attrs_size());
    for (const auto &a : r.attrs()) { h = mixs(h, a.key(), full); h = mixs(h, a.value(), full); h = mix(h, (u64)a.num_value()); h = mix(h, a.is_sensitive()); }
    h = mix(h, r.tags_size()); for (const auto &t : r.tags()) h = mixs(h, t, full);
  }
  return h;
}
static u64 foldwire(const uint8_t *p, u64 n) { u64 h = mix(FNV, n); for (u64 i = 0; i < 16; i++) { u64 w; memcpy(&w, p + i * (n - 8) / 15, 8); h = mix(h, w); } return h; }
static void die(const char *s) { fprintf(stderr, "%s\n", s); exit(1); }
int main(int argc, char **argv) {
  if (argc < 3) die("usage: bench MODE FILE [N]");
  std::string mode = argv[1]; u64 it = argc > 3 ? strtoull(argv[3], 0, 10) : 1;
  FILE *f = fopen(argv[2], "rb"); if (!f) die("open");
  fseek(f, 0, SEEK_END); u64 n = (u64)ftell(f); rewind(f);
  std::string in(n, 0); if (fread(&in[0], 1, n, f) != n) die("read");
  fclose(f);
  LogBatch held; if (!held.ParseFromString(in)) die("decode");
  u64 acc = FNV, block = 0;
  { google::protobuf::Arena a; auto *m = google::protobuf::Arena::Create<LogBatch>(&a); if (!m->ParseFromString(in)) die("decode"); block = a.SpaceAllocated() + 4096; }
  std::unique_ptr<char[]> first(new char[block]); google::protobuf::ArenaOptions o; o.initial_block = first.get(); o.initial_block_size = block;
  std::unique_ptr<uint8_t[]> d(new uint8_t[n]);
  auto enc = [&](const LogBatch &m, uint8_t *to) { if (m.ByteSizeLong() != n) die("size"); m.SerializeWithCachedSizesToArray(to); };
  for (u64 i = 0; i < it; i++) {
    if (mode == "decode" || mode == "parse" || mode == "roundtrip" || mode == "verify") {
      google::protobuf::Arena a(o); auto *m = google::protobuf::Arena::Create<LogBatch>(&a);
      if (!m->ParseFromString(in)) die("decode");
      if (mode == "decode") acc = mix(acc, fold(*m, false));
      else if (mode == "parse") acc += m->records_size();
      else { if (mode == "verify") acc = fold(*m, true); enc(*m, d.get()); if (mode == "roundtrip") acc = mix(acc, foldwire(d.get(), n)); if (i + 1 == it && memcmp(d.get(), in.data(), n)) die("roundtrip mismatch"); }
    } else if (mode == "decode-fresh") { LogBatch m; if (!m.ParseFromString(in)) die("decode"); acc = mix(acc, fold(m, false)); }
    else if (mode == "decode-reuse") { if (!held.ParseFromString(in)) die("decode"); acc = mix(acc, fold(held, false)); }
    else if (mode == "encode") { enc(held, d.get()); acc = mix(acc, foldwire(d.get(), n)); }
    else if (mode == "encode-fresh") { std::unique_ptr<uint8_t[]> t(new uint8_t[n]); enc(held, t.get()); acc = mix(acc, foldwire(t.get(), n)); }
    else die("mode");
  }
  printf("ok mode=%s records=%d bytes=%llu checksum=%016llx\n", mode.c_str(), held.records_size(), (unsigned long long)n, (unsigned long long)acc);
}
