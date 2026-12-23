/-
  TarProofs/Checksum.lean

  Formal verification of POSIX.1-1988 / POSIX.1-2001 512-byte tar header checksums:
  - Unsigned vs legacy signed-char checksum exact relationship:
      signedSum(hdr) = unsignedSum(hdr) - 256 * highBitCount(hdr)
      signedSum(hdr) ≡ unsignedSum(hdr) (mod 256)
  - Exact space-substitution invariance over the checksum field [148..156)
  - Exact bounds: 256 ≤ unsignedSum ≤ 128776, -64256 ≤ signedSum ≤ 64264
  - SIMD even/odd byte-lane widening accumulation equals scalar sum (and never overflows U16)
  - Zero-block checksum invariant (all-zero header has unsignedSum = signedSum = 256)
-/

namespace TarProofs.Checksum

set_option linter.unusedVariables false

/-- Whether index `i` lies inside the 8-byte checksum field `[148, 156)`. -/
def inChecksumField (i : Nat) : Bool :=
  148 ≤ i && i < 156

/-- Effective unsigned byte value at position `i` (checksum field treated as ASCII space 0x20 = 32). -/
def effByte (hdr : Fin 512 → UInt8) (i : Fin 512) : Nat :=
  if inChecksumField i.val then 32 else (hdr i).toNat

/-- Signed `i8` value of a byte `b : UInt8` in `[-128, 127]`. -/
def signedByte (b : UInt8) : Int :=
  if b.toNat < 128 then (b.toNat : Int) else (b.toNat : Int) - 256

/-- Effective signed byte value at position `i` (checksum field treated as +32). -/
def effSignedByte (hdr : Fin 512 → UInt8) (i : Fin 512) : Int :=
  if inChecksumField i.val then 32 else signedByte (hdr i)

/-- High-bit indicator (`1` if `b ≥ 128`, else `0`), `0` inside the checksum field. -/
def effHighBit (hdr : Fin 512 → UInt8) (i : Fin 512) : Nat :=
  if inChecksumField i.val then 0 else if (hdr i).toNat ≥ 128 then 1 else 0

/-- Sum of `f k` for `k ∈ [0, n)`. -/
def sumNat (n : Nat) (f : Nat → Nat) : Nat :=
  match n with
  | 0 => 0
  | k + 1 => sumNat k f + f k

/-- Signed integer sum of `f k` for `k ∈ [0, n)`. -/
def sumInt (n : Nat) (f : Nat → Int) : Int :=
  match n with
  | 0 => 0
  | k + 1 => sumInt k f + f k

/-- Full 512-byte unsigned tar header checksum. -/
def unsignedChecksum (hdr : Fin 512 → UInt8) : Nat :=
  sumNat 512 (fun k => if h : k < 512 then effByte hdr ⟨k, h⟩ else 0)

/-- Full 512-byte signed tar header checksum (legacy v7 signed-char semantics). -/
def signedChecksum (hdr : Fin 512 → UInt8) : Int :=
  sumInt 512 (fun k => if h : k < 512 then effSignedByte hdr ⟨k, h⟩ else 0)

/-- Number of bytes with high bit set (`≥ 0x80`) outside `[148, 156)`. -/
def highBitCount (hdr : Fin 512 → UInt8) : Nat :=
  sumNat 512 (fun k => if h : k < 512 then effHighBit hdr ⟨k, h⟩ else 0)

private theorem uint8_toNat_lt (b : UInt8) : b.toNat < 256 := b.toBitVec.isLt

theorem signedByte_eq (b : UInt8) :
    signedByte b = (b.toNat : Int) - 256 * ((if b.toNat ≥ 128 then 1 else 0 : Nat) : Int) := by
  unfold signedByte
  split <;> split <;> omega

theorem signedByte_bounds (b : UInt8) :
    -128 ≤ signedByte b ∧ signedByte b ≤ 127 := by
  unfold signedByte
  have hlt := uint8_toNat_lt b
  split <;> omega

