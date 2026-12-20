//! C ABI staticlib wrapping:
//! - RustCrypto `ml-kem` 0.3.4 (ML-KEM-768, ML-KEM-1024)
//! - RustCrypto `ml-dsa` 0.1.2 (ML-DSA-44, ML-DSA-65, ML-DSA-87)
//! - Cryspen `libcrux-ml-kem` 0.0.11 (ML-KEM-768, ML-KEM-1024; NEON SIMD128 on aarch64)
//!
//! All functions return `0` on success and `-1` on error, except predicates
//! (`*_ek_check`, `*_dk_check`, `*_verify*`), which return `1` for valid/pass,
//! `0` for invalid/fail, and `-1` on null pointer / invalid argument length.

#![allow(deprecated)] // FIPS 203/204 ACVP vectors & wire APIs use expanded dk/sk formats.
#![allow(clippy::missing_safety_doc)]

use core::convert::Infallible;
use core::slice;

use ml_dsa::{
    signature::rand_core::{TryCryptoRng, TryRng},
    B32 as DsaB32, EncodedSignature, EncodedVerifyingKey, ExpandedSigningKey,
    ExpandedSigningKeyBytes, Keypair, MlDsa44, MlDsa65, MlDsa87, Signature,
    SigningKey, VerifyingKey,
};
use ml_kem::{
    kem::{Decapsulate, KeyExport},
    DecapsulationKey, EncapsulationKey, ExpandedKeyEncoding, MlKem1024, MlKem768,
};

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

#[inline]
fn fill_os_random(buf: &mut [u8]) -> Result<(), ()> {
    getrandom::fill(buf).map_err(|_| ())
}

/// Deterministic 32-byte RNG adapter used only to feed ACVP `rnd` into
/// `ml_dsa::ExpandedSigningKey::sign_mu_randomized`.
struct Fixed32Rng([u8; 32]);

impl TryRng for Fixed32Rng {
    type Error = Infallible;

    fn try_next_u32(&mut self) -> Result<u32, Self::Error> {
        Ok(u32::from_le_bytes([
            self.0[0], self.0[1], self.0[2], self.0[3],
        ]))
    }

    fn try_next_u64(&mut self) -> Result<u64, Self::Error> {
        Ok(u64::from_le_bytes([
            self.0[0], self.0[1], self.0[2], self.0[3], self.0[4], self.0[5], self.0[6], self.0[7],
        ]))
    }

    fn try_fill_bytes(&mut self, dst: &mut [u8]) -> Result<(), Self::Error> {
        let n = dst.len().min(32);
        dst[..n].copy_from_slice(&self.0[..n]);
        Ok(())
    }
}

impl TryCryptoRng for Fixed32Rng {}

#[inline]
unsafe fn slice_from_raw<'a>(ptr: *const u8, len: usize) -> Result<&'a [u8], ()> {
    if len == 0 {
        Ok(&[])
    } else if ptr.is_null() {
        Err(())
    } else {
        Ok(slice::from_raw_parts(ptr, len))
    }
}

// ---------------------------------------------------------------------------
// RustCrypto ml-kem (ML-KEM-768, ML-KEM-1024)
// ---------------------------------------------------------------------------

