//! The Rust baselines as a Wasm module for bench/wasm/bench.mjs, built with
//! `-C target-feature=+simd128` (simdutf8's and base64-simd's SIMD128 paths): simdutf8 0.1.5,
//! base64-simd 0.8.0 and base64 0.22.1. `opt` as in bench/rust: 0 standard padded.
use base64::Engine;
use std::slice;


#[no_mangle]
pub extern "C" fn rs_alloc(n: usize) -> *mut u8 {
    let mut v = Vec::<u8>::with_capacity(n);
    let p = v.as_mut_ptr();
    std::mem::forget(v);
    p
}

#[no_mangle]
pub unsafe extern "C" fn rs_simdutf8_basic(p: *const u8, n: usize) -> i32 {
    simdutf8::basic::from_utf8(slice::from_raw_parts(p, n)).is_ok() as i32
}

#[no_mangle]
pub unsafe extern "C" fn rs_std_utf8(p: *const u8, n: usize) -> i32 {
    std::str::from_utf8(slice::from_raw_parts(p, n)).is_ok() as i32
}

#[no_mangle]
pub unsafe extern "C" fn rs_base64simd_encode(p: *const u8, n: usize, out: *mut u8, cap: usize) -> isize {
    let b = &base64_simd::STANDARD;
    if cap < b.encoded_length(n) { return -1; }
    b.encode(slice::from_raw_parts(p, n), base64_simd::Out::from_slice(slice::from_raw_parts_mut(out, cap))).len() as isize
}

#[no_mangle]
pub unsafe extern "C" fn rs_base64simd_decode(p: *const u8, n: usize, out: *mut u8, cap: usize) -> isize {
    match base64_simd::STANDARD.decode(slice::from_raw_parts(p, n), base64_simd::Out::from_slice(slice::from_raw_parts_mut(out, cap))) {
        Ok(r) => r.len() as isize,
        Err(_) => -1,
    }
}

#[no_mangle]
pub unsafe extern "C" fn rs_base64_encode(p: *const u8, n: usize, out: *mut u8, cap: usize) -> isize {
    match base64::engine::general_purpose::STANDARD.encode_slice(slice::from_raw_parts(p, n), slice::from_raw_parts_mut(out, cap)) {
        Ok(k) => k as isize,
        Err(_) => -1,
    }
}

#[no_mangle]
pub unsafe extern "C" fn rs_base64_decode(p: *const u8, n: usize, out: *mut u8, cap: usize) -> isize {
    match base64::engine::general_purpose::STANDARD.decode_slice(slice::from_raw_parts(p, n), slice::from_raw_parts_mut(out, cap)) {
        Ok(k) => k as isize,
        Err(_) => -1,
    }
}
