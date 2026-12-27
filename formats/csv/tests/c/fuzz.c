// The C ABI against an oracle that reads and writes a byte at a time, on random inputs.
//
//     fuzz SEED CASES [MAXLEN]
//
// Built with ASan and UBSan by tests/run.sh; every buffer is a heap block of exactly its size.
// For each input: the tape, the contents of every field and the exact error of clever_csv_index;
// validate; the record reader over the whole input and over every kind of prefix; the parallel
// index; tapes that are too short; the writers with random options, with a buffer of exactly the
// size and one byte less.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_csv.h"
#include "clever_csv_parallel.h"

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
enum { LENIENT = 1, FLEXIBLE = 2, SKIP_BLANK = 4, SKIP_BOM = 8, UTF8 = 16, PARTIAL = 32 };
enum { W_LF = 1, W_ALL = 2, W_REJECT = 4, W_PREFIX = 8 };
enum { OK, ROOM, ARG, UNTERMINATED, QUOTE, AFTER, WIDTH, BADUTF8, LONG, COLUMNS, RECORDS, LARGE, MORE };
#define NONE UINT64_MAX

static u64 rs;
static u64 rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs * 0x2545F4914F6CDD1Dull >> 11; }
static u64 below(u64 n) { return rnd() % n; }

// ---- the oracle ---------------------------------------------------------------------------------
typedef struct { u64 end, at, len; } Field;  // contents at text[at .. at + len)
typedef struct {
  Field *f; u64 fields; u64 *first; u64 *next; u64 records, done; u8 *text; u64 used;
  int code; u64 off, row, col, from;
} Parse;

static int utf8_bad(const u8 *b, u64 n, u64 *at) {
  for (u64 i = 0; i < n;) {
    u8 c = b[i];
    int k = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;
    int ok = k >= 0 && i + k < n;
    for (int j = 1; ok && j <= k; j++) ok = (b[i + j] & 0xC0) == 0x80;
    if (ok && c == 0xE0) ok = b[i + 1] >= 0xA0;
    if (ok && c == 0xED) ok = b[i + 1] < 0xA0;
    if (ok && c == 0xF0) ok = b[i + 1] >= 0x90;
    if (ok && c == 0xF4) ok = b[i + 1] < 0x90;
    if (!ok) { *at = i; return 1; }
    i += k + 1;
  }
  return 0;
}

#define FAIL(c, o, r, k) do { p->code = c; p->off = o; p->row = r; p->col = k; return; } while (0)
static void oracle(Parse *p, const u8 *b, u64 n, u8 d, u32 fl, const u64 *lim) {
  p->fields = p->records = p->used = p->done = 0; p->code = OK; p->off = p->row = p->col = 0;
  u64 bad, i = 0, width = 0;
  if ((fl & SKIP_BOM) && n >= 3 && !memcmp(b, "\xEF\xBB\xBF", 3)) i = 3;
  int first = 1;
  p->from = i;
  if ((fl & UTF8) && utf8_bad(b, n, &bad)) { FAIL(BADUTF8, bad, 0, 0); }
  for (;;) {
    if (fl & SKIP_BLANK) while (i < n && (b[i] == '\r' || b[i] == '\n')) i++;
    if (first) { p->from = i; first = 0; }
    if (i >= n) return;
    u64 row = p->records, start = i, base = p->fields;
    if (row >= lim[2]) FAIL(RECORDS, i, row, 0);
    if (lim[1] == 0) FAIL(COLUMNS, i, row, 0);
    for (;;) {  // a field
      u64 col = p->fields - base, at = p->used, open = i;
      int quoted = i < n && b[i] == '"', in = quoted;
      if (quoted) i++;
      while (i < n) {
        u8 c = b[i];
        if (in) {
          if (c == '"') {
            if (i + 1 < n && b[i + 1] == '"') { i++; }
            else {
              in = 0; i++;
              if (i < n && b[i] != d && b[i] != '\r' && b[i] != '\n') {
                if (!(fl & LENIENT)) FAIL(AFTER, i, row, col);
              }
              continue;
            }
          }
        } else {
          if (c == d || c == '\r' || c == '\n') break;
          if (c == '"' && !(fl & LENIENT)) FAIL(QUOTE, i, row, col);
        }
        if (p->used - at >= lim[0]) FAIL(LONG, i, row, col);
        p->text[p->used++] = c;
        i++;
      }
      if (in) FAIL(UNTERMINATED, open, row, col);
      p->f[p->fields++] = (Field){i, at, p->used - at};
      if (i < n && b[i] == d) {
        if (p->fields - base >= lim[1]) FAIL(COLUMNS, i, row, p->fields - base);
        i++;
        continue;
      }
      break;
    }
    if (i < n) i += b[i] == '\r' && i + 1 < n && b[i + 1] == '\n' ? 2 : 1;
    u64 count = p->fields - base;
    if (!(fl & FLEXIBLE) && row > 0 && count != width) FAIL(WIDTH, start, row, count < width ? count : width);
    if (row == 0) width = count;
    p->first[row] = base;
    p->next[row] = i;
    p->records++;
    p->done = p->fields;  // without those of a record that fails
  }
}

