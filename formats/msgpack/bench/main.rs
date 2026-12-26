//! Equal work, both sides into caller memory or nothing at all:
//!   encode    put_* loop           | rmp::encode into the same preallocated buffer
//!   decode    next loop            | rmp::decode marker and typed reads
//!   skip      skip                 | rmp_serde deserialize IgnoredAny
//!   validate  validate             | rmp_serde deserialize IgnoredAny
//!   typed     get_* by a schema    | rmp::decode typed reads by the same schema
//! Every result is checked against the other side before timing. `msgpack-bench --dump DIR`
//! writes the messages for peers.py and peers.mjs.
use rmp::decode::{read_marker, RmpRead};
use rmp::encode;
use rmp::Marker;
use serde::de::IgnoredAny;
use std::hint::black_box;
use std::time::Instant;

extern "C" {
    fn clever_msgpack_put_nil(o: *mut u8, n: u64, off: u64) -> u64;
    fn clever_msgpack_put_bool(o: *mut u8, n: u64, off: u64, v: u8) -> u64;
    fn clever_msgpack_put_uint(o: *mut u8, n: u64, off: u64, v: u64) -> u64;
    fn clever_msgpack_put_int(o: *mut u8, n: u64, off: u64, v: i64) -> u64;
    fn clever_msgpack_put_f32(o: *mut u8, n: u64, off: u64, v: u32) -> u64;
    fn clever_msgpack_put_f64(o: *mut u8, n: u64, off: u64, v: u64) -> u64;
    fn clever_msgpack_put_str(o: *mut u8, n: u64, off: u64, s: *const u8, len: u64) -> u64;
    fn clever_msgpack_put_bin(o: *mut u8, n: u64, off: u64, s: *const u8, len: u64) -> u64;
    fn clever_msgpack_put_array(o: *mut u8, n: u64, off: u64, c: u64) -> u64;
    fn clever_msgpack_put_map(o: *mut u8, n: u64, off: u64, c: u64) -> u64;
    fn clever_msgpack_next(s: *const u8, n: u64, pos: u64, tok: *mut u64, t: u64) -> u64;
    fn clever_msgpack_skip(s: *const u8, n: u64, pos: u64, depth: u64) -> u64;
    fn clever_msgpack_get_bool(s: *const u8, n: u64, pos: u64, out: *mut u64, t: u64) -> u64;
    fn clever_msgpack_get_uint(s: *const u8, n: u64, pos: u64, out: *mut u64, t: u64) -> u64;
    fn clever_msgpack_get_f64(s: *const u8, n: u64, pos: u64, out: *mut u64, t: u64) -> u64;
    fn clever_msgpack_get_str(s: *const u8, n: u64, pos: u64, out: *mut u64, t: u64) -> u64;
    fn clever_msgpack_get_bin(s: *const u8, n: u64, pos: u64, out: *mut u64, t: u64) -> u64;
    fn clever_msgpack_get_array(s: *const u8, n: u64, pos: u64, out: *mut u64, t: u64) -> u64;
    fn clever_msgpack_get_map(s: *const u8, n: u64, pos: u64, out: *mut u64, t: u64) -> u64;
    fn clever_msgpack_validate(s: *const u8, n: u64, pos: u64, depth: u64, count: u64, flags: u64) -> u64;
}

enum Op { Nil, Bool(bool), U(u64), I(i64), F32(u32), F64(u64), Str(Vec<u8>), Bin(Vec<u8>), Arr(u32), Map(u32) }

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
    fn below(&mut self, n: u64) -> u64 { self.next() % n }
    fn text(&mut self, len: usize, multibyte: bool) -> Vec<u8> {
        let mut s = String::new();
        while s.len() < len {
            if multibyte && self.below(8) == 0 && s.len() + 4 <= len {
                s.push(['é', '€', '中', '😀'][self.below(4) as usize]);
            } else {
                s.push((b'a' + self.below(26) as u8) as char);
            }
        }
        s.into_bytes()
    }
}

