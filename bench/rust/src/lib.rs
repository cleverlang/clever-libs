//! The Rust baseline: hickory-proto 0.26.3, called from C. `hickory_line` writes one text
//! line describing hickory's parse of a message (for tests/refcmp.py); `hickory_parse` is the
//! benchmark entry (a full `Message` parse, its record count returned).
use hickory_proto::op::Message;
use hickory_proto::rr::{Record, RecordType};
use hickory_proto::serialize::binary::{BinEncodable, BinEncoder, NameEncoding};
use std::fmt::Write;

fn hex(out: &mut String, b: &[u8]) {
    for x in b {
        let _ = write!(out, "{:02x}", x);
    }
}

fn rec(out: &mut String, r: &Record, sec: u8) -> bool {
    let mut nb = Vec::new();
    {
        let mut e = BinEncoder::new(&mut nb);
        e.set_name_encoding(NameEncoding::Uncompressed);
        if r.name.emit(&mut e).is_err() {
            return false;
        }
    }
    let mut rb = Vec::new();
    {
        let mut e = BinEncoder::new(&mut rb);
        e.set_name_encoding(NameEncoding::Uncompressed);
        if r.data.emit(&mut e).is_err() {
            return false;
        }
    }
    let _ = write!(out, " {}:", sec);
    hex(out, &nb);
    let _ = write!(out, ",{},{},{},", u16::from(r.record_type()), u16::from(r.dns_class), r.ttl);
    hex(out, &rb);
    true
}

/// Writes "H ok <records>" (each " section:owner,type,class,ttl,rdata", OPT left out) or
/// "H err" into out (NUL-terminated, truncated to cap). Returns the line's length.
#[no_mangle]
pub extern "C" fn hickory_line(msg: *const u8, len: usize, out: *mut u8, cap: usize) -> usize {
    let m = unsafe { std::slice::from_raw_parts(msg, len) };
    let mut s = String::from("H");
    match Message::from_vec(m) {
        Err(_) => s.push_str(" err"),
        Ok(p) => {
            s.push_str(" ok");
            let mut ok = true;
            for (sec, list) in [(1u8, &p.answers), (2, &p.authorities), (3, &p.additionals)] {
                for r in list.iter() {
                    if r.record_type() == RecordType::OPT {
                        continue;
                    }
                    ok &= rec(&mut s, r, sec);
                }
            }
            if !ok {
                s = String::from("H reencode-failed");
            }
        }
    }
    let b = s.as_bytes();
    let n = b.len().min(cap.saturating_sub(1));
    unsafe {
        std::ptr::copy_nonoverlapping(b.as_ptr(), out, n);
        *out.add(n) = 0;
    }
    n
}

/// The benchmark entry: hickory's full parse of a message; its record count, or -1.
#[no_mangle]
pub extern "C" fn hickory_parse(msg: *const u8, len: usize) -> i64 {
    let m = unsafe { std::slice::from_raw_parts(msg, len) };
    match Message::from_vec(m) {
        Ok(p) => (p.answers.len() + p.authorities.len() + p.additionals.len()) as i64,
        Err(_) => -1,
    }
}

// ---- DNSSEC: one RRSIG over its RRset, both messages parsed beforehand ----------------------

use hickory_proto::dnssec::rdata::{DNSSECRData, DNSKEY, RRSIG};
use hickory_proto::dnssec::Verifier;
use hickory_proto::rr::RData;

pub struct VerifyCase {
    records: Vec<Record>,
    sig: RRSIG,
    key: DNSKEY,
}

/// Parses the signed response (its answer: an RRset and one RRSIG) and the key response
/// (its answer's DNSKEY with the given key tag); a handle for hickory_verify, or null.
#[no_mangle]
pub extern "C" fn hickory_verify_setup(msg: *const u8, len: usize, kmsg: *const u8, klen: usize, tag: u16) -> *mut VerifyCase {
    let m = unsafe { std::slice::from_raw_parts(msg, len) };
    let k = unsafe { std::slice::from_raw_parts(kmsg, klen) };
    let (Ok(m), Ok(k)) = (Message::from_vec(m), Message::from_vec(k)) else { return std::ptr::null_mut() };
    let mut sig = None;
    let mut records = Vec::new();
    for r in m.answers.iter() {
        match &r.data {
            RData::DNSSEC(DNSSECRData::RRSIG(s)) => sig = Some(s.clone()),
            _ => records.push(r.clone()),
        }
    }
    let mut key = None;
    for r in k.answers.iter() {
        if let RData::DNSSEC(DNSSECRData::DNSKEY(d)) = &r.data {
            if d.calculate_key_tag().ok() == Some(tag) {
                key = Some(d.clone());
            }
        }
    }
    match (sig, key) {
        (Some(sig), Some(key)) => Box::into_raw(Box::new(VerifyCase { records, sig, key })),
        _ => std::ptr::null_mut(),
    }
}

/// 0 when the signature verifies
#[no_mangle]
pub extern "C" fn hickory_verify(c: *const VerifyCase) -> i32 {
    let c = unsafe { &*c };
    let name = &c.records[0].name;
    match c.key.verify_rrsig(name, c.records[0].dns_class, &c.sig, c.records.iter()) {
        Ok(()) => 0,
        Err(_) => 1,
    }
}

/// The encoder: hickory's parse and re-encode of a message (compressed); the length, or -1
#[no_mangle]
pub extern "C" fn hickory_reencode(msg: *const u8, len: usize, out: *mut u8, cap: usize) -> i64 {
    let m = unsafe { std::slice::from_raw_parts(msg, len) };
    let Ok(p) = Message::from_vec(m) else { return -1 };
    let Ok(v) = p.to_vec() else { return -1 };
    if v.len() > cap {
        return -1;
    }
    unsafe { std::ptr::copy_nonoverlapping(v.as_ptr(), out, v.len()) };
    v.len() as i64
}
