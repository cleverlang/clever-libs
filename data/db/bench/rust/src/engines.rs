// The four engines behind one interface: a transaction of upserts, a read transaction of
// point lookups, a read transaction with a range scan, and "make everything durable now".
// Every engine sees the same calls; values are consumed through the engine's own view.
use crate::ffi::*;
use redb::{Database, Durability, ReadableDatabase, ReadableTable, TableDefinition};
use std::ffi::{CStr, CString};
use std::os::raw::{c_int, c_uint};
use std::ptr::{null, null_mut};

pub type Key = [u8; 16];

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Tier {
    Memory,
    Off,
    Normal,
    Full,
}

pub trait Engine {
    fn name(&self) -> &'static str;
    fn write(&mut self, items: &[(Key, [u8; 100])], idx: &[u32]);
    // point lookups in one read transaction: the digest of the values
    fn read(&mut self, items: &[(Key, [u8; 100])], idx: &[u32]) -> u64;
    // records from `lo` on, at most n: the digest
    fn scan(&mut self, lo: &Key, n: usize) -> (usize, u64);
    // the same, one record per call to the engine (clever-db's `scan` is leaf-at-a-time)
    fn scan_rows(&mut self, lo: &Key, n: usize) -> (usize, u64) { self.scan(lo, n) }
    fn count(&mut self) -> u64;
    fn durable(&mut self);
}

#[inline(always)]
pub fn digest(acc: u64, v: &[u8]) -> u64 {
    let w = u64::from_le_bytes(v[..8].try_into().unwrap());
    acc.rotate_left(5) ^ w.wrapping_add(v.len() as u64)
}

pub const CACHE: usize = 256 << 20;
pub const CKPT_BYTES: u64 = 4 << 20; // SQLite's default wal_autocheckpoint: 1000 pages of 4 KiB

// ---- clever-db ----
pub struct Clever {
    ctl: Vec<u64>,
    m: Vec<u8>,
    w: Vec<u8>,
    o: Vec<u8>,
    fs: [u64; 4],
    mem: bool,
}

impl Clever {
    pub fn open(path: &str, tier: Tier) -> Clever {
        let pages = (CACHE >> 12) as u64;
        unsafe {
            let mut c = Clever {
                ctl: vec![0; cdb_ctl_words(pages, pages) as usize],
                m: vec![0; cdb_cache_bytes(pages) as usize],
                w: vec![0; 256 << 10],
                o: vec![0; 1 << 20],
                fs: [0; 4],
                mem: tier == Tier::Memory,
            };
            let r = if c.mem {
                cdb_mem_open(c.ctl.as_mut_ptr(), c.ctl.len() as u64, c.m.as_mut_ptr(), c.m.len() as u64, pages, pages)
            } else {
                let sync = match tier { Tier::Full => 2, Tier::Normal => 1, _ => 0 };
                cdb_open(
                    c.ctl.as_mut_ptr(), c.ctl.len() as u64, c.m.as_mut_ptr(), c.m.len() as u64, c.w.as_mut_ptr(),
                    c.w.len() as u64, c.o.as_mut_ptr(), c.o.len() as u64, c.fs.as_mut_ptr(), path.as_ptr(),
                    path.len() as u64, pages, pages, sync, 1, CKPT_BYTES,
                )
            };
            assert_eq!(r, 0, "clever open {r:x}");
            c
        }
    }
    #[inline(always)]
    unsafe fn get(&mut self, snap: u64, k: &Key) -> u64 {
        cdb_get(
            self.ctl.as_mut_ptr(), self.ctl.len() as u64, self.m.as_mut_ptr(), self.m.len() as u64, self.w.as_ptr(),
            self.w.len() as u64, self.fs.as_mut_ptr(), snap, k.as_ptr(), 16,
        )
    }
}

impl Drop for Clever {
    fn drop(&mut self) {
        unsafe {
            cdb_close(
                self.ctl.as_mut_ptr(), self.ctl.len() as u64, self.m.as_mut_ptr(), self.m.len() as u64, self.w.as_mut_ptr(),
                self.w.len() as u64, self.o.as_mut_ptr(), self.o.len() as u64, self.fs.as_mut_ptr(),
            );
        }
    }
}

