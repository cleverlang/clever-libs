//! The prost side of the tests and benchmarks: a C ABI over the prost-generated types.
#![allow(clippy::missing_safety_doc)]
use prost::Message;

pub mod telemetry { include!(concat!(env!("OUT_DIR"), "/cp.telemetry.rs")); }
pub mod orderbook { include!(concat!(env!("OUT_DIR"), "/cp.orderbook.rs")); }
pub mod addressbook { include!(concat!(env!("OUT_DIR"), "/cp.addressbook.rs")); }
pub mod conformance { include!(concat!(env!("OUT_DIR"), "/cp.conformance.rs")); }

macro_rules! api {
    ($mod:ident, $ty:ident, $dec:ident, $free:ident, $enc:ident, $canon:ident) => {
        /// Decodes into an owned message; null on error.
        #[no_mangle]
        pub unsafe extern "C" fn $dec(p: *const u8, n: usize) -> *mut $mod::$ty {
            match $mod::$ty::decode(std::slice::from_raw_parts(p, n)) {
                Ok(m) => Box::into_raw(Box::new(m)),
                Err(_) => std::ptr::null_mut(),
            }
        }
        #[no_mangle]
        pub unsafe extern "C" fn $free(m: *mut $mod::$ty) { drop(Box::from_raw(m)); }
        /// Encodes into `out` (a reused buffer of `cap` bytes): the length, or usize::MAX.
        #[no_mangle]
        pub unsafe extern "C" fn $enc(m: *const $mod::$ty, out: *mut u8, cap: usize) -> usize {
            let mut buf = std::slice::from_raw_parts_mut(out, cap);
            match (*m).encode(&mut buf) { Ok(()) => cap - buf.len(), Err(_) => usize::MAX }
        }
        /// decode, then encode: the length, or -1 (rejected), -2 (no room).
        #[no_mangle]
        pub unsafe extern "C" fn $canon(p: *const u8, n: usize, out: *mut u8, cap: usize) -> isize {
            match $mod::$ty::decode(std::slice::from_raw_parts(p, n)) {
                Ok(m) => {
                    let mut buf = std::slice::from_raw_parts_mut(out, cap);
                    match m.encode(&mut buf) { Ok(()) => (cap - buf.len()) as isize, Err(_) => -2 }
                }
                Err(_) => -1,
            }
        }
    };
}
api!(telemetry, LogBatch, rs_logbatch_decode, rs_logbatch_free, rs_logbatch_encode, rs_logbatch_canon);
api!(orderbook, Envelope, rs_envelope_decode, rs_envelope_free, rs_envelope_encode, rs_envelope_canon);
api!(addressbook, AddressBook, rs_addressbook_decode, rs_addressbook_free, rs_addressbook_encode, rs_addressbook_canon);
api!(addressbook, AddressBookLite, rs_addressbooklite_decode, rs_addressbooklite_free, rs_addressbooklite_encode, rs_addressbooklite_canon);
api!(addressbook, Nothing, rs_nothing_decode, rs_nothing_free, rs_nothing_encode, rs_nothing_canon);
api!(conformance, TestAll, rs_testall_decode, rs_testall_free, rs_testall_encode, rs_testall_canon);

/// Raw varints: decodes exactly `count` of them; the bytes used, or usize::MAX.
#[no_mangle]
pub unsafe extern "C" fn rs_varint_decode(p: *const u8, n: usize, out: *mut u64, count: usize) -> usize {
    let mut b = std::slice::from_raw_parts(p, n);
    let o = std::slice::from_raw_parts_mut(out, count);
    for x in o.iter_mut() {
        match prost::encoding::decode_varint(&mut b) { Ok(v) => *x = v, Err(_) => return usize::MAX }
    }
    n - b.len()
}

#[no_mangle]
pub unsafe extern "C" fn rs_varint_encode(v: *const u64, count: usize, out: *mut u8, cap: usize) -> usize {
    let mut buf = std::slice::from_raw_parts_mut(out, cap);
    for &x in std::slice::from_raw_parts(v, count) { prost::encoding::encode_varint(x, &mut buf); }
    cap - buf.len()
}
