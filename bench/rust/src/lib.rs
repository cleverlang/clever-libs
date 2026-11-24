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
