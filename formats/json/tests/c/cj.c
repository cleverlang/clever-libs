// clever-json from C: the gate's driver.
//
//   cj validate BATCH    per document: `OK` or `ERR <code>` (clever_json_validate)
//   cj canon BATCH       per document: the parse in tests/ref/refs.cpp's canonical form
//   cj minify BATCH      per document: `OK <hex of the output>` or `ERR <code>`
//   cj roundtrip BATCH   per document: parse, then clever_json_write: `OK <hex>` or `ERR <code>`
//   cj query BATCH       per document: for every value, its JSON Pointer built from the tape
//                        must lead back to it (or to the first member with the same key);
//                        `OK <values checked>`, `ERR <code>` (not JSON) or `BAD <why>`
//   cj unescape BATCH    per input (a string's contents): `OK <hex>` or `ERR <code>`
//   cj number BATCH      per input (one number's text): `OK <canonical token>` or `ERR <code>`
//   cj -f MODE FILE...   the same, one document per file, the line prefixed "FILE "
//
// BATCH: documents, each a u32 LE length then the bytes. Every document is copied so that
// it ends where an inaccessible page starts (for the parse, its 64 bytes of padding end
// there, filled with junk), so a read past what a call was given faults, sanitizer or not.
// Every buffer is exactly the size the *_size exports give.
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "clever_json.h"

typedef struct { uint8_t *base, *data; size_t total; } guarded;

// n bytes that end where an inaccessible page starts
static guarded guard(size_t n) {
  size_t page = (size_t)sysconf(_SC_PAGESIZE);
  size_t pages = (n + page - 1) / page + 1;
  guarded g;
  g.total = (pages + 1) * page;
  g.base = mmap(NULL, g.total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (g.base == MAP_FAILED || mprotect(g.base + pages * page, page, PROT_NONE)) exit(2);
  g.data = g.base + pages * page - n;
  return g;
}
static void unguard(guarded g) { munmap(g.base, g.total); }

typedef struct { char *p; size_t n, cap; } sbuf;
static void put(sbuf *s, const char *t, size_t n) {
  if (s->n + n + 1 > s->cap) {
    s->cap = (s->n + n + 1) * 2;
    s->p = realloc(s->p, s->cap);
    if (!s->p) exit(2);
  }
  memcpy(s->p + s->n, t, n);
  s->n += n;
  s->p[s->n] = 0;
}
static void puts_(sbuf *s, const char *t) { put(s, t, strlen(t)); }
static void hex(sbuf *s, const uint8_t *p, size_t n) {
  static const char *H = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) { char t[2] = {H[p[i] >> 4], H[p[i] & 15]}; put(s, t, 2); }
}

static void do_validate(sbuf *o, const uint8_t *doc, size_t n) {
  guarded g = guard(n);
  memcpy(g.data, doc, n);
  size_t in = clever_json_idx_size(n), sn = clever_json_stack_size();
  uint32_t *idx = malloc(in * 4);
  uint64_t *stack = malloc(sn * 8);
  uint64_t r = clever_json_validate(g.data, n, idx, in, stack, sn);
  char t[32];
  if (r == 0) puts_(o, "OK"); else { snprintf(t, sizeof t, "ERR %" PRIu64, r); puts_(o, t); }
  free(idx); free(stack); unguard(g);
}

static void do_minify(sbuf *o, const uint8_t *doc, size_t n) {
  guarded g = guard(n);
  memcpy(g.data, doc, n);
  size_t mn = clever_json_minify_size(n);
  uint8_t *out = malloc(mn);
  uint64_t r = clever_json_minify(g.data, n, out, mn);
  char t[32];
  if (clever_json_is_error(r)) { snprintf(t, sizeof t, "ERR %" PRIu64, clever_json_error_code(r)); puts_(o, t); }
  else { puts_(o, "OK "); hex(o, out, r); }
  free(out); unguard(g);
}

// ---- the tape in canonical form ----
#define KIND(w) ((uint8_t)((w) >> 56))
#define PAY(w) ((w) & 0x00FFFFFFFFFFFFFFull)

static int canon_value(sbuf *o, const uint64_t *tape, uint64_t words, uint64_t *t,
                       const uint8_t *strs, uint64_t strs_len, int key);

static int canon_str(sbuf *o, uint64_t w, const uint8_t *strs, uint64_t strs_len, char tag) {
  uint64_t at = PAY(w);
  if (at + 4 > strs_len) return 0;
  uint32_t len; memcpy(&len, strs + at, 4);
  if (at + 4 + len + 1 > strs_len || strs[at + 4 + len] != 0) return 0;
  char t[3] = {' ', tag, 0}; puts_(o, t);
  hex(o, strs + at + 4, len);
  return 1;
}