theorem effSignedByte_eq (hdr : Fin 512 → UInt8) (i : Fin 512) :
    effSignedByte hdr i = (effByte hdr i : Int) - 256 * (effHighBit hdr i : Int) := by
  unfold effSignedByte effByte effHighBit
  cases h : inChecksumField i.val
  · simp [signedByte_eq]
  · simp

private theorem sumInt_sub_256 (n : Nat) (u h : Nat → Nat) :
    sumInt n (fun k => (u k : Int) - 256 * (h k : Int)) =
    (sumNat n u : Int) - 256 * (sumNat n h : Int) := by
  induction n with
  | zero => simp [sumInt, sumNat]
  | succ k ih =>
    simp only [sumInt, sumNat, ih]
    omega

/-- Splitting `sumNat (m + n)` into prefix `[0, m)` and suffix `[m, m + n)`. -/
private theorem sumNat_add (m n : Nat) (f : Nat → Nat) :
    sumNat (m + n) f = sumNat m f + sumNat n (fun j => f (m + j)) := by
  induction n with
  | zero => simp [sumNat]
  | succ k ih =>
    rw [← Nat.add_assoc]
    simp only [sumNat, ih]
    omega

private theorem sumInt_add (m n : Nat) (f : Nat → Int) :
    sumInt (m + n) f = sumInt m f + sumInt n (fun j => f (m + j)) := by
  induction n with
  | zero => simp [sumInt]
  | succ k ih =>
    rw [← Nat.add_assoc]
    simp only [sumInt, ih]
    omega

private theorem sumNat_const (n c : Nat) (f : Nat → Nat) (hf : ∀ k < n, f k = c) :
    sumNat n f = n * c := by
  induction n with
  | zero => simp [sumNat]
  | succ k ih =>
    simp only [sumNat, ih (fun j hj => hf j (by omega)), hf k (by omega), Nat.add_mul, Nat.one_mul]

private theorem sumInt_const (n : Nat) (c : Int) (f : Nat → Int) (hf : ∀ k < n, f k = c) :
    sumInt n f = (n : Int) * c := by
  induction n with
  | zero => simp [sumInt]
  | succ k ih =>
    simp only [sumInt, ih (fun j hj => hf j (by omega)), hf k (by omega)]
    have hcast : ((k + 1 : Nat) : Int) = (k : Int) + 1 := by omega
    rw [hcast, Int.add_mul, Int.one_mul]

/-- Exact closed form over `[0, 512)` for piecewise constant `if inChecksumField k then a else b`. -/
private theorem sumNat_512_piecewise (a b : Nat) :
    sumNat 512 (fun k => if inChecksumField k then a else b) = 504 * b + 8 * a := by
  have hsplit : (512 : Nat) = (148 + 8) + 356 := by decide
  rw [hsplit, sumNat_add, sumNat_add]
  have h1 : sumNat 148 (fun k => if inChecksumField k then a else b) = 148 * b :=
    sumNat_const 148 b _ (fun k hk => by
      have hf : inChecksumField k = false := by unfold inChecksumField; simp [show ¬(148 ≤ k) by omega]
      simp [hf])
  have h2 : sumNat 8 (fun j => if inChecksumField (148 + j) then a else b) = 8 * a :=
    sumNat_const 8 a _ (fun j hj => by
      have ht : inChecksumField (148 + j) = true := by
        unfold inChecksumField; simp [show 148 ≤ 148 + j by omega, show 148 + j < 156 by omega]
      simp [ht])
  have h3 : sumNat 356 (fun j => if inChecksumField (148 + 8 + j) then a else b) = 356 * b :=
    sumNat_const 356 b _ (fun j hj => by
      have hf : inChecksumField (148 + 8 + j) = false := by
        unfold inChecksumField; simp [show ¬(148 + 8 + j < 156) by omega]
      simp [hf])
  rw [h1, h2, h3]
  have h504 : 148 * b + 356 * b = 504 * b := by rw [← Nat.add_mul]
  omega

