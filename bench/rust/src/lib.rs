use base64::engine::general_purpose::URL_SAFE_NO_PAD;
use base64::Engine;
use coset::iana::{self, EnumI64};
use coset::{CborSerializable, CoseKey, CoseSign1, KeyType, Label, TaggedCborSerializable};
use ed25519_dalek::{Signature as EdSig, Signer as EdSigner, SigningKey as EdSigningKey, Verifier as EdVerifier, VerifyingKey as EdVerifyingKey};
use jsonwebtoken::{Algorithm, DecodingKey, Validation};
use p256::ecdsa::{DerSignature, Signature as EcSig, SigningKey as EcSigningKey, VerifyingKey as EcVerifyingKey};
use serde::Deserialize;
use sha2::{Digest, Sha256};
use std::io::Cursor;
use std::slice;

#[no_mangle]
pub unsafe extern "C" fn rust_cbor_decode(buf: *const u8, len: usize) -> i32 {
    let data = if len == 0 { &[] } else { slice::from_raw_parts(buf, len) };
    let mut cursor = Cursor::new(data);
    match ciborium::de::from_reader::<ciborium::Value, _>(&mut cursor) {
        Ok(_) => {
            if cursor.position() as usize == len {
                0
            } else {
                2 // trailing garbage
            }
        }
        Err(_) => 1,
    }
}

