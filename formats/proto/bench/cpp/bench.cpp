// Clever against prost, C++ protobuf and upb, in one process, on one thread.
//   bench [--rounds N] [--ms M] [--filter S]
// For every row all implementations are first checked to agree (fields and bytes). Then
// N rounds; in a round every implementation runs once, in an order that rotates from round to
// round, for about M ms. Output: one line per (row, implementation, round).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <google/protobuf/arena.h>
#include "corpus.h"
#include "fields.h"
extern "C" {
#include "clever_proto.h"
#include "clever_proto_schemas.h"
}
#include "upb/mem/arena.h"
#include "upb/wire/decode.h"
#include "upb/wire/encode.h"
#include "upb/message/message.h"
#include "addressbook.upb_minitable.h"
#include "orderbook.upb_minitable.h"
#include "telemetry.upb_minitable.h"
#define RS(T) extern "C" { void *rs_##T##_decode(const uint8_t *, size_t); void rs_##T##_free(void *); size_t rs_##T##_encode(const void *, uint8_t *, size_t); }
RS(logbatch) RS(envelope) RS(addressbook) RS(addressbooklite) RS(nothing)
extern "C" size_t rs_varint_decode(const uint8_t *, size_t, uint64_t *, size_t);
extern "C" size_t rs_varint_encode(const uint64_t *, size_t, uint8_t *, size_t);

using Clock = std::chrono::steady_clock;
using Op = std::function<void(size_t)>; // runs the operation that many times
struct Row { std::string name; size_t bytes; std::vector<std::pair<std::string, Op>> impls; };
static std::vector<Row> rows;
template <class T> inline void keep(T const &v) { asm volatile("" : : "r,m"(v) : "memory"); }
static void need(bool ok, const std::string &what) { if (!ok) { fprintf(stderr, "check failed: %s\n", what.c_str()); exit(1); } }

typedef uint64_t (*dec_fn)(const uint8_t *, uint64_t, uint64_t *, uint64_t);
typedef uint64_t (*enc_fn)(uint8_t *, uint64_t, const uint8_t *, uint64_t, const uint64_t *, uint64_t, uint64_t);

struct Rust { void *(*dec)(const uint8_t *, size_t); void (*free)(void *); size_t (*enc)(const void *, uint8_t *, size_t); };

