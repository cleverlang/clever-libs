// cdbbench TIER ROUNDS [CALIBRATION]     TIER: memory | off | normal | full
//
// Alternating paired rounds: in every round each workload runs on every engine, in an order
// that rotates from round to round. Results are verified against the generator before any
// time is reported. One line per measurement:
//   raw TIER ROUND WORKLOAD ENGINE ORDER_POSITION NANOSECONDS OPS
mod engines;
mod ffi;
use engines::*;
use std::time::Instant;

const N: usize = 100_000;

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 = self.0.wrapping_add(0x9E3779B97F4A7C15);
        let mut z = self.0;
        z = (z ^ (z >> 30)).wrapping_mul(0xBF58476D1CE4E5B9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94D049BB133111EB);
        z ^ (z >> 31)
    }
    fn below(&mut self, n: usize) -> usize { (self.next() % n as u64) as usize }
    fn shuffle(&mut self, v: &mut [u32]) {
        for i in (1..v.len()).rev() { v.swap(i, self.below(i + 1)); }
    }
}

fn items(seed: u64, version: u64) -> Vec<(Key, [u8; 100])> {
    let mut r = Rng(seed ^ (version << 32));
    (0..N)
        .map(|i| {
            let mut k = [0u8; 16];
            k.copy_from_slice(format!("{:016}", i as u64 * 7).as_bytes()); // zero-padded decimal, 16 bytes
            let mut v = [0u8; 100];
            for c in v.chunks_mut(8) { let w = r.next().to_le_bytes(); let n = c.len(); c.copy_from_slice(&w[..n]); }
            (k, v)
        })
        .collect()
}

fn engine(kind: usize, path: &str, tier: Tier) -> Box<dyn Engine> {
    match kind {
        0 => Box::new(Clever::open(path, tier)),
        1 => Box::new(Sqlite::open(path, tier)),
        2 => Box::new(Redb::open(path, tier)),
        _ => Box::new(Lmdb::open(path, tier)),
    }
}

fn expect_read(it: &[(Key, [u8; 100])], idx: &[u32]) -> u64 {
    idx.iter().fold(0, |a, &i| digest(a, &it[i as usize].1))
}
fn expect_scan(it: &[(Key, [u8; 100])], lo: usize, n: usize) -> (usize, u64) {
    let end = (lo + n).min(N);
    (end - lo, it[lo..end].iter().fold(0, |a, (k, v)| digest(digest(a, k), v)))
}

// With bench/syncspy.dylib inserted: what each engine issues for 20 one-record transactions
// and one closing sync, per tier (not timed).
fn audit(dir: &str) {
    extern "C" { fn dlsym(h: *mut std::ffi::c_void, n: *const std::os::raw::c_char) -> *mut std::ffi::c_void; }
    unsafe {
        let d = -2isize as *mut std::ffi::c_void;
        let r = dlsym(d, c"syncspy_reset".as_ptr());
        let p = dlsym(d, c"syncspy_print".as_ptr());
        assert!(!r.is_null() && !p.is_null(), "run with DYLD_INSERT_LIBRARIES=syncspy.dylib");
        let reset: extern "C" fn() = std::mem::transmute(r);
        let print: extern "C" fn(*const std::os::raw::c_char) = std::mem::transmute(p);
        let v = items(1, 1);
        for (tn, tier) in [("off", Tier::Off), ("normal", Tier::Normal), ("full", Tier::Full)] {
            for k in 0..4 {
                let mut e = engine(k, &format!("{dir}/audit-{tn}"), tier);
                reset();
                for i in 0..20u32 { e.write(&v, &[i]); }
                print(std::ffi::CString::new(format!("{tn} {} 20-commits", e.name())).unwrap().as_ptr());
                reset();
                e.durable();
                print(std::ffi::CString::new(format!("{tn} {} closing-sync", e.name())).unwrap().as_ptr());
            }
        }
    }
}