macro_rules! impl_rustcrypto_mlkem {
    (
        $param:ty,
        $ek_len:expr,
        $dk_len:expr,
        $ct_len:expr,
        $keygen_internal:ident,
        $keygen:ident,
        $encaps_internal:ident,
        $encaps:ident,
        $decaps:ident,
        $ek_check:ident,
        $dk_check:ident,
        $ek_new:ident,
        $ek_free:ident,
        $ek_encaps_internal:ident,
        $ek_encaps:ident,
        $dk_new:ident,
        $dk_free:ident,
        $dk_decaps:ident
    ) => {
        #[no_mangle]
        pub unsafe extern "C" fn $keygen_internal(
            d: *const u8,
            z: *const u8,
            ek_out: *mut u8,
            dk_out: *mut u8,
        ) -> i32 {
            if d.is_null() || z.is_null() || ek_out.is_null() || dk_out.is_null() {
                return -1;
            }
            let mut seed = [0u8; 64];
            seed[..32].copy_from_slice(slice::from_raw_parts(d, 32));
            seed[32..].copy_from_slice(slice::from_raw_parts(z, 32));

            let dk = DecapsulationKey::<$param>::from_seed(seed.into());
            let ek_bytes = dk.encapsulation_key().to_bytes();
            let dk_bytes = dk.to_expanded_bytes();
            slice::from_raw_parts_mut(ek_out, $ek_len).copy_from_slice(ek_bytes.as_slice());
            slice::from_raw_parts_mut(dk_out, $dk_len).copy_from_slice(dk_bytes.as_slice());
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $keygen(ek_out: *mut u8, dk_out: *mut u8) -> i32 {
            if ek_out.is_null() || dk_out.is_null() {
                return -1;
            }
            let mut seed = [0u8; 64];
            if fill_os_random(&mut seed).is_err() {
                return -1;
            }
            let dk = DecapsulationKey::<$param>::from_seed(seed.into());
            let ek_bytes = dk.encapsulation_key().to_bytes();
            let dk_bytes = dk.to_expanded_bytes();
            slice::from_raw_parts_mut(ek_out, $ek_len).copy_from_slice(ek_bytes.as_slice());
            slice::from_raw_parts_mut(dk_out, $dk_len).copy_from_slice(dk_bytes.as_slice());
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $encaps_internal(
            ek: *const u8,
            m: *const u8,
            ct_out: *mut u8,
            ss_out: *mut u8,
        ) -> i32 {
            if ek.is_null() || m.is_null() || ct_out.is_null() || ss_out.is_null() {
                return -1;
            }
            let ek_slice = slice::from_raw_parts(ek, $ek_len);
            let Ok(ek_arr) = ek_slice.try_into() else {
                return -1;
            };
            let Ok(ek_obj) = EncapsulationKey::<$param>::new(ek_arr) else {
                return -1;
            };
            let mut m_arr = [0u8; 32];
            m_arr.copy_from_slice(slice::from_raw_parts(m, 32));
            let (ct, ss) = ek_obj.encapsulate_deterministic(&m_arr.into());
            slice::from_raw_parts_mut(ct_out, $ct_len).copy_from_slice(ct.as_slice());
            slice::from_raw_parts_mut(ss_out, 32).copy_from_slice(ss.as_slice());
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $encaps(
            ek: *const u8,
            ct_out: *mut u8,
            ss_out: *mut u8,
        ) -> i32 {
            if ek.is_null() || ct_out.is_null() || ss_out.is_null() {
                return -1;
            }
            let mut m = [0u8; 32];
            if fill_os_random(&mut m).is_err() {
                return -1;
            }
            $encaps_internal(ek, m.as_ptr(), ct_out, ss_out)
        }

        #[no_mangle]
        pub unsafe extern "C" fn $decaps(
            dk: *const u8,
            ct: *const u8,
            ss_out: *mut u8,
        ) -> i32 {
            if dk.is_null() || ct.is_null() || ss_out.is_null() {
                return -1;
            }
            let dk_slice = slice::from_raw_parts(dk, $dk_len);
            let Ok(dk_arr) = dk_slice.try_into() else {
                return -1;
            };
            let Ok(dk_obj) = DecapsulationKey::<$param>::from_expanded(dk_arr) else {
                return -1;
            };
            let ct_slice = slice::from_raw_parts(ct, $ct_len);
            let Ok(ct_arr): Result<&ml_kem::Ciphertext<$param>, _> = ct_slice.try_into() else {
                return -1;
            };
            let ss = dk_obj.decapsulate(ct_arr);
            slice::from_raw_parts_mut(ss_out, 32).copy_from_slice(ss.as_slice());
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $ek_check(ek: *const u8) -> i32 {
            if ek.is_null() {
                return -1;
            }
            let ek_slice = slice::from_raw_parts(ek, $ek_len);
            let Ok(ek_arr) = ek_slice.try_into() else {
                return 0;
            };
            if EncapsulationKey::<$param>::new(ek_arr).is_ok() {
                1
            } else {
                0
            }
        }

        #[no_mangle]
        pub unsafe extern "C" fn $dk_check(dk: *const u8) -> i32 {
            if dk.is_null() {
                return -1;
            }
            let dk_slice = slice::from_raw_parts(dk, $dk_len);
            let Ok(dk_arr) = dk_slice.try_into() else {
                return 0;
            };
            if DecapsulationKey::<$param>::from_expanded(dk_arr).is_ok() {
                1
            } else {
                0
            }
        }

        // Pre-parsed handle API for benchmarks separating key deserialization from operation.
        #[no_mangle]
        pub unsafe extern "C" fn $ek_new(ek: *const u8) -> *mut core::ffi::c_void {
            if ek.is_null() {
                return core::ptr::null_mut();
            }
            let ek_slice = slice::from_raw_parts(ek, $ek_len);
            let Ok(ek_arr) = ek_slice.try_into() else {
                return core::ptr::null_mut();
            };
            match EncapsulationKey::<$param>::new(ek_arr) {
                Ok(obj) => Box::into_raw(Box::new(obj)).cast(),
                Err(_) => core::ptr::null_mut(),
            }
        }

        #[no_mangle]
        pub unsafe extern "C" fn $ek_free(handle: *mut core::ffi::c_void) {
            if !handle.is_null() {
                drop(Box::from_raw(handle.cast::<EncapsulationKey<$param>>()));
            }
        }

        #[no_mangle]
        pub unsafe extern "C" fn $ek_encaps_internal(
            handle: *const core::ffi::c_void,
            m: *const u8,
            ct_out: *mut u8,
            ss_out: *mut u8,
        ) -> i32 {
            if handle.is_null() || m.is_null() || ct_out.is_null() || ss_out.is_null() {
                return -1;
            }
            let ek_obj = &*handle.cast::<EncapsulationKey<$param>>();
            let mut m_arr = [0u8; 32];
            m_arr.copy_from_slice(slice::from_raw_parts(m, 32));
            let (ct, ss) = ek_obj.encapsulate_deterministic(&m_arr.into());
            slice::from_raw_parts_mut(ct_out, $ct_len).copy_from_slice(ct.as_slice());
            slice::from_raw_parts_mut(ss_out, 32).copy_from_slice(ss.as_slice());
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $ek_encaps(
            handle: *const core::ffi::c_void,
            ct_out: *mut u8,
            ss_out: *mut u8,
        ) -> i32 {
            if handle.is_null() || ct_out.is_null() || ss_out.is_null() {
                return -1;
            }
            let mut m = [0u8; 32];
            if fill_os_random(&mut m).is_err() {
                return -1;
            }
            $ek_encaps_internal(handle, m.as_ptr(), ct_out, ss_out)
        }

        #[no_mangle]
        pub unsafe extern "C" fn $dk_new(dk: *const u8) -> *mut core::ffi::c_void {
            if dk.is_null() {
                return core::ptr::null_mut();
            }
            let dk_slice = slice::from_raw_parts(dk, $dk_len);
            let Ok(dk_arr) = dk_slice.try_into() else {
                return core::ptr::null_mut();
            };
            match DecapsulationKey::<$param>::from_expanded(dk_arr) {
                Ok(obj) => Box::into_raw(Box::new(obj)).cast(),
                Err(_) => core::ptr::null_mut(),
            }
        }

        #[no_mangle]
        pub unsafe extern "C" fn $dk_free(handle: *mut core::ffi::c_void) {
            if !handle.is_null() {
                drop(Box::from_raw(handle.cast::<DecapsulationKey<$param>>()));
            }
        }

        #[no_mangle]
        pub unsafe extern "C" fn $dk_decaps(
            handle: *const core::ffi::c_void,
            ct: *const u8,
            ss_out: *mut u8,
        ) -> i32 {
            if handle.is_null() || ct.is_null() || ss_out.is_null() {
                return -1;
            }
            let dk_obj = &*handle.cast::<DecapsulationKey<$param>>();
            let ct_slice = slice::from_raw_parts(ct, $ct_len);
            let Ok(ct_arr): Result<&ml_kem::Ciphertext<$param>, _> = ct_slice.try_into() else {
                return -1;
            };
            let ss = dk_obj.decapsulate(ct_arr);
            slice::from_raw_parts_mut(ss_out, 32).copy_from_slice(ss.as_slice());
            0
        }
    };
}

impl_rustcrypto_mlkem!(
    MlKem768,
    1184,
    2400,
    1088,
    rustcrypto_mlkem768_keygen_internal,
    rustcrypto_mlkem768_keygen,
    rustcrypto_mlkem768_encaps_internal,
    rustcrypto_mlkem768_encaps,
    rustcrypto_mlkem768_decaps,
    rustcrypto_mlkem768_ek_check,
    rustcrypto_mlkem768_dk_check,
    rustcrypto_mlkem768_ek_new,
    rustcrypto_mlkem768_ek_free,
    rustcrypto_mlkem768_ek_encaps_internal,
    rustcrypto_mlkem768_ek_encaps,
    rustcrypto_mlkem768_dk_new,
    rustcrypto_mlkem768_dk_free,
    rustcrypto_mlkem768_dk_decaps
);

impl_rustcrypto_mlkem!(
    MlKem1024,
    1568,
    3168,
    1568,
    rustcrypto_mlkem1024_keygen_internal,
    rustcrypto_mlkem1024_keygen,
    rustcrypto_mlkem1024_encaps_internal,
    rustcrypto_mlkem1024_encaps,
    rustcrypto_mlkem1024_decaps,
    rustcrypto_mlkem1024_ek_check,
    rustcrypto_mlkem1024_dk_check,
    rustcrypto_mlkem1024_ek_new,
    rustcrypto_mlkem1024_ek_free,
    rustcrypto_mlkem1024_ek_encaps_internal,
    rustcrypto_mlkem1024_ek_encaps,
    rustcrypto_mlkem1024_dk_new,
    rustcrypto_mlkem1024_dk_free,
    rustcrypto_mlkem1024_dk_decaps
);

// ---------------------------------------------------------------------------
// libcrux-ml-kem 0.0.11 (ML-KEM-768, ML-KEM-1024)
// ---------------------------------------------------------------------------

macro_rules! impl_libcrux_mlkem {
    (
        $modpath:path,
        $pk_ty:ident,
        $sk_ty:ident,
        $ct_ty:ident,
        $ek_len:expr,
        $dk_len:expr,
        $ct_len:expr,
        $keygen_internal:ident,
        $keygen:ident,
        $encaps_internal:ident,
        $encaps:ident,
        $decaps:ident,
        $ek_check:ident,
        $dk_check:ident
    ) => {
        #[no_mangle]
        pub unsafe extern "C" fn $keygen_internal(
            d: *const u8,
            z: *const u8,
            ek_out: *mut u8,
            dk_out: *mut u8,
        ) -> i32 {
            use $modpath as m;
            if d.is_null() || z.is_null() || ek_out.is_null() || dk_out.is_null() {
                return -1;
            }
            let mut rand64 = [0u8; 64];
            rand64[..32].copy_from_slice(slice::from_raw_parts(d, 32));
            rand64[32..].copy_from_slice(slice::from_raw_parts(z, 32));
            let kp = m::generate_key_pair(rand64);
            slice::from_raw_parts_mut(ek_out, $ek_len).copy_from_slice(kp.public_key().as_slice());
            slice::from_raw_parts_mut(dk_out, $dk_len).copy_from_slice(kp.private_key().as_slice());
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $keygen(ek_out: *mut u8, dk_out: *mut u8) -> i32 {
            use $modpath as m;
            if ek_out.is_null() || dk_out.is_null() {
                return -1;
            }
            let mut rand64 = [0u8; 64];
            if fill_os_random(&mut rand64).is_err() {
                return -1;
            }
            let kp = m::generate_key_pair(rand64);
            slice::from_raw_parts_mut(ek_out, $ek_len).copy_from_slice(kp.public_key().as_slice());
            slice::from_raw_parts_mut(dk_out, $dk_len).copy_from_slice(kp.private_key().as_slice());
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $encaps_internal(
            ek: *const u8,
            m_seed: *const u8,
            ct_out: *mut u8,
            ss_out: *mut u8,
        ) -> i32 {
            use $modpath as m;
            if ek.is_null() || m_seed.is_null() || ct_out.is_null() || ss_out.is_null() {
                return -1;
            }
            let mut ek_buf = [0u8; $ek_len];
            ek_buf.copy_from_slice(slice::from_raw_parts(ek, $ek_len));
            let pk = m::$pk_ty::from(ek_buf);
            if !m::validate_public_key(&pk) {
                return -1;
            }
            let mut rand32 = [0u8; 32];
            rand32.copy_from_slice(slice::from_raw_parts(m_seed, 32));
            let (ct, ss) = m::encapsulate(&pk, rand32);
            slice::from_raw_parts_mut(ct_out, $ct_len).copy_from_slice(ct.as_slice());
            slice::from_raw_parts_mut(ss_out, 32).copy_from_slice(&ss);
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $encaps(
            ek: *const u8,
            ct_out: *mut u8,
            ss_out: *mut u8,
        ) -> i32 {
            if ek.is_null() || ct_out.is_null() || ss_out.is_null() {
                return -1;
            }
            let mut rand32 = [0u8; 32];
            if fill_os_random(&mut rand32).is_err() {
                return -1;
            }
            $encaps_internal(ek, rand32.as_ptr(), ct_out, ss_out)
        }

        #[no_mangle]
        pub unsafe extern "C" fn $decaps(
            dk: *const u8,
            ct: *const u8,
            ss_out: *mut u8,
        ) -> i32 {
            use $modpath as m;
            if dk.is_null() || ct.is_null() || ss_out.is_null() {
                return -1;
            }
            let mut dk_buf = [0u8; $dk_len];
            dk_buf.copy_from_slice(slice::from_raw_parts(dk, $dk_len));
            let mut ct_buf = [0u8; $ct_len];
            ct_buf.copy_from_slice(slice::from_raw_parts(ct, $ct_len));
            let sk = m::$sk_ty::from(dk_buf);
            let ct_obj = m::$ct_ty::from(ct_buf);
            let ss = m::decapsulate(&sk, &ct_obj);
            slice::from_raw_parts_mut(ss_out, 32).copy_from_slice(&ss);
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $ek_check(ek: *const u8) -> i32 {
            use $modpath as m;
            if ek.is_null() {
                return -1;
            }
            let mut ek_buf = [0u8; $ek_len];
            ek_buf.copy_from_slice(slice::from_raw_parts(ek, $ek_len));
            let pk = m::$pk_ty::from(ek_buf);
            if m::validate_public_key(&pk) { 1 } else { 0 }
        }

        #[no_mangle]
        pub unsafe extern "C" fn $dk_check(dk: *const u8) -> i32 {
            use $modpath as m;
            if dk.is_null() {
                return -1;
            }
            let mut dk_buf = [0u8; $dk_len];
            dk_buf.copy_from_slice(slice::from_raw_parts(dk, $dk_len));
            let sk = m::$sk_ty::from(dk_buf);
            let dummy_ct = m::$ct_ty::from([0u8; $ct_len]);
            if m::validate_private_key(&sk, &dummy_ct) { 1 } else { 0 }
        }
    };
}

impl_libcrux_mlkem!(
    libcrux_ml_kem::mlkem768,
    MlKem768PublicKey,
    MlKem768PrivateKey,
    MlKem768Ciphertext,
    1184,
    2400,
    1088,
    libcrux_mlkem768_keygen_internal,
    libcrux_mlkem768_keygen,
    libcrux_mlkem768_encaps_internal,
    libcrux_mlkem768_encaps,
    libcrux_mlkem768_decaps,
    libcrux_mlkem768_ek_check,
    libcrux_mlkem768_dk_check
);

impl_libcrux_mlkem!(
    libcrux_ml_kem::mlkem1024,
    MlKem1024PublicKey,
    MlKem1024PrivateKey,
    MlKem1024Ciphertext,
    1568,
    3168,
    1568,
    libcrux_mlkem1024_keygen_internal,
    libcrux_mlkem1024_keygen,
    libcrux_mlkem1024_encaps_internal,
    libcrux_mlkem1024_encaps,
    libcrux_mlkem1024_decaps,
    libcrux_mlkem1024_ek_check,
    libcrux_mlkem1024_dk_check
);

// ---------------------------------------------------------------------------
// RustCrypto ml-dsa 0.1.2 (ML-DSA-44, ML-DSA-65, ML-DSA-87)
// ---------------------------------------------------------------------------

macro_rules! impl_rustcrypto_mldsa {
    (
        $param:ty,
        $pk_len:expr,
        $sk_len:expr,
        $sig_len:expr,
        $keygen_internal:ident,
        $keygen:ident,
        $sign_internal:ident,
        $sign_deterministic:ident,
        $sign_hedged:ident,
        $sign:ident,
        $sign_mu:ident,
        $verify_internal:ident,
        $verify:ident,
        $verify_mu:ident,
        $sk_new:ident,
        $sk_free:ident,
        $sk_sign_deterministic:ident,
        $sk_sign:ident,
        $pk_new:ident,
        $pk_free:ident,
        $pk_verify:ident
    ) => {
        #[no_mangle]
        pub unsafe extern "C" fn $keygen_internal(
            seed: *const u8,
            pk_out: *mut u8,
            sk_out: *mut u8,
        ) -> i32 {
            if seed.is_null() || pk_out.is_null() || sk_out.is_null() {
                return -1;
            }
            let mut seed_arr = [0u8; 32];
            seed_arr.copy_from_slice(slice::from_raw_parts(seed, 32));
            let kp = SigningKey::<$param>::from_seed(&seed_arr.into());
            let pk_bytes = kp.verifying_key().encode();
            let sk_bytes = kp.expanded_key().to_expanded();
            slice::from_raw_parts_mut(pk_out, $pk_len).copy_from_slice(pk_bytes.as_slice());
            slice::from_raw_parts_mut(sk_out, $sk_len).copy_from_slice(sk_bytes.as_slice());
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $keygen(pk_out: *mut u8, sk_out: *mut u8) -> i32 {
            if pk_out.is_null() || sk_out.is_null() {
                return -1;
            }
            let mut seed = [0u8; 32];
            if fill_os_random(&mut seed).is_err() {
                return -1;
            }
            $keygen_internal(seed.as_ptr(), pk_out, sk_out)
        }

        #[no_mangle]
        pub unsafe extern "C" fn $sign_internal(
            sk: *const u8,
            msg: *const u8,
            msg_len: usize,
            rnd: *const u8,
            sig_out: *mut u8,
        ) -> i32 {
            if sk.is_null() || rnd.is_null() || sig_out.is_null() {
                return -1;
            }
            let Ok(msg_slice) = slice_from_raw(msg, msg_len) else {
                return -1;
            };
            let sk_slice = slice::from_raw_parts(sk, $sk_len);
            let Ok(sk_arr): Result<&ExpandedSigningKeyBytes<$param>, _> = sk_slice.try_into()
            else {
                return -1;
            };
            let expanded = ExpandedSigningKey::<$param>::from_expanded(sk_arr);
            let mut rnd_arr = [0u8; 32];
            rnd_arr.copy_from_slice(slice::from_raw_parts(rnd, 32));
            let rnd_b32: DsaB32 = rnd_arr.into();
            let sig = expanded.sign_internal(&[msg_slice], &rnd_b32);
            let sig_bytes = sig.encode();
            slice::from_raw_parts_mut(sig_out, $sig_len).copy_from_slice(sig_bytes.as_slice());
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $sign_deterministic(
            sk: *const u8,
            msg: *const u8,
            msg_len: usize,
            ctx: *const u8,
            ctx_len: usize,
            sig_out: *mut u8,
        ) -> i32 {
            if sk.is_null() || sig_out.is_null() || ctx_len > 255 {
                return -1;
            }
            let Ok(msg_slice) = slice_from_raw(msg, msg_len) else {
                return -1;
            };
            let Ok(ctx_slice) = slice_from_raw(ctx, ctx_len) else {
                return -1;
            };
            let sk_slice = slice::from_raw_parts(sk, $sk_len);
            let Ok(sk_arr): Result<&ExpandedSigningKeyBytes<$param>, _> = sk_slice.try_into()
            else {
                return -1;
            };
            let expanded = ExpandedSigningKey::<$param>::from_expanded(sk_arr);
            let Ok(sig) = expanded.sign_deterministic(msg_slice, ctx_slice) else {
                return -1;
            };
            let sig_bytes = sig.encode();
            slice::from_raw_parts_mut(sig_out, $sig_len).copy_from_slice(sig_bytes.as_slice());
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $sign_hedged(
            sk: *const u8,
            msg: *const u8,
            msg_len: usize,
            ctx: *const u8,
            ctx_len: usize,
            rnd: *const u8,
            sig_out: *mut u8,
        ) -> i32 {
            if sk.is_null() || rnd.is_null() || sig_out.is_null() || ctx_len > 255 {
                return -1;
            }
            let Ok(msg_slice) = slice_from_raw(msg, msg_len) else {
                return -1;
            };
            let Ok(ctx_slice) = slice_from_raw(ctx, ctx_len) else {
                return -1;
            };
            let sk_slice = slice::from_raw_parts(sk, $sk_len);
            let Ok(sk_arr): Result<&ExpandedSigningKeyBytes<$param>, _> = sk_slice.try_into()
            else {
                return -1;
            };
            let expanded = ExpandedSigningKey::<$param>::from_expanded(sk_arr);
            let mut rnd_arr = [0u8; 32];
            rnd_arr.copy_from_slice(slice::from_raw_parts(rnd, 32));
            let rnd_b32: DsaB32 = rnd_arr.into();
            let prefix = [0u8, ctx_len as u8];
            let sig = expanded.sign_internal(&[&prefix, ctx_slice, msg_slice], &rnd_b32);
            let sig_bytes = sig.encode();
            slice::from_raw_parts_mut(sig_out, $sig_len).copy_from_slice(sig_bytes.as_slice());
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $sign(
            sk: *const u8,
            msg: *const u8,
            msg_len: usize,
            ctx: *const u8,
            ctx_len: usize,
            sig_out: *mut u8,
        ) -> i32 {
            let mut rnd = [0u8; 32];
            if fill_os_random(&mut rnd).is_err() {
                return -1;
            }
            $sign_hedged(sk, msg, msg_len, ctx, ctx_len, rnd.as_ptr(), sig_out)
        }

        #[no_mangle]
        pub unsafe extern "C" fn $sign_mu(
            sk: *const u8,
            mu: *const u8,
            rnd: *const u8,
            sig_out: *mut u8,
        ) -> i32 {
            if sk.is_null() || mu.is_null() || rnd.is_null() || sig_out.is_null() {
                return -1;
            }
            let sk_slice = slice::from_raw_parts(sk, $sk_len);
            let Ok(sk_arr): Result<&ExpandedSigningKeyBytes<$param>, _> = sk_slice.try_into()
            else {
                return -1;
            };
            let expanded = ExpandedSigningKey::<$param>::from_expanded(sk_arr);
            let mut mu_arr = [0u8; 64];
            mu_arr.copy_from_slice(slice::from_raw_parts(mu, 64));
            let mut rnd_arr = [0u8; 32];
            rnd_arr.copy_from_slice(slice::from_raw_parts(rnd, 32));
            let mut rng = Fixed32Rng(rnd_arr);
            let Ok(sig) = expanded.sign_mu_randomized(&mu_arr.into(), &mut rng) else {
                return -1;
            };
            let sig_bytes = sig.encode();
            slice::from_raw_parts_mut(sig_out, $sig_len).copy_from_slice(sig_bytes.as_slice());
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $verify_internal(
            pk: *const u8,
            msg: *const u8,
            msg_len: usize,
            sig: *const u8,
        ) -> i32 {
            if pk.is_null() || sig.is_null() {
                return -1;
            }
            let Ok(msg_slice) = slice_from_raw(msg, msg_len) else {
                return -1;
            };
            let pk_slice = slice::from_raw_parts(pk, $pk_len);
            let Ok(pk_arr): Result<&EncodedVerifyingKey<$param>, _> = pk_slice.try_into() else {
                return 0;
            };
            let sig_slice = slice::from_raw_parts(sig, $sig_len);
            let Ok(sig_arr): Result<&EncodedSignature<$param>, _> = sig_slice.try_into() else {
                return 0;
            };
            let Some(sig_obj) = Signature::<$param>::decode(sig_arr) else {
                return 0;
            };
            let vk = VerifyingKey::<$param>::decode(pk_arr);
            if vk.verify_internal(msg_slice, &sig_obj) { 1 } else { 0 }
        }

        #[no_mangle]
        pub unsafe extern "C" fn $verify(
            pk: *const u8,
            msg: *const u8,
            msg_len: usize,
            ctx: *const u8,
            ctx_len: usize,
            sig: *const u8,
        ) -> i32 {
            if pk.is_null() || sig.is_null() {
                return -1;
            }
            if ctx_len > 255 {
                return 0;
            }
            let Ok(msg_slice) = slice_from_raw(msg, msg_len) else {
                return -1;
            };
            let Ok(ctx_slice) = slice_from_raw(ctx, ctx_len) else {
                return -1;
            };
            let pk_slice = slice::from_raw_parts(pk, $pk_len);
            let Ok(pk_arr): Result<&EncodedVerifyingKey<$param>, _> = pk_slice.try_into() else {
                return 0;
            };
            let sig_slice = slice::from_raw_parts(sig, $sig_len);
            let Ok(sig_arr): Result<&EncodedSignature<$param>, _> = sig_slice.try_into() else {
                return 0;
            };
            let Some(sig_obj) = Signature::<$param>::decode(sig_arr) else {
                return 0;
            };
            let vk = VerifyingKey::<$param>::decode(pk_arr);
            if vk.verify_with_context(msg_slice, ctx_slice, &sig_obj) {
                1
            } else {
                0
            }
        }

        #[no_mangle]
        pub unsafe extern "C" fn $verify_mu(
            pk: *const u8,
            mu: *const u8,
            sig: *const u8,
        ) -> i32 {
            if pk.is_null() || mu.is_null() || sig.is_null() {
                return -1;
            }
            let pk_slice = slice::from_raw_parts(pk, $pk_len);
            let Ok(pk_arr): Result<&EncodedVerifyingKey<$param>, _> = pk_slice.try_into() else {
                return 0;
            };
            let sig_slice = slice::from_raw_parts(sig, $sig_len);
            let Ok(sig_arr): Result<&EncodedSignature<$param>, _> = sig_slice.try_into() else {
                return 0;
            };
            let Some(sig_obj) = Signature::<$param>::decode(sig_arr) else {
                return 0;
            };
            let mut mu_arr = [0u8; 64];
            mu_arr.copy_from_slice(slice::from_raw_parts(mu, 64));
            let vk = VerifyingKey::<$param>::decode(pk_arr);
            if vk.verify_mu(&mu_arr.into(), &sig_obj) { 1 } else { 0 }
        }

        // Pre-expanded handle API for benchmarks separating A_hat expansion from sign/verify.
        #[no_mangle]
        pub unsafe extern "C" fn $sk_new(sk: *const u8) -> *mut core::ffi::c_void {
            if sk.is_null() {
                return core::ptr::null_mut();
            }
            let sk_slice = slice::from_raw_parts(sk, $sk_len);
            let Ok(sk_arr): Result<&ExpandedSigningKeyBytes<$param>, _> = sk_slice.try_into()
            else {
                return core::ptr::null_mut();
            };
            let expanded = ExpandedSigningKey::<$param>::from_expanded(sk_arr);
            Box::into_raw(Box::new(expanded)).cast()
        }

        #[no_mangle]
        pub unsafe extern "C" fn $sk_free(handle: *mut core::ffi::c_void) {
            if !handle.is_null() {
                drop(Box::from_raw(handle.cast::<ExpandedSigningKey<$param>>()));
            }
        }

        #[no_mangle]
        pub unsafe extern "C" fn $sk_sign_deterministic(
            handle: *const core::ffi::c_void,
            msg: *const u8,
            msg_len: usize,
            ctx: *const u8,
            ctx_len: usize,
            sig_out: *mut u8,
        ) -> i32 {
            if handle.is_null() || sig_out.is_null() || ctx_len > 255 {
                return -1;
            }
            let Ok(msg_slice) = slice_from_raw(msg, msg_len) else {
                return -1;
            };
            let Ok(ctx_slice) = slice_from_raw(ctx, ctx_len) else {
                return -1;
            };
            let expanded = &*handle.cast::<ExpandedSigningKey<$param>>();
            let Ok(sig) = expanded.sign_deterministic(msg_slice, ctx_slice) else {
                return -1;
            };
            let sig_bytes = sig.encode();
            slice::from_raw_parts_mut(sig_out, $sig_len).copy_from_slice(sig_bytes.as_slice());
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $sk_sign(
            handle: *const core::ffi::c_void,
            msg: *const u8,
            msg_len: usize,
            ctx: *const u8,
            ctx_len: usize,
            sig_out: *mut u8,
        ) -> i32 {
            if handle.is_null() || sig_out.is_null() || ctx_len > 255 {
                return -1;
            }
            let Ok(msg_slice) = slice_from_raw(msg, msg_len) else {
                return -1;
            };
            let Ok(ctx_slice) = slice_from_raw(ctx, ctx_len) else {
                return -1;
            };
            let mut rnd_arr = [0u8; 32];
            if fill_os_random(&mut rnd_arr).is_err() {
                return -1;
            }
            let expanded = &*handle.cast::<ExpandedSigningKey<$param>>();
            let rnd_b32: DsaB32 = rnd_arr.into();
            let prefix = [0u8, ctx_len as u8];
            let sig = expanded.sign_internal(&[&prefix, ctx_slice, msg_slice], &rnd_b32);
            let sig_bytes = sig.encode();
            slice::from_raw_parts_mut(sig_out, $sig_len).copy_from_slice(sig_bytes.as_slice());
            0
        }

        #[no_mangle]
        pub unsafe extern "C" fn $pk_new(pk: *const u8) -> *mut core::ffi::c_void {
            if pk.is_null() {
                return core::ptr::null_mut();
            }
            let pk_slice = slice::from_raw_parts(pk, $pk_len);
            let Ok(pk_arr): Result<&EncodedVerifyingKey<$param>, _> = pk_slice.try_into() else {
                return core::ptr::null_mut();
            };
            let vk = VerifyingKey::<$param>::decode(pk_arr);
            Box::into_raw(Box::new(vk)).cast()
        }

        #[no_mangle]
        pub unsafe extern "C" fn $pk_free(handle: *mut core::ffi::c_void) {
            if !handle.is_null() {
                drop(Box::from_raw(handle.cast::<VerifyingKey<$param>>()));
            }
        }

        #[no_mangle]
        pub unsafe extern "C" fn $pk_verify(
            handle: *const core::ffi::c_void,
            msg: *const u8,
            msg_len: usize,
            ctx: *const u8,
            ctx_len: usize,
            sig: *const u8,
        ) -> i32 {
            if handle.is_null() || sig.is_null() {
                return -1;
            }
            if ctx_len > 255 {
                return 0;
            }
            let Ok(msg_slice) = slice_from_raw(msg, msg_len) else {
                return -1;
            };
            let Ok(ctx_slice) = slice_from_raw(ctx, ctx_len) else {
                return -1;
            };
            let sig_slice = slice::from_raw_parts(sig, $sig_len);
            let Ok(sig_arr): Result<&EncodedSignature<$param>, _> = sig_slice.try_into() else {
                return 0;
            };
            let Some(sig_obj) = Signature::<$param>::decode(sig_arr) else {
                return 0;
            };
            let vk = &*handle.cast::<VerifyingKey<$param>>();
            if vk.verify_with_context(msg_slice, ctx_slice, &sig_obj) {
                1
            } else {
                0
            }
        }
    };
}

impl_rustcrypto_mldsa!(
    MlDsa44,
    1312,
    2560,
    2420,
    rustcrypto_mldsa44_keygen_internal,
    rustcrypto_mldsa44_keygen,
    rustcrypto_mldsa44_sign_internal,
    rustcrypto_mldsa44_sign_deterministic,
    rustcrypto_mldsa44_sign_hedged,
    rustcrypto_mldsa44_sign,
    rustcrypto_mldsa44_sign_mu,
    rustcrypto_mldsa44_verify_internal,
    rustcrypto_mldsa44_verify,
    rustcrypto_mldsa44_verify_mu,
    rustcrypto_mldsa44_sk_new,
    rustcrypto_mldsa44_sk_free,
    rustcrypto_mldsa44_sk_sign_deterministic,
    rustcrypto_mldsa44_sk_sign,
    rustcrypto_mldsa44_pk_new,
    rustcrypto_mldsa44_pk_free,
    rustcrypto_mldsa44_pk_verify
);

impl_rustcrypto_mldsa!(
    MlDsa65,
    1952,
    4032,
    3309,
    rustcrypto_mldsa65_keygen_internal,
    rustcrypto_mldsa65_keygen,
    rustcrypto_mldsa65_sign_internal,
    rustcrypto_mldsa65_sign_deterministic,
    rustcrypto_mldsa65_sign_hedged,
    rustcrypto_mldsa65_sign,
    rustcrypto_mldsa65_sign_mu,
    rustcrypto_mldsa65_verify_internal,
    rustcrypto_mldsa65_verify,
    rustcrypto_mldsa65_verify_mu,
    rustcrypto_mldsa65_sk_new,
    rustcrypto_mldsa65_sk_free,
    rustcrypto_mldsa65_sk_sign_deterministic,
    rustcrypto_mldsa65_sk_sign,
    rustcrypto_mldsa65_pk_new,
    rustcrypto_mldsa65_pk_free,
    rustcrypto_mldsa65_pk_verify
);

impl_rustcrypto_mldsa!(
    MlDsa87,
    2592,
    4896,
    4627,
    rustcrypto_mldsa87_keygen_internal,
    rustcrypto_mldsa87_keygen,
    rustcrypto_mldsa87_sign_internal,
    rustcrypto_mldsa87_sign_deterministic,
    rustcrypto_mldsa87_sign_hedged,
    rustcrypto_mldsa87_sign,
    rustcrypto_mldsa87_sign_mu,
    rustcrypto_mldsa87_verify_internal,
    rustcrypto_mldsa87_verify,
    rustcrypto_mldsa87_verify_mu,
    rustcrypto_mldsa87_sk_new,
    rustcrypto_mldsa87_sk_free,
    rustcrypto_mldsa87_sk_sign_deterministic,
    rustcrypto_mldsa87_sk_sign,
    rustcrypto_mldsa87_pk_new,
    rustcrypto_mldsa87_pk_free,
    rustcrypto_mldsa87_pk_verify
);