template <class M>
static void message_rows(const std::string &name, const std::string &wire, dec_fn cdec, enc_fn cenc, uint64_t bound,
                         Rust rs, const upb_MiniTable *t, bool with_encode) {
  struct S {
    std::string wire; std::vector<uint64_t> arena, held; std::vector<uint8_t> out; std::vector<char> block, ublock;
    void *rm; M cm, reused; upb_Arena *ua; upb_Message *um; uint64_t used;
  };
  auto *s = new S;
  s->wire = wire;
  s->arena.assign(bound, 0);
  s->out.assign(wire.size() * 2 + 4096, 0);
  s->block.assign(wire.size() * 40 + (1 << 16), 0);
  s->ublock.assign(wire.size() * 40 + (1 << 16), 0);
  const uint8_t *p = (const uint8_t *)s->wire.data();
  size_t n = s->wire.size();
  // ---- the checks: fields, and the bytes of every encoder
  s->used = cdec(p, n, s->arena.data(), s->arena.size());
  need(!clever_proto_is_error(s->used), name + ": Clever decode");
  s->held.assign(s->arena.begin(), s->arena.begin() + (long)s->used);
  need(s->cm.ParseFromArray(p, (int)n), name + ": C++ decode");
  Fields f{s->held.data(), s->used, p, n};
  need(f.msg(s->cm, 1), name + ": fields: " + f.err);
  s->rm = rs.dec(p, n);
  need(s->rm, name + ": prost decode");
  s->ua = upb_Arena_New();
  s->um = upb_Message_New(t, s->ua);
  need(upb_Decode((const char *)p, n, s->um, t, NULL, kUpb_DecodeOption_AliasString, s->ua) == kUpb_DecodeStatus_Ok, name + ": upb decode");
  s->cm.DiscardUnknownFields();
  std::string want = s->cm.SerializeAsString();
  uint64_t at = cenc(s->out.data(), s->out.size(), p, n, s->held.data(), s->used, 1);
  need(!clever_proto_is_error(at) && std::string((char *)s->out.data() + at, s->out.size() - at) == want, name + ": Clever encode");
  size_t rl = rs.enc(s->rm, s->out.data(), s->out.size());
  need(std::string((char *)s->out.data(), rl) == want, name + ": prost encode");
  char *ub; size_t ul;
  need(upb_Encode(s->um, t, kUpb_EncodeOption_SkipUnknown, s->ua, &ub, &ul) == kUpb_EncodeStatus_Ok && std::string(ub, ul) == want, name + ": upb encode");
  fprintf(stderr, "checked %-24s %7zu bytes, %zu fields\n", name.c_str(), n, f.compared);

  auto cdecode = [=](S *s) { uint64_t r = cdec(p, n, s->arena.data(), s->arena.size()); if (clever_proto_is_error(r)) abort(); return r; };
  auto cencode = [=](S *s, const uint64_t *a, uint64_t used) { uint64_t r = cenc(s->out.data(), s->out.size(), p, n, a, used, 1); if (clever_proto_is_error(r)) abort(); return r; };
  auto udecode = [=](S *s, upb_Arena *a) { upb_Message *m = upb_Message_New(t, a); if (upb_Decode((const char *)p, n, m, t, NULL, kUpb_DecodeOption_AliasString, a) != kUpb_DecodeStatus_Ok) abort(); return m; };
  auto cppArena = [](S *s) { google::protobuf::ArenaOptions o; o.initial_block = s->block.data(); o.initial_block_size = s->block.size(); return o; };

  Row d{name + "/decode", n, {}};
  d.impls = {
    {"clever", [=](size_t k) { while (k--) keep(cdecode(s)); }},
    {"prost", [=](size_t k) { while (k--) { void *m = rs.dec(p, n); if (!m) abort(); keep(m); rs.free(m); } }},
    {"cpp-arena", [=](size_t k) { while (k--) { google::protobuf::Arena a(cppArena(s)); M *m = google::protobuf::Arena::Create<M>(&a); if (!m->ParseFromArray(p, (int)n)) abort(); keep(m); } }},
    {"cpp-reuse", [=](size_t k) { while (k--) { if (!s->reused.ParseFromArray(p, (int)n)) abort(); keep(s->reused); } }},
    {"upb", [=](size_t k) { while (k--) { upb_Arena *a = upb_Arena_Init(s->ublock.data(), s->ublock.size(), &upb_alloc_global); keep(udecode(s, a)); upb_Arena_Free(a); } }},
  };
  rows.push_back(d);
  if (!with_encode) return;
  Row e{name + "/encode", n, {}};
  e.impls = {
    {"clever", [=](size_t k) { while (k--) keep(cencode(s, s->held.data(), s->used)); }},
    {"prost", [=](size_t k) { while (k--) { size_t l = rs.enc(s->rm, s->out.data(), s->out.size()); if (l == SIZE_MAX) abort(); keep(l); } }},
    {"cpp", [=](size_t k) { while (k--) { size_t l = s->cm.ByteSizeLong(); keep(s->cm.SerializeWithCachedSizesToArray(s->out.data())); keep(l); } }},
    {"upb", [=](size_t k) { while (k--) { upb_Arena *a = upb_Arena_Init(s->ublock.data(), s->ublock.size(), &upb_alloc_global); char *b; size_t l; if (upb_Encode(s->um, t, 0, a, &b, &l) != kUpb_EncodeStatus_Ok) abort(); keep(b); upb_Arena_Free(a); } }},
  };
  rows.push_back(e);
  Row rt{name + "/roundtrip", n, {}};
  rt.impls = {
    {"clever", [=](size_t k) { while (k--) { uint64_t u = cdecode(s); keep(cencode(s, s->arena.data(), u)); } }},
    {"prost", [=](size_t k) { while (k--) { void *m = rs.dec(p, n); if (!m) abort(); keep(rs.enc(m, s->out.data(), s->out.size())); rs.free(m); } }},
    {"cpp-arena", [=](size_t k) { while (k--) { google::protobuf::Arena a(cppArena(s)); M *m = google::protobuf::Arena::Create<M>(&a); if (!m->ParseFromArray(p, (int)n)) abort(); keep(m->ByteSizeLong()); keep(m->SerializeWithCachedSizesToArray(s->out.data())); keep(s->out[0]); } }},
    {"cpp-reuse", [=](size_t k) { while (k--) { if (!s->reused.ParseFromArray(p, (int)n)) abort(); keep(s->reused.ByteSizeLong()); keep(s->reused.SerializeWithCachedSizesToArray(s->out.data())); keep(s->out[0]); } }},
    {"upb", [=](size_t k) { while (k--) { upb_Arena *a = upb_Arena_Init(s->ublock.data(), s->ublock.size(), &upb_alloc_global); upb_Message *m = udecode(s, a); char *b; size_t l; if (upb_Encode(m, t, 0, a, &b, &l) != kUpb_EncodeStatus_Ok) abort(); keep(b); upb_Arena_Free(a); } }},
  };
  rows.push_back(rt);
}