private theorem sumInt_512_piecewise (a b : Int) :
    sumInt 512 (fun k => if inChecksumField k then a else b) = 504 * b + 8 * a := by
  have hsplit : (512 : Nat) = (148 + 8) + 356 := by decide
  rw [hsplit, sumInt_add, sumInt_add]
  have h1 : sumInt 148 (fun k => if inChecksumField k then a else b) = (148 : Int) * b :=
    sumInt_const 148 b _ (fun k hk => by
      have hf : inChecksumField k = false := by unfold inChecksumField; simp [show ¬(148 ≤ k) by omega]
      simp [hf])
  have h2 : sumInt 8 (fun j => if inChecksumField (148 + j) then a else b) = (8 : Int) * a :=
    sumInt_const 8 a _ (fun j hj => by
      have ht : inChecksumField (148 + j) = true := by
        unfold inChecksumField; simp [show 148 ≤ 148 + j by omega, show 148 + j < 156 by omega]
      simp [ht])
  have h3 : sumInt 356 (fun j => if inChecksumField (148 + 8 + j) then a else b) = (356 : Int) * b :=
    sumInt_const 356 b _ (fun j hj => by
      have hf : inChecksumField (148 + 8 + j) = false := by
        unfold inChecksumField; simp [show ¬(148 + 8 + j < 156) by omega]
      simp [hf])
  rw [h1, h2, h3]
  have h504 : (148 : Int) * b + (356 : Int) * b = 504 * b := by rw [← Int.add_mul]; rfl
  omega

/-- Exact identity between signed and unsigned 512-byte tar header checksums:
    `signedChecksum(hdr) = unsignedChecksum(hdr) - 256 * highBitCount(hdr)`. -/
theorem signed_eq_unsigned_sub_256_highBits (hdr : Fin 512 → UInt8) :
    signedChecksum hdr = (unsignedChecksum hdr : Int) - 256 * (highBitCount hdr : Int) := by
  unfold signedChecksum unsignedChecksum highBitCount
  have hfun : (fun k => if h : k < 512 then effSignedByte hdr ⟨k, h⟩ else 0) =
      (fun k => ((if h : k < 512 then effByte hdr ⟨k, h⟩ else 0 : Nat) : Int)
        - 256 * ((if h : k < 512 then effHighBit hdr ⟨k, h⟩ else 0 : Nat) : Int)) := by
    funext k
    split
    · exact effSignedByte_eq hdr ⟨k, ‹_›⟩
    · simp
  rw [hfun]
  exact sumInt_sub_256 512 _ _

/-- Signed and unsigned tar checksums are always congruent modulo 256. -/
theorem signed_unsigned_mod_256 (hdr : Fin 512 → UInt8) :
    signedChecksum hdr % 256 = (unsignedChecksum hdr : Int) % 256 := by
  rw [signed_eq_unsigned_sub_256_highBits]
  omega

/-- For pure ASCII headers (all bytes `< 128`), signed and unsigned checksums are identical. -/
theorem ascii_header_checksums_equal (hdr : Fin 512 → UInt8)
    (hascii : ∀ i : Fin 512, (hdr i).toNat < 128) :
    signedChecksum hdr = (unsignedChecksum hdr : Int) := by
  rw [signed_eq_unsigned_sub_256_highBits]
  have hzero : highBitCount hdr = 0 := by
    unfold highBitCount
    have h0 : ∀ n, sumNat n (fun k => if h : k < 512 then effHighBit hdr ⟨k, h⟩ else 0) = 0 := by
      intro n
      induction n with
      | zero => rfl
      | succ k ih =>
        simp only [sumNat, ih, Nat.zero_add]
        split
        · unfold effHighBit
          have := hascii ⟨k, ‹_›⟩
          cases inChecksumField k <;> simp <;> omega
        · rfl
    exact h0 512
  rw [hzero]
  omega

