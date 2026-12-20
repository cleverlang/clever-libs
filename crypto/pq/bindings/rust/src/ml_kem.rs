//! FIPS 203 ML-KEM (module-lattice key encapsulation): ML-KEM-768 and ML-KEM-1024.

#[cfg(feature = "os-rng")]
use crate::Scratch;
use crate::{check_len, Error, Result, SecretBytes, SecretKey, SharedSecret};

type KeygenFn = unsafe extern "C" fn(*mut u8, *mut u8, *const u8, *const u8);
type EncapsFn = unsafe extern "C" fn(*mut u8, *mut u8, *const u8, *const u8);
type DecapsFn = unsafe extern "C" fn(*mut u8, *const u8, *const u8);
type CheckFn = unsafe extern "C" fn(*const u8) -> bool;

struct Fns {
    keygen_internal: KeygenFn,
    encaps_internal: EncapsFn,
    decaps: DecapsFn,
    check_ek: CheckFn,
    check_dk: CheckFn,
}

macro_rules! ffi_set {
    ($module:ident, $tag:literal) => {
        mod $module {
            extern "C" {
                #[link_name = concat!("pq_mlkem", $tag, "_keygen_internal")]
                pub fn keygen_internal(ek: *mut u8, dk: *mut u8, d: *const u8, z: *const u8);
                #[link_name = concat!("pq_mlkem", $tag, "_encaps_internal")]
                pub fn encaps_internal(ct: *mut u8, ss: *mut u8, ek: *const u8, m: *const u8);
                #[link_name = concat!("pq_mlkem", $tag, "_decaps")]
                pub fn decaps(ss: *mut u8, dk: *const u8, ct: *const u8);
                #[link_name = concat!("pq_mlkem", $tag, "_check_ek")]
                pub fn check_ek(ek: *const u8) -> bool;
                #[link_name = concat!("pq_mlkem", $tag, "_check_dk")]
                pub fn check_dk(dk: *const u8) -> bool;
            }
            pub(super) static FNS: super::Fns =
                super::Fns { keygen_internal, encaps_internal, decaps, check_ek, check_dk };
        }
    };
}

ffi_set!(mlkem768, "768");
ffi_set!(mlkem1024, "1024");

/// Shared secret length in bytes.
pub const SHARED_SECRET_LEN: usize = 32;

/// An ML-KEM parameter set.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum MlKemParam {
    /// ML-KEM-768
    MlKem768,
    /// ML-KEM-1024
    MlKem1024,
}

impl MlKemParam {
    /// Both parameter sets.
    pub const ALL: [MlKemParam; 2] = [Self::MlKem768, Self::MlKem1024];