fn validate_ll_item(dec: &mut ciborium_ll::Decoder<&[u8]>, depth: usize) -> Result<(), ()> {
    if depth > 64 {
        return Err(());
    }
    let hdr = dec.pull().map_err(|_| ())?;
    match hdr {
        ciborium_ll::Header::Positive(_)
        | ciborium_ll::Header::Negative(_)
        | ciborium_ll::Header::Float(_)
        | ciborium_ll::Header::Simple(_) => Ok(()),
        ciborium_ll::Header::Bytes(n) => {
            let mut segs = dec.bytes(n);
            let mut scratch = [0u8; 64];
            while let Some(mut seg) = segs.pull().map_err(|_| ())? {
                while seg.pull(&mut scratch).map_err(|_| ())?.is_some() {}
            }
            Ok(())
        }
        ciborium_ll::Header::Text(n) => {
            let mut segs = dec.text(n);
            let mut scratch = [0u8; 64];
            while let Some(mut seg) = segs.pull().map_err(|_| ())? {
                while seg.pull(&mut scratch).map_err(|_| ())?.is_some() {}
            }
            Ok(())
        }
        ciborium_ll::Header::Tag(_) => validate_ll_item(dec, depth + 1),
        ciborium_ll::Header::Array(Some(n)) => {
            for _ in 0..n {
                validate_ll_item(dec, depth + 1)?;
            }
            Ok(())
        }
        ciborium_ll::Header::Map(Some(n)) => {
            for _ in 0..n {
                validate_ll_item(dec, depth + 1)?;
                validate_ll_item(dec, depth + 1)?;
            }
            Ok(())
        }
        _ => Err(()),
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_cbor_validate_ll(buf: *const u8, len: usize) -> i32 {
    let data = if len == 0 { &[] } else { slice::from_raw_parts(buf, len) };
    let mut dec = ciborium_ll::Decoder::from(data);
    if validate_ll_item(&mut dec, 0).is_err() {
        return 1;
    }
    if dec.offset() != len {
        return 2;
    }
    0
}

enum ParsedCoseKey {
    Es256(EcVerifyingKey),
    EdDsa(EdVerifyingKey),
}

fn parse_cose_key(cose_key_bytes: &[u8]) -> Result<ParsedCoseKey, i32> {
    let key = CoseKey::from_slice(cose_key_bytes).map_err(|_| 10)?;
    let mut crv: Option<i64> = None;
    let mut x: Option<&[u8]> = None;
    let mut y: Option<&[u8]> = None;
    for (lbl, val) in &key.params {
        if let Label::Int(n) = lbl {
            match *n {
                -1 => {
                    if let ciborium::Value::Integer(iv) = val {
                        crv = i64::try_from(*iv).ok();
                    }
                }
                -2 => {
                    if let ciborium::Value::Bytes(b) = val {
                        x = Some(b.as_slice());
                    }
                }
                -3 => {
                    if let ciborium::Value::Bytes(b) = val {
                        y = Some(b.as_slice());
                    }
                }
                _ => {}
            }
        }
    }
    match key.kty {
        KeyType::Assigned(iana::KeyType::EC2) => {
            if crv != Some(iana::EllipticCurve::P_256.to_i64()) {
                return Err(11);
            }
            let xb = x.ok_or(12)?;
            let yb = y.ok_or(13)?;
            if xb.len() != 32 || yb.len() != 32 {
                return Err(14);
            }
            let mut sec1 = [0u8; 65];
            sec1[0] = 0x04;
            sec1[1..33].copy_from_slice(xb);
            sec1[33..65].copy_from_slice(yb);
            let vk = EcVerifyingKey::from_sec1_bytes(&sec1).map_err(|_| 15)?;
            Ok(ParsedCoseKey::Es256(vk))
        }
        KeyType::Assigned(iana::KeyType::OKP) => {
            if crv != Some(iana::EllipticCurve::Ed25519.to_i64()) || y.is_some() {
                return Err(16);
            }
            let xb = x.ok_or(17)?;
            let arr: [u8; 32] = xb.try_into().map_err(|_| 18)?;
            let vk = EdVerifyingKey::from_bytes(&arr).map_err(|_| 19)?;
            Ok(ParsedCoseKey::EdDsa(vk))
        }
        _ => Err(20),
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_cose_sign1_verify(
    msg: *const u8,
    msg_len: usize,
    cose_key: *const u8,
    key_len: usize,
    aad: *const u8,
    aad_len: usize,
) -> i32 {
    let msg_s = if msg_len == 0 { &[] } else { slice::from_raw_parts(msg, msg_len) };
    let key_s = if key_len == 0 { &[] } else { slice::from_raw_parts(cose_key, key_len) };
    let aad_s = if aad_len == 0 { &[] } else { slice::from_raw_parts(aad, aad_len) };

    let key = match parse_cose_key(key_s) {
        Ok(k) => k,
        Err(e) => return e,
    };

    let sign1 = if msg_s.first() == Some(&0xd2) {
        match CoseSign1::from_tagged_slice(msg_s) {
            Ok(s) => s,
            Err(_) => return 21,
        }
    } else {
        match CoseSign1::from_slice(msg_s) {
            Ok(s) => s,
            Err(_) => return 22,
        }
    };

    let alg = sign1.protected.header.alg.as_ref();
    let res = sign1.verify_signature(aad_s, |sig, tbs| match (&key, alg) {
        (ParsedCoseKey::Es256(vk), Some(coset::Algorithm::Assigned(iana::Algorithm::ES256))) => {
            let ec_sig = EcSig::from_slice(sig).map_err(|_| ())?;
            vk.verify(tbs, &ec_sig).map_err(|_| ())
        }
        (ParsedCoseKey::EdDsa(vk), Some(coset::Algorithm::Assigned(iana::Algorithm::EdDSA))) => {
            let arr: [u8; 64] = sig.try_into().map_err(|_| ())?;
            let ed_sig = EdSig::from_bytes(&arr);
            vk.verify_strict(tbs, &ed_sig).map_err(|_| ())
        }
        _ => Err(()),
    });

    if res.is_ok() { 0 } else { 23 }
}

#[derive(Debug, Deserialize)]
struct JwtClaims {
    exp: Option<u64>,
    #[allow(dead_code)]
    nbf: Option<u64>,
    #[allow(dead_code)]
    iat: Option<u64>,
    #[allow(dead_code)]
    iss: Option<String>,
    #[allow(dead_code)]
    sub: Option<String>,
}

fn verify_jwt_common(
    token: &str,
    key: &DecodingKey,
    alg: Algorithm,
    now_sec: u64,
    leeway_sec: u64,
    iss: &[u8],
    aud: &[u8],
    ignore_exp: bool,
) -> Result<u64, i32> {
    let mut val = Validation::new(alg);
    val.leeway = leeway_sec;
    val.validate_exp = !ignore_exp;
    val.validate_nbf = true;
    val.required_spec_claims.clear();
    if !iss.is_empty() {
        let s = std::str::from_utf8(iss).map_err(|_| 30)?;
        val.set_issuer(&[s]);
    }
    if !aud.is_empty() {
        let s = std::str::from_utf8(aud).map_err(|_| 31)?;
        val.set_audience(&[s]);
    } else {
        val.validate_aud = false;
    }
    // Note: jsonwebtoken uses SystemTime::now() for exp/nbf unless validate_exp/nbf checked manually.
    // For deterministic timestamp testing against arbitrary `now_sec`, disable wall-clock check and
    // apply the exact same `now_sec` + `leeway_sec` boundary check when now_sec != 0.
    let mut manual_time = false;
    if now_sec != 0 {
        val.validate_exp = false;
        val.validate_nbf = false;
        manual_time = true;
    }
    let data = jsonwebtoken::decode::<JwtClaims>(token, key, &val).map_err(|_| 32)?;
    if manual_time {
        if !ignore_exp {
            if let Some(exp) = data.claims.exp {
                if now_sec >= exp.saturating_add(leeway_sec) {
                    return Err(33);
                }
            }
        }
        if let Some(nbf) = data.claims.nbf {
            if now_sec.saturating_add(leeway_sec) < nbf {
                return Err(34);
            }
        }
    }
    Ok(data.claims.exp.unwrap_or(0))
}

#[no_mangle]
pub unsafe extern "C" fn rust_jwt_verify_hs256(
    token: *const u8,
    token_len: usize,
    secret: *const u8,
    secret_len: usize,
    now_sec: u64,
    leeway_sec: u64,
    iss: *const u8,
    iss_len: usize,
    aud: *const u8,
    aud_len: usize,
    ignore_exp: u64,
    out_exp: *mut u64,
) -> i32 {
    let tok_s = if token_len == 0 { &[] } else { slice::from_raw_parts(token, token_len) };
    let sec_s = if secret_len == 0 { &[] } else { slice::from_raw_parts(secret, secret_len) };
    let iss_s = if iss_len == 0 { &[] } else { slice::from_raw_parts(iss, iss_len) };
    let aud_s = if aud_len == 0 { &[] } else { slice::from_raw_parts(aud, aud_len) };
    let tok_str = match std::str::from_utf8(tok_s) {
        Ok(s) => s,
        Err(_) => return 35,
    };
    let key = DecodingKey::from_secret(sec_s);
    match verify_jwt_common(tok_str, &key, Algorithm::HS256, now_sec, leeway_sec, iss_s, aud_s, ignore_exp != 0) {
        Ok(exp) => {
            if !out_exp.is_null() {
                *out_exp = exp;
            }
            0
        }
        Err(e) => e,
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_jwt_es256_key_new(pub65: *const u8) -> *mut std::ffi::c_void {
    let bytes = slice::from_raw_parts(pub65, 65);
    // Validate point once, then store raw 65-byte uncompressed SEC1 (expected by jsonwebtoken::DecodingKey::from_ec_der)
    if EcVerifyingKey::from_sec1_bytes(bytes).is_err() {
        return std::ptr::null_mut();
    }
    let dk = DecodingKey::from_ec_der(bytes);
    Box::into_raw(Box::new(dk)) as *mut std::ffi::c_void
}

#[no_mangle]
pub unsafe extern "C" fn rust_jwt_es256_key_free(handle: *mut std::ffi::c_void) {
    if !handle.is_null() {
        drop(Box::from_raw(handle as *mut DecodingKey));
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_jwt_verify_es256(
    token: *const u8,
    token_len: usize,
    key_handle: *const std::ffi::c_void,
    now_sec: u64,
    leeway_sec: u64,
    iss: *const u8,
    iss_len: usize,
    aud: *const u8,
    aud_len: usize,
    ignore_exp: u64,
    out_exp: *mut u64,
) -> i32 {
    if key_handle.is_null() {
        return 36;
    }
    let dk = &*(key_handle as *const DecodingKey);
    let tok_s = if token_len == 0 { &[] } else { slice::from_raw_parts(token, token_len) };
    let iss_s = if iss_len == 0 { &[] } else { slice::from_raw_parts(iss, iss_len) };
    let aud_s = if aud_len == 0 { &[] } else { slice::from_raw_parts(aud, aud_len) };
    let tok_str = match std::str::from_utf8(tok_s) {
        Ok(s) => s,
        Err(_) => return 35,
    };
    match verify_jwt_common(tok_str, dk, Algorithm::ES256, now_sec, leeway_sec, iss_s, aud_s, ignore_exp != 0) {
        Ok(exp) => {
            if !out_exp.is_null() {
                *out_exp = exp;
            }
            0
        }
        Err(e) => e,
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_jwt_eddsa_key_new(pub32: *const u8) -> *mut std::ffi::c_void {
    let bytes = slice::from_raw_parts(pub32, 32);
    let dk = DecodingKey::from_ed_der(bytes);
    Box::into_raw(Box::new(dk)) as *mut std::ffi::c_void
}

#[no_mangle]
pub unsafe extern "C" fn rust_jwt_eddsa_key_free(handle: *mut std::ffi::c_void) {
    if !handle.is_null() {
        drop(Box::from_raw(handle as *mut DecodingKey));
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_jwt_verify_eddsa(
    token: *const u8,
    token_len: usize,
    key_handle: *const std::ffi::c_void,
    now_sec: u64,
    leeway_sec: u64,
    iss: *const u8,
    iss_len: usize,
    aud: *const u8,
    aud_len: usize,
    ignore_exp: u64,
    out_exp: *mut u64,
) -> i32 {
    if key_handle.is_null() {
        return 36;
    }
    let dk = &*(key_handle as *const DecodingKey);
    let tok_s = if token_len == 0 { &[] } else { slice::from_raw_parts(token, token_len) };
    let iss_s = if iss_len == 0 { &[] } else { slice::from_raw_parts(iss, iss_len) };
    let aud_s = if aud_len == 0 { &[] } else { slice::from_raw_parts(aud, aud_len) };
    let tok_str = match std::str::from_utf8(tok_s) {
        Ok(s) => s,
        Err(_) => return 35,
    };
    match verify_jwt_common(tok_str, dk, Algorithm::EdDSA, now_sec, leeway_sec, iss_s, aud_s, ignore_exp != 0) {
        Ok(exp) => {
            if !out_exp.is_null() {
                *out_exp = exp;
            }
            0
        }
        Err(e) => e,
    }
}

struct PreparedJwtVerifier {
    key: DecodingKey,
    val: Validation,
    leeway_sec: u64,
    ignore_exp: bool,
}

#[no_mangle]
pub unsafe extern "C" fn rust_jwt_verifier_new(
    alg: u32,
    key_bytes: *const u8,
    key_len: usize,
    leeway_sec: u64,
    iss: *const u8,
    iss_len: usize,
    aud: *const u8,
    aud_len: usize,
    ignore_exp: u64,
) -> *mut std::ffi::c_void {
    let kb = if key_len == 0 { &[] } else { slice::from_raw_parts(key_bytes, key_len) };
    let iss_s = if iss_len == 0 { &[] } else { slice::from_raw_parts(iss, iss_len) };
    let aud_s = if aud_len == 0 { &[] } else { slice::from_raw_parts(aud, aud_len) };

    let (jwt_alg, key) = match alg {
        0 => (Algorithm::HS256, DecodingKey::from_secret(kb)),
        1 => {
            if kb.len() != 65 || EcVerifyingKey::from_sec1_bytes(kb).is_err() {
                return std::ptr::null_mut();
            }
            (Algorithm::ES256, DecodingKey::from_ec_der(kb))
        }
        2 => {
            if kb.len() != 32 {
                return std::ptr::null_mut();
            }
            (Algorithm::EdDSA, DecodingKey::from_ed_der(kb))
        }
        _ => return std::ptr::null_mut(),
    };

    let mut val = Validation::new(jwt_alg);
    val.leeway = leeway_sec;
    val.validate_exp = false; // checked deterministically against now_sec
    val.validate_nbf = false;
    val.required_spec_claims.clear();
    if !iss_s.is_empty() {
        let Ok(s) = std::str::from_utf8(iss_s) else { return std::ptr::null_mut() };
        val.set_issuer(&[s]);
    }
    if !aud_s.is_empty() {
        let Ok(s) = std::str::from_utf8(aud_s) else { return std::ptr::null_mut() };
        val.set_audience(&[s]);
    } else {
        val.validate_aud = false;
    }

    let v = PreparedJwtVerifier {
        key,
        val,
        leeway_sec,
        ignore_exp: ignore_exp != 0,
    };
    Box::into_raw(Box::new(v)) as *mut std::ffi::c_void
}

#[no_mangle]
pub unsafe extern "C" fn rust_jwt_verifier_free(handle: *mut std::ffi::c_void) {
    if !handle.is_null() {
        drop(Box::from_raw(handle as *mut PreparedJwtVerifier));
    }
}

#[no_mangle]
pub unsafe extern "C" fn rust_jwt_verifier_verify(
    handle: *const std::ffi::c_void,
    token: *const u8,
    token_len: usize,
    now_sec: u64,
    out_exp: *mut u64,
) -> i32 {
    if handle.is_null() {
        return 36;
    }
    let v = &*(handle as *const PreparedJwtVerifier);
    let tok_s = if token_len == 0 { &[] } else { slice::from_raw_parts(token, token_len) };
    let Ok(tok_str) = std::str::from_utf8(tok_s) else { return 35 };
    let Ok(data) = jsonwebtoken::decode::<JwtClaims>(tok_str, &v.key, &v.val) else { return 32 };
    if !v.ignore_exp {
        if let Some(exp) = data.claims.exp {
            if now_sec >= exp.saturating_add(v.leeway_sec) {
                return 33;
            }
        }
    }
    if let Some(nbf) = data.claims.nbf {
        if now_sec.saturating_add(v.leeway_sec) < nbf {
            return 34;
        }
    }
    if !out_exp.is_null() {
        *out_exp = data.claims.exp.unwrap_or(0);
    }
    0
}

#[derive(Deserialize)]
struct ClientData {
    #[serde(rename = "type")]
    typ: String,
    challenge: String,
    origin: String,
    #[serde(rename = "crossOrigin")]
    cross_origin: Option<bool>,
}

#[no_mangle]
pub unsafe extern "C" fn rust_webauthn_verify_assertion(
    auth_data: *const u8,
    auth_data_len: usize,
    client_data_json: *const u8,
    client_data_len: usize,
    signature: *const u8,
    sig_len: usize,
    cose_key: *const u8,
    key_len: usize,
    rp_id: *const u8,
    rp_id_len: usize,
    challenge: *const u8,
    challenge_len: usize,
    origin: *const u8,
    origin_len: usize,
    stored_sign_count: u32,
    require_uv: u64,
    out_sign_count: *mut u32,
) -> i32 {
    let ad = if auth_data_len == 0 { &[] } else { slice::from_raw_parts(auth_data, auth_data_len) };
    let cd = if client_data_len == 0 { &[] } else { slice::from_raw_parts(client_data_json, client_data_len) };
    let sig = if sig_len == 0 { &[] } else { slice::from_raw_parts(signature, sig_len) };
    let key_s = if key_len == 0 { &[] } else { slice::from_raw_parts(cose_key, key_len) };
    let rp = if rp_id_len == 0 { &[] } else { slice::from_raw_parts(rp_id, rp_id_len) };
    let chal = if challenge_len == 0 { &[] } else { slice::from_raw_parts(challenge, challenge_len) };
    let orig = if origin_len == 0 { &[] } else { slice::from_raw_parts(origin, origin_len) };

    if ad.len() < 37 {
        return 40;
    }
    let flags = ad[32];
    if (flags & 0x22) != 0 {
        return 41;
    }
    if (flags & 0x10) != 0 && (flags & 0x08) == 0 {
        return 42;
    }
    if (flags & 0x01) == 0 {
        return 43;
    }
    if require_uv != 0 && (flags & 0x04) == 0 {
        return 44;
    }
    let expected_rp_hash = Sha256::digest(rp);
    if &ad[0..32] != expected_rp_hash.as_slice() {
        return 45;
    }
    let sign_count = u32::from_be_bytes([ad[33], ad[34], ad[35], ad[36]]);
    if (stored_sign_count != 0 || sign_count != 0) && sign_count <= stored_sign_count {
        return 46;
    }
    let parsed_cd: ClientData = match serde_json::from_slice(cd) {
        Ok(c) => c,
        Err(_) => return 47,
    };
    if parsed_cd.typ != "webauthn.get" {
        return 48;
    }
    let expected_chal_b64 = URL_SAFE_NO_PAD.encode(chal);
    if parsed_cd.challenge != expected_chal_b64 {
        return 49;
    }
    if parsed_cd.origin.as_bytes() != orig {
        return 50;
    }
    if parsed_cd.cross_origin == Some(true) {
        return 51;
    }
    let key = match parse_cose_key(key_s) {
        Ok(k) => k,
        Err(e) => return e,
    };
    let cd_hash = Sha256::digest(cd);
    let mut signed_data = Vec::with_capacity(ad.len() + 32);
    signed_data.extend_from_slice(ad);
    signed_data.extend_from_slice(&cd_hash);

    match key {
        ParsedCoseKey::Es256(vk) => {
            let der_sig = match DerSignature::from_bytes(sig) {
                Ok(s) => s,
                Err(_) => return 52,
            };
            if vk.verify(&signed_data, &der_sig).is_err() {
                return 53;
            }
        }
        ParsedCoseKey::EdDsa(vk) => {
            let arr: [u8; 64] = match sig.try_into() {
                Ok(a) => a,
                Err(_) => return 54,
            };
            let ed_sig = EdSig::from_bytes(&arr);
            if vk.verify_strict(&signed_data, &ed_sig).is_err() {
                return 55;
            }
        }
    }
    if !out_sign_count.is_null() {
        *out_sign_count = sign_count;
    }
    0
}

#[no_mangle]
pub unsafe extern "C" fn rust_sign_es256_raw(
    sk32: *const u8,
    msg: *const u8,
    msg_len: usize,
    sig64_out: *mut u8,
    pub65_out: *mut u8,
) -> usize {
    let sk_s = slice::from_raw_parts(sk32, 32);
    let msg_s = if msg_len == 0 { &[] } else { slice::from_raw_parts(msg, msg_len) };
    let sk = match EcSigningKey::from_slice(sk_s) {
        Ok(s) => s,
        Err(_) => return 0,
    };
    let vk = sk.verifying_key();
    let pt = vk.to_encoded_point(false);
    slice::from_raw_parts_mut(pub65_out, 65).copy_from_slice(pt.as_bytes());
    let sig: EcSig = sk.sign(msg_s);
    let bytes = sig.to_bytes();
    slice::from_raw_parts_mut(sig64_out, 64).copy_from_slice(&bytes);
    64
}

#[no_mangle]
pub unsafe extern "C" fn rust_sign_es256_der(
    sk32: *const u8,
    msg: *const u8,
    msg_len: usize,
    der_out: *mut u8,
    der_cap: usize,
    pub65_out: *mut u8,
) -> usize {
    let sk_s = slice::from_raw_parts(sk32, 32);
    let msg_s = if msg_len == 0 { &[] } else { slice::from_raw_parts(msg, msg_len) };
    let sk = match EcSigningKey::from_slice(sk_s) {
        Ok(s) => s,
        Err(_) => return 0,
    };
    let vk = sk.verifying_key();
    let pt = vk.to_encoded_point(false);
    slice::from_raw_parts_mut(pub65_out, 65).copy_from_slice(pt.as_bytes());
    let sig: DerSignature = sk.sign(msg_s);
    let bytes = sig.as_bytes();
    if bytes.len() > der_cap {
        return 0;
    }
    slice::from_raw_parts_mut(der_out, bytes.len()).copy_from_slice(bytes);
    bytes.len()
}

#[no_mangle]
pub unsafe extern "C" fn rust_sign_ed25519(
    sk32: *const u8,
    msg: *const u8,
    msg_len: usize,
    sig64_out: *mut u8,
    pub32_out: *mut u8,
) -> usize {
    let sk_arr: [u8; 32] = match slice::from_raw_parts(sk32, 32).try_into() {
        Ok(a) => a,
        Err(_) => return 0,
    };
    let msg_s = if msg_len == 0 { &[] } else { slice::from_raw_parts(msg, msg_len) };
    let sk = EdSigningKey::from_bytes(&sk_arr);
    let vk = sk.verifying_key();
    slice::from_raw_parts_mut(pub32_out, 32).copy_from_slice(vk.as_bytes());
    let sig: EdSig = sk.sign(msg_s);
    slice::from_raw_parts_mut(sig64_out, 64).copy_from_slice(&sig.to_bytes());
    64
}