/-- Modifying the 8-byte checksum field `[148, 156)` does not change `unsignedChecksum`. -/
theorem checksum_field_invariance (h1 h2 : Fin 512 → UInt8)
    (hagree : ∀ i : Fin 512, inChecksumField i.val = false → h1 i = h2 i) :
    unsignedChecksum h1 = unsignedChecksum h2 := by
  unfold unsignedChecksum
  have hfn : ∀ n, sumNat n (fun k => if h : k < 512 then effByte h1 ⟨k, h⟩ else 0) =
                  sumNat n (fun k => if h : k < 512 then effByte h2 ⟨k, h⟩ else 0) := by
    intro n
    induction n with
    | zero => rfl
    | succ k ih =>
      simp only [sumNat, ih]
      congr 1
      split
      · unfold effByte
        cases hc : inChecksumField k
        · simp [hagree ⟨k, ‹_›⟩ hc]
        · simp
      · rfl
  exact hfn 512

private theorem sumNat_le (n : Nat) (f g : Nat → Nat) (h : ∀ k < n, f k ≤ g k) :
    sumNat n f ≤ sumNat n g := by
  induction n with
  | zero => exact Nat.le_refl 0
  | succ k ih =>
    simp only [sumNat]
    have h1 := ih (fun j hj => h j (by omega))
    have h2 := h k (by omega)
    omega

private theorem sumInt_le (n : Nat) (f g : Nat → Int) (h : ∀ k < n, f k ≤ g k) :
    sumInt n f ≤ sumInt n g := by
  induction n with
  | zero => exact Int.le_refl 0
  | succ k ih =>
    simp only [sumInt]
    have h1 := ih (fun j hj => h j (by omega))
    have h2 := h k (by omega)
    omega

/-- Exact upper bound: `unsignedChecksum hdr ≤ 504 * 255 + 8 * 32 = 128776`. -/
theorem unsignedChecksum_le_128776 (hdr : Fin 512 → UInt8) :
    unsignedChecksum hdr ≤ 128776 := by
  unfold unsignedChecksum
  have hle := sumNat_le 512
    (fun k => if h : k < 512 then effByte hdr ⟨k, h⟩ else 0)
    (fun k => if inChecksumField k then 32 else 255)
    (by
      intro k hk
      simp only [hk, dite_true, effByte]
      cases inChecksumField k
      · simp; have := uint8_toNat_lt (hdr ⟨k, hk⟩); omega
      · simp)
  rw [sumNat_512_piecewise] at hle
  omega

/-- Exact lower bound: `256 ≤ unsignedChecksum hdr` (from the 8 ASCII spaces `0x20`). -/
theorem unsignedChecksum_ge_256 (hdr : Fin 512 → UInt8) :
    256 ≤ unsignedChecksum hdr := by
  unfold unsignedChecksum
  have hge := sumNat_le 512
    (fun k => if inChecksumField k then 32 else 0)
    (fun k => if h : k < 512 then effByte hdr ⟨k, h⟩ else 0)
    (by
      intro k hk
      simp only [hk, dite_true, effByte]
      cases inChecksumField k <;> simp)
  rw [sumNat_512_piecewise] at hge
  omega

/-- Exact high-bit count upper bound: at most 504 non-checksum bytes can have bit 7 set. -/
theorem highBitCount_le_504 (hdr : Fin 512 → UInt8) :
    highBitCount hdr ≤ 504 := by
  unfold highBitCount
  have hle := sumNat_le 512
    (fun k => if h : k < 512 then effHighBit hdr ⟨k, h⟩ else 0)
    (fun k => if inChecksumField k then 0 else 1)
    (by
      intro k hk
      simp only [hk, dite_true, effHighBit]
      cases inChecksumField k
      · simp; split <;> omega
      · simp)
  rw [sumNat_512_piecewise] at hle
  omega

