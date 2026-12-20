//! C entry points to the Rust references of clever-http's benchmarks and differential
//! fuzzers: httparse 1.10.1 (the HTTP/1 parser of hyper) and h2 0.4.20's HPACK (hyper's
//! HTTP/2; built from h2's own source by build.sh). Results: >= 0 a value, -1 an error,
//! -2 incomplete (httparse's Partial). Spans are offsets into the caller's buffer.

#![allow(clippy::missing_safety_doc)]

mod h2ext;
#[allow(dead_code, unused_imports, clippy::all)]
mod h2hpack;

use bytes::BytesMut;
use h2hpack::{Decoder, Encoder, Header};
use http::header::{HeaderName, HeaderValue};
use http::{Method, StatusCode};
use std::io::Cursor;
use std::mem::MaybeUninit;
use std::slice;

unsafe fn input<'a>(p: *const u8, n: usize) -> &'a [u8] {
    if n == 0 { &[] } else { slice::from_raw_parts(p, n) }
}
unsafe fn output<'a, T>(p: *mut T, n: usize) -> &'a mut [T] {
    if n == 0 { &mut [] } else { slice::from_raw_parts_mut(p, n) }
}
fn off(base: &[u8], s: &[u8]) -> u64 {
    (s.as_ptr() as usize - base.as_ptr() as usize) as u64
}

const MAXH: usize = 128;

