//! Safe Rust bindings for **clever-pq**: formally verified, constant-time implementations of
//! FIPS 205 SLH-DSA (all 12 parameter sets), FIPS 203 ML-KEM and FIPS 204 ML-DSA.
//!
//! The crate compiles the single-file C amalgamation (`dist/clever_pq.c`) with the system C
//! compiler through the `cc` crate. No Clever toolchain, Zig, or other build tooling is needed.
//!
//! ```no_run
//! # #[cfg(all(cpq_slhdsa, feature = "os-rng"))] {
//! use clever_pq::slh_dsa::SlhDsaParam;
//! use clever_pq::Randomness;
//!
//! let p = SlhDsaParam::Sha2_128f;
//! let (pk, sk) = p.keygen().unwrap();
//! let sig = p.sign(&sk, b"hello", b"", Randomness::Os).unwrap();
//! assert!(p.verify(&pk, b"hello", b"", &sig));
//! # }
//! ```
//!
//! Cargo features: `slh-dsa`, `ml-kem`, `ml-dsa` (one per algorithm family) and `os-rng`
//! (OS-randomness helpers, via `getrandom`). All are on by default. A family module exists
//! only if its feature is on *and* the C source exports it (`build.rs` warns otherwise).

#![deny(unsafe_op_in_unsafe_fn)]
#![warn(missing_docs)]

use core::fmt;
use core::ops::Deref;

// `cpq_*` is set by build.rs when the feature is enabled *and* the C source exports the family.
#[cfg(cpq_mldsa)]
pub mod ml_dsa;
#[cfg(cpq_mlkem)]
pub mod ml_kem;
#[cfg(cpq_slhdsa)]
pub mod slh_dsa;

/// Errors reported by the safe API. Verification never errors: it returns `false`.
#[derive(Debug, Clone, PartialEq, Eq)]
#[non_exhaustive]
pub enum Error {
    /// An input had the wrong length for the selected parameter set.
    InvalidLength {
        /// Which input (`"secret key"`, `"addrnd"`, ...).
        what: &'static str,
        /// The length the parameter set requires.
        expected: usize,
        /// The length that was passed.
        actual: usize,
    },
    /// A context string longer than the 255 bytes FIPS 204/205 allow.
    ContextTooLong(usize),
    /// The fault-hardened signer's self-check failed (a fault, or an inconsistent secret key).
    /// No signature is released.
    FaultDetected,
    /// The signer reported failure.
    SigningFailed,
    /// An ML-KEM key failed the FIPS 203 input check (§7.2 / §7.3).
    InvalidKey,
    /// The OS random number generator failed.
    Rng,
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Error::InvalidLength { what, expected, actual } => {
                write!(f, "invalid {what} length: expected {expected} bytes, got {actual}")
            }
            Error::ContextTooLong(n) => write!(f, "context is {n} bytes; at most 255 are allowed"),
            Error::FaultDetected => f.write_str("fault detected while signing; signature withheld"),
            Error::SigningFailed => f.write_str("signing failed"),
            Error::InvalidKey => f.write_str("key failed the FIPS 203 input check"),
            Error::Rng => f.write_str("OS random number generator failed"),
        }
    }
}

impl std::error::Error for Error {}

/// Result alias for this crate.
pub type Result<T> = core::result::Result<T, Error>;

/// Where a signer's randomness comes from.
///
/// For SLH-DSA this is `opt_rand` (`n` bytes); for ML-DSA it is `rnd` (32 bytes).
#[derive(Clone, Copy, Debug)]
pub enum Randomness<'a> {
    /// The deterministic variant: SLH-DSA uses `opt_rand = PK.seed`, ML-DSA uses `rnd = 0^32`.
    Deterministic,
    /// The hedged variant with caller-supplied randomness (known-answer tests, ACVP).
    Hedged(&'a [u8]),
    /// The hedged variant with fresh OS randomness. This is the recommended default.
    #[cfg(feature = "os-rng")]
    Os,
}

