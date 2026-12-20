// The differential driver.  driver CASES [--no-refs]
// CASES: records of u8 type, u8[3] 0, u32 length, the bytes. One line per case:
//   "i C=r:hash K=... [P=r:hash U=r:hash R=r:hash]"
// r the length of the canonical re-encoding, or negative: rejected. C Clever, P C++ protobuf,
// U upb, R prost. K is ok, or what Clever's other checks found: fields compared one by one
// with the C++ message's, an arena of exactly the words used, smaller ones, short outputs.
// Every buffer is its own exact heap block, so an access outside one is an ASan error.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "addressbook.pb.h"
#include "conformance.pb.h"
#include "fields.h"
#include "orderbook.pb.h"
#include "refs.h"
#include "telemetry.pb.h"
extern "C" {
#include "clever_proto.h"
typedef uint64_t (*dec_fn)(const uint8_t *, uint64_t, uint64_t *, uint64_t);
typedef uint64_t (*enc_fn)(uint8_t *, uint64_t, const uint8_t *, uint64_t, const uint64_t *, uint64_t, uint64_t);
typedef uint64_t (*bound_fn)(uint64_t);
extern const dec_fn clv_dec[]; extern const enc_fn clv_enc[]; extern const bound_fn clv_bound[];
}
static uint64_t fnv(const uint8_t *b, size_t n) { uint64_t h = 0xcbf29ce484222325ull; for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 0x100000001b3ull; } return h; }
template <class T> struct Block { T *p; size_t n; explicit Block(size_t n) : p((T *)malloc(n ? n * sizeof(T) : 1)), n(n) {} ~Block() { free(p); } Block(const Block &) = delete; };

static std::unique_ptr<google::protobuf::Message> make(int ty) {
  switch (ty) {
  case T_TESTALL: return std::make_unique<cp::conformance::TestAll>();
  case T_LOGBATCH: return std::make_unique<cp::telemetry::LogBatch>();
  case T_ENVELOPE: return std::make_unique<cp::orderbook::Envelope>();
  case T_ADDRESSBOOK: return std::make_unique<cp::addressbook::AddressBook>();
  case T_ADDRESSBOOKLITE: return std::make_unique<cp::addressbook::AddressBookLite>();
  default: return std::make_unique<cp::addressbook::Nothing>();
  }
}

static std::string checks(int ty, const uint8_t *p, size_t n, uint64_t used, const std::string &want, uint64_t seed, bool refs) {
  Block<uint64_t> a(used);
  memset(a.p, 0x5A, used * 8);
  uint64_t r = clv_dec[ty](p, n, a.p, used);
  if (r != used) return "exact-arena";
  if (refs) {
    auto m = make(ty);
    if (m->ParseFromArray(p, (int)n)) { Fields f{a.p, used, p, n}; if (!f.msg(*m, 1)) return "field:" + f.err; }
  }
  // smaller arenas: an error, or (never) a different result
  for (int k = 0; k < 3; k++) {
    size_t w = k == 0 ? used - 1 : (size_t)(seed >> (8 * k)) % used;
    Block<uint64_t> s(w);
    uint64_t q = clv_dec[ty](p, n, s.p, w);
    if (!clever_proto_is_error(q) || clever_proto_error_code(q) != 7) return "small-arena";
  }
  // the encoder in any room from none to enough
  size_t room[] = {want.size() + 32, want.size() + 31, want.size(), (size_t)seed % (want.size() + 33), 0};
  for (int k = 0; k < 5; k++) {
    Block<uint8_t> o(room[k]);
    uint64_t s = clv_enc[ty](o.p, room[k], p, n, a.p, used, 1);
    if (clever_proto_is_error(s)) { if (k == 0 || clever_proto_error_code(s) != 10) return "room"; }
    else if (room[k] - s != want.size() || memcmp(o.p + s, want.data(), want.size())) return "bytes";
  }
  return "ok";
}

int main(int argc, char **argv) {
  bool refs = !(argc > 2 && !strcmp(argv[2], "--no-refs"));
  FILE *f = fopen(argv[1], "rb");
  if (!f) { perror(argv[1]); return 2; }
  static uint8_t out[1 << 22];
  uint8_t h[8];
  for (size_t i = 0; fread(h, 1, 8, f) == 8; i++) {
    uint32_t n; memcpy(&n, h + 4, 4);
    int ty = h[0];
    Block<uint8_t> b(n);
    if (n && fread(b.p, 1, n, f) != n) return 2;
    ptrdiff_t r = clv_canon(ty, b.p, n, out, sizeof out);
    uint64_t hs = r >= 0 ? fnv(out, (size_t)r) : 0;
    std::string k = "ok";
    if (r >= 0) {
      Block<uint64_t> a(clv_bound[ty](n));
      uint64_t used = clv_dec[ty](b.p, n, a.p, a.n);
      k = checks(ty, b.p, n, used, std::string((char *)out, (size_t)r), fnv(b.p, n), refs);
      uint64_t v = clever_proto_wire_validate(b.p, n);
      if (v != n) k = "validate"; // well formed for a schema: well formed
    } else if (r <= -2000) k = "encode";
    { // wire_validate is a decode that knows no field
      Block<uint64_t> a(clv_bound[T_NOTHING](n));
      uint64_t d = clv_dec[T_NOTHING](b.p, n, a.p, a.n), v = clever_proto_wire_validate(b.p, n);
      if (clever_proto_is_error(d) ? !clever_proto_is_error(v) : v != n) k = "validate";
    }
    printf("%zu C=%td:%016llx K=%s", i, r, (unsigned long long)hs, k.c_str());
    if (refs) {
      const char *nm[] = {"P", "U", "R"};
      int j = 0;
      for (auto g : {ref_cpp, ref_upb, ref_prost}) {
        ptrdiff_t q = g(ty, b.p, n, out, sizeof out);
        printf(" %s=%td:%016llx", nm[j++], q, (unsigned long long)(q >= 0 ? fnv(out, (size_t)q) : 0));
      }
    }
    printf("\n");
  }
}