static int canon_value(sbuf *o, const uint64_t *tape, uint64_t words, uint64_t *t,
                       const uint8_t *strs, uint64_t strs_len, int key) {
  if (*t >= words) return 0;
  uint64_t w = tape[*t];
  char tb[64];
  switch (KIND(w)) {
  case 'n': puts_(o, " n"); *t += 1; return 1;
  case 't': puts_(o, " t"); *t += 1; return 1;
  case 'f': puts_(o, " f"); *t += 1; return 1;
  case '"': *t += 1; return canon_str(o, w, strs, strs_len, key ? 'k' : 's');
  case 'l': if (*t + 1 >= words) return 0; snprintf(tb, sizeof tb, " i%" PRId64, (int64_t)tape[*t + 1]); puts_(o, tb); *t += 2; return 1;
  case 'u': if (*t + 1 >= words) return 0; snprintf(tb, sizeof tb, " i%" PRIu64, tape[*t + 1]); puts_(o, tb); *t += 2; return 1;
  case 'd': if (*t + 1 >= words) return 0; snprintf(tb, sizeof tb, " d%016" PRIx64, tape[*t + 1]); puts_(o, tb); *t += 2; return 1;
  case '[': case '{': {
    int obj = KIND(w) == '{';
    uint64_t end = w & 0xFFFFFFFFull, count = (w >> 32) & 0xFFFFFF;
    if (end < *t + 2 || end > words) return 0;
    uint64_t close = tape[end - 1];
    if (KIND(close) != (obj ? '}' : ']') || PAY(close) != *t) return 0;
    snprintf(tb, sizeof tb, " %c%" PRIu64, obj ? '{' : '[', count);
    puts_(o, tb);
    uint64_t open = *t, seen = 0;
    *t += 1;
    while (*t < end - 1) {
      if (obj && !canon_value(o, tape, words, t, strs, strs_len, 1)) return 0;
      if (!canon_value(o, tape, words, t, strs, strs_len, 0)) return 0;
      seen++;
    }
    (void)open;
    if (*t != end - 1 || (count != 0xFFFFFF && seen != count)) return 0;
    *t = end;
    puts_(o, obj ? " }" : " ]");
    return 1;
  }
  default: return 0;
  }
}

static void do_canon(sbuf *o, const uint8_t *doc, size_t n) {
  size_t pad = clever_json_padding();
  guarded g = guard(n + pad);
  memcpy(g.data, doc, n);
  for (size_t k = 0; k < pad; k++) g.data[n + k] = (uint8_t)(0xA5 ^ (k * 37));
  size_t in = clever_json_idx_size(n), tn = clever_json_tape_size(n), sn = clever_json_strs_size(n),
         kn = clever_json_stack_size();
  uint32_t *idx = malloc(in * 4);
  uint64_t *tape = malloc(tn * 8), *stack = malloc(kn * 8);
  uint8_t *strs = malloc(sn);
  uint64_t r = clever_json_parse(g.data, n + pad, n, idx, in, tape, tn, strs, sn, stack, kn);
  char t[32];
  if (clever_json_is_error(r)) {
    snprintf(t, sizeof t, "ERR %" PRIu64, clever_json_error_code(r));
    puts_(o, t);
  } else {
    sbuf v = {0};
    puts_(&v, "OK");
    uint64_t at = 1;
    // the root: tape[0] = 'r' | index of the last word, tape[last] = 'r' | 0
    int ok = r >= 3 && KIND(tape[0]) == 'r' && PAY(tape[0]) == r - 1 && KIND(tape[r - 1]) == 'r' &&
             canon_value(&v, tape, r - 1, &at, strs, sn, 0) && at == r - 1;
    if (ok) put(o, v.p, v.n); else puts_(o, "BADTAPE");
    free(v.p);
  }
  free(idx); free(tape); free(stack); free(strs); unguard(g);
}


// ---- parse into buffers the caller keeps ----
typedef struct { guarded g; uint32_t *idx; uint64_t *tape, *stack; uint8_t *strs; size_t in, tn, sn, kn; uint64_t r; } parsed;

static parsed parse_doc(const uint8_t *doc, size_t n) {
  parsed p;
  size_t pad = clever_json_padding();
  p.g = guard(n + pad);
  memcpy(p.g.data, doc, n);
  for (size_t k = 0; k < pad; k++) p.g.data[n + k] = (uint8_t)(0xA5 ^ (k * 37));
  p.in = clever_json_idx_size(n); p.tn = clever_json_tape_size(n); p.sn = clever_json_strs_size(n);
  p.kn = clever_json_stack_size();
  p.idx = malloc(p.in * 4); p.tape = malloc(p.tn * 8); p.stack = malloc(p.kn * 8); p.strs = malloc(p.sn);
  p.r = clever_json_parse(p.g.data, n + pad, n, p.idx, p.in, p.tape, p.tn, p.strs, p.sn, p.stack, p.kn);
  return p;
}
static void free_parsed(parsed *p) { free(p->idx); free(p->tape); free(p->stack); free(p->strs); unguard(p->g); }

