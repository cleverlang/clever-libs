/* the generated C on its own: build a message by hand, encode it, decode it, read it back. */
#include "clever_proto.h"
#include "clever_proto_schemas.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { printf("smoke: line %d\n", __LINE__); return 1; } } while (0)
int main(void) {
  /* strings live in a text buffer; records in an arena: word 0 unused, the root at 1 */
  const char *text = "Ada Lovelaceada@example.com+44 20 7946 0000";
  uint64_t a[256] = {0};
  uint64_t book = 1, person = book + CP_AddressBook_WORDS, phone = person + CP_Person_WORDS, arr = phone + CP_Person_PhoneNumber_WORDS;
  a[arr] = person; a[arr + 1] = phone;
  a[book + CP_AddressBook_people] = 1 | 1ull << 32; a[book + CP_AddressBook_people + 1] = arr;
  a[book + CP_AddressBook_revision] = 300;
  a[person + CP_Person_name] = cp_span(0, 12); a[person + CP_Person_id] = (uint32_t)-5; a[person + CP_Person_email] = cp_span(12, 15);
  a[person + CP_Person_nickname] = cp_span(0, 3); a[person + CP_Person_HAS_nickname_WORD] |= CP_Person_HAS_nickname;
  a[person + CP_Person_phones] = 1 | 1ull << 32; a[person + CP_Person_phones + 1] = arr + 1;
  a[phone + CP_Person_PhoneNumber_number] = cp_span(27, 16); a[phone + CP_Person_PhoneNumber_type] = CP_PHONE_TYPE_WORK;
  uint8_t out[512];
  uint64_t at = clever_proto_encode_AddressBook(out, sizeof out, (const uint8_t *)text, strlen(text), a, arr + 2, book);
  CHECK(!clever_proto_is_error(at));
  const uint8_t *wire = out + at; uint64_t n = sizeof out - at;
  uint64_t b[512];
  CHECK(clever_proto_arena_bound_AddressBook(n) >= 64);
  uint64_t used = clever_proto_decode_AddressBook(wire, n, b, 512);
  CHECK(!clever_proto_is_error(used));
  CHECK(cp_count(b[1 + CP_AddressBook_people]) == 1 && b[1 + CP_AddressBook_revision] == 300);
  uint64_t p = b[b[1 + CP_AddressBook_people + 1]];
  CHECK((int32_t)b[p + CP_Person_id] == -5);
  CHECK(cp_len(b[p + CP_Person_name]) == 12 && !memcmp(wire + cp_off(b[p + CP_Person_name]), "Ada Lovelace", 12));
  CHECK((b[p + CP_Person_HAS_nickname_WORD] & CP_Person_HAS_nickname) && b[p + CP_Person_home] == 0);
  uint64_t q = b[b[p + CP_Person_phones + 1]];
  CHECK(b[q + CP_Person_PhoneNumber_type] == CP_PHONE_TYPE_WORK);
  CHECK(clever_proto_error_code(clever_proto_decode_AddressBook(wire, n - 1, b, 512)) == 1);
  CHECK(clever_proto_error_code(clever_proto_decode_AddressBook(wire, n, b, 20)) == 7);
  CHECK(clever_proto_error_code(clever_proto_decode_AddressBook(wire, UINT64_C(1) << 31, b, 512)) == 8);
  CHECK(clever_proto_error_code(clever_proto_encode_AddressBook(out, 40, (const uint8_t *)text, strlen(text), a, arr + 2, book)) == 10);
  CHECK(clever_proto_wire_validate(wire, n) == n && clever_proto_varint_size(127) == 1 && clever_proto_varint_size(128) == 2);
  uint8_t v[64]; uint64_t xs[3] = {0, 300, UINT64_MAX}, ys[3];
  uint64_t l = clever_proto_varint_encode(v, sizeof v, xs, 3);
  CHECK(l == 13 && clever_proto_varint_decode(v, l, ys, 3) == 13 && !memcmp(xs, ys, sizeof xs));
  CHECK(clever_proto_unzigzag32(clever_proto_zigzag32((uint32_t)-7)) == (uint32_t)-7);
  printf("smoke: ok (%llu bytes)\n", (unsigned long long)n);
  return 0;
}