impl Engine for Clever {
    fn name(&self) -> &'static str { "clever-db" }
    fn write(&mut self, items: &[(Key, [u8; 100])], idx: &[u32]) {
        unsafe {
            let (c, cn) = (self.ctl.as_mut_ptr(), self.ctl.len() as u64);
            let (m, mn) = (self.m.as_mut_ptr(), self.m.len() as u64);
            let (w, wn) = (self.w.as_mut_ptr(), self.w.len() as u64);
            let (o, on) = (self.o.as_mut_ptr(), self.o.len() as u64);
            let fs = self.fs.as_mut_ptr();
            assert_eq!(cdb_begin_write(c, cn, m, mn, w, wn, fs), 0);
            for &i in idx {
                let (k, v) = &items[i as usize];
                let r = cdb_put(c, cn, m, mn, w, wn, fs, k.as_ptr(), 16, v.as_ptr(), 100);
                assert!(r < 2, "put {r:x}");
            }
            assert_eq!(cdb_commit(c, cn, m, mn, w, wn, o, on, fs), 0);
        }
    }
    fn read(&mut self, items: &[(Key, [u8; 100])], idx: &[u32]) -> u64 {
        let mut acc = 0;
        unsafe {
            let snap = cdb_begin_read(self.ctl.as_mut_ptr(), self.ctl.len() as u64);
            for &i in idx {
                let r = self.get(snap, &items[i as usize].0);
                assert!(r < 1 << 63, "get {r:x}");
                acc = digest(acc, std::slice::from_raw_parts(self.m.as_ptr().add((r >> 16) as usize), (r & 0xFFFF) as usize));
            }
            cdb_end_read(self.ctl.as_mut_ptr(), self.ctl.len() as u64, snap);
        }
        acc
    }
    fn scan(&mut self, lo: &Key, n: usize) -> (usize, u64) {
        let mut cur = [0u64; 48];
        let (mut acc, mut got) = (0, 0);
        unsafe {
            let (c, cn) = (self.ctl.as_mut_ptr(), self.ctl.len() as u64);
            let (m, mn) = (self.m.as_mut_ptr(), self.m.len() as u64);
            let (w, wn) = (self.w.as_ptr(), self.w.len() as u64);
            let fs = self.fs.as_mut_ptr();
            let snap = cdb_begin_read(c, cn);
            assert_eq!(cdb_scan_seek(c, cn, m, mn, w, wn, fs, cur.as_mut_ptr(), 48, snap, lo.as_ptr(), 16), 0);
            let mut b = [0u64; 128];
            while got < n {
                let room = (n - got).min(64) as u64;
                let r = cdb_scan_batch(c, cn, m, mn, w, wn, fs, cur.as_mut_ptr(), 48, lo.as_ptr(), 0, b.as_mut_ptr(), 2 * room);
                if r > room { break; }
                for e in b[..2 * r as usize].chunks_exact(2) {
                    acc = digest(acc, std::slice::from_raw_parts(m.add((e[0] >> 16) as usize), (e[0] & 0xFFFF) as usize));
                    acc = digest(acc, std::slice::from_raw_parts(m.add((e[1] >> 16) as usize), (e[1] & 0xFFFF) as usize));
                }
                got += r as usize;
            }
            cdb_end_read(c, cn, snap);
        }
        (got, acc)
    }
    fn scan_rows(&mut self, lo: &Key, n: usize) -> (usize, u64) {
        let mut cur = [0u64; 48];
        let (mut acc, mut got) = (0, 0);
        unsafe {
            let (c, cn) = (self.ctl.as_mut_ptr(), self.ctl.len() as u64);
            let (m, mn) = (self.m.as_mut_ptr(), self.m.len() as u64);
            let (w, wn) = (self.w.as_ptr(), self.w.len() as u64);
            let fs = self.fs.as_mut_ptr();
            let snap = cdb_begin_read(c, cn);
            assert_eq!(cdb_scan_seek(c, cn, m, mn, w, wn, fs, cur.as_mut_ptr(), 48, snap, lo.as_ptr(), 16), 0);
            while got < n {
                if cdb_scan_next(c, cn, m, mn, w, wn, fs, cur.as_mut_ptr(), 48, lo.as_ptr(), 0) != 0 { break; }
                acc = digest(acc, std::slice::from_raw_parts(m.add(cur[4] as usize), cur[5] as usize));
                acc = digest(acc, std::slice::from_raw_parts(m.add(cur[6] as usize), cur[7] as usize));
                got += 1;
            }
            cdb_end_read(c, cn, snap);
        }
        (got, acc)
    }
    fn count(&mut self) -> u64 { unsafe { cdb_count(self.ctl.as_ptr(), self.ctl.len() as u64, 0) } }
    fn durable(&mut self) {
        if self.mem { return; }
        unsafe {
            let r = cdb_checkpoint(
                self.ctl.as_mut_ptr(), self.ctl.len() as u64, self.m.as_mut_ptr(), self.m.len() as u64,
                self.w.as_mut_ptr(), self.w.len() as u64, self.o.as_mut_ptr(), self.o.len() as u64, self.fs.as_mut_ptr(),
            );
            assert_eq!(r, 0);
        }
    }
}

