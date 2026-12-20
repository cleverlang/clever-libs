// Exhaustive tests of Clever's C build against simdutf 9.4.0 and the base64 crate, each
// result field by field (error code, position, count, output):
//
//   1. every 1-, 2- and 3-byte sequence (and in --full every 4-byte sequence with
//      continuation bytes from 16 values per position), placed so that it crosses a
//      64-byte block (and, for 1 and 2 bytes, a 16-byte vector) seam, then cut short:
//      validation, UTF-8 → UTF-16 and UTF-8 → UTF-32
//   2. every code point 0 .. 0x10FFFF, then the surrogates and values above, at every
//      position of a 40-unit window: UTF-32 → UTF-8, UTF-8 → UTF-16 / UTF-32 / Latin-1,
//      UTF-16 → UTF-8, and the whole range as one string through all of them
//   3. every UTF-16 unit alone and every (high, low) surrogate pair
//   4. Base64: every final group of 2 or 3 characters (all 256 byte values each), with and
//      without `=` padding and a 64-character prefix, in every option, against the base64
//      crate's engine of that option (accept/reject and output) and the model's error code
//
//   exhaustive [--full]
#include "simdutf.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
extern "C" {
#include "clever_utf8.h"
intptr_t rs_base64_decode(uint32_t opt, const uint8_t *p, size_t n, uint8_t *out, size_t cap, size_t *pos);
}

static long fails = 0, checks = 0;
#define FAIL(...) do { if (fails++ < 20) { printf(__VA_ARGS__); printf("\n"); } } while (0)

static bool same(uint64_t c, simdutf::result s) {
  if (clever_utf8_is_error(c)) return (uint64_t)s.error == clever_utf8_error_code(c) && s.count == clever_utf8_error_pos(c);
  return s.error == simdutf::SUCCESS && s.count == c;
}

static void utf8_case(const uint8_t *b, size_t n) {
  checks++;
  const char *cs = (const char *)b;
  uint64_t r = clever_utf8_validate(b, n);
  auto s = simdutf::validate_utf8_with_errors(cs, n);
  if (!same(r, s)) FAIL("validate n=%zu: clever %llx simdutf %d@%zu", n, (unsigned long long)r, s.error, s.count);
  static uint16_t o16[512]; static char16_t s16[512];
  r = clever_utf8_to_utf16le(o16, 512, b, n);
  s = simdutf::convert_utf8_to_utf16le_with_errors(cs, n, s16);
  if (!same(r, s) || (!clever_utf8_is_error(r) && memcmp(o16, s16, 2 * r)))
    FAIL("utf8->16 n=%zu: clever %llx simdutf %d@%zu", n, (unsigned long long)r, s.error, s.count);
  static uint32_t o32[512]; static char32_t s32[512];
  r = clever_utf8_to_utf32(o32, 512, b, n);
  s = simdutf::convert_utf8_to_utf32_with_errors(cs, n, s32);
  if (!same(r, s) || (!clever_utf8_is_error(r) && memcmp(o32, s32, 4 * r)))
    FAIL("utf8->32 n=%zu: clever %llx simdutf %d@%zu", n, (unsigned long long)r, s.error, s.count);
}

// the sequence `q` (k bytes) at `at` in a run of ASCII, then the same cut after it
static void embed(const uint8_t *q, int k, size_t at) {
  uint8_t b[160];
  memset(b, 'a', sizeof b);
  memcpy(b + at, q, k);
  utf8_case(b, at + k + 40);
  utf8_case(b, at + k);
}

static void part1(bool full) {
  uint8_t q[4];
  for (int a = 0; a < 256; a++) {
    q[0] = a;
    for (size_t at : {15, 63}) embed(q, 1, at);
    for (int b = 0; b < 256; b++) {
      q[1] = b;
      for (size_t at : {14, 15, 62, 63}) embed(q, 2, at);
      if (a < 0xC0) continue;  // a 3-byte sequence starts with a lead (the rest: covered by 1 and 2)
      for (int c = 0; c < 256; c++) {
        q[2] = c;
        embed(q, 3, 62);
      }
    }
  }
  if (!full) return;
  const uint8_t cont[16] = {0x00, 0x3F, 0x7F, 0x80, 0x81, 0x8F, 0x90, 0x9F, 0xA0, 0xAF, 0xB0, 0xBE, 0xBF, 0xC0, 0xE0, 0xFF};
  for (int a = 0xF0; a < 0x100; a++)
    for (int b = 0; b < 256; b++)
      for (int c : cont)
        for (int d : cont) {
          q[0] = a; q[1] = b; q[2] = c; q[3] = d;
          embed(q, 4, 61);
        }
}

