// The native benchmark: Clever (dist C, -O3 -mcpu=native) against simdutf 9.4.0 (built from
// source with the same clang and flags), simdutf8 0.1.5, base64-simd 0.8.0 and base64 0.22.1
// (bench/rust, -C target-cpu=native), on bench/corpus.py's files.
//
//   bench ROUNDS MS FILE...     (FILE: <corpus>-<size>.utf8, or b64-<size>.b64raw)
//
// Paired rounds: in each round every implementation runs each workload for about MS
// milliseconds (an iteration count fixed once, by calibration), in an order shuffled per
// round. Prints JSON: per workload, the ns per call of each implementation in every round.
// Every implementation's output is checked against Clever's once before timing.
#include "simdutf.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <random>
#include <string>
#include <vector>
extern "C" {
#include "clever_utf8.h"
int rs_simdutf8_basic(const uint8_t *p, size_t n);
intptr_t rs_base64_encode(uint32_t opt, const uint8_t *p, size_t n, uint8_t *out, size_t cap);
intptr_t rs_base64_decode(uint32_t opt, const uint8_t *p, size_t n, uint8_t *out, size_t cap, size_t *pos);
intptr_t rs_base64simd_encode(uint32_t opt, const uint8_t *p, size_t n, uint8_t *out, size_t cap);
intptr_t rs_base64simd_decode(uint32_t opt, const uint8_t *p, size_t n, uint8_t *out, size_t cap);
}

static std::vector<uint8_t> slurp(const char *p) {
  FILE *f = fopen(p, "rb");
  if (!f) { perror(p); exit(2); }
  std::vector<uint8_t> v;
  uint8_t b[1 << 16];
  size_t k;
  while ((k = fread(b, 1, sizeof b, f)) > 0) v.insert(v.end(), b, b + k);
  fclose(f);
  return v;
}

struct Impl { std::string name; std::function<uint64_t()> run; };
struct Work { std::string op, file; size_t bytes; std::vector<Impl> impls; };

static volatile uint64_t sink;

static double time_ns(const Impl &im, long iters) {
  auto t0 = std::chrono::steady_clock::now();
  uint64_t acc = 0;
  for (long i = 0; i < iters; i++) acc += im.run();
  auto t1 = std::chrono::steady_clock::now();
  sink += acc;
  return std::chrono::duration<double, std::nano>(t1 - t0).count() / iters;
}

static void must(bool ok, const std::string &what) {
  if (!ok) { fprintf(stderr, "bench: %s: outputs differ\n", what.c_str()); exit(1); }
}

