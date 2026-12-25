//! A peer for tests/peers.py. Reads one hex message per line; writes, per line, what this side
//! decoded (in the canonical text of peers.py) and, after tabs, its own re-encodings in hex.
//!   msgpack-peer rmp    any value, through the low-level readers and writers of `rmp`
//!   msgpack-peer serde  the record `Rec`, through `rmp-serde` (array and map forms)
use rmp::decode::RmpRead;
use rmp::{decode, encode, Marker};
use serde::{Deserialize, Serialize};
use std::collections::BTreeMap;
use std::io::{BufRead, Write};

fn hex(b: &[u8]) -> String {
    b.iter().map(|x| format!("{x:02x}")).collect()
}

fn unhex(s: &str) -> Vec<u8> {
    (0..s.len() / 2).map(|i| u8::from_str_radix(&s[2 * i..2 * i + 2], 16).unwrap()).collect()
}

fn int(v: i64) -> String {
    if v < 0 { format!("i{v}") } else { format!("u{v}") }
}

fn take<'a>(rd: &mut &'a [u8], n: usize) -> &'a [u8] {
    let (a, b) = rd.split_at(n);
    *rd = b;
    a
}

/// Decodes one value with rmp, appending its canonical text to `text` and rmp's encoding of it to `out`.
fn value(rd: &mut &[u8], text: &mut String, out: &mut Vec<u8>) {
    let m = decode::read_marker(rd).unwrap();
    let (len, ext): (usize, bool) = match m {
        Marker::Null => { text.push('n'); encode::write_nil(out).unwrap(); return }
        Marker::True | Marker::False => {
            let b = m == Marker::True;
            text.push(if b { 'T' } else { 'F' });
            encode::write_bool(out, b).unwrap();
            return;
        }
        Marker::FixPos(v) => return number(v as i64, text, out),
        Marker::FixNeg(v) => return number(v as i64, text, out),
        Marker::U8 => return number(rd.read_data_u8().unwrap() as i64, text, out),
        Marker::U16 => return number(rd.read_data_u16().unwrap() as i64, text, out),
        Marker::U32 => return number(rd.read_data_u32().unwrap() as i64, text, out),
        Marker::U64 => {
            let v = rd.read_data_u64().unwrap();
            text.push_str(&format!("u{v}"));
            encode::write_uint(out, v).unwrap();
            return;
        }
        Marker::I8 => return number(rd.read_data_i8().unwrap() as i64, text, out),
        Marker::I16 => return number(rd.read_data_i16().unwrap() as i64, text, out),
        Marker::I32 => return number(rd.read_data_i32().unwrap() as i64, text, out),
        Marker::I64 => return number(rd.read_data_i64().unwrap(), text, out),
        Marker::F32 => {
            let v = rd.read_data_f32().unwrap();
            text.push_str(&format!("f32:{:08x}", v.to_bits()));
            encode::write_f32(out, v).unwrap();
            return;
        }
        Marker::F64 => {
            let v = rd.read_data_f64().unwrap();
            text.push_str(&format!("f64:{:016x}", v.to_bits()));
            encode::write_f64(out, v).unwrap();
            return;
        }
        Marker::FixStr(n) => return string(rd, n as usize, text, out),
        Marker::Str8 => { let n = rd.read_data_u8().unwrap() as usize; return string(rd, n, text, out) }
        Marker::Str16 => { let n = rd.read_data_u16().unwrap() as usize; return string(rd, n, text, out) }
        Marker::Str32 => { let n = rd.read_data_u32().unwrap() as usize; return string(rd, n, text, out) }
        Marker::Bin8 => { let n = rd.read_data_u8().unwrap() as usize; return binary(rd, n, text, out) }
        Marker::Bin16 => { let n = rd.read_data_u16().unwrap() as usize; return binary(rd, n, text, out) }
        Marker::Bin32 => { let n = rd.read_data_u32().unwrap() as usize; return binary(rd, n, text, out) }
        Marker::FixArray(n) => return array(rd, n as u32, text, out),
        Marker::Array16 => { let n = rd.read_data_u16().unwrap() as u32; return array(rd, n, text, out) }
        Marker::Array32 => { let n = rd.read_data_u32().unwrap(); return array(rd, n, text, out) }
        Marker::FixMap(n) => return map(rd, n as u32, text, out),
        Marker::Map16 => { let n = rd.read_data_u16().unwrap() as u32; return map(rd, n, text, out) }
        Marker::Map32 => { let n = rd.read_data_u32().unwrap(); return map(rd, n, text, out) }
        Marker::FixExt1 => (1, true),
        Marker::FixExt2 => (2, true),
        Marker::FixExt4 => (4, true),
        Marker::FixExt8 => (8, true),
        Marker::FixExt16 => (16, true),
        Marker::Ext8 => (rd.read_data_u8().unwrap() as usize, true),
        Marker::Ext16 => (rd.read_data_u16().unwrap() as usize, true),
        Marker::Ext32 => (rd.read_data_u32().unwrap() as usize, true),
        Marker::Reserved => panic!("reserved marker"),
    };
    assert!(ext);
    let ty = rd.read_data_i8().unwrap();
    let data = take(rd, len);
    if ty == -1 {
        // rmp has no timestamp type: the payload is read here and written back as it came
        let be = |b: &[u8]| b.iter().fold(0u64, |a, &x| a << 8 | x as u64);
        let (sec, ns) = match data.len() {
            4 => (be(data) as i64, 0),
            8 => ((be(data) & 0x3_ffff_ffff) as i64, be(data) >> 34),
            _ => (be(&data[4..]) as i64, be(&data[..4])),
        };
        text.push_str(&format!("t{sec}:{ns}"));
    } else {
        text.push_str(&format!("e{ty}:{}", hex(data)));
    }
    encode::write_ext_meta(out, len as u32, ty).unwrap();
    out.extend_from_slice(data);
}

