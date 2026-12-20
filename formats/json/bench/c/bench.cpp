// bench/c: clever-json next to simdjson and yyjson, in one process, every library built
// from source with the same compiler and flags (bench/run.py).
//
//   bench info                       simdjson's active implementation
//   bench time LIB OP FILE ITERS     LIB clever|simdjson|yyjson, OP validate|minify|parse|
//                                    roundtrip|stage1: prints "ns-per-call digest" after
//                                    checking that every call gave the same result
//
// What each OP is, per library (BENCHMARKS.md, "What is compared"):
//   parse      clever_json_parse (tape, unescaped strings, parsed numbers);
//              simdjson dom::parser::parse; yyjson_read_opts into a preallocated pool
//   validate   clever_json_validate (no tape); simdjson's DOM parse (it has no validator
//              that does less); yyjson's read (same)
//   minify     clever_json_minify; simdjson::minify (neither validates); yyjson: none
//   roundtrip  parse + write minified JSON: clever_json_parse + clever_json_write;
//              yyjson read + yyjson_write_opts; simdjson DOM parse + simdjson::minify(element)
//   stage1     stage 1 alone: Clever's clever_json_stage1, simdjson's internal stage1
//              (profiling only; the token counts differ, simdjson indexes no scalar ends)
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "simdjson.h"
extern "C" {
#include "yyjson.h"
#include "clever_json.h"
}

static std::string slurp(const std::string &path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) { std::fprintf(stderr, "cannot read %s\n", path.c_str()); std::exit(2); }
  std::ostringstream s;
  s << f.rdbuf();
  return s.str();
}

static uint64_t fnv(const void *p, size_t n, uint64_t h = 1469598103934665603ull) {
  auto b = static_cast<const uint8_t *>(p);
  for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;
  return h;
}

// Clever's buffers, sized by its *_size exports and allocated once, outside the timed loop.
struct Work {
  std::vector<uint32_t> idx;
  std::vector<uint64_t> tape, stack;
  std::vector<uint8_t> strs, out;
  explicit Work(size_t n)
      : idx(clever_json_idx_size(n)), tape(clever_json_tape_size(n)), stack(clever_json_stack_size()),
        strs(clever_json_strs_size(n)), out(clever_json_write_size(n)) {}
};

