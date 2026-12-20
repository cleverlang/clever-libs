//! FIPS 205 SLH-DSA (stateless hash-based signatures), all 12 approved parameter sets.
//!
//! Every operation is a method on [`SlhDsaParam`]:
//!
//! | method              | FIPS 205                                        |
//! |---------------------|-------------------------------------------------|
//! | `keygen_internal`   | Algorithm 18 `slh_keygen_internal`              |
//! | `keygen`            | Algorithm 21 `slh_keygen` (OS randomness)       |
//! | `sign_internal`     | Algorithm 19 `slh_sign_internal`                |
//! | `sign`              | Algorithm 22 `slh_sign` (pure, with context)    |
//! | `sign_hardened`     | `sign` + fault detection before release         |
//! | `sign_prehash`      | Algorithm 23 `hash_slh_sign`                    |
//! | `verify_internal`   | Algorithm 20 `slh_verify_internal`              |
//! | `verify`            | Algorithm 24 `slh_verify`                       |
//! | `verify_prehash`    | Algorithm 25 `hash_slh_verify`                  |

use crate::{bytes_ptr, check_ctx, check_len, Error, Randomness, Result, Scratch, SecretKey};
use core::fmt;
use core::str::FromStr;

type KeygenFn = unsafe extern "C" fn(*mut u8, *mut u8, *const u8, *const u8, *const u8);
type SignInternalFn = unsafe extern "C" fn(*mut u8, *const u8, *const u8, u64, *const u8, bool);
type SignFn = unsafe extern "C" fn(*mut u8, *const u8, *const u8, u64, *const u8, u64, *const u8, bool) -> bool;
type SignPrehashFn =
    unsafe extern "C" fn(*mut u8, *const u8, *const u8, u64, *const u8, u64, u8, *const u8, bool) -> bool;
type VerifyInternalFn = unsafe extern "C" fn(*const u8, *const u8, u64, *const u8) -> bool;
type VerifyFn = unsafe extern "C" fn(*const u8, *const u8, u64, *const u8, u64, *const u8) -> bool;
type VerifyPrehashFn = unsafe extern "C" fn(*const u8, *const u8, u64, *const u8, u64, u8, *const u8) -> bool;

struct Fns {
    keygen_internal: KeygenFn,
    sign_internal: SignInternalFn,
    sign: SignFn,
    sign_hardened: SignFn,
    sign_prehash: SignPrehashFn,
    verify_internal: VerifyInternalFn,
    verify: VerifyFn,
    verify_prehash: VerifyPrehashFn,
}

macro_rules! ffi_set {
    ($module:ident, $tag:literal) => {
        mod $module {
            extern "C" {
                #[link_name = concat!("pq_slhdsa_", $tag, "_keygen_internal")]
                pub fn keygen_internal(pk: *mut u8, sk: *mut u8, sk_seed: *const u8, sk_prf: *const u8, pk_seed: *const u8);
                #[link_name = concat!("pq_slhdsa_", $tag, "_sign_internal")]
                pub fn sign_internal(sig: *mut u8, sk: *const u8, msg: *const u8, msg_len: u64, addrnd: *const u8, hedged: bool);
                #[link_name = concat!("pq_slhdsa_", $tag, "_sign")]
                pub fn sign(sig: *mut u8, sk: *const u8, msg: *const u8, msg_len: u64, ctx: *const u8, ctx_len: u64, addrnd: *const u8, hedged: bool) -> bool;
                #[link_name = concat!("pq_slhdsa_", $tag, "_sign_hardened")]
                pub fn sign_hardened(sig: *mut u8, sk: *const u8, msg: *const u8, msg_len: u64, ctx: *const u8, ctx_len: u64, addrnd: *const u8, hedged: bool) -> bool;
                #[link_name = concat!("pq_slhdsa_", $tag, "_sign_prehash")]
                pub fn sign_prehash(sig: *mut u8, sk: *const u8, msg: *const u8, msg_len: u64, ctx: *const u8, ctx_len: u64, ph_id: u8, addrnd: *const u8, hedged: bool) -> bool;
                #[link_name = concat!("pq_slhdsa_", $tag, "_verify_internal")]
                pub fn verify_internal(pk: *const u8, msg: *const u8, msg_len: u64, sig: *const u8) -> bool;
                #[link_name = concat!("pq_slhdsa_", $tag, "_verify")]
                pub fn verify(pk: *const u8, msg: *const u8, msg_len: u64, ctx: *const u8, ctx_len: u64, sig: *const u8) -> bool;
                #[link_name = concat!("pq_slhdsa_", $tag, "_verify_prehash")]
                pub fn verify_prehash(pk: *const u8, msg: *const u8, msg_len: u64, ctx: *const u8, ctx_len: u64, ph_id: u8, sig: *const u8) -> bool;
            }
            pub(super) static FNS: super::Fns = super::Fns {
                keygen_internal, sign_internal, sign, sign_hardened, sign_prehash,
                verify_internal, verify, verify_prehash,
            };
        }
    };
}