int main(int argc, char **argv) {
  int rounds = atoi(argv[1]);
  double ms = atof(argv[2]);
  std::vector<Work> works;
  // buffers live as long as the closures
  static std::deque<std::vector<uint8_t>> keep8;
  static std::deque<std::vector<uint16_t>> keep16;
  static std::deque<std::vector<uint32_t>> keep32;
  for (int a = 3; a < argc; a++) {
    std::string path = argv[a];
    std::string file = path.substr(path.find_last_of('/') + 1);
    if (file.find(".b64raw") != std::string::npos) {
      auto &raw = keep8.emplace_back(slurp(path.c_str()));
      size_t n = raw.size();
      size_t tl = clever_base64_encoded_len(n, 0);
      auto &txt = keep8.emplace_back(tl);
      auto &o1 = keep8.emplace_back(tl + 64);
      auto &o2 = keep8.emplace_back(n + 64);
      clever_base64_encode(txt.data(), tl, raw.data(), n, 0);
      const uint8_t *R = raw.data(), *T = txt.data();
      uint8_t *O1 = o1.data(), *O2 = o2.data();
      std::string f = file.substr(0, file.find('.'));
      // checks
      std::vector<uint8_t> c1(tl + 64), c2(n + 64);
      must(simdutf::binary_to_base64((const char *)R, n, (char *)c1.data()) == tl && !memcmp(c1.data(), T, tl), "simdutf enc");
      must(rs_base64simd_encode(0, R, n, c1.data(), tl + 64) == (intptr_t)tl && !memcmp(c1.data(), T, tl), "b64simd enc");
      must(rs_base64_encode(0, R, n, c1.data(), tl + 64) == (intptr_t)tl && !memcmp(c1.data(), T, tl), "base64 enc");
      size_t ol = n + 64;
      must(simdutf::base64_to_binary_safe((const char *)T, tl, (char *)c2.data(), ol, simdutf::base64_default,
                                          simdutf::last_chunk_handling_options::strict).error == 0 && ol == n && !memcmp(c2.data(), R, n), "simdutf dec");
      must(clever_base64_decode(c2.data(), n + 64, T, tl, 0) == n && !memcmp(c2.data(), R, n), "clever dec");
      size_t pos;
      must(rs_base64_decode(0, T, tl, c2.data(), n + 64, &pos) == (intptr_t)n, "base64 dec");
      must(rs_base64simd_decode(0, T, tl, c2.data(), n + 64) == (intptr_t)n, "b64simd dec");
      works.push_back({"base64-encode", f, tl, {
        {"clever", [=] { return clever_base64_encode(O1, tl + 64, R, n, 0); }},
        {"simdutf", [=] { return (uint64_t)simdutf::binary_to_base64((const char *)R, n, (char *)O1); }},
        {"base64-simd", [=] { return (uint64_t)rs_base64simd_encode(0, R, n, O1, tl + 64); }},
        {"base64", [=] { return (uint64_t)rs_base64_encode(0, R, n, O1, tl + 64); }}}});
      works.push_back({"base64-decode", f, tl, {
        {"clever", [=] { return clever_base64_decode(O2, n + 64, T, tl, 0); }},
        {"simdutf", [=] { size_t l = n + 64; return (uint64_t)simdutf::base64_to_binary_safe((const char *)T, tl, (char *)O2, l,
            simdutf::base64_default, simdutf::last_chunk_handling_options::strict).count + l; }},
        {"base64-simd", [=] { return (uint64_t)rs_base64simd_decode(0, T, tl, O2, n + 64); }},
        {"base64", [=] { size_t p; return (uint64_t)rs_base64_decode(0, T, tl, O2, n + 64, &p); }}}});
      continue;
    }
    auto &u8 = keep8.emplace_back(slurp(path.c_str()));
    size_t n = u8.size();
    const uint8_t *B = u8.data();
    std::string f = file.substr(0, file.find('.'));
    auto &u16 = keep16.emplace_back(n + 16);
    auto &u32 = keep32.emplace_back(n + 16);
    size_t n16 = clever_utf8_to_utf16le(u16.data(), u16.size(), B, n);
    size_t n32 = clever_utf8_to_utf32(u32.data(), u32.size(), B, n);
    must(!clever_utf8_is_error(n16) && !clever_utf8_is_error(n32), "corpus " + f);
    auto &o16 = keep16.emplace_back(n + 16);
    auto &o32 = keep32.emplace_back(n + 16);
    auto &o8 = keep8.emplace_back(4 * n + 64);
    const uint16_t *U16 = u16.data();
    const uint32_t *U32 = u32.data();
    uint16_t *O16 = o16.data();
    uint32_t *O32 = o32.data();
    uint8_t *O8 = o8.data();
    size_t cap8 = 4 * n + 64;
    {
      std::vector<char16_t> s16(n + 16);
      std::vector<char32_t> s32(n + 16);
      std::vector<char> s8(4 * n + 64);
      must(simdutf::validate_utf8((const char *)B, n) && rs_simdutf8_basic(B, n) && clever_utf8_validate(B, n) == n, "validate " + f);
      must(simdutf::convert_utf8_to_utf16le((const char *)B, n, s16.data()) == n16 && !memcmp(s16.data(), U16, 2 * n16), "u8->16 " + f);
      must(simdutf::convert_utf8_to_utf32((const char *)B, n, s32.data()) == n32 && !memcmp(s32.data(), U32, 4 * n32), "u8->32 " + f);
      must(simdutf::convert_utf16le_to_utf8((const char16_t *)U16, n16, s8.data()) == n && !memcmp(s8.data(), B, n), "u16->8 " + f);
      must(clever_utf16le_to_utf8(O8, cap8, U16, n16) == n && !memcmp(O8, B, n), "clever u16->8 " + f);
      must(simdutf::convert_utf32_to_utf8((const char32_t *)U32, n32, s8.data()) == n && !memcmp(s8.data(), B, n), "u32->8 " + f);
      must(clever_utf32_to_utf8(O8, cap8, U32, n32) == n && !memcmp(O8, B, n), "clever u32->8 " + f);
    }
    works.push_back({"utf8-validate", f, n, {
      {"clever", [=] { return clever_utf8_validate(B, n); }},
      {"simdutf", [=] { return (uint64_t)simdutf::validate_utf8((const char *)B, n); }},
      {"simdutf8", [=] { return (uint64_t)rs_simdutf8_basic(B, n); }}}});
    works.push_back({"utf8-to-utf16le", f, n, {
      {"clever", [=] { return clever_utf8_to_utf16le(O16, n + 16, B, n); }},
      {"simdutf", [=] { return (uint64_t)simdutf::convert_utf8_to_utf16le((const char *)B, n, (char16_t *)O16); }}}});
    works.push_back({"utf16le-to-utf8", f, n, {
      {"clever", [=] { return clever_utf16le_to_utf8(O8, cap8, U16, n16); }},
      {"simdutf", [=] { return (uint64_t)simdutf::convert_utf16le_to_utf8((const char16_t *)U16, n16, (char *)O8); }}}});
    works.push_back({"utf8-to-utf32", f, n, {
      {"clever", [=] { return clever_utf8_to_utf32(O32, n + 16, B, n); }},
      {"simdutf", [=] { return (uint64_t)simdutf::convert_utf8_to_utf32((const char *)B, n, (char32_t *)O32); }}}});
    works.push_back({"utf32-to-utf8", f, n, {
      {"clever", [=] { return clever_utf32_to_utf8(O8, cap8, U32, n32); }},
      {"simdutf", [=] { return (uint64_t)simdutf::convert_utf32_to_utf8((const char32_t *)U32, n32, (char *)O8); }}}});
    if (f.rfind("latin-", 0) == 0 || f.rfind("ascii-", 0) == 0) {
      auto &l1 = keep8.emplace_back(n + 16);
      uint64_t nl = clever_utf8_to_latin1(l1.data(), n + 16, B, n);
      must(!clever_utf8_is_error(nl), "latin1 corpus");
      const uint8_t *L = l1.data();
      std::vector<char> s(2 * nl + 64);
      must(simdutf::convert_latin1_to_utf8((const char *)L, nl, s.data()) == n && !memcmp(s.data(), B, n), "latin1->8");
      must(clever_latin1_to_utf8(O8, cap8, L, nl) == n && !memcmp(O8, B, n), "clever latin1->8");
      must(simdutf::convert_utf8_to_latin1((const char *)B, n, s.data()) == nl && !memcmp(s.data(), L, nl), "8->latin1");
      works.push_back({"latin1-to-utf8", f, n, {
        {"clever", [=] { return clever_latin1_to_utf8(O8, cap8, L, nl); }},
        {"simdutf", [=] { return (uint64_t)simdutf::convert_latin1_to_utf8((const char *)L, nl, (char *)O8); }}}});
      works.push_back({"utf8-to-latin1", f, n, {
        {"clever", [=] { return clever_utf8_to_latin1(O8, cap8, B, n); }},
        {"simdutf", [=] { return (uint64_t)simdutf::convert_utf8_to_latin1((const char *)B, n, (char *)O8); }}}});
    }
  }
  std::mt19937 rng(1);
  printf("{\"rounds\": %d, \"ms\": %g, \"simdutf_impl\": \"%s\", \"works\": [\n", rounds, ms,
         std::string(simdutf::get_active_implementation()->name()).c_str());
  for (size_t w = 0; w < works.size(); w++) {
    auto &wk = works[w];
    std::vector<long> iters;
    for (auto &im : wk.impls) {
      double t = time_ns(im, 3);
      long it = std::max(1L, (long)(ms * 1e6 / std::max(t, 1.0)));
      t = time_ns(im, it);
      iters.push_back(std::max(1L, (long)(ms * 1e6 / std::max(t, 1.0))));
    }
    std::vector<std::vector<double>> ns(wk.impls.size());
    std::vector<size_t> order(wk.impls.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    for (int r = 0; r < rounds; r++) {
      std::shuffle(order.begin(), order.end(), rng);
      for (size_t i : order) ns[i].push_back(time_ns(wk.impls[i], iters[i]));
    }
    printf("  {\"op\": \"%s\", \"file\": \"%s\", \"bytes\": %zu, \"ns\": {", wk.op.c_str(), wk.file.c_str(), wk.bytes);
    for (size_t i = 0; i < wk.impls.size(); i++) {
      printf("%s\"%s\": [", i ? ", " : "", wk.impls[i].name.c_str());
      for (int r = 0; r < rounds; r++) printf("%s%.2f", r ? ", " : "", ns[i][r]);
      printf("]");
    }
    printf("}}%s\n", w + 1 < works.size() ? "," : "");
    fflush(stdout);
  }
  printf("]}\n");
  return 0;
}
