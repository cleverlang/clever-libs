/-
  AuthProofs/Base64Url.lean

  Standalone Lean 4 kernel proofs for RFC 4648 §5 strict canonical unpadded Base64url:
  - 6-bit alphabet encode/decode bijection
  - Rejection of padding '=', standard '+'/'/', and whitespace
  - Exact 3-byte, 2-byte, and 1-byte block roundtrips
  - Strict canonical trailing-bit uniqueness (zero trailing bits => unique encoding,
    preventing JWT/WebAuthn signature-malleability / base64url aliasing)
  - Encoded/decoded length roundtrip for all natural numbers.
  Pure Lean 4 stdlib (zero Mathlib, complete kernel-checked proofs).
-/

namespace AuthProofs.Base64Url

def encChar (v : Nat) : Nat :=
  if v < 26 then 65 + v
  else if v < 52 then 97 + (v - 26)
  else if v < 62 then 48 + (v - 52)
  else if v = 62 then 45  -- '-'
  else 95                 -- '_'

def decChar (c : Nat) : Option Nat :=
  if 65 ≤ c ∧ c ≤ 90 then some (c - 65)
  else if 97 ≤ c ∧ c ≤ 122 then some (c - 97 + 26)
  else if 48 ≤ c ∧ c ≤ 57 then some (c - 48 + 52)
  else if c = 45 then some 62
  else if c = 95 then some 63
  else none

def encodedLen (n : Nat) : Nat :=
  let q := n / 3
  let r := n % 3
  q * 4 + (if r = 0 then 0 else r + 1)

def decodedLen (n : Nat) : Option Nat :=
  let q := n / 4
  let r := n % 4
  if r = 1 then none
  else some (q * 3 + (if r = 0 then 0 else r - 1))

-- ---- 1. Alphabet bijection & non-alphabet rejection ----

theorem decChar_encChar (v : Nat) (hv : v < 64) : decChar (encChar v) = some v := by
  unfold encChar decChar
  repeat (first | split | (congr 1; omega) | omega | rfl)

theorem encChar_decChar (c v : Nat) (h : decChar c = some v) : encChar v = c ∧ v < 64 := by
  unfold decChar at h
  split at h
  · cases h; unfold encChar; repeat (first | split | omega)
  · split at h
    · cases h; unfold encChar; repeat (first | split | omega)
    · split at h
      · cases h; unfold encChar; repeat (first | split | omega)
      · split at h
        · cases h; unfold encChar; simp; omega
        · split at h
          · cases h; unfold encChar; simp; omega
          · cases h

theorem padding_and_std_rejected :
    decChar 61 = none ∧ decChar 43 = none ∧ decChar 47 = none ∧
    decChar 32 = none ∧ decChar 10 = none ∧ decChar 13 = none := by
  decide

-- ---- 2. Length bijection ----

theorem decodedLen_encodedLen (n : Nat) : decodedLen (encodedLen n) = some n := by
  dsimp only [decodedLen, encodedLen]
  have hr : n % 3 = 0 ∨ n % 3 = 1 ∨ n % 3 = 2 := by omega
  rcases hr with h0 | h1 | h2
  · have hm : (n / 3 * 4) % 4 = 0 := by omega
    simp [h0, hm]; omega
  · have hm : (n / 3 * 4 + 2) % 4 = 2 := by omega
    simp [h1, hm]; omega
  · have hm : (n / 3 * 4 + 3) % 4 = 3 := by omega
    simp [h2, hm]; omega

theorem encodedLen_decodedLen (m n : Nat) (h : decodedLen m = some n) : encodedLen n = m := by
  dsimp only [decodedLen] at h
  split at h
  · cases h
  · cases h
    dsimp only [encodedLen]
    have hr : m % 4 = 0 ∨ m % 4 = 2 ∨ m % 4 = 3 := by omega
    rcases hr with h0 | h2 | h3
    · have hm : (m / 4 * 3) % 3 = 0 := by omega
      simp [h0, hm]; omega
    · have hm : (m / 4 * 3 + 1) % 3 = 1 := by omega
      simp [h2, hm]; omega
    · have hm : (m / 4 * 3 + 2) % 3 = 2 := by omega
      simp [h3, hm]; omega

-- ---- 3. Block-level canonical trailing-bit bijections ----

/-- Encode 3 bytes `(b0, b1, b2)` into 4 sextets `(v0, v1, v2, v3)`. -/
def enc3 (b0 b1 b2 : Nat) : Nat × Nat × Nat × Nat :=
  (b0 / 4, (b0 % 4) * 16 + b1 / 16, (b1 % 16) * 4 + b2 / 64, b2 % 64)