ffi_set!(sha2_128s, "sha2_128s");
ffi_set!(sha2_128f, "sha2_128f");
ffi_set!(sha2_192s, "sha2_192s");
ffi_set!(sha2_192f, "sha2_192f");
ffi_set!(sha2_256s, "sha2_256s");
ffi_set!(sha2_256f, "sha2_256f");
ffi_set!(shake_128s, "shake_128s");
ffi_set!(shake_128f, "shake_128f");
ffi_set!(shake_192s, "shake_192s");
ffi_set!(shake_192f, "shake_192f");
ffi_set!(shake_256s, "shake_256s");
ffi_set!(shake_256f, "shake_256f");

/// An SLH-DSA parameter set (FIPS 205 Table 2).
#[allow(non_camel_case_types)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum SlhDsaParam {
    /// SLH-DSA-SHA2-128s
    Sha2_128s,
    /// SLH-DSA-SHA2-128f
    Sha2_128f,
    /// SLH-DSA-SHA2-192s
    Sha2_192s,
    /// SLH-DSA-SHA2-192f
    Sha2_192f,
    /// SLH-DSA-SHA2-256s
    Sha2_256s,
    /// SLH-DSA-SHA2-256f
    Sha2_256f,
    /// SLH-DSA-SHAKE-128s
    Shake_128s,
    /// SLH-DSA-SHAKE-128f
    Shake_128f,
    /// SLH-DSA-SHAKE-192s
    Shake_192s,
    /// SLH-DSA-SHAKE-192f
    Shake_192f,
    /// SLH-DSA-SHAKE-256s
    Shake_256s,
    /// SLH-DSA-SHAKE-256f
    Shake_256f,
}

impl SlhDsaParam {
    /// All 12 parameter sets, SHA2 first, in FIPS 205 order.
    pub const ALL: [SlhDsaParam; 12] = [
        Self::Sha2_128s, Self::Sha2_128f, Self::Sha2_192s, Self::Sha2_192f, Self::Sha2_256s, Self::Sha2_256f,
        Self::Shake_128s, Self::Shake_128f, Self::Shake_192s, Self::Shake_192f, Self::Shake_256s, Self::Shake_256f,
    ];