    fn fns(self) -> &'static Fns {
        match self {
            Self::MlKem768 => &mlkem768::FNS,
            Self::MlKem1024 => &mlkem1024::FNS,
        }
    }
    /// `"ML-KEM-768"` or `"ML-KEM-1024"`.
    pub const fn name(self) -> &'static str {
        match self {
            Self::MlKem768 => "ML-KEM-768",
            Self::MlKem1024 => "ML-KEM-1024",
        }
    }
    /// Encapsulation key length.
    pub const fn encaps_key_len(self) -> usize {
        match self {
            Self::MlKem768 => 1184,
            Self::MlKem1024 => 1568,
        }
    }
    /// Decapsulation key length.
    pub const fn decaps_key_len(self) -> usize {
        match self {
            Self::MlKem768 => 2400,
            Self::MlKem1024 => 3168,
        }
    }
    /// Ciphertext length.
    pub const fn ciphertext_len(self) -> usize {
        match self {
            Self::MlKem768 => 1088,
            Self::MlKem1024 => 1568,
        }
    }

    /// FIPS 203 Algorithm 16: derives `(ek, dk)` from the 32-byte seeds `d` and `z`.
    pub fn keygen_internal(self, d: &[u8], z: &[u8]) -> Result<(Vec<u8>, SecretKey)> {
        check_len("d", d, 32)?;
        check_len("z", z, 32)?;
        let mut ek = vec![0u8; self.encaps_key_len()];
        let mut dk = SecretBytes::zeroed(self.decaps_key_len());
        // SAFETY: buffer lengths match the parameter set.
        unsafe { (self.fns().keygen_internal)(ek.as_mut_ptr(), dk.0.as_mut_ptr(), d.as_ptr(), z.as_ptr()) };
        Ok((ek, dk))
    }

    /// FIPS 203 Algorithm 19: a fresh `(encapsulation_key, decapsulation_key)` from OS randomness.
    #[cfg(feature = "os-rng")]
    pub fn keygen(self) -> Result<(Vec<u8>, SecretKey)> {
        let mut seeds = Scratch([0u8; 64]);
        crate::fill_random(&mut seeds.0)?;
        self.keygen_internal(&seeds.0[..32], &seeds.0[32..])
    }

    /// FIPS 203 §7.2 encapsulation-key check (length, then modulus check).
    pub fn check_encaps_key(self, ek: &[u8]) -> bool {
        // SAFETY: length checked first.
        ek.len() == self.encaps_key_len() && unsafe { (self.fns().check_ek)(ek.as_ptr()) }
    }

    /// FIPS 203 §7.3 decapsulation-key check (length, then hash check).
    pub fn check_decaps_key(self, dk: &[u8]) -> bool {
        // SAFETY: length checked first.
        dk.len() == self.decaps_key_len() && unsafe { (self.fns().check_dk)(dk.as_ptr()) }
    }

    /// FIPS 203 Algorithm 17 with explicit 32-byte randomness `m`, after the §7.2 key check.
    /// Returns `(ciphertext, shared_secret)`.
    pub fn encaps_internal(self, ek: &[u8], m: &[u8]) -> Result<(Vec<u8>, SharedSecret)> {
        check_len("encapsulation key", ek, self.encaps_key_len())?;
        check_len("m", m, 32)?;
        if !self.check_encaps_key(ek) {
            return Err(Error::InvalidKey);
        }
        let mut ct = vec![0u8; self.ciphertext_len()];
        let mut ss = SecretBytes::zeroed(SHARED_SECRET_LEN);
        // SAFETY: buffer lengths match the parameter set.
        unsafe { (self.fns().encaps_internal)(ct.as_mut_ptr(), ss.0.as_mut_ptr(), ek.as_ptr(), m.as_ptr()) };
        Ok((ct, ss))
    }

    /// FIPS 203 Algorithm 20 (`ML-KEM.Encaps`) with OS randomness.
    #[cfg(feature = "os-rng")]
    pub fn encaps(self, ek: &[u8]) -> Result<(Vec<u8>, SharedSecret)> {
        let mut m = Scratch([0u8; 32]);
        crate::fill_random(&mut m.0)?;
        self.encaps_internal(ek, &m.0)
    }

    /// FIPS 203 Algorithm 21 (`ML-KEM.Decaps`), after the §7.3 key check. A tampered
    /// ciphertext yields the implicit-rejection secret, not an error.
    pub fn decaps(self, dk: &[u8], ct: &[u8]) -> Result<SharedSecret> {
        check_len("decapsulation key", dk, self.decaps_key_len())?;
        check_len("ciphertext", ct, self.ciphertext_len())?;
        if !self.check_decaps_key(dk) {
            return Err(Error::InvalidKey);
        }
        let mut ss = SecretBytes::zeroed(SHARED_SECRET_LEN);
        // SAFETY: buffer lengths match the parameter set.
        unsafe { (self.fns().decaps)(ss.0.as_mut_ptr(), dk.as_ptr(), ct.as_ptr()) };
        Ok(ss)
    }
}

// ---- Prepared keys ----

