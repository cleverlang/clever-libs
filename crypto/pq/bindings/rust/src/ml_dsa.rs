//! FIPS 204 ML-DSA (module-lattice signatures): ML-DSA-44, ML-DSA-65 and ML-DSA-87.

use crate::{bytes_ptr, check_ctx, check_len, Error, Randomness, Result, Scratch, SecretBytes, SecretKey};

type KeygenFn = unsafe extern "C" fn(*mut u8, *mut u8, *const u8);
type SignInternalFn = unsafe extern "C" fn(*mut u8, *const u8, *const u8, u64, *const u8) -> bool;
type SignFn = unsafe extern "C" fn(*mut u8, *const u8, *const u8, u64, *const u8, u64, *const u8) -> bool;
type SignMuFn = unsafe extern "C" fn(*mut u8, *const u8, *const u8, *const u8) -> bool;
type VerifyInternalFn = unsafe extern "C" fn(*const u8, *const u8, u64, *const u8) -> bool;
type VerifyFn = unsafe extern "C" fn(*const u8, *const u8, u64, *const u8, u64, *const u8) -> bool;
type VerifyMuFn = unsafe extern "C" fn(*const u8, *const u8, *const u8) -> bool;

struct Fns {
    keygen_internal: KeygenFn,
    sign_internal: SignInternalFn,
    sign: SignFn,
    sign_mu: SignMuFn,
    verify_internal: VerifyInternalFn,
    verify: VerifyFn,
    verify_mu: VerifyMuFn,
}

macro_rules! ffi_set {
    ($module:ident, $tag:literal) => {
        mod $module {
            extern "C" {
                #[link_name = concat!("pq_mldsa", $tag, "_keygen_internal")]
                pub fn keygen_internal(pk: *mut u8, sk: *mut u8, xi: *const u8);
                #[link_name = concat!("pq_mldsa", $tag, "_sign_internal")]
                pub fn sign_internal(sig: *mut u8, sk: *const u8, msg: *const u8, msg_len: u64, rnd: *const u8) -> bool;
                #[link_name = concat!("pq_mldsa", $tag, "_sign")]
                pub fn sign(sig: *mut u8, sk: *const u8, msg: *const u8, msg_len: u64, ctx: *const u8, ctx_len: u64, rnd: *const u8) -> bool;
                #[link_name = concat!("pq_mldsa", $tag, "_sign_mu")]
                pub fn sign_mu(sig: *mut u8, sk: *const u8, mu: *const u8, rnd: *const u8) -> bool;
                #[link_name = concat!("pq_mldsa", $tag, "_verify_internal")]
                pub fn verify_internal(pk: *const u8, msg: *const u8, msg_len: u64, sig: *const u8) -> bool;
                #[link_name = concat!("pq_mldsa", $tag, "_verify")]
                pub fn verify(pk: *const u8, msg: *const u8, msg_len: u64, ctx: *const u8, ctx_len: u64, sig: *const u8) -> bool;
                #[link_name = concat!("pq_mldsa", $tag, "_verify_mu")]
                pub fn verify_mu(pk: *const u8, mu: *const u8, sig: *const u8) -> bool;
            }
            pub(super) static FNS: super::Fns = super::Fns {
                keygen_internal, sign_internal, sign, sign_mu, verify_internal, verify, verify_mu,
            };
        }
    };
}

ffi_set!(mldsa44, "44");
ffi_set!(mldsa65, "65");
ffi_set!(mldsa87, "87");

/// Length of the external message representative `mu`.
pub const MU_LEN: usize = 64;

/// An ML-DSA parameter set.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum MlDsaParam {
    /// ML-DSA-44
    MlDsa44,
    /// ML-DSA-65
    MlDsa65,
    /// ML-DSA-87
    MlDsa87,
}

impl MlDsaParam {
    /// All three parameter sets.
    pub const ALL: [MlDsaParam; 3] = [Self::MlDsa44, Self::MlDsa65, Self::MlDsa87];

