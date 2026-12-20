// C ABI over rscrypto 0.14.0 ML-KEM / ML-DSA for paired benchmarking against clever-pq.
// "bytes" entry points parse keys from their FIPS byte encodings on every call,
// like the clever-pq, OpenSSL-raw, liboqs and RustCrypto wrappers do.
// "prep" entry points use rscrypto's prepared (pre-expanded) keys: its best case.

use rscrypto::traits::Kem;
use rscrypto::*;
use core::slice;

macro_rules! kem {
  ($p:ident, $ek:ident, $dk:ident, $ct:ident, $pek:ident, $pdk:ident,
   $kg:ident, $en:ident, $de:ident, $pnew_e:ident, $pnew_d:ident, $pen:ident, $pde:ident,
   $ekl:expr, $dkl:expr, $ctl:expr) => {
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $kg(d: *const u8, z: *const u8, ek: *mut u8, dk: *mut u8) -> i32 {
      let mut s = [0u8; 64];
      s[..32].copy_from_slice(slice::from_raw_parts(d, 32));
      s[32..].copy_from_slice(slice::from_raw_parts(z, 32));
      let (e, k) = match $p::generate_keypair(|o| { o.copy_from_slice(&s); Ok(()) }) { Ok(x) => x, Err(_) => return -1 };
      slice::from_raw_parts_mut(ek, $ekl).copy_from_slice(e.as_ref());
      slice::from_raw_parts_mut(dk, $dkl).copy_from_slice(k.as_ref());
      0
    }
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $en(ek: *const u8, m: *const u8, ct: *mut u8, ss: *mut u8) -> i32 {
      let e = match $ek::try_from_slice(slice::from_raw_parts(ek, $ekl)) { Ok(x) => x, Err(_) => return -1 };
      let mm = slice::from_raw_parts(m, 32);
      let (c, k) = match $p::encapsulate(&e, |o| { o.copy_from_slice(mm); Ok(()) }) { Ok(x) => x, Err(_) => return -1 };
      slice::from_raw_parts_mut(ct, $ctl).copy_from_slice(c.as_ref());
      slice::from_raw_parts_mut(ss, 32).copy_from_slice(k.as_ref());
      0
    }
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $de(dk: *const u8, ct: *const u8, ss: *mut u8) -> i32 {
      let k = match $dk::try_from_slice(slice::from_raw_parts(dk, $dkl)) { Ok(x) => x, Err(_) => return -1 };
      let c = match $ct::try_from_slice(slice::from_raw_parts(ct, $ctl)) { Ok(x) => x, Err(_) => return -1 };
      let s = match $p::decapsulate(&k, &c) { Ok(x) => x, Err(_) => return -1 };
      slice::from_raw_parts_mut(ss, 32).copy_from_slice(s.as_ref());
      0
    }
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $pnew_e(ek: *const u8) -> *mut $pek {
      match $ek::try_from_slice(slice::from_raw_parts(ek, $ekl)) { Ok(e) => Box::into_raw(Box::new(e.prepare())), Err(_) => core::ptr::null_mut() }
    }
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $pnew_d(dk: *const u8) -> *mut $pdk {
      match $dk::try_from_slice(slice::from_raw_parts(dk, $dkl)) { Ok(k) => Box::into_raw(Box::new(k.prepare())), Err(_) => core::ptr::null_mut() }
    }
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $pen(h: *const $pek, m: *const u8, ct: *mut u8, ss: *mut u8) -> i32 {
      let mm = slice::from_raw_parts(m, 32);
      let (c, k) = match (*h).encapsulate(|o| { o.copy_from_slice(mm); Ok(()) }) { Ok(x) => x, Err(_) => return -1 };
      slice::from_raw_parts_mut(ct, $ctl).copy_from_slice(c.as_ref());
      slice::from_raw_parts_mut(ss, 32).copy_from_slice(k.as_ref());
      0
    }
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $pde(h: *const $pdk, ct: *const u8, ss: *mut u8) -> i32 {
      let c = match $ct::try_from_slice(slice::from_raw_parts(ct, $ctl)) { Ok(x) => x, Err(_) => return -1 };
      let s = (*h).decapsulate(&c);
      slice::from_raw_parts_mut(ss, 32).copy_from_slice(s.as_ref());
      0
    }
  };
}

