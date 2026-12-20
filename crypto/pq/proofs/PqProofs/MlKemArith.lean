/-
  PqProofs/MlKemArith.lean

  Formal verification of ML-KEM (FIPS 203) arithmetic over Z_q, q = 3329:
  1. Modular exponentiation & root-of-unity properties (17^128 ≡ -1, 128*3303 ≡ 1 mod 3329)
  2. Unsigned Montgomery reduction (qinv_neg = 3327) & signed Montgomery reduction (qinv = -3327 / 62209)
  3. Unsigned & signed Barrett reduction
  4. Unsigned & signed Shoup modular multiplication
  5. Compress_d / Decompress_d (d = 1, 4, 5, 10, 11) range, roundtrip & rounding-error laws
  6. CBD2 & CBD3 centered binomial sampling bounds
  7. SampleNTT rejection-sampling bounds (< 3329, block count <= 112, buffer index < 368 <= 384)
  8. Cooley-Tukey / Gentleman-Sande butterfly inverse & full 256-coeff radix-2 NTT/INTT roundtrip
-/

namespace PqProofs.MlKemArith

/-- ML-KEM prime modulus q = 3329. -/
def Q : Int := 3329
def QNat : Nat := 3329

/-- Montgomery radix R = 2^16 = 65536. -/
def R : Int := 65536
def RNat : Nat := 65536

/-- Unsigned Montgomery constant: Q * QINV_NEG ≡ -1 (mod 2^16). -/
def QINV_NEG : Nat := 3327

/-- Signed Montgomery constants: Q * QINV_SIGNED ≡ 1 (mod 2^16) and Q * QINV_POS ≡ 1 (mod 2^16). -/
def QINV_SIGNED : Int := -3327
def QINV_POS : Int := 62209

/-- Primitive 256th root of unity modulo 3329. -/
def ZETA : Int := 17

/-- Inverse of 128 modulo 3329. -/
def INV128 : Int := 3303

/-! ### 1. Basic Modular Arithmetic & Root-of-Unity Laws -/

/-- Modular exponentiation by repeated multiplication modulo m. -/
def powMod (a : Int) : Nat → Int → Int
  | 0, m => 1 % m
  | n + 1, m => (a * powMod a n m) % m

theorem powMod_eq_pow_emod (a : Int) (n : Nat) (m : Int) :
    powMod a n m = (a ^ n) % m := by
  induction n with
  | zero => simp [powMod]
  | succ n ih =>
    simp only [powMod, ih, Int.pow_succ]
    rw [Int.mul_comm (a ^ n) a, Int.mul_emod, Int.emod_emod, ← Int.mul_emod]

theorem powMod_mul (a : Int) (j k : Nat) (m : Int) :
    (powMod a j m * powMod a k m) % m = powMod a (j + k) m := by
  rw [powMod_eq_pow_emod, powMod_eq_pow_emod, powMod_eq_pow_emod, ← Int.mul_emod, ← Int.pow_add]

theorem q_mul_qinv_neg : (QNat * QINV_NEG + 1) % RNat = 0 := by decide

theorem q_mul_qinv_signed : (Q * QINV_SIGNED) % R = 1 := by decide

theorem q_mul_qinv_pos : (Q * QINV_POS) % R = 1 := by decide

theorem qinv_pos_equiv_signed : QINV_POS % R = QINV_SIGNED % R := by decide

private theorem pow_sq_mod (a m r : Int) (n : Nat) (h : (a ^ n) % m = r) :
    (a ^ (n + n)) % m = (r * r) % m := by
  rw [Int.pow_add, Int.mul_emod, h]

/-- 17^128 ≡ -1 (mod 3329), proven via 7 kernel-checked squarings (no giant bignums). -/
theorem zeta_pow_128_mod_q : (ZETA ^ 128) % Q = (-1) % Q := by
  have h1 : (ZETA ^ 1) % Q = 17 := by decide
  have h2 : (ZETA ^ 2) % Q = 289 := by rw [pow_sq_mod ZETA Q 17 1 h1]; decide
  have h4 : (ZETA ^ 4) % Q = 296 := by rw [pow_sq_mod ZETA Q 289 2 h2]; decide
  have h8 : (ZETA ^ 8) % Q = 1062 := by rw [pow_sq_mod ZETA Q 296 4 h4]; decide
  have h16 : (ZETA ^ 16) % Q = 2642 := by rw [pow_sq_mod ZETA Q 1062 8 h8]; decide
  have h32 : (ZETA ^ 32) % Q = 2580 := by rw [pow_sq_mod ZETA Q 2642 16 h16]; decide
  have h64 : (ZETA ^ 64) % Q = 1729 := by rw [pow_sq_mod ZETA Q 2580 32 h32]; decide
  have h128 : (ZETA ^ 128) % Q = 3328 := by rw [pow_sq_mod ZETA Q 1729 64 h64]; decide
  rw [h128]; decide

theorem zeta_pow_128_powMod : powMod ZETA 128 Q = 3328 := by
  rw [powMod_eq_pow_emod, zeta_pow_128_mod_q]; decide

/-- 17^256 ≡ 1 (mod 3329). -/
theorem zeta_pow_256_mod_q : (ZETA ^ 256) % Q = 1 := by
  have h : (256 : Nat) = 128 + 128 := rfl
  rw [h, pow_sq_mod ZETA Q 3328 128 (by rw [zeta_pow_128_mod_q]; decide)]
  decide

/-- 17 is a primitive 256th root of unity mod 3329 (order divides 256 and does not divide 128). -/
theorem zeta_primitive_256 :
    powMod ZETA 256 Q = 1 ∧ powMod ZETA 128 Q ≠ 1 := by
  constructor
  · rw [powMod_eq_pow_emod]; exact zeta_pow_256_mod_q
  · rw [zeta_pow_128_powMod]; decide

/-- 128 * 3303 ≡ 1 (mod 3329). -/
theorem inv128_correct : (128 * INV128) % Q = 1 := by decide

/-! ### 2. Montgomery Reduction (Unsigned & Signed) -/

/-- Unsigned Montgomery reduction for q = 3329, R = 2^16, qinv_neg = 3327. -/
def montReduceUnsigned (a : Nat) : Nat :=
  (a + ((a * QINV_NEG) % RNat) * QNat) / RNat

/-- Canonical unsigned Montgomery reduction with conditional subtraction. -/
def montReduceUnsignedCanon (a : Nat) : Nat :=
  if montReduceUnsigned a ≥ QNat then montReduceUnsigned a - QNat else montReduceUnsigned a

theorem montReduceUnsigned_exact (a : Nat) :
    montReduceUnsigned a * RNat = a + ((a * QINV_NEG) % RNat) * QNat := by
  unfold montReduceUnsigned QNat RNat QINV_NEG
  have hdiv : (a + (a * 3327 % 65536) * 3329) % 65536 = 0 := by
    have h1 : (a * 3327 % 65536) * 3329 % 65536 = (a * 3327 * 3329) % 65536 := by
      rw [Nat.mul_mod, Nat.mod_mod, ← Nat.mul_mod]
    have h2 : a + a * 3327 * 3329 = a * (169 * 65536) := by omega
    omega
  omega

/-- Congruence: montReduceUnsigned(a) * 2^16 ≡ a (mod 3329). -/
theorem montReduceUnsigned_congr (a : Nat) :
    (montReduceUnsigned a * RNat) % QNat = a % QNat := by
  rw [montReduceUnsigned_exact]
  simp [QNat]

/-- Exact bound: a < 2^16 * 3329 -> montReduceUnsigned(a) < 2 * 3329. -/
theorem montReduceUnsigned_bound (a : Nat) (ha : a < RNat * QNat) :
    montReduceUnsigned a < 2 * QNat := by
  have hex := montReduceUnsigned_exact a
  have hu : (a * QINV_NEG) % RNat < RNat := Nat.mod_lt _ (by decide)
  unfold QNat RNat QINV_NEG at *
  omega