    fn fns(self) -> &'static Fns {
        match self {
            Self::MlDsa44 => &mldsa44::FNS,
            Self::MlDsa65 => &mldsa65::FNS,
            Self::MlDsa87 => &mldsa87::FNS,
        }
    }
    /// `"ML-DSA-44"`, `"ML-DSA-65"` or `"ML-DSA-87"`.
    pub const fn name(self) -> &'static str {
        ["ML-DSA-44", "ML-DSA-65", "ML-DSA-87"][self as usize]
    }
    /// Public key length.
    pub const fn public_key_len(self) -> usize {
        [1312, 1952, 2592][self as usize]
    }
    /// Secret key length.
    pub const fn secret_key_len(self) -> usize {
        [2560, 4032, 4896][self as usize]
    }
    /// Signature length.
    pub const fn signature_len(self) -> usize {
        [2420, 3309, 4627][self as usize]
    }

    /// FIPS 204 Algorithm 6: derives `(pk, sk)` from the 32-byte seed `xi`.
    pub fn keygen_internal(self, xi: &[u8]) -> Result<(Vec<u8>, SecretKey)> {
        check_len("xi", xi, 32)?;
        let mut pk = vec![0u8; self.public_key_len()];
        let mut sk = SecretBytes::zeroed(self.secret_key_len());
        // SAFETY: buffer lengths match the parameter set.
        unsafe { (self.fns().keygen_internal)(pk.as_mut_ptr(), sk.0.as_mut_ptr(), xi.as_ptr()) };
        Ok((pk, sk))
    }

    /// FIPS 204 Algorithm 1: a fresh `(public_key, secret_key)` from OS randomness.
    #[cfg(feature = "os-rng")]
    pub fn keygen(self) -> Result<(Vec<u8>, SecretKey)> {
        let mut xi = Scratch([0u8; 32]);
        crate::fill_random(&mut xi.0)?;
        self.keygen_internal(&xi.0)
    }

    fn rnd(rnd: Randomness<'_>) -> Result<Scratch<32>> {
        let mut out = Scratch([0u8; 32]);
        match rnd {
            Randomness::Deterministic => {}
            Randomness::Hedged(r) => {
                check_len("rnd", r, 32)?;
                out.0.copy_from_slice(r);
            }
            #[cfg(feature = "os-rng")]
            Randomness::Os => crate::fill_random(&mut out.0)?,
        }
        Ok(out)
    }

    fn finish(self, sig: Vec<u8>, ok: bool) -> Result<Vec<u8>> {
        if ok {
            Ok(sig)
        } else {
            Err(Error::SigningFailed)
        }
    }

    /// FIPS 204 Algorithm 7: signs the raw message `msg`.
    pub fn sign_internal(self, sk: &[u8], msg: &[u8], rnd: Randomness<'_>) -> Result<Vec<u8>> {
        check_len("secret key", sk, self.secret_key_len())?;
        let rnd = Self::rnd(rnd)?;
        let mut sig = vec![0u8; self.signature_len()];
        // SAFETY: lengths checked above.
        let ok = unsafe {
            (self.fns().sign_internal)(sig.as_mut_ptr(), sk.as_ptr(), bytes_ptr(msg), msg.len() as u64, rnd.0.as_ptr())
        };
        self.finish(sig, ok)
    }

    /// FIPS 204 Algorithm 2: pure ML-DSA signature of `msg` under context `ctx` (at most 255 bytes).
    pub fn sign(self, sk: &[u8], msg: &[u8], ctx: &[u8], rnd: Randomness<'_>) -> Result<Vec<u8>> {
        check_len("secret key", sk, self.secret_key_len())?;
        check_ctx(ctx)?;
        let rnd = Self::rnd(rnd)?;
        let mut sig = vec![0u8; self.signature_len()];
        // SAFETY: lengths checked above.
        let ok = unsafe {
            (self.fns().sign)(
                sig.as_mut_ptr(), sk.as_ptr(), bytes_ptr(msg), msg.len() as u64, bytes_ptr(ctx), ctx.len() as u64, rnd.0.as_ptr(),
            )
        };
        self.finish(sig, ok)
    }

    /// Signs a caller-computed 64-byte message representative `mu` (FIPS 204 "external mu").
    pub fn sign_mu(self, sk: &[u8], mu: &[u8], rnd: Randomness<'_>) -> Result<Vec<u8>> {
        check_len("secret key", sk, self.secret_key_len())?;
        check_len("mu", mu, MU_LEN)?;
        let rnd = Self::rnd(rnd)?;
        let mut sig = vec![0u8; self.signature_len()];
        // SAFETY: lengths checked above.
        let ok = unsafe { (self.fns().sign_mu)(sig.as_mut_ptr(), sk.as_ptr(), mu.as_ptr(), rnd.0.as_ptr()) };
        self.finish(sig, ok)
    }

    /// FIPS 204 Algorithm 8. Returns `false` for any malformed input.
    pub fn verify_internal(self, pk: &[u8], msg: &[u8], sig: &[u8]) -> bool {
        if pk.len() != self.public_key_len() || sig.len() != self.signature_len() {
            return false;
        }
        // SAFETY: lengths checked above.
        unsafe { (self.fns().verify_internal)(pk.as_ptr(), bytes_ptr(msg), msg.len() as u64, sig.as_ptr()) }
    }

    /// FIPS 204 Algorithm 3. Returns `false` for any malformed input.
    pub fn verify(self, pk: &[u8], msg: &[u8], ctx: &[u8], sig: &[u8]) -> bool {
        if pk.len() != self.public_key_len() || sig.len() != self.signature_len() || ctx.len() > 255 {
            return false;
        }
        // SAFETY: lengths checked above.
        unsafe {
            (self.fns().verify)(pk.as_ptr(), bytes_ptr(msg), msg.len() as u64, bytes_ptr(ctx), ctx.len() as u64, sig.as_ptr())
        }
    }

    /// Verifies a signature over a caller-computed 64-byte `mu`.
    pub fn verify_mu(self, pk: &[u8], mu: &[u8], sig: &[u8]) -> bool {
        if pk.len() != self.public_key_len() || sig.len() != self.signature_len() || mu.len() != MU_LEN {
            return false;
        }
        // SAFETY: lengths checked above.
        unsafe { (self.fns().verify_mu)(pk.as_ptr(), mu.as_ptr(), sig.as_ptr()) }
    }
}

