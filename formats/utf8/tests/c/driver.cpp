// The differential driver: runs each case of a case file through Clever's C build, simdutf
// 9.4.0 and the Rust crates (bench/rust), and prints one line per case for
// tests/difftest.py, which compares every line with the model (tests/model.py).
//
//   driver CASES        (CASES: records of u8 op, u8 opt, u16 0, u32 cap, u32 len, then
//                        len input units of 1, 2 or 4 bytes; cap in output units)
//
// Output: "i T=code:value:hash ..." per case, T one of C (Clever), S (simdutf), F (simdutf8
// compat), B (base64 crate), M (base64-simd). code 0: success, value the count, hash the
// FNV-1a 64 of the output units' bytes; otherwise the implementation's error code and
// position (0 if it reports none). Every input and output lives in its own exact-size heap
// block, so an access outside one is an ASan error.
extern "C" {
#include "clever_utf8.h"
}
#include "simdutf.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" {
int rs_simdutf8_basic(const uint8_t *p, size_t n);
int rs_simdutf8_compat(const uint8_t *p, size_t n, size_t *up_to, size_t *err_len);
intptr_t rs_base64_encode(uint32_t opt, const uint8_t *p, size_t n, uint8_t *out, size_t cap);
intptr_t rs_base64_decode(uint32_t opt, const uint8_t *p, size_t n, uint8_t *out, size_t cap, size_t *pos);
intptr_t rs_base64simd_encode(uint32_t opt, const uint8_t *p, size_t n, uint8_t *out, size_t cap);
intptr_t rs_base64simd_decode(uint32_t opt, const uint8_t *p, size_t n, uint8_t *out, size_t cap);
}

static uint64_t fnv(const void *p, size_t n) {
  const uint8_t *b = (const uint8_t *)p;
  uint64_t h = 0xcbf29ce484222325ull;
  for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 0x100000001b3ull; }
  return h;
}

static void put(char t, long code, uint64_t v, uint64_t h) {
  printf(" %c=%ld:%llu:%016llx", t, code, (unsigned long long)v, (unsigned long long)h);
}

// a Clever result: count and hash of `unit`-byte output units, or the error
static void clv(uint64_t r, const void *out, size_t unit) {
  if (clever_utf8_is_error(r)) put('C', (long)clever_utf8_error_code(r), clever_utf8_error_pos(r), 0);
  else put('C', 0, r, out ? fnv(out, r * unit) : 0);
}

static void sres(simdutf::result r, const void *out, size_t unit) {
  if (r.error != simdutf::error_code::SUCCESS) put('S', (long)r.error, r.count, 0);
  else put('S', 0, r.count, out ? fnv(out, r.count * unit) : 0);
}

template <class T> static T *block(size_t n) { return (T *)malloc(n ? n * sizeof(T) : 1); }

