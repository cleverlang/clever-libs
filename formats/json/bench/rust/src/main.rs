//! The Rust reference parsers, serde_json and sonic-rs, in the canonical form of
//! tests/ref/refs.cpp (one line per document: `ERR` or `OK` and the tokens), and their
//! timing loops for bench/run.py.
//!
//!   rsjson-bench serde_json|sonic-rs BATCH        BATCH: u32 LE length + bytes, repeated
//!   rsjson-bench serde_json|sonic-rs -f FILE...   one document per file, "FILE " prefix
//!   rsjson-bench time OP LIB FILE ITERS           ns per call over ITERS calls (bench/run.py)
//!
//! The canonical form is built through a serde visitor, so key order and duplicate keys are
//! kept exactly as in the text (serde_json::Value's map would sort and merge them).
use serde::de::{self, DeserializeSeed, Deserializer, MapAccess, SeqAccess, Visitor};
use std::fmt::{self, Write as _};
use std::io::Write as _;
use std::time::Instant;

struct Canon<'a>(&'a mut String);

fn hex(o: &mut String, b: &[u8]) {
    for x in b {
        let _ = write!(o, "{:02x}", x);
    }
}

impl<'de, 'a> DeserializeSeed<'de> for Canon<'a> {
    type Value = ();
    fn deserialize<D: Deserializer<'de>>(self, d: D) -> Result<(), D::Error> {
        d.deserialize_any(self)
    }
}

impl<'de, 'a> Visitor<'de> for Canon<'a> {
    type Value = ();
    fn expecting(&self, f: &mut fmt::Formatter) -> fmt::Result {
        f.write_str("any JSON value")
    }
    fn visit_bool<E: de::Error>(self, v: bool) -> Result<(), E> {
        self.0.push_str(if v { " t" } else { " f" });
        Ok(())
    }
    fn visit_i64<E: de::Error>(self, v: i64) -> Result<(), E> {
        let _ = write!(self.0, " i{}", v);
        Ok(())
    }
    fn visit_u64<E: de::Error>(self, v: u64) -> Result<(), E> {
        let _ = write!(self.0, " i{}", v);
        Ok(())
    }
    fn visit_f64<E: de::Error>(self, v: f64) -> Result<(), E> {
        let _ = write!(self.0, " d{:016x}", v.to_bits());
        Ok(())
    }
    fn visit_str<E: de::Error>(self, v: &str) -> Result<(), E> {
        self.0.push_str(" s");
        hex(self.0, v.as_bytes());
        Ok(())
    }
    fn visit_unit<E: de::Error>(self) -> Result<(), E> {
        self.0.push_str(" n");
        Ok(())
    }
    fn visit_none<E: de::Error>(self) -> Result<(), E> {
        self.visit_unit()
    }
    fn visit_seq<A: SeqAccess<'de>>(self, mut a: A) -> Result<(), A::Error> {
        let mut body = String::new();
        let mut n = 0usize;
        while a.next_element_seed(Canon(&mut body))?.is_some() {
            n += 1;
        }
        let _ = write!(self.0, " [{}{} ]", n, body);
        Ok(())
    }
    fn visit_map<A: MapAccess<'de>>(self, mut a: A) -> Result<(), A::Error> {
        let mut body = String::new();
        let mut n = 0usize;
        while let Some(k) = a.next_key::<KeyStr>()? {
            body.push_str(" k");
            hex(&mut body, k.0.as_bytes());
            a.next_value_seed(Canon(&mut body))?;
            n += 1;
        }
        let _ = write!(self.0, " {{{}{} }}", n, body);
        Ok(())
    }
}

struct KeyStr(String);
impl<'de> de::Deserialize<'de> for KeyStr {
    fn deserialize<D: Deserializer<'de>>(d: D) -> Result<Self, D::Error> {
        struct V;
        impl<'de> Visitor<'de> for V {
            type Value = KeyStr;
            fn expecting(&self, f: &mut fmt::Formatter) -> fmt::Result {
                f.write_str("a key")
            }
            fn visit_str<E: de::Error>(self, v: &str) -> Result<KeyStr, E> {
                Ok(KeyStr(v.to_owned()))
            }
        }
        d.deserialize_str(V)
    }
}