    fn fns(self) -> &'static Fns {
        match self {
            Self::Sha2_128s => &sha2_128s::FNS,
            Self::Sha2_128f => &sha2_128f::FNS,
            Self::Sha2_192s => &sha2_192s::FNS,
            Self::Sha2_192f => &sha2_192f::FNS,
            Self::Sha2_256s => &sha2_256s::FNS,
            Self::Sha2_256f => &sha2_256f::FNS,
            Self::Shake_128s => &shake_128s::FNS,
            Self::Shake_128f => &shake_128f::FNS,
            Self::Shake_192s => &shake_192s::FNS,
            Self::Shake_192f => &shake_192f::FNS,
            Self::Shake_256s => &shake_256s::FNS,
            Self::Shake_256f => &shake_256f::FNS,
        }
    }

    /// The FIPS 205 name, e.g. `"SLH-DSA-SHA2-128s"`.
    pub const fn name(self) -> &'static str {
        [
            "SLH-DSA-SHA2-128s", "SLH-DSA-SHA2-128f", "SLH-DSA-SHA2-192s", "SLH-DSA-SHA2-192f",
            "SLH-DSA-SHA2-256s", "SLH-DSA-SHA2-256f", "SLH-DSA-SHAKE-128s", "SLH-DSA-SHAKE-128f",
            "SLH-DSA-SHAKE-192s", "SLH-DSA-SHAKE-192f", "SLH-DSA-SHAKE-256s", "SLH-DSA-SHAKE-256f",
        ][self as usize]
    }

    /// The C ABI tag, e.g. `"sha2_128s"` (as in `pq_slhdsa_sha2_128s_sign`).
    pub const fn tag(self) -> &'static str {
        [
            "sha2_128s", "sha2_128f", "sha2_192s", "sha2_192f", "sha2_256s", "sha2_256f",
            "shake_128s", "shake_128f", "shake_192s", "shake_192f", "shake_256s", "shake_256f",
        ][self as usize]
    }

    /// The security parameter `n` in bytes (16, 24 or 32).
    pub const fn n(self) -> usize {
        [16, 16, 24, 24, 32, 32][self as usize % 6]
    }
    /// Public key length (`2n`).
    pub const fn public_key_len(self) -> usize {
        2 * self.n()
    }
    /// Secret key length (`4n`).
    pub const fn secret_key_len(self) -> usize {
        4 * self.n()
    }
    /// Signature length.
    pub const fn signature_len(self) -> usize {
        [7856, 17088, 16224, 35664, 29792, 49856][self as usize % 6]
    }

    /// Algorithm 18: derives a key pair from `SK.seed`, `SK.prf` and `PK.seed` (`n` bytes each).
    pub fn keygen_internal(self, sk_seed: &[u8], sk_prf: &[u8], pk_seed: &[u8]) -> Result<(Vec<u8>, SecretKey)> {
        let n = self.n();
        check_len("SK.seed", sk_seed, n)?;
        check_len("SK.prf", sk_prf, n)?;
        check_len("PK.seed", pk_seed, n)?;
        let mut pk = vec![0u8; self.public_key_len()];
        let mut sk = SecretKey::zeroed(self.secret_key_len());
        // SAFETY: every buffer has the exact length the parameter set's ABI requires.
        unsafe {
            (self.fns().keygen_internal)(pk.as_mut_ptr(), sk.0.as_mut_ptr(), sk_seed.as_ptr(), sk_prf.as_ptr(), pk_seed.as_ptr())
        };
        Ok((pk, sk))
    }

    /// Algorithm 21: generates a fresh key pair from OS randomness. Returns `(public_key, secret_key)`.
    #[cfg(feature = "os-rng")]
    pub fn keygen(self) -> Result<(Vec<u8>, SecretKey)> {
        let n = self.n();
        let mut seeds = Scratch([0u8; 96]);
        crate::fill_random(&mut seeds.0[..3 * n])?;
        self.keygen_internal(&seeds.0[..n], &seeds.0[n..2 * n], &seeds.0[2 * n..3 * n])
    }

    /// Resolves `rnd` into the `(addrnd, hedged)` pair of the C ABI.
    fn randomness(self, rnd: Randomness<'_>) -> Result<(Scratch<32>, bool)> {
        let n = self.n();
        let mut addrnd = Scratch([0u8; 32]);
        let hedged = match rnd {
            Randomness::Deterministic => false,
            Randomness::Hedged(r) => {
                check_len("addrnd", r, n)?;
                addrnd.0[..n].copy_from_slice(r);
                true
            }
            #[cfg(feature = "os-rng")]
            Randomness::Os => {
                crate::fill_random(&mut addrnd.0[..n])?;
                true
            }
        };
        Ok((addrnd, hedged))
    }

    /// Algorithm 19: signs the raw message `msg` (no domain separation or context).
    pub fn sign_internal(self, sk: &[u8], msg: &[u8], rnd: Randomness<'_>) -> Result<Vec<u8>> {
        check_len("secret key", sk, self.secret_key_len())?;
        let (addrnd, hedged) = self.randomness(rnd)?;
        let mut sig = vec![0u8; self.signature_len()];
        // SAFETY: lengths checked above; addrnd holds at least n bytes.
        unsafe {
            (self.fns().sign_internal)(sig.as_mut_ptr(), sk.as_ptr(), bytes_ptr(msg), msg.len() as u64, addrnd.0.as_ptr(), hedged)
        };
        Ok(sig)
    }

    fn sign_with(self, f: SignFn, sk: &[u8], msg: &[u8], ctx: &[u8], rnd: Randomness<'_>, fail: Error) -> Result<Vec<u8>> {
        check_len("secret key", sk, self.secret_key_len())?;
        check_ctx(ctx)?;
        let (addrnd, hedged) = self.randomness(rnd)?;
        let mut sig = vec![0u8; self.signature_len()];
        // SAFETY: lengths checked above; addrnd holds at least n bytes.
        let ok = unsafe {
            f(sig.as_mut_ptr(), sk.as_ptr(), bytes_ptr(msg), msg.len() as u64, bytes_ptr(ctx), ctx.len() as u64, addrnd.0.as_ptr(), hedged)
        };
        if ok {
            Ok(sig)
        } else {
            Err(fail)
        }
    }

    /// Algorithm 22: pure SLH-DSA signature of `msg` under context `ctx` (at most 255 bytes).
    pub fn sign(self, sk: &[u8], msg: &[u8], ctx: &[u8], rnd: Randomness<'_>) -> Result<Vec<u8>> {
        self.sign_with(self.fns().sign, sk, msg, ctx, rnd, Error::SigningFailed)
    }

    /// Like [`sign`](Self::sign), but recomputes and verifies the signature before releasing it.
    /// Returns [`Error::FaultDetected`] on a fault or an internally inconsistent secret key.
    pub fn sign_hardened(self, sk: &[u8], msg: &[u8], ctx: &[u8], rnd: Randomness<'_>) -> Result<Vec<u8>> {
        self.sign_with(self.fns().sign_hardened, sk, msg, ctx, rnd, Error::FaultDetected)
    }

    /// Algorithm 23: HashSLH-DSA. `msg` is the raw message; the library computes `PH(msg)`.
    pub fn sign_prehash(self, sk: &[u8], msg: &[u8], ctx: &[u8], ph: PreHash, rnd: Randomness<'_>) -> Result<Vec<u8>> {
        check_len("secret key", sk, self.secret_key_len())?;
        check_ctx(ctx)?;
        let (addrnd, hedged) = self.randomness(rnd)?;
        let mut sig = vec![0u8; self.signature_len()];
        // SAFETY: lengths checked above; addrnd holds at least n bytes; ph is a valid id.
        let ok = unsafe {
            (self.fns().sign_prehash)(
                sig.as_mut_ptr(), sk.as_ptr(), bytes_ptr(msg), msg.len() as u64,
                bytes_ptr(ctx), ctx.len() as u64, ph as u8, addrnd.0.as_ptr(), hedged,
            )
        };
        if ok {
            Ok(sig)
        } else {
            Err(Error::SigningFailed)
        }
    }

    /// Algorithm 20. Returns `false` for any malformed input, including a wrong-length signature.
    pub fn verify_internal(self, pk: &[u8], msg: &[u8], sig: &[u8]) -> bool {
        if pk.len() != self.public_key_len() || sig.len() != self.signature_len() {
            return false;
        }
        // SAFETY: lengths checked above.
        unsafe { (self.fns().verify_internal)(pk.as_ptr(), bytes_ptr(msg), msg.len() as u64, sig.as_ptr()) }
    }

    /// Algorithm 24. Returns `false` for any malformed input (wrong lengths, context over 255 bytes).
    pub fn verify(self, pk: &[u8], msg: &[u8], ctx: &[u8], sig: &[u8]) -> bool {
        if pk.len() != self.public_key_len() || sig.len() != self.signature_len() || ctx.len() > 255 {
            return false;
        }
        // SAFETY: lengths checked above.
        unsafe {
            (self.fns().verify)(pk.as_ptr(), bytes_ptr(msg), msg.len() as u64, bytes_ptr(ctx), ctx.len() as u64, sig.as_ptr())
        }
    }

    /// Algorithm 25: HashSLH-DSA verification of the raw message `msg`.
    pub fn verify_prehash(self, pk: &[u8], msg: &[u8], ctx: &[u8], ph: PreHash, sig: &[u8]) -> bool {
        if pk.len() != self.public_key_len() || sig.len() != self.signature_len() || ctx.len() > 255 {
            return false;
        }
        // SAFETY: lengths checked above; ph is a valid id.
        unsafe {
            (self.fns().verify_prehash)(
                pk.as_ptr(), bytes_ptr(msg), msg.len() as u64, bytes_ptr(ctx), ctx.len() as u64, ph as u8, sig.as_ptr(),
            )
        }
    }
}