// ---- SQLite ----
pub struct Sqlite {
    db: *mut sqlite3,
    put: *mut sqlite3_stmt,
    get: *mut sqlite3_stmt,
    scan: *mut sqlite3_stmt,
    begin: *mut sqlite3_stmt,
    begin_w: *mut sqlite3_stmt,
    commit: *mut sqlite3_stmt,
    mem: bool,
}

pub fn sqlite_version() -> String { unsafe { CStr::from_ptr(sqlite3_libversion()).to_string_lossy().into() } }

impl Sqlite {
    pub fn open(path: &str, tier: Tier) -> Sqlite {
        let p = CString::new(if tier == Tier::Memory { ":memory:".to_string() } else { format!("{path}.sqlite") }).unwrap();
        unsafe {
            let mut db = null_mut();
            // READWRITE | CREATE | NOMUTEX: one thread, no mutexes
            assert_eq!(sqlite3_open_v2(p.as_ptr(), &mut db, 0x2 | 0x4 | 0x8000, null()), 0);
            let mut s = Sqlite { db, put: null_mut(), get: null_mut(), scan: null_mut(), begin: null_mut(), begin_w: null_mut(), commit: null_mut(), mem: tier == Tier::Memory };
            s.exec("PRAGMA page_size=4096");
            if !s.mem {
                s.exec("PRAGMA journal_mode=WAL");
                s.exec(match tier {
                    Tier::Full => "PRAGMA synchronous=FULL",
                    Tier::Normal => "PRAGMA synchronous=NORMAL",
                    _ => "PRAGMA synchronous=OFF",
                });
                // the same primitive as the other engines: F_FULLFSYNC (macOS fsync does not reach the platter)
                s.exec("PRAGMA fullfsync=1");
                s.exec("PRAGMA checkpoint_fullfsync=1");
            }
            s.exec(&format!("PRAGMA cache_size=-{}", CACHE >> 10));
            s.exec("PRAGMA locking_mode=EXCLUSIVE");
            s.exec("PRAGMA temp_store=MEMORY");
            s.exec("CREATE TABLE kv(k BLOB PRIMARY KEY, v BLOB NOT NULL) WITHOUT ROWID");
            s.put = s.prep("INSERT OR REPLACE INTO kv VALUES(?1, ?2)");
            s.get = s.prep("SELECT v FROM kv WHERE k = ?1");
            s.scan = s.prep("SELECT k, v FROM kv WHERE k >= ?1 ORDER BY k");
            s.begin = s.prep("BEGIN");
            s.begin_w = s.prep("BEGIN IMMEDIATE");
            s.commit = s.prep("COMMIT");
            s
        }
    }
    fn exec(&self, sql: &str) {
        let c = CString::new(sql).unwrap();
        unsafe { assert_eq!(sqlite3_exec(self.db, c.as_ptr(), null(), null_mut(), null_mut()), 0, "{sql}") }
    }
    fn prep(&self, sql: &str) -> *mut sqlite3_stmt {
        let c = CString::new(sql).unwrap();
        let mut st = null_mut();
        unsafe { assert_eq!(sqlite3_prepare_v3(self.db, c.as_ptr(), -1, 1, &mut st, null_mut()), 0, "{sql}") }
        st
    }
    unsafe fn run(&self, st: *mut sqlite3_stmt) {
        assert_eq!(sqlite3_step(st), SQLITE_DONE);
        sqlite3_reset(st);
    }
    pub fn pragma(&self, q: &str) -> String {
        let st = self.prep(q);
        unsafe {
            let mut out = vec![];
            while sqlite3_step(st) == SQLITE_ROW { out.push(CStr::from_ptr(sqlite3_column_text(st, 0)).to_string_lossy().to_string()); }
            sqlite3_finalize(st);
            out.join(" ")
        }
    }
}

impl Drop for Sqlite {
    fn drop(&mut self) {
        unsafe {
            for s in [self.put, self.get, self.scan, self.begin, self.begin_w, self.commit] { sqlite3_finalize(s); }
            sqlite3_close(self.db);
        }
    }
}

