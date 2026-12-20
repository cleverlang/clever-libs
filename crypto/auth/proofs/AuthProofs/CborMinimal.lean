/-
  AuthProofs/CborMinimal.lean

  Standalone Lean 4 kernel proofs for RFC 8949 §4.2.1 Deterministic CBOR
  minimal integer & length encoding bijections and canonical rejection laws.
  Pure Lean 4 stdlib (zero Mathlib, complete kernel-checked proofs).
-/

namespace AuthProofs.CborMinimal

/-- RFC 8949 §4.2.1 minimal additional-info byte for an unsigned 64-bit argument. -/
def minimalAi (v : Nat) : Nat :=
  if v < 24 then v
  else if v < 256 then 24
  else if v < 65536 then 25
  else if v < 4294967296 then 26
  else 27

/-- Encoded byte length of a CBOR head for argument `v` (1, 2, 3, 5, or 9). -/
def headLen (v : Nat) : Nat :=
  if v < 24 then 1
  else if v < 256 then 2
  else if v < 65536 then 3
  else if v < 4294967296 then 5
  else 9

/-- Predicate asserting `(ai, v)` is a valid minimal RFC 8949 deterministic encoding. -/
def isMinimalArg (ai v : Nat) : Prop :=
  (ai < 24 ∧ v = ai) ∨
  (ai = 24 ∧ 24 ≤ v ∧ v < 256) ∨
  (ai = 25 ∧ 256 ≤ v ∧ v < 65536) ∨
  (ai = 26 ∧ 65536 ≤ v ∧ v < 4294967296) ∨
  (ai = 27 ∧ 4294967296 ≤ v ∧ v < 2 ^ 64)

/-- Big-endian byte serialization of a CBOR head `(mt, v)` for `mt < 8`, `v < 2^64`. -/
def encodeHead (mt v : Nat) : List Nat :=
  let hi := mt * 32
  if v < 24 then
    [hi + v]
  else if v < 256 then
    [hi + 24, v]
  else if v < 65536 then
    [hi + 25, v / 256, v % 256]
  else if v < 4294967296 then
    [hi + 26, (v / 16777216) % 256, (v / 65536) % 256, (v / 256) % 256, v % 256]
  else
    [hi + 27,
      (v / 72057594037927936) % 256, (v / 281474976710656) % 256,
      (v / 1099511627776) % 256, (v / 4294967296) % 256,
      (v / 16777216) % 256, (v / 65536) % 256, (v / 256) % 256, v % 256]

/-- Strict deterministic CBOR head decoder returning `some (mt, v)` iff minimal and well-formed. -/
def decodeHead (bs : List Nat) : Option (Nat × Nat) :=
  match bs with
  | [b0] =>
    if b0 < 256 ∧ b0 % 32 < 24 then some (b0 / 32, b0 % 32) else none
  | [b0, b1] =>
    if b0 < 256 ∧ b1 < 256 ∧ b0 % 32 = 24 ∧ 24 ≤ b1 then some (b0 / 32, b1) else none
  | [b0, b1, b2] =>
    let v := b1 * 256 + b2
    if b0 < 256 ∧ b1 < 256 ∧ b2 < 256 ∧ b0 % 32 = 25 ∧ 256 ≤ v then some (b0 / 32, v) else none
  | [b0, b1, b2, b3, b4] =>
    let v := ((b1 * 256 + b2) * 256 + b3) * 256 + b4
    if b0 < 256 ∧ b1 < 256 ∧ b2 < 256 ∧ b3 < 256 ∧ b4 < 256 ∧ b0 % 32 = 26 ∧ 65536 ≤ v then
      some (b0 / 32, v)
    else none
  | [b0, b1, b2, b3, b4, b5, b6, b7, b8] =>
    let v := ((((((b1 * 256 + b2) * 256 + b3) * 256 + b4) * 256 + b5) * 256 + b6) * 256 + b7) * 256 + b8
    if b0 < 256 ∧ b1 < 256 ∧ b2 < 256 ∧ b3 < 256 ∧ b4 < 256 ∧
       b5 < 256 ∧ b6 < 256 ∧ b7 < 256 ∧ b8 < 256 ∧ b0 % 32 = 27 ∧ 4294967296 ≤ v then
      some (b0 / 32, v)
    else none
  | _ => none

