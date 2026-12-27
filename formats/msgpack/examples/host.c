/* A C host: compile out/dist/clever_msgpack.c on its own, include include/clever_msgpack.h here. */
#include <stdio.h>
#include <string.h>
#include "clever_msgpack.h"

int main(void) {
    uint8_t buf[64];
    uint64_t out[4], at = 0, w;

    /* each put returns the bytes written, or an error and writes nothing */
    w = clever_msgpack_put_array(buf, sizeof buf, at, 2);
    if (clever_msgpack_is_error(w)) return 1;
    at += w;
    w = clever_msgpack_put_int(buf, sizeof buf, at, -300);
    if (clever_msgpack_is_error(w)) return 1;
    at += w;
    w = clever_msgpack_put_str(buf, sizeof buf, at, (const uint8_t *)"hi", 2);
    if (clever_msgpack_is_error(w)) return 1;
    at += w;

    /* each get returns the position after the value; spans point into the input */
    uint64_t p = clever_msgpack_get_array(buf, at, 0, out, 4);
    if (clever_msgpack_is_error(p) || out[0] != 2) return 1;
    p = clever_msgpack_get_int(buf, at, p, out, 4);
    if (clever_msgpack_is_error(p)) return 1;
    printf("%lld\n", (long long)(int64_t)out[0]);
    p = clever_msgpack_get_str(buf, at, p, out, 4);
    if (clever_msgpack_is_error(p)) return 1;
    printf("%.*s\n", (int)out[1], (const char *)buf + out[0]);

    uint64_t r = clever_msgpack_get_int(buf, at, 0, out, 4);
    printf("error %llu at %llu\n", (unsigned long long)clever_msgpack_error_code(r),
           (unsigned long long)clever_msgpack_error_pos(r));
    return 0;
}