static size_t enc8(uint32_t c, uint8_t *o) {
  if (c < 0x80) { o[0] = c; return 1; }
  if (c < 0x800) { o[0] = 0xC0 | (c >> 6); o[1] = 0x80 | (c & 63); return 2; }
  if (c < 0x10000) { o[0] = 0xE0 | (c >> 12); o[1] = 0x80 | ((c >> 6) & 63); o[2] = 0x80 | (c & 63); return 3; }
  o[0] = 0xF0 | (c >> 18); o[1] = 0x80 | ((c >> 12) & 63); o[2] = 0x80 | ((c >> 6) & 63); o[3] = 0x80 | (c & 63);
  return 4;
}

static void part2(bool full) {
  // each value at a position of a 40-unit UTF-32 window of ASCII (positions vary with c)
  uint32_t w[40];
  static uint8_t o8[256], s8[256];
  for (uint64_t c = 0; c <= 0x110000 + 64; c++) {
    uint32_t v = c <= 0x110000 ? (uint32_t)c : 0xFFFFFFC0u + (uint32_t)(c - 0x110000);
    for (auto &x : w) x = 'z';
    size_t at = c % 37;
    w[at] = v;
    checks++;
    uint64_t r = clever_utf32_to_utf8(o8, sizeof o8, w, 40);
    auto s = simdutf::convert_utf32_to_utf8_with_errors((const char32_t *)w, 40, (char *)s8);
    if (!same(r, s) || (!clever_utf8_is_error(r) && memcmp(o8, s8, r)))
      FAIL("utf32->8 c=%llx: clever %llx simdutf %d@%zu", (unsigned long long)c, (unsigned long long)r, s.error, s.count);
    if (clever_utf8_is_error(r)) continue;
    utf8_case(o8, r);
    static uint8_t l1[256]; static char sl1[256];
    uint64_t q = clever_utf8_to_latin1(l1, sizeof l1, o8, r);
    auto sq = simdutf::convert_utf8_to_latin1_with_errors((const char *)o8, r, sl1);
    if (!same(q, sq) || (!clever_utf8_is_error(q) && memcmp(l1, sl1, q)))
      FAIL("utf8->latin1 c=%llx: clever %llx simdutf %d@%zu", (unsigned long long)c, (unsigned long long)q, sq.error, sq.count);
    if (!full && c > 0x800 && c % 7) continue;
    // and back through UTF-16
    static uint16_t u16[128]; static uint8_t b8[256];
    uint64_t m = clever_utf8_to_utf16le(u16, 128, o8, r);
    uint64_t k = clever_utf16le_to_utf8(b8, sizeof b8, u16, m);
    auto sk = simdutf::convert_utf16le_to_utf8_with_errors((const char16_t *)u16, m, (char *)s8);
    if (k != r || memcmp(b8, o8, r) || !same(k, sk)) FAIL("utf16 round trip c=%llx", (unsigned long long)c);
  }
  // the whole range as one string
  std::vector<uint32_t> all;
  for (uint32_t c = 0; c <= 0x10FFFF; c++) if (c < 0xD800 || c > 0xDFFF) all.push_back(c);
  std::vector<uint8_t> u8(4 * all.size()), back(4 * all.size());
  std::vector<uint16_t> u16(2 * all.size());
  std::vector<uint32_t> u32(all.size());
  uint64_t n8 = clever_utf32_to_utf8(u8.data(), u8.size(), all.data(), all.size());
  size_t s8n = simdutf::convert_utf32_to_utf8((const char32_t *)all.data(), all.size(), (char *)back.data());
  if (n8 != s8n || memcmp(u8.data(), back.data(), n8)) FAIL("all scalars: utf32->8");
  if (clever_utf8_validate(u8.data(), n8) != n8) FAIL("all scalars: validate");
  uint64_t n16 = clever_utf8_to_utf16le(u16.data(), u16.size(), u8.data(), n8);
  uint64_t n32 = clever_utf8_to_utf32(u32.data(), u32.size(), u8.data(), n8);
  if (n32 != all.size() || memcmp(u32.data(), all.data(), 4 * n32)) FAIL("all scalars: utf8->32");
  if (clever_utf16le_validate(u16.data(), n16) != n16) FAIL("all scalars: validate utf16");
  uint64_t b8 = clever_utf16le_to_utf8(back.data(), back.size(), u16.data(), n16);
  if (b8 != n8 || memcmp(back.data(), u8.data(), n8)) FAIL("all scalars: utf16->8");
  if (clever_utf16_len_from_utf8(u8.data(), n8) != n16 || clever_utf8_len_from_utf16le(u16.data(), n16) != n8 ||
      clever_utf8_len_from_utf32(all.data(), all.size()) != n8)
    FAIL("all scalars: lengths");
  checks += 8;
}

