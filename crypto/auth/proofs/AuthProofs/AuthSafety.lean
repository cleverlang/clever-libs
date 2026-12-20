/-
  AuthProofs/AuthSafety.lean

  Standalone Lean 4 kernel proofs for JWT/COSE algorithm & key-type confinement,
  JWT temporal claim enforcement, and WebAuthn/FIDO2 bitflags & sign-count safety.
  Pure Lean 4 stdlib (zero Mathlib, complete kernel-checked proofs).
-/

namespace AuthProofs.AuthSafety

-- ---- 1. JWT Algorithm & Key-Type Confinement ----

inductive JwtAlg where
  | none | hs256 | es256 | eddsa
  deriving DecidableEq, Repr

inductive JwtKeyKind where
  | none | hmac | p256 | ed25519
  deriving DecidableEq, Repr

def jwtAlgKeyAllowed (hdrAlg expectedAlg : JwtAlg) (keyKind : JwtKeyKind) : Bool :=
  match hdrAlg, expectedAlg, keyKind with
  | .hs256, .hs256, .hmac    => true
  | .es256, .es256, .p256    => true
  | .eddsa, .eddsa, .ed25519 => true
  | _, _, _                  => false

theorem jwt_alg_none_never_allowed (expAlg : JwtAlg) (k : JwtKeyKind) :
    jwtAlgKeyAllowed .none expAlg k = false := by
  cases expAlg <;> cases k <;> rfl

theorem jwt_expected_none_never_allowed (hdrAlg : JwtAlg) (k : JwtKeyKind) :
    jwtAlgKeyAllowed hdrAlg .none k = false := by
  cases hdrAlg <;> cases k <;> rfl

theorem jwt_header_pinned_to_expected (hdrAlg expAlg : JwtAlg) (k : JwtKeyKind)
    (h : jwtAlgKeyAllowed hdrAlg expAlg k = true) :
    hdrAlg = expAlg ∧ hdrAlg ≠ .none := by
  cases hdrAlg <;> cases expAlg <;> cases k <;> simp [jwtAlgKeyAllowed] at h ⊢

theorem jwt_key_uniquely_determined (hdrAlg expAlg : JwtAlg) (k1 k2 : JwtKeyKind)
    (h1 : jwtAlgKeyAllowed hdrAlg expAlg k1 = true)
    (h2 : jwtAlgKeyAllowed hdrAlg expAlg k2 = true) :
    k1 = k2 := by
  cases hdrAlg <;> cases expAlg <;> cases k1 <;> cases k2 <;> simp [jwtAlgKeyAllowed] at h1 h2 ⊢

/-- Key confusion impossibility: an HMAC key can never verify an asymmetric JWT and vice versa. -/
theorem jwt_no_hmac_asymmetric_confusion (expAlg : JwtAlg) :
    jwtAlgKeyAllowed .es256 expAlg .hmac = false ∧
    jwtAlgKeyAllowed .eddsa expAlg .hmac = false ∧
    jwtAlgKeyAllowed .hs256 expAlg .p256 = false ∧
    jwtAlgKeyAllowed .hs256 expAlg .ed25519 = false := by
  cases expAlg <;> decide

-- ---- 2. COSE Algorithm & Key-Type Confinement ----

inductive CoseAlg where
  | none | es256 | eddsa
  deriving DecidableEq, Repr

inductive CoseKty where
  | none | okp | ec2
  deriving DecidableEq, Repr

def coseAlgMatchesKey (alg : CoseAlg) (kty : CoseKty) : Bool :=
  match alg, kty with
  | .es256, .ec2 => true
  | .eddsa, .okp => true
  | _, _         => false

theorem cose_none_never_allowed (kty : CoseKty) :
    coseAlgMatchesKey .none kty = false := by
  cases kty <;> rfl

theorem cose_no_key_confusion :
    coseAlgMatchesKey .es256 .okp = false ∧
    coseAlgMatchesKey .eddsa .ec2 = false ∧
    coseAlgMatchesKey .es256 .none = false ∧
    coseAlgMatchesKey .eddsa .none = false := by
  decide

theorem cose_alg_determines_kty (alg : CoseAlg) (k1 k2 : CoseKty)
    (h1 : coseAlgMatchesKey alg k1 = true) (h2 : coseAlgMatchesKey alg k2 = true) :
    k1 = k2 := by
  cases alg <;> cases k1 <;> cases k2 <;> simp [coseAlgMatchesKey] at h1 h2 ⊢

-- ---- 3. JWT Temporal Claims Safety (exp / nbf / iat) ----

def jwtExpValid (nowSec expSec leewaySec : Nat) : Prop :=
  nowSec < expSec + leewaySec