/-- Tighter bound for product of canonical elements: a < q^2 -> montReduceUnsigned(a) < 2*q. -/
theorem montReduceUnsigned_prod_bound (a : Nat) (ha : a < QNat * QNat) :
    montReduceUnsigned a < 2 * QNat :=
  montReduceUnsigned_bound a (by unfold QNat RNat at *; omega)

theorem montReduceUnsignedCanon_bound (a : Nat) (ha : a < RNat * QNat) :
    montReduceUnsignedCanon a < QNat := by
  have hb := montReduceUnsigned_bound a ha
  unfold montReduceUnsignedCanon
  split <;> omega

theorem montReduceUnsignedCanon_congr (a : Nat) (ha : a < RNat * QNat) :
    (montReduceUnsignedCanon a * RNat) % QNat = a % QNat := by
  have hc := montReduceUnsigned_congr a
  have hb := montReduceUnsigned_bound a ha
  unfold montReduceUnsignedCanon
  split
  · rename_i hge
    have hsub : (montReduceUnsigned a - QNat) * RNat + QNat * RNat = montReduceUnsigned a * RNat := by
      rw [← Nat.add_mul, Nat.sub_add_cancel hge]
    have : ((montReduceUnsigned a - QNat) * RNat) % QNat =
        ((montReduceUnsigned a - QNat) * RNat + QNat * RNat) % QNat := by
      rw [Nat.add_mul_mod_self_left]
    rw [this, hsub, hc]
  · exact hc

/-- Signed 16-bit wrap into [-32768, 32767]. -/
def s16 (x : Int) : Int :=
  ((x + 32768) % 65536) - 32768

theorem s16_bounds (x : Int) : -32768 ≤ s16 x ∧ s16 x ≤ 32767 := by
  unfold s16; omega

theorem s16_mod (x : Int) : s16 x % 65536 = x % 65536 := by
  unfold s16; omega

/-- Signed Montgomery reduction using qinv = -3327. -/
def montReduceSigned (a : Int) : Int :=
  (a - s16 (a * QINV_SIGNED) * Q) / R

/-- Signed Montgomery reduction using qinv = 62209 (equivalent mod 2^16). -/
def montReduceSignedPos (a : Int) : Int :=
  (a - s16 (a * QINV_POS) * Q) / R

theorem montReduceSignedPos_eq (a : Int) : montReduceSignedPos a = montReduceSigned a := by
  unfold montReduceSignedPos montReduceSigned QINV_POS QINV_SIGNED s16
  have h : (a * 62209 + 32768) % 65536 = (a * (-3327) + 32768) % 65536 := by
    have : a * 62209 + 32768 = (a * (-3327) + 32768) + a * 65536 := by omega
    rw [this, Int.add_mul_emod_self_right]
  rw [h]

theorem montReduceSigned_exact (a : Int) :
    montReduceSigned a * R = a - s16 (a * QINV_SIGNED) * Q := by
  unfold montReduceSigned Q R QINV_SIGNED
  have hmod : (a - s16 (a * (-3327)) * 3329) % 65536 = 0 := by
    have hs := s16_mod (a * (-3327))
    have h1 : (s16 (a * (-3327)) * 3329) % 65536 = (a * (-3327) * 3329) % 65536 := by
      rw [Int.mul_emod, hs, ← Int.mul_emod]
    have h2 : a - a * (-3327) * 3329 = a * (169 * 65536) := by omega
    omega
  omega

/-- Congruence: montReduceSigned(a) * 2^16 ≡ a (mod 3329). -/
theorem montReduceSigned_congr (a : Int) :
    (montReduceSigned a * R) % Q = a % Q := by
  rw [montReduceSigned_exact]
  unfold Q
  omega

/-- Exact bound: -2^15 * q <= a < 2^15 * q -> -q < montReduceSigned(a) < q. -/
theorem montReduceSigned_bound (a : Int) (hlo : -32768 * Q ≤ a) (hhi : a < 32768 * Q) :
    -Q < montReduceSigned a ∧ montReduceSigned a < Q := by
  have hex := montReduceSigned_exact a
  have hs := s16_bounds (a * QINV_SIGNED)
  by_cases ha : a = -32768 * Q
  · subst ha
    have h0 : montReduceSigned (-32768 * Q) = 0 := by decide
    rw [h0]; unfold Q; omega
  · unfold Q R QINV_SIGNED at *
    omega

theorem montReduceSignedPos_congr (a : Int) :
    (montReduceSignedPos a * R) % Q = a % Q := by
  rw [montReduceSignedPos_eq]; exact montReduceSigned_congr a

theorem montReduceSignedPos_bound (a : Int) (hlo : -32768 * Q ≤ a) (hhi : a < 32768 * Q) :
    -Q < montReduceSignedPos a ∧ montReduceSignedPos a < Q := by
  rw [montReduceSignedPos_eq]; exact montReduceSigned_bound a hlo hhi

/-! ### 3. Barrett Reduction (Signed & Unsigned) -/

/-- Kyber/ML-KEM signed Barrett multiplier v = round(2^26 / 3329) = 20159. -/
def BARRETT_V : Int := 20159

/-- Signed Barrett reduction: a - floor((v * a + 2^25) / 2^26) * q. -/
def barrettReduceSigned (a : Int) : Int :=
  a - ((BARRETT_V * a + 33554432) / 67108864) * Q

theorem barrettReduceSigned_congr (a : Int) :
    barrettReduceSigned a % Q = a % Q := by
  unfold barrettReduceSigned Q; omega

/-- Sharp centered bound: for all int16 inputs [-32768, 32767], |barrett(a)| <= 1664 = (q-1)/2. -/
theorem barrettReduceSigned_bound_i16 (a : Int) (hlo : -32768 ≤ a) (hhi : a ≤ 32767) :
    -1664 ≤ barrettReduceSigned a ∧ barrettReduceSigned a ≤ 1664 := by
  unfold barrettReduceSigned BARRETT_V Q
  omega

/-- Wide bound: for |a| <= 200000, |barrett(a)| < q. -/
theorem barrettReduceSigned_bound_wide (a : Int) (hlo : -200000 ≤ a) (hhi : a ≤ 200000) :
    -Q < barrettReduceSigned a ∧ barrettReduceSigned a < Q := by
  unfold barrettReduceSigned BARRETT_V Q
  omega

/-- Unsigned Barrett reduction (v = floor(2^26 / 3329) = 20158, never underflows). -/
def barrettReduceUnsignedRaw (a : Nat) : Nat :=
  a - ((a * 20158) / 67108864) * QNat

def barrettReduceUnsigned (a : Nat) : Nat :=
  if barrettReduceUnsignedRaw a ≥ QNat then barrettReduceUnsignedRaw a - QNat
  else barrettReduceUnsignedRaw a

theorem barrettReduceUnsignedRaw_no_underflow (a : Nat) :
    ((a * 20158) / 67108864) * QNat ≤ a := by
  unfold QNat; omega

theorem barrettReduceUnsignedRaw_congr (a : Nat) :
    barrettReduceUnsignedRaw a % QNat = a % QNat := by
  have hle := barrettReduceUnsignedRaw_no_underflow a
  unfold barrettReduceUnsignedRaw QNat at *
  omega

theorem barrettReduceUnsignedRaw_bound (a : Nat) (ha : a < 16777216) :
    barrettReduceUnsignedRaw a < 2 * QNat := by
  unfold barrettReduceUnsignedRaw QNat; omega

theorem barrettReduceUnsigned_bound (a : Nat) (ha : a < 16777216) :
    barrettReduceUnsigned a < QNat := by
  have hb := barrettReduceUnsignedRaw_bound a ha
  unfold barrettReduceUnsigned
  split <;> omega

theorem barrettReduceUnsigned_eq_mod (a : Nat) (ha : a < 16777216) :
    barrettReduceUnsigned a = a % QNat := by
  have hb := barrettReduceUnsignedRaw_bound a ha
  have hc := barrettReduceUnsignedRaw_congr a
  unfold barrettReduceUnsigned
  split <;> unfold QNat at * <;> omega

/-- Unsigned Barrett reduction for u16 inputs using v = 20159 directly produces < q. -/
def barrettReduceU16 (a : Nat) : Nat :=
  a - ((a * 20159) / 67108864) * QNat

