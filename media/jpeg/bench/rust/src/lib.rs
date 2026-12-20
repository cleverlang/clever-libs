//! C entry points for zune-jpeg and jpeg-decoder: decode a JPEG to RGB8 (or gray for a
//! one-component image, as each crate does by default) into a caller's buffer.
//! Each returns the bytes written, 0 on an error, and usize::MAX when dst is too small.
use std::slice;

#[no_mangle]
pub unsafe extern "C" fn zune_decode(src: *const u8, n: usize, dst: *mut u8, cap: usize, w: *mut u32, h: *mut u32) -> usize {
    let data = slice::from_raw_parts(src, n);
    let out = slice::from_raw_parts_mut(dst, cap);
    let mut d = zune_jpeg::JpegDecoder::new(zune_core::bytestream::ZCursor::new(data));
    if d.decode_headers().is_err() {
        return 0;
    }
    let need = match d.output_buffer_size() {
        Some(x) => x,
        None => return 0,
    };
    if let Some(info) = d.info() {
        *w = info.width as u32;
        *h = info.height as u32;
    }
    if need > cap {
        return usize::MAX;
    }
    match d.decode_into(&mut out[..need]) {
        Ok(()) => need,
        Err(_) => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn jpegdec_decode(src: *const u8, n: usize, dst: *mut u8, cap: usize, w: *mut u32, h: *mut u32) -> usize {
    let data = slice::from_raw_parts(src, n);
    let mut d = jpeg_decoder::Decoder::new(data);
    let px = match d.decode() {
        Ok(p) => p,
        Err(_) => return 0,
    };
    if let Some(info) = d.info() {
        *w = info.width as u32;
        *h = info.height as u32;
    }
    if px.len() > cap {
        return usize::MAX;
    }
    std::ptr::copy_nonoverlapping(px.as_ptr(), dst, px.len());
    px.len()
}