static void do_roundtrip(sbuf *o, const uint8_t *doc, size_t n) {
  parsed p = parse_doc(doc, n);
  char t[32];
  if (clever_json_is_error(p.r)) {
    snprintf(t, sizeof t, "ERR %" PRIu64, clever_json_error_code(p.r)); puts_(o, t);
  } else {
    size_t wn = clever_json_write_size(n);
    guarded out = guard(wn);
    uint64_t m = clever_json_write(p.tape, p.tn, p.r, p.strs, p.sn, out.data, wn, p.stack, p.kn);
    if (clever_json_is_error(m)) { snprintf(t, sizeof t, "ERR %" PRIu64, clever_json_error_code(m)); puts_(o, t); }
    else { puts_(o, "OK "); hex(o, out.data, m); }
    unguard(out);
  }
  free_parsed(&p);
}

// the JSON Pointer of every value, built while walking the tape
typedef struct { const uint64_t *tape; uint64_t words; const uint8_t *strs; size_t sn; uint64_t checked; const char *bad; } qctx;

static void ptr_token(sbuf *path, const uint8_t *s, uint32_t n) {
  put(path, "/", 1);
  for (uint32_t i = 0; i < n; i++) {
    if (s[i] == '~') put(path, "~0", 2);
    else if (s[i] == '/') put(path, "~1", 2);
    else put(path, (const char *)&s[i], 1);
  }
}

static uint64_t qwalk(qctx *q, sbuf *path, uint64_t at, int shadowed);

static int check_ptr(qctx *q, sbuf *path, uint64_t at) {
  size_t n = path->n;
  uint8_t *scratch = malloc(n + 1);
  uint64_t r = clever_json_pointer(q->tape, q->words, q->words, q->strs, q->sn, (const uint8_t *)path->p, n, scratch, n + 1);
  free(scratch);
  q->checked++;
  if (r == at) return 1;
  q->bad = "pointer";
  return 0;
}

// `shadowed`: the path goes through a key that an earlier member of the same object repeats,
// so the pointer names that member's subtree instead (RFC 6901 leaves duplicates to the
// implementation; here the first wins); below it, only find, index and skip are checked
static uint64_t qwalk(qctx *q, sbuf *path, uint64_t at, int shadowed) {
  if (!shadowed && !check_ptr(q, path, at)) return 0;
  uint64_t w = q->tape[at];
  uint8_t kind = (uint8_t)(w >> 56);
  uint64_t next = clever_json_skip(q->tape, q->words, q->words, at);
  if (clever_json_is_error(next)) { q->bad = "skip"; return 0; }
  if (kind == '[') {
    uint64_t j = at + 1, i = 0;
    while (j < next - 1) {
      if (clever_json_index(q->tape, q->words, q->words, at, i) != j) { q->bad = "index"; return 0; }
      size_t keep = path->n;
      char t[32]; snprintf(t, sizeof t, "/%" PRIu64, i); puts_(path, t);
      j = qwalk(q, path, j, shadowed);
      path->n = keep;
      if (!j) return 0;
      i++;
    }
    if (clever_json_index(q->tape, q->words, q->words, at, i) != (0ull - 15)) { q->bad = "index past the end"; return 0; }
  } else if (kind == '{') {
    uint64_t j = at + 1;
    while (j < next - 1) {
      uint64_t kw = q->tape[j];
      uint64_t off = kw & 0x00FFFFFFFFFFFFFFull;
      uint32_t len; memcpy(&len, q->strs + off, 4);
      uint64_t f = clever_json_find(q->tape, q->words, q->words, q->strs, q->sn, at, q->strs + off + 4, len);
      if (clever_json_is_error(f) || f > j + 1) { q->bad = "find"; return 0; }
      size_t keep = path->n;
      ptr_token(path, q->strs + off + 4, len);
      j = qwalk(q, path, j + 1, shadowed || f != j + 1);
      path->n = keep;
      if (!j) return 0;
    }
    // a key that is not there
    static const uint8_t none[] = "\x01no such key\x02";
    if (clever_json_find(q->tape, q->words, q->words, q->strs, q->sn, at, none, sizeof none - 1) != (0ull - 15)) {
      q->bad = "find of a missing key"; return 0;
    }
  }
  return next;
}