/// One message per element of the result; each message is one value.
fn workload(name: &str) -> Vec<Vec<Op>> {
    let r = &mut Rng(0x9E37_79B9_7F4A_7C15);
    let list = |n: u32, f: &mut dyn FnMut() -> Op| {
        let mut v = vec![Op::Arr(n)];
        v.extend((0..n).map(|_| f()));
        vec![v]
    };
    match name {
        "small scalars" => list(4096, &mut || match r.below(4) {
            0 => Op::Nil,
            1 => Op::Bool(r.below(2) == 1),
            2 => Op::U(r.below(128)),
            _ => Op::I(-1 - r.below(32) as i64),
        }),
        "integers" => list(4096, &mut || {
            let v = r.next() >> r.below(64);
            if r.below(2) == 0 { Op::U(v) } else { Op::I((v >> 1) as i64 * -1) }
        }),
        "floats" => list(4096, &mut || if r.below(4) == 0 { Op::F32(r.next() as u32) } else { Op::F64(r.next()) }),
        "short strings" => list(4096, &mut || { let n = r.below(32) as usize; Op::Str(r.text(n, true)) }),
        "large strings (ascii)" => list(8, &mut || Op::Str(r.text(65536, false))),
        "large strings (mixed)" => list(8, &mut || Op::Str(r.text(65536, true))),
        "large binary" => list(8, &mut || Op::Bin((0..65536).map(|_| r.next() as u8).collect())),
        "wide array" => list(70000, &mut || Op::U(r.below(65536))),
        "nested maps" => {
            fn node(r: &mut Rng, depth: u32, v: &mut Vec<Op>) {
                v.push(Op::Map(3));
                for i in 0..3 {
                    v.push(Op::Str(r.text(6, false)));
                    if i == 0 && depth < 24 { node(r, depth + 1, v) } else { v.push(Op::U(r.below(1000))) }
                }
            }
            let mut v = vec![Op::Arr(32)];
            (0..32).for_each(|_| node(r, 1, &mut v));
            vec![v]
        }
        "API payload" | "batch of messages" => {
            let record = |r: &mut Rng, v: &mut Vec<Op>| {
                let key = |k: &str| Op::Str(k.as_bytes().to_vec());
                v.extend([Op::Map(6), key("id"), Op::U(r.below(1 << 40)), key("name")]);
                let n = 5 + r.below(20) as usize;
                v.extend([Op::Str(r.text(n, true)), key("email"), Op::Str(r.text(n + 12, false))]);
                v.extend([key("active"), Op::Bool(r.below(2) == 1), key("score"), Op::F64((r.below(1000) as f64 / 7.0).to_bits())]);
                v.extend([key("tags"), Op::Arr(3)]);
                (0..3).for_each(|_| v.push(Op::Str(r.text(4, false))));
            };
            if name == "API payload" {
                let mut v = vec![Op::Arr(100)];
                (0..100).for_each(|_| record(r, &mut v));
                vec![v]
            } else {
                (0..1000).map(|_| { let mut v = Vec::new(); record(r, &mut v); v }).collect()
            }
        }
        _ => unreachable!(),
    }
}

const NAMES: [&str; 11] = ["small scalars", "integers", "floats", "short strings", "large strings (ascii)",
    "large strings (mixed)", "large binary", "wide array", "nested maps", "API payload", "batch of messages"];

fn ours_encode(ops: &[Op], out: &mut [u8]) -> usize {
    let (o, n) = (out.as_mut_ptr(), out.len() as u64);
    let mut at = 0u64;
    for op in ops {
        // SAFETY: `o` is valid for `n` bytes and overlaps no payload.
        let w = unsafe {
            match op {
                Op::Nil => clever_msgpack_put_nil(o, n, at),
                Op::Bool(v) => clever_msgpack_put_bool(o, n, at, *v as u8),
                Op::U(v) => clever_msgpack_put_uint(o, n, at, *v),
                Op::I(v) => clever_msgpack_put_int(o, n, at, *v),
                Op::F32(v) => clever_msgpack_put_f32(o, n, at, *v),
                Op::F64(v) => clever_msgpack_put_f64(o, n, at, *v),
                Op::Str(s) => clever_msgpack_put_str(o, n, at, s.as_ptr(), s.len() as u64),
                Op::Bin(s) => clever_msgpack_put_bin(o, n, at, s.as_ptr(), s.len() as u64),
                Op::Arr(c) => clever_msgpack_put_array(o, n, at, *c as u64),
                Op::Map(c) => clever_msgpack_put_map(o, n, at, *c as u64),
            }
        };
        assert!(w < 1 << 63);
        at += w;
    }
    at as usize
}

