
/* ---- clever-db: constants (src/abi.h, appended by tools/dist.sh) ----
 * A result is a value below 2^63 or one of these codes. `get` answers the value's position
 * in the cache << 16 | its length; the view is valid until the next call. */
#ifndef CLEVER_DB_ABI_H
#define CLEVER_DB_ABI_H
#define CDB_IS_ERROR(r) ((r) >= 0xFFFFFFFFFFFFFF00ull)
#define CDB_NOT_FOUND    0xFFFFFFFFFFFFFF01ull
#define CDB_NEED_READ    0xFFFFFFFFFFFFFF02ull /* core only: read page ctl[30], see src/pager.clvr */
#define CDB_NEED_WRITE   0xFFFFFFFFFFFFFF03ull
#define CDB_NEED_WAL     0xFFFFFFFFFFFFFF04ull
#define CDB_CORRUPT      0xFFFFFFFFFFFFFF05ull
#define CDB_FULL         0xFFFFFFFFFFFFFF06ull
#define CDB_CACHE        0xFFFFFFFFFFFFFF07ull
#define CDB_TOO_BIG      0xFFFFFFFFFFFFFF08ull
#define CDB_NO_TXN       0xFFFFFFFFFFFFFF09ull
#define CDB_TXN_OPEN     0xFFFFFFFFFFFFFF0Aull
#define CDB_SNAPSHOTS    0xFFFFFFFFFFFFFF0Bull
#define CDB_BAD_SNAPSHOT 0xFFFFFFFFFFFFFF0Cull
#define CDB_STALE        0xFFFFFFFFFFFFFF0Dull
#define CDB_IO           0xFFFFFFFFFFFFFF0Eull
#define CDB_ARGS         0xFFFFFFFFFFFFFF0Full
#define CDB_SYNC_OFF 0
#define CDB_SYNC_NORMAL 1
#define CDB_SYNC_FULL 2
#define CDB_CURSOR_WORDS 48
#define CDB_MAX_KEY 256
#define CDB_MAX_KEY_PLUS_VALUE 1000
#endif