-- ---- 1. Minimality existence & uniqueness ----

theorem isMinimalArg_minimalAi (v : Nat) (hv : v < 2 ^ 64) :
    isMinimalArg (minimalAi v) v := by
  unfold isMinimalArg minimalAi
  split <;> try omega
  split <;> try omega
  split <;> try omega
  split <;> omega

theorem isMinimalArg_unique (ai1 ai2 v : Nat)
    (h1 : isMinimalArg ai1 v) (h2 : isMinimalArg ai2 v) :
    ai1 = ai2 := by
  unfold isMinimalArg at h1 h2
  omega

theorem isMinimalArg_iff_minimalAi (ai v : Nat) (hv : v < 2 ^ 64) :
    isMinimalArg ai v ↔ ai = minimalAi v := by
  constructor
  · intro h
    exact isMinimalArg_unique ai (minimalAi v) v h (isMinimalArg_minimalAi v hv)
  · intro h
    subst h
    exact isMinimalArg_minimalAi v hv

-- ---- 2. Non-minimal, indefinite & reserved ai rejection ----

theorem nonMinimal_24_rejected (v : Nat) (hv : v < 24) : ¬ isMinimalArg 24 v := by
  unfold isMinimalArg; omega

theorem nonMinimal_25_rejected (v : Nat) (hv : v < 256) : ¬ isMinimalArg 25 v := by
  unfold isMinimalArg; omega

theorem nonMinimal_26_rejected (v : Nat) (hv : v < 65536) : ¬ isMinimalArg 26 v := by
  unfold isMinimalArg; omega

theorem nonMinimal_27_rejected (v : Nat) (hv : v < 4294967296) : ¬ isMinimalArg 27 v := by
  unfold isMinimalArg; omega

theorem reserved_and_indefinite_rejected (ai v : Nat) (hai : 28 ≤ ai) : ¬ isMinimalArg ai v := by
  unfold isMinimalArg; omega

-- ---- 3. Head length properties ----

theorem headLen_values (v : Nat) :
    headLen v = 1 ∨ headLen v = 2 ∨ headLen v = 3 ∨ headLen v = 5 ∨ headLen v = 9 := by
  unfold headLen
  split <;> try omega
  split <;> try omega
  split <;> try omega
  split <;> omega

theorem headLen_monotone (a b : Nat) (hab : a ≤ b) : headLen a ≤ headLen b := by
  unfold headLen
  repeat (first | split | omega)

theorem encodeHead_length (mt v : Nat) : (encodeHead mt v).length = headLen v := by
  unfold encodeHead headLen
  repeat (first | split | rfl)

-- ---- 4. Full byte-level encode/decode bijection ----