kem!(MlKem768, MlKem768EncapsulationKey, MlKem768DecapsulationKey, MlKem768Ciphertext,
     MlKem768PreparedEncapsulationKey, MlKem768PreparedDecapsulationKey,
     rsc_mlkem768_keygen, rsc_mlkem768_encaps, rsc_mlkem768_decaps,
     rsc_mlkem768_pek_new, rsc_mlkem768_pdk_new, rsc_mlkem768_pek_encaps, rsc_mlkem768_pdk_decaps,
     1184, 2400, 1088);
kem!(MlKem1024, MlKem1024EncapsulationKey, MlKem1024DecapsulationKey, MlKem1024Ciphertext,
     MlKem1024PreparedEncapsulationKey, MlKem1024PreparedDecapsulationKey,
     rsc_mlkem1024_keygen, rsc_mlkem1024_encaps, rsc_mlkem1024_decaps,
     rsc_mlkem1024_pek_new, rsc_mlkem1024_pdk_new, rsc_mlkem1024_pek_encaps, rsc_mlkem1024_pdk_decaps,
     1568, 3168, 1568);

macro_rules! dsa {
  ($p:ident, $pk:ident, $sk:ident, $sig:ident, $psk:ident, $sst:ident, $ppk:ident, $pst:ident,
   $kg:ident, $sg:ident, $vf:ident, $snew:ident, $psg:ident, $pnew:ident, $pvf:ident,
   $pkl:expr, $skl:expr, $sigl:expr) => {
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $kg(seed: *const u8, pk: *mut u8, sk: *mut u8) -> i32 {
      let s: &[u8; 32] = &*(seed as *const [u8; 32]);
      let (p, k) = match $p::keypair_from_seed(s) { Ok(x) => x, Err(_) => return -1 };
      slice::from_raw_parts_mut(pk, $pkl).copy_from_slice(p.as_bytes());
      slice::from_raw_parts_mut(sk, $skl).copy_from_slice(k.expose_secret().as_ref());
      0
    }
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $sg(sk: *const u8, m: *const u8, ml: usize, sig: *mut u8) -> i32 {
      let k = match $sk::try_from_slice(slice::from_raw_parts(sk, $skl)) { Ok(x) => x, Err(_) => return -1 };
      let s = match k.sign_deterministic(slice::from_raw_parts(m, ml), &[]) { Ok(x) => x, Err(_) => return -1 };
      slice::from_raw_parts_mut(sig, $sigl).copy_from_slice(s.as_ref());
      0
    }
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $vf(pk: *const u8, m: *const u8, ml: usize, sig: *const u8) -> i32 {
      let p = match $pk::try_from_slice(slice::from_raw_parts(pk, $pkl)) { Ok(x) => x, Err(_) => return -1 };
      let s = match $sig::try_from_slice(slice::from_raw_parts(sig, $sigl)) { Ok(x) => x, Err(_) => return -1 };
      if p.verify(slice::from_raw_parts(m, ml), &s).is_ok() { 1 } else { 0 }
    }
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $snew(sk: *const u8) -> *mut $psk<Box<$sst>> {
      let k = match $sk::try_from_slice(slice::from_raw_parts(sk, $skl)) { Ok(x) => x, Err(_) => return core::ptr::null_mut() };
      match k.prepare_in(std::alloc::Global) { Ok(p) => Box::into_raw(Box::new(p)), Err(_) => core::ptr::null_mut() }
    }
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $psg(h: *const $psk<Box<$sst>>, m: *const u8, ml: usize, sig: *mut u8) -> i32 {
      let s = match (*h).sign_deterministic(slice::from_raw_parts(m, ml), &[]) { Ok(x) => x, Err(_) => return -1 };
      slice::from_raw_parts_mut(sig, $sigl).copy_from_slice(s.as_ref());
      0
    }
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $pnew(pk: *const u8) -> *mut $ppk<Box<$pst>> {
      let p = match $pk::try_from_slice(slice::from_raw_parts(pk, $pkl)) { Ok(x) => x, Err(_) => return core::ptr::null_mut() };
      match p.prepare_in(std::alloc::Global) { Ok(x) => Box::into_raw(Box::new(x)), Err(_) => core::ptr::null_mut() }
    }
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $pvf(h: *const $ppk<Box<$pst>>, m: *const u8, ml: usize, sig: *const u8) -> i32 {
      let s = match $sig::try_from_slice(slice::from_raw_parts(sig, $sigl)) { Ok(x) => x, Err(_) => return -1 };
      if (*h).verify(slice::from_raw_parts(m, ml), &s).is_ok() { 1 } else { 0 }
    }
  };
}
dsa!(MlDsa44, MlDsa44PublicKey, MlDsa44SecretKey, MlDsa44Signature, MlDsa44PreparedSecretKey, MlDsa44PreparedSecretKeyStorage, MlDsa44PreparedPublicKey, MlDsa44PreparedPublicKeyStorage,
  rsc_mldsa44_keygen, rsc_mldsa44_sign, rsc_mldsa44_verify, rsc_mldsa44_psk_new, rsc_mldsa44_psk_sign, rsc_mldsa44_ppk_new, rsc_mldsa44_ppk_verify, 1312, 2560, 2420);
