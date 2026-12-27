//! JSON validation, parsing, minification and queries, over the clever-json library (pure
//! CleverLang, no C).
//!
//! ```
//! let doc = clever_json::parse(br#"{"user": {"ids": [7, 8]}}"#)?;
//! assert_eq!(doc.pointer("/user/ids/1").and_then(|v| v.as_i64()), Some(8));
//! assert_eq!(doc.to_json(), br#"{"user":{"ids":[7,8]}}"#);
//! # Ok::<(), clever_json::Error>(())
//! ```

pub mod ffi;

use std::fmt;

/// An error code of the clever-json README.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Error {
    pub code: u64,
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        let why = match self.code {
            1 => "buffer too small",
            2 => "input too large",
            3 => "not UTF-8",
            4 => "control character in a string",
            5 => "bad escape",
            6 => "lone surrogate",
            7 => "unclosed string",
            8 => "syntax error",
            9 => "malformed number",
            10 => "number out of range",
            11 => "malformed literal",
            12 => "nested too deeply",
            13 => "malformed JSON Pointer",
            14 => "corrupted tape",
            15 => "not found",
            _ => "error",
        };
        write!(f, "json: {why} ({})", self.code)
    }
}

impl std::error::Error for Error {}

fn check(r: u64) -> Result<usize, Error> {
    // SAFETY: these take and return integers.
    unsafe {
        if ffi::clever_json_is_error(r) {
            return Err(Error { code: ffi::clever_json_error_code(r) });
        }
    }
    Ok(r as usize)
}

fn length(src: &[u8]) -> Result<u64, Error> {
    let n = src.len() as u64;
    // SAFETY: returns an integer.
    if n > unsafe { ffi::clever_json_max_len() } {
        return Err(Error { code: 2 });
    }
    Ok(n)
}

fn stack() -> Vec<u64> {
    // SAFETY: returns an integer.
    vec![0; unsafe { ffi::clever_json_stack_size() } as usize]
}

/// Checks that `src` is one RFC 8259 JSON text, and returns it as a string slice.
pub fn validate(src: &[u8]) -> Result<&str, Error> {
    let n = length(src)?;
    let mut stack = stack();
    // SAFETY: live, disjoint buffers with their lengths.
    let code = unsafe {
        let mut idx = vec![0u32; ffi::clever_json_idx_size(n) as usize];
        ffi::clever_json_validate(
            src.as_ptr(), n, idx.as_mut_ptr(), idx.len() as u64, stack.as_mut_ptr(), stack.len() as u64,
        )
    };
    match code {
        // SAFETY: a JSON text accepted by the library is UTF-8.
        0 => Ok(unsafe { std::str::from_utf8_unchecked(src) }),
        code => Err(Error { code }),
    }
}

/// Is `src` one JSON text?
pub fn is_valid(src: &[u8]) -> bool {
    validate(src).is_ok()
}

/// `src` without the whitespace outside strings. Like simdjson's minify it does not
/// validate: call [`validate`] first for untrusted text.
pub fn minify(src: &[u8]) -> Result<Vec<u8>, Error> {
    let n = length(src)?;
    // SAFETY: live, disjoint buffers with their lengths.
    unsafe {
        let mut out = vec![0u8; ffi::clever_json_minify_size(n) as usize];
        let r = ffi::clever_json_minify(src.as_ptr(), n, out.as_mut_ptr(), out.len() as u64);
        out.truncate(check(r)?);
        Ok(out)
    }
}

