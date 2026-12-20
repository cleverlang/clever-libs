//! C ABI for the Rust baselines, linked into tests/c/driver.cpp and bench/c/bench.cpp:
//! simdutf8 0.1.5 (UTF-8 validation), base64 0.22.1 and base64-simd 0.8.0 (Base64).
//! `opt` is simdutf's numbering: 0 standard padded, 1 URL unpadded, 2 standard unpadded,
//! 3 URL padded.

use base64::engine::general_purpose::{STANDARD, STANDARD_NO_PAD, URL_SAFE, URL_SAFE_NO_PAD};
use base64::Engine;
use std::slice;

unsafe fn bytes<'a>(p: *const u8, n: usize) -> &'a [u8] {
    if n == 0 { &[] } else { slice::from_raw_parts(p, n) }
}

unsafe fn bytes_mut<'a>(p: *mut u8, n: usize) -> &'a mut [u8] {
    if n == 0 { &mut [] } else { slice::from_raw_parts_mut(p, n) }
}

/// simdutf8::basic: 1 valid, 0 invalid.
#[no_mangle]
pub unsafe extern "C" fn rs_simdutf8_basic(p: *const u8, n: usize) -> i32 {
    simdutf8::basic::from_utf8(bytes(p, n)).is_ok() as i32
}

/// simdutf8::compat: 1 valid; 0 invalid, with `valid_up_to` and `error_len` (0 for None).
#[no_mangle]
pub unsafe extern "C" fn rs_simdutf8_compat(p: *const u8, n: usize, up_to: *mut usize, err_len: *mut usize) -> i32 {
    match simdutf8::compat::from_utf8(bytes(p, n)) {
        Ok(_) => { *up_to = n; *err_len = 0; 1 }
        Err(e) => { *up_to = e.valid_up_to(); *err_len = e.error_len().unwrap_or(0); 0 }
    }
}

fn engine(opt: u32) -> &'static base64::engine::GeneralPurpose {
    match opt & 3 { 0 => &STANDARD, 1 => &URL_SAFE_NO_PAD, 2 => &STANDARD_NO_PAD, _ => &URL_SAFE }
}

fn simd(opt: u32) -> &'static base64_simd::Base64 {
    match opt & 3 {
        0 => &base64_simd::STANDARD,
        1 => &base64_simd::URL_SAFE_NO_PAD,
        2 => &base64_simd::STANDARD_NO_PAD,
        _ => &base64_simd::URL_SAFE,
    }
}

/// base64: characters written, or -1 if `cap` is too small.
#[no_mangle]
pub unsafe extern "C" fn rs_base64_encode(opt: u32, p: *const u8, n: usize, out: *mut u8, cap: usize) -> isize {
    match engine(opt).encode_slice(bytes(p, n), bytes_mut(out, cap)) {
        Ok(k) => k as isize,
        Err(_) => -1,
    }
}

/// base64: bytes written; or -(kind) with `*pos` the offset: 1 InvalidByte, 2 InvalidLength,
/// 3 InvalidLastSymbol, 4 InvalidPadding, 5 output too small.
#[no_mangle]
pub unsafe extern "C" fn rs_base64_decode(opt: u32, p: *const u8, n: usize, out: *mut u8, cap: usize, pos: *mut usize) -> isize {
    use base64::{DecodeError, DecodeSliceError};
    *pos = 0;
    match engine(opt).decode_slice(bytes(p, n), bytes_mut(out, cap)) {
        Ok(k) => k as isize,
        Err(DecodeSliceError::DecodeError(DecodeError::InvalidByte(o, _))) => { *pos = o; -1 }
        Err(DecodeSliceError::DecodeError(DecodeError::InvalidLength(o))) => { *pos = o; -2 }
        Err(DecodeSliceError::DecodeError(DecodeError::InvalidLastSymbol(o, _))) => { *pos = o; -3 }
        Err(DecodeSliceError::DecodeError(DecodeError::InvalidPadding)) => -4,
        Err(DecodeSliceError::OutputSliceTooSmall) => -5,
    }
}

/// base64-simd: characters written (`cap` must be at least the encoded length).
#[no_mangle]
pub unsafe extern "C" fn rs_base64simd_encode(opt: u32, p: *const u8, n: usize, out: *mut u8, cap: usize) -> isize {
    let b = simd(opt);
    if cap < b.encoded_length(n) { return -1; }
    b.encode(bytes(p, n), base64_simd::Out::from_slice(bytes_mut(out, cap))).len() as isize
}

/// base64-simd: bytes written, or -1 for an invalid input (the crate reports no position),
/// -5 if `cap` is too small for the input's decoded length.
#[no_mangle]
pub unsafe extern "C" fn rs_base64simd_decode(opt: u32, p: *const u8, n: usize, out: *mut u8, cap: usize) -> isize {
    let b = simd(opt);
    let src = bytes(p, n);
    match b.decoded_length(src) {
        Err(_) => -1,
        Ok(k) if k > cap => -5,
        Ok(_) => match b.decode(src, base64_simd::Out::from_slice(bytes_mut(out, cap))) {
            Ok(r) => r.len() as isize,
            Err(_) => -1,
        },
    }
}