static int formula(const u8 *f, u64 n) { return n && memchr("=+-@\t\r", f[0], 6) != 0; }
static u64 oracle_field(u8 *o, const u8 *f, u64 n, int only, u8 d, u32 w) {
  int pre = (w & W_PREFIX) && !(w & W_REJECT) && formula(f, n), q = (w & W_ALL) != 0 || (only && !n);
  if (n >= 3 && !memcmp(f, "\xEF\xBB\xBF", 3)) q = 1;
  if (pre && d == '\'') q = 1;
  for (u64 i = 0; i < n; i++) if (f[i] == d || f[i] == '"' || f[i] == '\r' || f[i] == '\n') q = 1;
  u64 k = 0;
  if (q) o[k++] = '"';
  if (pre) o[k++] = '\'';
  for (u64 i = 0; i < n; i++) { if (f[i] == '"') o[k++] = '"'; o[k++] = f[i]; }
  if (q) o[k++] = '"';
  return k;
}

// ---- inputs -------------------------------------------------------------------------------------
static u64 put(u8 *b, u64 n, const char *s, u64 k) { memcpy(b + n, s, k); return n + k; }
static const char *PIECE[] = {"a", ",", "\"", "\"\"", "\r", "\n", "\r\n", ";", "'", "=", "\0", "\xEF\xBB\xBF",
  "\xC3\xA9", "\xF0\x9F\x98\x80", "\xFF", "\xC3", "\",\"", "\"\n\"", "\"\"\"", " ", "\t", "abc", "-1"};
static const u8 PLEN[] = {1, 1, 1, 2, 1, 1, 2, 1, 1, 1, 1, 3, 2, 4, 1, 1, 3, 3, 3, 1, 1, 3, 2};
enum { PIECES = sizeof PLEN };

static u64 soup(u8 *b, u64 max) {
  u64 n = 0;
  while (n + 4 <= max) { u64 k = below(PIECES); n = put(b, n, PIECE[k], PLEN[k]); }
  return n;
}
// A well-formed file: mostly one width, with fields of any kind.
static u64 document(u8 *b, u64 max, u8 d) {
  u64 n = below(20) ? 0 : put(b, 0, "\xEF\xBB\xBF", 3), width = below(6) ? 1 + below(6) : 1 + below(90);
  int style = below(4), quotes = below(5), long_ = below(8) == 0, ragged = below(12) == 0;
  while (n + 64 < max) {
    u64 w = ragged && !below(4) ? 1 + below(5) : width;
    for (u64 k = 0; k < w && n + 48 < max; k++) {
      if (k) b[n++] = d;
      u64 len = long_ && !below(9) ? below(max - n - 40) : below(quotes ? 9 : 14);
      if (len > max - n - 40) len = max - n - 40;
      if (below(5) < (u64)quotes) {
        b[n++] = '"';
        for (u64 i = 0; i < len / 2; i++) {
          u64 x = below(24);
          if (x == 0) n = put(b, n, "\"\"", 2);
          else b[n++] = x == 1 ? d : x == 2 ? '\n' : x == 3 ? '\r' : (u8)('a' + x);
        }
        b[n++] = '"';
      } else for (u64 i = 0; i < len; i++) {
        u64 x = below(60);
        if (x == 0 && i + 2 <= len) { n = put(b, n, "\xC3\xA9", 2); i++; }
        else b[n++] = (u8)(x == 1 ? '=' : x == 2 ? '-' : 'a' + x % 26);
      }
    }
    int s = style == 3 ? (int)below(3) : style;
    n = s == 0 ? put(b, n, "\n", 1) : s == 1 ? put(b, n, "\r\n", 2) : put(b, n, "\r", 1);
    if (!below(40)) b[n++] = '\n';
  }
  if (!below(3)) while (n && (b[n - 1] == '\n' || b[n - 1] == '\r')) n--;
  return n;
}
static u64 make(u8 *b, u64 max, u8 d) {
  if (below(4) == 0) return soup(b, max);
  u64 n = document(b, max, d);
  if (below(3) == 0) for (u64 k = 1 + below(3); k-- && n;) {  // damage it
    u64 i = below(n), j = below(PIECES);
    if (below(2)) b[i] = (u8)PIECE[j][0]; else { memmove(b + i, b + i + 1, n - i - 1); n--; }
  }
  return n;
}

