// A/B harness: several builds of the library (shared objects) against each other and
// simdutf, in interleaved rounds. Prints, per workload, the best ns and (macOS) the retired
// instructions per input byte of each build, and simdutf's best time over each build's.
// Outputs are compared with the first build's before timing.
//   ab ROUNDS MS OPS_REGEX CORPUS_DIR name=lib.dylib ...     (corpus from bench/corpus.py)
#include "simdutf.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <functional>
#include <map>
#include <regex>
#include <string>
#include <vector>
#ifdef __APPLE__
#include <libproc.h>
#include <unistd.h>
static uint64_t instrs() { rusage_info_v4 r; proc_pid_rusage(getpid(), RUSAGE_INFO_V4, (rusage_info_t *)&r); return r.ri_instructions; }
#else
static uint64_t instrs() { return 0; }
#endif
using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using u64 = uint64_t;
typedef u64 (*F1)(const void *, size_t);
typedef u64 (*F2)(void *, size_t, const void *, size_t);
typedef u64 (*F3)(void *, size_t, const void *, size_t, u32);
struct Lib { std::string name; void *h; void *sym(const char *s) const { return dlsym(h, s); } };
static std::vector<u8> slurp(const std::string &p) {
  std::vector<u8> v; FILE *f = fopen(p.c_str(), "rb"); if (!f) return v;
  u8 b[65536]; size_t k; while ((k = fread(b, 1, sizeof b, f)) > 0) v.insert(v.end(), b, b + k);
  fclose(f); return v;
}
static double now() { return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static volatile u64 sink;
int main(int c, char **v) {
  int rounds = atoi(v[1]); double ms = atof(v[2]); std::regex want(v[3]); std::string dir = v[4];
  std::vector<Lib> libs;
  for (int i = 5; i < c; i++) {
    std::string a = v[i]; size_t e = a.find('=');
    void *h = dlopen(a.substr(e + 1).c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "%s\n", dlerror()); return 2; }
    libs.push_back({a.substr(0, e), h});
  }
  printf("%-34s", "workload (ns best | i/B | vs simdutf)");
  for (auto &l : libs) printf(" | %-24s", l.name.c_str());
  printf(" | simdutf(%s)\n", std::string(simdutf::get_active_implementation()->name()).c_str());
  std::map<std::string, std::vector<double>> geo;
  const char *corp[] = {"ascii", "latin", "greek", "cyrillic", "arabic", "cjk", "emoji", "mixed", "b64"};
  for (auto cn : corp) for (int sz : {64, 4096, 65536, 1048576}) {
    std::string f = std::string(cn) + "-" + std::to_string(sz);
    bool b64 = !strcmp(cn, "b64");
    auto B = slurp(dir + "/" + f + (b64 ? ".b64raw" : ".utf8"));
    size_t n = B.size(); if (!n) continue;
    const char *P = (const char *)B.data();
    std::vector<u16> W(n + 64); std::vector<u32> D(n + 64); std::vector<u8> L(n + 64), T(2 * n + 64);
    size_t nw = 0, nd = 0, nl = 0, nt = 0;
    if (b64) nt = simdutf::binary_to_base64(P, n, (char *)T.data());
    else {
      nw = simdutf::convert_utf8_to_utf16le(P, n, (char16_t *)W.data());
      nd = simdutf::convert_utf8_to_utf32(P, n, (char32_t *)D.data());
      nl = simdutf::convert_utf8_to_latin1(P, n, (char *)L.data());
    }
    std::vector<u8> out(4 * n + 256), ref(4 * n + 256);
    size_t cap = 4 * n + 256; u8 *O = out.data();
    struct Op { const char *name, *sym; const void *in; size_t len; int kind; int unit; std::function<u64()> ref; };
    std::vector<Op> ops;
    if (b64) {
      ops.push_back({"base64-encode", "clever_base64_encode", P, n, 3, 1, [=] { return (u64)simdutf::binary_to_base64(P, n, (char *)O); }});
      const char *TP = (const char *)T.data();
      ops.push_back({"base64-decode", "clever_base64_decode", TP, nt, 3, 1, [=] { size_t l = cap; simdutf::base64_to_binary_safe(TP, nt, (char *)O, l, simdutf::base64_default, simdutf::last_chunk_handling_options::strict); return (u64)l; }});
    } else {
      const char16_t *w = (const char16_t *)W.data(); const char32_t *d = (const char32_t *)D.data(); const char *l = (const char *)L.data();
      ops.push_back({"validate-utf8", "clever_utf8_validate", P, n, 1, 1, [=] { return simdutf::validate_utf8_with_errors(P, n).count; }});
      ops.push_back({"validate-utf16", "clever_utf16le_validate", w, nw, 1, 1, [=] { return simdutf::validate_utf16le_with_errors(w, nw).count; }});
      ops.push_back({"validate-utf32", "clever_utf32_validate", d, nd, 1, 1, [=] { return simdutf::validate_utf32_with_errors(d, nd).count; }});
      ops.push_back({"8to16", "clever_utf8_to_utf16le", P, n, 2, 2, [=] { return simdutf::convert_utf8_to_utf16le(P, n, (char16_t *)O); }});
      ops.push_back({"16to8", "clever_utf16le_to_utf8", w, nw, 2, 1, [=] { return simdutf::convert_utf16le_to_utf8(w, nw, (char *)O); }});
      ops.push_back({"8to32", "clever_utf8_to_utf32", P, n, 2, 4, [=] { return simdutf::convert_utf8_to_utf32(P, n, (char32_t *)O); }});
      ops.push_back({"32to8", "clever_utf32_to_utf8", d, nd, 2, 1, [=] { return simdutf::convert_utf32_to_utf8(d, nd, (char *)O); }});
      if (nl) {
        ops.push_back({"L1to8", "clever_latin1_to_utf8", l, nl, 2, 1, [=] { return simdutf::convert_latin1_to_utf8(l, nl, (char *)O); }});
        ops.push_back({"8toL1", "clever_utf8_to_latin1", P, n, 2, 1, [=] { return simdutf::convert_utf8_to_latin1(P, n, (char *)O); }});
        ops.push_back({"len-L1to8", "clever_utf8_len_from_latin1", l, nl, 1, 1, [=] { return simdutf::utf8_length_from_latin1(l, nl); }});
      }
      ops.push_back({"len-8to16", "clever_utf16_len_from_utf8", P, n, 1, 1, [=] { return simdutf::utf16_length_from_utf8(P, n); }});
      ops.push_back({"len-16to8", "clever_utf8_len_from_utf16le", w, nw, 1, 1, [=] { return simdutf::utf8_length_from_utf16le(w, nw); }});
      ops.push_back({"len-32to8", "clever_utf8_len_from_utf32", d, nd, 1, 1, [=] { return simdutf::utf8_length_from_utf32(d, nd); }});
      ops.push_back({"count-utf8", "clever_utf8_count", P, n, 1, 1, [=] { return simdutf::count_utf8(P, n); }});
    }
    for (auto &op : ops) {
      std::string key = std::string(op.name) + "/" + f;
      if (!std::regex_search(key, want)) continue;
      std::vector<std::function<u64()>> run; std::vector<bool> have;
      u64 r0 = op.ref(); if (op.kind != 1) ref = out;
      for (auto &l : libs) {
        void *s = l.sym(op.sym); have.push_back(s != nullptr);
        const void *in = op.in; size_t len = op.len, ocap = cap / op.unit;
        if (!s) { run.push_back([] { return (u64)0; }); continue; }
        if (op.kind == 1) run.push_back([=] { return ((F1)s)(in, len); });
        else if (op.kind == 2) run.push_back([=] { return ((F2)s)(O, ocap, in, len); });
        else run.push_back([=] { return ((F3)s)(O, ocap, in, len, 0); });
        std::fill(out.begin(), out.end(), 0);
        u64 r = run.back()();
        if (r != r0 || (op.kind != 1 && memcmp(O, ref.data(), r * op.unit))) { fprintf(stderr, "%s: %s differs from simdutf (%llu, %llu)\n", key.c_str(), l.name.c_str(), (unsigned long long)r, (unsigned long long)r0); return 1; }
      }
      run.push_back(op.ref); have.push_back(true);
      size_t k = run.size(); std::vector<long> it(k); std::vector<double> best(k, 1e300), ipb(k, 0);
      for (size_t i = 0; i < k; i++) { if (!have[i]) continue; long m = 1; double t; for (;;) { t = now(); u64 a = 0; for (long j = 0; j < m; j++) a += run[i](); sink += a; t = now() - t; if (t > 1e5) break; m *= 4; } it[i] = std::max(1L, (long)(ms * 1e6 * m / t)); }
      for (int r = 0; r < rounds; r++) for (size_t q = 0; q < k; q++) {
        size_t i = (q + r) % k; if (!have[i]) continue;
        u64 i0 = r ? 0 : instrs(); double t = now(); u64 a = 0;
        for (long j = 0; j < it[i]; j++) a += run[i]();
        t = now() - t; sink += a; best[i] = std::min(best[i], t / it[i]);
        if (!r) ipb[i] = double(instrs() - i0) / it[i] / n;
      }
      printf("%-34s", key.c_str());
      for (size_t i = 0; i + 1 < k; i++) {
        if (!have[i]) { printf(" | %-24s", "-"); continue; }
        double s = best[k - 1] / best[i]; geo[std::string(op.name) + "#" + libs[i].name].push_back(s);
        printf(" | %9.1f %6.3f %5.2fx%s", best[i], ipb[i], s, s < 0.97 ? "*" : " ");
      }
      printf(" | %9.1f %6.3f  %6.1f GB/s\n", best[k - 1], ipb[k - 1], n / best[k - 1]);
    }
  }
  printf("-- geometric mean of the speedup over simdutf\n");
  for (auto &g : geo) { double s = 0; for (double x : g.second) s += log(x); printf("%-34s %5.2fx\n", g.first.c_str(), exp(s / g.second.size())); }
}
