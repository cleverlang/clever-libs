//! C entry points to lz4_flex, for bench/ and tests/ (the in-process benchmarks and the
//! differential fuzzer). Results: a size, or -1 on any error.
//!
//! Built twice: this crate (lz4_flex's defaults, its safe decoder and encoder; symbols
//! `lz4flex_*`) and unsafe/ (lz4_flex without `safe-decode` and `safe-encode`, its fastest
//! mode; symbols `lz4flexu_*`), from this one file.

use std::io::{Read, Write};
use std::slice;

unsafe fn input<'a>(p: *const u8, n: usize) -> &'a [u8] {
    if n == 0 { &[] } else { slice::from_raw_parts(p, n) }
}
unsafe fn output<'a>(p: *mut u8, n: usize) -> &'a mut [u8] {
    if n == 0 { &mut [] } else { slice::from_raw_parts_mut(p, n) }
}

/// lz4_flex::block::compress_into (lz4_flex's own fast compressor)
#[cfg_attr(not(feature = "unsafe_mode"), export_name = "lz4flex_compress")]
#[cfg_attr(feature = "unsafe_mode", export_name = "lz4flexu_compress")]
pub unsafe extern "C" fn lz4flex_compress(src: *const u8, src_len: usize, dst: *mut u8, dst_cap: usize) -> i64 {
    match lz4_flex::block::compress_into(input(src, src_len), output(dst, dst_cap)) {
        Ok(n) => n as i64,
        Err(_) => -1,
    }
}

/// lz4_flex::block::decompress_into (the safe decoder: `safe-decode`)
#[cfg_attr(not(feature = "unsafe_mode"), export_name = "lz4flex_decompress")]
#[cfg_attr(feature = "unsafe_mode", export_name = "lz4flexu_decompress")]
pub unsafe extern "C" fn lz4flex_decompress(src: *const u8, src_len: usize, dst: *mut u8, dst_cap: usize) -> i64 {
    match lz4_flex::block::decompress_into(input(src, src_len), output(dst, dst_cap)) {
        Ok(n) => n as i64,
        Err(_) => -1,
    }
}

/// lz4_flex::frame::FrameEncoder over the whole input (default frame info: 64 KiB linked
/// blocks, no checksums), into dst
#[cfg_attr(not(feature = "unsafe_mode"), export_name = "lz4flex_frame_compress")]
#[cfg_attr(feature = "unsafe_mode", export_name = "lz4flexu_frame_compress")]
pub unsafe extern "C" fn lz4flex_frame_compress(src: *const u8, src_len: usize, dst: *mut u8, dst_cap: usize) -> i64 {
    let mut out: Vec<u8> = Vec::with_capacity(dst_cap);
    let mut enc = lz4_flex::frame::FrameEncoder::new(&mut out);
    if enc.write_all(input(src, src_len)).is_err() { return -1; }
    if enc.finish().is_err() { return -1; }
    if out.len() > dst_cap { return -1; }
    output(dst, dst_cap)[..out.len()].copy_from_slice(&out);
    out.len() as i64
}

/// lz4_flex::frame::FrameDecoder over the whole input (concatenated frames), into dst
#[cfg_attr(not(feature = "unsafe_mode"), export_name = "lz4flex_frame_decompress")]
#[cfg_attr(feature = "unsafe_mode", export_name = "lz4flexu_frame_decompress")]
pub unsafe extern "C" fn lz4flex_frame_decompress(src: *const u8, src_len: usize, dst: *mut u8, dst_cap: usize) -> i64 {
    let mut dec = lz4_flex::frame::FrameDecoder::new(input(src, src_len));
    let out = output(dst, dst_cap);
    let mut n = 0usize;
    loop {
        if n == out.len() {
            // full: an error unless the input is done
            let mut probe = [0u8; 1];
            return match dec.read(&mut probe) { Ok(0) => n as i64, _ => -1 };
        }
        match dec.read(&mut out[n..]) {
            Ok(0) => return n as i64,
            Ok(k) => n += k,
            Err(_) => return -1,
        }
    }
}