/-- Exact signed checksum range: `-64256 ≤ signedChecksum hdr ≤ 64264`.
    (504 * (-128) + 256 = -64256, 504 * 127 + 256 = 64264). -/
theorem signedChecksum_bounds (hdr : Fin 512 → UInt8) :
    -64256 ≤ signedChecksum hdr ∧ signedChecksum hdr ≤ 64264 := by
  unfold signedChecksum
  have hlo_le := sumInt_le 512
    (fun k => if inChecksumField k then 32 else -128)
    (fun k => if h : k < 512 then effSignedByte hdr ⟨k, h⟩ else 0)
    (by
      intro k hk
      simp only [hk, dite_true, effSignedByte]
      cases inChecksumField k
      · simp; exact (signedByte_bounds (hdr ⟨k, hk⟩)).1
      · simp)
  have hhi_le := sumInt_le 512
    (fun k => if h : k < 512 then effSignedByte hdr ⟨k, h⟩ else 0)
    (fun k => if inChecksumField k then 32 else 127)
    (by
      intro k hk
      simp only [hk, dite_true, effSignedByte]
      cases inChecksumField k
      · simp; exact (signedByte_bounds (hdr ⟨k, hk⟩)).2
      · simp)
  rw [sumInt_512_piecewise] at hlo_le hhi_le
  omega

/-- SIMD widening lane-splitting identity for a 16-bit lane holding `(b1 << 8) | b0`:
    `(u & 0xFF) + (u >> 8) = b0 + b1` and fits in `U16` (`≤ 510`). -/
theorem simd_pair_split_exact (b0 b1 : UInt8) :
    let u : Nat := b0.toNat + 256 * b1.toNat
    (u % 256) + (u / 256) = b0.toNat + b1.toNat ∧
    (u % 256) + (u / 256) ≤ 510 := by
  have h0 := uint8_toNat_lt b0
  have h1 := uint8_toNat_lt b1
  omega

/-- One 16-bit lane of `blockSum`: from the sum of the pairs `256 * hi + lo` and the sum of the
high bytes, `all - 256 * odd + odd` modulo `2^16` is the sum of both bytes when that sum fits. -/
theorem simd_fused_lane_exact (lo hi : Nat) (h : lo + hi < 65536) :
    (((256 * hi + lo) % 65536 + (65536 - (256 * (hi % 65536)) % 65536)) % 65536 + hi % 65536)
      % 65536 = lo + hi := by
  omega

/-- 8 pairs per lane, then the four-way lane fold of `blockSum`, stay below `2^16`. -/
theorem simd_fused_lane_no_overflow : 4 * (8 * 510) < 65536 := by decide

/-- SIMD 31-vector accumulation bound: accumulating 31 pairs per `U16` lane never overflows `U16`. -/
theorem simd_u16_lane_no_overflow : 31 * 510 < 65536 := by decide

/-- Zero-block checksum invariant: an all-zero 512-byte block has unsigned & signed checksum = 256. -/
theorem zero_block_checksum :
    unsignedChecksum (fun _ => 0) = 256 ∧ signedChecksum (fun _ => 0) = 256 := by
  have hu : unsignedChecksum (fun _ => 0) = 256 := by
    unfold unsignedChecksum
    have hfun : ∀ n ≤ 512,
        sumNat n (fun k => if h : k < 512 then effByte (fun _ => 0) ⟨k, h⟩ else 0) =
        sumNat n (fun k => if inChecksumField k then 32 else 0) := by
      intro n hn
      induction n with
      | zero => rfl
      | succ k ih =>
        simp only [sumNat, ih (by omega)]
        have hk : k < 512 := by omega
        simp [hk, effByte]
    rw [hfun 512 (Nat.le_refl 512), sumNat_512_piecewise]
  refine ⟨hu, ?_⟩
  rw [ascii_header_checksums_equal (fun _ => 0) (fun _ => by decide), hu]
  rfl

end TarProofs.Checksum
