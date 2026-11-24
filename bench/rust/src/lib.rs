//! rustls-webpki behind a C ABI (bench/rust/webpki_shim.h), for the differential tests
//! and the benchmarks. Inputs are the same buffers clever-x509's x509_verify takes:
//! concatenated DER certificates (the end entity first, then intermediates) and
//! concatenated DER trust anchors.
use pki_types::{CertificateDer, ServerName, UnixTime};
use std::time::Duration;
use webpki::{anchor_from_trusted_cert, EndEntityCert, KeyUsage, ALL_VERIFICATION_ALGS};

/// Splits a concatenation of DER elements (definite lengths); None if malformed
fn split(mut b: &[u8]) -> Option<Vec<&[u8]>> {
    let mut out = Vec::new();
    while !b.is_empty() {
        if b.len() < 2 { return None; }
        let (hl, cl) = match b[1] {
            l if l < 0x80 => (2usize, l as usize),
            0x81 => (3, *b.get(2)? as usize),
            0x82 => (4, ((*b.get(2)? as usize) << 8) | *b.get(3)? as usize),
            0x83 => (5, ((*b.get(2)? as usize) << 16) | ((*b.get(3)? as usize) << 8) | *b.get(4)? as usize),
            _ => return None,
        };
        let n = hl.checked_add(cl)?;
        if n > b.len() { return None; }
        out.push(&b[..n]);
        b = &b[n..];
    }
    Some(out)
}

unsafe fn slice<'a>(p: *const u8, n: usize) -> &'a [u8] {
    if n == 0 { &[] } else { std::slice::from_raw_parts(p, n) }
}

fn write_err(e: &str, buf: *mut u8, cap: usize) {
    if buf.is_null() || cap == 0 { return; }
    let b = e.as_bytes();
    let n = b.len().min(cap - 1);
    unsafe {
        std::ptr::copy_nonoverlapping(b.as_ptr(), buf, n);
        *buf.add(n) = 0;
    }
}

fn verify(chain: &[u8], anchors: &[u8], host: &[u8], now: u64, purpose: u32) -> Result<(), String> {
    let certs = split(chain).ok_or("BadDer(chain split)")?;
    let roots = split(anchors).ok_or("BadDer(anchors split)")?;
    let ders: Vec<CertificateDer> = certs.iter().map(|c| CertificateDer::from(*c)).collect();
    let root_ders: Vec<CertificateDer> = roots.iter().map(|c| CertificateDer::from(*c)).collect();
    let tas: Vec<_> = root_ders.iter().filter_map(|c| anchor_from_trusted_cert(c).ok()).collect();
    let ee = EndEntityCert::try_from(ders.first().ok_or("no certificate")?).map_err(|e| format!("{e:?}"))?;
    let usage = if purpose == 1 { KeyUsage::client_auth() } else { KeyUsage::server_auth() };
    ee.verify_for_usage(ALL_VERIFICATION_ALGS, &tas, &ders[1..], UnixTime::since_unix_epoch(Duration::from_secs(now)),
        usage, None, None).map_err(|e| format!("{e:?}"))?;
    if !host.is_empty() {
        let name = std::str::from_utf8(host).map_err(|_| "host not UTF-8".to_string())?;
        let sn = ServerName::try_from(name).map_err(|e| format!("InvalidHost({e:?})"))?;
        ee.verify_is_valid_for_subject_name(&sn).map_err(|e| format!("{e:?}"))?;
    }
    Ok(())
}

/// 0 when webpki accepts the path, 1 otherwise (its error's Debug text in err)
#[no_mangle]
pub unsafe extern "C" fn webpki_verify(chain: *const u8, chain_len: usize, anchors: *const u8, anchors_len: usize,
    host: *const u8, host_len: usize, now: u64, purpose: u32, err: *mut u8, err_cap: usize) -> i32 {
    match verify(slice(chain, chain_len), slice(anchors, anchors_len), slice(host, host_len), now, purpose) {
        Ok(()) => { write_err("", err, err_cap); 0 }
        Err(e) => { write_err(&e, err, err_cap); 1 }
    }
}

/// 0 when webpki parses the end-entity certificate
#[no_mangle]
pub unsafe extern "C" fn webpki_parse(cert: *const u8, len: usize) -> i32 {
    let der = CertificateDer::from(slice(cert, len));
    match EndEntityCert::try_from(&der) { Ok(_) => 0, Err(_) => 1 }
}

/// A verifier set up once (anchors parsed and kept, as rustls's RootCertStore keeps them):
/// the benchmark's webpki side. Returns an opaque handle.
pub struct Prepared { anchors: Vec<CertificateDer<'static>> }

#[no_mangle]
pub unsafe extern "C" fn webpki_prepare(anchors: *const u8, anchors_len: usize) -> *mut Prepared {
    let roots = split(slice(anchors, anchors_len)).unwrap_or_default();
    let anchors = roots.iter().map(|c| CertificateDer::from(c.to_vec())).collect();
    Box::into_raw(Box::new(Prepared { anchors }))
}

/// Verify with prepared anchors: the trust anchors are re-derived from the kept DER (as
/// webpki::anchor_from_trusted_cert would be called once by rustls; that conversion is
/// cheap and borrowing, so it is done here to keep the lifetimes simple)
#[no_mangle]
pub unsafe extern "C" fn webpki_verify_prepared(p: *const Prepared, chain: *const u8, chain_len: usize, host: *const u8,
    host_len: usize, now: u64) -> i32 {
    let p = &*p;
    let tas: Vec<_> = p.anchors.iter().filter_map(|c| anchor_from_trusted_cert(c).ok()).collect();
    let Some(certs) = split(slice(chain, chain_len)) else { return 1 };
    let ders: Vec<CertificateDer> = certs.iter().map(|c| CertificateDer::from(*c)).collect();
    let Ok(ee) = EndEntityCert::try_from(&ders[0]) else { return 1 };
    if ee.verify_for_usage(ALL_VERIFICATION_ALGS, &tas, &ders[1..], UnixTime::since_unix_epoch(Duration::from_secs(now)),
        KeyUsage::server_auth(), None, None).is_err() { return 1; }
    if host_len > 0 {
        let Ok(name) = std::str::from_utf8(slice(host, host_len)) else { return 1 };
        let Ok(sn) = ServerName::try_from(name) else { return 1 };
        if ee.verify_is_valid_for_subject_name(&sn).is_err() { return 1; }
    }
    0
}