fn rmp_encode(ops: &[Op], out: &mut [u8]) -> usize {
    let cap = out.len();
    let mut w: &mut [u8] = out;
    for op in ops {
        match op {
            Op::Nil => encode::write_nil(&mut w).unwrap(),
            Op::Bool(v) => encode::write_bool(&mut w, *v).unwrap(),
            Op::U(v) => { encode::write_uint(&mut w, *v).unwrap(); }
            Op::I(v) => { encode::write_sint(&mut w, *v).unwrap(); }
            Op::F32(v) => encode::write_f32(&mut w, f32::from_bits(*v)).unwrap(),
            Op::F64(v) => encode::write_f64(&mut w, f64::from_bits(*v)).unwrap(),
            // the same check put_str makes: the input is bytes
            Op::Str(s) => encode::write_str(&mut w, std::str::from_utf8(s).unwrap()).unwrap(),
            Op::Bin(s) => encode::write_bin(&mut w, s).unwrap(),
            Op::Arr(c) => { encode::write_array_len(&mut w, *c).unwrap(); }
            Op::Map(c) => { encode::write_map_len(&mut w, *c).unwrap(); }
        }
    }
    cap - w.len()
}

#[inline]
fn fold(h: u64, kind: u64, value: u64, off: u64) -> u64 {
    h.rotate_left(5).wrapping_add(kind ^ value.rotate_left(8) ^ (off << 1))
}

fn ours_decode(src: &[u8]) -> u64 {
    let (mut h, mut p, mut tok) = (0u64, 0u64, [0u64; 4]);
    while p < src.len() as u64 {
        // SAFETY: src and tok are valid for the lengths given.
        p = unsafe { clever_msgpack_next(src.as_ptr(), src.len() as u64, p, tok.as_mut_ptr(), 4) };
        assert!(p < 1 << 63);
        h = fold(h, tok[0], tok[1], tok[2]);
    }
    h
}

fn rmp_decode(src: &[u8]) -> u64 {
    let mut h = 0u64;
    let mut r: &[u8] = src;
    while !r.is_empty() {
        let m = read_marker(&mut r).map_err(|_| ()).unwrap();
        let int = |v: i64| (if v < 0 { 4 } else { 3 }, v as u64);
        let span = |r: &mut &[u8], kind: u64, n: usize, ext: bool| {
            if ext { r.read_data_i8().unwrap(); }
            let off = (src.len() - r.len()) as u64;
            *r = &r[n..];
            (kind, n as u64, off)
        };
        let (kind, value, off) = match m {
            Marker::Null => (1, 0, 0),
            Marker::False => (2, 0, 0),
            Marker::True => (2, 1, 0),
            Marker::FixPos(v) => (3, v as u64, 0),
            Marker::FixNeg(v) => (4, v as i64 as u64, 0),
            Marker::U8 => (3, r.read_data_u8().unwrap() as u64, 0),
            Marker::U16 => (3, r.read_data_u16().unwrap() as u64, 0),
            Marker::U32 => (3, r.read_data_u32().unwrap() as u64, 0),
            Marker::U64 => (3, r.read_data_u64().unwrap(), 0),
            Marker::I8 => { let (k, v) = int(r.read_data_i8().unwrap() as i64); (k, v, 0) }
            Marker::I16 => { let (k, v) = int(r.read_data_i16().unwrap() as i64); (k, v, 0) }
            Marker::I32 => { let (k, v) = int(r.read_data_i32().unwrap() as i64); (k, v, 0) }
            Marker::I64 => { let (k, v) = int(r.read_data_i64().unwrap()); (k, v, 0) }
            Marker::F32 => (5, r.read_data_f32().unwrap().to_bits() as u64, 0),
            Marker::F64 => (6, r.read_data_f64().unwrap().to_bits(), 0),
            Marker::FixStr(n) => span(&mut r, 7, n as usize, false),
            Marker::Str8 => { let n = r.read_data_u8().unwrap() as usize; span(&mut r, 7, n, false) }
            Marker::Str16 => { let n = r.read_data_u16().unwrap() as usize; span(&mut r, 7, n, false) }
            Marker::Str32 => { let n = r.read_data_u32().unwrap() as usize; span(&mut r, 7, n, false) }
            Marker::Bin8 => { let n = r.read_data_u8().unwrap() as usize; span(&mut r, 8, n, false) }
            Marker::Bin16 => { let n = r.read_data_u16().unwrap() as usize; span(&mut r, 8, n, false) }
            Marker::Bin32 => { let n = r.read_data_u32().unwrap() as usize; span(&mut r, 8, n, false) }
            Marker::FixArray(n) => (9, n as u64, 0),
            Marker::Array16 => (9, r.read_data_u16().unwrap() as u64, 0),
            Marker::Array32 => (9, r.read_data_u32().unwrap() as u64, 0),
            Marker::FixMap(n) => (10, n as u64, 0),
            Marker::Map16 => (10, r.read_data_u16().unwrap() as u64, 0),
            Marker::Map32 => (10, r.read_data_u32().unwrap() as u64, 0),
            _ => unreachable!("no workload writes an extension"),
        };
        h = fold(h, kind, value, off);
    }
    h
}