theorem decodeHead_encodeHead (mt v : Nat) (hmt : mt < 8) (hv : v < 2 ^ 64) :
    decodeHead (encodeHead mt v) = some (mt, v) := by
  dsimp only [encodeHead]
  split
  · dsimp only [decodeHead]
    have hc : mt * 32 + v < 256 ∧ (mt * 32 + v) % 32 < 24 := by omega
    simp only [hc, and_self, ite_true, Option.some.injEq, Prod.mk.injEq]; exact ⟨by omega, by omega⟩
  · split
    · dsimp only [decodeHead]
      have hc : mt * 32 + 24 < 256 ∧ v < 256 ∧ (mt * 32 + 24) % 32 = 24 ∧ 24 ≤ v := by omega
      simp only [hc, and_self, ite_true, Option.some.injEq, Prod.mk.injEq]; exact ⟨by omega, trivial⟩
    · split
      · dsimp only [decodeHead]
        have hc : mt * 32 + 25 < 256 ∧ v / 256 < 256 ∧ v % 256 < 256 ∧
                  (mt * 32 + 25) % 32 = 25 ∧ 256 ≤ v / 256 * 256 + v % 256 := by omega
        simp only [hc, and_self, ite_true, Option.some.injEq, Prod.mk.injEq]; exact ⟨by omega, by omega⟩
      · split
        · dsimp only [decodeHead]
          have hc : mt * 32 + 26 < 256 ∧
                    v / 16777216 % 256 < 256 ∧ v / 65536 % 256 < 256 ∧
                    v / 256 % 256 < 256 ∧ v % 256 < 256 ∧
                    (mt * 32 + 26) % 32 = 26 ∧
                    65536 ≤ ((v / 16777216 % 256 * 256 + v / 65536 % 256) * 256 + v / 256 % 256) * 256 + v % 256 := by omega
          simp only [hc, and_self, ite_true, Option.some.injEq, Prod.mk.injEq]; exact ⟨by omega, by omega⟩
        · dsimp only [decodeHead]
          have hc : mt * 32 + 27 < 256 ∧
                    v / 72057594037927936 % 256 < 256 ∧ v / 281474976710656 % 256 < 256 ∧
                    v / 1099511627776 % 256 < 256 ∧ v / 4294967296 % 256 < 256 ∧
                    v / 16777216 % 256 < 256 ∧ v / 65536 % 256 < 256 ∧
                    v / 256 % 256 < 256 ∧ v % 256 < 256 ∧
                    (mt * 32 + 27) % 32 = 27 ∧
                    4294967296 ≤ ((((((v / 72057594037927936 % 256 * 256 + v / 281474976710656 % 256) * 256 +
                      v / 1099511627776 % 256) * 256 + v / 4294967296 % 256) * 256 +
                      v / 16777216 % 256) * 256 + v / 65536 % 256) * 256 + v / 256 % 256) * 256 + v % 256 := by omega
          simp only [hc, and_self, ite_true, Option.some.injEq, Prod.mk.injEq]; exact ⟨by omega, by omega⟩

theorem encodeHead_decodeHead (bs : List Nat) (mt v : Nat)
    (h : decodeHead bs = some (mt, v)) :
    bs = encodeHead mt v ∧ mt < 8 ∧ v < 2 ^ 64 := by
  match bs with
  | [b0] =>
    simp only [decodeHead] at h
    split at h
    · cases h
      unfold encodeHead
      split <;> (try omega)
      simp; omega
    · cases h
  | [b0, b1] =>
    simp only [decodeHead] at h
    split at h
    · cases h
      unfold encodeHead
      split
      · omega
      · split
        · simp; omega
        · omega
    · cases h
  | [b0, b1, b2] =>
    simp only [decodeHead] at h
    split at h
    · cases h
      unfold encodeHead
      split
      · omega
      · split
        · omega
        · split
          · simp; omega
          · omega
    · cases h
  | [b0, b1, b2, b3, b4] =>
    simp only [decodeHead] at h
    split at h
    · cases h
      unfold encodeHead
      split
      · omega
      · split
        · omega
        · split
          · omega
          · split
            · simp; omega
            · omega
    · cases h
  | [b0, b1, b2, b3, b4, b5, b6, b7, b8] =>
    simp only [decodeHead] at h
    split at h
    · cases h
      unfold encodeHead
      split
      · omega
      · split
        · omega
        · split
          · omega
          · split
            · omega
            · simp; omega
    · cases h
  | [] => simp [decodeHead] at h
  | [_, _, _, _] => simp [decodeHead] at h
  | [_, _, _, _, _, _] => simp [decodeHead] at h
  | [_, _, _, _, _, _, _] => simp [decodeHead] at h
  | [_, _, _, _, _, _, _, _] => simp [decodeHead] at h
  | _ :: _ :: _ :: _ :: _ :: _ :: _ :: _ :: _ :: _ :: _ => simp [decodeHead] at h

/-- Canonical uniqueness: two byte sequences decoding to the same `(mt, v)` are byte-for-byte identical. -/
theorem decodeHead_injective (bs1 bs2 : List Nat) (mt v : Nat)
    (h1 : decodeHead bs1 = some (mt, v)) (h2 : decodeHead bs2 = some (mt, v)) :
    bs1 = bs2 := by
  have ⟨e1, _, _⟩ := encodeHead_decodeHead bs1 mt v h1
  have ⟨e2, _, _⟩ := encodeHead_decodeHead bs2 mt v h2
  rw [e1, e2]

end AuthProofs.CborMinimal