dsa!(MlDsa65, MlDsa65PublicKey, MlDsa65SecretKey, MlDsa65Signature, MlDsa65PreparedSecretKey, MlDsa65PreparedSecretKeyStorage, MlDsa65PreparedPublicKey, MlDsa65PreparedPublicKeyStorage,
  rsc_mldsa65_keygen, rsc_mldsa65_sign, rsc_mldsa65_verify, rsc_mldsa65_psk_new, rsc_mldsa65_psk_sign, rsc_mldsa65_ppk_new, rsc_mldsa65_ppk_verify, 1952, 4032, 3309);
dsa!(MlDsa87, MlDsa87PublicKey, MlDsa87SecretKey, MlDsa87Signature, MlDsa87PreparedSecretKey, MlDsa87PreparedSecretKeyStorage, MlDsa87PreparedPublicKey, MlDsa87PreparedPublicKeyStorage,
  rsc_mldsa87_keygen, rsc_mldsa87_sign, rsc_mldsa87_verify, rsc_mldsa87_psk_new, rsc_mldsa87_psk_sign, rsc_mldsa87_ppk_new, rsc_mldsa87_ppk_verify, 2592, 4896, 4627);

// ---- typed keys parsed once, ordinary (non-prepared) ops: rscrypto's default usage ----
macro_rules! kem_typed {
  ($p:ident, $ek:ident, $dk:ident, $ct:ident, $seed:ident, $pek:ident, $ekl:expr, $dkl:expr, $ctl:expr,
   $ekn:ident, $eke:ident, $dkn:ident, $dkd:ident, $kexp:ident, $kexq:ident) => {
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $ekn(ek: *const u8) -> *mut $ek {
      match $ek::try_from_slice(slice::from_raw_parts(ek, $ekl)) { Ok(x) => Box::into_raw(Box::new(x)), Err(_) => core::ptr::null_mut() } }
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $eke(h: *const $ek, m: *const u8, ct: *mut u8, ss: *mut u8) -> i32 {
      let mm = slice::from_raw_parts(m, 32);
      let (c, k) = match $p::encapsulate(&*h, |o| { o.copy_from_slice(mm); Ok(()) }) { Ok(x) => x, Err(_) => return -1 };
      slice::from_raw_parts_mut(ct, $ctl).copy_from_slice(c.as_ref()); slice::from_raw_parts_mut(ss, 32).copy_from_slice(k.as_ref()); 0 }
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $dkn(dk: *const u8) -> *mut $dk {
      match $dk::try_from_slice(slice::from_raw_parts(dk, $dkl)) { Ok(x) => Box::into_raw(Box::new(x)), Err(_) => core::ptr::null_mut() } }
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $dkd(h: *const $dk, ct: *const u8, ss: *mut u8) -> i32 {
      let c = match $ct::try_from_slice(slice::from_raw_parts(ct, $ctl)) { Ok(x) => x, Err(_) => return -1 };
      let s = match $p::decapsulate(&*h, &c) { Ok(x) => x, Err(_) => return -1 };
      slice::from_raw_parts_mut(ss, 32).copy_from_slice(s.as_ref()); 0 }
    /// One full ephemeral exchange, plain API: keygen -> (wire) parse ek -> encaps -> decaps.
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $kexp(dz: *const u8, m: *const u8, ss: *mut u8) -> i32 {
      let mut s = [0u8; 64]; s.copy_from_slice(slice::from_raw_parts(dz, 64));
      let (ek, dk) = $seed::from_bytes(s).keypair();
      let ek2 = match $ek::try_from_slice(ek.as_ref()) { Ok(x) => x, Err(_) => return -1 };
      let mm = slice::from_raw_parts(m, 32);
      let (c, k1) = match $p::encapsulate(&ek2, |o| { o.copy_from_slice(mm); Ok(()) }) { Ok(x) => x, Err(_) => return -1 };
      let k2 = match $p::decapsulate(&dk, &c) { Ok(x) => x, Err(_) => return -1 };
      if k1.as_ref() != k2.as_ref() { return -1; }
      slice::from_raw_parts_mut(ss, 32).copy_from_slice(k2.as_ref()); 0 }
    /// One full ephemeral exchange, rscrypto's fastest path: prepared keygen, prepared ek from wire bytes, prepared decaps.
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $kexq(dz: *const u8, m: *const u8, ss: *mut u8) -> i32 {
      let s = slice::from_raw_parts(dz, 64);
      let (ek, pdk) = match $p::generate_prepared_keypair_in(|o| { o.copy_from_slice(s); Ok(()) }, std::alloc::Global) { Ok(x) => x, Err(_) => return -1 };
      let pek = match $pek::try_from_slice(ek.as_ref()) { Ok(x) => x, Err(_) => return -1 };
      let mm = slice::from_raw_parts(m, 32);
      let (c, k1) = match pek.encapsulate(|o| { o.copy_from_slice(mm); Ok(()) }) { Ok(x) => x, Err(_) => return -1 };
      let k2 = pdk.decapsulate(&c);
      if k1.as_ref() != k2.as_ref() { return -1; }
      slice::from_raw_parts_mut(ss, 32).copy_from_slice(k2.as_ref()); 0 }
  };
}
kem_typed!(MlKem768, MlKem768EncapsulationKey, MlKem768DecapsulationKey, MlKem768Ciphertext, MlKem768Seed, MlKem768PreparedEncapsulationKey, 1184, 2400, 1088,
  rsc_mlkem768_tek_new, rsc_mlkem768_tek_encaps, rsc_mlkem768_tdk_new, rsc_mlkem768_tdk_decaps, rsc_mlkem768_kex_plain, rsc_mlkem768_kex_prep);