// Schema-aware decoding: the reader knows each item's type, here from the ops that wrote it.
// Another API path than `next`. Str is checked to be UTF-8 on both sides.
#[derive(Clone, Copy)]
enum Ty { Bool, U, F64, Str, Bin, Arr, Map }

/// None for a workload whose types a schema does not fix (nil, signed or f32 mixed in).
fn schema(msgs: &[Vec<Op>]) -> Option<Vec<Ty>> {
    msgs.iter().flatten().map(|op| match op {
        Op::Bool(_) => Some(Ty::Bool),
        Op::U(_) => Some(Ty::U),
        Op::F64(_) => Some(Ty::F64),
        Op::Str(_) => Some(Ty::Str),
        Op::Bin(_) => Some(Ty::Bin),
        Op::Arr(_) => Some(Ty::Arr),
        Op::Map(_) => Some(Ty::Map),
        Op::Nil | Op::I(_) | Op::F32(_) => None,
    }).collect()
}

fn ours_typed(src: &[u8], tys: &[Ty]) -> u64 {
    let (mut h, mut p, mut out) = (0u64, 0u64, [0u64; 2]);
    let (s, n, o) = (src.as_ptr(), src.len() as u64, out.as_mut_ptr());
    for ty in tys {
        // SAFETY: s is valid for n bytes, o for 2 words.
        let (kind, get): (u64, unsafe extern "C" fn(*const u8, u64, u64, *mut u64, u64) -> u64) = match ty {
            Ty::Bool => (2, clever_msgpack_get_bool),
            Ty::U => (3, clever_msgpack_get_uint),
            Ty::F64 => (6, clever_msgpack_get_f64),
            Ty::Str => (7, clever_msgpack_get_str),
            Ty::Bin => (8, clever_msgpack_get_bin),
            Ty::Arr => (9, clever_msgpack_get_array),
            Ty::Map => (10, clever_msgpack_get_map),
        };
        p = unsafe { get(s, n, p, o, 2) };
        assert!(p < 1 << 63);
        // SAFETY: the two words are initialized.
        let (a, b) = unsafe { (o.read(), o.add(1).read()) };
        h = if kind == 7 || kind == 8 { fold(h, kind, b, a) } else { fold(h, kind, a, 0) };
    }
    assert_eq!(p, n);
    h
}

/// The next `len` bytes of r and their offset in src.
fn span<'a>(src: &[u8], r: &mut &'a [u8], len: u32) -> (&'a [u8], u64) {
    let off = (src.len() - r.len()) as u64;
    let (body, rest) = r.split_at(len as usize);
    *r = rest;
    (body, off)
}

