//! LZ4 blocks and frames, over the clever-lz4 library (pure CleverLang, no C).

pub mod ffi;

use std::fmt;

const DST_TOO_SMALL: u64 = 11;
const SRC_TOO_LARGE: u64 = 10;
const BAD_BLOCK_SIZE: u64 = 2;

/// An `LZ4F_errorCodes` value.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Error {
    pub code: u64,
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        let why = match self.code {
            2 => "bad block size",
            3 => "bad block mode",
            4 => "bad parameter",
            5 => "bad level",
            6 => "wrong header version",
            7 => "wrong block checksum",
            8 => "reserved flag set",
            10 => "input too large",
            11 => "output too large",
            12 => "incomplete frame header",
            13 => "not an LZ4 frame",
            14 => "wrong frame size",
            16 => "decompression failed",
            17 => "wrong header checksum",
            18 => "wrong content checksum",
            _ => "error",
        };
        write!(f, "lz4: {why} ({})", self.code)
    }
}

impl std::error::Error for Error {}

fn check(r: u64) -> Result<usize, Error> {
    // SAFETY: these take and return integers.
    unsafe {
        if ffi::clever_lz4_is_error(r) {
            return Err(Error { code: ffi::clever_lz4_error_code(r) });
        }
    }
    Ok(r as usize)
}

/// Runs `call` on a buffer that grows up to `max_size` bytes.
fn grow(first: u64, max_size: usize, call: impl Fn(&mut [u8]) -> u64) -> Result<Vec<u8>, Error> {
    let mut cap = first.min(max_size as u64) as usize;
    loop {
        let mut dst = vec![0; cap];
        match check(call(&mut dst)) {
            Ok(n) => {
                dst.truncate(n);
                return Ok(dst);
            }
            Err(Error { code: DST_TOO_SMALL }) if cap < max_size => {
                cap = cap.saturating_mul(4).max(1 << 16).min(max_size);
            }
            Err(e) => return Err(e),
        }
    }
}

/// One raw LZ4 block. Levels 3 to 12 use LZ4-HC; below, the fast compressor (level -k:
/// acceleration k + 1). The block does not record its size.
pub fn compress_block(src: &[u8], level: i32) -> Result<Vec<u8>, Error> {
    let n = src.len() as u64;
    // SAFETY: integers only.
    let cap = unsafe { ffi::clever_lz4_compress_bound(n) };
    if cap == 0 {
        return Err(Error { code: SRC_TOO_LARGE });
    }
    let mut dst = vec![0u8; cap as usize];
    // SAFETY: three disjoint live buffers with their lengths.
    let r = unsafe {
        if level >= 3 {
            let mut ws = vec![0u8; ffi::clever_lz4_ws_size_hc() as usize];
            ffi::clever_lz4_compress_hc_ws(
                src.as_ptr(), n, dst.as_mut_ptr(), cap, level.min(12), ws.as_mut_ptr(), ws.len() as u64,
            )
        } else {
            let mut ws = vec![0u8; ffi::clever_lz4_ws_size_fast() as usize];
            let acceleration = 1 + u64::from(level.min(0).unsigned_abs());
            ffi::clever_lz4_compress_fast_ws(
                src.as_ptr(), n, dst.as_mut_ptr(), cap, acceleration, ws.as_mut_ptr(), ws.len() as u64,
            )
        }
    };
    dst.truncate(check(r)?);
    Ok(dst)
}

/// The content of one raw block, which must fit in `max_size` bytes.
pub fn decompress_block(src: &[u8], max_size: usize) -> Result<Vec<u8>, Error> {
    let mut dst = vec![0u8; max_size];
    // SAFETY: two disjoint live buffers with their lengths.
    let r = unsafe {
        ffi::clever_lz4_decompress_safe(src.as_ptr(), src.len() as u64, dst.as_mut_ptr(), max_size as u64)
    };
    dst.truncate(check(r)?);
    Ok(dst)
}

/// How [`compress_with`] writes a frame.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct FrameOptions {
    /// Levels 3 to 12 use LZ4-HC; below, the fast compressor.
    pub level: i32,
    /// 4 (64 KiB) to 7 (4 MiB); 0 selects 4.
    pub block_size_id: u8,
    pub independent_blocks: bool,
    pub block_checksum: bool,
    pub content_checksum: bool,
    /// Record the content size in the header.
    pub store_size: bool,
}

impl Default for FrameOptions {
    fn default() -> Self {
        FrameOptions {
            level: 0,
            block_size_id: 0,
            independent_blocks: false,
            block_checksum: false,
            content_checksum: false,
            store_size: true,
        }
    }
}

/// One LZ4 frame that records its content size.
pub fn compress(src: &[u8], level: i32) -> Result<Vec<u8>, Error> {
    compress_with(src, &FrameOptions { level, ..Default::default() })
}

/// One LZ4 frame, byte for byte `LZ4F_compressFrame`'s.
pub fn compress_with(src: &[u8], options: &FrameOptions) -> Result<Vec<u8>, Error> {
    let (n, level) = (src.len() as u64, options.level.min(12));
    let id = match options.block_size_id {
        id @ (0 | 4..=7) => u64::from(id),
        _ => return Err(Error { code: BAD_BLOCK_SIZE }),
    };
    let opts = u64::from(options.independent_blocks)
        | u64::from(options.block_checksum) << 1
        | u64::from(options.content_checksum) << 2
        | u64::from(options.store_size) << 3;
    // SAFETY: integers only.
    let (cap, size) = unsafe { (ffi::clever_lz4f_compress_bound(n, id, opts), ffi::clever_lz4f_ws_size(level)) };
    let (mut dst, mut ws) = (vec![0u8; check(cap)?], vec![0u8; check(size)?]);
    // SAFETY: three disjoint live buffers with their lengths.
    let r = unsafe {
        ffi::clever_lz4f_compress_ws(
            dst.as_mut_ptr(), cap, src.as_ptr(), n, level, id, opts, ws.as_mut_ptr(), size,
        )
    };
    dst.truncate(check(r)?);
    Ok(dst)
}

/// The content of every frame of `src`. More than `max_size` bytes is error 11.
pub fn decompress(src: &[u8], max_size: usize) -> Result<Vec<u8>, Error> {
    // SAFETY: src is valid for src.len() bytes.
    let declared = unsafe { ffi::clever_lz4f_content_size(src.as_ptr(), src.len() as u64) };
    // The declared size is untrusted: a first guess, capped by max_size.
    let first = match check(declared) {
        Ok(n) if n > 0 => n as u64,
        _ => 4 * src.len() as u64,
    };
    grow(first, max_size, |dst| {
        // SAFETY: two disjoint live buffers with their lengths.
        unsafe { ffi::clever_lz4f_decompress(dst.as_mut_ptr(), dst.len() as u64, src.as_ptr(), src.len() as u64) }
    })
}