// ---- the checks ---------------------------------------------------------------------------------
static const u8 *IN; static u64 N; static u8 D; static u32 FL; static u64 LIM[3]; static u64 CASE, SEED;
static void die(const char *what, u64 a, u64 b) {
  printf("FAIL %s: %llu, expected %llu (seed %llu case %llu, %llu bytes, delimiter %d flags %u limits %lld %lld %lld)\n",
    what, (unsigned long long)a, (unsigned long long)b, (unsigned long long)SEED, (unsigned long long)CASE,
    (unsigned long long)N, D, FL, (long long)LIM[0], (long long)LIM[1], (long long)LIM[2]);
  for (u64 i = 0; i < N && i < 400; i++) printf("%02x", IN[i]);
  printf("\n");
  exit(1);
}
#define EQ(what, a, b) do { u64 x_ = (a), y_ = (b); if (x_ != y_) die(what, x_, y_); } while (0)

static void same_error(const char *what, u32 code, const u64 *info, const Parse *p) {
  EQ(what, code, p->code);
  if (code) { EQ("offset", info[4], p->off); EQ("row", info[5], p->row); EQ("column", info[6], p->col); }
}

static void fields_of(const Parse *p, const u32 *ends, u64 count, u64 from) {
  u8 *out = malloc(N + 1);
  for (u64 r = 0; r < p->records; r++) {
    u64 z = r + 1 < p->records ? p->first[r + 1] : p->fields;
    for (u64 k = p->first[r]; k < z; k++) {
      u64 span[3];
      EQ("end", ends[k] & 0x7FFFFFFF, p->f[k].end);
      EQ("field", clever_csv_field(IN, N, ends, count, from, FL, k, k - p->first[r], span, 3), 1);
      const u8 *got = IN + span[0];
      u64 len = span[1];
      if (span[2]) {
        u8 *raw = malloc(len ? len : 1); memcpy(raw, got, len);
        len = clever_csv_unescape_field(raw, len, out, len);
        free(raw);
        got = out;
      }
      EQ("length", len, p->f[k].len);
      EQ("contents", memcmp(got, p->text + p->f[k].at, len), 0);
    }
  }
  free(out);
}

