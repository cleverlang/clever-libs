// the generated C on its own: build a query, parse it, read its name back, compare two names, refuse
// a truncated message. (The DNSSEC vectors run through tests/rfc_vectors.py.)
#include <stdio.h>
#include <string.h>
#include "clever_dns.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("smoke: FAIL %s (line %d)\n", #c, __LINE__); fails++; } } while (0)

int main(void) {
  static uint8_t q[512], idx[8224], nb[256];
  const uint8_t qname[] = "\x03www\x07" "example\x03" "com";   // with its NUL: the root
  uint64_t n = dns_build_query(q, sizeof q, 0x1234, 0x0100, qname, sizeof qname, 1, 1, 1232, 1);
  CHECK(n == 12 + sizeof qname + 4 + 11);
  uint64_t r = dns_parse(q, n, idx, sizeof idx);
  CHECK(r == 1);                                    // the OPT record
  CHECK(idx[18] == 1);                              // DO bit
  uint64_t w = dns_name_read(q, n, 12, nb, sizeof nb, 1);
  CHECK(w == sizeof qname && memcmp(nb, qname, w) == 0);
  const uint8_t a[] = "\x01" "a\x07" "example", b[] = "\x01" "Z\x01" "a\x07" "example";
  CHECK(dns_name_cmp(a, sizeof a, b, sizeof b) == 0);   // a.example < Z.a.example
  CHECK(dns_name_cmp(b, sizeof b, b, sizeof b) == 1);
  // a truncated message: an error, not a crash
  CHECK(dns_parse(q, 13, idx, sizeof idx) >> 63);
  CHECK(dns_index_len() == 8224 && dns_work_len() == 196608);
  printf("smoke: %s\n", fails ? "FAILED" : "ok");
  return fails != 0;
}
