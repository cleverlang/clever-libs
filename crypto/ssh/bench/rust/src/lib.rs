//! C entry points to russh 0.65.4 (sshrust.h), all through its own code (bench_shim.rs).
use russh::bench_shim::{channel_data, kexinit, Ciph, Kx};
use std::slice::from_raw_parts as sl;

#[no_mangle]
pub unsafe extern "C" fn rs_kx_new(alg: u32, seed: *const [u8; 32], vc: *const u8, vcn: usize, vs: *const u8, vsn: usize,
    ic: *const u8, icn: usize, is: *const u8, isn: usize) -> *mut Kx {
    Box::into_raw(Box::new(Kx::new(alg, &*seed, sl(vc, vcn), sl(vs, vsn), sl(ic, icn), sl(is, isn))))
}

/// A whole key exchange, both sides: H in h; 1 when both agree and the signature verified.
#[no_mangle]
pub unsafe extern "C" fn rs_kx_full(k: *const Kx, h: *mut [u8; 32]) -> i32 {
    let k = &*k;
    let Ok((st, init)) = k.client_init() else { return 0 };
    let Ok((reply, hs)) = k.server_reply(&init) else { return 0 };
    let Ok(hc) = k.client_finish(st, &reply) else { return 0 };
    (*h).copy_from_slice(&hc);
    (hs == hc) as i32
}

/// The server's side for one client message (msg 30 payload): 1; the reply payload into out.
#[no_mangle]
pub unsafe extern "C" fn rs_kx_server(k: *const Kx, init: *const u8, n: usize, out: *mut u8, outn: *mut usize, h: *mut [u8; 32]) -> i32 {
    let Ok((reply, hs)) = (*k).server_reply(sl(init, n)) else { return 0 };
    std::ptr::copy_nonoverlapping(reply.as_ptr(), out, reply.len());
    *outn = reply.len();
    (*h).copy_from_slice(&hs);
    1
}

#[no_mangle]
pub unsafe extern "C" fn rs_cipher_new(gcm: i32, key: *const u8, iv: *const u8) -> *mut Ciph {
    Box::into_raw(Box::new(Ciph::new(gcm != 0, sl(key, 64), sl(iv, 12))))
}
#[no_mangle]
pub unsafe extern "C" fn rs_seal(c: *mut Ciph, p: *const u8, n: usize, out: *mut *const u8) -> usize {
    let s = (*c).seal(sl(p, n));
    *out = s.as_ptr();
    s.len()
}
#[no_mangle]
pub unsafe extern "C" fn rs_open(c: *mut Ciph, p: *const u8, n: usize, out: *mut *const u8) -> usize {
    match (*c).open(sl(p, n)) {
        Ok(s) => { *out = s.as_ptr(); s.len() }
        Err(_) => usize::MAX,
    }
}
#[no_mangle]
pub unsafe extern "C" fn rs_reset(c: *mut Ciph) { (*c).reset() }

#[no_mangle]
pub unsafe extern "C" fn rs_kexinit(p: *const u8, n: usize) -> i32 {
    match kexinit(sl(p, n), &russh::Preferred::DEFAULT) { Ok(v) => v as i32, Err(_) => -1 }
}
#[no_mangle]
pub unsafe extern "C" fn rs_channel_data(p: *const u8, n: usize) -> usize {
    match channel_data(sl(p, n)) { Ok((c, l)) => c as usize + l, Err(_) => usize::MAX }
}
/// russh::keys::decode_secret_key: 1 and the 32-byte seed when it is an ed25519 key
#[no_mangle]
pub unsafe extern "C" fn rs_keyfile(p: *const u8, n: usize, seed: *mut [u8; 32]) -> i32 {
    let Ok(text) = std::str::from_utf8(sl(p, n)) else { return 0 };
    let Ok(key) = russh::keys::decode_secret_key(text, None) else { return 0 };
    match key.key_data().ed25519() { Some(k) => { (*seed).copy_from_slice(&k.private.to_bytes()); 1 } None => 0 }
}