impl fmt::Display for SlhDsaParam {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(self.name())
    }
}

/// Error returned when parsing an unknown parameter-set or pre-hash name.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct UnknownName(pub String);

impl fmt::Display for UnknownName {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "unknown name {:?}", self.0)
    }
}

impl std::error::Error for UnknownName {}

impl FromStr for SlhDsaParam {
    type Err = UnknownName;
    /// Accepts `"SLH-DSA-SHA2-128s"`, `"sha2_128s"`, `"SHA2-128S"`, ...
    fn from_str(s: &str) -> core::result::Result<Self, UnknownName> {
        let norm = s.to_ascii_lowercase().replace('-', "_");
        let norm = norm.strip_prefix("slh_dsa_").unwrap_or(&norm);
        Self::ALL.into_iter().find(|p| p.tag() == norm).ok_or_else(|| UnknownName(s.to_owned()))
    }
}

/// The pre-hash function of HashSLH-DSA (the `ph_id` of the C ABI).
#[allow(non_camel_case_types)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
#[repr(u8)]
pub enum PreHash {
    /// SHA-256
    Sha2_256 = 1,
    /// SHA-512
    Sha2_512 = 2,
    /// SHAKE128 with 256-bit output
    Shake128 = 3,
    /// SHAKE256 with 512-bit output
    Shake256 = 4,
    /// SHA-224
    Sha2_224 = 5,
    /// SHA-384
    Sha2_384 = 6,
    /// SHA-512/224
    Sha2_512_224 = 7,
    /// SHA-512/256
    Sha2_512_256 = 8,
    /// SHA3-224
    Sha3_224 = 9,
    /// SHA3-256
    Sha3_256 = 10,
    /// SHA3-384
    Sha3_384 = 11,
    /// SHA3-512
    Sha3_512 = 12,
}

