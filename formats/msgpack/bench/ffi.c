/* The cost of the C boundary: the same loops with the library as its own translation unit, and
 * (-DINLINE) with its C included here, where clang may inline. ns per call, 7 runs. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#ifdef INLINE
#include "../out/dist/clever_msgpack.c"
#define HOW "C, one translation unit"
#else
uint64_t clever_msgpack_put_uint(uint8_t *out, uint64_t out_len, uint64_t off, uint64_t v);
uint64_t clever_msgpack_next(const uint8_t *src, uint64_t n, uint64_t pos, uint8_t *tok, uint64_t tok_len);
#define HOW "C, separate translation units"
#endif

enum { N = 4096, ROUNDS = 4000, REPS = 7 };

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e9 + t.tv_nsec;
}
static int cmp(const void *a, const void *b) { return (*(const double *)a > *(const double *)b) - (*(const double *)a < *(const double *)b); }

int main(void) {
    static uint8_t buf[N * 9];
    uint64_t tok[4], sink = 0, len = 0;
    double put[REPS], next[REPS];
    for (int r = 0; r < REPS; r++) {
        double t = now();
        for (int k = 0; k < ROUNDS; k++) {
            len = 0;
            for (uint64_t i = 0; i < N; i++) len += clever_msgpack_put_uint(buf, sizeof buf, len, (i * 0x9E3779B97F4A7C15u + k) >> (i & 63));
            sink += buf[len - 1];
        }
        put[r] = (now() - t) / ROUNDS / N;
        t = now();
        for (int k = 0; k < ROUNDS; k++) {
            uint64_t items = 0;
            for (uint64_t p = 0; p < len; items++) {
                p = clever_msgpack_next(buf, len, p, (uint8_t *)tok, 4);
                sink += tok[1];
            }
            if (items != N) return 1;
        }
        next[r] = (now() - t) / ROUNDS / N;
    }
    qsort(put, REPS, sizeof *put, cmp);
    qsort(next, REPS, sizeof *next, cmp);
    printf("| %s | %.2f (%.2f-%.2f) | %.2f (%.2f-%.2f) |\n", HOW, put[3], put[0], put[6], next[3], next[0], next[6]);
    return sink == 1;
}