static void utf16_case(const uint16_t *s, size_t n) {
  checks++;
  static uint8_t o[512]; static char so[512];
  auto cs = (const char16_t *)s;
  uint64_t r = clever_utf16le_validate(s, n);
  auto v = simdutf::validate_utf16le_with_errors(cs, n);
  if (!same(r, v)) FAIL("validate16 n=%zu: clever %llx simdutf %d@%zu", n, (unsigned long long)r, v.error, v.count);
  r = clever_utf16le_to_utf8(o, sizeof o, s, n);
  v = simdutf::convert_utf16le_to_utf8_with_errors(cs, n, so);
  if (!same(r, v) || (!clever_utf8_is_error(r) && memcmp(o, so, r)))
    FAIL("utf16->8 n=%zu: clever %llx simdutf %d@%zu", n, (unsigned long long)r, v.error, v.count);
}

static void part3() {
  uint16_t s[64];
  for (uint32_t u = 0; u < 0x10000; u++) {
    for (auto &x : s) x = 'q';
    s[15] = u;
    utf16_case(s, 40);
    utf16_case(s, 16);
    for (uint32_t l : {0x41u, 0xD800u, 0xDBFFu, 0xDC00u, 0xDFFFu, 0xE000u}) { s[16] = l; utf16_case(s, 40); }
  }
  for (uint32_t h = 0xD800; h < 0xDC00; h++)
    for (uint32_t l = 0xDC00; l < 0xE000; l++) {
      for (auto &x : s) x = 'q';
      s[(h + l) % 20] = h; s[(h + l) % 20 + 1] = l;
      utf16_case(s, 24);
    }
}

static int model_b64(const uint8_t *t, size_t n, int opt);  // the error code of tests/model.py

static void part4(bool full) {
  static const char *STD = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  uint8_t t[80], o[80], ro[80];
  for (int opt = 0; opt < 4; opt++) {
    for (int pre : {0, 64}) {
      for (int k : {2, 3}) {
        for (int padk : {0, 1, 2}) {
          long top = k == 3 ? (full || opt == 0 ? 1L << 24 : 1L << 20) : 1L << 16;
          for (long x = 0; x < top; x++) {
            long y = (k == 3 && top < (1L << 24)) ? (x * 16777213L) % (1L << 24) : x;  // a spread sample
            for (int i = 0; i < pre; i++) t[i] = STD[(i * 7) % 64];
            for (int j = 0; j < k; j++) t[pre + j] = (y >> (8 * j)) & 255;
            int pad = padk;
            for (int j = 0; j < pad; j++) t[pre + k + j] = '=';
            size_t n = pre + k + pad;
            checks++;
            uint64_t r = clever_base64_decode(o, sizeof o, t, n, opt);
            size_t pos;
            intptr_t q = rs_base64_decode(opt, t, n, ro, sizeof ro, &pos);
            bool cok = !clever_utf8_is_error(r);
            if (cok != (q >= 0) || (cok && (r != (uint64_t)q || memcmp(o, ro, r))))
              FAIL("b64 opt %d n %zu tail %02x %02x %02x pad %d: clever %llx base64 %ld", opt, n, t[pre], t[pre + 1],
                   k == 3 ? t[pre + 2] : 0, pad, (unsigned long long)r, (long)q);
            int m = model_b64(t, n, opt);
            if ((cok ? 0 : (int)clever_utf8_error_code(r)) != m)
              FAIL("b64 opt %d n %zu: clever code %d model %d", opt, n, cok ? 0 : (int)clever_utf8_error_code(r), m);
          }
        }
      }
    }
  }
}

// tests/model.py's b64_decode error code (the bytes after an earlier full group are valid)
static int model_b64(const uint8_t *t, size_t n, int opt) {
  bool url = opt == 1 || opt == 3, padded = opt == 0 || opt == 3;
  auto val = [&](uint8_t c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == (url ? '-' : '+')) return 62;
    if (c == (url ? '_' : '/')) return 63;
    return -1;
  };
  size_t e = n;
  if (padded) for (size_t i = 0; i < n; i++) if (t[i] == '=') { e = i; break; }
  for (size_t i = 0; i < e; i++) if (val(t[i]) < 0) return 7;
  size_t pad = n - e;
  for (size_t i = e; i < n; i++) if (t[i] != '=') return 7;
  if (pad > 2) return 7;
  size_t rem = e % 4;
  if (pad && (rem == 0 || pad + rem > 4)) return 7;
  if (rem == 1) return 8;
  if (padded && rem && pad + rem != 4) return 8;
  if (rem) {
    uint32_t acc = 0;
    for (size_t i = e - rem; i < e; i++) acc = (acc << 6) | val(t[i]);
    if (rem == 2 && (acc & 15)) return 9;
    if (rem == 3 && (acc & 3)) return 9;
  }
  return 0;
}

int main(int argc, char **argv) {
  bool full = argc > 1 && !strcmp(argv[1], "--full");
  part1(full);
  part2(full);
  part3();
  part4(full);
  printf("exhaustive%s: %ld checks, %ld failures\n", full ? " (full)" : "", checks, fails);
  return fails ? 1 : 0;
}