impl PreHash {
    /// All 12 pre-hash functions in `ph_id` order.
    pub const ALL: [PreHash; 12] = [
        Self::Sha2_256, Self::Sha2_512, Self::Shake128, Self::Shake256, Self::Sha2_224, Self::Sha2_384,
        Self::Sha2_512_224, Self::Sha2_512_256, Self::Sha3_224, Self::Sha3_256, Self::Sha3_384, Self::Sha3_512,
    ];

    /// The ACVP `hashAlg` name, e.g. `"SHA2-512/256"`.
    pub const fn name(self) -> &'static str {
        [
            "SHA2-256", "SHA2-512", "SHAKE-128", "SHAKE-256", "SHA2-224", "SHA2-384",
            "SHA2-512/224", "SHA2-512/256", "SHA3-224", "SHA3-256", "SHA3-384", "SHA3-512",
        ][self as usize - 1]
    }

    /// The `ph_id` passed to the C ABI (1..=12).
    pub const fn id(self) -> u8 {
        self as u8
    }

    /// The inverse of [`id`](Self::id).
    pub fn from_id(id: u8) -> Option<Self> {
        Self::ALL.get((id as usize).wrapping_sub(1)).copied()
    }
}

impl FromStr for PreHash {
    type Err = UnknownName;
    /// Accepts ACVP names (`"SHA2-256"`, `"SHAKE-128"`, `"SHA3-512"`, ...), case-insensitively.
    fn from_str(s: &str) -> core::result::Result<Self, UnknownName> {
        Self::ALL.into_iter().find(|p| p.name().eq_ignore_ascii_case(s)).ok_or_else(|| UnknownName(s.to_owned()))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn metadata() {
        for (i, p) in SlhDsaParam::ALL.into_iter().enumerate() {
            assert_eq!(p as usize, i);
            assert_eq!(p.name().parse::<SlhDsaParam>().unwrap(), p);
            assert_eq!(p.tag().parse::<SlhDsaParam>().unwrap(), p);
        }
        for p in PreHash::ALL {
            assert_eq!(PreHash::from_id(p.id()), Some(p));
            assert_eq!(p.name().parse::<PreHash>().unwrap(), p);
        }
        assert_eq!(PreHash::from_id(0), None);
        assert_eq!(PreHash::from_id(13), None);
    }
}