fn number(v: i64, text: &mut String, out: &mut Vec<u8>) {
    text.push_str(&int(v));
    if v < 0 {
        encode::write_sint(out, v).unwrap();
    } else {
        encode::write_uint(out, v as u64).unwrap();
    }
}

fn string(rd: &mut &[u8], n: usize, text: &mut String, out: &mut Vec<u8>) {
    let s = std::str::from_utf8(take(rd, n)).unwrap();
    text.push_str(&format!("s{}", hex(s.as_bytes())));
    encode::write_str(out, s).unwrap();
}

fn binary(rd: &mut &[u8], n: usize, text: &mut String, out: &mut Vec<u8>) {
    let b = take(rd, n);
    text.push_str(&format!("b{}", hex(b)));
    encode::write_bin(out, b).unwrap();
}

fn array(rd: &mut &[u8], n: u32, text: &mut String, out: &mut Vec<u8>) {
    encode::write_array_len(out, n).unwrap();
    text.push('[');
    for i in 0..n {
        if i > 0 { text.push(','); }
        value(rd, text, out);
    }
    text.push(']');
}

fn map(rd: &mut &[u8], n: u32, text: &mut String, out: &mut Vec<u8>) {
    encode::write_map_len(out, n).unwrap();
    text.push('{');
    for i in 0..n {
        if i > 0 { text.push(','); }
        value(rd, text, out);
        text.push(':');
        value(rd, text, out);
    }
    text.push('}');
}

#[derive(Serialize, Deserialize)]
struct Rec {
    id: u64,
    delta: i64,
    name: String,
    blob: serde_bytes::ByteBuf,
    tags: Vec<String>,
    score: f64,
    small: f32,
    flag: bool,
    opt: Option<u32>,
    map: BTreeMap<String, i64>,
}

fn record(r: &Rec) -> String {
    let tags: Vec<String> = r.tags.iter().map(|t| format!("s{}", hex(t.as_bytes()))).collect();
    let map: Vec<String> = r.map.iter().map(|(k, v)| format!("s{}:{}", hex(k.as_bytes()), int(*v))).collect();
    format!(
        "[u{},{},s{},b{},[{}],f64:{:016x},f32:{:08x},{},{},{{{}}}]",
        r.id,
        int(r.delta),
        hex(r.name.as_bytes()),
        hex(&r.blob),
        tags.join(","),
        r.score.to_bits(),
        r.small.to_bits(),
        if r.flag { "T" } else { "F" },
        r.opt.map_or("n".to_string(), |v| format!("u{v}")),
        map.join(",")
    )
}

fn main() {
    let serde = std::env::args().nth(1).as_deref() == Some("serde");
    let stdout = std::io::stdout();
    let mut w = std::io::BufWriter::new(stdout.lock());
    for line in std::io::stdin().lock().lines() {
        let data = unhex(&line.unwrap());
        if serde {
            let r: Rec = rmp_serde::from_slice(&data).unwrap();
            let a = rmp_serde::to_vec(&r).unwrap();
            let b = rmp_serde::to_vec_named(&r).unwrap();
            writeln!(w, "{}\t{}\t{}", record(&r), hex(&a), hex(&b)).unwrap();
        } else {
            let (mut rd, mut text, mut out) = (&data[..], String::new(), Vec::new());
            value(&mut rd, &mut text, &mut out);
            assert!(rd.is_empty(), "trailing bytes");
            writeln!(w, "{text}\t{}", hex(&out)).unwrap();
        }
    }
}