static int timeit(const std::string &lib, const std::string &op, const std::string &file, size_t iters) {
  std::string doc = slurp(file);
  size_t n = doc.size();
  // every library reads the same buffer, padded as simdjson and Clever's parse want
  simdjson::padded_string ps(doc);
  const uint8_t *p = reinterpret_cast<const uint8_t *>(ps.data());
  Work w(n);
  simdjson::dom::parser sj;
  if (sj.allocate(n + 64)) return 3;
  std::vector<char> smin(n + simdjson::SIMDJSON_PADDING);
  // yyjson: a pool allocator big enough for the document, so no malloc in the loop
  size_t yymax = yyjson_read_max_memory_usage(n, 0);
  std::vector<uint8_t> yypool(yymax + 4096);
  yyjson_alc alc;
  yyjson_alc_pool_init(&alc, yypool.data(), yypool.size());
  size_t yywmax = 2 * n + 4096;
  std::vector<uint8_t> yywpool(yywmax * 2);
  yyjson_alc walc;
  yyjson_alc_pool_init(&walc, yywpool.data(), yywpool.size());
  const char *yylast = nullptr;

  auto once = [&]() -> uint64_t {
    if (lib == "clever") {
      if (op == "validate") return clever_json_validate(p, n, w.idx.data(), w.idx.size(), w.stack.data(), w.stack.size()) == 0;
      if (op == "stage1") {
        uint64_t k = clever_json_stage1(p, n, w.idx.data(), w.idx.size());
        return clever_json_is_error(k) ? 0 : k;
      }
      if (op == "minify") {
        uint64_t m = clever_json_minify(p, n, w.out.data(), w.out.size());
        return clever_json_is_error(m) ? 0 : m;
      }
      if (op == "parse" || op == "roundtrip") {
        uint64_t t = clever_json_parse(p, n + 64, n, w.idx.data(), w.idx.size(), w.tape.data(), w.tape.size(),
                                       w.strs.data(), w.strs.size(), w.stack.data(), w.stack.size());
        if (clever_json_is_error(t)) return 0;
        if (op == "parse") return t;
#ifdef CLEVER_JSON_HAS_WRITE
        uint64_t m = clever_json_write(w.tape.data(), w.tape.size(), t, w.strs.data(), w.strs.size(), w.out.data(), w.out.size(),
                                       w.stack.data(), w.stack.size());
        return clever_json_is_error(m) ? 0 : m;
#else
        return 0;
#endif
      }
    }
    if (lib == "simdjson") {
      if (op == "stage1") {
        // simdjson's own stage 1 (the parser's internal implementation; for profiling)
        if (sj.implementation->stage1(p, n, simdjson::stage1_mode::regular)) return 0;
        return sj.implementation->n_structural_indexes;
      }
      if (op == "validate" || op == "parse") return sj.parse(p, n, false).error() ? 0 : 1;
      if (op == "minify") {
        size_t len = 0;
        return simdjson::minify(ps.data(), n, smin.data(), len) ? 0 : len;
      }
      if (op == "roundtrip") {
        simdjson::dom::element e;
        if (sj.parse(p, n, false).get(e)) return 0;
        std::string s = simdjson::to_string(e);
        return s.size();
      }
    }
    if (lib == "yyjson") {
      if (op == "validate" || op == "parse" || op == "roundtrip") {
        yyjson_alc_pool_init(&alc, yypool.data(), yypool.size());
        yyjson_doc *d = yyjson_read_opts((char *)p, n, 0, &alc, nullptr);
        if (!d) return 0;
        if (op != "roundtrip") return yyjson_doc_get_read_size(d);
        yyjson_alc_pool_init(&walc, yywpool.data(), yywpool.size());
        size_t len = 0;
        char *o = yyjson_write_opts(d, 0, &walc, &len, nullptr);
        if (!o) return 0;
        yylast = o;
        return len;
      }
    }
    std::fprintf(stderr, "no %s for %s\n", op.c_str(), lib.c_str());
    std::exit(2);
  };
  auto digest = [&](uint64_t r) -> uint64_t {
    if (lib == "clever" && op == "minify") return fnv(w.out.data(), r);
    if (lib == "clever" && op == "parse") return fnv(w.tape.data(), 8 * r);
    if (lib == "clever" && op == "roundtrip") return fnv(w.out.data(), r);
    if (lib == "simdjson" && op == "minify") return fnv(smin.data(), r);
    if (lib == "yyjson" && op == "roundtrip") return yylast ? fnv(yylast, r) : 0;
    return r;
  };
  uint64_t first = once(), want = digest(first);
  if (!first) { std::fprintf(stderr, "%s %s failed on %s\n", lib.c_str(), op.c_str(), file.c_str()); return 1; }
  for (int k = 0; k < 10; k++) if (digest(once()) != want) { std::fprintf(stderr, "result changed\n"); return 1; }
  auto start = std::chrono::steady_clock::now();
  uint64_t bad = 0;
  for (size_t i = 0; i < iters; i++) bad += once() != first;
  auto end = std::chrono::steady_clock::now();
  if (bad || digest(first) != want) { std::fprintf(stderr, "result changed\n"); return 1; }
  double ns = std::chrono::duration<double, std::nano>(end - start).count() / double(iters);
  std::printf("%.3f %016llx\n", ns, (unsigned long long)want);
  return 0;
}

int main(int argc, char **argv) {
  if (argc == 2 && std::string(argv[1]) == "info") {
    std::puts(simdjson::get_active_implementation()->name().c_str());
    return 0;
  }
  if (argc == 6 && std::string(argv[1]) == "time")
    return timeit(argv[2], argv[3], argv[4], std::strtoull(argv[5], nullptr, 10));
  std::fprintf(stderr, "usage: bench info | time LIB OP FILE ITERS\n");
  return 2;
}