static void by_row(const Parse *p, u32 *ends, u64 room) {
  u64 at = 0, row = 0, width = 0, info[8];
  for (;;) {
    // a prefix of the input: the same record, or more is wanted, or the same error
    if (below(3) == 0) {
      u64 cut = at + (below(2) ? below(N - at + 1) : below(N - at + 1 < 130 ? N - at + 1 : 130));
      u8 *part = malloc(cut ? cut : 1);
      memcpy(part, IN, cut);
      u32 code = clever_csv_scan_row(part, cut, at, row, width, D, FL | PARTIAL, LIM, 3, ends, room, info, 8);
      if (code == OK && info[0]) {
        if (row >= p->records) { if (!(FL & UTF8) && !(cut < 3 && at == 0)) die("early record", row, p->records); }
        else if (!(cut < 3 && at == 0)) {
          u64 z = row + 1 < p->records ? p->first[row + 1] : p->done;
          EQ("partial fields", info[0], z - p->first[row]);
          if (info[7] != p->next[row]) die("partial next", info[7], p->next[row]);
        }
      } else if (code != OK && code != MORE && !(FL & UTF8) && !(cut < 3 && at == 0)) {
        if (row != p->records) die("early error", code, row);
        same_error("partial error", code, info, p);
      }
      free(part);
    }
    u32 code = clever_csv_scan_row(IN, N, at, row, width, D, FL, LIM, 3, ends, room, info, 8);
    if (code != OK) { same_error("row error", code, info, p); if (code != BADUTF8) EQ("rows", row, p->records); return; }
    if (info[0] == 0) { if (p->code != BADUTF8) EQ("last row", row, p->records); if (p->code) die("missed error", 0, p->code); return; }
    if (p->code == BADUTF8) { if (info[7] > p->off) die("row past bad bytes", info[7], p->off); }
    else {
      if (row >= p->records) die("extra row", row, p->records);
      u64 z = row + 1 < p->records ? p->first[row + 1] : p->done;
      EQ("row fields", info[0], z - p->first[row]);
      EQ("row next", info[7], p->next[row]);
      for (u64 k = 0; k < info[0]; k++) EQ("row end", ends[k] & 0x7FFFFFFF, p->f[p->first[row] + k].end);
    }
    at = info[7];
    if (row == 0 && !(FL & FLEXIBLE)) width = info[0];
    row++;
    if (at == 0) die("no progress", 0, 0);
  }
}

static void writes(const Parse *p, const u32 *ends, u64 from, u64 width) {
  u8 d = below(3) ? D : (u8)",;\t'|"[below(5)];
  u32 w = below(3) ? (u32)below(2) : (u32)below(16);
  u8 *want = malloc(2 * p->used + 4 * p->fields + 2 * p->records + 1);
  u64 n = 0, refused = 0;
  for (u64 r = 0; r < p->records; r++) {
    for (u64 k = r * width; k < (r + 1) * width; k++) {
      const u8 *f = p->text + p->f[k].at;
      u64 len = p->f[k].len;
      if ((w & W_REJECT) && formula(f, len)) refused = 1;
      if (k > r * width) want[n++] = d;
      u64 size = oracle_field(want + n, f, len, width == 1, d, w);
      if (below(16) == 0) {
        u8 *one = malloc(len ? len : 1), *out = malloc(size ? size : 1);
        memcpy(one, f, len);
        EQ("field size", clever_csv_field_size(one, len, width == 1, d, w), size);
        u64 got = clever_csv_write_field(one, len, width == 1, d, w, out, size, 0);
        if ((w & W_REJECT) && formula(f, len)) EQ("write formula", got, NONE - 1);
        else {
          EQ("write field", got, size);
          EQ("written field", memcmp(out, want + n, size), 0);
          if (size) EQ("write field short", clever_csv_write_field(one, len, width == 1, d, w, out, size - 1, 0), NONE);
        }
        free(one); free(out);
      }
      n += size;
    }
    if (!(w & W_LF)) want[n++] = '\r';
    want[n++] = '\n';
  }
  u64 size = clever_csv_serialized_size(IN, N, ends, p->fields, from, width, FL, d, w);
  EQ("serialized size", size, refused ? NONE - 1 : n);
  u8 *out = malloc(n ? n : 1);
  u64 got = clever_csv_write_table(IN, N, ends, p->fields, from, width, D, FL, d, w, out, n);
  EQ("write table", got, refused ? NONE - 1 : n);
  if (!refused) {
    if (memcmp(out, want, n)) { u64 i = 0; while (out[i] == want[i]) i++; printf("options %u to %d\n", w, d); die("written byte", i, n); }
    if (n) EQ("write short", clever_csv_write_table(IN, N, ends, p->fields, from, width, D, FL, d, w, out, n - 1 - below(n < 40 ? n : 40)), NONE);
  }
  free(out); free(want);
}

