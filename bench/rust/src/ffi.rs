// Hand-written declarations of the three C interfaces (only what the benchmark calls).
#![allow(non_camel_case_types, dead_code)]
use std::os::raw::{c_char, c_int, c_uint, c_void};

extern "C" {
    pub fn cdb_ctl_words(maxp: u64, frames: u64) -> u64;
    pub fn cdb_cache_bytes(frames: u64) -> u64;
    pub fn cdb_mem_open(ctl: *mut u64, n: u64, m: *mut u8, mn: u64, maxp: u64, frames: u64) -> u64;
    pub fn cdb_open(
        ctl: *mut u64, n: u64, m: *mut u8, mn: u64, w: *mut u8, wn: u64, o: *mut u8, on: u64, fs: *mut u64,
        path: *const u8, pn: u64, maxp: u64, frames: u64, sync: u64, group: u64, ckpt: u64,
    ) -> u64;
    pub fn cdb_get(
        ctl: *mut u64, n: u64, m: *mut u8, mn: u64, w: *const u8, wn: u64, fs: *mut u64, snap: u64, k: *const u8, kn: u64,
    ) -> u64;
    pub fn cdb_begin_read(ctl: *mut u64, n: u64) -> u64;
    pub fn cdb_end_read(ctl: *mut u64, n: u64, snap: u64) -> u64;
    pub fn cdb_count(ctl: *const u64, n: u64, snap: u64) -> u64;
    pub fn cdb_begin_write(ctl: *mut u64, n: u64, m: *mut u8, mn: u64, w: *mut u8, wn: u64, fs: *mut u64) -> u64;
    pub fn cdb_put(
        ctl: *mut u64, n: u64, m: *mut u8, mn: u64, w: *mut u8, wn: u64, fs: *mut u64, k: *const u8, kn: u64,
        v: *const u8, vn: u64,
    ) -> u64;
    pub fn cdb_commit(ctl: *mut u64, n: u64, m: *mut u8, mn: u64, w: *mut u8, wn: u64, o: *mut u8, on: u64, fs: *mut u64) -> u64;
    pub fn cdb_checkpoint(ctl: *mut u64, n: u64, m: *mut u8, mn: u64, w: *mut u8, wn: u64, o: *mut u8, on: u64, fs: *mut u64) -> u64;
    pub fn cdb_close(ctl: *mut u64, n: u64, m: *mut u8, mn: u64, w: *mut u8, wn: u64, o: *mut u8, on: u64, fs: *mut u64) -> u64;
    pub fn cdb_scan_seek(
        ctl: *mut u64, n: u64, m: *mut u8, mn: u64, w: *const u8, wn: u64, fs: *mut u64, cur: *mut u64, cn: u64, snap: u64,
        lo: *const u8, ln: u64,
    ) -> u64;
    pub fn cdb_scan_next(
        ctl: *mut u64, n: u64, m: *mut u8, mn: u64, w: *const u8, wn: u64, fs: *mut u64, cur: *mut u64, cn: u64,
        hi: *const u8, hn: u64,
    ) -> u64;
    pub fn cdb_scan_batch(
        ctl: *mut u64, n: u64, m: *mut u8, mn: u64, w: *const u8, wn: u64, fs: *mut u64, cur: *mut u64, cn: u64,
        hi: *const u8, hn: u64, out: *mut u64, on: u64,
    ) -> u64;
    pub fn cdb_stat(ctl: *const u64, n: u64, i: u64) -> u64;
}

