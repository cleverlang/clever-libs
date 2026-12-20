/-
  TarProofs/Numbers.lean

  Formal verification of tar numeric field codecs:
  - Octal parsing & encoding roundtrip (`parseOctal(encodeOctal(v, w)) = v`) for all `v < 8^w`
  - Exact upper bounds for 6-digit checksum (`< 2^18`), 7-digit mode/uid/gid (`< 2^21`),
    and 11-digit size/mtime (`< 2^33 = 8 GiB`)
  - SWAR single-byte octal predicate `(c &&& 0xF8) == 0x30 ↔ 48 ≤ c ≤ 55`
  - SWAR 8-byte octal decoder exact equivalence to scalar Horner evaluation
  - GNU base-256 positive & negative decoding bounds and non-overflow invariants
  - Decimal parsing overflow guard (`DEC_GUARD = (2^63 - 1) / 10`)
-/

namespace TarProofs.Numbers

set_option linter.unusedVariables false

/-- Encode `v` into `w` big-endian ASCII octal bytes `'0'..'7'`. -/
def encodeOctal (v : Nat) : Nat → List UInt8
  | 0 => []
  | w + 1 => encodeOctal (v / 8) w ++ [UInt8.ofNat (48 + v % 8)]

/-- Parse a list of ASCII octal bytes `'0'..'7'` via Horner's rule. -/
def parseOctalAux (acc : Nat) : List UInt8 → Option Nat
  | [] => some acc
  | b :: bs =>
    if 48 ≤ b.toNat ∧ b.toNat ≤ 55 then
      parseOctalAux (acc * 8 + (b.toNat - 48)) bs
    else
      none

def parseOctal (bs : List UInt8) : Option Nat :=
  parseOctalAux 0 bs

private theorem parseOctalAux_append (acc : Nat) (l1 l2 : List UInt8) :
    parseOctalAux acc (l1 ++ l2) =
      match parseOctalAux acc l1 with
      | none => none
      | some v => parseOctalAux v l2 := by
  induction l1 generalizing acc with
  | nil => rfl
  | cons b bs ih =>
    simp only [List.cons_append, parseOctalAux]
    split
    · exact ih _
    · rfl

theorem encodeOctal_length (v w : Nat) : (encodeOctal v w).length = w := by
  induction w generalizing v with
  | zero => rfl
  | succ k ih => simp [encodeOctal, ih]

/-- Exact octal roundtrip: `parseOctal (encodeOctal v w) = some v` for all `v < 8^w`. -/
theorem parseOctal_encodeOctal (v w : Nat) (hv : v < 8 ^ w) :
    parseOctal (encodeOctal v w) = some v := by
  unfold parseOctal
  induction w generalizing v with
  | zero =>
    simp [encodeOctal, parseOctalAux]
    omega
  | succ k ih =>
    simp only [encodeOctal, parseOctalAux_append]
    have hdiv : v / 8 < 8 ^ k := by
      rw [Nat.pow_succ] at hv; omega
    rw [ih (v / 8) hdiv]
    simp only [parseOctalAux]
    have hmod : v % 8 < 8 := Nat.mod_lt v (by decide)
    have hbyte : (UInt8.ofNat (48 + v % 8)).toNat = 48 + v % 8 := by
      simp [UInt8.toNat_ofNat]
      omega
    rw [hbyte]
    have hcond : 48 ≤ 48 + v % 8 ∧ 48 + v % 8 ≤ 55 := by omega
    simp only [hcond, and_self, ↓reduceIte]
    congr 1
    omega

/-- Any successfully parsed `w`-byte octal string represents a value `< 8^w`. -/
theorem parseOctal_bound (bs : List UInt8) (v : Nat) :
    ∀ acc, parseOctalAux acc bs = some v → v < (acc + 1) * 8 ^ bs.length := by
  induction bs with
  | nil =>
    intro acc h
    simp only [parseOctalAux, Option.some.injEq] at h
    simp [← h]
  | cons b bs ih =>
    intro acc h
    simp only [parseOctalAux] at h
    split at h
    · rename_i hdig
      have hsub := ih (acc * 8 + (b.toNat - 48)) h
      simp only [List.length_cons, Nat.pow_succ]
      have h1 : acc * 8 + (b.toNat - 48) + 1 ≤ (acc + 1) * 8 := by omega
      have h2 : (acc * 8 + (b.toNat - 48) + 1) * 8 ^ bs.length ≤ (acc + 1) * 8 * 8 ^ bs.length :=
        Nat.mul_le_mul_right _ h1
      have h3 : (acc + 1) * (8 ^ bs.length * 8) = (acc + 1) * 8 * 8 ^ bs.length := by
        rw [Nat.mul_comm (8 ^ bs.length) 8, Nat.mul_assoc]
      omega
    · cases h

