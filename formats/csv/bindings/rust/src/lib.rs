//! CSV (RFC 4180) by the CleverLang engine: safe Rust over the C ABI of `libclever_csv`.
//!
//! ```
//! let t = clever_csv::Table::parse(b"id,note\n1,\"a, \"\"b\"\"\"\n")?;
//! assert_eq!((t.records(), t.width()), (2, 2));
//! assert_eq!(t.get(1, 1).as_deref(), Some(&b"a, \"b\""[..]));
//! # Ok::<(), clever_csv::CsvError>(())
//! ```
//!
//! A field is borrowed from the input, unless it holds doubled quotes.

use std::borrow::Cow;
use std::{fmt, ptr};

/// The C ABI itself, as `clever rust` declares it.
pub mod ffi;

/// Quotes inside unquoted fields and bytes after a closing quote are let through.
pub const LENIENT: u32 = 1;
/// Records may have different widths.
pub const FLEXIBLE: u32 = 2;
/// Blank lines are no records.
pub const SKIP_BLANK: u32 = 4;
pub const SKIP_BOM: u32 = 8;
/// The input must be UTF-8.
pub const UTF8: u32 = 16;

/// Writing: every field is quoted.
pub const QUOTE_ALL: u32 = 2;
/// Writing: a field that a spreadsheet would run is an error.
pub const FORMULA_REJECT: u32 = 4;
/// Writing: a field that a spreadsheet would run gets a `'` before it.
pub const FORMULA_PREFIX: u32 = 8;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[non_exhaustive]
pub enum ErrorKind {
    /// A byte that cannot be a delimiter.
    Delimiter,
    UnterminatedQuote,
    UnexpectedQuote,
    InvalidAfterQuote,
    InconsistentWidth,
    InvalidUtf8,
    InputTooLarge,
    /// `write_field` with `FORMULA_REJECT`.
    Formula,
    /// A code of the engine that these bindings do not expect.
    Other(u32),
}

/// What is wrong, and where; everything counts from 0.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct CsvError {
    pub kind: ErrorKind,
    /// Byte offset in the input.
    pub offset: u64,
    pub row: u64,
    pub column: u64,
}

impl CsvError {
    fn new(kind: ErrorKind) -> Self {
        CsvError { kind, offset: 0, row: 0, column: 0 }
    }

    fn from_code(code: u32, info: &[u64; 8]) -> Self {
        let kind = match code {
            2 => ErrorKind::Delimiter,
            3 => ErrorKind::UnterminatedQuote,
            4 => ErrorKind::UnexpectedQuote,
            5 => ErrorKind::InvalidAfterQuote,
            6 => ErrorKind::InconsistentWidth,
            7 => ErrorKind::InvalidUtf8,
            11 => ErrorKind::InputTooLarge,
            n => ErrorKind::Other(n),
        };
        CsvError { kind, offset: info[4], row: info[5], column: info[6] }
    }
}

impl fmt::Display for CsvError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        let what = match self.kind {
            ErrorKind::Delimiter => return f.write_str("this byte cannot be a delimiter"),
            ErrorKind::Formula => return f.write_str("the field is a formula"),
            ErrorKind::UnterminatedQuote => "unterminated quote",
            ErrorKind::UnexpectedQuote => "unexpected quote",
            ErrorKind::InvalidAfterQuote => "invalid byte after a quote",
            ErrorKind::InconsistentWidth => "inconsistent width",
            ErrorKind::InvalidUtf8 => "invalid UTF-8",
            ErrorKind::InputTooLarge => "input too large",
            ErrorKind::Other(n) => return write!(f, "error {n} of the engine"),
        };
        write!(f, "{what} at byte {} (record {}, field {})", self.offset, self.row, self.column)
    }
}

impl std::error::Error for CsvError {}

fn count(input: &[u8], delimiter: u8, flags: u32) -> Result<[u64; 8], CsvError> {
    let mut info = [0u64; 8];
    // SAFETY: every pointer comes with its length; `info` overlaps nothing.
    let code = unsafe {
        ffi::clever_csv_validate(input.as_ptr(), input.len() as u64, delimiter, flags,
            ptr::null(), 0, info.as_mut_ptr(), 8)
    };
    if code == 0 { Ok(info) } else { Err(CsvError::from_code(code, &info)) }
}

/// Whether [`Table::parse`] would take the input; faster, and without a table.
pub fn validate(input: &[u8]) -> Result<(), CsvError> {
    validate_with(input, b',', SKIP_BOM)
}

/// [`validate`] with another delimiter and other flags.
pub fn validate_with(input: &[u8], delimiter: u8, flags: u32) -> Result<(), CsvError> {
    count(input, delimiter, flags).map(drop)
}

/// The input and four bytes a field.
#[derive(Clone, Debug)]
pub struct Table<'a> {
    input: &'a [u8],
    flags: u32,
    from: u64,
    records: usize,
    width: usize,
    ends: Vec<u32>,
    /// With `FLEXIBLE`: the number of the first field of each record.
    firsts: Option<Vec<u32>>,
}

