/* The benchmark (BENCHMARKS.md): clever-x509 (out/dist/clever_x509.c), OpenSSL 4.1.0 and
 * rustls-webpki 0.103.16 (aws-lc-rs) in one process, on the same DER bytes
 * (tests/certs): for each of ed25519, p256, rsa2048
 *   parse    one end-entity certificate: x509_parse | d2i_X509 (+ X509_free) |
 *            webpki::EndEntityCert::try_from
 *   verify   the 3-certificate path leaf <- intermediate <- root, host www.example.com,
 *            a fixed time: x509_verify (parses the anchor on every call) |
 *            X509_verify_cert with a kept X509_STORE | verify_for_usage with kept anchors
 *            + verify_is_valid_for_subject_name
 * ROUNDS rounds; in each, every implementation runs each operation for about MS
 * milliseconds, in turn (so drift touches all of them alike). Output: one line per
 * (operation, algorithm, implementation) with the median and the min/max ns per
 * operation over the rounds.
 *     bench ROUNDS MS CERTDIR */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "clever_x509.h"
#include "ossl.h"
#include "webpki_shim.h"

static uint8_t *rd(const char *dir, const char *alg, const char *what, size_t *n) {
    char p[512]; snprintf(p, sizeof p, "%s/%s-%s.der", dir, alg, what);
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
    fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); rewind(f);
    uint8_t *b = malloc(*n); if (fread(b, 1, *n, f) != *n) exit(2); fclose(f);
    return b;
}
static double ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC_RAW, &t); return (double)t.tv_sec * 1e9 + (double)t.tv_nsec; }
static int cmpd(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

static const uint8_t HOST[] = "www.example.com";
static const uint64_t NOW = 1767225600;   /* 2026-01-01 */
static uint64_t work[8192];
static uint8_t info[256], pend[512];

typedef struct { const uint8_t *leaf, *chain, *root; size_t leaf_n, chain_n, root_n; ossl_prepared *op; webpki_prepared *wp; } fx;

/* one run of op (0 parse, 1 verify) by impl (0 clever, 1 openssl, 2 webpki); returns failures */
static int run(int op, int impl, fx *f) {
    if (op == 0) {
        if (impl == 0) return x509_parse(f->leaf, f->leaf_n, info, sizeof info, work) != 0;
        if (impl == 1) return ossl_parse(f->leaf, f->leaf_n);
        return webpki_parse(f->leaf, f->leaf_n);
    }
    if (impl == 0) return x509_verify(f->chain, f->chain_n, f->root, f->root_n, HOST, 15, NOW, 0, pend, sizeof pend, work) != 0;
    if (impl == 1) return ossl_verify_prepared(f->op, f->chain, f->chain_n, HOST, 15, NOW);
    return webpki_verify_prepared(f->wp, f->chain, f->chain_n, HOST, 15, NOW);
}

int main(int argc, char **argv) {
    int rounds = argc > 1 ? atoi(argv[1]) : 15;
    double ms = argc > 2 ? atof(argv[2]) : 150;
    const char *dir = argc > 3 ? argv[3] : "tests/certs";
    const char *algs[3] = {"ed25519", "p256", "rsa2048"}, *impls[3] = {"clever-x509", "openssl", "webpki"}, *ops[2] = {"parse", "verify"};
    fx f[3];
    for (int a = 0; a < 3; a++) {
        f[a].leaf = rd(dir, algs[a], "leaf", &f[a].leaf_n);
        f[a].chain = rd(dir, algs[a], "chain", &f[a].chain_n);
        f[a].root = rd(dir, algs[a], "root", &f[a].root_n);
        f[a].op = ossl_prepare(f[a].root, f[a].root_n);
        f[a].wp = webpki_prepare(f[a].root, f[a].root_n);
        for (int o = 0; o < 2; o++) for (int i = 0; i < 3; i++)
            if (run(o, i, &f[a])) { fprintf(stderr, "%s %s %s fails on the fixture\n", impls[i], ops[o], algs[a]); return 1; }
    }
    static double res[2][3][3][101];
    if (rounds > 101) rounds = 101;
    for (int r = 0; r < rounds; r++)
        for (int o = 0; o < 2; o++) for (int a = 0; a < 3; a++) for (int i = 0; i < 3; i++) {
            /* calibrate: double the batch until it takes ms / 8, then run for about ms */
            long batch = 1; double t;
            for (;;) { double t0 = ns(); for (long k = 0; k < batch; k++) run(o, i, &f[a]); t = ns() - t0; if (t > ms * 1e6 / 8) break; batch *= 2; }
            long n = (long)((double)batch * (ms * 1e6) / t); if (n < 1) n = 1;
            double t0 = ns(); int bad = 0;
            for (long k = 0; k < n; k++) bad |= run(o, i, &f[a]);
            res[o][a][i][r] = (ns() - t0) / (double)n;
            if (bad) { fprintf(stderr, "failure during timing\n"); return 1; }
        }
    for (int o = 0; o < 2; o++) for (int a = 0; a < 3; a++) for (int i = 0; i < 3; i++) {
        double *v = res[o][a][i]; qsort(v, (size_t)rounds, sizeof *v, cmpd);
        printf("%-7s %-8s %-12s median %10.1f ns  min %10.1f  max %10.1f  (%d rounds)\n", ops[o], algs[a], impls[i],
               v[rounds / 2], v[0], v[rounds - 1], rounds);
    }
    return 0;
}