// ---- Prepared keys ----

#[cfg(cpq_mldsa_prepared)]
mod prepared_ffi {
    macro_rules! ffi_prepared {
        ($module:ident, $tag:literal) => {
            pub(super) mod $module {
                extern "C" {
                    #[link_name = concat!("pq_mldsa", $tag, "_prepare_pk")]
                    pub fn prepare_pk(ppk: *mut u32, pk: *const u8);
                    #[link_name = concat!("pq_mldsa", $tag, "_prepare_sk")]
                    pub fn prepare_sk(ppk: *mut u32, psk: *mut u32, sk: *const u8) -> bool;
                    #[link_name = concat!("pq_mldsa", $tag, "_sign_prepared")]
                    pub fn sign(
                        sig: *mut u8, ppk: *const u32, psk: *const u32, msg: *const u8, msg_len: u64,
                        ctx: *const u8, ctx_len: u64, rnd: *const u8,
                    ) -> bool;
                    #[link_name = concat!("pq_mldsa", $tag, "_verify_prepared")]
                    pub fn verify(ppk: *const u32, msg: *const u8, msg_len: u64, ctx: *const u8, ctx_len: u64, sig: *const u8) -> bool;
                }
            }
        };
    }
    ffi_prepared!(mldsa44, "44");
    ffi_prepared!(mldsa65, "65");
    ffi_prepared!(mldsa87, "87");
}

#[cfg(cpq_mldsa_prepared)]
macro_rules! dsa_dispatch {
    ($param:expr, $f:ident($($arg:expr),*)) => {
        match $param {
            MlDsaParam::MlDsa44 => prepared_ffi::mldsa44::$f($($arg),*),
            MlDsaParam::MlDsa65 => prepared_ffi::mldsa65::$f($($arg),*),
            MlDsaParam::MlDsa87 => prepared_ffi::mldsa87::$f($($arg),*),
        }
    };
}

#[cfg(cpq_mldsa_prepared)]
impl MlDsaParam {
    const fn prepared_pk_words(self) -> usize {
        [5136, 9232, 16400][self as usize]
    }
    const fn prepared_sk_words(self) -> usize {
        [3080, 4360, 5896][self as usize]
    }

    /// Expands `pk` once: the public matrix `Â`, `NTT(t1·2^d)` and `tr = H(pk)` are cached, so
    /// each [`PreparedPublicKey::verify`] skips the hashing and sampling. Use this when the same
    /// key verifies many signatures.
    pub fn prepare_public_key(self, pk: &[u8]) -> Result<PreparedPublicKey> {
        check_len("public key", pk, self.public_key_len())?;
        let mut words = vec![0u32; self.prepared_pk_words()].into_boxed_slice();
        // SAFETY: buffer lengths match the parameter set.
        unsafe { dsa_dispatch!(self, prepare_pk(words.as_mut_ptr(), pk.as_ptr())) };
        Ok(PreparedPublicKey { param: self, words })
    }