fn main() {
    let a: Vec<String> = std::env::args().collect();
    if a[1] == "audit" {
        let dir = std::env::var("CDB_BENCH_DIR").unwrap_or_else(|_| "cdbbench-data".into());
        std::fs::create_dir_all(&dir).unwrap();
        audit(&dir);
        let _ = std::fs::remove_dir_all(&dir);
        return;
    }
    let tier = match a[1].as_str() {
        "memory" => Tier::Memory,
        "off" => Tier::Off,
        "normal" => Tier::Normal,
        "full" => Tier::Full,
        x => panic!("tier {x}"),
    };
    let rounds: usize = a[2].parse().unwrap();
    let dir = std::env::var("CDB_BENCH_DIR").unwrap_or_else(|_| "cdbbench-data".into());
    std::fs::create_dir_all(&dir).unwrap();
    // LMDB has no in-memory mode; every other tier has all four
    let kinds: Vec<usize> = match std::env::var("CDB_ENGINES") {
        Ok(s) => s.split(',').map(|x| x.parse().unwrap()).collect(),
        Err(_) => if tier == Tier::Memory { vec![0, 1, 2] } else { vec![0, 1, 2, 3] },
    };
    {
        let s = Sqlite::open(&format!("{dir}/v"), if tier == Tier::Memory { Tier::Memory } else { tier });
        println!("# tier {} rounds {rounds} N {N} key 16B value 100B cache {} MiB checkpoint at {} bytes of log", a[1], CACHE >> 20, CKPT_BYTES);
        println!("# sqlite {} journal_mode={} synchronous={} fullfsync={} checkpoint_fullfsync={} wal_autocheckpoint={} cache_size={} compile_options: {}",
            sqlite_version(), s.pragma("PRAGMA journal_mode"), s.pragma("PRAGMA synchronous"), s.pragma("PRAGMA fullfsync"),
            s.pragma("PRAGMA checkpoint_fullfsync"), s.pragma("PRAGMA wal_autocheckpoint"), s.pragma("PRAGMA cache_size"), s.pragma("PRAGMA compile_options"));
        println!("# redb 5.0.0 durability {}", if tier == Tier::Full { "Immediate" } else { "None (Immediate at the closing sync)" });
        println!("# {} flags {}", lmdb_version(), if tier == Tier::Full { "none" } else { "MDB_NOSYNC (mdb_env_sync at the closing sync)" });
    }
    let seed = 0xC1E4E5;
    let v1 = items(seed, 1);
    let v2 = items(seed, 2);
    let seq: Vec<u32> = (0..N as u32).collect();
    let seekable = |r: &mut Rng, n: usize| r.below(N - n);

    for round in 0..rounds {
        let mut r = Rng(seed + 1000 * round as u64 + 7);
        let mut shuf = seq.clone();
        r.shuffle(&mut shuf);
        let reads: Vec<u32> = (0..N).map(|_| r.below(N) as u32).collect();
        let scans1k: Vec<usize> = (0..100).map(|_| seekable(&mut r, 1000)).collect();
        let scans10k: Vec<usize> = (0..20).map(|_| seekable(&mut r, 10000)).collect();
        // mixed: groups of ten, nine reads in a read transaction, one write in its own
        let groups = if tier == Tier::Full { 0 } else { 10_000 };
        let mix_r: Vec<u32> = (0..groups * 9).map(|_| r.below(N) as u32).collect();
        let mix_w: Vec<u32> = (0..groups).map(|_| r.below(N) as u32).collect();
        let single = match tier { Tier::Full => 300, _ => 20_000 };
        let one_w: Vec<u32> = (0..single).map(|_| r.below(N) as u32).collect();

        let order: Vec<usize> = (0..kinds.len()).map(|i| kinds[(i + round) % kinds.len()]).collect();
        let order = if round % 2 == 1 { order.into_iter().rev().collect::<Vec<_>>() } else { order };
        let tname = &a[1];
        let emit = |w: &str, e: &str, pos: usize, t: std::time::Duration, ops: usize| {
            println!("raw {tname} {round} {w} {e} {pos} {} {ops}", t.as_nanos());
        };
        let clean = |d: &str| {
            for f in std::fs::read_dir(d).unwrap() { let p = f.unwrap().path(); if p.is_file() { let _ = std::fs::remove_file(p); } }
        };

        // 1. sequential load, and what each engine stores
        for (pos, &k) in order.iter().enumerate() {
            clean(&dir);
            let mut e = engine(k, &format!("{dir}/seq"), tier);
            let t = Instant::now();
            for b in seq.chunks(1000) { e.write(&v1, b); }
            if tier != Tier::Off { e.durable(); }
            let t = t.elapsed();
            assert_eq!(e.count(), N as u64);
            assert_eq!(e.scan(&v1[0].0, N), expect_scan(&v1, 0, N), "{} sequential load", e.name());
            emit("seq-insert", e.name(), pos, t, N);
        }
        // 2. random load; the databases of this step serve the reads
        let mut dbs: Vec<Option<Box<dyn Engine>>> = (0..4).map(|_| None).collect();
        clean(&dir);
        for (pos, &k) in order.iter().enumerate() {
            let mut e = engine(k, &format!("{dir}/rnd"), tier);
            let t = Instant::now();
            for b in shuf.chunks(1000) { e.write(&v1, b); }
            if tier != Tier::Off { e.durable(); }
            let t = t.elapsed();
            assert_eq!(e.count(), N as u64);
            assert_eq!(e.scan(&v1[0].0, N), expect_scan(&v1, 0, N), "{} random load", e.name());
            emit("rand-insert", e.name(), pos, t, N);
            dbs[k] = Some(e);
        }
        // 3. point lookups, hot
        let want = expect_read(&v1, &reads);
        for (pos, &k) in order.iter().enumerate() {
            let e = dbs[k].as_mut().unwrap();
            assert_eq!(e.read(&v1, &reads), want, "{} lookups", e.name()); // warm, verified
            let t = Instant::now();
            let got = e.read(&v1, &reads);
            let t = t.elapsed();
            assert_eq!(got, want);
            emit("point-lookup", e.name(), pos, t, N);
        }
        // 4. range scans
        for (name, starts, n, rows) in [
            ("scan-1000", &scans1k, 1000usize, false),
            ("scan-10000", &scans10k, 10000, false),
            ("scan-1000-row", &scans1k, 1000, true),
            ("scan-10000-row", &scans10k, 10000, true),
        ] {
            let scan = |e: &mut Box<dyn Engine>, lo: &Key| if rows { e.scan_rows(lo, n) } else { e.scan(lo, n) };
            let want: Vec<(usize, u64)> = starts.iter().map(|&s| expect_scan(&v1, s, n)).collect();
            for (pos, &k) in order.iter().enumerate() {
                let e = dbs[k].as_mut().unwrap();
                for (s, w) in starts.iter().zip(&want) { assert_eq!(scan(e, &v1[*s].0), *w, "{} scan", e.name()); }
                let t = Instant::now();
                let mut acc = 0;
                for s in starts { acc ^= scan(e, &v1[*s].0).1; }
                let t = t.elapsed();
                assert_eq!(acc, want.iter().fold(0, |a, w| a ^ w.1));
                emit(name, e.name(), pos, t, starts.len() * n);
            }
        }
        // 5. mixed 90/10
        if groups > 0 {
            // what every group reads, given the writes before it
            let mut cur: Vec<bool> = vec![false; N];
            let mut want = vec![];
            for g in 0..groups {
                want.push(mix_r[g * 9..g * 9 + 9].iter().fold(0, |a, &i| digest(a, if cur[i as usize] { &v2[i as usize].1 } else { &v1[i as usize].1 })));
                cur[mix_w[g] as usize] = true;
            }
            let want = want.iter().fold(0u64, |a, w| a.rotate_left(1) ^ w);
            for (pos, &k) in order.iter().enumerate() {
                let e = dbs[k].as_mut().unwrap();
                let mut acc = 0u64;
                let t = Instant::now();
                for g in 0..groups {
                    let w = e.read(&v1, &mix_r[g * 9..g * 9 + 9]);
                    acc = acc.rotate_left(1) ^ w;
                    e.write(&v2, &mix_w[g..g + 1]);
                }
                if tier == Tier::Normal { e.durable(); }
                let t = t.elapsed();
                assert_eq!(acc, want, "{} mixed", e.name());
                assert_eq!(e.count(), N as u64);
                emit("mixed-90-10", e.name(), pos, t, groups * 10);
            }
        }
        // 6. one-record transactions, each committed at the tier's durability
        for (pos, &k) in order.iter().enumerate() {
            let e = dbs[k].as_mut().unwrap();
            e.durable();
            let t = Instant::now();
            for i in &one_w { e.write(&v2, std::slice::from_ref(i)); }
            let t = t.elapsed();
            let got = e.read(&v1, &one_w);
            assert_eq!(got, expect_read(&v2, &one_w), "{} commits", e.name());
            emit("commit-latency", e.name(), pos, t, one_w.len());
        }
        drop(dbs);
        clean(&dir);
    }
    let _ = std::fs::remove_dir_all(&dir);
}