#[cfg(cpq_mlkem_prepared)]
mod prepared_ffi {
    macro_rules! ffi_prepared {
        ($module:ident, $tag:literal) => {
            pub(super) mod $module {
                extern "C" {
                    #[link_name = concat!("pq_mlkem", $tag, "_prepare_ek")]
                    pub fn prepare_ek(pek: *mut u16, ek: *const u8) -> bool;
                    #[link_name = concat!("pq_mlkem", $tag, "_prepare_dk")]
                    pub fn prepare_dk(pek: *mut u16, pdk: *mut u16, dk: *const u8) -> bool;
                    #[link_name = concat!("pq_mlkem", $tag, "_encaps_prepared_internal")]
                    pub fn encaps(ct: *mut u8, ss: *mut u8, pek: *const u16, m: *const u8);
                    #[link_name = concat!("pq_mlkem", $tag, "_decaps_prepared")]
                    pub fn decaps(ss: *mut u8, pek: *const u16, pdk: *const u16, ct: *const u8);
                }
            }
        };
    }
    ffi_prepared!(mlkem768, "768");
    ffi_prepared!(mlkem1024, "1024");
}

#[cfg(cpq_mlkem_prepared)]
impl MlKemParam {
    const fn prepared_ek_words(self) -> usize {
        match self {
            Self::MlKem768 => 3088,
            Self::MlKem1024 => 5136,
        }
    }
    const fn prepared_dk_words(self) -> usize {
        match self {
            Self::MlKem768 => 784,
            Self::MlKem1024 => 1040,
        }
    }

    /// Validates `ek` (FIPS 203 §7.2) and expands it once: the public matrix, `t̂` and `H(ek)`
    /// are cached, so each [`PreparedEncapsKey::encaps`] skips the hashing and sampling.
    /// Use this when the same key encapsulates many times.
    pub fn prepare_encaps_key(self, ek: &[u8]) -> Result<PreparedEncapsKey> {
        check_len("encapsulation key", ek, self.encaps_key_len())?;
        let mut words = vec![0u16; self.prepared_ek_words()].into_boxed_slice();
        // SAFETY: buffer lengths match the parameter set.
        let ok = unsafe {
            match self {
                Self::MlKem768 => prepared_ffi::mlkem768::prepare_ek(words.as_mut_ptr(), ek.as_ptr()),
                Self::MlKem1024 => prepared_ffi::mlkem1024::prepare_ek(words.as_mut_ptr(), ek.as_ptr()),
            }
        };
        if ok {
            Ok(PreparedEncapsKey { param: self, words })
        } else {
            Err(Error::InvalidKey)
        }
    }

    /// Validates `dk` (FIPS 203 §7.3, plus the §7.2 check of its embedded `ek`) and expands it
    /// once for repeated [`PreparedDecapsKey::decaps`]. The cached secret is wiped on drop.
    pub fn prepare_decaps_key(self, dk: &[u8]) -> Result<PreparedDecapsKey> {
        check_len("decapsulation key", dk, self.decaps_key_len())?;
        let mut words = vec![0u16; self.prepared_ek_words()].into_boxed_slice();
        let mut secret = SecretWords(vec![0u16; self.prepared_dk_words()].into_boxed_slice());
        // SAFETY: buffer lengths match the parameter set.
        let ok = unsafe {
            match self {
                Self::MlKem768 => {
                    prepared_ffi::mlkem768::prepare_dk(words.as_mut_ptr(), secret.0.as_mut_ptr(), dk.as_ptr())
                }
                Self::MlKem1024 => {
                    prepared_ffi::mlkem1024::prepare_dk(words.as_mut_ptr(), secret.0.as_mut_ptr(), dk.as_ptr())
                }
            }
        };
        if ok {
            Ok(PreparedDecapsKey { ek: PreparedEncapsKey { param: self, words }, secret })
        } else {
            Err(Error::InvalidKey)
        }
    }
}

/// A validated ML-KEM encapsulation key with its matrix and NTT form cached.
/// An in-memory cache for this build only, not a serialization format.
#[cfg(cpq_mlkem_prepared)]
#[derive(Clone, PartialEq, Eq)]
pub struct PreparedEncapsKey {
    param: MlKemParam,
    words: Box<[u16]>,
}

