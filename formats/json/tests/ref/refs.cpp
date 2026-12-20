// The C/C++ reference parsers, simdjson and yyjson, in the canonical form tests/canon.md
// describes: one line per document.
//
//   refs simdjson|yyjson BATCH      BATCH: documents, each a u32 LE length then the bytes
//   refs simdjson|yyjson -f FILE... one document per file; the line is prefixed "FILE "
//
// A line is `ERR` or `OK` and the value's tokens: `n` `t` `f`, `i<int>` (an integer that
// fits I64 or U64), `d<16 hex digits>` (the bits of the double), `s<hex>` / `k<hex>` (a
// string / a key, its UTF-8 bytes in hex), `[<count>` .. `]`, `{<count>` .. `}`.
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "simdjson.h"
extern "C" {
#include "yyjson.h"
}

static void hex(std::string &o, const char *p, size_t n) {
  static const char *H = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) { o += H[(uint8_t)p[i] >> 4]; o += H[(uint8_t)p[i] & 15]; }
}
static void dbl(std::string &o, double d) {
  uint64_t b; memcpy(&b, &d, 8);
  char t[24]; snprintf(t, sizeof t, " d%016" PRIx64, b); o += t;
}
static void sint(std::string &o, long long v) { char t[32]; snprintf(t, sizeof t, " i%lld", v); o += t; }
static void unum(std::string &o, unsigned long long v) { char t[32]; snprintf(t, sizeof t, " i%llu", v); o += t; }

// ---- simdjson (DOM) ----
static bool sj(std::string &o, simdjson::dom::element e) {
  using T = simdjson::dom::element_type;
  switch (e.type()) {
  case T::ARRAY: {
    simdjson::dom::array a = e.get_array();
    size_t n = 0; for (auto x : a) { (void)x; n++; }
    o += " [" + std::to_string(n);
    for (auto x : a) if (!sj(o, x)) return false;
    o += " ]"; return true;
  }
  case T::OBJECT: {
    simdjson::dom::object ob = e.get_object();
    size_t n = 0; for (auto f : ob) { (void)f; n++; }
    o += " {" + std::to_string(n);
    for (auto f : ob) { o += " k"; hex(o, f.key.data(), f.key.size()); if (!sj(o, f.value)) return false; }
    o += " }"; return true;
  }
  case T::INT64: sint(o, int64_t(e)); return true;
  case T::UINT64: unum(o, uint64_t(e)); return true;
  case T::DOUBLE: dbl(o, double(e)); return true;
  case T::STRING: { std::string_view s = e.get_string(); o += " s"; hex(o, s.data(), s.size()); return true; }
  case T::BOOL: o += bool(e) ? " t" : " f"; return true;
  case T::NULL_VALUE: o += " n"; return true;
  default: return false;
  }
}
static std::string run_simdjson(simdjson::dom::parser &p, const char *buf, size_t len) {
  simdjson::padded_string ps(buf, len);
  simdjson::dom::element e;
  if (p.parse(ps).get(e)) return "ERR";
  std::string o = "OK";
  if (!sj(o, e)) return "ERR";
  return o;
}

// ---- yyjson (immutable DOM, default flags: RFC 8259) ----
static void yy(std::string &o, yyjson_val *v) {
  switch (yyjson_get_type(v)) {
  case YYJSON_TYPE_ARR: {
    o += " [" + std::to_string(yyjson_arr_size(v));
    size_t i, m; yyjson_val *x; yyjson_arr_foreach(v, i, m, x) yy(o, x);
    o += " ]"; return;
  }
  case YYJSON_TYPE_OBJ: {
    o += " {" + std::to_string(yyjson_obj_size(v));
    size_t i, m; yyjson_val *k, *x;
    yyjson_obj_foreach(v, i, m, k, x) { o += " k"; hex(o, yyjson_get_str(k), yyjson_get_len(k)); yy(o, x); }
    o += " }"; return;
  }
  case YYJSON_TYPE_NUM:
    if (yyjson_is_sint(v)) sint(o, yyjson_get_sint(v));
    else if (yyjson_is_uint(v)) unum(o, yyjson_get_uint(v));
    else dbl(o, yyjson_get_real(v));
    return;
  case YYJSON_TYPE_STR: o += " s"; hex(o, yyjson_get_str(v), yyjson_get_len(v)); return;
  case YYJSON_TYPE_BOOL: o += yyjson_get_bool(v) ? " t" : " f"; return;
  case YYJSON_TYPE_NULL: o += " n"; return;
  default: o += " ?"; return;
  }
}
static std::string run_yyjson(const char *buf, size_t len) {
  yyjson_doc *d = yyjson_read(buf, len, 0);
  if (!d) return "ERR";
  std::string o = "OK";
  yy(o, yyjson_doc_get_root(d));
  yyjson_doc_free(d);
  return o;
}

static std::vector<char> slurp(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f) { perror(path); exit(2); }
  std::vector<char> b; char t[65536]; size_t n;
  while ((n = fread(t, 1, sizeof t, f)) > 0) b.insert(b.end(), t, t + n);
  fclose(f);
  return b;
}

int main(int argc, char **argv) {
  if (argc < 3) { fprintf(stderr, "usage: refs simdjson|yyjson BATCH | -f FILE...\n"); return 2; }
  bool simd = strcmp(argv[1], "simdjson") == 0;
  simdjson::dom::parser p;
  auto one = [&](const char *b, size_t n) { return simd ? run_simdjson(p, b, n) : run_yyjson(b, n); };
  if (strcmp(argv[2], "-f") == 0) {
    for (int i = 3; i < argc; i++) {
      std::vector<char> b = slurp(argv[i]);
      printf("%s %s\n", argv[i], one(b.data(), b.size()).c_str());
    }
    return 0;
  }
  std::vector<char> b = slurp(argv[2]);
  size_t at = 0;
  while (at + 4 <= b.size()) {
    uint32_t n; memcpy(&n, b.data() + at, 4); at += 4;
    if (at + n > b.size()) { fprintf(stderr, "truncated batch\n"); return 2; }
    std::string s = one(b.data() + at, n);
    fwrite(s.data(), 1, s.size(), stdout); fputc('\n', stdout);
    at += n;
  }
  return 0;
}