/// Parses one JSON text.
pub fn parse(src: &[u8]) -> Result<Document, Error> {
    let n = length(src)?;
    let mut stack = stack();
    // SAFETY: live, disjoint buffers with their lengths; buf has the padding the parser reads.
    unsafe {
        let mut buf = vec![0u8; src.len() + ffi::clever_json_padding() as usize];
        buf[..src.len()].copy_from_slice(src);
        let mut idx = vec![0u32; ffi::clever_json_idx_size(n) as usize];
        let mut tape = vec![0u64; ffi::clever_json_tape_size(n) as usize];
        let mut strs = vec![0u8; ffi::clever_json_strs_size(n) as usize];
        let words = check(ffi::clever_json_parse(
            buf.as_ptr(), buf.len() as u64, n, idx.as_mut_ptr(), idx.len() as u64, tape.as_mut_ptr(),
            tape.len() as u64, strs.as_mut_ptr(), strs.len() as u64, stack.as_mut_ptr(), stack.len() as u64,
        ))?;
        tape.truncate(words);
        Ok(Document { tape, strs, n })
    }
}

/// A parsed JSON text.
pub struct Document {
    tape: Vec<u64>, // only parse() writes it, so its links are sound
    strs: Vec<u8>,
    n: u64,
}

impl Document {
    /// The value of the whole text.
    pub fn root(&self) -> Value<'_> {
        Value { doc: self, at: 1 }
    }

    /// The value a JSON Pointer (RFC 6901) names, if there is one.
    pub fn pointer(&self, pointer: &str) -> Option<Value<'_>> {
        let mut scratch = vec![0u8; pointer.len()];
        // SAFETY: live, disjoint buffers with their lengths.
        self.value(unsafe {
            ffi::clever_json_pointer(
                self.tape.as_ptr(), self.words(), self.words(), self.strs.as_ptr(), self.strs.len() as u64,
                pointer.as_ptr(), pointer.len() as u64, scratch.as_mut_ptr(), scratch.len() as u64,
            )
        })
    }

    /// The document as minified JSON.
    pub fn to_json(&self) -> Vec<u8> {
        let mut stack = stack();
        // SAFETY: live, disjoint buffers with their lengths.
        unsafe {
            let mut out = vec![0u8; ffi::clever_json_write_size(self.n) as usize];
            let r = ffi::clever_json_write(
                self.tape.as_ptr(), self.words(), self.words(), self.strs.as_ptr(), self.strs.len() as u64,
                out.as_mut_ptr(), out.len() as u64, stack.as_mut_ptr(), stack.len() as u64,
            );
            out.truncate(check(r).expect("a parsed tape can be written"));
            out
        }
    }

    fn words(&self) -> u64 {
        self.tape.len() as u64
    }

    fn value(&self, r: u64) -> Option<Value<'_>> {
        check(r).ok().map(|at| Value { doc: self, at })
    }

    fn str_at(&self, at: usize) -> &str {
        let i = (self.tape[at] & PAYLOAD) as usize;
        let n = u32::from_le_bytes(self.strs[i..i + 4].try_into().unwrap()) as usize;
        // SAFETY: the parser writes only UTF-8 strings.
        unsafe { std::str::from_utf8_unchecked(&self.strs[i + 4..i + 4 + n]) }
    }

    /// The tape index after the value at `at`.
    fn after(&self, at: usize) -> usize {
        match (self.tape[at] >> 56) as u8 {
            b'{' | b'[' => self.tape[at] as u32 as usize,
            b'l' | b'u' | b'd' => at + 2,
            _ => at + 1,
        }
    }
}

const PAYLOAD: u64 = (1 << 56) - 1;

/// The type of a [`Value`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    Object,
    Array,
    String,
    Number,
    Bool,
    Null,
}

/// One value of a [`Document`].
#[derive(Clone, Copy)]
pub struct Value<'a> {
    doc: &'a Document,
    at: usize,
}

impl<'a> Value<'a> {
    fn tag(self) -> u8 {
        (self.doc.tape[self.at] >> 56) as u8
    }

    pub fn kind(self) -> Kind {
        match self.tag() {
            b'{' => Kind::Object,
            b'[' => Kind::Array,
            b'"' => Kind::String,
            b't' | b'f' => Kind::Bool,
            b'n' => Kind::Null,
            _ => Kind::Number,
        }
    }

