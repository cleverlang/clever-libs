/* A C host of the C library: includes the header, links the C compiled on its own. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "clever_msgpack.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "smoke.c:%d: %s\n", __LINE__, #c); return 1; } } while (0)

int main(void) {
    uint8_t buf[64];
    uint64_t at = 0, out[4];
    at += clever_msgpack_put_array(buf, sizeof buf, at, 4);
    at += clever_msgpack_put_int(buf, sizeof buf, at, INT64_MIN);
    at += clever_msgpack_put_ext(buf, sizeof buf, at, -128, (const uint8_t *)"x", 1);
    at += clever_msgpack_put_str(buf, sizeof buf, at, (const uint8_t *)"hi", 2);
    at += clever_msgpack_put_timestamp(buf, sizeof buf, at, -1, 999999999);
    CHECK(at == 31 && buf[1] == 0xd3 && buf[2] == 0x80 && buf[11] == 0x80);
    CHECK(clever_msgpack_validate(buf, at, 0, 8, 8, 1) == at);
    CHECK(clever_msgpack_get_int(buf, at, 1, out, 4) == 10 && (int64_t)out[0] == INT64_MIN);
    CHECK(clever_msgpack_get_ext(buf, at, 10, out, 4) == 13 && (int64_t)out[0] == -128);
    CHECK(clever_msgpack_get_str(buf, at, 13, out, 4) == 16 && out[1] == 2 && !memcmp(buf + out[0], "hi", 2));
    CHECK(clever_msgpack_get_timestamp(buf, at, 16, out, 4) == at && (int64_t)out[0] == -1 && out[1] == 999999999);
    CHECK(clever_msgpack_size_int(-33) == 2 && clever_msgpack_size_timestamp(-1, 0) == 15);
    uint64_t r = clever_msgpack_skip(buf, at - 1, 0, 8);
    CHECK(clever_msgpack_is_error(r) && clever_msgpack_error_code(r) == 1 && clever_msgpack_error_pos(r) == 16);
    /* every extension type through the header's int8_t: the C takes a uint8_t, and `clever header`
     * and `clever c` 0.4.2 disagree there, so this is checked by calling */
    for (int ty = -128; ty < 128; ty++) {
        CHECK(clever_msgpack_put_ext(buf, sizeof buf, 0, (int8_t)ty, (const uint8_t *)"x", 1) == 3);
        CHECK(buf[0] == 0xd4 && buf[1] == (uint8_t)ty && buf[2] == 'x');
    }
    puts("C smoke: ok");
    return 0;
}
