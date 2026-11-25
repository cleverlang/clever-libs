// Fuzzing under ASan and UBSan, in process: wire buffers mutated from a seed corpus (the
// benchmark messages, and messages of every field), decoded and re-encoded by Clever.
//   fuzz ITERATIONS SEED [CASES...]   (CASES: case files of tests/difftest.py)
// On every buffer: no crash; what is accepted re-encodes, decodes again to the same bytes (a
// fixed point) and C++ protobuf accepts the encoding; where C++ protobuf and upb agree on the
// buffer, Clever agrees with them. Every fourth iteration also corrupts words of the arena
// before encoding: the encoder must stay inside its buffers and end, and what it accepts must
// be a message.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>
#include "corpus.h"
#include "refs.h"
extern "C" {
#include "clever_proto.h"
typedef uint64_t (*dec_fn)(const uint8_t *, uint64_t, uint64_t *, uint64_t);
typedef uint64_t (*enc_fn)(uint8_t *, uint64_t, const uint8_t *, uint64_t, const uint64_t *, uint64_t, uint64_t);
typedef uint64_t (*bound_fn)(uint64_t);
extern const dec_fn clv_dec[]; extern const enc_fn clv_enc[]; extern const bound_fn clv_bound[];
}
using Bytes = std::vector<uint8_t>;
struct Case { int ty; Bytes b; };
static std::mt19937_64 g;
static uint64_t u(uint64_t n) { return g() % n; }
template <class T> struct Block { T *p; size_t n; explicit Block(size_t n) : p((T *)malloc(n ? n * sizeof(T) : 1)), n(n) {} ~Block() { free(p); } Block(const Block &) = delete; };

static void mutate(Bytes &b) {
  static const uint8_t odd[] = {0, 1, 0x7f, 0x80, 0xff, 0x0b, 0x0c, 0x0e, 0x0f, 0x12, 0xc3, 0xed, 0xf4};
  for (int k = 1 + (int)(u(4) ? 0 : u(6)); k--;) {
    if (b.empty()) { for (int i = 1 + (int)u(16); i--;) b.push_back((uint8_t)g()); continue; }
    size_t i = u(b.size());
    switch (u(8)) {
    case 0: b[i] ^= (uint8_t)(1 << u(8)); break;
    case 1: b[i] = odd[u(sizeof odd)]; break;
    case 2: b.resize(i); break;
    case 3: b.erase(b.begin() + (long)i, b.begin() + (long)std::min<size_t>(b.size(), i + 1 + u(8))); break;
    case 4: { Bytes x; for (int j = 1 + (int)u(8); j--;) x.push_back((uint8_t)g()); b.insert(b.begin() + (long)i, x.begin(), x.end()); break; }
    case 5: { Bytes x(9 + u(3), 0x80 | (uint8_t)u(128)); b.insert(b.begin() + (long)i, x.begin(), x.end()); break; }
    case 6: { size_t j = u(b.size()), n = std::min<size_t>(b.size() - j, 1 + u(40)); Bytes x(b.begin() + (long)j, b.begin() + (long)(j + n)); b.insert(b.begin() + (long)i, x.begin(), x.end()); break; }
    default: if (b.size() >= 2) std::swap(b[i], b[u(b.size())]);
    }
  }
}
static size_t it;
static void die(const Case &c, const char *why) {
  fprintf(stderr, "fuzz: iteration %zu type %d: %s\n", it, c.ty, why);
  for (size_t i = 0; i < c.b.size(); i++) fprintf(stderr, "%02x", c.b[i]);
  fprintf(stderr, "\n");
  exit(1);
}

