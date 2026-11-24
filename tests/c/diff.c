/* The differential driver: every case of a case file through clever-x509, OpenSSL 4.1.0
 * and rustls-webpki, one tab-separated line per case:
 *     ID EXPECTED SKIP CLEVER_ERR OSSL_RC OSSL_ERR WEBPKI_RC WEBPKI_ERR
 * clever-x509 runs with X509_F_DEFER_PQ; a path it returns as E_PENDING_PQ is accepted
 * only if OpenSSL's ML-DSA verifies every listed signature (the hook of DESIGN.md §6.4,
 * end to end). tests/diff/report.py joins Go's answers and buckets the disagreements.
 *     diff CASES.bin > out/diff/cases.tsv */
#include "cases.h"
#include "ossl.h"
#include "webpki_shim.h"
#include "x509.h"

static uint64_t le64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

int main(int argc, char **argv) {
    xfile f; xcase c;
    if (!xfile_open(&f, argv[argc - 1])) return 2;
    static uint8_t pending[512];
    static uint64_t work[8192];
    char oerr[256], werr[512];
    long n = 0;
    while (xnext(&f, &c)) {
        uint64_t r = x509_verify(c.chain, c.chain_len, c.anchors, c.anchors_len, (const uint8_t *)c.host, c.host_len,
                                 c.time, c.purpose | 4, pending, sizeof pending, work);
        if (r == 64) {   /* E_PENDING_PQ: verify the ML-DSA signatures */
            uint64_t k = le64(pending);
            int ok = k > 0 && k <= 7;
            for (uint64_t i = 0; ok && i < k; i++) {
                const uint8_t *e = pending + 8 + 64 * i;
                uint64_t alg = le64(e), ma = le64(e + 8), ml = le64(e + 16), sa = le64(e + 24), sl = le64(e + 32);
                uint64_t kb = le64(e + 40), ka = le64(e + 48), kl = le64(e + 56);
                const uint8_t *kbuf = kb ? c.anchors : c.chain;
                uint64_t klim = kb ? c.anchors_len : c.chain_len;
                ok = ma + ml <= c.chain_len && sa + sl <= c.chain_len && ka + kl <= klim &&
                     ossl_mldsa_verify(alg, kbuf + ka, kl, c.chain + ma, ml, c.chain + sa, sl);
            }
            r = ok ? 0 : 29;   /* E_BAD_SIG */
        }
        int o = ossl_verify(c.chain, c.chain_len, c.anchors, c.anchors_len, (const uint8_t *)c.host, c.host_len, c.time,
                            c.purpose, oerr, sizeof oerr);
        int w = webpki_verify(c.chain, c.chain_len, c.anchors, c.anchors_len, (const uint8_t *)c.host, c.host_len, c.time,
                              c.purpose, werr, sizeof werr);
        for (char *p = werr; *p; p++) if (*p == '\t' || *p == '\n') *p = ' ';
        printf("%s\t%d\t%d\t%llu\t%d\t%s\t%d\t%s\n", c.id, c.expected, c.skip, (unsigned long long)r, o, oerr, w, werr);
        n++;
    }
    fprintf(stderr, "diff: %ld cases\n", n);
    return 0;
}
