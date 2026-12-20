//! BoringTun 0.7.1 (Cloudflare) behind a C API, for tests/c/interop.c and bench/c/bench.c.
//! Its public `Tunn` and `RateLimiter` API throughout; the replay validator (private there)
//! is the verbatim text build.rs copies from the fetched crate.
use boringtun::noise::rate_limiter::RateLimiter;
use boringtun::noise::{Packet, Tunn, TunnResult};
use boringtun::x25519::{PublicKey, StaticSecret};
use std::net::{IpAddr, Ipv4Addr};
use std::slice::{from_raw_parts as sl, from_raw_parts_mut as slm};
use std::sync::Arc;

mod validator {
    use boringtun::noise::errors::WireGuardError;
    include!(concat!(env!("OUT_DIR"), "/validator.rs"));
    pub struct V(ReceivingKeyCounterValidator);
    impl V {
        pub fn new() -> V { V(Default::default()) }
        #[inline(always)]
        pub fn accept(&mut self, c: u64) -> bool { self.0.mark_did_receive(c).is_ok() }
        #[inline(always)]
        pub fn fresh(&self, c: u64) -> bool { self.0.will_accept(c).is_ok() }
    }
}

unsafe fn a32(p: *const u8) -> [u8; 32] { sl(p, 32).try_into().unwrap() }
const ADDR: IpAddr = IpAddr::V4(Ipv4Addr::new(192, 0, 2, 7));

pub struct Bt { t: Tunn }

#[no_mangle]
pub unsafe extern "C" fn bt_public(out: *mut u8, sk: *const u8) {
    slm(out, 32).copy_from_slice(PublicKey::from(&StaticSecret::from(a32(sk))).as_bytes());
}

/// limit: handshake messages before the limiter reports load (u64::MAX: never, 0: always)
#[no_mangle]
pub unsafe extern "C" fn bt_new(sk: *const u8, peer: *const u8, psk: *const u8, index: u32, limit: u64) -> *mut Bt {
    let s = StaticSecret::from(a32(sk));
    let rl = Arc::new(RateLimiter::new(&PublicKey::from(&s), limit));
    let psk = if psk.is_null() { None } else { Some(a32(psk)) };
    Box::into_raw(Box::new(Bt { t: Tunn::new(s, PublicKey::from(a32(peer)), psk, None, index, Some(rl)) }))
}

#[no_mangle]
pub unsafe extern "C" fn bt_free(b: *mut Bt) { drop(Box::from_raw(b)) }

/// kind: 0 done, 1 to the network, 4 IPv4 to the tunnel, 6 IPv6; -1 an error. len in *n.
unsafe fn give(r: TunnResult, out: *mut u8, n: *mut u64) -> i32 {
    let (k, b): (i32, &[u8]) = match r {
        TunnResult::Done => (0, &[]),
        TunnResult::Err(_) => (-1, &[]),
        TunnResult::WriteToNetwork(b) => (1, b),
        TunnResult::WriteToTunnelV4(b, _) => (4, b),
        TunnResult::WriteToTunnelV6(b, _) => (6, b),
    };
    debug_assert!(b.is_empty() || b.as_ptr() == out as *const u8);
    *n = b.len() as u64;
    k
}

#[no_mangle]
pub unsafe extern "C" fn bt_initiate(b: *mut Bt, out: *mut u8, cap: u64, n: *mut u64) -> i32 {
    let r = (*b).t.format_handshake_initiation(slm(out, cap as usize), true);
    give(r, out, n)
}

#[no_mangle]
pub unsafe extern "C" fn bt_encap(b: *mut Bt, src: *const u8, len: u64, out: *mut u8, cap: u64, n: *mut u64) -> i32 {
    let r = (*b).t.encapsulate(sl(src, len as usize), slm(out, cap as usize));
    give(r, out, n)
}

#[no_mangle]
pub unsafe extern "C" fn bt_decap(b: *mut Bt, pkt: *const u8, len: u64, out: *mut u8, cap: u64, n: *mut u64) -> i32 {
    let r = (*b).t.decapsulate(Some(ADDR), sl(pkt, len as usize), slm(out, cap as usize));
    give(r, out, n)
}

// ---- replay (the verbatim validator) ----

#[no_mangle]
pub unsafe extern "C" fn bt_replay_verdicts(c: *const u64, n: u64, out: *mut u8) {
    let mut v = validator::V::new();
    for (i, &x) in sl(c, n as usize).iter().enumerate() { *out.add(i) = v.accept(x) as u8; }
}

#[no_mangle]
pub unsafe extern "C" fn bt_replay_fresh_then_accept(c: *const u64, n: u64, out: *mut u8) {
    let mut v = validator::V::new();
    for (i, &x) in sl(c, n as usize).iter().enumerate() {
        let f = v.fresh(x);
        let a = v.accept(x);
        *out.add(i) = (f as u8) | ((a as u8) << 1);
    }
}

