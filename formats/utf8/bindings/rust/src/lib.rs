//! UTF-8 validation and counting, over the clever-utf8 library (pure CleverLang, no C).

pub mod ffi;

use std::fmt;

/// Why and where the input is not UTF-8.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Error {
    /// 1 header bits, 2 too short, 3 too long, 4 overlong, 5 too large, 6 surrogate.
    pub code: u64,
    /// The byte offset of the character in error.
    pub position: usize,
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        let why = match self.code {
            1 => "header bits",
            2 => "too short",
            3 => "too long",
            4 => "overlong",
            5 => "too large",
            6 => "surrogate",
            _ => "error",
        };
        write!(f, "invalid UTF-8 at byte {}: {why}", self.position)
    }
}

impl std::error::Error for Error {}

fn check(r: u64) -> Result<usize, Error> {
    // SAFETY: these take and return integers.
    unsafe {
        if ffi::clever_utf8_is_error(r) {
            return Err(Error {
                code: ffi::clever_utf8_error_code(r),
                position: ffi::clever_utf8_error_pos(r) as usize,
            });
        }
    }
    Ok(r as usize)
}

/// `src` as a string slice, without a copy, if it is UTF-8.
pub fn validate(src: &[u8]) -> Result<&str, Error> {
    // SAFETY: src is valid for src.len() bytes.
    check(unsafe { ffi::clever_utf8_validate(src.as_ptr(), src.len() as u64) })?;
    // SAFETY: just validated.
    Ok(unsafe { std::str::from_utf8_unchecked(src) })
}

/// Is `src` UTF-8?
pub fn is_valid(src: &[u8]) -> bool {
    validate(src).is_ok()
}

/// The number of code points of `src`. Uses four scratch bytes per input byte.
pub fn count(src: &[u8]) -> Result<usize, Error> {
    let mut out: Vec<u32> = Vec::with_capacity(src.len());
    // SAFETY: out has room for src.len() elements, which the library only writes.
    check(unsafe {
        ffi::clever_utf8_to_utf32(out.as_mut_ptr(), src.len() as u64, src.as_ptr(), src.len() as u64)
    })
}

/// The number of UTF-16 code units of `src`.
pub fn utf16_len(src: &[u8]) -> Result<usize, Error> {
    validate(src)?;
    // SAFETY: src is valid for src.len() bytes.
    Ok(unsafe { ffi::clever_utf16_len_from_utf8(src.as_ptr(), src.len() as u64) } as usize)
}