kem_typed!(MlKem1024, MlKem1024EncapsulationKey, MlKem1024DecapsulationKey, MlKem1024Ciphertext, MlKem1024Seed, MlKem1024PreparedEncapsulationKey, 1568, 3168, 1568,
  rsc_mlkem1024_tek_new, rsc_mlkem1024_tek_encaps, rsc_mlkem1024_tdk_new, rsc_mlkem1024_tdk_decaps, rsc_mlkem1024_kex_plain, rsc_mlkem1024_kex_prep);

macro_rules! dsa_typed {
  ($pk:ident, $sk:ident, $sig:ident, $pkl:expr, $skl:expr, $sigl:expr, $skn:ident, $sks:ident, $pkn:ident, $pkv:ident) => {
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $skn(sk: *const u8) -> *mut $sk {
      match $sk::try_from_slice(slice::from_raw_parts(sk, $skl)) { Ok(x) => Box::into_raw(Box::new(x)), Err(_) => core::ptr::null_mut() } }
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $sks(h: *const $sk, m: *const u8, ml: usize, sig: *mut u8) -> i32 {
      let s = match (*h).sign_deterministic(slice::from_raw_parts(m, ml), &[]) { Ok(x) => x, Err(_) => return -1 };
      slice::from_raw_parts_mut(sig, $sigl).copy_from_slice(s.as_ref()); 0 }
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $pkn(pk: *const u8) -> *mut $pk {
      match $pk::try_from_slice(slice::from_raw_parts(pk, $pkl)) { Ok(x) => Box::into_raw(Box::new(x)), Err(_) => core::ptr::null_mut() } }
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $pkv(h: *const $pk, m: *const u8, ml: usize, sig: *const u8) -> i32 {
      let s = match $sig::try_from_slice(slice::from_raw_parts(sig, $sigl)) { Ok(x) => x, Err(_) => return -1 };
      if (*h).verify(slice::from_raw_parts(m, ml), &s).is_ok() { 1 } else { 0 } }
  };
}
dsa_typed!(MlDsa44PublicKey, MlDsa44SecretKey, MlDsa44Signature, 1312, 2560, 2420, rsc_mldsa44_tsk_new, rsc_mldsa44_tsk_sign, rsc_mldsa44_tpk_new, rsc_mldsa44_tpk_verify);
dsa_typed!(MlDsa65PublicKey, MlDsa65SecretKey, MlDsa65Signature, 1952, 4032, 3309, rsc_mldsa65_tsk_new, rsc_mldsa65_tsk_sign, rsc_mldsa65_tpk_new, rsc_mldsa65_tpk_verify);
dsa_typed!(MlDsa87PublicKey, MlDsa87SecretKey, MlDsa87Signature, 2592, 4896, 4627, rsc_mldsa87_tsk_new, rsc_mldsa87_tsk_sign, rsc_mldsa87_tpk_new, rsc_mldsa87_tpk_verify);