impl Engine for Sqlite {
    fn name(&self) -> &'static str { "sqlite" }
    fn write(&mut self, items: &[(Key, [u8; 100])], idx: &[u32]) {
        unsafe {
            self.run(self.begin_w);
            for &i in idx {
                let (k, v) = &items[i as usize];
                sqlite3_bind_blob(self.put, 1, k.as_ptr() as _, 16, null());
                sqlite3_bind_blob(self.put, 2, v.as_ptr() as _, 100, null());
                self.run(self.put);
            }
            self.run(self.commit);
        }
    }
    fn read(&mut self, items: &[(Key, [u8; 100])], idx: &[u32]) -> u64 {
        let mut acc = 0;
        unsafe {
            self.run(self.begin);
            for &i in idx {
                sqlite3_bind_blob(self.get, 1, items[i as usize].0.as_ptr() as _, 16, null());
                assert_eq!(sqlite3_step(self.get), SQLITE_ROW);
                let p = sqlite3_column_blob(self.get, 0);
                let n = sqlite3_column_bytes(self.get, 0);
                acc = digest(acc, std::slice::from_raw_parts(p, n as usize));
                sqlite3_reset(self.get);
            }
            self.run(self.commit);
        }
        acc
    }
    fn scan(&mut self, lo: &Key, n: usize) -> (usize, u64) {
        let (mut acc, mut got) = (0, 0);
        unsafe {
            sqlite3_bind_blob(self.scan, 1, lo.as_ptr() as _, 16, null());
            while got < n && sqlite3_step(self.scan) == SQLITE_ROW {
                let k = sqlite3_column_blob(self.scan, 0);
                let kn = sqlite3_column_bytes(self.scan, 0);
                acc = digest(acc, std::slice::from_raw_parts(k, kn as usize));
                let v = sqlite3_column_blob(self.scan, 1);
                let vn = sqlite3_column_bytes(self.scan, 1);
                acc = digest(acc, std::slice::from_raw_parts(v, vn as usize));
                got += 1;
            }
            sqlite3_reset(self.scan);
        }
        (got, acc)
    }
    fn count(&mut self) -> u64 { self.pragma("SELECT count(*) FROM kv").parse().unwrap() }
    fn durable(&mut self) { if !self.mem { self.exec("PRAGMA wal_checkpoint(FULL)"); } }
}

// ---- redb ----
const T: TableDefinition<&[u8], &[u8]> = TableDefinition::new("kv");
pub struct Redb { db: Database, tier: Tier }

impl Redb {
    pub fn open(path: &str, tier: Tier) -> Redb {
        let mut b = Database::builder();
        b.set_cache_size(CACHE);
        let db = if tier == Tier::Memory {
            b.create_with_backend(redb::backends::InMemoryBackend::new()).unwrap()
        } else {
            b.create(format!("{path}.redb")).unwrap()
        };
        let w = db.begin_write().unwrap();
        w.open_table(T).unwrap();
        w.commit().unwrap();
        Redb { db, tier }
    }
}

impl Engine for Redb {
    fn name(&self) -> &'static str { "redb" }
    fn write(&mut self, items: &[(Key, [u8; 100])], idx: &[u32]) {
        let mut w = self.db.begin_write().unwrap();
        w.set_durability(if self.tier == Tier::Full { Durability::Immediate } else { Durability::None }).unwrap();
        {
            let mut t = w.open_table(T).unwrap();
            for &i in idx {
                let (k, v) = &items[i as usize];
                t.insert(&k[..], &v[..]).unwrap();
            }
        }
        w.commit().unwrap();
    }
    fn read(&mut self, items: &[(Key, [u8; 100])], idx: &[u32]) -> u64 {
        let mut acc = 0;
        let r = self.db.begin_read().unwrap();
        let t = r.open_table(T).unwrap();
        for &i in idx {
            let g = t.get(&items[i as usize].0[..]).unwrap().unwrap();
            acc = digest(acc, g.value());
        }
        acc
    }
    fn scan(&mut self, lo: &Key, n: usize) -> (usize, u64) {
        let (mut acc, mut got) = (0, 0);
        let r = self.db.begin_read().unwrap();
        let t = r.open_table(T).unwrap();
        for e in t.range(&lo[..]..).unwrap() {
            let (k, v) = e.unwrap();
            acc = digest(acc, k.value());
            acc = digest(acc, v.value());
            got += 1;
            if got == n { break; }
        }
        (got, acc)
    }
    fn count(&mut self) -> u64 {
        use redb::ReadableTableMetadata;
        let r = self.db.begin_read().unwrap();
        r.open_table(T).unwrap().len().unwrap()
    }
    fn durable(&mut self) {
        if self.tier == Tier::Memory { return; }
        let mut w = self.db.begin_write().unwrap();
        w.set_durability(Durability::Immediate).unwrap();
        w.commit().unwrap();
    }
}