    /// The member `key` of an object (the first, if the key repeats).
    pub fn get(self, key: &str) -> Option<Value<'a>> {
        if self.tag() != b'{' {
            return None;
        }
        let d = self.doc;
        // SAFETY: live buffers with their lengths, all read only.
        d.value(unsafe {
            ffi::clever_json_find(
                d.tape.as_ptr(), d.words(), d.words(), d.strs.as_ptr(), d.strs.len() as u64, self.at as u64,
                key.as_ptr(), key.len() as u64,
            )
        })
    }

    /// Element `i` of an array.
    pub fn at(self, i: usize) -> Option<Value<'a>> {
        if self.tag() != b'[' {
            return None;
        }
        let d = self.doc;
        // SAFETY: the tape is live and read only.
        d.value(unsafe {
            ffi::clever_json_index(d.tape.as_ptr(), d.words(), d.words(), self.at as u64, i as u64)
        })
    }

    /// The elements of an array (none for any other value).
    pub fn elements(self) -> impl Iterator<Item = Value<'a>> {
        let (mut at, end) = self.inside(b'[');
        std::iter::from_fn(move || {
            (at < end).then(|| {
                let v = Value { doc: self.doc, at };
                at = self.doc.after(at);
                v
            })
        })
    }

    /// The members of an object in order, repeated keys included (none for any other value).
    pub fn members(self) -> impl Iterator<Item = (&'a str, Value<'a>)> {
        let (mut at, end) = self.inside(b'{');
        std::iter::from_fn(move || {
            (at < end).then(|| {
                let (key, v) = (self.doc.str_at(at), Value { doc: self.doc, at: at + 1 });
                at = self.doc.after(at + 1);
                (key, v)
            })
        })
    }

    fn inside(self, open: u8) -> (usize, usize) {
        if self.tag() == open { (self.at + 1, self.doc.after(self.at) - 1) } else { (0, 0) }
    }

    pub fn as_str(self) -> Option<&'a str> {
        (self.tag() == b'"').then(|| self.doc.str_at(self.at))
    }

    pub fn as_bool(self) -> Option<bool> {
        match self.tag() {
            b't' => Some(true),
            b'f' => Some(false),
            _ => None,
        }
    }

    pub fn is_null(self) -> bool {
        self.tag() == b'n'
    }

    /// An integer in range (not a number written with a fraction or an exponent).
    pub fn as_i64(self) -> Option<i64> {
        (self.tag() == b'l').then(|| self.doc.tape[self.at + 1] as i64)
    }

    /// An integer in range (not a number written with a fraction or an exponent).
    pub fn as_u64(self) -> Option<u64> {
        match self.tag() {
            b'u' => Some(self.doc.tape[self.at + 1]),
            b'l' => u64::try_from(self.doc.tape[self.at + 1] as i64).ok(),
            _ => None,
        }
    }

    /// Any number, as the nearest double.
    pub fn as_f64(self) -> Option<f64> {
        match self.tag() {
            b'l' => Some(self.doc.tape[self.at + 1] as i64 as f64),
            b'u' => Some(self.doc.tape[self.at + 1] as f64),
            b'd' => Some(f64::from_bits(self.doc.tape[self.at + 1])),
            _ => None,
        }
    }
}

impl fmt::Debug for Value<'_> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self.tag() {
            b'{' => f.debug_map().entries(self.members()).finish(),
            b'[' => f.debug_list().entries(self.elements()).finish(),
            b'"' => self.as_str().fmt(f),
            b'l' => self.as_i64().unwrap().fmt(f),
            b'u' => self.as_u64().unwrap().fmt(f),
            b'd' => self.as_f64().unwrap().fmt(f),
            b't' => f.write_str("true"),
            b'f' => f.write_str("false"),
            _ => f.write_str("null"),
        }
    }
}