#[no_mangle]
pub unsafe extern "C" fn bt_bench_replay(c: *const u64, n: u64, reps: u64) -> u64 {
    let cs = sl(c, n as usize);
    let mut acc = 0u64;
    for _ in 0..reps {
        let mut v = validator::V::new();
        for &x in cs { acc += v.accept(std::hint::black_box(x)) as u64; }
        std::hint::black_box(&v);
    }
    acc
}

// ---- benchmark loops (every iteration checks its result) ----

struct Pair { a: Tunn, b: Tunn, lim_b: Arc<RateLimiter> }
fn pair(limit_b: u64) -> Pair {
    let mut k = [0u8; 64];
    getrandom::getrandom(&mut k).unwrap();
    let sa = StaticSecret::from(<[u8; 32]>::try_from(&k[..32]).unwrap());
    let sb = StaticSecret::from(<[u8; 32]>::try_from(&k[32..]).unwrap());
    let (pa, pb) = (PublicKey::from(&sa), PublicKey::from(&sb));
    let la = Arc::new(RateLimiter::new(&pa, u64::MAX));
    let lb = Arc::new(RateLimiter::new(&pb, limit_b));
    Pair { a: Tunn::new(sa, pb, None, None, 1, Some(la)), b: Tunn::new(sb, pa, None, None, 2, Some(lb.clone())), lim_b: lb }
}

fn net<'a>(r: TunnResult<'a>, len: usize) -> &'a mut [u8] {
    match r {
        TunnResult::WriteToNetwork(p) => { assert_eq!(p.len(), len); p }
        x => panic!("boringtun: unexpected {:?}", x),
    }
}

fn handshake(p: &mut Pair, d: &mut [Vec<u8>; 4]) {
    let [d0, d1, d2, d3] = d;
    let i = net(p.a.format_handshake_initiation(d0, true), 148);
    let r = net(p.b.decapsulate(Some(ADDR), i, d1), 92);
    let k = net(p.a.decapsulate(Some(ADDR), r, d2), 32);
    match p.b.decapsulate(Some(ADDR), k, d3) { TunnResult::Done => {} x => panic!("keepalive: {:?}", x) }
}

fn bufs() -> [Vec<u8>; 4] { [vec![0; 2048], vec![0; 2048], vec![0; 2048], vec![0; 2048]] }

/// stage 0: the whole handshake (initiator create, responder consume + create, initiator
/// consume + its keepalive); 1: initiator create; 2: responder consume + create; 3: initiator
/// consume + keepalive. Nanoseconds for n handshakes (the stage's share of each).
#[no_mangle]
pub extern "C" fn bt_bench_handshake(n: u64, stage: u32) -> u64 {
    let mut p = pair(u64::MAX);
    let mut d = bufs();
    let mut ns = 0u128;
    for _ in 0..n {
        let [d0, d1, d2, d3] = &mut d;
        let t0 = std::time::Instant::now();
        let i = net(p.a.format_handshake_initiation(d0, true), 148);
        let t1 = std::time::Instant::now();
        let r = net(p.b.decapsulate(Some(ADDR), i, d1), 92);
        let t2 = std::time::Instant::now();
        let k = net(p.a.decapsulate(Some(ADDR), r, d2), 32);
        let t3 = std::time::Instant::now();
        ns += match stage { 0 => t3 - t0, 1 => t1 - t0, 2 => t2 - t1, _ => t3 - t2 }.as_nanos();
        match p.b.decapsulate(Some(ADDR), k, d3) { TunnResult::Done => {} x => panic!("keepalive: {:?}", x) }
    }
    ns as u64
}

/// An IPv4 packet of n bytes (n >= 20) with a fixed body, the workload of every side.
fn ip_packet(n: usize) -> Vec<u8> {
    let mut p: Vec<u8> = (0..n).map(|i| (i * 7 + 3) as u8).collect();
    p[0] = 0x45; p[2] = (n >> 8) as u8; p[3] = n as u8;
    p[12..16].copy_from_slice(&[10, 0, 0, 1]); p[16..20].copy_from_slice(&[10, 0, 0, 2]);
    p
}