static u64 seen[13], wrote, bytes;
static void one(Parse *p, u8 *scratch, u64 max) {
  u64 len = below(200) == 0 ? max : below(12) == 0 ? below(max < 3000 ? max : 3000) : below(300);
  D = below(4) ? ',' : (u8)";\t|' =a\0"[below(8)];
  FL = (u32)below(32);
  if (below(3)) FL &= ~(u32)UTF8;
  if (below(3)) FL &= ~(u32)LENIENT;
  for (int k = 0; k < 3; k++) LIM[k] = below(12) ? NONE : below(k == 1 ? 12 : 40);
  N = make(scratch, len + 8, D);
  u8 *in = malloc(N ? N : 1);
  memcpy(in, scratch, N);
  IN = in;
  bytes += N;
  oracle(p, IN, N, D, FL, LIM);
  seen[p->code]++;
  u64 info[8], room = clever_csv_index_size(N);
  u32 *ends = malloc(4 * room), *firsts = malloc(4 * room);
  u32 code = clever_csv_index(IN, N, D, FL, LIM, 3, ends, room, firsts, room, info, 8);
  same_error("index", code, info, p);
  if (code == OK) {
    EQ("fields", info[0], p->fields);
    EQ("records", info[1], p->records);
    EQ("first record", info[3], p->from);
    if (FL & FLEXIBLE) for (u64 r = 0; r < p->records; r++) EQ("first", firsts[r], p->first[r]);
    else if (p->records) EQ("width", info[2] * p->records, p->fields);
    fields_of(p, ends, info[0], info[3]);
    u64 width = p->records ? p->fields / p->records : 0;
    int even = p->records > 0;
    for (u64 r = 0; r < p->records; r++) even &= p->first[r] == r * width;
    if (even && p->fields == width * p->records) { writes(p, ends, info[3], width); wrote++; }
  }
  // the parallel index: the same tape
  u64 *work = malloc(8 * clever_csv_work_size(N)), info2[8];
  u32 *ends2 = malloc(4 * room);
  code = clever_csv_index_parallel(IN, N, D, FL, LIM, 3, work, clever_csv_work_size(N), ends2, room, firsts, room, info2, 8);
  same_error("parallel", code, info2, p);
  if (code == OK) {
    EQ("parallel info", memcmp(info, info2, 32), 0);
    EQ("parallel tape", memcmp(ends, ends2, 4 * info[0]), 0);
  }
  code = clever_csv_validate(IN, N, D, FL, LIM, 3, info2, 8);
  same_error("validate", code, info2, p);
  if (code == OK) EQ("validated", info2[1], p->records);
  by_row(p, ends2, room);
  // a tape that is too short is an answer, or it was enough
  u64 little = below(room), few = below(room);
  u32 *small = malloc(4 * (little ? little : 1)), *starts = malloc(4 * (few ? few : 1));
  code = clever_csv_index(IN, N, D, FL, LIM, 3, small, little, starts, few, info2, 8);
  if (code != ROOM) same_error("short tape", code, info2, p);
  if (code == OK) EQ("short tape", memcmp(small, ends, 4 * info[0]), 0);
  clever_csv_scan_row(IN, N, 0, 0, 0, D, FL, LIM, 3, small, little, info2, 8);
  free(small); free(starts); free(work); free(ends); free(ends2); free(firsts); free(in);
}

int main(int argc, char **argv) {
  SEED = strtoull(argv[1], 0, 10);
  u64 cases = strtoull(argv[2], 0, 10), max = argc > 3 ? strtoull(argv[3], 0, 10) : 200000;
  u8 *scratch = malloc(max + 4096);
  Parse p = {.f = malloc((max + 4096) * sizeof(Field)), .first = malloc(8 * (max + 4096)),
    .next = malloc(8 * (max + 4096)), .text = malloc(max + 4096)};
  for (CASE = 0; CASE < cases; CASE++) {
    rs = (SEED * 0x9E3779B97F4A7C15ull) ^ (CASE * 0xD1B54A32D192ED03ull) ^ 0x1234567;
    if (!rs) rs = 1;
    for (int i = 0; i < 4; i++) rnd();
    one(&p, scratch, max);
  }
  printf("ok seed %llu: %llu inputs, %llu bytes; by outcome:", (unsigned long long)SEED,
    (unsigned long long)cases, (unsigned long long)bytes);
  for (int i = 0; i < 13; i++) if (seen[i]) printf(" %d=%llu", i, (unsigned long long)seen[i]);
  printf("; %llu tables written\n", (unsigned long long)wrote);
  return 0;
}