#[cfg(cpq_mlkem_prepared)]
impl core::fmt::Debug for PreparedEncapsKey {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        write!(f, "PreparedEncapsKey({})", self.param.name())
    }
}

#[cfg(cpq_mlkem_prepared)]
impl PreparedEncapsKey {
    /// The parameter set.
    pub fn param(&self) -> MlKemParam {
        self.param
    }

    /// FIPS 203 Algorithm 17 with explicit 32-byte randomness `m`; byte-identical to
    /// [`MlKemParam::encaps_internal`] on the original key.
    pub fn encaps_internal(&self, m: &[u8]) -> Result<(Vec<u8>, SharedSecret)> {
        check_len("m", m, 32)?;
        let mut ct = vec![0u8; self.param.ciphertext_len()];
        let mut ss = SecretBytes::zeroed(SHARED_SECRET_LEN);
        // SAFETY: buffer lengths match the parameter set.
        unsafe {
            match self.param {
                MlKemParam::MlKem768 => {
                    prepared_ffi::mlkem768::encaps(ct.as_mut_ptr(), ss.0.as_mut_ptr(), self.words.as_ptr(), m.as_ptr())
                }
                MlKemParam::MlKem1024 => {
                    prepared_ffi::mlkem1024::encaps(ct.as_mut_ptr(), ss.0.as_mut_ptr(), self.words.as_ptr(), m.as_ptr())
                }
            }
        };
        Ok((ct, ss))
    }

    /// FIPS 203 Algorithm 20 (`ML-KEM.Encaps`) with OS randomness.
    #[cfg(feature = "os-rng")]
    pub fn encaps(&self) -> Result<(Vec<u8>, SharedSecret)> {
        let mut m = Scratch([0u8; 32]);
        crate::fill_random(&mut m.0)?;
        self.encaps_internal(&m.0)
    }
}

/// A validated ML-KEM decapsulation key with its secret vector and the public expansion cached.
/// The secret part is wiped on drop. An in-memory cache for this build only.
#[cfg(cpq_mlkem_prepared)]
pub struct PreparedDecapsKey {
    ek: PreparedEncapsKey,
    secret: SecretWords<u16>,
}

#[cfg(cpq_mlkem_prepared)]
impl core::fmt::Debug for PreparedDecapsKey {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        write!(f, "PreparedDecapsKey({}, [REDACTED])", self.ek.param.name())
    }
}

#[cfg(cpq_mlkem_prepared)]
impl PreparedDecapsKey {
    /// The parameter set.
    pub fn param(&self) -> MlKemParam {
        self.ek.param
    }

    /// The matching prepared encapsulation key.
    pub fn encaps_key(&self) -> &PreparedEncapsKey {
        &self.ek
    }

    /// FIPS 203 Algorithm 21 (`ML-KEM.Decaps`); byte-identical to [`MlKemParam::decaps`].
    /// A tampered ciphertext yields the implicit-rejection secret, not an error.
    pub fn decaps(&self, ct: &[u8]) -> Result<SharedSecret> {
        check_len("ciphertext", ct, self.ek.param.ciphertext_len())?;
        let mut ss = SecretBytes::zeroed(SHARED_SECRET_LEN);
        // SAFETY: buffer lengths match the parameter set.
        unsafe {
            match self.ek.param {
                MlKemParam::MlKem768 => prepared_ffi::mlkem768::decaps(
                    ss.0.as_mut_ptr(), self.ek.words.as_ptr(), self.secret.0.as_ptr(), ct.as_ptr(),
                ),
                MlKemParam::MlKem1024 => prepared_ffi::mlkem1024::decaps(
                    ss.0.as_mut_ptr(), self.ek.words.as_ptr(), self.secret.0.as_ptr(), ct.as_ptr(),
                ),
            }
        };
        Ok(ss)
    }
}

#[cfg(cpq_mlkem_prepared)]
use crate::SecretWords;
