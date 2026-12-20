/-
  PqProofs/BitPacking.lean

  Exact roundtrip bijections unpack(pack(x)) = x and pack(unpack(b)) = b (on canonical inputs) for:
  Part A: General FIPS 203/204 256-coefficient ByteEncode_d / ByteDecode_d bit-stream bijection
          for arbitrary bit-width d >= 1 (instantiated to ML-KEM d=1,4,5,10,11,12 and ML-DSA).
  Part B: Concrete byte-level block packers/unpackers matching FIPS 203 & FIPS 204 implementations:
    - ML-KEM ByteEncode_d / ByteDecode_d: d = 1, 4, 5, 10, 11, 12 (raw & canonical mod q=3329)
    - ML-DSA:
      * t1: 10-bit [0, 1023] (4 coeffs <-> 5 bytes)
      * t0: 13-bit (-4096, 4096] via 4096 - c (8 coeffs <-> 13 bytes)
      * eta = 2: 3-bit [-2, 2] via 2 - c (8 coeffs <-> 3 bytes)
      * eta = 4: 4-bit [-4, 4] via 4 - c (2 coeffs <-> 1 byte)
      * gamma1 = 2^17: 18-bit (-2^17, 2^17] via 2^17 - c (4 coeffs <-> 9 bytes)
      * gamma1 = 2^19: 20-bit (-2^19, 2^19] via 2^19 - c (2 coeffs <-> 5 bytes)
      * w1 4-bit: [0, 15] (2 coeffs <-> 1 byte, ML-DSA-65/87)
      * w1 6-bit: [0, 43] (4 coeffs <-> 3 bytes, ML-DSA-44)
-/

namespace PqProofs.BitPacking

set_option linter.unusedVariables false

/-! ### Little-endian SIMD rejection-sampler gathers -/

theorem mlkemRejectionVectorStoreBound (n0 i accepted : Nat)
    (h0 : n0 < 256) (hi : i < 14) (ha : accepted ≤ 8 * i) :
    n0 + accepted + 8 ≤ 384 := by
  omega

theorem mldsaRejectionVectorStoreBound (n0 i accepted : Nat)
    (h0 : n0 < 256) (hi : i < 14) (ha : accepted ≤ 4 * i) :
    n0 + accepted + 4 ≤ 320 := by
  omega