int main(int argc, char **argv) {
  FILE *f = fopen(argv[1], "rb");
  if (!f) { perror(argv[1]); return 2; }
  std::vector<uint8_t> all;
  uint8_t chunk[1 << 16];
  size_t k;
  while ((k = fread(chunk, 1, sizeof chunk, f)) > 0) all.insert(all.end(), chunk, chunk + k);
  fclose(f);
  size_t at = 0, idx = 0;
  while (at + 12 <= all.size()) {
    uint8_t op = all[at], opt = all[at + 1];
    uint32_t cap, len;
    memcpy(&cap, &all[at + 4], 4);
    memcpy(&len, &all[at + 8], 4);
    at += 12;
    size_t unit = (op == 1 || op == 5 || op == 12) ? 2 : (op == 2 || op == 6 || op == 13) ? 4 : 1;
    uint8_t *in = block<uint8_t>(len * unit);
    memcpy(in, &all[at], len * unit);
    at += len * unit;
    const char *cs = (const char *)in;
    const uint16_t *u16 = (const uint16_t *)in;
    const uint32_t *u32 = (const uint32_t *)in;
    printf("%zu", idx++);
    switch (op) {
    case 0: {  // UTF-8 validation
      clv(clever_utf8_validate(in, len), nullptr, 1);
      sres(simdutf::validate_utf8_with_errors(cs, len), nullptr, 1);
      if (simdutf::validate_utf8(cs, len) != (simdutf::validate_utf8_with_errors(cs, len).error == 0)) put('S', 99, 0, 0);
      size_t up, el;
      int ok = rs_simdutf8_compat(in, len, &up, &el);
      put('F', ok ? 0 : 1, up, el);
      if (rs_simdutf8_basic(in, len) != ok) put('F', 99, 0, 0);
      break;
    }
    case 1:
      clv(clever_utf16le_validate(u16, len), nullptr, 2);
      sres(simdutf::validate_utf16le_with_errors((const char16_t *)u16, len), nullptr, 2);
      break;
    case 2:
      clv(clever_utf32_validate(u32, len), nullptr, 4);
      sres(simdutf::validate_utf32_with_errors((const char32_t *)u32, len), nullptr, 4);
      break;
    case 3: {
      uint16_t *o = block<uint16_t>(cap);
      clv(clever_utf8_to_utf16le(o, cap, in, len), o, 2);
      free(o);
      char16_t *s = block<char16_t>(len);
      sres(simdutf::convert_utf8_to_utf16le_with_errors(cs, len, s), s, 2);
      free(s);
      break;
    }
    case 4: {
      uint32_t *o = block<uint32_t>(cap);
      clv(clever_utf8_to_utf32(o, cap, in, len), o, 4);
      free(o);
      char32_t *s = block<char32_t>(len);
      sres(simdutf::convert_utf8_to_utf32_with_errors(cs, len, s), s, 4);
      free(s);
      break;
    }
    case 5: {
      uint8_t *o = block<uint8_t>(cap);
      clv(clever_utf16le_to_utf8(o, cap, u16, len), o, 1);
      free(o);
      char *s = block<char>(3 * (size_t)len);
      sres(simdutf::convert_utf16le_to_utf8_with_errors((const char16_t *)u16, len, s), s, 1);
      free(s);
      break;
    }
    case 6: {
      uint8_t *o = block<uint8_t>(cap);
      clv(clever_utf32_to_utf8(o, cap, u32, len), o, 1);
      free(o);
      char *s = block<char>(4 * (size_t)len);
      sres(simdutf::convert_utf32_to_utf8_with_errors((const char32_t *)u32, len, s), s, 1);
      free(s);
      break;
    }
    case 7: {
      uint8_t *o = block<uint8_t>(cap);
      clv(clever_latin1_to_utf8(o, cap, in, len), o, 1);
      free(o);
      char *s = block<char>(2 * (size_t)len);
      size_t w = simdutf::convert_latin1_to_utf8(cs, len, s);
      put('S', 0, w, fnv(s, w));
      free(s);
      break;
    }
    case 8: {
      uint8_t *o = block<uint8_t>(cap);
      clv(clever_utf8_to_latin1(o, cap, in, len), o, 1);
      free(o);
      char *s = block<char>(len);
      sres(simdutf::convert_utf8_to_latin1_with_errors(cs, len, s), s, 1);
      free(s);
      break;
    }
    case 9: {  // Base64 encode
      uint8_t *o = block<uint8_t>(cap);
      clv(clever_base64_encode(o, cap, in, len, opt), o, 1);
      free(o);
      auto so = (simdutf::base64_options)opt;
      size_t need = simdutf::base64_length_from_binary(len, so);
      char *s = block<char>(need);
      size_t w = simdutf::binary_to_base64(cs, len, s, so);
      put('S', 0, w, fnv(s, w));
      free(s);
      uint8_t *b = block<uint8_t>(need);
      intptr_t r = rs_base64_encode(opt, in, len, b, need);
      put('B', r < 0 ? r : 0, r < 0 ? 0 : r, r < 0 ? 0 : fnv(b, r));
      r = rs_base64simd_encode(opt, in, len, b, need);
      put('M', r < 0 ? r : 0, r < 0 ? 0 : r, r < 0 ? 0 : fnv(b, r));
      free(b);
      break;
    }
    case 10: {  // Base64 decode
      uint8_t *o = block<uint8_t>(cap);
      clv(clever_base64_decode(o, cap, in, len, opt), o, 1);
      free(o);
      size_t need = simdutf::maximal_binary_length_from_base64(cs, len);
      char *s = block<char>(need);
      size_t ol = need;
      auto r = simdutf::base64_to_binary_safe(cs, len, s, ol, (simdutf::base64_options)opt,
                                              simdutf::last_chunk_handling_options::strict);
      if (r.error) put('S', (long)r.error, r.count, 0);
      else put('S', 0, ol, fnv(s, ol));
      free(s);
      size_t big = len / 4 * 3 + 3;
      uint8_t *b = block<uint8_t>(big);
      size_t pos;
      intptr_t q = rs_base64_decode(opt, in, len, b, big, &pos);
      put('B', q < 0 ? q : 0, q < 0 ? pos : q, q < 0 ? 0 : fnv(b, q));
      q = rs_base64simd_decode(opt, in, len, b, big);
      put('M', q < 0 ? q : 0, q < 0 ? 0 : q, q < 0 ? 0 : fnv(b, q));
      free(b);
      break;
    }
    case 11:
      put('C', 0, clever_utf16_len_from_utf8(in, len), 0);
      put('S', 0, simdutf::utf16_length_from_utf8(cs, len), 0);
      break;
    case 12:
      put('C', 0, clever_utf8_len_from_utf16le(u16, len), 0);
      put('S', 0, simdutf::utf8_length_from_utf16le((const char16_t *)u16, len), 0);
      break;
    case 13:
      put('C', 0, clever_utf8_len_from_utf32(u32, len), 0);
      put('S', 0, simdutf::utf8_length_from_utf32((const char32_t *)u32, len), 0);
      break;
    case 14:
      put('C', 0, clever_utf8_len_from_latin1(in, len), 0);
      put('S', 0, simdutf::utf8_length_from_latin1(cs, len), 0);
      break;
    case 15: {  // the Base64 size functions
      put('C', 0, clever_base64_encoded_len(len, opt), 0);
      put('S', 0, simdutf::base64_length_from_binary(len, (simdutf::base64_options)opt), 0);
      put('D', 0, clever_base64_decoded_len(in, len, opt), 0);
      break;
    }
    }
    printf("\n");
    free(in);
  }
  return 0;
}