// ---- SLH-DSA (no fault self-checks in rscrypto's signer) ----
macro_rules! slh {
  ($p:ident, $pk:ident, $sk:ident, $n:expr, $sigl:expr, $kg:ident, $skn:ident, $sg:ident, $pkn:ident, $vf:ident) => {
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $kg(seeds: *const u8, pk: *mut u8, sk: *mut u8) -> i32 {
      let s = slice::from_raw_parts(seeds, 3 * $n);
      let (p, k) = match $p::generate_keypair(|o| { o.copy_from_slice(s); Ok(()) }) { Ok(x) => x, Err(_) => return -1 };
      slice::from_raw_parts_mut(pk, 2 * $n).copy_from_slice(p.as_ref());
      slice::from_raw_parts_mut(sk, 4 * $n).copy_from_slice(k.expose_secret().as_ref()); 0 }
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $skn(sk: *const u8) -> *mut $sk {
      match $sk::try_from_slice(slice::from_raw_parts(sk, 4 * $n)) { Ok(x) => Box::into_raw(Box::new(x)), Err(_) => core::ptr::null_mut() } }
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $sg(h: *const $sk, m: *const u8, ml: usize, sig: *mut u8) -> i32 {
      let out: &mut [u8; $sigl] = &mut *(sig as *mut [u8; $sigl]);
      if (*h).sign_deterministic(slice::from_raw_parts(m, ml), &[], out).is_ok() { 0 } else { -1 } }
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $pkn(pk: *const u8) -> *mut $pk {
      match $pk::try_from_slice(slice::from_raw_parts(pk, 2 * $n)) { Ok(x) => Box::into_raw(Box::new(x)), Err(_) => core::ptr::null_mut() } }
    #[unsafe(no_mangle)] pub unsafe extern "C" fn $vf(h: *const $pk, m: *const u8, ml: usize, sig: *const u8) -> i32 {
      if (*h).verify(slice::from_raw_parts(m, ml), slice::from_raw_parts(sig, $sigl)).is_ok() { 1 } else { 0 } }
  };
}
slh!(SlhDsaSha2_128s, SlhDsaSha2_128sPublicKey, SlhDsaSha2_128sSecretKey, 16, 7856,
  rsc_slh128s_keygen, rsc_slh128s_sk_new, rsc_slh128s_sign, rsc_slh128s_pk_new, rsc_slh128s_verify);
slh!(SlhDsaSha2_128f, SlhDsaSha2_128fPublicKey, SlhDsaSha2_128fSecretKey, 16, 17088,
  rsc_slh128f_keygen, rsc_slh128f_sk_new, rsc_slh128f_sign, rsc_slh128f_pk_new, rsc_slh128f_verify);

// Free a prepared handle (so the benchmark can time rscrypto's prepare step, allocation included).
macro_rules! frees {
  ($($name:ident : $t:ty),* $(,)?) => { $(
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn $name(p: *mut $t) { if !p.is_null() { drop(Box::from_raw(p)); } }
  )* };
}
frees!(
  rsc_mlkem768_pek_free: MlKem768PreparedEncapsulationKey,
  rsc_mlkem768_pdk_free: MlKem768PreparedDecapsulationKey,
  rsc_mlkem1024_pek_free: MlKem1024PreparedEncapsulationKey,
  rsc_mlkem1024_pdk_free: MlKem1024PreparedDecapsulationKey,
  rsc_mldsa44_psk_free: MlDsa44PreparedSecretKey<Box<MlDsa44PreparedSecretKeyStorage>>,
  rsc_mldsa44_ppk_free: MlDsa44PreparedPublicKey<Box<MlDsa44PreparedPublicKeyStorage>>,
  rsc_mldsa65_psk_free: MlDsa65PreparedSecretKey<Box<MlDsa65PreparedSecretKeyStorage>>,
  rsc_mldsa65_ppk_free: MlDsa65PreparedPublicKey<Box<MlDsa65PreparedPublicKeyStorage>>,
  rsc_mldsa87_psk_free: MlDsa87PreparedSecretKey<Box<MlDsa87PreparedSecretKeyStorage>>,
  rsc_mldsa87_ppk_free: MlDsa87PreparedPublicKey<Box<MlDsa87PreparedPublicKeyStorage>>,
);