static void do_query(sbuf *o, const uint8_t *doc, size_t n) {
  parsed p = parse_doc(doc, n);
  char t[48];
  if (clever_json_is_error(p.r)) {
    snprintf(t, sizeof t, "ERR %" PRIu64, clever_json_error_code(p.r)); puts_(o, t);
  } else {
    qctx q = {p.tape, p.r, p.strs, p.sn, 0, NULL};
    sbuf path = {0};
    puts_(&path, "");
    uint64_t end = qwalk(&q, &path, 1, 0);
    // pointer syntax errors
    uint8_t sc[8];
    if (!q.bad && clever_json_pointer(p.tape, p.tn, p.r, p.strs, p.sn, (const uint8_t *)"a", 1, sc, 8) != (0ull - 13)) q.bad = "no leading /";
    if (!q.bad && clever_json_pointer(p.tape, p.tn, p.r, p.strs, p.sn, (const uint8_t *)"/~2", 3, sc, 8) != (0ull - 13)) q.bad = "~2";
    if (q.bad) { puts_(o, "BAD "); puts_(o, q.bad); }
    else if (end != p.r - 1) puts_(o, "BAD end");
    else { snprintf(t, sizeof t, "OK %" PRIu64, q.checked); puts_(o, t); }
    free(path.p);
  }
  free_parsed(&p);
}

static void do_unescape(sbuf *o, const uint8_t *doc, size_t n) {
  guarded g = guard(n);
  memcpy(g.data, doc, n);
  guarded d = guard(n);
  uint64_t r = clever_json_unescape(g.data, n, d.data, n);
  char t[32];
  if (clever_json_is_error(r)) { snprintf(t, sizeof t, "ERR %" PRIu64, clever_json_error_code(r)); puts_(o, t); }
  else { puts_(o, "OK "); hex(o, d.data, r); }
  unguard(g); unguard(d);
}

static void do_number(sbuf *o, const uint8_t *doc, size_t n) {
  guarded g = guard(n);
  memcpy(g.data, doc, n);
  uint64_t out[2], ws[128];
  uint64_t r = clever_json_parse_number(g.data, n, out, 2, ws, clever_json_number_ws_size());
  char t[48];
  if (r != 0) snprintf(t, sizeof t, "ERR %" PRIu64, r);
  else if ((out[0] >> 56) == 'l') snprintf(t, sizeof t, "OK i%" PRId64, (int64_t)out[1]);
  else if ((out[0] >> 56) == 'u') snprintf(t, sizeof t, "OK i%" PRIu64, out[1]);
  else snprintf(t, sizeof t, "OK d%016" PRIx64, out[1]);
  puts_(o, t);
  unguard(g);
}

static uint8_t *slurp(const char *path, size_t *n) {
  FILE *f = fopen(path, "rb");
  if (!f) { perror(path); exit(2); }
  fseek(f, 0, SEEK_END);
  long m = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t *b = malloc(m ? (size_t)m : 1);
  if (m && fread(b, 1, (size_t)m, f) != (size_t)m) exit(2);
  fclose(f);
  *n = (size_t)m;
  return b;
}

int main(int argc, char **argv) {
  if (argc < 3) { fprintf(stderr, "usage: cj validate|canon|minify BATCH | cj -f MODE FILE...\n"); return 2; }
  int files = strcmp(argv[1], "-f") == 0;
  const char *mode = files ? argv[2] : argv[1];
  void (*fn)(sbuf *, const uint8_t *, size_t) =
      strcmp(mode, "validate") == 0 ? do_validate : strcmp(mode, "canon") == 0 ? do_canon
      : strcmp(mode, "minify") == 0 ? do_minify : strcmp(mode, "roundtrip") == 0 ? do_roundtrip
      : strcmp(mode, "query") == 0 ? do_query : strcmp(mode, "unescape") == 0 ? do_unescape
      : strcmp(mode, "number") == 0 ? do_number : NULL;
  if (!fn) { fprintf(stderr, "cj: unknown mode %s\n", mode); return 2; }
  sbuf o = {0};
  if (files) {
    for (int i = 3; i < argc; i++) {
      size_t n; uint8_t *b = slurp(argv[i], &n);
      o.n = 0; puts_(&o, argv[i]); puts_(&o, " ");
      fn(&o, b, n);
      fwrite(o.p, 1, o.n, stdout); fputc('\n', stdout);
      free(b);
    }
    return 0;
  }
  size_t n; uint8_t *b = slurp(argv[2], &n);
  size_t at = 0;
  while (at + 4 <= n) {
    uint32_t len; memcpy(&len, b + at, 4); at += 4;
    if (at + len > n) { fprintf(stderr, "truncated batch\n"); return 2; }
    o.n = 0;
    fn(&o, b + at, len);
    fwrite(o.p, 1, o.n, stdout); fputc('\n', stdout);
    at += len;
  }
  return 0;
}