static void varint_rows() {
  struct V { std::vector<uint64_t> v, d; std::string wire; std::vector<uint8_t> out; };
  for (int kind = 0; kind < 2; kind++) {
    auto *s = new V;
    std::mt19937_64 g(99 + (uint64_t)kind);
    for (int i = 0; i < 10000; i++) {
      // uniform in the length (1..10 bytes), or mostly small (as lengths and counts are)
      int len = kind == 0 ? 1 + (int)(g() % 10) : (g() % 100 < 85 ? 1 : 1 + (int)(g() % 3));
      uint64_t lo = len == 1 ? 0 : 1ull << (7 * (len - 1)), x = g();
      s->v.push_back(len == 10 ? x | 1ull << 63 : lo + x % ((1ull << (7 * len)) - lo));
    }
    s->out.assign(110000, 0);
    s->d.assign(10000, 0);
    size_t n = rs_varint_encode(s->v.data(), 10000, s->out.data(), s->out.size());
    s->wire.assign((char *)s->out.data(), n);
    std::vector<uint8_t> o2(110000);
    need(clever_proto_varint_encode(o2.data(), o2.size(), s->v.data(), 10000) == n && memcmp(o2.data(), s->wire.data(), n) == 0, "varint encode");
    const uint8_t *p = (const uint8_t *)s->wire.data();
    need(clever_proto_varint_decode(p, n, s->d.data(), 10000) == n && s->d == s->v, "varint decode");
    s->d.assign(10000, 0);
    need(rs_varint_decode(p, n, s->d.data(), 10000) == n && s->d == s->v, "prost varint decode");
    auto cppdec = [=]() {
      google::protobuf::io::CodedInputStream in(p, (int)n);
      for (size_t i = 0; i < 10000; i++) { uint64_t x; if (!in.ReadVarint64(&x)) abort(); s->d[i] = x; }
    };
    s->d.assign(10000, 0); cppdec();
    need(s->d == s->v, "cpp varint decode");
    auto cppenc = [=]() { uint8_t *o = s->out.data(); for (uint64_t x : s->v) o = google::protobuf::io::CodedOutputStream::WriteVarint64ToArray(x, o); return (size_t)(o - s->out.data()); };
    need(cppenc() == n && memcmp(s->out.data(), p, n) == 0, "cpp varint encode");
    std::string nm = kind == 0 ? "varint64-mixed" : "varint64-small";
    rows.push_back({nm + "/decode", n, {
      {"clever", [=](size_t k) { while (k--) keep(clever_proto_varint_decode(p, n, s->d.data(), 10000)); }},
      {"prost", [=](size_t k) { while (k--) keep(rs_varint_decode(p, n, s->d.data(), 10000)); }},
      {"cpp", [=](size_t k) { while (k--) { cppdec(); keep(s->d[0]); } }}}});
    rows.push_back({nm + "/encode", n, {
      {"clever", [=](size_t k) { while (k--) keep(clever_proto_varint_encode(s->out.data(), s->out.size(), s->v.data(), 10000)); }},
      {"prost", [=](size_t k) { while (k--) keep(rs_varint_encode(s->v.data(), 10000, s->out.data(), s->out.size())); }},
      {"cpp", [=](size_t k) { while (k--) keep(cppenc()); }}}});
  }
}