fn rmp_typed(src: &[u8], tys: &[Ty]) -> u64 {
    use rmp::decode as d;
    let mut h = 0u64;
    let mut r: &[u8] = src;
    for ty in tys {
        h = match ty {
            Ty::Bool => fold(h, 2, d::read_bool(&mut r).unwrap() as u64, 0),
            Ty::U => fold(h, 3, d::read_int::<u64, _>(&mut r).unwrap(), 0),
            Ty::F64 => fold(h, 6, d::read_f64(&mut r).unwrap().to_bits(), 0),
            Ty::Str => {
                let n = d::read_str_len(&mut r).unwrap();
                let (body, off) = span(src, &mut r, n);
                std::str::from_utf8(body).unwrap();
                fold(h, 7, n as u64, off)
            }
            Ty::Bin => {
                let n = d::read_bin_len(&mut r).unwrap();
                fold(h, 8, n as u64, span(src, &mut r, n).1)
            }
            Ty::Arr => fold(h, 9, d::read_array_len(&mut r).unwrap() as u64, 0),
            Ty::Map => fold(h, 10, d::read_map_len(&mut r).unwrap() as u64, 0),
        };
    }
    assert!(r.is_empty());
    h
}

// One call per message on both sides.
fn ours_skip(msgs: &[&[u8]]) -> u64 {
    // SAFETY: m is valid for its length.
    msgs.iter().map(|m| unsafe { clever_msgpack_skip(m.as_ptr(), m.len() as u64, 0, 64) }).sum()
}
fn ours_validate(msgs: &[&[u8]]) -> u64 {
    // SAFETY: m is valid for its length.
    msgs.iter().map(|m| unsafe { clever_msgpack_validate(m.as_ptr(), m.len() as u64, 0, 64, u32::MAX as u64, 1) }).sum()
}
fn rmp_walk(msgs: &[&[u8]]) -> u64 {
    msgs.iter().map(|m| {
        rmp_serde::from_slice::<IgnoredAny>(m).unwrap();
        m.len() as u64
    }).sum()
}

/// ns for one call of f, over at least 30 ms.
fn time(f: &mut dyn FnMut() -> u64) -> f64 {
    let mut n = 1u32;
    loop {
        let t = Instant::now();
        for _ in 0..n {
            black_box(f());
        }
        let e = t.elapsed().as_secs_f64();
        if e >= 0.03 {
            return e * 1e9 / n as f64;
        }
        n *= 2;
    }
}

const REPS: usize = 7;

