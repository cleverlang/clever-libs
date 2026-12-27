/* The C of `clever c` under AddressSanitizer and UBSan.
 *
 *   fuzz CORPUS SEED ITERATIONS [--full]
 *
 * Every input, output and result slice is a malloc block of exactly its length, so a read or
 * write one byte past it is reported.
 *  1. every prefix of each corpus value is TRUNCATED. Of a value over 5000 bytes, the first and
 *     last 300 and every 101st between (every 11th with --full): walking all of a long
 *     container's prefixes is quadratic. (tests/vectors.py --full tries them all, unsanitised.)
 *  2. random bytes, mutated and cut corpus values, huge length prefixes and deep nesting:
 *     skip, validate, next and every getter stay inside the input and agree with each other;
 *     what validates is re-encoded and reads back as the same tokens
 *  3. put_*: all or nothing, at any offset and capacity
 * The first failure prints the seed, the iteration and the input, and aborts. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "msgpack.h"

enum { TRUNCATED = 1, TRAILING = 13 };
enum { NIL = 1, BOOL, UINT, INT, F32, F64, STR, BIN, ARRAY, MAP, EXT };
#define ERR(r) ((r) >> 63)
#define CODE(r) (((r) >> 48) & 0x7fff)
#define MAX_INPUT (1u << 17)

static uint64_t seed, state, iteration;
static const uint8_t *now;
static size_t now_len;

static void die(const char *what) {
    fprintf(stderr, "fuzz: %s (seed %llu, iteration %llu)\ninput:", what, (unsigned long long)seed,
            (unsigned long long)iteration);
    for (size_t i = 0; i < now_len && i < 256; i++) fprintf(stderr, " %02x", now[i]);
    fprintf(stderr, "\n");
    abort();
}
#define CHECK(c) do { if (!(c)) die(#c); } while (0)

static uint64_t rnd(void) { /* splitmix64 */
    uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}
static uint64_t below(uint64_t n) { return n ? rnd() % n : 0; }

static uint8_t *exact(const uint8_t *p, size_t n) {
    uint8_t *q = malloc(n);
    if (!q && n) die("malloc");
    if (n) memcpy(q, p, n);
    return q;
}

static int in_range(uint64_t r, uint64_t pos, uint64_t n) {
    if (ERR(r)) return CODE(r) >= 1 && CODE(r) <= TRAILING;
    return r > pos && r <= n;
}

/* ---- 1. prefixes -------------------------------------------------------------------------- */

static uint64_t prefixes(const uint8_t *v, size_t n, int full) {
    uint64_t count = 0;
    for (size_t k = 0; k < n; k++) {
        if (n > 5000 && k >= 300 && k < n - 300 && (k - 300) % (full ? 11 : 101)) continue;
        uint8_t *p = exact(v, k);
        now = p, now_len = k, iteration = k;
        uint64_t s = clever_msgpack_skip(p, k, 0, 128), w = clever_msgpack_validate(p, k, 0, 128, UINT64_MAX, 0);
        CHECK(ERR(s) && CODE(s) == TRUNCATED);
        CHECK(ERR(w) && CODE(w) == TRUNCATED);
        uint64_t *tok = malloc(32);
        uint64_t x = clever_msgpack_next(p, k, 0, tok, 4);
        CHECK(ERR(x) ? CODE(x) == TRUNCATED : x <= k);
        free(tok);
        free(p);
        count++;
    }
    return count;
}

/* ---- 2. any input ------------------------------------------------------------------------- */

/* The position after the value at pos, by `next` alone, or the error. */
static uint64_t by_next(const uint8_t *p, uint64_t n, uint64_t pos, uint64_t *tok) {
    uint64_t due = 1;
    while (due) {
        uint64_t r = clever_msgpack_next(p, n, pos, tok, 4);
        if (ERR(r)) return r;
        CHECK(r > pos && r <= n);
        pos = r;
        due--;
        if (tok[0] == ARRAY) due += tok[1];
        if (tok[0] == MAP) due += 2 * tok[1];
    }
    return pos;
}

typedef uint64_t (*getter)(const uint8_t *, uint64_t, uint64_t, uint64_t *, uint64_t);