def jwtNbfValid (nowSec nbfSec leewaySec : Nat) : Prop :=
  nbfSec ≤ nowSec + leewaySec

theorem jwt_expired_rejected_zero_leeway (nowSec expSec : Nat) (h : expSec ≤ nowSec) :
    ¬ jwtExpValid nowSec expSec 0 := by
  unfold jwtExpValid; omega

theorem jwt_not_yet_valid_rejected_zero_leeway (nowSec nbfSec : Nat) (h : nowSec < nbfSec) :
    ¬ jwtNbfValid nowSec nbfSec 0 := by
  unfold jwtNbfValid; omega

theorem jwt_valid_window_consistent (nowSec expSec nbfSec : Nat)
    (he : jwtExpValid nowSec expSec 0) (hn : jwtNbfValid nowSec nbfSec 0) :
    nbfSec < expSec := by
  unfold jwtExpValid at he
  unfold jwtNbfValid at hn
  omega

-- ---- 4. WebAuthn / FIDO2 Bitflags Safety ----

structure WaFlags where
  up   : Bool  -- bit 0 (0x01)
  rfu1 : Bool  -- bit 1 (0x02)
  uv   : Bool  -- bit 2 (0x04)
  be   : Bool  -- bit 3 (0x08)
  bs   : Bool  -- bit 4 (0x10)
  rfu2 : Bool  -- bit 5 (0x20)
  at_  : Bool  -- bit 6 (0x40)
  ed   : Bool  -- bit 7 (0x80)
  deriving DecidableEq, Repr

def waFlagsValid (f : WaFlags) (reqUp reqUv allowRfu : Bool) : Bool :=
  (allowRfu || (!f.rfu1 && !f.rfu2)) &&
  (!f.bs || f.be) &&
  (!reqUp || f.up) &&
  (!reqUv || f.uv)

theorem webauthn_bs_implies_be (f : WaFlags) (reqUp reqUv allowRfu : Bool)
    (h : waFlagsValid f reqUp reqUv allowRfu = true) (hbs : f.bs = true) :
    f.be = true := by
  cases f
  simp only [waFlagsValid] at h
  cases reqUp <;> cases reqUv <;> cases allowRfu <;> simp_all

theorem webauthn_strict_forbids_reserved (f : WaFlags) (reqUp reqUv : Bool)
    (h : waFlagsValid f reqUp reqUv false = true) :
    f.rfu1 = false ∧ f.rfu2 = false := by
  cases f
  simp only [waFlagsValid] at h
  cases reqUp <;> cases reqUv <;> simp_all

theorem webauthn_assertion_enforces_up_uv (f : WaFlags) (allowRfu : Bool)
    (h : waFlagsValid f true true allowRfu = true) :
    f.up = true ∧ f.uv = true := by
  cases f
  simp only [waFlagsValid] at h
  cases allowRfu <;> simp_all

theorem webauthn_missing_up_rejected (f : WaFlags) (reqUv allowRfu : Bool)
    (hup : f.up = false) :
    waFlagsValid f true reqUv allowRfu = false := by
  cases f
  simp only [waFlagsValid]
  cases reqUv <;> cases allowRfu <;> simp_all

-- ---- 5. WebAuthn / FIDO2 Sign-Count Monotonicity Safety ----

def signCountValid (stored current : Nat) (reqNonZero : Bool) : Prop :=
  if stored = 0 ∧ current = 0 then reqNonZero = false
  else stored < current

theorem signCount_nonzero_strict_monotone (stored current : Nat) (reqNz : Bool)
    (h : signCountValid stored current reqNz) (hnz : stored > 0 ∨ current > 0) :
    stored < current := by
  unfold signCountValid at h
  split at h <;> omega

theorem signCount_replay_rejected (stored : Nat) (hpos : stored > 0) (reqNz : Bool) :
    ¬ signCountValid stored stored reqNz := by
  unfold signCountValid
  split <;> omega

theorem signCount_rollback_rejected (stored current : Nat) (hpos : stored > 0)
    (hroll : current ≤ stored) (reqNz : Bool) :
    ¬ signCountValid stored current reqNz := by
  unfold signCountValid
  split <;> omega

theorem signCount_chain_trans (c1 c2 c3 : Nat) (reqNz : Bool)
    (h1 : signCountValid c1 c2 reqNz) (h2 : signCountValid c2 c3 reqNz)
    (hpos : c1 > 0 ∨ c2 > 0 ∨ c3 > 0) :
    c1 < c3 := by
  unfold signCountValid at h1 h2
  split at h1 <;> split at h2 <;> omega

theorem signCount_requireNonZero_always_gt (stored current : Nat)
    (h : signCountValid stored current true) :
    stored < current := by
  unfold signCountValid at h
  split at h <;> simp_all

end AuthProofs.AuthSafety