fn canon(lib: &str, b: &[u8]) -> String {
    let mut o = String::from("OK");
    let ok = match lib {
        "serde_json" => {
            let mut d = serde_json::Deserializer::from_slice(b);
            Canon(&mut o).deserialize(&mut d).is_ok() && d.end().is_ok()
        }
        "sonic-rs" => {
            let mut d = sonic_rs::Deserializer::from_slice(b);
            Canon(&mut o).deserialize(&mut d).is_ok() && d.end().is_ok()
        }
        _ => panic!("unknown library {}", lib),
    };
    if ok { o } else { "ERR".into() }
}

/// One timed operation, its result folded into a digest so the work is not optimized away.
fn op(which: &str, lib: &str, b: &[u8]) -> u64 {
    match (which, lib) {
        ("parse", "serde_json") => match serde_json::from_slice::<serde_json::Value>(b) {
            Ok(v) => v.is_object() as u64 + 1,
            Err(_) => 0,
        },
        ("parse", "sonic-rs") => match sonic_rs::from_slice::<sonic_rs::Value>(b) {
            Ok(v) => sonic_rs::JsonValueTrait::is_object(&v) as u64 + 1,
            Err(_) => 0,
        },
        // validation: serde's IgnoredAny walks and checks the whole text, builds nothing
        ("validate", "serde_json") => serde_json::from_slice::<serde::de::IgnoredAny>(b).is_ok() as u64,
        ("validate", "sonic-rs") => sonic_rs::from_slice::<serde::de::IgnoredAny>(b).is_ok() as u64,
        ("roundtrip", "serde_json") => match serde_json::from_slice::<serde_json::Value>(b) {
            Ok(v) => serde_json::to_vec(&v).map(|o| o.len() as u64).unwrap_or(0),
            Err(_) => 0,
        },
        ("roundtrip", "sonic-rs") => match sonic_rs::from_slice::<sonic_rs::Value>(b) {
            Ok(v) => sonic_rs::to_vec(&v).map(|o| o.len() as u64).unwrap_or(0),
            Err(_) => 0,
        },
        _ => panic!("unknown op {} {}", which, lib),
    }
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    if args.len() < 3 {
        eprintln!("usage: rsjson-bench serde_json|sonic-rs BATCH | -f FILE... | time OP LIB FILE ITERS");
        std::process::exit(2);
    }
    if args[1] == "time" {
        let b = std::fs::read(&args[4]).expect("read");
        let iters: u64 = args[5].parse().expect("iters");
        let first = op(&args[2], &args[3], &b);
        let t = Instant::now();
        let mut acc = 0u64;
        for _ in 0..iters {
            acc = acc.wrapping_add(op(&args[2], &args[3], std::hint::black_box(&b)));
        }
        let ns = t.elapsed().as_nanos() as f64 / iters as f64;
        if acc != first.wrapping_mul(iters) {
            eprintln!("result changed between calls");
            std::process::exit(1);
        }
        println!("{:.1} {}", ns, first);
        return;
    }
    let lib = args[1].as_str();
    let mut out = std::io::BufWriter::new(std::io::stdout());
    if args[2] == "-f" {
        for p in &args[3..] {
            let b = std::fs::read(p).expect("read");
            let _ = writeln!(out, "{} {}", p, canon(lib, &b));
        }
        return;
    }
    let b = std::fs::read(&args[2]).expect("read");
    let mut at = 0usize;
    while at + 4 <= b.len() {
        let n = u32::from_le_bytes(b[at..at + 4].try_into().unwrap()) as usize;
        at += 4;
        let _ = writeln!(out, "{}", canon(lib, &b[at..at + n]));
        at += n;
    }
}