static void getters(const uint8_t *p, uint64_t n, uint64_t pos, uint64_t item) {
    static const struct { getter f; uint64_t words; } G[] = {
        {clever_msgpack_get_bool, 1}, {clever_msgpack_get_uint, 1}, {clever_msgpack_get_int, 1},
        {clever_msgpack_get_f32, 1}, {clever_msgpack_get_f64, 1}, {clever_msgpack_get_str, 2},
        {clever_msgpack_get_bin, 2}, {clever_msgpack_get_array, 1}, {clever_msgpack_get_map, 1},
        {clever_msgpack_get_ext, 3}, {clever_msgpack_get_timestamp, 2}};
    for (size_t i = 0; i < sizeof G / sizeof *G; i++) {
        uint64_t cap = below(8) ? G[i].words : below(G[i].words + 1);
        uint64_t *out = malloc(8 * cap);
        uint64_t r = G[i].f(p, n, pos, out, cap);
        CHECK(in_range(r, pos, n));
        if (!ERR(r)) CHECK(cap >= G[i].words && r == item);
        free(out);
    }
    uint64_t r = clever_msgpack_get_nil(p, n, pos);
    CHECK(in_range(r, pos, n) && (ERR(r) || r == item));
}

/* Re-encodes the value of p[0 .. end) item by item into exact-size blocks, then compares. */
static void reencode(const uint8_t *p, uint64_t end) {
    uint8_t *out = malloc(end);
    uint64_t *tok = malloc(32), *got = malloc(32);
    uint64_t at = 0, q = 0;
    while (at < end) {
        uint64_t r = clever_msgpack_next(p, end, at, tok, 4);
        CHECK(!ERR(r));
        uint64_t v = tok[1], w = 0;
        const uint8_t *body = p + tok[2];
        switch (tok[0]) {
        case NIL: w = clever_msgpack_put_nil(out, end, q); break;
        case BOOL: w = clever_msgpack_put_bool(out, end, q, (uint8_t)v); break;
        case UINT: w = clever_msgpack_put_uint(out, end, q, v); break;
        case INT: w = clever_msgpack_put_int(out, end, q, (int64_t)v); break;
        case F32: w = clever_msgpack_put_f32(out, end, q, (uint32_t)v); break;
        case F64: w = clever_msgpack_put_f64(out, end, q, v); break;
        case STR: w = clever_msgpack_put_str(out, end, q, body, v); break;
        case BIN: w = clever_msgpack_put_bin(out, end, q, body, v); break;
        case ARRAY: w = clever_msgpack_put_array(out, end, q, v); break;
        case MAP: w = clever_msgpack_put_map(out, end, q, v); break;
        case EXT: w = clever_msgpack_put_ext(out, end, q, (int8_t)tok[3], body, v); break;
        default: die("kind");
        }
        CHECK(!ERR(w)); /* the smallest form is never longer than what was read */
        uint64_t back = clever_msgpack_next(out, q + w, q, got, 4);
        CHECK(back == q + w);
        CHECK(got[0] == tok[0] && got[1] == tok[1] && got[3] == tok[3]);
        if (tok[0] == STR || tok[0] == BIN || tok[0] == EXT)
            CHECK(got[2] + v == back && !memcmp(out + got[2], body, v));
        q += w;
        at = r;
    }
    CHECK(clever_msgpack_validate(out, q, 0, 128, UINT64_MAX, 1) == q);
    free(got);
    free(tok);
    free(out);
}

static void any(const uint8_t *data, size_t n) {
    uint8_t *p = exact(data, n);
    now = p, now_len = n;
    uint64_t pos = below(4) ? 0 : below(n + 3);
    static const uint64_t depths[] = {0, 1, 2, 3, 64, 127, 128, 129};
    static const uint64_t counts[] = {0, 1, 2, 15, 16, UINT64_MAX};
    uint64_t depth = depths[below(8)], count = counts[below(6)], flags = below(6) % 5;

    uint64_t s = clever_msgpack_skip(p, n, pos, depth);
    uint64_t v = clever_msgpack_validate(p, n, pos, depth, count, flags);
    CHECK(in_range(s, pos, n));
    CHECK(in_range(v, pos, n));
    if (!ERR(v)) CHECK(v == s && (!(flags & 1) || v == n));

    uint64_t cap = below(8) ? 4 : below(5);
    uint64_t *tok = malloc(8 * cap);
    uint64_t item = clever_msgpack_next(p, n, pos, tok, cap);
    CHECK(in_range(item, pos, n));
    if (!ERR(item)) {
        CHECK(cap == 4 && tok[0] >= NIL && tok[0] <= EXT);
        if (tok[0] == STR || tok[0] == BIN || tok[0] == EXT)
            CHECK(tok[2] > pos && tok[2] <= item && tok[1] == item - tok[2]);
    }
    free(tok);
    getters(p, n, pos, clever_msgpack_next(p, n, pos, (uint64_t[4]){0}, 4));

    uint64_t all = clever_msgpack_skip(p, n, 0, 128);
    uint64_t *walk = malloc(32);
    if (!ERR(all)) CHECK(by_next(p, n, 0, walk) == all);
    free(walk);
    uint64_t good = clever_msgpack_validate(p, n, 0, 64, UINT64_MAX, 0);
    if (!ERR(good)) {
        CHECK(good == all);
        reencode(p, good);
    }
    free(p);
}