#[repr(C)]
pub struct sqlite3 { _p: [u8; 0] }
#[repr(C)]
pub struct sqlite3_stmt { _p: [u8; 0] }
pub const SQLITE_ROW: c_int = 100;
pub const SQLITE_DONE: c_int = 101;
extern "C" {
    pub fn sqlite3_libversion() -> *const c_char;
    pub fn sqlite3_open_v2(name: *const c_char, db: *mut *mut sqlite3, flags: c_int, vfs: *const c_char) -> c_int;
    pub fn sqlite3_close(db: *mut sqlite3) -> c_int;
    pub fn sqlite3_exec(db: *mut sqlite3, sql: *const c_char, cb: *const c_void, a: *mut c_void, e: *mut *mut c_char) -> c_int;
    pub fn sqlite3_prepare_v3(
        db: *mut sqlite3, sql: *const c_char, n: c_int, flags: c_uint, st: *mut *mut sqlite3_stmt, tail: *mut *const c_char,
    ) -> c_int;
    pub fn sqlite3_bind_blob(st: *mut sqlite3_stmt, i: c_int, p: *const c_void, n: c_int, d: *const c_void) -> c_int;
    pub fn sqlite3_step(st: *mut sqlite3_stmt) -> c_int;
    pub fn sqlite3_reset(st: *mut sqlite3_stmt) -> c_int;
    pub fn sqlite3_finalize(st: *mut sqlite3_stmt) -> c_int;
    pub fn sqlite3_column_blob(st: *mut sqlite3_stmt, i: c_int) -> *const u8;
    pub fn sqlite3_column_bytes(st: *mut sqlite3_stmt, i: c_int) -> c_int;
    pub fn sqlite3_column_text(st: *mut sqlite3_stmt, i: c_int) -> *const c_char;
}

#[repr(C)]
pub struct MDB_env { _p: [u8; 0] }
#[repr(C)]
pub struct MDB_txn { _p: [u8; 0] }
#[repr(C)]
pub struct MDB_cursor { _p: [u8; 0] }
#[repr(C)]
#[derive(Clone, Copy)]
pub struct MDB_val { pub size: usize, pub data: *const u8 }
pub const MDB_NOSUBDIR: c_uint = 0x4000;
pub const MDB_NOSYNC: c_uint = 0x10000;
pub const MDB_RDONLY: c_uint = 0x20000;
pub const MDB_NOMETASYNC: c_uint = 0x40000;
pub const MDB_NEXT: c_int = 8;
pub const MDB_SET_RANGE: c_int = 17;
extern "C" {
    pub fn mdb_version(a: *mut c_int, b: *mut c_int, c: *mut c_int) -> *const c_char;
    pub fn mdb_env_create(e: *mut *mut MDB_env) -> c_int;
    pub fn mdb_env_set_mapsize(e: *mut MDB_env, n: usize) -> c_int;
    pub fn mdb_env_open(e: *mut MDB_env, p: *const c_char, flags: c_uint, mode: u16) -> c_int;
    pub fn mdb_env_sync(e: *mut MDB_env, force: c_int) -> c_int;
    pub fn mdb_env_close(e: *mut MDB_env);
    pub fn mdb_txn_begin(e: *mut MDB_env, parent: *mut MDB_txn, flags: c_uint, t: *mut *mut MDB_txn) -> c_int;
    pub fn mdb_txn_commit(t: *mut MDB_txn) -> c_int;
    pub fn mdb_txn_abort(t: *mut MDB_txn);
    pub fn mdb_dbi_open(t: *mut MDB_txn, name: *const c_char, flags: c_uint, dbi: *mut c_uint) -> c_int;
    pub fn mdb_get(t: *mut MDB_txn, dbi: c_uint, k: *mut MDB_val, v: *mut MDB_val) -> c_int;
    pub fn mdb_put(t: *mut MDB_txn, dbi: c_uint, k: *mut MDB_val, v: *mut MDB_val, flags: c_uint) -> c_int;
    pub fn mdb_cursor_open(t: *mut MDB_txn, dbi: c_uint, c: *mut *mut MDB_cursor) -> c_int;
    pub fn mdb_cursor_close(c: *mut MDB_cursor);
    pub fn mdb_cursor_get(c: *mut MDB_cursor, k: *mut MDB_val, v: *mut MDB_val, op: c_int) -> c_int;
}
