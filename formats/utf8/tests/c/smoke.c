/* the generated C on its own: it builds with -Wall -Werror and gives the documented
 * results on a few inputs (tests/run.sh, "include/ is current"). */
#include "clever_utf8.h"
#include <stdio.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { printf("smoke: %s failed (line %d)\n", #c, __LINE__); return 1; } } while (0)
int main(void) {
  const uint8_t ok[] = "na\xc3\xafve \xe6\x97\xa5\xe6\x9c\xac \xf0\x9f\x98\x80";
  size_t n = sizeof ok - 1;
  CHECK(clever_utf8_validate(ok, n) == n);
  const uint8_t bad[] = "ab\xed\xa0\x80";
  uint64_t r = clever_utf8_validate(bad, 5);
  CHECK(clever_utf8_is_error(r) && clever_utf8_error_code(r) == 6 && clever_utf8_error_pos(r) == 2);
  uint16_t u16[32];
  uint64_t m = clever_utf8_to_utf16le(u16, 32, ok, n);
  CHECK(m == 11 && u16[2] == 0xEF && u16[9] == 0xD83D && u16[10] == 0xDE00);
  uint8_t back[64];
  CHECK(clever_utf16le_to_utf8(back, 64, u16, m) == n && memcmp(back, ok, n) == 0);
  r = clever_utf16le_to_utf8(back, 3, u16, m);
  CHECK(clever_utf8_is_error(r) && clever_utf8_error_code(r) == 10 && clever_utf8_error_pos(r) == 2);
  uint8_t t[64], d[64];
  const uint8_t msg[] = "any carnal pleas";
  CHECK(clever_base64_encode(t, 64, msg, 16, 0) == 24 && memcmp(t, "YW55IGNhcm5hbCBwbGVhcw==", 24) == 0);
  CHECK(clever_base64_decode(d, 64, t, 24, 0) == 16 && memcmp(d, msg, 16) == 0);
  r = clever_base64_decode(d, 64, (const uint8_t *)"YW55IGNhcm5hbCBwbGVhcx==", 24, 0);
  CHECK(clever_utf8_is_error(r) && clever_utf8_error_code(r) == 9);
  printf("smoke: ok\n");
  return 0;
}