/* ---- generators ---------------------------------------------------------------------------- */

static const uint8_t ALPHABET[] = {0x90, 0x91, 0x92, 0x81, 0xa1, 0xa2, 0xc0, 0xc1, 0xc4, 0xc7, 0xc9, 0xca,
                                   0xcb, 0xcc, 0xcf, 0xd3, 0xd4, 0xd6, 0xd7, 0xd9, 0xdb, 0xdc, 0xdd, 0xdf,
                                   0xff, 0x00, 0x01, 0x80, 0x0c};

static size_t random_bytes(uint8_t *b) {
    size_t n = below(below(4) ? 24 : 200);
    for (size_t i = 0; i < n; i++) b[i] = below(10) < 7 ? ALPHABET[below(sizeof ALPHABET)] : (uint8_t)rnd();
    return n;
}

static size_t mutate(uint8_t *b, size_t n) {
    for (uint64_t k = 1 + below(3); k; k--) {
        size_t at = below(n + 1);
        switch (below(6)) {
        case 0: if (at < n) b[at] ^= (uint8_t)(1u << below(8)); break;
        case 1: if (at < n) b[at] = ALPHABET[below(sizeof ALPHABET)]; break;
        case 2: n = at; break;
        case 3: case 4: { /* insert: random bytes, or a run of openers */
            size_t m = below(2) ? 1 + below(4) : 1 + below(140);
            uint8_t opener = below(2) ? 0x91 : 0x81;
            int run = m > 4;
            if (n + m > MAX_INPUT) break;
            memmove(b + at + m, b + at, n - at);
            for (size_t i = 0; i < m; i++) b[at + i] = run ? opener : (uint8_t)rnd();
            n += m;
            break;
        }
        default: {
            size_t m = 1 + below(3);
            if (at + m > n) break;
            memmove(b + at, b + at + m, n - at - m);
            n -= m;
        }
        }
    }
    return n;
}

/* A str, bin, ext, array or map header declaring a huge or near-limit length, then a tail. */
static size_t huge(uint8_t *b) {
    static const uint8_t M[] = {0xc6, 0xc9, 0xdb, 0xdd, 0xdf};
    static const uint32_t L[] = {0x7ffffff0u, 0x7ffffff9u, 0x7ffffffau, 0x7ffffffbu, 0x7fffffffu,
                                 0x80000000u, 0xffffffffu, 0x3ffffffdu, 0x10000u};
    size_t n = 0;
    for (uint64_t k = below(4); k; k--) b[n++] = 0x92;
    b[n++] = M[below(5)];
    uint32_t len = below(2) ? L[below(9)] : (uint32_t)rnd();
    for (int i = 3; i >= 0; i--) b[n++] = (uint8_t)(len >> (8 * i));
    for (uint64_t k = below(32); k; k--) b[n++] = below(2) ? 0xc0 : (uint8_t)rnd();
    return below(4) ? n : below(n + 1);
}

static size_t deep(uint8_t *b) {
    size_t depth = 1 + below(below(8) ? 135 : 20000), n = 0;
    for (size_t i = 0; i < depth; i++) {
        if (below(2)) b[n++] = 0x91;
        else b[n++] = 0x81, b[n++] = 0xc0;
    }
    if (below(8)) b[n++] = 0xc0;
    return n;
}

/* ---- 3. puts ------------------------------------------------------------------------------- */