theorem barrettReduceU16_eq_mod (a : Nat) (ha : a < 65536) :
    barrettReduceU16 a = a % QNat ∧ barrettReduceU16 a < QNat := by
  unfold barrettReduceU16 QNat; omega

/-! ### 4. Shoup Modular Multiplication (Unsigned & Signed) -/

/-- Precomputed unsigned Shoup factor: floor(b * 2^16 / q). -/
def shoupPrecompUnsigned (b : Nat) : Nat :=
  (b * RNat) / QNat

/-- Unsigned Shoup modular multiplication: a * b - floor(a * b_shoup / 2^16) * q. -/
def shoupMulUnsigned (a b : Nat) : Nat :=
  a * b - ((a * shoupPrecompUnsigned b) / RNat) * QNat

theorem shoupMulUnsigned_no_underflow (a b : Nat) :
    ((a * shoupPrecompUnsigned b) / RNat) * QNat ≤ a * b := by
  unfold shoupPrecompUnsigned QNat RNat
  have h1 : (b * 65536) / 3329 * 3329 ≤ b * 65536 := Nat.div_mul_le_self _ _
  have h2 : a * ((b * 65536) / 3329) * 3329 ≤ a * (b * 65536) := by
    calc a * ((b * 65536) / 3329) * 3329
        = a * ((b * 65536) / 3329 * 3329) := by rw [Nat.mul_assoc]
      _ ≤ a * (b * 65536) := Nat.mul_le_mul_left a h1
  have h3 : (a * ((b * 65536) / 3329)) / 65536 * 65536 ≤ a * ((b * 65536) / 3329) :=
    Nat.div_mul_le_self _ _
  have h4 : (a * ((b * 65536) / 3329)) / 65536 * 3329 * 65536 ≤ a * b * 65536 := by
    calc (a * ((b * 65536) / 3329)) / 65536 * 3329 * 65536
        = (a * ((b * 65536) / 3329)) / 65536 * 65536 * 3329 := by
            rw [Nat.mul_assoc, Nat.mul_comm 3329 65536, ← Nat.mul_assoc]
      _ ≤ a * ((b * 65536) / 3329) * 3329 := Nat.mul_le_mul_right 3329 h3
      _ ≤ a * (b * 65536) := h2
      _ = a * b * 65536 := by rw [Nat.mul_assoc]
  exact Nat.le_of_mul_le_mul_right h4 (by decide : 0 < 65536)

theorem shoupMulUnsigned_congr (a b : Nat) :
    shoupMulUnsigned a b % QNat = (a * b) % QNat := by
  have hle := shoupMulUnsigned_no_underflow a b
  unfold shoupMulUnsigned
  calc (a * b - a * shoupPrecompUnsigned b / RNat * QNat) % QNat
      = ((a * b - a * shoupPrecompUnsigned b / RNat * QNat) +
          a * shoupPrecompUnsigned b / RNat * QNat) % QNat := by
          rw [Nat.add_mul_mod_self_right]
    _ = (a * b) % QNat := by rw [Nat.sub_add_cancel hle]

theorem shoupMulUnsigned_bound (a b : Nat) (ha : a < RNat) :
    shoupMulUnsigned a b < 2 * QNat := by
  have hle := shoupMulUnsigned_no_underflow a b
  unfold shoupMulUnsigned shoupPrecompUnsigned QNat RNat at *
  generalize hbp_eq : (b * 65536) / 3329 = bp at hle ⊢
  generalize hqh_eq : (a * bp) / 65536 = qh at hle ⊢
  have hbp : b * 65536 < bp * 3329 + 3329 := by
    rw [← hbp_eq]
    have := Nat.div_add_mod (b * 65536) 3329
    have := Nat.mod_lt (b * 65536) (by decide : 0 < 3329)
    omega
  have hqh : a * bp < qh * 65536 + 65536 := by
    rw [← hqh_eq]
    have := Nat.div_add_mod (a * bp) 65536
    have := Nat.mod_lt (a * bp) (by decide : 0 < 65536)
    omega
  have hstep1 : a * (b * 65536) ≤ a * (bp * 3329 + 3329) := Nat.mul_le_mul_left a (Nat.le_of_lt hbp)
  have hstep2 : a * bp * 3329 < (qh * 65536 + 65536) * 3329 := Nat.mul_lt_mul_of_pos_right hqh (by decide)
  have ha3329 : a * 3329 < 65536 * 3329 := Nat.mul_lt_mul_of_pos_right ha (by decide)
  have h4 : a * b * 65536 < (2 * 3329) * 65536 + qh * 3329 * 65536 := by
    calc a * b * 65536
        = a * (b * 65536) := Nat.mul_assoc a b 65536
      _ ≤ a * (bp * 3329 + 3329) := hstep1
      _ = a * bp * 3329 + a * 3329 := by rw [Nat.mul_add, Nat.mul_assoc]
      _ < (qh * 65536 + 65536) * 3329 + 65536 * 3329 := Nat.add_lt_add hstep2 ha3329
      _ = (2 * 3329) * 65536 + qh * 3329 * 65536 := by
          rw [Nat.add_mul, Nat.mul_assoc qh 65536 3329, Nat.mul_comm 65536 3329,
              ← Nat.mul_assoc qh 3329 65536, Nat.add_assoc, Nat.add_comm]
  have hsub : (a * b - qh * 3329) * 65536 + qh * 3329 * 65536 = a * b * 65536 := by
    rw [← Nat.add_mul, Nat.sub_add_cancel hle]
  rw [← hsub] at h4
  exact Nat.lt_of_mul_lt_mul_right (Nat.lt_of_add_lt_add_right h4)

/-- Signed Shoup precomputation: round(b * 2^15 / q). -/
def shoupPrecompSigned (b : Int) : Int :=
  (b * 32768 + 1664) / Q

/-- Signed Shoup modular multiplication (NEON/AVX2 style). -/
def shoupMulSigned (a b : Int) : Int :=
  a * b - ((a * shoupPrecompSigned b + 16384) / 32768) * Q

theorem shoupMulSigned_congr (a b : Int) :
    shoupMulSigned a b % Q = (a * b) % Q := by
  unfold shoupMulSigned Q; omega

theorem shoupMulSigned_bound (a b : Int) (ha : -32767 ≤ a ∧ a ≤ 32767) :
    -Q < shoupMulSigned a b ∧ shoupMulSigned a b < Q := by
  unfold shoupMulSigned shoupPrecompSigned Q
  generalize hbp_def : (b * 32768 + 1664) / 3329 = bp
  generalize hqh_def : (a * bp + 16384) / 32768 = qh
  have hbp : -1664 ≤ b * 32768 - bp * 3329 ∧ b * 32768 - bp * 3329 ≤ 1664 := by omega
  have hqh : -16384 ≤ a * bp - qh * 32768 ∧ a * bp - qh * 32768 ≤ 16383 := by omega
  have hmul : (a * b - qh * 3329) * 32768 =
      a * (b * 32768 - bp * 3329) + (a * bp - qh * 32768) * 3329 := by
    have h1 : a * (b * 32768 - bp * 3329) = a * b * 32768 - a * bp * 3329 := by
      rw [Int.mul_sub, Int.mul_assoc, Int.mul_assoc]
    have h2 : (a * bp - qh * 32768) * 3329 = a * bp * 3329 - qh * 3329 * 32768 := by
      rw [Int.sub_mul]; omega
    rw [Int.sub_mul, h1, h2]; omega
  generalize he_def : b * 32768 - bp * 3329 = e at hbp hmul
  have hae : -32767 * 1664 ≤ a * e ∧ a * e ≤ 32767 * 1664 := by
    have habs : a.natAbs ≤ 32767 := by omega
    have hebs : e.natAbs ≤ 1664 := by omega
    have hprod : (a * e).natAbs ≤ 32767 * 1664 := by
      rw [Int.natAbs_mul]; exact Nat.mul_le_mul habs hebs
    omega
  omega

/-! ### 5. Compress_d and Decompress_d (FIPS 203 Section 4.2.1) -/