/-- The vector decoder may apply one conditional addition of q after decoding z. -/
theorem decodeZCentered (gamma encoded : Int)
    (hg : 0 < gamma) (hgq : gamma < 8380417)
    (he : 0 ≤ encoded) (he' : encoded < 2 * gamma) :
    (if gamma < encoded then gamma - encoded + 8380417 else gamma - encoded) =
      (gamma - encoded) % 8380417 := by
  split <;> omega

/-! ### Part A: General FIPS 203 / 204 Full-Polynomial Bit-Stream Bijection -/

/-- Reconstruct a k-bit unsigned integer from a bit stream (LSB first). -/
def bitsToNat (bits : Nat → Bool) : Nat → Nat
  | 0 => 0
  | k + 1 => (bits 0).toNat + 2 * bitsToNat (fun i => bits (i + 1)) k

theorem bitsToNat_lt (bits : Nat → Bool) (k : Nat) : bitsToNat bits k < 2 ^ k := by
  induction k generalizing bits with
  | zero => simp [bitsToNat]
  | succ k ih =>
    simp only [bitsToNat, Nat.pow_succ]
    have h := ih (fun i => bits (i + 1))
    cases bits 0 <;> simp <;> omega

theorem bitsToNat_bit (bits : Nat → Bool) (k r : Nat) (hr : r < k) :
    ((bitsToNat bits k / 2 ^ r) % 2 == 1) = bits r := by
  induction k generalizing bits r with
  | zero => omega
  | succ k ih =>
    cases r with
    | zero =>
      simp only [bitsToNat, Nat.pow_zero, Nat.div_one]
      cases bits 0 <;> simp
    | succ r =>
      simp only [bitsToNat, Nat.pow_succ, Nat.mul_comm (2 ^ r) 2, ← Nat.div_div_eq_div_mul]
      have hdiv2 : ((bits 0).toNat + 2 * bitsToNat (fun i => bits (i + 1)) k) / 2 =
          bitsToNat (fun i => bits (i + 1)) k := by
        cases bits 0 <;> simp <;> omega
      rw [hdiv2]
      exact ih (fun i => bits (i + 1)) r (by omega)

theorem bitsToNat_of_nat (x k : Nat) (hx : x < 2 ^ k) :
    bitsToNat (fun r => (x / 2 ^ r) % 2 == 1) k = x := by
  induction k generalizing x with
  | zero => simp [bitsToNat]; omega
  | succ k ih =>
    simp only [bitsToNat, Nat.pow_zero, Nat.div_one]
    have hshift : (fun i => (x / 2 ^ (i + 1)) % 2 == 1) = (fun i => ((x / 2) / 2 ^ i) % 2 == 1) := by
      funext i
      rw [Nat.pow_succ, Nat.mul_comm (2 ^ i) 2, ← Nat.div_div_eq_div_mul]
    rw [hshift]
    have hhalf : x / 2 < 2 ^ k := by
      rw [Nat.pow_succ] at hx; omega
    rw [ih (x / 2) hhalf]
    have hbit : (x % 2 == 1).toNat = x % 2 := by
      have : x % 2 = 0 ∨ x % 2 = 1 := by omega
      rcases this with h | h <;> simp [h]
    rw [hbit]; omega

/-- Extract the bit stream of 256 d-bit integers (length 256 * d). -/
def encodeBits (d : Nat) (f : Fin 256 → Nat) (j : Nat) : Bool :=
  if h : j / d < 256 then ((f ⟨j / d, h⟩ / 2 ^ (j % d)) % 2 == 1) else false

/-- Reconstruct 256 d-bit integers from a bit stream. -/
def decodeBits (d : Nat) (bits : Nat → Bool) : Fin 256 → Nat :=
  fun i => bitsToNat (fun r => bits (i.val * d + r)) d

/-- Pack 256 * d bits into 32 * d bytes (FIPS 203 BitsToBytes). -/
def bitsToBytes (d : Nat) (bits : Nat → Bool) : Fin (32 * d) → Nat :=
  fun b => bitsToNat (fun r => bits (8 * b.val + r)) 8

/-- Unpack 32 * d bytes into a bit stream (FIPS 203 BytesToBits). -/
def bytesToBits (d : Nat) (bytes : Fin (32 * d) → Nat) (j : Nat) : Bool :=
  if h : j / 8 < 32 * d then ((bytes ⟨j / 8, h⟩ / 2 ^ (j % 8)) % 2 == 1) else false

/-- Full 256-coefficient FIPS 203/204 ByteEncode_d. -/
def byteEncode (d : Nat) (f : Fin 256 → Nat) : Fin (32 * d) → Nat :=
  bitsToBytes d (encodeBits d f)

/-- Full 256-coefficient FIPS 203/204 ByteDecode_d (raw d-bit integers). -/
def byteDecode (d : Nat) (bytes : Fin (32 * d) → Nat) : Fin 256 → Nat :=
  decodeBits d (bytesToBits d bytes)

theorem byteEncode_lt_256 (d : Nat) (f : Fin 256 → Nat) (b : Fin (32 * d)) :
    byteEncode d f b < 256 := by
  unfold byteEncode bitsToBytes
  exact bitsToNat_lt _ 8

theorem byteDecode_lt_two_pow (d : Nat) (bytes : Fin (32 * d) → Nat) (i : Fin 256) :
    byteDecode d bytes i < 2 ^ d := by
  unfold byteDecode decodeBits
  exact bitsToNat_lt _ d

theorem bytesToBits_bitsToBytes (d : Nat) (bits : Nat → Bool) (j : Nat) (hj : j < 256 * d) :
    bytesToBits d (bitsToBytes d bits) j = bits j := by
  unfold bytesToBits bitsToBytes
  have hdiv : j / 8 < 32 * d := by omega
  rw [dite_eq_left hdiv]
  have hmod : j % 8 < 8 := Nat.mod_lt j (by decide)
  rw [bitsToNat_bit _ 8 (j % 8) hmod]
  have heq : 8 * (j / 8) + j % 8 = j := Nat.div_add_mod j 8
  rw [heq]

private theorem bitsToNat_congr (g1 g2 : Nat → Bool) (k : Nat) (h : ∀ r < k, g1 r = g2 r) :
    bitsToNat g1 k = bitsToNat g2 k := by
  induction k generalizing g1 g2 with
  | zero => rfl
  | succ k ih =>
    simp only [bitsToNat, h 0 (Nat.zero_lt_succ k)]
    rw [ih (fun i => g1 (i + 1)) (fun i => g2 (i + 1)) (fun r hr => h (r + 1) (by omega))]

theorem bitsToBytes_bytesToBits (d : Nat) (bytes : Fin (32 * d) → Nat)
    (hb : ∀ b, bytes b < 256) (b : Fin (32 * d)) :
    bitsToBytes d (bytesToBits d bytes) b = bytes b := by
  unfold bitsToBytes bytesToBits
  rw [bitsToNat_congr _ (fun r => (bytes b / 2 ^ r) % 2 == 1) 8]
  · exact bitsToNat_of_nat (bytes b) 8 (hb b)
  · intro r hr
    have hd8 : (8 * b.val + r) / 8 = b.val := by omega
    have hm8 : (8 * b.val + r) % 8 = r := by omega
    have hlt : (8 * b.val + r) / 8 < 32 * d := by rw [hd8]; exact b.isLt
    rw [dite_eq_left hlt]
    have hfin : (⟨(8 * b.val + r) / 8, hlt⟩ : Fin (32 * d)) = b := Fin.ext hd8
    rw [hfin, hm8]

/-- Full 256-coeff roundtrip 1: ByteDecode_d (ByteEncode_d f) = f for ALL d >= 1 and f_i < 2^d! -/
theorem byteDecode_byteEncode (d : Nat) (hd : 1 ≤ d) (f : Fin 256 → Nat)
    (hf : ∀ i, f i < 2 ^ d) :
    byteDecode d (byteEncode d f) = f := by
  funext i
  unfold byteDecode byteEncode decodeBits
  rw [bitsToNat_congr _ (fun r => (f i / 2 ^ r) % 2 == 1) d]
  · exact bitsToNat_of_nat (f i) d (hf i)
  · intro r hr
    have hlt : i.val * d + r < 256 * d := by
      have hi : i.val + 1 ≤ 256 := i.isLt
      have hmul : (i.val + 1) * d ≤ 256 * d := Nat.mul_le_mul_right d hi
      rw [Nat.add_mul, Nat.one_mul] at hmul; omega
    rw [bytesToBits_bitsToBytes d (encodeBits d f) (i.val * d + r) hlt]
    unfold encodeBits
    have hdiv : (i.val * d + r) / d = i.val := by
      rw [Nat.mul_comm, Nat.mul_add_div (by omega), Nat.div_eq_of_lt hr, Nat.add_zero]
    have hmod : (i.val * d + r) % d = r := by
      rw [Nat.mul_comm, Nat.mul_add_mod, Nat.mod_eq_of_lt hr]
    have hlti : (i.val * d + r) / d < 256 := by rw [hdiv]; exact i.isLt
    rw [dite_eq_left hlti]
    have hfin : (⟨(i.val * d + r) / d, hlti⟩ : Fin 256) = i := Fin.ext hdiv
    rw [hfin, hmod]

/-- Full 256-coeff roundtrip 2: ByteEncode_d (ByteDecode_d b) = b for ALL d >= 1 and b_i < 256! -/
theorem byteEncode_byteDecode (d : Nat) (hd : 1 ≤ d) (bytes : Fin (32 * d) → Nat)
    (hb : ∀ b, bytes b < 256) :
    byteEncode d (byteDecode d bytes) = bytes := by
  funext b
  unfold byteEncode byteDecode bitsToBytes
  have hbits_eq : ∀ r < 8,
      encodeBits d (decodeBits d (bytesToBits d bytes)) (8 * b.val + r) =
      bytesToBits d bytes (8 * b.val + r) := by
    intro r hr
    unfold encodeBits decodeBits
    have hlt : 8 * b.val + r < 256 * d := by omega
    have hdiv : (8 * b.val + r) / d < 256 := by
      exact (Nat.div_lt_iff_lt_mul (by omega)).mpr hlt
    rw [dite_eq_left hdiv]
    have hmod : (8 * b.val + r) % d < d := Nat.mod_lt _ (by omega)
    rw [bitsToNat_bit _ d _ hmod]
    have heq : (8 * b.val + r) / d * d + (8 * b.val + r) % d = 8 * b.val + r := by
      rw [Nat.mul_comm]; exact Nat.div_add_mod _ _
    rw [heq]
  rw [bitsToNat_congr _ (fun r => bytesToBits d bytes (8 * b.val + r)) 8 hbits_eq]
  exact bitsToBytes_bytesToBits d bytes hb b

/-- Canonical FIPS 203 ByteDecode_12 reduces each 12-bit integer mod q = 3329. -/
def byteDecode12ModQ (bytes : Fin (32 * 12) → Nat) : Fin 256 → Nat :=
  fun i => byteDecode 12 bytes i % 3329

theorem byteDecode12ModQ_byteEncode (f : Fin 256 → Nat) (hf : ∀ i, f i < 3329) :
    byteDecode12ModQ (byteEncode 12 f) = f := by
  funext i
  unfold byteDecode12ModQ
  have hf12 : ∀ j, f j < 2 ^ 12 := fun j => Nat.lt_trans (hf j) (by decide)
  rw [byteDecode_byteEncode 12 (by decide) f hf12]
  exact Nat.mod_eq_of_lt (hf i)

theorem byteEncode_byteDecode12ModQ (bytes : Fin (32 * 12) → Nat)
    (hb : ∀ b, bytes b < 256) (hcanon : ∀ i, byteDecode 12 bytes i < 3329) :
    byteEncode 12 (byteDecode12ModQ bytes) = bytes := by
  have heq : byteDecode12ModQ bytes = byteDecode 12 bytes := by
    funext i; unfold byteDecode12ModQ; exact Nat.mod_eq_of_lt (hcanon i)
  rw [heq]
  exact byteEncode_byteDecode 12 (by decide) bytes hb

/-! ### Part B: Concrete Byte-Level Block Packers & Unpackers (ML-KEM & ML-DSA) -/

/-! #### B1. d = 1 (ML-KEM ByteEncode_1 / ByteDecode_1: 8 coeffs <-> 1 byte) -/

def pack1 (c0 c1 c2 c3 c4 c5 c6 c7 : Nat) : Nat :=
  c0 + 2 * c1 + 4 * c2 + 8 * c3 + 16 * c4 + 32 * c5 + 64 * c6 + 128 * c7

def unpack1 (b : Nat) : Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat :=
  (b % 2, (b / 2) % 2, (b / 4) % 2, (b / 8) % 2,
   (b / 16) % 2, (b / 32) % 2, (b / 64) % 2, (b / 128) % 2)

theorem pack1_lt_256 (c0 c1 c2 c3 c4 c5 c6 c7 : Nat)
    (h0 : c0 < 2) (h1 : c1 < 2) (h2 : c2 < 2) (h3 : c3 < 2)
    (h4 : c4 < 2) (h5 : c5 < 2) (h6 : c6 < 2) (h7 : c7 < 2) :
    pack1 c0 c1 c2 c3 c4 c5 c6 c7 < 256 := by
  unfold pack1; omega

theorem unpack1_pack1 (c0 c1 c2 c3 c4 c5 c6 c7 : Nat)
    (h0 : c0 < 2) (h1 : c1 < 2) (h2 : c2 < 2) (h3 : c3 < 2)
    (h4 : c4 < 2) (h5 : c5 < 2) (h6 : c6 < 2) (h7 : c7 < 2) :
    unpack1 (pack1 c0 c1 c2 c3 c4 c5 c6 c7) = (c0, c1, c2, c3, c4, c5, c6, c7) := by
  unfold unpack1 pack1
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega, by omega, by omega, by omega⟩

theorem pack1_unpack1 (b : Nat) (hb : b < 256) :
    let (c0, c1, c2, c3, c4, c5, c6, c7) := unpack1 b
    pack1 c0 c1 c2 c3 c4 c5 c6 c7 = b := by
  unfold unpack1 pack1; omega

/-! #### B2. d = 3 (ML-DSA eta = 2: 8 coeffs in [-2, 2] <-> 3 bytes) -/

def pack3 (c0 c1 c2 c3 c4 c5 c6 c7 : Nat) : Nat × Nat × Nat :=
  (c0 + 8 * c1 + 64 * (c2 % 4),
   (c2 / 4) + 2 * c3 + 16 * c4 + 128 * (c5 % 2),
   (c5 / 2) + 4 * c6 + 32 * c7)

def unpack3 (b0 b1 b2 : Nat) : Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat :=
  (b0 % 8, (b0 / 8) % 8, (b0 / 64) + 4 * (b1 % 2),
   (b1 / 2) % 8, (b1 / 16) % 8, (b1 / 128) + 2 * (b2 % 4),
   (b2 / 4) % 8, (b2 / 32) % 8)

theorem unpack3_pack3 (c0 c1 c2 c3 c4 c5 c6 c7 : Nat)
    (h0 : c0 < 8) (h1 : c1 < 8) (h2 : c2 < 8) (h3 : c3 < 8)
    (h4 : c4 < 8) (h5 : c5 < 8) (h6 : c6 < 8) (h7 : c7 < 8) :
    let (b0, b1, b2) := pack3 c0 c1 c2 c3 c4 c5 c6 c7
    unpack3 b0 b1 b2 = (c0, c1, c2, c3, c4, c5, c6, c7) := by
  unfold pack3 unpack3
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega, by omega, by omega, by omega⟩

theorem pack3_unpack3 (b0 b1 b2 : Nat) (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256) :
    let (c0, c1, c2, c3, c4, c5, c6, c7) := unpack3 b0 b1 b2
    pack3 c0 c1 c2 c3 c4 c5 c6 c7 = (b0, b1, b2) := by
  unfold pack3 unpack3
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega⟩

/-- ML-DSA eta = 2 signed block packing: maps c ∈ [-2, 2] via (2 - c).toNat ∈ [0, 4]. -/
def packEta2 (c0 c1 c2 c3 c4 c5 c6 c7 : Int) : Nat × Nat × Nat :=
  pack3 (2 - c0).toNat (2 - c1).toNat (2 - c2).toNat (2 - c3).toNat
        (2 - c4).toNat (2 - c5).toNat (2 - c6).toNat (2 - c7).toNat

def unpackEta2 (b0 b1 b2 : Nat) : Int × Int × Int × Int × Int × Int × Int × Int :=
  let (u0, u1, u2, u3, u4, u5, u6, u7) := unpack3 b0 b1 b2
  (2 - u0, 2 - u1, 2 - u2, 2 - u3, 2 - u4, 2 - u5, 2 - u6, 2 - u7)

theorem unpackEta2_packEta2 (c0 c1 c2 c3 c4 c5 c6 c7 : Int)
    (h0 : -2 ≤ c0 ∧ c0 ≤ 2) (h1 : -2 ≤ c1 ∧ c1 ≤ 2) (h2 : -2 ≤ c2 ∧ c2 ≤ 2) (h3 : -2 ≤ c3 ∧ c3 ≤ 2)
    (h4 : -2 ≤ c4 ∧ c4 ≤ 2) (h5 : -2 ≤ c5 ∧ c5 ≤ 2) (h6 : -2 ≤ c6 ∧ c6 ≤ 2) (h7 : -2 ≤ c7 ∧ c7 ≤ 2) :
    let (b0, b1, b2) := packEta2 c0 c1 c2 c3 c4 c5 c6 c7
    unpackEta2 b0 b1 b2 = (c0, c1, c2, c3, c4, c5, c6, c7) := by
  unfold packEta2 unpackEta2
  have hu := unpack3_pack3 (2 - c0).toNat (2 - c1).toNat (2 - c2).toNat (2 - c3).toNat
    (2 - c4).toNat (2 - c5).toNat (2 - c6).toNat (2 - c7).toNat
    (by omega) (by omega) (by omega) (by omega) (by omega) (by omega) (by omega) (by omega)
  dsimp only at hu ⊢
  rw [hu]
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega, by omega, by omega, by omega⟩

theorem packEta2_unpackEta2 (b0 b1 b2 : Nat)
    (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256) :
    let (c0, c1, c2, c3, c4, c5, c6, c7) := unpackEta2 b0 b1 b2
    packEta2 c0 c1 c2 c3 c4 c5 c6 c7 = (b0, b1, b2) := by
  unfold packEta2 unpackEta2
  have hp := pack3_unpack3 b0 b1 b2 h0 h1 h2
  dsimp only at hp ⊢
  have hsub : ∀ n : Nat, (2 - (2 - (n : Int))).toNat = n := fun n => by omega
  simp only [hsub]
  exact hp

/-! #### B3. d = 4 (ML-KEM d=4, ML-DSA eta=4, ML-DSA w1 4-bit: 2 coeffs <-> 1 byte) -/

def pack4 (c0 c1 : Nat) : Nat := c0 + 16 * c1
def unpack4 (b : Nat) : Nat × Nat := (b % 16, b / 16)

theorem pack4_lt_256 (c0 c1 : Nat) (h0 : c0 < 16) (h1 : c1 < 16) : pack4 c0 c1 < 256 := by
  unfold pack4; omega

theorem unpack4_pack4 (c0 c1 : Nat) (h0 : c0 < 16) (h1 : c1 < 16) :
    unpack4 (pack4 c0 c1) = (c0, c1) := by
  unfold unpack4 pack4; simp only [Prod.mk.injEq]; exact ⟨by omega, by omega⟩

theorem pack4_unpack4 (b : Nat) (hb : b < 256) :
    let (c0, c1) := unpack4 b; pack4 c0 c1 = b := by
  unfold unpack4 pack4; omega

/-- ML-DSA eta = 4 signed block packing: c ∈ [-4, 4] via (4 - c).toNat ∈ [0, 8]. -/
def packEta4 (c0 c1 : Int) : Nat := pack4 (4 - c0).toNat (4 - c1).toNat
def unpackEta4 (b : Nat) : Int × Int := let (u0, u1) := unpack4 b; (4 - u0, 4 - u1)

theorem unpackEta4_packEta4 (c0 c1 : Int) (h0 : -4 ≤ c0 ∧ c0 ≤ 4) (h1 : -4 ≤ c1 ∧ c1 ≤ 4) :
    unpackEta4 (packEta4 c0 c1) = (c0, c1) := by
  unfold unpackEta4 packEta4
  rw [unpack4_pack4 _ _ (by omega) (by omega)]
  simp only [Prod.mk.injEq]; exact ⟨by omega, by omega⟩

theorem packEta4_unpackEta4 (b : Nat) (hb : b < 256) :
    let (c0, c1) := unpackEta4 b; packEta4 c0 c1 = b := by
  unfold unpackEta4 packEta4 unpack4 pack4; omega

/-- ML-DSA w1 4-bit packing (gamma2 = 261888, w1 ∈ [0, 15]). -/
abbrev packW1_4 := pack4
abbrev unpackW1_4 := unpack4

theorem unpackW1_4_packW1_4 (c0 c1 : Nat) (h0 : c0 < 16) (h1 : c1 < 16) :
    unpackW1_4 (packW1_4 c0 c1) = (c0, c1) := unpack4_pack4 c0 c1 h0 h1

theorem packW1_4_unpackW1_4 (b : Nat) (hb : b < 256) :
    let (c0, c1) := unpackW1_4 b; packW1_4 c0 c1 = b := pack4_unpack4 b hb

/-! #### B4. d = 5 (ML-KEM ByteEncode_5 / ByteDecode_5: 8 coeffs <-> 5 bytes) -/

def pack5 (c0 c1 c2 c3 c4 c5 c6 c7 : Nat) : Nat × Nat × Nat × Nat × Nat :=
  (c0 + 32 * (c1 % 8),
   (c1 / 8) + 4 * c2 + 128 * (c3 % 2),
   (c3 / 2) + 16 * (c4 % 16),
   (c4 / 16) + 2 * c5 + 64 * (c6 % 4),
   (c6 / 4) + 8 * c7)

def unpack5 (b0 b1 b2 b3 b4 : Nat) : Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat :=
  (b0 % 32,
   (b0 / 32) + 8 * (b1 % 4),
   (b1 / 4) % 32,
   (b1 / 128) + 2 * (b2 % 16),
   (b2 / 16) + 16 * (b3 % 2),
   (b3 / 2) % 32,
   (b3 / 64) + 4 * (b4 % 8),
   (b4 / 8) % 32)

theorem unpack5_pack5 (c0 c1 c2 c3 c4 c5 c6 c7 : Nat)
    (h0 : c0 < 32) (h1 : c1 < 32) (h2 : c2 < 32) (h3 : c3 < 32)
    (h4 : c4 < 32) (h5 : c5 < 32) (h6 : c6 < 32) (h7 : c7 < 32) :
    let (b0, b1, b2, b3, b4) := pack5 c0 c1 c2 c3 c4 c5 c6 c7
    unpack5 b0 b1 b2 b3 b4 = (c0, c1, c2, c3, c4, c5, c6, c7) := by
  unfold pack5 unpack5
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega, by omega, by omega, by omega⟩

theorem pack5_unpack5 (b0 b1 b2 b3 b4 : Nat)
    (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256) (h3 : b3 < 256) (h4 : b4 < 256) :
    let (c0, c1, c2, c3, c4, c5, c6, c7) := unpack5 b0 b1 b2 b3 b4
    pack5 c0 c1 c2 c3 c4 c5 c6 c7 = (b0, b1, b2, b3, b4) := by
  unfold pack5 unpack5
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega⟩

/-! #### B5. d = 6 (ML-DSA w1 6-bit for gamma2 = 95232: 4 coeffs in [0, 43] ⊂ [0, 63] <-> 3 bytes) -/

def pack6 (c0 c1 c2 c3 : Nat) : Nat × Nat × Nat :=
  (c0 + 64 * (c1 % 4),
   (c1 / 4) + 16 * (c2 % 16),
   (c2 / 16) + 4 * c3)

def unpack6 (b0 b1 b2 : Nat) : Nat × Nat × Nat × Nat :=
  (b0 % 64,
   (b0 / 64) + 4 * (b1 % 16),
   (b1 / 16) + 16 * (b2 % 4),
   b2 / 4)

abbrev packW1_6 := pack6
abbrev unpackW1_6 := unpack6

theorem unpack6_pack6 (c0 c1 c2 c3 : Nat)
    (h0 : c0 < 64) (h1 : c1 < 64) (h2 : c2 < 64) (h3 : c3 < 64) :
    let (b0, b1, b2) := pack6 c0 c1 c2 c3
    unpack6 b0 b1 b2 = (c0, c1, c2, c3) := by
  unfold pack6 unpack6
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega⟩

theorem pack6_unpack6 (b0 b1 b2 : Nat)
    (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256) :
    let (c0, c1, c2, c3) := unpack6 b0 b1 b2
    pack6 c0 c1 c2 c3 = (b0, b1, b2) := by
  unfold pack6 unpack6
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega⟩

theorem unpackW1_6_packW1_6 (c0 c1 c2 c3 : Nat)
    (h0 : c0 < 44) (h1 : c1 < 44) (h2 : c2 < 44) (h3 : c3 < 44) :
    let (b0, b1, b2) := packW1_6 c0 c1 c2 c3
    unpackW1_6 b0 b1 b2 = (c0, c1, c2, c3) :=
  unpack6_pack6 c0 c1 c2 c3 (by omega) (by omega) (by omega) (by omega)

/-! #### B6. d = 10 (ML-KEM ByteEncode_10 & ML-DSA t1: 4 coeffs <-> 5 bytes) -/

def pack10 (c0 c1 c2 c3 : Nat) : Nat × Nat × Nat × Nat × Nat :=
  (c0 % 256,
   (c0 / 256) + 4 * (c1 % 64),
   (c1 / 64) + 16 * (c2 % 16),
   (c2 / 16) + 64 * (c3 % 4),
   c3 / 4)

def unpack10 (b0 b1 b2 b3 b4 : Nat) : Nat × Nat × Nat × Nat :=
  (b0 + 256 * (b1 % 4),
   (b1 / 4) + 64 * (b2 % 16),
   (b2 / 16) + 16 * (b3 % 64),
   (b3 / 64) + 4 * b4)

abbrev packT1 := pack10
abbrev unpackT1 := unpack10

theorem unpack10_pack10 (c0 c1 c2 c3 : Nat)
    (h0 : c0 < 1024) (h1 : c1 < 1024) (h2 : c2 < 1024) (h3 : c3 < 1024) :
    let (b0, b1, b2, b3, b4) := pack10 c0 c1 c2 c3
    unpack10 b0 b1 b2 b3 b4 = (c0, c1, c2, c3) := by
  unfold pack10 unpack10
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega⟩

theorem pack10_unpack10 (b0 b1 b2 b3 b4 : Nat)
    (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256) (h3 : b3 < 256) (h4 : b4 < 256) :
    let (c0, c1, c2, c3) := unpack10 b0 b1 b2 b3 b4
    pack10 c0 c1 c2 c3 = (b0, b1, b2, b3, b4) := by
  unfold pack10 unpack10
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega⟩

/-! #### B7. d = 11 (ML-KEM ByteEncode_11 / ByteDecode_11: 8 coeffs <-> 11 bytes) -/

def pack11 (c0 c1 c2 c3 c4 c5 c6 c7 : Nat) :
    Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat :=
  (c0 % 256,
   (c0 / 256) + 8 * (c1 % 32),
   (c1 / 32) + 64 * (c2 % 4),
   (c2 / 4) % 256,
   (c2 / 1024) + 2 * (c3 % 128),
   (c3 / 128) + 16 * (c4 % 16),
   (c4 / 16) + 128 * (c5 % 2),
   (c5 / 2) % 256,
   (c5 / 512) + 4 * (c6 % 64),
   (c6 / 64) + 32 * (c7 % 8),
   c7 / 8)

def unpack11 (b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 : Nat) :
    Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat :=
  (b0 + 256 * (b1 % 8),
   (b1 / 8) + 32 * (b2 % 64),
   (b2 / 64) + 4 * b3 + 1024 * (b4 % 2),
   (b4 / 2) + 128 * (b5 % 16),
   (b5 / 16) + 16 * (b6 % 128),
   (b6 / 128) + 2 * b7 + 512 * (b8 % 4),
   (b8 / 4) + 64 * (b9 % 32),
   (b9 / 32) + 8 * b10)

theorem unpack11_pack11 (c0 c1 c2 c3 c4 c5 c6 c7 : Nat)
    (h0 : c0 < 2048) (h1 : c1 < 2048) (h2 : c2 < 2048) (h3 : c3 < 2048)
    (h4 : c4 < 2048) (h5 : c5 < 2048) (h6 : c6 < 2048) (h7 : c7 < 2048) :
    let (b0, b1, b2, b3, b4, b5, b6, b7, b8, b9, b10) := pack11 c0 c1 c2 c3 c4 c5 c6 c7
    unpack11 b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 = (c0, c1, c2, c3, c4, c5, c6, c7) := by
  unfold pack11 unpack11
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega, by omega, by omega, by omega⟩

theorem pack11_unpack11 (b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 : Nat)
    (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256) (h3 : b3 < 256) (h4 : b4 < 256)
    (h5 : b5 < 256) (h6 : b6 < 256) (h7 : b7 < 256) (h8 : b8 < 256) (h9 : b9 < 256) (h10 : b10 < 256) :
    let (c0, c1, c2, c3, c4, c5, c6, c7) := unpack11 b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10
    pack11 c0 c1 c2 c3 c4 c5 c6 c7 = (b0, b1, b2, b3, b4, b5, b6, b7, b8, b9, b10) := by
  unfold pack11 unpack11
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega, by omega,
          by omega, by omega, by omega, by omega, by omega⟩

/-! #### B8. d = 12 (ML-KEM ByteEncode_12 / ByteDecode_12: 2 coeffs <-> 3 bytes) -/

def pack12 (c0 c1 : Nat) : Nat × Nat × Nat :=
  (c0 % 256, (c0 / 256) + 16 * (c1 % 16), c1 / 16)

def unpack12 (b0 b1 b2 : Nat) : Nat × Nat :=
  (b0 + 256 * (b1 % 16), (b1 / 16) + 16 * b2)

def unpack12ModQ (b0 b1 b2 : Nat) : Nat × Nat :=
  let (c0, c1) := unpack12 b0 b1 b2
  (c0 % 3329, c1 % 3329)

theorem unpack12_pack12 (c0 c1 : Nat) (h0 : c0 < 4096) (h1 : c1 < 4096) :
    let (b0, b1, b2) := pack12 c0 c1
    unpack12 b0 b1 b2 = (c0, c1) := by
  unfold pack12 unpack12; simp only [Prod.mk.injEq]; exact ⟨by omega, by omega⟩

theorem pack12_unpack12 (b0 b1 b2 : Nat) (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256) :
    let (c0, c1) := unpack12 b0 b1 b2
    pack12 c0 c1 = (b0, b1, b2) := by
  unfold pack12 unpack12; simp only [Prod.mk.injEq]; exact ⟨by omega, by omega, by omega⟩

theorem unpack12ModQ_pack12 (c0 c1 : Nat) (h0 : c0 < 3329) (h1 : c1 < 3329) :
    let (b0, b1, b2) := pack12 c0 c1
    unpack12ModQ b0 b1 b2 = (c0, c1) := by
  unfold unpack12ModQ
  have hu := unpack12_pack12 c0 c1 (by omega) (by omega)
  dsimp only at hu ⊢
  rw [hu]
  simp only [Prod.mk.injEq]
  exact ⟨Nat.mod_eq_of_lt h0, Nat.mod_eq_of_lt h1⟩

theorem pack12_unpack12ModQ (b0 b1 b2 : Nat)
    (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256)
    (hc0 : (unpack12 b0 b1 b2).1 < 3329) (hc1 : (unpack12 b0 b1 b2).2 < 3329) :
    let (c0, c1) := unpack12ModQ b0 b1 b2
    pack12 c0 c1 = (b0, b1, b2) := by
  unfold unpack12ModQ
  dsimp only
  rw [Nat.mod_eq_of_lt hc0, Nat.mod_eq_of_lt hc1]
  exact pack12_unpack12 b0 b1 b2 h0 h1 h2

/-! #### B9. d = 13 (ML-DSA t0: 8 coeffs in (-4096, 4096] via 4096 - c <-> 13 bytes) -/

def pack13 (c0 c1 c2 c3 c4 c5 c6 c7 : Nat) :
    Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat :=
  (c0 % 256,
   (c0 / 256) + 32 * (c1 % 8),
   (c1 / 8) % 256,
   (c1 / 2048) + 4 * (c2 % 64),
   (c2 / 64) + 128 * (c3 % 2),
   (c3 / 2) % 256,
   (c3 / 512) + 16 * (c4 % 16),
   (c4 / 16) % 256,
   (c4 / 4096) + 2 * (c5 % 128),
   (c5 / 128) + 64 * (c6 % 4),
   (c6 / 4) % 256,
   (c6 / 1024) + 8 * (c7 % 32),
   c7 / 32)

def unpack13 (b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 b11 b12 : Nat) :
    Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat :=
  (b0 + 256 * (b1 % 32),
   (b1 / 32) + 8 * b2 + 2048 * (b3 % 4),
   (b3 / 4) + 64 * (b4 % 128),
   (b4 / 128) + 2 * b5 + 512 * (b6 % 16),
   (b6 / 16) + 16 * b7 + 4096 * (b8 % 2),
   (b8 / 2) + 128 * (b9 % 64),
   (b9 / 64) + 4 * b10 + 1024 * (b11 % 8),
   (b11 / 8) + 32 * b12)

theorem unpack13_pack13 (c0 c1 c2 c3 c4 c5 c6 c7 : Nat)
    (h0 : c0 < 8192) (h1 : c1 < 8192) (h2 : c2 < 8192) (h3 : c3 < 8192)
    (h4 : c4 < 8192) (h5 : c5 < 8192) (h6 : c6 < 8192) (h7 : c7 < 8192) :
    let (b0, b1, b2, b3, b4, b5, b6, b7, b8, b9, b10, b11, b12) :=
      pack13 c0 c1 c2 c3 c4 c5 c6 c7
    unpack13 b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 b11 b12 = (c0, c1, c2, c3, c4, c5, c6, c7) := by
  unfold pack13 unpack13
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega, by omega, by omega, by omega⟩

theorem pack13_unpack13 (b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 b11 b12 : Nat)
    (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256) (h3 : b3 < 256) (h4 : b4 < 256)
    (h5 : b5 < 256) (h6 : b6 < 256) (h7 : b7 < 256) (h8 : b8 < 256) (h9 : b9 < 256)
    (h10 : b10 < 256) (h11 : b11 < 256) (h12 : b12 < 256) :
    let (c0, c1, c2, c3, c4, c5, c6, c7) :=
      unpack13 b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 b11 b12
    pack13 c0 c1 c2 c3 c4 c5 c6 c7 =
      (b0, b1, b2, b3, b4, b5, b6, b7, b8, b9, b10, b11, b12) := by
  unfold pack13 unpack13
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega, by omega, by omega,
          by omega, by omega, by omega, by omega, by omega, by omega⟩

/-- ML-DSA t0 signed packing: c ∈ (-4096, 4096] via (4096 - c).toNat ∈ [0, 8191]. -/
def packT0 (c0 c1 c2 c3 c4 c5 c6 c7 : Int) :
    Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat :=
  pack13 (4096 - c0).toNat (4096 - c1).toNat (4096 - c2).toNat (4096 - c3).toNat
         (4096 - c4).toNat (4096 - c5).toNat (4096 - c6).toNat (4096 - c7).toNat

def unpackT0 (b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 b11 b12 : Nat) :
    Int × Int × Int × Int × Int × Int × Int × Int :=
  let (u0, u1, u2, u3, u4, u5, u6, u7) := unpack13 b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 b11 b12
  (4096 - u0, 4096 - u1, 4096 - u2, 4096 - u3, 4096 - u4, 4096 - u5, 4096 - u6, 4096 - u7)

theorem unpackT0_packT0 (c0 c1 c2 c3 c4 c5 c6 c7 : Int)
    (h0 : -4096 < c0 ∧ c0 ≤ 4096) (h1 : -4096 < c1 ∧ c1 ≤ 4096)
    (h2 : -4096 < c2 ∧ c2 ≤ 4096) (h3 : -4096 < c3 ∧ c3 ≤ 4096)
    (h4 : -4096 < c4 ∧ c4 ≤ 4096) (h5 : -4096 < c5 ∧ c5 ≤ 4096)
    (h6 : -4096 < c6 ∧ c6 ≤ 4096) (h7 : -4096 < c7 ∧ c7 ≤ 4096) :
    let (b0, b1, b2, b3, b4, b5, b6, b7, b8, b9, b10, b11, b12) :=
      packT0 c0 c1 c2 c3 c4 c5 c6 c7
    unpackT0 b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 b11 b12 = (c0, c1, c2, c3, c4, c5, c6, c7) := by
  unfold packT0 unpackT0
  have hu := unpack13_pack13 (4096 - c0).toNat (4096 - c1).toNat (4096 - c2).toNat (4096 - c3).toNat
    (4096 - c4).toNat (4096 - c5).toNat (4096 - c6).toNat (4096 - c7).toNat
    (by omega) (by omega) (by omega) (by omega) (by omega) (by omega) (by omega) (by omega)
  dsimp only at hu ⊢
  rw [hu]
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega, by omega, by omega, by omega⟩

theorem packT0_unpackT0 (b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 b11 b12 : Nat)
    (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256) (h3 : b3 < 256) (h4 : b4 < 256)
    (h5 : b5 < 256) (h6 : b6 < 256) (h7 : b7 < 256) (h8 : b8 < 256) (h9 : b9 < 256)
    (h10 : b10 < 256) (h11 : b11 < 256) (h12 : b12 < 256) :
    let (c0, c1, c2, c3, c4, c5, c6, c7) :=
      unpackT0 b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 b11 b12
    packT0 c0 c1 c2 c3 c4 c5 c6 c7 =
      (b0, b1, b2, b3, b4, b5, b6, b7, b8, b9, b10, b11, b12) := by
  unfold packT0 unpackT0
  have hp := pack13_unpack13 b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 b11 b12
    h0 h1 h2 h3 h4 h5 h6 h7 h8 h9 h10 h11 h12
  dsimp only at hp ⊢
  have hsub : ∀ n : Nat, (4096 - (4096 - (n : Int))).toNat = n := fun n => by omega
  simp only [hsub]
  exact hp

/-! #### B10. d = 18 (ML-DSA gamma1 = 2^17: 4 coeffs in (-2^17, 2^17] via 2^17 - c <-> 9 bytes) -/

def pack18 (c0 c1 c2 c3 : Nat) :
    Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat :=
  (c0 % 256,
   (c0 / 256) % 256,
   (c0 / 65536) + 4 * (c1 % 64),
   (c1 / 64) % 256,
   (c1 / 16384) + 16 * (c2 % 16),
   (c2 / 16) % 256,
   (c2 / 4096) + 64 * (c3 % 4),
   (c3 / 4) % 256,
   c3 / 1024)

def unpack18 (b0 b1 b2 b3 b4 b5 b6 b7 b8 : Nat) : Nat × Nat × Nat × Nat :=
  (b0 + 256 * b1 + 65536 * (b2 % 4),
   (b2 / 4) + 64 * b3 + 16384 * (b4 % 16),
   (b4 / 16) + 16 * b5 + 4096 * (b6 % 64),
   (b6 / 64) + 4 * b7 + 1024 * b8)

theorem unpack18_pack18 (c0 c1 c2 c3 : Nat)
    (h0 : c0 < 262144) (h1 : c1 < 262144) (h2 : c2 < 262144) (h3 : c3 < 262144) :
    let (b0, b1, b2, b3, b4, b5, b6, b7, b8) := pack18 c0 c1 c2 c3
    unpack18 b0 b1 b2 b3 b4 b5 b6 b7 b8 = (c0, c1, c2, c3) := by
  unfold pack18 unpack18
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega⟩

theorem pack18_unpack18 (b0 b1 b2 b3 b4 b5 b6 b7 b8 : Nat)
    (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256) (h3 : b3 < 256) (h4 : b4 < 256)
    (h5 : b5 < 256) (h6 : b6 < 256) (h7 : b7 < 256) (h8 : b8 < 256) :
    let (c0, c1, c2, c3) := unpack18 b0 b1 b2 b3 b4 b5 b6 b7 b8
    pack18 c0 c1 c2 c3 = (b0, b1, b2, b3, b4, b5, b6, b7, b8) := by
  unfold pack18 unpack18
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega,
          by omega, by omega, by omega, by omega⟩

/-- ML-DSA gamma1 = 2^17 (131072) signed packing. -/
def packGamma1_17 (c0 c1 c2 c3 : Int) :
    Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat × Nat :=
  pack18 (131072 - c0).toNat (131072 - c1).toNat (131072 - c2).toNat (131072 - c3).toNat

def unpackGamma1_17 (b0 b1 b2 b3 b4 b5 b6 b7 b8 : Nat) : Int × Int × Int × Int :=
  let (u0, u1, u2, u3) := unpack18 b0 b1 b2 b3 b4 b5 b6 b7 b8
  (131072 - u0, 131072 - u1, 131072 - u2, 131072 - u3)

theorem unpackGamma1_17_packGamma1_17 (c0 c1 c2 c3 : Int)
    (h0 : -131072 < c0 ∧ c0 ≤ 131072) (h1 : -131072 < c1 ∧ c1 ≤ 131072)
    (h2 : -131072 < c2 ∧ c2 ≤ 131072) (h3 : -131072 < c3 ∧ c3 ≤ 131072) :
    let (b0, b1, b2, b3, b4, b5, b6, b7, b8) := packGamma1_17 c0 c1 c2 c3
    unpackGamma1_17 b0 b1 b2 b3 b4 b5 b6 b7 b8 = (c0, c1, c2, c3) := by
  unfold packGamma1_17 unpackGamma1_17
  have hu := unpack18_pack18 (131072 - c0).toNat (131072 - c1).toNat
    (131072 - c2).toNat (131072 - c3).toNat (by omega) (by omega) (by omega) (by omega)
  dsimp only at hu ⊢
  rw [hu]
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega⟩

theorem packGamma1_17_unpackGamma1_17 (b0 b1 b2 b3 b4 b5 b6 b7 b8 : Nat)
    (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256) (h3 : b3 < 256) (h4 : b4 < 256)
    (h5 : b5 < 256) (h6 : b6 < 256) (h7 : b7 < 256) (h8 : b8 < 256) :
    let (c0, c1, c2, c3) := unpackGamma1_17 b0 b1 b2 b3 b4 b5 b6 b7 b8
    packGamma1_17 c0 c1 c2 c3 = (b0, b1, b2, b3, b4, b5, b6, b7, b8) := by
  unfold packGamma1_17 unpackGamma1_17
  have hp := pack18_unpack18 b0 b1 b2 b3 b4 b5 b6 b7 b8 h0 h1 h2 h3 h4 h5 h6 h7 h8
  dsimp only at hp ⊢
  have hsub : ∀ n : Nat, (131072 - (131072 - (n : Int))).toNat = n := fun n => by omega
  simp only [hsub]
  exact hp

/-! #### B11. d = 20 (ML-DSA gamma1 = 2^19: 2 coeffs in (-2^19, 2^19] via 2^19 - c <-> 5 bytes) -/

def pack20 (c0 c1 : Nat) : Nat × Nat × Nat × Nat × Nat :=
  (c0 % 256,
   (c0 / 256) % 256,
   (c0 / 65536) + 16 * (c1 % 16),
   (c1 / 16) % 256,
   c1 / 4096)

def unpack20 (b0 b1 b2 b3 b4 : Nat) : Nat × Nat :=
  (b0 + 256 * b1 + 65536 * (b2 % 16),
   (b2 / 16) + 16 * b3 + 4096 * b4)

theorem unpack20_pack20 (c0 c1 : Nat) (h0 : c0 < 1048576) (h1 : c1 < 1048576) :
    let (b0, b1, b2, b3, b4) := pack20 c0 c1
    unpack20 b0 b1 b2 b3 b4 = (c0, c1) := by
  unfold pack20 unpack20
  simp only [Prod.mk.injEq]
  exact ⟨by omega, by omega⟩

theorem pack20_unpack20 (b0 b1 b2 b3 b4 : Nat)
    (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256) (h3 : b3 < 256) (h4 : b4 < 256) :
    let (c0, c1) := unpack20 b0 b1 b2 b3 b4
    pack20 c0 c1 = (b0, b1, b2, b3, b4) := by
  unfold pack20 unpack20
  simp only [Prod.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega⟩

/-- ML-DSA gamma1 = 2^19 (524288) signed packing. -/
def packGamma1_19 (c0 c1 : Int) : Nat × Nat × Nat × Nat × Nat :=
  pack20 (524288 - c0).toNat (524288 - c1).toNat

def unpackGamma1_19 (b0 b1 b2 b3 b4 : Nat) : Int × Int :=
  let (u0, u1) := unpack20 b0 b1 b2 b3 b4
  (524288 - u0, 524288 - u1)

theorem unpackGamma1_19_packGamma1_19 (c0 c1 : Int)
    (h0 : -524288 < c0 ∧ c0 ≤ 524288) (h1 : -524288 < c1 ∧ c1 ≤ 524288) :
    let (b0, b1, b2, b3, b4) := packGamma1_19 c0 c1
    unpackGamma1_19 b0 b1 b2 b3 b4 = (c0, c1) := by
  unfold packGamma1_19 unpackGamma1_19
  have hu := unpack20_pack20 (524288 - c0).toNat (524288 - c1).toNat (by omega) (by omega)
  dsimp only at hu ⊢
  rw [hu]
  simp only [Prod.mk.injEq]
  exact ⟨by omega, by omega⟩

theorem packGamma1_19_unpackGamma1_19 (b0 b1 b2 b3 b4 : Nat)
    (h0 : b0 < 256) (h1 : b1 < 256) (h2 : b2 < 256) (h3 : b3 < 256) (h4 : b4 < 256) :
    let (c0, c1) := unpackGamma1_19 b0 b1 b2 b3 b4
    packGamma1_19 c0 c1 = (b0, b1, b2, b3, b4) := by
  unfold packGamma1_19 unpackGamma1_19
  have hp := pack20_unpack20 b0 b1 b2 b3 b4 h0 h1 h2 h3 h4
  dsimp only at hp ⊢
  have hsub : ∀ n : Nat, (524288 - (524288 - (n : Int))).toNat = n := fun n => by omega
  simp only [hsub]
  exact hp

end PqProofs.BitPacking