    /// Expands `sk` once for repeated [`PreparedSecretKey::sign`]. The key is checked for
    /// consistency first: `t = A·s1 + s2` is recomputed, and its `t0` and `tr` must match the
    /// encoding (otherwise [`Error::InvalidKey`]). The cached secret is wiped on drop.
    pub fn prepare_secret_key(self, sk: &[u8]) -> Result<PreparedSecretKey> {
        check_len("secret key", sk, self.secret_key_len())?;
        let mut words = vec![0u32; self.prepared_pk_words()].into_boxed_slice();
        let mut secret = SecretWords(vec![0u32; self.prepared_sk_words()].into_boxed_slice());
        // SAFETY: buffer lengths match the parameter set.
        let ok = unsafe { dsa_dispatch!(self, prepare_sk(words.as_mut_ptr(), secret.0.as_mut_ptr(), sk.as_ptr())) };
        if ok {
            Ok(PreparedSecretKey { pk: PreparedPublicKey { param: self, words }, secret })
        } else {
            Err(Error::InvalidKey)
        }
    }
}

/// An ML-DSA public key with its matrix, `NTT(t1)` and `tr` cached.
/// An in-memory cache for this build only, not a serialization format.
#[cfg(cpq_mldsa_prepared)]
#[derive(Clone, PartialEq, Eq)]
pub struct PreparedPublicKey {
    param: MlDsaParam,
    words: Box<[u32]>,
}

#[cfg(cpq_mldsa_prepared)]
impl core::fmt::Debug for PreparedPublicKey {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        write!(f, "PreparedPublicKey({})", self.param.name())
    }
}

#[cfg(cpq_mldsa_prepared)]
impl PreparedPublicKey {
    /// The parameter set.
    pub fn param(&self) -> MlDsaParam {
        self.param
    }

    /// FIPS 204 Algorithm 3; same result as [`MlDsaParam::verify`] on the original key.
    /// Returns `false` for any malformed input.
    pub fn verify(&self, msg: &[u8], ctx: &[u8], sig: &[u8]) -> bool {
        if sig.len() != self.param.signature_len() || ctx.len() > 255 {
            return false;
        }
        // SAFETY: lengths checked above.
        unsafe {
            dsa_dispatch!(
                self.param,
                verify(self.words.as_ptr(), bytes_ptr(msg), msg.len() as u64, bytes_ptr(ctx), ctx.len() as u64, sig.as_ptr())
            )
        }
    }
}

/// An ML-DSA secret key with its matrix and the NTT forms of `s1`, `s2`, `t0` cached.
/// The secret part is wiped on drop. An in-memory cache for this build only.
#[cfg(cpq_mldsa_prepared)]
pub struct PreparedSecretKey {
    pk: PreparedPublicKey,
    secret: SecretWords<u32>,
}

#[cfg(cpq_mldsa_prepared)]
impl core::fmt::Debug for PreparedSecretKey {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        write!(f, "PreparedSecretKey({}, [REDACTED])", self.pk.param.name())
    }
}

#[cfg(cpq_mldsa_prepared)]
impl PreparedSecretKey {
    /// The parameter set.
    pub fn param(&self) -> MlDsaParam {
        self.pk.param
    }

    /// The matching prepared public key (recomputed from the secret key).
    pub fn public_key(&self) -> &PreparedPublicKey {
        &self.pk
    }

    /// FIPS 204 Algorithm 2: pure ML-DSA signature of `msg` under context `ctx` (at most 255
    /// bytes); byte-identical to [`MlDsaParam::sign`] on the original key.
    pub fn sign(&self, msg: &[u8], ctx: &[u8], rnd: Randomness<'_>) -> Result<Vec<u8>> {
        check_ctx(ctx)?;
        let rnd = MlDsaParam::rnd(rnd)?;
        let mut sig = vec![0u8; self.pk.param.signature_len()];
        // SAFETY: lengths checked above.
        let ok = unsafe {
            dsa_dispatch!(
                self.pk.param,
                sign(
                    sig.as_mut_ptr(), self.pk.words.as_ptr(), self.secret.0.as_ptr(), bytes_ptr(msg), msg.len() as u64,
                    bytes_ptr(ctx), ctx.len() as u64, rnd.0.as_ptr()
                )
            )
        };
        self.pk.param.finish(sig, ok)
    }
}

#[cfg(cpq_mldsa_prepared)]
use crate::SecretWords;
