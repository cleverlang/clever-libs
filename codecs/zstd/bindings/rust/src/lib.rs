//! Zstandard frames, over the clever-zstd library (pure CleverLang, no C).

pub mod ffi;

use std::fmt;

/// The level that level 0 selects.
pub const DEFAULT_LEVEL: i32 = 3;
const DST_TOO_SMALL: u64 = 70;
const PARAMETER_OUT_OF_BOUND: u64 = 42;

/// A `ZSTD_ErrorCode`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Error {
    pub code: u64,
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        let why = match self.code {
            10 => "not a zstd frame",
            14 => "unsupported frame parameter",
            16 => "window too large",
            20 => "corrupted data",
            22 => "wrong checksum",
            24 => "bad literals header",
            30 => "corrupted dictionary",
            32 => "wrong dictionary",
            42 => "parameter out of bound",
            44 => "table log too large",
            66 => "workspace too small",
            70 => "output too large",
            72 => "truncated or wrong source size",
            _ => "error",
        };
        write!(f, "zstd: {why} ({})", self.code)
    }
}

impl std::error::Error for Error {}

fn check(r: u64) -> Result<usize, Error> {
    // SAFETY: these take and return integers.
    unsafe {
        if ffi::clever_zstd_is_error(r) {
            return Err(Error { code: ffi::clever_zstd_error_code(r) });
        }
    }
    Ok(r as usize)
}

/// Runs `call` on a buffer that grows up to `max_size` bytes.
fn grow(
    first: u64,
    max_size: usize,
    mut call: impl FnMut(&mut [u8]) -> u64,
) -> Result<Vec<u8>, Error> {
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

/// One frame holding `src`, at level 1 to 19 (0: [`DEFAULT_LEVEL`]).
pub fn compress(src: &[u8], level: i32) -> Result<Vec<u8>, Error> {
    compress_with(src, level, false)
}

/// [`compress`], with a content checksum if `checksum`.
pub fn compress_with(src: &[u8], level: i32, checksum: bool) -> Result<Vec<u8>, Error> {
    if !(0..=19).contains(&level) {
        return Err(Error { code: PARAMETER_OUT_OF_BOUND });
    }
    let n = src.len() as u64;
    // SAFETY: integers only.
    let (cap, size) = unsafe { (ffi::clever_zstd_compress_bound(n), ffi::clever_zstd_cctx_size(level, n)) };
    let (mut dst, mut ws) = (vec![0u8; check(cap)?], vec![0u8; check(size)?]);
    // SAFETY: three disjoint live buffers with their lengths.
    let r = unsafe {
        ffi::clever_zstd_compress_ws(
            dst.as_mut_ptr(), cap, src.as_ptr(), n, level, checksum, ws.as_mut_ptr(), size,
        )
    };
    dst.truncate(check(r)?);
    Ok(dst)
}

/// The content size the first frame of `src` declares, if it declares one.
pub fn content_size(src: &[u8]) -> Result<Option<u64>, Error> {
    // SAFETY: src is valid for src.len() bytes.
    match unsafe { ffi::clever_zstd_get_frame_content_size(src.as_ptr(), src.len() as u64) } {
        u64::MAX => Ok(None),
        n if n == u64::MAX - 1 => Err(Error { code: 10 }),
        n => Ok(Some(n)),
    }
}

/// The content of every frame of `src`. More than `max_size` bytes is error 70.
pub fn decompress(src: &[u8], max_size: usize) -> Result<Vec<u8>, Error> {
    // The declared size is untrusted: a first guess, capped by max_size.
    let first = content_size(src).ok().flatten().unwrap_or(4 * src.len() as u64);
    // SAFETY: integers only.
    let size = unsafe { ffi::clever_zstd_dctx_size() };
    let mut ws = vec![0u8; size as usize];
    grow(first, max_size, |dst| {
        // SAFETY: three disjoint live buffers with their lengths.
        unsafe {
            ffi::clever_zstd_decompress_ws(
                dst.as_mut_ptr(), dst.len() as u64, src.as_ptr(), src.len() as u64,
                ws.as_mut_ptr(), size,
            )
        }
    })
}