int main(int argc, char **argv) {
  int rounds = 21; double ms = 15; std::string filter;
  for (int i = 1; i + 1 < argc; i += 2) {
    std::string a = argv[i];
    if (a == "--rounds") rounds = atoi(argv[i + 1]);
    if (a == "--ms") ms = atof(argv[i + 1]);
    if (a == "--filter") filter = argv[i + 1];
  }
  Rust lb{rs_logbatch_decode, rs_logbatch_free, rs_logbatch_encode}, en{rs_envelope_decode, rs_envelope_free, rs_envelope_encode},
      ab{rs_addressbook_decode, rs_addressbook_free, rs_addressbook_encode}, al{rs_addressbooklite_decode, rs_addressbooklite_free, rs_addressbooklite_encode},
      no{rs_nothing_decode, rs_nothing_free, rs_nothing_encode};
  for (auto [nm, sz] : {std::pair<const char *, size_t>{"500B", 500}, {"64K", 65536}}) {
    std::string S = std::string("-") + nm;
    std::string w = telemetry(sz, 7);
    message_rows<cp::telemetry::LogBatch>("telemetry" + S, w, clever_proto_decode_LogBatch, clever_proto_encode_LogBatch, clever_proto_arena_bound_LogBatch(w.size()), lb, &cp__telemetry__LogBatch_msg_init, true);
    w = envelope(sz, 8);
    message_rows<cp::orderbook::Envelope>("orderbook" + S, w, clever_proto_decode_Envelope, clever_proto_encode_Envelope, clever_proto_arena_bound_Envelope(w.size()), en, &cp__orderbook__Envelope_msg_init, true);
    w = addressbook(sz, 9);
    message_rows<cp::addressbook::AddressBook>("addressbook" + S, w, clever_proto_decode_AddressBook, clever_proto_encode_AddressBook, clever_proto_arena_bound_AddressBook(w.size()), ab, &cp__addressbook__AddressBook_msg_init, true);
    message_rows<cp::addressbook::AddressBookLite>("unknown-partial" + S, w, clever_proto_decode_AddressBookLite, clever_proto_encode_AddressBookLite, clever_proto_arena_bound_AddressBookLite(w.size()), al, &cp__addressbook__AddressBookLite_msg_init, false);
    message_rows<cp::addressbook::Nothing>("unknown-all" + S, w, clever_proto_decode_Nothing, clever_proto_encode_Nothing, clever_proto_arena_bound_Nothing(w.size()), no, &cp__addressbook__Nothing_msg_init, false);
  }
  varint_rows();
  printf("row,bytes,impl,round,iters,ns_per_op\n");
  for (auto &row : rows) {
    if (!filter.empty() && row.name.find(filter) == std::string::npos) continue;
    std::vector<size_t> iters;
    for (auto &im : row.impls) {
      size_t k = 1; double ns;
      for (;;) { auto a = Clock::now(); im.second(k); ns = std::chrono::duration<double, std::nano>(Clock::now() - a).count(); if (ns > 2e6) break; k *= 2; }
      iters.push_back(std::max<size_t>(1, (size_t)((double)k * ms * 1e6 / ns)));
    }
    size_t m = row.impls.size();
    for (int r = 0; r < rounds; r++)
      for (size_t j = 0; j < m; j++) {
        size_t i = (j + (size_t)r) % m;
        auto a = Clock::now(); row.impls[i].second(iters[i]);
        double ns = std::chrono::duration<double, std::nano>(Clock::now() - a).count();
        printf("%s,%zu,%s,%d,%zu,%.3f\n", row.name.c_str(), row.bytes, row.impls[i].first.c_str(), r, iters[i], ns / (double)iters[i]);
      }
    fflush(stdout);
  }
}
