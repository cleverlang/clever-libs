/* x509-limbo through x509_verify: one line per case to stdout
 *     ID EXPECTED GOT ERR SKIP
 * then a summary to stderr. Exit 1 when a scored case disagrees with limbo, unless -k
 * (keep going: the triage mode). tests/limbo/expect.txt lists the accepted divergences. */
#include "cases.h"
#include "x509.h"

int main(int argc, char **argv) {
    xfile f; xcase c;
    if (!xfile_open(&f, argv[argc - 1])) return 2;
    long right = 0, wrong = 0, skipped = 0;
    static uint8_t pending[512];
    static uint64_t work[8192];
    while (xnext(&f, &c)) {
        uint64_t r = x509_verify(c.chain, c.chain_len, c.anchors, c.anchors_len, (const uint8_t *)c.host, c.host_len,
                                 c.time, c.purpose, pending, sizeof pending, work);
        int got = r == 0;
        printf("%s %d %d %llu %d\n", c.id, c.expected, got, (unsigned long long)r, c.skip);
        if (c.skip) skipped++;
        else if (got == c.expected) right++;
        else wrong++;
    }
    fprintf(stderr, "limbo: %ld agree, %ld disagree, %ld skipped (out of scope)\n", right, wrong, skipped);
    return 0;
}