/// The two sides alternate, so drift in the machine's speed reaches both.
fn row(op: &str, name: &str, items: usize, bytes: usize, a: &mut dyn FnMut() -> u64, b: &mut dyn FnMut() -> u64) {
    let (mut x, mut y) = ([0f64; REPS], [0f64; REPS]);
    for i in 0..REPS {
        x[i] = time(a);
        y[i] = time(b);
    }
    x.sort_by(f64::total_cmp);
    y.sort_by(f64::total_cmp);
    let show = |v: &[f64; REPS]| format!("{:.2} ({:.2}-{:.2})", v[REPS / 2] / items as f64, v[0] / items as f64, v[REPS - 1] / items as f64);
    println!("| {op} | {name} | {items} | {bytes} | {} | {} | {:.2} |", show(&x), show(&y), x[REPS / 2] / y[REPS / 2]);
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let only = args.first().filter(|a| *a != "--dump").cloned();
    if args.first().is_none_or(|a| a != "--dump") {
        println!("| operation | workload | items | bytes | ours ns/item (range) | rmp ns/item (range) | ours/rmp |\n|---|---|---|---|---|---|---|");
    }
    for name in NAMES {
        let msgs = workload(name);
        let items: usize = msgs.iter().map(Vec::len).sum();
        let mut out = vec![0u8; 1 << 20];
        let mut other = vec![0u8; 1 << 20];
        let mut src = Vec::new();
        let mut ends = vec![0];
        for m in &msgs {
            let n = ours_encode(m, &mut out);
            assert_eq!(n, rmp_encode(m, &mut other), "{name}: sizes");
            assert!(out[..n] == other[..n], "{name}: bytes");
            src.extend_from_slice(&out[..n]);
            ends.push(src.len());
        }
        if args.first().is_some_and(|a| a == "--dump") {
            let file = format!("{}/{}.msgpack", args[1], name.replace(' ', "_").replace(['(', ')'], ""));
            std::fs::write(file, &src).unwrap();
            continue;
        }
        assert_eq!(ours_decode(&src), rmp_decode(&src), "{name}: decode");
        let parts: Vec<&[u8]> = ends.windows(2).map(|w| &src[w[0]..w[1]]).collect();
        let all = src.len() as u64;
        assert_eq!((ours_skip(&parts), ours_validate(&parts), rmp_walk(&parts)), (all, all, all), "{name}: walk");
        let tys = schema(&msgs);
        if let Some(t) = &tys {
            assert_eq!((ours_typed(&src, t), rmp_typed(&src, t)), (ours_decode(&src), ours_decode(&src)), "{name}: typed");
        }
        if only.as_ref().is_some_and(|o| !name.contains(o.as_str())) {
            continue;
        }
        let (b, src) = (src.len(), &src[..]);
        row("encode", name, items, b,
            &mut || black_box(&msgs).iter().map(|m| ours_encode(m, &mut out) as u64).sum(),
            &mut || black_box(&msgs).iter().map(|m| rmp_encode(m, &mut other) as u64).sum());
        row("decode", name, items, b, &mut || ours_decode(black_box(src)), &mut || rmp_decode(black_box(src)));
        if let Some(t) = &tys {
            row("typed", name, items, b, &mut || ours_typed(black_box(src), t), &mut || rmp_typed(black_box(src), t));
        }
        row("skip", name, items, b, &mut || ours_skip(black_box(&parts)), &mut || rmp_walk(black_box(&parts)));
        row("validate", name, items, b, &mut || ours_validate(black_box(&parts)), &mut || rmp_walk(black_box(&parts)));
    }
    if args.is_empty() || only.as_deref() == Some("malformed") {
        malformed();
    }
}

/// Rejecting bad input: the API payload cut at 200 places, and with 0xc1 put at 200 value starts.
fn malformed() {
    let mut buf = vec![0u8; 1 << 16];
    let ops = &workload("API payload")[0];
    let n = ours_encode(ops, &mut buf);
    let good = &buf[..n];
    let mut starts = Vec::new();
    let (mut p, mut tok) = (0u64, [0u64; 4]);
    while p < n as u64 {
        starts.push(p as usize);
        // SAFETY: as above.
        p = unsafe { clever_msgpack_next(good.as_ptr(), n as u64, p, tok.as_mut_ptr(), 4) };
    }
    let r = &mut Rng(7);
    let cut: Vec<Vec<u8>> = (0..200).map(|_| good[..1 + r.below(n as u64 - 1) as usize].to_vec()).collect();
    let bad: Vec<Vec<u8>> = (0..200).map(|_| {
        let mut v = good.to_vec();
        v[starts[r.below(starts.len() as u64) as usize]] = 0xC1;
        v
    }).collect();
    for (name, set) in [("truncated payload", cut), ("0xc1 in payload", bad)] {
        let ours = |s: &[Vec<u8>]| s.iter().filter(|m| {
            // SAFETY: as above.
            unsafe { clever_msgpack_validate(m.as_ptr(), m.len() as u64, 0, 64, u32::MAX as u64, 0) >= 1 << 63 }
        }).count() as u64;
        let rmp = |s: &[Vec<u8>]| s.iter().filter(|m| rmp_serde::from_slice::<IgnoredAny>(m).is_err()).count() as u64;
        assert_eq!((ours(&set), rmp(&set)), (200, 200), "{name}");
        let bytes = set.iter().map(Vec::len).sum();
        row("reject", name, 200, bytes, &mut || ours(black_box(&set)), &mut || rmp(black_box(&set)));
    }
}