/-- FIPS 203 Compress_d(x) = round((2^d / q) * x) mod 2^d. -/
def compress (d x : Nat) : Nat :=
  ((x * 2 ^ (d + 1) + QNat) / (2 * QNat)) % 2 ^ d

/-- Equivalent form using (x * 2^d + 1664) / 3329 (valid because q = 3329 is odd). -/
theorem compress_eq_half_add (d x : Nat) :
    compress d x = ((x * 2 ^ d + 1664) / QNat) % 2 ^ d := by
  unfold compress QNat
  congr 1
  have hpow : x * 2 ^ (d + 1) = 2 * (x * 2 ^ d) := by
    rw [Nat.pow_succ, ← Nat.mul_assoc, Nat.mul_comm (x * 2 ^ d) 2]
  rw [hpow]
  omega

/-- FIPS 203 Decompress_d(y) = round((q / 2^d) * y) for d >= 1. -/
def decompress (d y : Nat) : Nat :=
  (y * QNat + 2 ^ (d - 1)) / 2 ^ d

theorem compress_lt (d x : Nat) : compress d x < 2 ^ d :=
  Nat.mod_lt _ (Nat.two_pow_pos d)

theorem decompress_lt_q (d y : Nat) (hd1 : 1 ≤ d) (hd11 : d ≤ 11) (hy : y < 2 ^ d) :
    decompress d y < QNat := by
  unfold decompress QNat
  have hpow_d : 2 ^ d ≤ 2048 := Nat.pow_le_pow_right (by decide) hd11
  have hpow_pred : 2 * 2 ^ (d - 1) = 2 ^ d := by
    cases d with
    | zero => omega
    | succ k => simp [Nat.pow_succ, Nat.mul_comm]
  have h1 : y + 1 ≤ 2 ^ d := hy
  have h2 : (y + 1) * 3329 ≤ 2 ^ d * 3329 := Nat.mul_le_mul_right 3329 h1
  have hnum : y * 3329 + 2 ^ (d - 1) < 3329 * 2 ^ d := by
    rw [Nat.add_mul, Nat.one_mul] at h2
    rw [Nat.mul_comm 3329 (2 ^ d)]
    omega
  exact (Nat.div_lt_iff_lt_mul (Nat.two_pow_pos d)).mpr hnum