impl<'a> Table<'a> {
    pub fn parse(input: &'a [u8]) -> Result<Self, CsvError> {
        Self::parse_with(input, b',', SKIP_BOM)
    }

    pub fn parse_with(input: &'a [u8], delimiter: u8, flags: u32) -> Result<Self, CsvError> {
        let mut info = count(input, delimiter, flags)?;
        // SAFETY: no pointers.
        let most = unsafe { ffi::clever_csv_index_size(input.len() as u64) } as usize;
        let flexible = flags & FLEXIBLE != 0;
        // The engine writes whole blocks, so it wants more room than there are fields.
        let mut room = most.min(info[0].max(info[1]) as usize + 1024);
        loop {
            let mut ends = vec![0u32; room];
            let mut firsts = vec![0u32; if flexible { room } else { 0 }];
            // SAFETY: every pointer comes with its length; the buffers overlap nothing.
            let code = unsafe {
                ffi::clever_csv_index(input.as_ptr(), input.len() as u64, delimiter, flags,
                    ptr::null(), 0, ends.as_mut_ptr(), room as u64,
                    firsts.as_mut_ptr(), firsts.len() as u64, info.as_mut_ptr(), 8)
            };
            if code == 1 && room < most {
                room = most;
                continue;
            }
            if code != 0 {
                return Err(CsvError::from_code(code, &info));
            }
            ends.truncate(info[0] as usize);
            firsts.truncate(info[1] as usize);
            return Ok(Table {
                input, flags, from: info[3], records: info[1] as usize, width: info[2] as usize,
                ends, firsts: flexible.then_some(firsts),
            });
        }
    }

    /// The records, the header too if there is one.
    pub fn records(&self) -> usize {
        self.records
    }

    /// The fields of every record; 0 with `FLEXIBLE`, see [`Table::columns`].
    pub fn width(&self) -> usize {
        self.width
    }

    fn first(&self, row: usize) -> usize {
        match &self.firsts {
            None => row * self.width,
            Some(f) => f.get(row).map_or(self.ends.len(), |&k| k as usize),
        }
    }

    /// The fields of one record; 0 when there is no such record.
    pub fn columns(&self, row: usize) -> usize {
        if row < self.records { self.first(row + 1) - self.first(row) } else { 0 }
    }

    /// The contents of a field, without its quotes.
    pub fn get(&self, row: usize, col: usize) -> Option<Cow<'a, [u8]>> {
        if col >= self.columns(row) {
            return None;
        }
        let mut span = [0u64; 3];
        // SAFETY: every pointer comes with its length; `span` overlaps nothing.
        let found = unsafe {
            ffi::clever_csv_field(self.input.as_ptr(), self.input.len() as u64, self.ends.as_ptr(),
                self.ends.len() as u64, self.from, self.flags, (self.first(row) + col) as u64,
                col as u64, span.as_mut_ptr(), 3)
        };
        if !found {
            return None;
        }
        let raw = &self.input[span[0] as usize..][..span[1] as usize];
        Some(if span[2] == 0 { Cow::Borrowed(raw) } else { Cow::Owned(unescape(raw)) })
    }

    /// The fields of one record; none when there is no such record.
    pub fn row(&self, row: usize) -> impl Iterator<Item = Cow<'a, [u8]>> + '_ {
        (0..self.columns(row)).filter_map(move |col| self.get(row, col))
    }
}

/// The contents of a field that is given with the quotes around it.
pub fn unescape(raw: &[u8]) -> Vec<u8> {
    let mut out = vec![0u8; raw.len()];
    // SAFETY: every pointer comes with its length; `out` overlaps nothing.
    let len = unsafe {
        ffi::clever_csv_unescape_field(raw.as_ptr(), raw.len() as u64, out.as_mut_ptr(), out.len() as u64)
    };
    out.truncate(len as usize);
    out
}

/// One field as CSV, quoted if it has to be. `only`: it is the only one of its record.
pub fn write_field(field: &[u8], delimiter: u8, flags: u32, only: bool) -> Result<Vec<u8>, CsvError> {
    if delimiter > 127 || matches!(delimiter, b'"' | b'\r' | b'\n') {
        return Err(CsvError::new(ErrorKind::Delimiter));
    }
    // SAFETY: every pointer comes with its length; `out` overlaps nothing.
    unsafe {
        let len = field.len() as u64;
        let size = ffi::clever_csv_field_size(field.as_ptr(), len, only, delimiter, flags);
        let mut out = vec![0u8; size as usize];
        let end = ffi::clever_csv_write_field(field.as_ptr(), len, only, delimiter, flags,
            out.as_mut_ptr(), size, 0);
        match end {
            u64::MAX => Err(CsvError::new(ErrorKind::Other(1))),
            n if n == u64::MAX - 1 => Err(CsvError::new(ErrorKind::Formula)),
            n => {
                out.truncate(n as usize);
                Ok(out)
            }
        }
    }
}
