//! C entry points over the Rust `png`, `flate2` and `fdeflate` crates for the in-process
//! benchmarks (bench/c). Each returns the bytes written, or 0 on any error.
use std::io::{Cursor, Read, Write};
use std::slice;

/// The png crate's decode of src into out in the stored format (Transformations::IDENTITY).
#[no_mangle]
pub unsafe extern "C" fn rust_png_decode(src: *const u8, n: usize, out: *mut u8, cap: usize) -> usize {
    let src = slice::from_raw_parts(src, n);
    let out = slice::from_raw_parts_mut(out, cap);
    let mut dec = png::Decoder::new(Cursor::new(src));
    dec.set_transformations(png::Transformations::IDENTITY);
    let mut reader = match dec.read_info() { Ok(r) => r, Err(_) => return 0 };
    let size = match reader.output_buffer_size() { Some(s) => s, None => return 0 };
    if size > cap { return 0; }
    match reader.next_frame(&mut out[..size]) { Ok(info) => info.buffer_size(), Err(_) => 0 }
}

/// The png crate's encode of a w x h image (color type ct, depth d, stored layout) with
/// its default filter choice (adaptive) and the given compression.
#[no_mangle]
pub unsafe extern "C" fn rust_png_encode(px: *const u8, n: usize, w: u32, h: u32, ct: u32, d: u32, fast: u32,
                                         out: *mut u8, cap: usize) -> usize {
    let px = slice::from_raw_parts(px, n);
    let out = slice::from_raw_parts_mut(out, cap);
    let mut cur = Cursor::new(out);
    {
        let mut enc = png::Encoder::new(&mut cur, w, h);
        enc.set_color(match ct { 0 => png::ColorType::Grayscale, 2 => png::ColorType::Rgb, 3 => png::ColorType::Indexed,
                                 4 => png::ColorType::GrayscaleAlpha, _ => png::ColorType::Rgba });
        enc.set_depth(match d { 1 => png::BitDepth::One, 2 => png::BitDepth::Two, 4 => png::BitDepth::Four,
                                8 => png::BitDepth::Eight, _ => png::BitDepth::Sixteen });
        enc.set_compression(if fast != 0 { png::Compression::Fast } else { png::Compression::Balanced });
        let mut wr = match enc.write_header() { Ok(w) => w, Err(_) => return 0 };
        if wr.write_image_data(px).is_err() { return 0; }
        if wr.finish().is_err() { return 0; }
    }
    cur.position() as usize
}

/// flate2 (its default miniz_oxide backend): a zlib stream into out.
#[no_mangle]
pub unsafe extern "C" fn rust_flate2_inflate(src: *const u8, n: usize, out: *mut u8, cap: usize) -> usize {
    let src = slice::from_raw_parts(src, n);
    let out = slice::from_raw_parts_mut(out, cap);
    let mut d = flate2::read::ZlibDecoder::new(src);
    let mut got = 0;
    loop {
        match d.read(&mut out[got..]) {
            Ok(0) => return got,
            Ok(k) => { got += k; if got == cap { return got; } }
            Err(_) => return 0,
        }
    }
}

/// flate2: src as a zlib stream at `level` into out.
#[no_mangle]
pub unsafe extern "C" fn rust_flate2_deflate(src: *const u8, n: usize, level: u32, out: *mut u8, cap: usize) -> usize {
    let src = slice::from_raw_parts(src, n);
    let out = slice::from_raw_parts_mut(out, cap);
    let mut e = flate2::write::ZlibEncoder::new(Cursor::new(out), flate2::Compression::new(level));
    if e.write_all(src).is_err() { return 0; }
    match e.finish() { Ok(c) => c.position() as usize, Err(_) => 0 }
}

/// fdeflate: a zlib stream into out (its Decompressor, one shot).
#[no_mangle]
pub unsafe extern "C" fn rust_fdeflate_inflate(src: *const u8, n: usize, out: *mut u8, cap: usize) -> usize {
    let src = slice::from_raw_parts(src, n);
    let out = slice::from_raw_parts_mut(out, cap);
    let mut d = fdeflate::Decompressor::new();
    let mut ip = 0;
    let mut op = 0;
    loop {
        match d.read(&src[ip..], out, op, true) {
            Ok((i, o)) => { ip += i; op += o; if d.is_done() { return op; } if i == 0 && o == 0 { return 0; } }
            Err(_) => return 0,
        }
    }
}

/// fdeflate: src as a zlib stream (its single fast mode).
#[no_mangle]
pub unsafe extern "C" fn rust_fdeflate_deflate(src: *const u8, n: usize, out: *mut u8, cap: usize) -> usize {
    let src = slice::from_raw_parts(src, n);
    let out = slice::from_raw_parts_mut(out, cap);
    let mut c = match fdeflate::Compressor::new(Cursor::new(out)) { Ok(c) => c, Err(_) => return 0 };
    if c.write_data(src).is_err() { return 0; }
    match c.finish() { Ok(w) => w.position() as usize, Err(_) => 0 }
}