/-- Exact FIPS 203 roundtrip: Compress_d (Decompress_d y) = y for all 1 <= d <= 11 and y < 2^d. -/
theorem compress_decompress (d y : Nat) (hd1 : 1 ≤ d) (hd11 : d ≤ 11) (hy : y < 2 ^ d) :
    compress d (decompress d y) = y := by
  unfold compress decompress QNat
  have hpow_d : 2 ^ d ≤ 2048 := Nat.pow_le_pow_right (by decide) hd11
  have hpow_pos : 0 < 2 ^ d := Nat.two_pow_pos d
  have hpow_pred : 2 * 2 ^ (d - 1) = 2 ^ d := by
    cases d with
    | zero => omega
    | succ k => simp [Nat.pow_succ, Nat.mul_comm]
  have hpow_succ : 2 ^ (d + 1) = 2 * 2 ^ d := by rw [Nat.pow_succ, Nat.mul_comm]
  let y' := (y * 3329 + 2 ^ (d - 1)) / 2 ^ d
  have hdiv : y' * 2 ^ d + (y * 3329 + 2 ^ (d - 1)) % 2 ^ d = y * 3329 + 2 ^ (d - 1) := by
    rw [Nat.mul_comm]; exact Nat.div_add_mod _ _
  have hmod : (y * 3329 + 2 ^ (d - 1)) % 2 ^ d < 2 ^ d := Nat.mod_lt _ hpow_pos
  have hmul_y' : y' * 2 ^ (d + 1) = 2 * (y' * 2 ^ d) := by
    rw [hpow_succ, ← Nat.mul_assoc, Nat.mul_comm y' 2, Nat.mul_assoc]
  have hlo : y * (2 * 3329) ≤ y' * 2 ^ (d + 1) + 3329 := by
    rw [hmul_y']; omega
  have hhi : y' * 2 ^ (d + 1) + 3329 < (y + 1) * (2 * 3329) := by
    rw [hmul_y', Nat.add_mul, Nat.one_mul]; omega
  have hq : (y' * 2 ^ (d + 1) + 3329) / (2 * 3329) = y := by omega
  change ((y' * 2 ^ (d + 1) + 3329) / (2 * 3329)) % 2 ^ d = y
  rw [hq, Nat.mod_eq_of_lt hy]

/-- Centered distance modulo q between two residues a, b < q. -/
def distModQ (a b : Nat) : Nat :=
  min (if a ≥ b then a - b else b - a) (QNat - (if a ≥ b then a - b else b - a))

/-- FIPS 203 rounding error bound: dist_q(Decompress_d(Compress_d(x)), x) <= (q + 2^d) / 2^(d+1). -/
theorem decompress_compress_error (d x : Nat) (hd1 : 1 ≤ d) (hd11 : d ≤ 11) (hx : x < QNat) :
    distModQ (decompress d (compress d x)) x ≤ (QNat + 2 ^ d) / 2 ^ (d + 1) := by
  have hpow_d : 2 ^ d ≤ 2048 := Nat.pow_le_pow_right (by decide) hd11
  have hpow_pos : 0 < 2 ^ d := Nat.two_pow_pos d
  have hpow_pred : 2 * 2 ^ (d - 1) = 2 ^ d := by
    cases d with
    | zero => omega
    | succ k => simp [Nat.pow_succ, Nat.mul_comm]
  have hpow_succ : 2 ^ (d + 1) = 2 * 2 ^ d := by rw [Nat.pow_succ, Nat.mul_comm]
  let y0 := (x * 2 ^ (d + 1) + QNat) / (2 * QNat)
  have hy0_le : y0 ≤ 2 ^ d := by
    have h1 : x * 2 ^ (d + 1) + QNat < (2 ^ d + 1) * (2 * QNat) := by
      rw [hpow_succ]
      have hxm : x * (2 * 2 ^ d) ≤ (QNat - 1) * (2 * 2 ^ d) :=
        Nat.mul_le_mul_right _ (by omega)
      have hmul : (2 ^ d + 1) * (2 * QNat) = QNat * (2 * 2 ^ d) + 2 * QNat := by
        rw [Nat.add_mul, Nat.one_mul, Nat.mul_comm (2 ^ d) (2 * QNat), ← Nat.mul_assoc,
          Nat.mul_comm 2 QNat, Nat.mul_assoc]
      have hmul2 : (QNat - 1) * (2 * 2 ^ d) + 1 * (2 * 2 ^ d) = QNat * (2 * 2 ^ d) := by
        rw [← Nat.add_mul, Nat.sub_add_cancel (by unfold QNat; omega)]
      unfold QNat at *; omega
    exact Nat.lt_succ_iff.mp ((Nat.div_lt_iff_lt_mul (by unfold QNat; omega)).mpr h1)
  have hy0_div : y0 * (2 * QNat) + (x * 2 ^ (d + 1) + QNat) % (2 * QNat) =
      x * 2 ^ (d + 1) + QNat := by
    rw [Nat.mul_comm]; exact Nat.div_add_mod _ _
  have hy0_mod : (x * 2 ^ (d + 1) + QNat) % (2 * QNat) < 2 * QNat :=
    Nat.mod_lt _ (by unfold QNat; omega)
  by_cases hwrap : y0 = 2 ^ d
  · have hc : compress d x = 0 := by
      change y0 % 2 ^ d = 0
      rw [hwrap, Nat.mod_self]
    have hd0 : decompress d 0 = 0 := by
      unfold decompress
      have : 0 * QNat + 2 ^ (d - 1) < 2 ^ d := by omega
      exact Nat.div_eq_of_lt this
    rw [hc, hd0]
    unfold distModQ
    have hdiff : QNat - x ≤ (QNat + 2 ^ d) / 2 ^ (d + 1) := by
      rw [Nat.le_div_iff_mul_le (Nat.two_pow_pos (d + 1))]
      have hsub : (QNat - x) * 2 ^ (d + 1) + x * 2 ^ (d + 1) = QNat * 2 ^ (d + 1) := by
        rw [← Nat.add_mul, Nat.sub_add_cancel (Nat.le_of_lt hx)]
      have heq : y0 * (2 * QNat) = QNat * 2 ^ (d + 1) := by
        rw [hwrap, hpow_succ, Nat.mul_comm (2 ^ d) (2 * QNat), ← Nat.mul_assoc,
          Nat.mul_comm 2 QNat, Nat.mul_assoc]
      omega
    have hmin : min (if 0 ≥ x then 0 - x else x - 0) (QNat - (if 0 ≥ x then 0 - x else x - 0)) ≤ QNat - x := by
      split
      · have : x = 0 := by omega
        subst this; exact Nat.min_le_right _ _
      · exact Nat.min_le_right _ _
    exact Nat.le_trans hmin hdiff
  · have hy0_lt : y0 < 2 ^ d := by omega
    have hc : compress d x = y0 := Nat.mod_eq_of_lt hy0_lt
    rw [hc]
    let x' := decompress d y0
    have hx'_div : x' * 2 ^ d + (y0 * QNat + 2 ^ (d - 1)) % 2 ^ d = y0 * QNat + 2 ^ (d - 1) := by
      rw [Nat.mul_comm]; exact Nat.div_add_mod _ _
    have hx'_mod : (y0 * QNat + 2 ^ (d - 1)) % 2 ^ d < 2 ^ d := Nat.mod_lt _ hpow_pos
    have habs : (if x' ≥ x then x' - x else x - x') * 2 ^ (d + 1) ≤ QNat + 2 ^ d := by
      split
      · rename_i hge
        have h1 : (x' - x) * 2 ^ (d + 1) + x * 2 ^ (d + 1) = x' * 2 ^ (d + 1) := by
          rw [← Nat.add_mul, Nat.sub_add_cancel hge]
        have h2 : x' * 2 ^ (d + 1) = 2 * (x' * 2 ^ d) := by
          rw [hpow_succ, ← Nat.mul_assoc, Nat.mul_comm x' 2, Nat.mul_assoc]
        have h3 : y0 * (2 * QNat) = 2 * (y0 * QNat) := by
          rw [← Nat.mul_assoc, Nat.mul_comm y0 2, Nat.mul_assoc]
        omega
      · rename_i hlt
        have h1 : (x - x') * 2 ^ (d + 1) + x' * 2 ^ (d + 1) = x * 2 ^ (d + 1) := by
          rw [← Nat.add_mul, Nat.sub_add_cancel (by omega)]
        have h2 : x' * 2 ^ (d + 1) = 2 * (x' * 2 ^ d) := by
          rw [hpow_succ, ← Nat.mul_assoc, Nat.mul_comm x' 2, Nat.mul_assoc]
        have h3 : y0 * (2 * QNat) = 2 * (y0 * QNat) := by
          rw [← Nat.mul_assoc, Nat.mul_comm y0 2, Nat.mul_assoc]
        omega
    have hle : (if x' ≥ x then x' - x else x - x') ≤ (QNat + 2 ^ d) / 2 ^ (d + 1) :=
      (Nat.le_div_iff_mul_le (Nat.two_pow_pos (d + 1))).mpr habs
    unfold distModQ
    exact Nat.le_trans (Nat.min_le_left _ _) hle

/-- Specialized concrete FIPS 203 Compress/Decompress theorems for d ∈ {1, 4, 5, 10, 11}. -/
theorem compress_decompress_d1 (y : Nat) (hy : y < 2) :
    compress 1 (decompress 1 y) = y ∧ decompress 1 y < QNat :=
  ⟨compress_decompress 1 y (by decide) (by decide) hy, decompress_lt_q 1 y (by decide) (by decide) hy⟩

theorem compress_decompress_d4 (y : Nat) (hy : y < 16) :
    compress 4 (decompress 4 y) = y ∧ decompress 4 y < QNat :=
  ⟨compress_decompress 4 y (by decide) (by decide) hy, decompress_lt_q 4 y (by decide) (by decide) hy⟩

theorem compress_decompress_d5 (y : Nat) (hy : y < 32) :
    compress 5 (decompress 5 y) = y ∧ decompress 5 y < QNat :=
  ⟨compress_decompress 5 y (by decide) (by decide) hy, decompress_lt_q 5 y (by decide) (by decide) hy⟩

theorem compress_decompress_d10 (y : Nat) (hy : y < 1024) :
    compress 10 (decompress 10 y) = y ∧ decompress 10 y < QNat :=
  ⟨compress_decompress 10 y (by decide) (by decide) hy, decompress_lt_q 10 y (by decide) (by decide) hy⟩

theorem compress_decompress_d11 (y : Nat) (hy : y < 2048) :
    compress 11 (decompress 11 y) = y ∧ decompress 11 y < QNat :=
  ⟨compress_decompress 11 y (by decide) (by decide) hy, decompress_lt_q 11 y (by decide) (by decide) hy⟩

theorem decompress_compress_error_d1 (x : Nat) (hx : x < QNat) :
    distModQ (decompress 1 (compress 1 x)) x ≤ 832 :=
  decompress_compress_error 1 x (by decide) (by decide) hx

theorem decompress_compress_error_d4 (x : Nat) (hx : x < QNat) :
    distModQ (decompress 4 (compress 4 x)) x ≤ 104 :=
  decompress_compress_error 4 x (by decide) (by decide) hx

theorem decompress_compress_error_d5 (x : Nat) (hx : x < QNat) :
    distModQ (decompress 5 (compress 5 x)) x ≤ 52 :=
  decompress_compress_error 5 x (by decide) (by decide) hx

theorem decompress_compress_error_d10 (x : Nat) (hx : x < QNat) :
    distModQ (decompress 10 (compress 10 x)) x ≤ 2 :=
  decompress_compress_error 10 x (by decide) (by decide) hx

theorem decompress_compress_error_d11 (x : Nat) (hx : x < QNat) :
    distModQ (decompress 11 (compress 11 x)) x ≤ 1 :=
  decompress_compress_error 11 x (by decide) (by decide) hx

/-! ### 6. CBD2 and CBD3 Range Bounds (FIPS 203 Algorithm 8) -/

/-- Extract bit k of a natural number as 0 or 1. -/
def bitAt (x k : Nat) : Nat := (x / 2 ^ k) % 2

theorem bitAt_le_one (x k : Nat) : bitAt x k ≤ 1 := by
  unfold bitAt; omega

/-- CBD2 sample from 4 bits of a byte/nibble: (b0 + b1) - (b2 + b3). -/
def cbd2Sample (bits : Nat) : Int :=
  ((bitAt bits 0 + bitAt bits 1 : Nat) : Int) - ((bitAt bits 2 + bitAt bits 3 : Nat) : Int)

/-- CBD3 sample from 6 bits: (b0 + b1 + b2) - (b3 + b4 + b5). -/
def cbd3Sample (bits : Nat) : Int :=
  ((bitAt bits 0 + bitAt bits 1 + bitAt bits 2 : Nat) : Int) -
  ((bitAt bits 3 + bitAt bits 4 + bitAt bits 5 : Nat) : Int)

theorem cbd2Sample_bounds (bits : Nat) :
    -2 ≤ cbd2Sample bits ∧ cbd2Sample bits ≤ 2 := by
  unfold cbd2Sample
  have h0 := bitAt_le_one bits 0
  have h1 := bitAt_le_one bits 1
  have h2 := bitAt_le_one bits 2
  have h3 := bitAt_le_one bits 3
  omega

theorem cbd3Sample_bounds (bits : Nat) :
    -3 ≤ cbd3Sample bits ∧ cbd3Sample bits ≤ 3 := by
  unfold cbd3Sample
  have h0 := bitAt_le_one bits 0
  have h1 := bitAt_le_one bits 1
  have h2 := bitAt_le_one bits 2
  have h3 := bitAt_le_one bits 3
  have h4 := bitAt_le_one bits 4
  have h5 := bitAt_le_one bits 5
  omega

/-- Canonicalized CBD2/CBD3 modulo q lies in [0, q-1]. -/
theorem cbd2Sample_mod_q_bounds (bits : Nat) :
    0 ≤ cbd2Sample bits % Q ∧ cbd2Sample bits % Q < Q := by
  unfold Q; omega

theorem cbd3Sample_mod_q_bounds (bits : Nat) :
    0 ≤ cbd3Sample bits % Q ∧ cbd3Sample bits % Q < Q := by
  unfold Q; omega

/-! ### 7. SampleNTT Rejection-Sampling Bounds (FIPS 203 Algorithm 7) -/

/-- First 12-bit candidate from 3 bytes (b0, b1, b2). -/
def sampleNttD1 (b0 b1 : Nat) : Nat := b0 + 256 * (b1 % 16)

/-- Second 12-bit candidate from 3 bytes (b0, b1, b2). -/
def sampleNttD2 (b1 b2 : Nat) : Nat := (b1 / 16) + 16 * b2

theorem sampleNttD1_lt_4096 (b0 b1 : Nat) (h0 : b0 < 256) :
    sampleNttD1 b0 b1 < 4096 := by
  unfold sampleNttD1; omega

theorem sampleNttD2_lt_4096 (b1 b2 : Nat) (h1 : b1 < 256) (h2 : b2 < 256) :
    sampleNttD2 b1 b2 < 4096 := by
  unfold sampleNttD2; omega

/-- Acceptance filter for a single 3-byte triple returns 0, 1, or 2 elements, all < 3329. -/
def sampleNttTriple (b0 b1 b2 : Nat) : List Nat :=
  (if sampleNttD1 b0 b1 < QNat then [sampleNttD1 b0 b1] else []) ++
  (if sampleNttD2 b1 b2 < QNat then [sampleNttD2 b1 b2] else [])

theorem sampleNttTriple_lt_q (b0 b1 b2 : Nat) :
    ∀ c ∈ sampleNttTriple b0 b1 b2, c < QNat := by
  unfold sampleNttTriple
  intro c hc
  simp only [List.mem_append] at hc
  rcases hc with h1 | h2
  · split at h1 <;> simp_all
  · split at h2 <;> simp_all

theorem sampleNttTriple_len_le_two (b0 b1 b2 : Nat) :
    (sampleNttTriple b0 b1 b2).length ≤ 2 := by
  unfold sampleNttTriple
  simp only [List.length_append]
  split <;> split <;> simp

/-- Process n 3-byte triples from a byte stream (one SHAKE128 block has 168 bytes = 56 triples). -/
def sampleNttBlock (bytes : Nat → Nat) : Nat → List Nat
  | 0 => []
  | k + 1 => sampleNttBlock bytes k ++ sampleNttTriple (bytes (3 * k)) (bytes (3 * k + 1)) (bytes (3 * k + 2))

theorem sampleNttBlock_lt_q (bytes : Nat → Nat) (n : Nat) :
    ∀ c ∈ sampleNttBlock bytes n, c < QNat := by
  induction n with
  | zero => simp [sampleNttBlock]
  | succ k ih =>
    intro c hc
    simp only [sampleNttBlock, List.mem_append] at hc
    rcases hc with h1 | h2
    · exact ih c h1
    · exact sampleNttTriple_lt_q _ _ _ c h2

theorem sampleNttBlock_len_le (bytes : Nat → Nat) (n : Nat) :
    (sampleNttBlock bytes n).length ≤ 2 * n := by
  induction n with
  | zero => simp [sampleNttBlock]
  | succ k ih =>
    simp only [sampleNttBlock, List.length_append]
    have ht := sampleNttTriple_len_le_two (bytes (3 * k)) (bytes (3 * k + 1)) (bytes (3 * k + 2))
    omega

/-- One full SHAKE128 block (168 bytes = 56 triples) yields <= 112 accepted coefficients. -/
theorem sampleNtt_shake128_block_count (bytes : Nat → Nat) :
    (sampleNttBlock bytes 56).length ≤ 112 :=
  sampleNttBlock_len_le bytes 56

/-- Buffer safety for block-at-a-time SampleNTT: starting with idx < 256,
    appending one SHAKE128 block keeps final buffer index < 368 <= 384. -/
theorem sampleNtt_buffer_index_safe (bytes : Nat → Nat) (idx : Nat) (hidx : idx < 256) :
    idx + (sampleNttBlock bytes 56).length < 368 ∧ 368 ≤ 384 := by
  have hlen := sampleNtt_shake128_block_count bytes
  omega

/-! ### 8. ML-KEM Radix-2 NTT / INTT Butterfly & Full 256-Coeff Roundtrip (FIPS 203 Algs 9 & 10) -/

/-- 7-bit bit-reversal function BitRev_7. -/
def bitRev7 (x : Nat) : Nat :=
  ((x / 1) % 2) * 64 + ((x / 2) % 2) * 32 + ((x / 4) % 2) * 16 +
  ((x / 8) % 2) * 8 + ((x / 16) % 2) * 4 + ((x / 32) % 2) * 2 +
  ((x / 64) % 2) * 1

/-- Key FIPS 203 twiddle pairing identity:
    for each layer with m = 2^s blocks (s < 7) and 0 <= b < m,
    BitRev_7(m + b) + BitRev_7(2*m - 1 - b) = 128. -/
theorem bitRev7_pair_sum_fin :
    ∀ s : Fin 7, ∀ b : Fin (2 ^ s.val),
      bitRev7 (2 ^ s.val + b.val) + bitRev7 (2 * 2 ^ s.val - 1 - b.val) = 128 := by
  decide

theorem bitRev7_pair_sum (s b : Nat) (hs : s < 7) (hb : b < 2 ^ s) :
    bitRev7 (2 ^ s + b) + bitRev7 (2 * 2 ^ s - 1 - b) = 128 :=
  bitRev7_pair_sum_fin ⟨s, hs⟩ ⟨b, hb⟩

/-- Forward and inverse twiddle factors for layer s (len = 2^(7-s), m = 2^s blocks) and block b. -/
def zetaFwd (s b : Nat) : Int := powMod ZETA (bitRev7 (2 ^ s + b)) Q
def zetaInv (s b : Nat) : Int := powMod ZETA (bitRev7 (2 * 2 ^ s - 1 - b)) Q

/-- Product of forward and inverse twiddle factors is -1 (mod 3329). -/
theorem zetaFwd_mul_zetaInv (s b : Nat) (hs : s < 7) (hb : b < 2 ^ s) :
    (zetaFwd s b * zetaInv s b) % Q = (-1) % Q := by
  unfold zetaFwd zetaInv
  rw [powMod_mul, bitRev7_pair_sum s b hs hb, zeta_pow_128_powMod]
  decide

/-- Cooley-Tukey forward butterfly: (a + ζ * b, a - ζ * b) mod q. -/
def ctButterfly (a b z : Int) : Int × Int :=
  ((a + z * b) % Q, (a - z * b) % Q)

/-- Gentleman-Sande inverse butterfly: (a' + b', ζ_inv * (b' - a')) mod q. -/
def gsButterfly (a' b' zInv : Int) : Int × Int :=
  ((a' + b') % Q, (zInv * (b' - a')) % Q)

/-- Butterfly roundtrip: if zFwd * zInv ≡ -1 (mod q), GS(CT(a, b, zFwd), zInv) ≡ (2a, 2b) (mod q). -/
theorem gs_ct_butterfly_inverse (a b zFwd zInv : Int) (hz : (zFwd * zInv) % Q = (-1) % Q) :
    let p := ctButterfly a b zFwd
    let r := gsButterfly p.1 p.2 zInv
    r.1 % Q = (2 * a) % Q ∧ r.2 % Q = (2 * b) % Q := by
  simp only [ctButterfly, gsButterfly, Int.emod_emod]
  constructor
  · rw [Int.add_emod, Int.emod_emod, Int.emod_emod, ← Int.add_emod]
    have : a + zFwd * b + (a - zFwd * b) = 2 * a := by omega
    rw [this]
  · have hsub : ((a - zFwd * b) % Q - (a + zFwd * b) % Q) % Q = (-2 * zFwd * b) % Q := by
      rw [Int.sub_emod, Int.emod_emod, Int.emod_emod, ← Int.sub_emod]
      have : a - zFwd * b - (a + zFwd * b) = -2 * zFwd * b := by
        rw [Int.mul_assoc]; omega
      rw [this]
    rw [Int.mul_emod, hsub, ← Int.mul_emod]
    have hrearr : zInv * (-2 * zFwd * b) = (zFwd * zInv) * (-2 * b) := by
      have h1 : zInv * (-2 * zFwd * b) = (zInv * (-2 * zFwd)) * b := (Int.mul_assoc _ _ _).symm
      have h2 : zInv * (-2 * zFwd) = (zFwd * zInv) * (-2) := by
        rw [Int.mul_comm (-2) zFwd, ← Int.mul_assoc, Int.mul_comm zInv zFwd]
      rw [h1, h2, Int.mul_assoc]
    rw [hrearr, Int.mul_emod, hz, ← Int.mul_emod]
    have hneg : (-1 : Int) * (-2 * b) = 2 * b := by omega
    rw [hneg]

private theorem ntt_partner_hi_lt (s : Nat) (i : Fin 256)
    (hoff : i.val % (2 * 2 ^ (7 - s)) < 2 ^ (7 - s)) :
    i.val + 2 ^ (7 - s) < 256 := by
  have hi := i.isLt
  have hstep_pos : 0 < 2 * 2 ^ (7 - s) := by have := Nat.two_pow_pos (7 - s); omega
  have hstep : (2 * 2 ^ (7 - s)) * (i.val / (2 * 2 ^ (7 - s))) + i.val % (2 * 2 ^ (7 - s)) = i.val :=
    Nat.div_add_mod i.val (2 * 2 ^ (7 - s))
  have hdiv : 256 % (2 * 2 ^ (7 - s)) = 0 := by
    by_cases hs : s ≤ 7
    · have h7 : 256 = 2 ^ s * (2 * 2 ^ (7 - s)) := by
        rw [Nat.mul_comm 2, ← Nat.mul_assoc, ← Nat.pow_add]
        have : s + (7 - s) = 7 := by omega
        rw [this]
      rw [h7]; exact Nat.mul_mod_left _ _
    · have : 7 - s = 0 := by omega
      rw [this]
  have hblk : i.val / (2 * 2 ^ (7 - s)) < 256 / (2 * 2 ^ (7 - s)) := by
    exact (Nat.div_lt_iff_lt_mul hstep_pos).mpr (by
      have := Nat.div_mul_cancel (Nat.dvd_of_mod_eq_zero hdiv)
      rw [this]; exact hi)
  have hmul : (i.val / (2 * 2 ^ (7 - s)) + 1) * (2 * 2 ^ (7 - s)) ≤ 256 := by
    have h1 : i.val / (2 * 2 ^ (7 - s)) + 1 ≤ 256 / (2 * 2 ^ (7 - s)) := hblk
    have h2 := Nat.mul_le_mul_right (2 * 2 ^ (7 - s)) h1
    rwa [Nat.div_mul_cancel (Nat.dvd_of_mod_eq_zero hdiv)] at h2
  rw [Nat.add_mul, Nat.one_mul, Nat.mul_comm (i.val / (2 * 2 ^ (7 - s)))] at hmul
  omega

private theorem ntt_partner_lo_lt (s : Nat) (i : Fin 256) :
    i.val - 2 ^ (7 - s) < 256 :=
  Nat.lt_of_le_of_lt (Nat.sub_le _ _) i.isLt

/-- One forward NTT layer for stage s ∈ {0..6} (len = 2^(7 - s) ∈ {128, 64, 32, 16, 8, 4, 2}). -/
def nttLayer (s : Nat) (f : Fin 256 → Int) : Fin 256 → Int :=
  fun i =>
    if h : i.val % (2 * 2 ^ (7 - s)) < 2 ^ (7 - s) then
      (f i + zetaFwd s (i.val / (2 * 2 ^ (7 - s))) *
        f ⟨i.val + 2 ^ (7 - s), ntt_partner_hi_lt s i h⟩) % Q
    else
      (f ⟨i.val - 2 ^ (7 - s), ntt_partner_lo_lt s i⟩ -
        zetaFwd s (i.val / (2 * 2 ^ (7 - s))) * f i) % Q

/-- One inverse NTT layer for stage s ∈ {0..6} (len = 2^(7 - s)). -/
def inttLayer (s : Nat) (f : Fin 256 → Int) : Fin 256 → Int :=
  fun i =>
    if h : i.val % (2 * 2 ^ (7 - s)) < 2 ^ (7 - s) then
      (f i + f ⟨i.val + 2 ^ (7 - s), ntt_partner_hi_lt s i h⟩) % Q
    else
      (zetaInv s (i.val / (2 * 2 ^ (7 - s))) *
        (f i - f ⟨i.val - 2 ^ (7 - s), ntt_partner_lo_lt s i⟩)) % Q

/-- Inverse layer respects modular equivalence. -/
theorem inttLayer_congr (s : Nat) (f g : Fin 256 → Int)
    (h : ∀ i, f i % Q = g i % Q) (i : Fin 256) :
    inttLayer s f i % Q = inttLayer s g i % Q := by
  unfold inttLayer
  split
  · rw [Int.emod_emod, Int.emod_emod, Int.add_emod, h, h, ← Int.add_emod]
  · rw [Int.emod_emod, Int.emod_emod, Int.mul_emod, Int.sub_emod, h, h, ← Int.sub_emod, ← Int.mul_emod]

/-- Inverse layer is linear (commutes with scalar multiplication mod q). -/
theorem inttLayer_scale (s : Nat) (c : Int) (f : Fin 256 → Int) (i : Fin 256) :
    inttLayer s (fun j => c * f j) i % Q = (c * inttLayer s f i) % Q := by
  unfold inttLayer
  split
  · rw [Int.emod_emod, Int.mul_emod, Int.emod_emod, ← Int.mul_emod, Int.mul_add]
  · rw [Int.emod_emod, Int.mul_emod c, Int.emod_emod, ← Int.mul_emod]
    have hre : zetaInv s (i.val / (2 * 2 ^ (7 - s))) *
        (c * f i - c * f ⟨i.val - 2 ^ (7 - s), ntt_partner_lo_lt s i⟩) =
        c * (zetaInv s (i.val / (2 * 2 ^ (7 - s))) *
        (f i - f ⟨i.val - 2 ^ (7 - s), ntt_partner_lo_lt s i⟩)) := by
      rw [← Int.mul_sub, ← Int.mul_assoc, Int.mul_comm _ c, Int.mul_assoc]
    rw [hre]

/-- Key layer inversion theorem: inttLayer s (nttLayer s f) i ≡ 2 * f i (mod 3329). -/
theorem inttLayer_nttLayer (s : Nat) (hs : s < 7) (f : Fin 256 → Int) (i : Fin 256) :
    inttLayer s (nttLayer s f) i % Q = (2 * f i) % Q := by
  have hlen_pos : 0 < 2 ^ (7 - s) := Nat.two_pow_pos (7 - s)
  have hstep_eq : 256 = 2 ^ s * (2 * 2 ^ (7 - s)) := by
    rw [Nat.mul_comm 2, ← Nat.mul_assoc, ← Nat.pow_add]
    have : s + (7 - s) = 7 := by omega
    rw [this]
  have hblk_lt : i.val / (2 * 2 ^ (7 - s)) < 2 ^ s := by
    have hi : i.val < 2 ^ s * (2 * 2 ^ (7 - s)) := hstep_eq ▸ i.isLt
    exact (Nat.div_lt_iff_lt_mul (by omega)).mpr hi
  have hz := zetaFwd_mul_zetaInv s (i.val / (2 * 2 ^ (7 - s))) hs hblk_lt
  unfold inttLayer nttLayer
  split
  · rename_i hoff
    have hj_blk : (i.val + 2 ^ (7 - s)) / (2 * 2 ^ (7 - s)) = i.val / (2 * 2 ^ (7 - s)) := by
      have hdiv := Nat.div_add_mod i.val (2 * 2 ^ (7 - s))
      have : i.val + 2 ^ (7 - s) = (2 * 2 ^ (7 - s)) * (i.val / (2 * 2 ^ (7 - s))) + (i.val % (2 * 2 ^ (7 - s)) + 2 ^ (7 - s)) := by omega
      rw [this, Nat.mul_add_div (by omega)]
      have : (i.val % (2 * 2 ^ (7 - s)) + 2 ^ (7 - s)) / (2 * 2 ^ (7 - s)) = 0 := Nat.div_eq_of_lt (by omega)
      omega
    have hj_off : ¬ ((i.val + 2 ^ (7 - s)) % (2 * 2 ^ (7 - s)) < 2 ^ (7 - s)) := by
      have hdiv := Nat.div_add_mod i.val (2 * 2 ^ (7 - s))
      have : i.val + 2 ^ (7 - s) = (2 * 2 ^ (7 - s)) * (i.val / (2 * 2 ^ (7 - s))) + (i.val % (2 * 2 ^ (7 - s)) + 2 ^ (7 - s)) := by omega
      rw [this, Nat.mul_add_mod, Nat.mod_eq_of_lt (by omega)]
      omega
    simp only [dite_eq_right hj_off, hj_blk]
    have hback : (⟨i.val + 2 ^ (7 - s) - 2 ^ (7 - s),
      ntt_partner_lo_lt s ⟨i.val + 2 ^ (7 - s), ntt_partner_hi_lt s i hoff⟩⟩ : Fin 256) = i := by
      apply Fin.ext; simp
    rw [hback]
    exact (gs_ct_butterfly_inverse (f i) (f ⟨i.val + 2 ^ (7 - s), ntt_partner_hi_lt s i hoff⟩)
      (zetaFwd s (i.val / (2 * 2 ^ (7 - s)))) (zetaInv s (i.val / (2 * 2 ^ (7 - s)))) hz).1
  · rename_i hoff
    have hmod_ge : 2 ^ (7 - s) ≤ i.val % (2 * 2 ^ (7 - s)) := by omega
    have hmod_lt : i.val % (2 * 2 ^ (7 - s)) < 2 * 2 ^ (7 - s) := Nat.mod_lt _ (by omega)
    have hj_blk : (i.val - 2 ^ (7 - s)) / (2 * 2 ^ (7 - s)) = i.val / (2 * 2 ^ (7 - s)) := by
      have hdiv := Nat.div_add_mod i.val (2 * 2 ^ (7 - s))
      have : i.val - 2 ^ (7 - s) = (2 * 2 ^ (7 - s)) * (i.val / (2 * 2 ^ (7 - s))) + (i.val % (2 * 2 ^ (7 - s)) - 2 ^ (7 - s)) := by omega
      rw [this, Nat.mul_add_div (by omega)]
      have : (i.val % (2 * 2 ^ (7 - s)) - 2 ^ (7 - s)) / (2 * 2 ^ (7 - s)) = 0 := Nat.div_eq_of_lt (by omega)
      omega
    have hj_off : (i.val - 2 ^ (7 - s)) % (2 * 2 ^ (7 - s)) < 2 ^ (7 - s) := by
      have hdiv := Nat.div_add_mod i.val (2 * 2 ^ (7 - s))
      have : i.val - 2 ^ (7 - s) = (2 * 2 ^ (7 - s)) * (i.val / (2 * 2 ^ (7 - s))) + (i.val % (2 * 2 ^ (7 - s)) - 2 ^ (7 - s)) := by omega
      rw [this, Nat.mul_add_mod, Nat.mod_eq_of_lt (by omega)]
      omega
    simp only [dite_eq_left hj_off, hj_blk]
    have hback : (⟨i.val - 2 ^ (7 - s) + 2 ^ (7 - s),
      ntt_partner_hi_lt s ⟨i.val - 2 ^ (7 - s), ntt_partner_lo_lt s i⟩ hj_off⟩ : Fin 256) = i := by
      apply Fin.ext; dsimp; have := Nat.div_add_mod i.val (2 * 2 ^ (7 - s)); omega
    rw [hback]
    exact (gs_ct_butterfly_inverse (f ⟨i.val - 2 ^ (7 - s), ntt_partner_lo_lt s i⟩) (f i)
      (zetaFwd s (i.val / (2 * 2 ^ (7 - s)))) (zetaInv s (i.val / (2 * 2 ^ (7 - s)))) hz).2

/-- Full 7-layer ML-KEM Forward NTT (FIPS 203 Algorithm 9). -/
def ntt (f : Fin 256 → Int) : Fin 256 → Int :=
  nttLayer 6 (nttLayer 5 (nttLayer 4 (nttLayer 3 (nttLayer 2 (nttLayer 1 (nttLayer 0 f))))))

/-- Full 7-layer ML-KEM Inverse NTT without final 128^-1 scaling. -/
def inttUnscaled (f : Fin 256 → Int) : Fin 256 → Int :=
  inttLayer 0 (inttLayer 1 (inttLayer 2 (inttLayer 3 (inttLayer 4 (inttLayer 5 (inttLayer 6 f))))))

/-- Full ML-KEM Inverse NTT (FIPS 203 Algorithm 10), including final 128^-1 = 3303 scaling. -/
def intt (f : Fin 256 → Int) : Fin 256 → Int :=
  fun i => (INV128 * inttUnscaled f i) % Q

private theorem peel_layer (s : Nat) (hs : s < 7) (c : Int) (f g : Fin 256 → Int)
    (hfg : ∀ i, g i % Q = (c * nttLayer s f i) % Q) (i : Fin 256) :
    inttLayer s g i % Q = ((2 * c) * f i) % Q := by
  rw [inttLayer_congr s g (fun j => c * nttLayer s f j) hfg i]
  rw [inttLayer_scale s c (nttLayer s f) i]
  rw [Int.mul_emod, inttLayer_nttLayer s hs f i, ← Int.mul_emod]
  have : c * (2 * f i) = (2 * c) * f i := by
    rw [← Int.mul_assoc, Int.mul_comm c 2]
  rw [this]

/-- Full 7-layer unscaled roundtrip: inttUnscaled (ntt f) i ≡ 128 * f i (mod 3329). -/
theorem inttUnscaled_ntt (f : Fin 256 → Int) (i : Fin 256) :
    inttUnscaled (ntt f) i % Q = (128 * f i) % Q := by
  unfold inttUnscaled ntt
  have h6 : ∀ j, inttLayer 6 (nttLayer 6 (nttLayer 5 (nttLayer 4 (nttLayer 3 (nttLayer 2 (nttLayer 1 (nttLayer 0 f))))))) j % Q =
      (2 * nttLayer 5 (nttLayer 4 (nttLayer 3 (nttLayer 2 (nttLayer 1 (nttLayer 0 f))))) j) % Q :=
    fun j => inttLayer_nttLayer 6 (by decide) _ j
  have h5 := peel_layer 5 (by decide) 2 _ _ h6
  have h4 := peel_layer 4 (by decide) 4 _ _ h5
  have h3 := peel_layer 3 (by decide) 8 _ _ h4
  have h2 := peel_layer 2 (by decide) 16 _ _ h3
  have h1 := peel_layer 1 (by decide) 32 _ _ h2
  exact peel_layer 0 (by decide) 64 _ _ h1 i

/-- FULL ML-KEM NTT/INTT ROUNDTRIP SOUNDNESS: INTT(NTT(f)) = f (mod 3329) for ALL polynomials f! -/
theorem intt_ntt_roundtrip (f : Fin 256 → Int) (i : Fin 256) :
    intt (ntt f) i % Q = f i % Q := by
  unfold intt
  rw [Int.emod_emod, Int.mul_emod, inttUnscaled_ntt f i, ← Int.mul_emod]
  have hre : INV128 * (128 * f i) = (128 * INV128) * f i := by
    rw [← Int.mul_assoc, Int.mul_comm INV128 128]
  rw [hre, Int.mul_emod, inv128_correct, Int.one_mul, Int.emod_emod]

end PqProofs.MlKemArith