// ---- LMDB ----
pub struct Lmdb { env: *mut MDB_env, dbi: c_uint }

pub fn lmdb_version() -> String {
    unsafe { CStr::from_ptr(mdb_version(null_mut(), null_mut(), null_mut())).to_string_lossy().into() }
}

impl Lmdb {
    pub fn open(path: &str, tier: Tier) -> Lmdb {
        let p = CString::new(format!("{path}.lmdb")).unwrap();
        unsafe {
            let mut env = null_mut();
            assert_eq!(mdb_env_create(&mut env), 0);
            assert_eq!(mdb_env_set_mapsize(env, 1 << 30), 0);
            let flags = MDB_NOSUBDIR
                | match tier { Tier::Full => 0, _ => MDB_NOSYNC };
            assert_eq!(mdb_env_open(env, p.as_ptr(), flags, 0o644), 0);
            let mut t = null_mut();
            assert_eq!(mdb_txn_begin(env, null_mut(), 0, &mut t), 0);
            let mut dbi = 0;
            assert_eq!(mdb_dbi_open(t, null(), 0, &mut dbi), 0);
            assert_eq!(mdb_txn_commit(t), 0);
            Lmdb { env, dbi }
        }
    }
}
impl Drop for Lmdb {
    fn drop(&mut self) { unsafe { mdb_env_close(self.env) } }
}
impl Engine for Lmdb {
    fn name(&self) -> &'static str { "lmdb" }
    fn write(&mut self, items: &[(Key, [u8; 100])], idx: &[u32]) {
        unsafe {
            let mut t = null_mut();
            assert_eq!(mdb_txn_begin(self.env, null_mut(), 0, &mut t), 0);
            for &i in idx {
                let (k, v) = &items[i as usize];
                let mut k = MDB_val { size: 16, data: k.as_ptr() };
                let mut v = MDB_val { size: 100, data: v.as_ptr() };
                let r: c_int = mdb_put(t, self.dbi, &mut k, &mut v, 0);
                assert_eq!(r, 0);
            }
            assert_eq!(mdb_txn_commit(t), 0);
        }
    }
    fn read(&mut self, items: &[(Key, [u8; 100])], idx: &[u32]) -> u64 {
        let mut acc = 0;
        unsafe {
            let mut t = null_mut();
            assert_eq!(mdb_txn_begin(self.env, null_mut(), MDB_RDONLY, &mut t), 0);
            for &i in idx {
                let mut k = MDB_val { size: 16, data: items[i as usize].0.as_ptr() };
                let mut v = MDB_val { size: 0, data: null() };
                assert_eq!(mdb_get(t, self.dbi, &mut k, &mut v), 0);
                acc = digest(acc, std::slice::from_raw_parts(v.data, v.size));
            }
            mdb_txn_abort(t);
        }
        acc
    }
    fn scan(&mut self, lo: &Key, n: usize) -> (usize, u64) {
        let (mut acc, mut got) = (0, 0);
        unsafe {
            let mut t = null_mut();
            assert_eq!(mdb_txn_begin(self.env, null_mut(), MDB_RDONLY, &mut t), 0);
            let mut c = null_mut();
            assert_eq!(mdb_cursor_open(t, self.dbi, &mut c), 0);
            let mut k = MDB_val { size: 16, data: lo.as_ptr() };
            let mut v = MDB_val { size: 0, data: null() };
            let mut op = MDB_SET_RANGE;
            while got < n && mdb_cursor_get(c, &mut k, &mut v, op) == 0 {
                op = MDB_NEXT;
                acc = digest(acc, std::slice::from_raw_parts(k.data, k.size));
                acc = digest(acc, std::slice::from_raw_parts(v.data, v.size));
                got += 1;
            }
            mdb_cursor_close(c);
            mdb_txn_abort(t);
        }
        (got, acc)
    }
    fn count(&mut self) -> u64 { self.scan(&[0; 16], usize::MAX).0 as u64 }
    fn durable(&mut self) { unsafe { assert_eq!(mdb_env_sync(self.env, 1), 0) } }
}