static void puts_atomic(void) {
    uint8_t body[300];
    size_t len = below(2) ? below(20) : below(sizeof body);
    for (size_t i = 0; i < len; i++) body[i] = below(8) ? (uint8_t)below(128) : (uint8_t)rnd();
    uint8_t *src = exact(body, len);
    now = src, now_len = len;
    uint64_t v = rnd() >> below(64), cap = below(330), off = below(8) ? below(cap + 3) : UINT64_MAX - below(3);
    uint64_t op = below(12), sec = below(2) ? v : 0 - v, ns = below(1100000000);
    uint8_t *out = malloc(cap);
    memset(out, 0xaa, cap);
    uint64_t r, size = 0;
    switch (op) {
    case 0: r = clever_msgpack_put_nil(out, cap, off); size = clever_msgpack_size_nil(); break;
    case 1: r = clever_msgpack_put_uint(out, cap, off, v); size = clever_msgpack_size_uint(v); break;
    case 2: r = clever_msgpack_put_int(out, cap, off, (int64_t)sec); size = clever_msgpack_size_int((int64_t)sec); break;
    case 3: r = clever_msgpack_put_f32(out, cap, off, (uint32_t)v); size = clever_msgpack_size_f32(); break;
    case 4: r = clever_msgpack_put_f64(out, cap, off, v); size = clever_msgpack_size_f64(); break;
    case 5: r = clever_msgpack_put_str(out, cap, off, src, len); size = clever_msgpack_size_str(len); break;
    case 6: r = clever_msgpack_put_bin(out, cap, off, src, len); size = clever_msgpack_size_bin(len); break;
    case 7: r = clever_msgpack_put_ext(out, cap, off, (int8_t)v, src, len); size = clever_msgpack_size_ext(len); break;
    case 8: r = clever_msgpack_put_array(out, cap, off, v); size = clever_msgpack_size_array(v); break;
    case 9: r = clever_msgpack_put_map(out, cap, off, v); size = clever_msgpack_size_map(v); break;
    case 10: r = clever_msgpack_put_str_header(out, cap, off, v); size = clever_msgpack_size_str_header(v); break;
    default: r = clever_msgpack_put_timestamp(out, cap, off, (int64_t)sec, (uint32_t)ns);
             size = clever_msgpack_size_timestamp((int64_t)sec, (uint32_t)ns); break;
    }
    if (ERR(r)) {
        for (uint64_t i = 0; i < cap; i++) CHECK(out[i] == 0xaa);
    } else {
        CHECK(r == size && off <= cap && r <= cap - off);
        for (uint64_t i = 0; i < cap; i++) CHECK((i >= off && i < off + r) || out[i] == 0xaa);
        uint64_t back = clever_msgpack_next(out + off, r, 0, (uint64_t[4]){0}, 4);
        if (op == 10 && v) CHECK(ERR(back)); /* a str header alone: its payload is not there */
        else CHECK(back == r);
    }
    free(out);
    free(src);
}

int main(int argc, char **argv) {
    if (argc < 4) return fprintf(stderr, "usage: fuzz CORPUS SEED ITERATIONS [--full]\n"), 2;
    seed = state = strtoull(argv[2], 0, 10);
    uint64_t iterations = strtoull(argv[3], 0, 10);
    int full = argc > 4;

    static uint8_t *values[4096];
    static uint32_t lengths[4096];
    size_t count = 0;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return perror(argv[1]), 2;
    uint32_t n;
    while (count < 4096 && fread(&n, 4, 1, f) == 1) {
        values[count] = malloc(n);
        lengths[count] = n;
        if (fread(values[count], 1, n, f) != n) return fprintf(stderr, "short corpus\n"), 2;
        count++;
    }
    fclose(f);
    if (!count) return fprintf(stderr, "empty corpus\n"), 2;

    uint64_t cut = 0;
    for (size_t i = 0; i < count; i++) cut += prefixes(values[i], lengths[i], full);

    static uint8_t buf[MAX_INPUT + 1024];
    uint64_t kinds[5] = {0};
    for (iteration = 0; iteration < iterations; iteration++) {
        size_t len;
        uint64_t k = below(100);
        if (k < 40) len = random_bytes(buf), kinds[0]++;
        else if (k < 80) {
            size_t i = below(count);
            if (lengths[i] > 2000 && below(50)) i = 0; /* the long ones cost a lot each */
            memcpy(buf, values[i], lengths[i]);
            len = mutate(buf, lengths[i]), kinds[1]++;
        } else if (k < 90) len = huge(buf), kinds[2]++;
        else if (k < 91) len = deep(buf), kinds[3]++;
        else len = random_bytes(buf), kinds[0]++;
        any(buf, len);
        puts_atomic(), kinds[4]++;
    }
    for (size_t i = 0; i < count; i++) free(values[i]);
    printf("fuzz seed %llu: %zu corpus values, %llu prefixes; %llu random, %llu mutated, %llu huge-length, "
           "%llu deep inputs; %llu puts: ok\n",
           (unsigned long long)seed, count, (unsigned long long)cut, (unsigned long long)kinds[0],
           (unsigned long long)kinds[1], (unsigned long long)kinds[2], (unsigned long long)kinds[3],
           (unsigned long long)kinds[4]);
    return 0;
}
