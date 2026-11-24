/* Wycheproof signature vectors (tests/vectors/wycheproof.py) through x509_sig_verify:
 * a "valid" case must verify (SV_OK), an "invalid" one must not, an "acceptable" one may
 * do either. Prints the counts; exit 1 on any wrong answer.
 *   wycheproof out/wycheproof.txt */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "x509.h"

static size_t unhex(const char *s, uint8_t *out, size_t cap) {
    if (strcmp(s, "-") == 0) return 0;
    size_t n = strlen(s) / 2;
    if (n > cap) { fprintf(stderr, "field too long\n"); exit(2); }
    for (size_t i = 0; i < n; i++) { unsigned v; sscanf(s + 2 * i, "%2x", &v); out[i] = (uint8_t)v; }
    return n;
}

int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "r");
    if (!f) { perror(argv[1]); return 2; }
    static char line[1 << 20];
    static char a[5][1 << 18];
    static uint8_t spki[1 << 16], alg[256], sig[1 << 16], msg[1 << 17];
    long ok = 0, bad = 0, acc_yes = 0, acc_no = 0;
    while (fgets(line, sizeof line, f)) {
        int exp; char where[256];
        if (sscanf(line, "%s %s %s %s %d %255s", a[0], a[1], a[2], a[3], &exp, where) != 6) continue;
        size_t ns = unhex(a[0], spki, sizeof spki), na = unhex(a[1], alg, sizeof alg);
        size_t ng = unhex(a[2], sig, sizeof sig), nm = unhex(a[3], msg, sizeof msg);
        uint64_t r = x509_sig_verify(spki, ns, alg, na, sig, ng, msg, nm);
        int got = r == 0;
        if (exp == 2) { if (got) acc_yes++; else acc_no++; continue; }
        if (got == exp) ok++;
        else { bad++; if (bad <= 20) printf("WRONG %s: expected %s, got sv=%llu\n", where, exp ? "valid" : "invalid", (unsigned long long)r); }
    }
    printf("wycheproof: %ld right, %ld wrong, acceptable: %ld accepted %ld rejected\n", ok, bad, acc_yes, acc_no);
    return bad != 0;
}
