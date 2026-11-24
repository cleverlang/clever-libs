/* Byte-level fuzzing of x509_parse and x509_verify under ASan/UBSan: the fixture chains
 * (tests/certs) with random bit flips, byte overwrites, insertions, deletions and
 * truncations, N iterations. Checks, besides the sanitizers:
 *   - x509_parse's offsets (TBS, names, SPKI, key, signature, SAN, EKU, serial, NC)
 *     all lie inside the input when it succeeds;
 *   - x509_verify accepts a damaged chain only if the damage left the leaf's and the
 *     intermediate's DER exactly as they were (it cannot, since every damage is applied
 *     to them) -- i.e. it never accepts;
 *   - both answers are deterministic (the same input twice, the same result).
 *     rawfuzz -n N -s SEED CERTDIR */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "x509.h"

static uint64_t rs = 1;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static uint8_t *rd(const char *dir, const char *f, size_t *n) {
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, f);
    FILE *fp = fopen(p, "rb"); if (!fp) { perror(p); exit(2); }
    fseek(fp, 0, SEEK_END); *n = (size_t)ftell(fp); rewind(fp);
    uint8_t *b = malloc(*n); if (fread(b, 1, *n, fp) != *n) exit(2); fclose(fp); return b;
}
static uint64_t le(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

int main(int argc, char **argv) {
    long n = 100000; uint64_t seed = 1; const char *dir = argv[argc - 1];
    for (int i = 1; i + 1 < argc; i++) {
        if (!strcmp(argv[i], "-n")) n = atol(argv[++i]);
        else if (!strcmp(argv[i], "-s")) seed = strtoull(argv[++i], NULL, 10);
    }
    rs = seed * 0x9E3779B97F4A7C15ull | 1;
    const char *algs[3] = {"ed25519", "p256", "rsa2048"};
    uint8_t *chain[3], *root[3]; size_t cn[3], rn[3];
    for (int a = 0; a < 3; a++) {
        char f[64];
        snprintf(f, sizeof f, "%s-chain.der", algs[a]); chain[a] = rd(dir, f, &cn[a]);
        snprintf(f, sizeof f, "%s-root.der", algs[a]); root[a] = rd(dir, f, &rn[a]);
    }
    static uint64_t work[8192];
    static uint8_t buf[8192], info[256], pend[512];
    long accepted = 0, parsed = 0, bad = 0;
    for (long it = 0; it < n; it++) {
        int a = (int)(rnd() % 3);
        size_t len = cn[a];
        memcpy(buf, chain[a], len);
        int k = 1 + (int)(rnd() % 4), damaged = 0;
        for (int j = 0; j < k; j++) {
            size_t at = rnd() % len;
            switch (rnd() % 5) {
            case 0: buf[at] ^= (uint8_t)(1u << (rnd() % 8)); damaged = 1; break;
            case 1: { uint8_t v = (uint8_t)rnd(); damaged |= v != buf[at]; buf[at] = v; break; }
            case 2: if (len < sizeof buf - 1) { memmove(buf + at + 1, buf + at, len - at); buf[at] = (uint8_t)rnd(); len++; damaged = 1; } break;
            case 3: if (len > 1) { memmove(buf + at, buf + at + 1, len - at - 1); len--; damaged = 1; } break;
            default: if (at > 0) { len = at; damaged = 1; } break;
            }
        }
        /* parse the (damaged) leaf region: the first element, as much of it as is there */
        size_t pl = len;
        uint64_t r1 = x509_parse(buf, pl, info, sizeof info, work);
        uint64_t r2 = x509_parse(buf, pl, info, sizeof info, work);
        if (r1 != r2) { bad++; printf("nondeterministic parse at %ld\n", it); }
        if (r1 == 0) {
            parsed++;
            /* (at, len) pairs: TBS 2/3, issuer 4/5, subject 6/7, SPKI 8/9, key 13/14, sig 17/18,
             * SAN 21/22, EKU 24/25, serial 26/27, NC 28/29, 30/31 */
            static const int pairs[11][2] = {{2,3},{4,5},{6,7},{8,9},{13,14},{17,18},{21,22},{24,25},{26,27},{28,29},{30,31}};
            for (int q = 0; q < 11; q++) {
                uint64_t at = le(info + 8 * pairs[q][0]), l = le(info + 8 * pairs[q][1]);
                if (l && (at > pl || l > pl - at)) { bad++; if (bad < 10) printf("offset out of range at %ld (field %d)\n", it, pairs[q][0]); }
            }
        }
        uint64_t v1 = x509_verify(buf, len, root[a], rn[a], (const uint8_t *)"www.example.com", 15, 1767225600, 0, pend, sizeof pend, work);
        uint64_t v2 = x509_verify(buf, len, root[a], rn[a], (const uint8_t *)"www.example.com", 15, 1767225600, 0, pend, sizeof pend, work);
        if (v1 != v2) { bad++; printf("nondeterministic verify at %ld\n", it); }
        if (v1 == 0) {
            accepted++;
            if (damaged && (len != cn[a] || memcmp(buf, chain[a], len) != 0)) {
                /* damage that leaves a valid chain must be outside the signed parts: there are
                 * none (the chain is exactly two signed certificates), so this is a failure */
                bad++; if (bad < 10) printf("ACCEPTED a damaged chain at %ld (%s)\n", it, algs[a]);
                char fn[64]; snprintf(fn, sizeof fn, "out/rawfuzz-accepted-%ld.der", it);
                FILE *o = fopen(fn, "wb"); if (o) { fwrite(buf, 1, len, o); fclose(o); }
            }
        }
    }
    printf("rawfuzz: %ld iterations, %ld parsed, %ld verified, %ld failures\n", n, parsed, accepted, bad);
    return bad != 0;
}