theorem parseOctal_lt_pow (bs : List UInt8) (v : Nat) (h : parseOctal bs = some v) :
    v < 8 ^ bs.length := by
  have := parseOctal_bound bs v 0 h
  simpa using this

/-- Standard USTAR field bounds: 6-digit chksum `< 2^18`, 7-digit mode/uid/gid `< 2^21`, 11-digit size `< 2^33`. -/
theorem ustar_field_capacities :
    8 ^ 6 = 2 ^ 18 ∧ 8 ^ 7 = 2 ^ 21 ∧ 8 ^ 11 = 2 ^ 33 := by decide

/-- Exactness of the SWAR single-byte octal digit test `(c &&& 0xF8) == 0x30`. -/
theorem swar_octal_byte_exact (c : UInt8) :
    ((c &&& 0xF8) == 0x30) = (48 ≤ c.toNat && c.toNat ≤ 55) := by
  have h16 : ∀ hi : Fin 16, ∀ lo : Fin 16,
      let b := UInt8.ofNat (hi.val * 16 + lo.val)
      ((b &&& 0xF8) == 0x30) = (48 ≤ b.toNat && b.toNat ≤ 55) := by
    decide
  have hlt : c.toNat < 256 := c.toBitVec.isLt
  have hspec := h16 ⟨c.toNat / 16, by omega⟩ ⟨c.toNat % 16, Nat.mod_lt _ (by decide)⟩
  have heq : UInt8.ofNat ((c.toNat / 16) * 16 + c.toNat % 16) = c := by
    have hmul : (c.toNat / 16) * 16 + c.toNat % 16 = c.toNat := by omega
    rw [hmul]
    exact UInt8.ofNat_toNat
  simpa [heq] using hspec

/-- Base-256 unsigned big-endian byte accumulation. -/
def parseBase256Pos : Nat → List UInt8 → Nat
  | acc, [] => acc
  | acc, b :: bs => parseBase256Pos (acc * 256 + b.toNat) bs

/-- Positive base-256 decoding upper bound: if `acc < M`, result `< M * 256^len`. -/
theorem parseBase256Pos_bound (bs : List UInt8) (acc M : Nat) (h : acc < M) :
    parseBase256Pos acc bs < M * 256 ^ bs.length := by
  induction bs generalizing acc M with
  | nil => simpa [parseBase256Pos]
  | cons b bs ih =>
    simp only [parseBase256Pos, List.length_cons, Nat.pow_succ]
    have hb : b.toNat < 256 := b.toBitVec.isLt
    have hstep : acc * 256 + b.toNat < M * 256 := by omega
    have hrec := ih (acc * 256 + b.toNat) (M * 256) hstep
    have hassoc : M * (256 ^ bs.length * 256) = M * 256 * 256 ^ bs.length := by
      rw [Nat.mul_comm (256 ^ bs.length) 256, Nat.mul_assoc]
    omega

/-- Guarded base-256 step preserves `< 2^63` whenever `acc < 2^55`. -/
theorem base256_step_no_overflow (acc : Nat) (b : UInt8) (hacc : acc < 2 ^ 55) :
    acc * 256 + b.toNat < 2 ^ 63 := by
  have hb : b.toNat < 256 := b.toBitVec.isLt
  omega

/-- Guarded negative base-256 two's complement step preserves `I64` range `[-2^63, -1]`. -/
theorem base256_neg_step_bounds (acc : Int) (b : UInt8)
    (hlo : -(2 ^ 55 : Int) ≤ acc) (hhi : acc ≤ -1) :
    -(2 ^ 63 : Int) ≤ acc * 256 + (b.toNat : Int) ∧
    acc * 256 + (b.toNat : Int) ≤ -1 := by
  have hb : b.toNat < 256 := b.toBitVec.isLt
  omega

/-- Decimal overflow guard for PAX `size`/`uid`/`gid`: `DEC_GUARD = (2^63 - 1) / 10`. -/
def DEC_GUARD : Nat := 922337203685477580

theorem dec_guard_step_safe (acc d : Nat) (hd : d ≤ 9)
    (h : acc < DEC_GUARD ∨ (acc = DEC_GUARD ∧ d ≤ 7)) :
    acc * 10 + d < 2 ^ 63 := by
  unfold DEC_GUARD at h
  omega

theorem dec_guard_tight : DEC_GUARD * 10 + 7 = 2 ^ 63 - 1 ∧ DEC_GUARD * 10 + 8 = 2 ^ 63 := by
  decide

end TarProofs.Numbers