int main(int argc, char **argv) {
  size_t iters = strtoull(argv[1], 0, 10);
  g.seed(strtoull(argv[2], 0, 10));
  std::vector<Case> seeds;
  auto add = [&](int ty, const std::string &s) { seeds.push_back({ty, Bytes(s.begin(), s.end())}); };
  for (uint64_t s = 0; s < 40; s++) { add(T_LOGBATCH, telemetry(300 + s * 40, s)); add(T_ENVELOPE, envelope(200 + s * 60, s)); add(T_ADDRESSBOOK, addressbook(200 + s * 40, s)); }
  size_t builtin = seeds.size();
  for (int a = 3; a < argc; a++) {
    FILE *f = fopen(argv[a], "rb"); uint8_t h[8];
    if (!f) { perror(argv[a]); return 2; }
    while (fread(h, 1, 8, f) == 8) { uint32_t n; memcpy(&n, h + 4, 4); Case c{h[0], Bytes(n)}; if (n && fread(c.b.data(), 1, n, f) != n) return 2; seeds.push_back(c); }
    fclose(f);
  }
  static uint8_t o1[1 << 20], o2[1 << 20], o3[1 << 20];
  size_t accepted = 0, agreed = 0, corrupt = 0, corrupt_ok = 0;
  for (it = 0; it < iters; it++) {
    Case c = seeds[u(4) == 0 || seeds.size() == builtin ? u(builtin) : builtin + u(seeds.size() - builtin)];
    if (u(6)) mutate(c.b);
    if (u(10) == 0) c.ty = (int)u(T_COUNT);
    size_t n = c.b.size();
    Block<uint8_t> b(n);
    if (n) memcpy(b.p, c.b.data(), n);
    ptrdiff_t r = clv_canon(c.ty, b.p, n, o1, sizeof o1);
    if (r <= -2000) die(c, "decoded but not encoded");
    ptrdiff_t p = ref_cpp(c.ty, b.p, n, o2, sizeof o2), q = ref_upb(c.ty, b.p, n, o3, sizeof o3);
    if ((p < 0) == (q < 0) && (p < 0 || (p == q && !memcmp(o2, o3, (size_t)p)))) {
      agreed++;
      if ((r < 0) != (p < 0) || (r >= 0 && (r != p || memcmp(o1, o2, (size_t)p)))) die(c, "differs from the references");
    }
    uint64_t v = clever_proto_wire_validate(b.p, n);
    if (r >= 0 && v != n) die(c, "accepted but not well formed");
    if (r < 0) continue;
    accepted++;
    Block<uint8_t> e((size_t)r);
    memcpy(e.p, o1, (size_t)r);
    if (clv_canon(c.ty, e.p, e.n, o2, sizeof o2) != r || memcmp(o2, e.p, e.n)) die(c, "not a fixed point");
    if (ref_cpp(c.ty, e.p, e.n, o2, sizeof o2) != r || memcmp(o2, e.p, e.n)) die(c, "C++ protobuf reads the encoding differently");
    if (it % 4) continue;
    size_t words = clv_bound[c.ty](n);
    std::vector<uint64_t> big(words);
    uint64_t used = clv_dec[c.ty](b.p, n, big.data(), words);
    Block<uint64_t> a(used);
    memcpy(a.p, big.data(), used * 8);
    for (int k = 1 + (int)u(4); k--;) {
      uint64_t &w = a.p[u(used)];
      switch (u(7)) {
      case 0: w = g(); break;
      case 1: w = u(used + 4); break;
      case 2: w ^= 1ull << u(64); break;
      case 3: w = 0; break;
      case 4: w = a.p[u(used)]; break;
      case 5: w = u(used) | u(64) << 32; break;
      default: w = 1; // the root: a cycle where it lands on a message
      }
    }
    size_t cap = u(3) ? 8192 : u(300);
    Block<uint8_t> o(cap);
    uint64_t s = clv_enc[c.ty](o.p, cap, b.p, n, a.p, used, u(8) ? 1 : g() % (used + 2));
    corrupt++;
    if (clever_proto_is_error(s)) continue;
    if (s > cap) die(c, "start past the buffer");
    corrupt_ok++;
    Block<uint8_t> m(cap - s);
    memcpy(m.p, o.p + s, cap - s);
    if (clever_proto_wire_validate(m.p, m.n) != m.n || clv_canon(c.ty, m.p, m.n, o1, sizeof o1) < 0) die(c, "a corrupt arena encodes to something malformed");
  }
  printf("fuzz: %zu iterations, %zu accepted; %zu on which C++ protobuf and upb agree, and Clever with them; %zu corrupted arenas encoded (%zu accepted)\n", iters, accepted, agreed, corrupt, corrupt_ok);
}