/// httparse::Request::parse with `max` header slots. info: method offset, length, path
/// offset, length, minor version, number of headers; hdrs: 4 words per header.
#[no_mangle]
pub unsafe extern "C" fn hp_parse_request(buf: *const u8, len: usize, info: *mut u64, hdrs: *mut u32, max: usize) -> i64 {
    let b = input(buf, len);
    // uninitialized header slots (httparse's own API for this), so a call does not pay for
    // initializing MAXH of them
    let mut headers: [MaybeUninit<httparse::Header<'_>>; MAXH] = [const { MaybeUninit::uninit() }; MAXH];
    let mut req = httparse::Request::new(&mut []);
    match req.parse_with_uninit_headers(b, &mut headers[..max.min(MAXH)]) {
        Ok(httparse::Status::Complete(n)) => {
            let info = output(info, 6);
            let m = req.method.unwrap_or("").as_bytes();
            let p = req.path.unwrap_or("").as_bytes();
            info[0] = off(b, m);
            info[1] = m.len() as u64;
            info[2] = off(b, p);
            info[3] = p.len() as u64;
            info[4] = req.version.unwrap_or(9) as u64;
            info[5] = req.headers.len() as u64;
            let h = output(hdrs, 4 * req.headers.len());
            for (i, x) in req.headers.iter().enumerate() {
                h[4 * i] = off(b, x.name.as_bytes()) as u32;
                h[4 * i + 1] = x.name.len() as u32;
                h[4 * i + 2] = off(b, x.value) as u32;
                h[4 * i + 3] = x.value.len() as u32;
            }
            n as i64
        }
        Ok(httparse::Status::Partial) => -2,
        Err(_) => -1,
    }
}

/// httparse::Response::parse. info: minor version, status code, reason offset, length,
/// number of headers.
#[no_mangle]
pub unsafe extern "C" fn hp_parse_response(buf: *const u8, len: usize, info: *mut u64, hdrs: *mut u32, max: usize) -> i64 {
    let b = input(buf, len);
    let mut headers: [MaybeUninit<httparse::Header<'_>>; MAXH] = [const { MaybeUninit::uninit() }; MAXH];
    let mut res = httparse::Response::new(&mut []);
    match httparse::ParserConfig::default().parse_response_with_uninit_headers(&mut res, b, &mut headers[..max.min(MAXH)]) {
        Ok(httparse::Status::Complete(n)) => {
            let info = output(info, 5);
            let r = res.reason.unwrap_or("").as_bytes();
            info[0] = res.version.unwrap_or(9) as u64;
            info[1] = res.code.unwrap_or(0) as u64;
            info[2] = if r.is_empty() { 0 } else { off(b, r) };
            info[3] = r.len() as u64;
            info[4] = res.headers.len() as u64;
            let h = output(hdrs, 4 * res.headers.len());
            for (i, x) in res.headers.iter().enumerate() {
                h[4 * i] = off(b, x.name.as_bytes()) as u32;
                h[4 * i + 1] = x.name.len() as u32;
                h[4 * i + 2] = off(b, x.value) as u32;
                h[4 * i + 3] = x.value.len() as u32;
            }
            n as i64
        }
        Ok(httparse::Status::Partial) => -2,
        Err(_) => -1,
    }
}

/// A whole chunked body the httparse way: httparse::parse_chunk_size for each chunk-size
/// line, the data copied to dst, CRLF after it, then httparse::parse_headers for the
/// trailer section. Returns the bytes written to dst (the bytes of src read in *consumed).
#[no_mangle]
pub unsafe extern "C" fn hp_chunked_decode(src: *const u8, len: usize, dst: *mut u8, cap: usize, consumed: *mut u64) -> i64 {
    let s = input(src, len);
    let d = output(dst, cap);
    let mut i = 0usize;
    let mut o = 0usize;
    loop {
        match httparse::parse_chunk_size(&s[i..]) {
            Ok(httparse::Status::Complete((n, size))) => {
                i += n;
                if size == 0 {
                    let mut headers = [httparse::EMPTY_HEADER; 32];
                    return match httparse::parse_headers(&s[i..], &mut headers[..]) {
                        Ok(httparse::Status::Complete((n, _))) => {
                            *consumed = (i + n) as u64;
                            o as i64
                        }
                        Ok(httparse::Status::Partial) => -2,
                        Err(_) => -1,
                    };
                }
                let size = size as usize;
                if s.len() - i < size + 2 {
                    return -2;
                }
                if o + size > d.len() {
                    return -1;
                }
                d[o..o + size].copy_from_slice(&s[i..i + size]);
                o += size;
                i += size;
                if &s[i..i + 2] != b"\r\n" {
                    return -1;
                }
                i += 2;
            }
            Ok(httparse::Status::Partial) => return -2,
            Err(_) => return -1,
        }
    }
}

// ---- h2's HPACK -------------------------------------------------------------------------

pub struct H2Dec {
    dec: Decoder,
    buf: BytesMut,
}

#[no_mangle]
pub extern "C" fn h2_decoder_new(size: usize) -> *mut H2Dec {
    let mut dec = Decoder::new(size);
    dec.queue_size_update(size);
    Box::into_raw(Box::new(H2Dec { dec, buf: BytesMut::with_capacity(1 << 16) }))
}

#[no_mangle]
pub unsafe extern "C" fn h2_decoder_free(d: *mut H2Dec) {
    drop(Box::from_raw(d));
}

/// Decodes one header block: the number of fields (names and values copied to out, 4 span
/// words each in hdrs), or -1. The block is copied into the decoder's own BytesMut first
/// (h2 decodes from a frame buffer it owns).
#[no_mangle]
pub unsafe extern "C" fn h2_decode(d: *mut H2Dec, blk: *const u8, len: usize, out: *mut u8, cap: usize, hdrs: *mut u32, maxh: usize) -> i64 {
    let d = &mut *d;
    d.buf.clear();
    d.buf.extend_from_slice(input(blk, len));
    let out = output(out, cap);
    let hd = output(hdrs, 4 * maxh);
    let mut n = 0usize;
    let mut o = 0usize;
    let mut bad = false;
    let mut cur = Cursor::new(&mut d.buf);
    let r = d.dec.decode(&mut cur, |h: Header| {
        let name = h.name();
        let nm = name.as_slice();
        let v = h.value_slice();
        if n >= maxh || o + nm.len() + v.len() > out.len() {
            bad = true;
            return std::ops::ControlFlow::Break(());
        }
        hd[4 * n] = o as u32;
        hd[4 * n + 1] = nm.len() as u32 | if h.is_sensitive() { 0x8000_0000 } else { 0 };
        out[o..o + nm.len()].copy_from_slice(nm);
        o += nm.len();
        hd[4 * n + 2] = o as u32;
        hd[4 * n + 3] = v.len() as u32;
        out[o..o + v.len()].copy_from_slice(v);
        o += v.len();
        n += 1;
        std::ops::ControlFlow::Continue(())
    });
    if r.is_err() || bad { -1 } else { n as i64 }
}

pub struct H2Enc {
    enc: Encoder,
    buf: BytesMut,
}

#[no_mangle]
pub extern "C" fn h2_encoder_new(size: usize) -> *mut H2Enc {
    Box::into_raw(Box::new(H2Enc { enc: Encoder::new(size, 0), buf: BytesMut::with_capacity(1 << 16) }))
}

#[no_mangle]
pub unsafe extern "C" fn h2_encoder_free(e: *mut H2Enc) {
    drop(Box::from_raw(e));
}

/// The h2 header of (name, value): pseudo-headers as h2 represents them, other fields as a
/// HeaderName (lowercase, as HTTP/2 requires) and a HeaderValue; None when h2 refuses it.
fn h2_header(name: &[u8], value: &[u8], sensitive: bool) -> Option<Header<Option<HeaderName>>> {
    let s = || std::str::from_utf8(value).ok().map(|v| h2hpack::BytesStr::from(v));
    Some(match name {
        b":method" => Header::Method(Method::from_bytes(value).ok()?),
        b":scheme" => Header::Scheme(s()?),
        b":path" => Header::Path(s()?),
        b":authority" => Header::Authority(s()?),
        b":status" => Header::Status(StatusCode::from_bytes(value).ok()?),
        _ => {
            let mut v = HeaderValue::from_bytes(value).ok()?;
            v.set_sensitive(sensitive);
            Header::Field { name: Some(HeaderName::from_bytes(name).ok()?), value: v }
        }
    })
}

/// A header list prepared once (the benchmarks encode the same list many times, as a server
/// encodes the HeaderMap it holds): count fields from src's spans; NULL when h2 refuses one.
#[no_mangle]
pub unsafe extern "C" fn h2_prepare(src: *const u8, len: usize, hdrs: *const u32, count: usize) -> *mut Vec<Header<Option<HeaderName>>> {
    let s = input(src, len);
    let h = slice::from_raw_parts(hdrs, 4 * count);
    let mut v = Vec::with_capacity(count);
    for i in 0..count {
        let (no, nl, vo, vl) = (h[4 * i] as usize, (h[4 * i + 1] & 0x7FFF_FFFF) as usize, h[4 * i + 2] as usize, h[4 * i + 3] as usize);
        match h2_header(&s[no..no + nl], &s[vo..vo + vl], h[4 * i + 1] >> 31 != 0) {
            Some(x) => v.push(x),
            None => return std::ptr::null_mut(),
        }
    }
    Box::into_raw(Box::new(v))
}

#[no_mangle]
pub unsafe extern "C" fn h2_prepared_free(p: *mut Vec<Header<Option<HeaderName>>>) {
    drop(Box::from_raw(p));
}

/// Encodes a prepared list (clones of its headers, as h2 encodes a HeaderMap's) into out:
/// the block's length, or -1 when out is too small.
#[no_mangle]
pub unsafe extern "C" fn h2_encode(e: *mut H2Enc, p: *const Vec<Header<Option<HeaderName>>>, out: *mut u8, cap: usize) -> i64 {
    let e = &mut *e;
    e.buf.clear();
    e.enc.encode((*p).iter().cloned(), &mut e.buf);
    if e.buf.len() > cap {
        return -1;
    }
    output(out, cap)[..e.buf.len()].copy_from_slice(&e.buf);
    e.buf.len() as i64
}