/-- Decode 4 sextets `(v0, v1, v2, v3)` into 3 bytes `(b0, b1, b2)`. -/
def dec3 (v0 v1 v2 v3 : Nat) : Nat × Nat × Nat :=
  (v0 * 4 + v1 / 16, (v1 % 16) * 16 + v2 / 4, (v2 % 4) * 64 + v3)

theorem dec3_enc3 (b0 b1 b2 : Nat) (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256) :
    let (v0, v1, v2, v3) := enc3 b0 b1 b2
    dec3 v0 v1 v2 v3 = (b0, b1, b2) ∧ v0 < 64 ∧ v1 < 64 ∧ v2 < 64 ∧ v3 < 64 := by
  unfold enc3 dec3
  simp only [Prod.mk.injEq]
  omega

theorem enc3_dec3 (v0 v1 v2 v3 : Nat)
    (h0 : v0 < 64) (h1 : v1 < 64) (h2 : v2 < 64) (h3 : v3 < 64) :
    let (b0, b1, b2) := dec3 v0 v1 v2 v3
    enc3 b0 b1 b2 = (v0, v1, v2, v3) ∧ b0 < 256 ∧ b1 < 256 ∧ b2 < 256 := by
  unfold enc3 dec3
  simp only [Prod.mk.injEq]
  omega

/-- 1-byte canonical tail encode: `(b0 / 4, (b0 % 4) * 16)`. -/
def enc1 (b0 : Nat) : Nat × Nat :=
  (b0 / 4, (b0 % 4) * 16)

/-- 1-byte strict canonical tail decode: rejects non-zero low 4 bits of `v1`. -/
def dec1Strict (v0 v1 : Nat) : Option Nat :=
  if v0 < 64 ∧ v1 < 64 ∧ v1 % 16 = 0 then some (v0 * 4 + v1 / 16) else none

theorem dec1Strict_enc1 (b0 : Nat) (h0 : b0 < 256) :
    let (v0, v1) := enc1 b0
    dec1Strict v0 v1 = some b0 ∧ v0 < 64 ∧ v1 < 64 ∧ v1 % 16 = 0 := by
  unfold enc1 dec1Strict
  refine ⟨?_, by omega, by omega, by omega⟩
  split
  · congr 1; omega
  · omega

theorem enc1_dec1Strict (v0 v1 b0 : Nat) (h : dec1Strict v0 v1 = some b0) :
    enc1 b0 = (v0, v1) ∧ b0 < 256 := by
  unfold dec1Strict at h
  split at h
  · cases h
    unfold enc1
    simp only [Prod.mk.injEq]
    omega
  · cases h

theorem nonCanonical_tail1_rejected (v0 v1 : Nat) (hbad : v1 % 16 ≠ 0) :
    dec1Strict v0 v1 = none := by
  unfold dec1Strict
  split
  · omega
  · rfl

/-- 2-byte canonical tail encode: `(b0 / 4, (b0 % 4) * 16 + b1 / 16, (b1 % 16) * 4)`. -/
def enc2 (b0 b1 : Nat) : Nat × Nat × Nat :=
  (b0 / 4, (b0 % 4) * 16 + b1 / 16, (b1 % 16) * 4)

/-- 2-byte strict canonical tail decode: rejects non-zero low 2 bits of `v2`. -/
def dec2Strict (v0 v1 v2 : Nat) : Option (Nat × Nat) :=
  if v0 < 64 ∧ v1 < 64 ∧ v2 < 64 ∧ v2 % 4 = 0 then
    some (v0 * 4 + v1 / 16, (v1 % 16) * 16 + v2 / 4)
  else none

theorem dec2Strict_enc2 (b0 b1 : Nat) (h0 : b0 < 256) (h1 : b1 < 256) :
    let (v0, v1, v2) := enc2 b0 b1
    dec2Strict v0 v1 v2 = some (b0, b1) ∧ v0 < 64 ∧ v1 < 64 ∧ v2 < 64 ∧ v2 % 4 = 0 := by
  unfold enc2 dec2Strict
  refine ⟨?_, by omega, by omega, by omega, by omega⟩
  split
  · congr 1; simp only [Prod.mk.injEq]; omega
  · omega

theorem enc2_dec2Strict (v0 v1 v2 b0 b1 : Nat) (h : dec2Strict v0 v1 v2 = some (b0, b1)) :
    enc2 b0 b1 = (v0, v1, v2) ∧ b0 < 256 ∧ b1 < 256 := by
  unfold dec2Strict at h
  split at h
  · cases h
    unfold enc2
    simp only [Prod.mk.injEq]
    omega
  · cases h

theorem nonCanonical_tail2_rejected (v0 v1 v2 : Nat) (hbad : v2 % 4 ≠ 0) :
    dec2Strict v0 v1 v2 = none := by
  unfold dec2Strict
  split
  · omega
  · rfl

end AuthProofs.Base64Url