/// what 0: encap; 1: decap; 2: encap then decap of each packet. Nanoseconds for n packets.
#[no_mangle]
pub extern "C" fn bt_bench_transport(size: u64, n: u64, what: u32) -> u64 {
    let mut p = pair(u64::MAX);
    let mut d = bufs();
    handshake(&mut p, &mut d);
    let size = size as usize;
    let pt = ip_packet(size);
    let mut out = vec![0u8; size + 64];
    let mut dst = vec![0u8; size + 64];
    // correctness before timing
    let pk = net(p.a.encapsulate(&pt, &mut out), size + 32);
    match p.b.decapsulate(Some(ADDR), pk, &mut dst) { TunnResult::WriteToTunnelV4(x, _) => assert_eq!(&x[..], &pt[..]), x => panic!("{:?}", x) }
    match what {
        0 => {
            let t = std::time::Instant::now();
            for _ in 0..n { let x = net(p.a.encapsulate(std::hint::black_box(&pt), &mut out), size + 32); std::hint::black_box(x); }
            t.elapsed().as_nanos() as u64
        }
        1 => {
            let batch = 64usize.min(n as usize).max(1);
            let mut store = vec![vec![0u8; size + 64]; batch];
            let (mut done, mut ns) = (0u64, 0u64);
            while done < n {
                for s in store.iter_mut() { net(p.a.encapsulate(&pt, s), size + 32); }
                let t = std::time::Instant::now();
                for s in store.iter() {
                    match p.b.decapsulate(Some(ADDR), &s[..size + 32], &mut dst) { TunnResult::WriteToTunnelV4(x, _) => assert_eq!(x.len(), size), x => panic!("{:?}", x) }
                }
                ns += t.elapsed().as_nanos() as u64;
                assert_eq!(&dst[..size], &pt[..]);
                done += batch as u64;
            }
            (ns as f64 * n as f64 / done as f64) as u64
        }
        _ => {
            let t = std::time::Instant::now();
            for _ in 0..n {
                let x = net(p.a.encapsulate(std::hint::black_box(&pt), &mut out), size + 32);
                match p.b.decapsulate(Some(ADDR), x, &mut dst) { TunnResult::WriteToTunnelV4(x, _) => assert_eq!(x.len(), size), x => panic!("{:?}", x) }
            }
            t.elapsed().as_nanos() as u64
        }
    }
}

/// what 0: mac1 checked (RateLimiter::verify_packet, no load); 1: under load, mac1 right, no
/// mac2: a cookie reply is made; 2: under load, mac1 and mac2 right; 3: a cookie reply
/// consumed (Tunn::decapsulate); 4: keyed BLAKE2s-128 of 116 bytes (a mac1 made: the body of
/// its private b2s_keyed_mac_16). Nanoseconds for n operations.
#[no_mangle]
pub extern "C" fn bt_bench_mac(n: u64, what: u32) -> u64 {
    let mut d = bufs();
    let mut out = vec![0u8; 2048];
    let mut p = pair(if what == 0 { u64::MAX } else { 0 });
    let init = net(p.a.format_handshake_initiation(&mut d[0], true), 148).to_vec();
    let mut ck = vec![0u8; 64];
    match what {
        0 => {
            let t = std::time::Instant::now();
            for _ in 0..n { match p.lim_b.verify_packet(Some(ADDR), std::hint::black_box(&init), &mut out) { Ok(Packet::HandshakeInit(_)) => {} _ => panic!("mac1") } }
            t.elapsed().as_nanos() as u64
        }
        1 => {
            let t = std::time::Instant::now();
            for _ in 0..n { match p.lim_b.verify_packet(Some(ADDR), std::hint::black_box(&init), &mut out) { Err(TunnResult::WriteToNetwork(c)) => assert_eq!(c.len(), 64), _ => panic!("cookie") } }
            t.elapsed().as_nanos() as u64
        }
        2 | 3 => {
            match p.lim_b.verify_packet(Some(ADDR), &init, &mut out) { Err(TunnResult::WriteToNetwork(c)) => ck.copy_from_slice(c), _ => panic!("cookie") }
            match p.a.decapsulate(Some(ADDR), &ck, &mut d[1]) { TunnResult::Done => {} x => panic!("{:?}", x) }
            if what == 3 {
                let t = std::time::Instant::now();
                for _ in 0..n { match p.a.decapsulate(Some(ADDR), std::hint::black_box(&ck), &mut d[1]) { TunnResult::Done => {} x => panic!("{:?}", x) } }
                return t.elapsed().as_nanos() as u64;
            }
            let init2 = net(p.a.format_handshake_initiation(&mut d[2], true), 148).to_vec();
            let t = std::time::Instant::now();
            for _ in 0..n { match p.lim_b.verify_packet(Some(ADDR), std::hint::black_box(&init2), &mut out) { Ok(Packet::HandshakeInit(_)) => {} _ => panic!("mac2") } }
            t.elapsed().as_nanos() as u64
        }
        _ => {
            use blake2::digest::{FixedOutput, KeyInit, Update};
            let key = [9u8; 32];
            let t = std::time::Instant::now();
            for _ in 0..n {
                let mut h: blake2::Blake2sMac<blake2::digest::consts::U16> = blake2::Blake2sMac::new_from_slice(std::hint::black_box(&key)).unwrap();
                Update::update(&mut h, std::hint::black_box(&init[..116]));
                let m: [u8; 16] = h.finalize_fixed().into();
                std::hint::black_box(m);
            }
            t.elapsed().as_nanos() as u64
        }
    }
}