#[cfg(feature = "os-rng")]
#[allow(clippy::derivable_impls)] // the default variant only exists with `os-rng`
impl Default for Randomness<'_> {
    fn default() -> Self {
        Randomness::Os
    }
}

/// Secret bytes (a secret key or shared secret). They are wiped when dropped, and `Debug`
/// does not print them.
#[derive(Clone, PartialEq, Eq)]
pub struct SecretBytes(pub(crate) Box<[u8]>);

/// A secret key.
pub type SecretKey = SecretBytes;

/// An ML-KEM shared secret.
pub type SharedSecret = SecretBytes;

impl SecretBytes {
    pub(crate) fn zeroed(len: usize) -> Self {
        SecretBytes(vec![0u8; len].into_boxed_slice())
    }
    /// Wraps existing secret bytes.
    pub fn from_bytes(bytes: &[u8]) -> Self {
        SecretBytes(bytes.into())
    }
    /// The raw secret bytes.
    pub fn as_bytes(&self) -> &[u8] {
        &self.0
    }
}

impl Deref for SecretBytes {
    type Target = [u8];
    fn deref(&self) -> &[u8] {
        &self.0
    }
}

impl AsRef<[u8]> for SecretBytes {
    fn as_ref(&self) -> &[u8] {
        &self.0
    }
}

impl fmt::Debug for SecretBytes {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "SecretBytes([REDACTED; {}])", self.0.len())
    }
}

impl Drop for SecretBytes {
    fn drop(&mut self) {
        wipe(&mut self.0);
    }
}

/// Fixed-size secret scratch (seeds, randomness) wiped on drop.
#[allow(dead_code)] // unused in some feature combinations
pub(crate) struct Scratch<const N: usize>(pub(crate) [u8; N]);

impl<const N: usize> Drop for Scratch<N> {
    fn drop(&mut self) {
        wipe(&mut self.0);
    }
}

/// Secret machine words (a prepared secret key), wiped on drop.
#[allow(dead_code)] // unused in some feature combinations
pub(crate) struct SecretWords<T: Copy + Default>(pub(crate) Box<[T]>);

impl<T: Copy + Default> Drop for SecretWords<T> {
    fn drop(&mut self) {
        for w in self.0.iter_mut() {
            // SAFETY: `w` is a valid, aligned, exclusive reference.
            unsafe { core::ptr::write_volatile(w, T::default()) };
        }
        core::sync::atomic::compiler_fence(core::sync::atomic::Ordering::SeqCst);
    }
}

pub(crate) fn wipe(buf: &mut [u8]) {
    for b in buf.iter_mut() {
        // SAFETY: `b` is a valid, aligned, exclusive reference.
        unsafe { core::ptr::write_volatile(b, 0) };
    }
    core::sync::atomic::compiler_fence(core::sync::atomic::Ordering::SeqCst);
}

#[allow(dead_code)]
pub(crate) fn fill_random(buf: &mut [u8]) -> Result<()> {
    #[cfg(feature = "os-rng")]
    {
        getrandom::getrandom(buf).map_err(|_| Error::Rng)
    }
    #[cfg(not(feature = "os-rng"))]
    {
        let _ = buf;
        Err(Error::Rng)
    }
}

pub(crate) fn check_len(what: &'static str, bytes: &[u8], expected: usize) -> Result<()> {
    if bytes.len() == expected {
        Ok(())
    } else {
        Err(Error::InvalidLength { what, expected, actual: bytes.len() })
    }
}

#[allow(dead_code)]
pub(crate) fn check_ctx(ctx: &[u8]) -> Result<()> {
    if ctx.len() > 255 {
        Err(Error::ContextTooLong(ctx.len()))
    } else {
        Ok(())
    }
}

#[allow(dead_code)]
static EMPTY: [u8; 1] = [0];

/// A pointer for a `(ptr, len)` byte string. Empty slices get a real one-byte object
/// so the C side never sees a dangling pointer.
#[allow(dead_code)]
#[inline]
pub(crate) fn bytes_ptr(s: &[u8]) -> *const u8 {
    if s.is_empty() {
        EMPTY.as_ptr()
    } else {
        s.as_ptr()
    }
}
