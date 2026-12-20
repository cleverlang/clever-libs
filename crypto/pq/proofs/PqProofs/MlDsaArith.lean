/-
  PqProofs/MlDsaArith.lean

  Formal verification of ML-DSA (FIPS 204) arithmetic over Z_q, q = 8380417:
  1. Modular exponentiation & root-of-unity properties (1753^256 ≡ -1, 256*8347681 ≡ 1 mod q)
  2. Signed Montgomery reduction (qinv = 58728449, |a| < 2^31*q -> |mont(a)| < q, congruence)
  3. Dilithium reduce32 exact bounds & congruence + true Barrett reduction (|barrett32(a)| <= 2^22)
  4. caddq canonicalization (-q <= a < q -> 0 <= caddq(a) < q)
  5. Cooley-Tukey / Gentleman-Sande butterfly inverse & full 256-coeff radix-2 NTT/INTT roundtrip
  6. Rejection-sampling bounds: RejNTTPoly (< q), RejBoundedPoly (eta=2 -> [-2,2], eta=4 -> [-4,4]),
     and SampleInBall (Hamming weight <= tau & coefficients in {-1, 0, 1})
-/

namespace PqProofs.MlDsaArith

/-- ML-DSA prime modulus q = 2^23 - 2^13 + 1 = 8380417. -/
def Q : Int := 8380417
def QNat : Nat := 8380417

/-- Montgomery radix R = 2^32. -/
def R : Int := 4294967296

/-- Montgomery constant qinv = 58728449 satisfying q * qinv ≡ 1 (mod 2^32). -/
def QINV : Int := 58728449

/-- Primitive 512th root of unity modulo 8380417. -/
def ZETA : Int := 1753

/-- Inverse of 256 modulo 8380417. -/
def INV256 : Int := 8347681

/-! ### 1. Basic Modular Arithmetic & Root-of-Unity Laws -/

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

theorem q_mul_qinv_mod_r : (Q * QINV) % R = 1 := by decide

private theorem pow_sq_mod (a m r : Int) (n : Nat) (h : (a ^ n) % m = r) :
    (a ^ (n + n)) % m = (r * r) % m := by
  rw [Int.pow_add, Int.mul_emod, h]

/-- 1753^256 ≡ -1 (mod 8380417), proven via 8 kernel-checked squarings. -/
theorem zeta_pow_256_mod_q : (ZETA ^ 256) % Q = (-1) % Q := by
  have h1 : (ZETA ^ 1) % Q = 1753 := by decide
  have h2 : (ZETA ^ 2) % Q = 3073009 := by rw [pow_sq_mod ZETA Q 1753 1 h1]; decide
  have h4 : (ZETA ^ 4) % Q = 3602218 := by rw [pow_sq_mod ZETA Q 3073009 2 h2]; decide
  have h8 : (ZETA ^ 8) % Q = 5010068 := by rw [pow_sq_mod ZETA Q 3602218 4 h4]; decide
  have h16 : (ZETA ^ 16) % Q = 7778734 := by rw [pow_sq_mod ZETA Q 5010068 8 h8]; decide
  have h32 : (ZETA ^ 32) % Q = 5178923 := by rw [pow_sq_mod ZETA Q 7778734 16 h16]; decide
  have h64 : (ZETA ^ 64) % Q = 3765607 := by rw [pow_sq_mod ZETA Q 5178923 32 h32]; decide
  have h128 : (ZETA ^ 128) % Q = 4808194 := by rw [pow_sq_mod ZETA Q 3765607 64 h64]; decide
  have h256 : (ZETA ^ 256) % Q = 8380416 := by rw [pow_sq_mod ZETA Q 4808194 128 h128]; decide
  rw [h256]; decide

theorem zeta_pow_256_powMod : powMod ZETA 256 Q = 8380416 := by
  rw [powMod_eq_pow_emod, zeta_pow_256_mod_q]; decide

/-- 1753^512 ≡ 1 (mod 8380417). -/
theorem zeta_pow_512_mod_q : (ZETA ^ 512) % Q = 1 := by
  have h : (512 : Nat) = 256 + 256 := rfl
  rw [h, pow_sq_mod ZETA Q 8380416 256 (by rw [zeta_pow_256_mod_q]; decide)]
  decide

/-- 1753 is a primitive 512th root of unity mod 8380417. -/
theorem zeta_primitive_512 :
    powMod ZETA 512 Q = 1 ∧ powMod ZETA 256 Q ≠ 1 := by
  constructor
  · rw [powMod_eq_pow_emod]; exact zeta_pow_512_mod_q
  · rw [zeta_pow_256_powMod]; decide

/-- 256 * 8347681 ≡ 1 (mod 8380417). -/
theorem inv256_correct : (256 * INV256) % Q = 1 := by decide

/-! ### 2. Signed Montgomery Reduction (q = 8380417, qinv = 58728449, R = 2^32) -/

/-- Signed 32-bit wrap into [-2^31, 2^31 - 1]. -/
def s32 (x : Int) : Int :=
  ((x + 2147483648) % 4294967296) - 2147483648

theorem s32_bounds (x : Int) : -2147483648 ≤ s32 x ∧ s32 x ≤ 2147483647 := by
  unfold s32; omega

theorem s32_mod (x : Int) : s32 x % 4294967296 = x % 4294967296 := by
  unfold s32; omega

/-- Signed Montgomery reduction for ML-DSA: (a - s32(a * QINV) * Q) / 2^32. -/
def montgomeryReduce (a : Int) : Int :=
  (a - s32 (a * QINV) * Q) / R

theorem montgomeryReduce_exact (a : Int) :
    montgomeryReduce a * R = a - s32 (a * QINV) * Q := by
  unfold montgomeryReduce Q R QINV
  have hmod : (a - s32 (a * 58728449) * 8380417) % 4294967296 = 0 := by
    have hs := s32_mod (a * 58728449)
    have h1 : (s32 (a * 58728449) * 8380417) % 4294967296 =
        (a * 58728449 * 8380417) % 4294967296 := by
      rw [Int.mul_emod, hs, ← Int.mul_emod]
    have h2 : a - a * 58728449 * 8380417 = -(a * (114592 * 4294967296)) := by omega
    omega
  omega

/-- Congruence: montgomeryReduce(a) * 2^32 ≡ a (mod q). -/
theorem montgomeryReduce_congr (a : Int) :
    (montgomeryReduce a * R) % Q = a % Q := by
  rw [montgomeryReduce_exact]
  unfold Q; omega

/-- Exact bound: |a| < 2^31 * q (in fact -2^31 * q <= a < 2^31 * q) -> |montgomeryReduce(a)| < q. -/
theorem montgomeryReduce_bound (a : Int) (hlo : -2147483648 * Q ≤ a) (hhi : a < 2147483648 * Q) :
    -Q < montgomeryReduce a ∧ montgomeryReduce a < Q := by
  have hex := montgomeryReduce_exact a
  have hs := s32_bounds (a * QINV)
  by_cases ha : a = -2147483648 * Q
  · subst ha
    have h0 : montgomeryReduce (-2147483648 * Q) = 0 := by decide
    rw [h0]; unfold Q; omega
  · unfold Q R QINV at *
    omega

/-! ### 3. reduce32 & Barrett Reduction (q = 8380417) -/

/-- Standard Dilithium/ML-DSA reduce32: a - floor((a + 2^22) / 2^23) * q. -/
def reduce32 (a : Int) : Int :=
  a - ((a + 4194304) / 8388608) * Q

theorem reduce32_congr (a : Int) : reduce32 a % Q = a % Q := by
  unfold reduce32 Q; omega

/-- Sharp Dilithium reduce32 range bound for |a| <= 2^31 - 2^22:
    -6283009 <= reduce32(a) <= 6283008 (strictly within (-q, q)). -/
theorem reduce32_bound_sharp (a : Int)
    (hlo : -(2147483648 - 4194304) ≤ a) (hhi : a ≤ 2147483648 - 4194304) :
    -6283009 ≤ reduce32 a ∧ reduce32 a ≤ 6283008 := by
  unfold reduce32 Q; omega

theorem reduce32_lt_q (a : Int)
    (hlo : -(2147483648 - 4194304) ≤ a) (hhi : a ≤ 2147483648 - 4194304) :
    -Q < reduce32 a ∧ reduce32 a < Q := by
  have h := reduce32_bound_sharp a hlo hhi
  unfold Q; omega

/-- True centered Barrett reduction for q = 8380417 using v = round(2^46 / q) = 8396807. -/
def barrett32 (a : Int) : Int :=
  a - ((a * 8396807 + 35184372088832) / 70368744177664) * Q

theorem barrett32_congr (a : Int) : barrett32 a % Q = a % Q := by
  unfold barrett32 Q; omega

/-- Exact 2^22 bound for true Barrett reduction:
    |a| <= 2^31 - 2^22 -> |barrett32(a)| <= 4190210 <= 2^22 (4194304)! -/
theorem barrett32_bound_2pow22 (a : Int)
    (hlo : -(2147483648 - 4194304) ≤ a) (hhi : a ≤ 2147483648 - 4194304) :
    -4194304 ≤ barrett32 a ∧ barrett32 a ≤ 4194304 := by
  unfold barrett32 Q; omega

/-- For |a| <= 2^22 (and a < 2^22), reduce32 is the identity and stays in [-2^22, 2^22]. -/
theorem reduce32_small_bound (a : Int) (hlo : -4194304 ≤ a) (hhi : a ≤ 4194303) :
    reduce32 a = a ∧ -4194304 ≤ reduce32 a ∧ reduce32 a ≤ 4194304 := by
  unfold reduce32 Q; omega

/-! ### 4. caddq Canonicalization -/

/-- Conditional add q: maps [-q, q-1] to [0, q-1]. -/
def caddq (a : Int) : Int :=
  if a < 0 then a + Q else a

theorem caddq_bounds (a : Int) (hlo : -Q ≤ a) (hhi : a < Q) :
    0 ≤ caddq a ∧ caddq a < Q := by
  unfold caddq Q at *; split <;> omega

theorem caddq_congr (a : Int) : caddq a % Q = a % Q := by
  unfold caddq Q; split <;> omega

theorem caddq_montgomeryReduce_bounds (a : Int)
    (hlo : -2147483648 * Q ≤ a) (hhi : a < 2147483648 * Q) :
    0 ≤ caddq (montgomeryReduce a) ∧ caddq (montgomeryReduce a) < Q := by
  have hb := montgomeryReduce_bound a hlo hhi
  exact caddq_bounds _ (by omega) hb.2

theorem caddq_reduce32_bounds (a : Int)
    (hlo : -(2147483648 - 4194304) ≤ a) (hhi : a ≤ 2147483648 - 4194304) :
    0 ≤ caddq (reduce32 a) ∧ caddq (reduce32 a) < Q := by
  have hb := reduce32_lt_q a hlo hhi
  exact caddq_bounds _ (by omega) hb.2

/-! ### 5. ML-DSA Radix-2 NTT / INTT Butterfly & Full 256-Coeff Roundtrip (FIPS 204 Algs 41 & 42) -/

/-- 8-bit bit-reversal function BitRev_8. -/
def bitRev8 (x : Nat) : Nat :=
  ((x / 1) % 2) * 128 + ((x / 2) % 2) * 64 + ((x / 4) % 2) * 32 +
  ((x / 8) % 2) * 16 + ((x / 16) % 2) * 8 + ((x / 32) % 2) * 4 +
  ((x / 64) % 2) * 2 + ((x / 128) % 2) * 1

/-- Key FIPS 204 twiddle pairing identity:
    for each of the 8 layers s < 8 (m = 2^s blocks) and 0 <= b < m,
    BitRev_8(m + b) + BitRev_8(2*m - 1 - b) = 256. -/
theorem bitRev8_pair_sum_fin :
    ∀ s : Fin 8, ∀ b : Fin (2 ^ s.val),
      bitRev8 (2 ^ s.val + b.val) + bitRev8 (2 * 2 ^ s.val - 1 - b.val) = 256 := by
  decide

theorem bitRev8_pair_sum (s b : Nat) (hs : s < 8) (hb : b < 2 ^ s) :
    bitRev8 (2 ^ s + b) + bitRev8 (2 * 2 ^ s - 1 - b) = 256 :=
  bitRev8_pair_sum_fin ⟨s, hs⟩ ⟨b, hb⟩

def zetaFwd (s b : Nat) : Int := powMod ZETA (bitRev8 (2 ^ s + b)) Q
def zetaInv (s b : Nat) : Int := powMod ZETA (bitRev8 (2 * 2 ^ s - 1 - b)) Q

theorem zetaFwd_mul_zetaInv (s b : Nat) (hs : s < 8) (hb : b < 2 ^ s) :
    (zetaFwd s b * zetaInv s b) % Q = (-1) % Q := by
  unfold zetaFwd zetaInv
  rw [powMod_mul, bitRev8_pair_sum s b hs hb, zeta_pow_256_powMod]
  decide

def ctButterfly (a b z : Int) : Int × Int :=
  ((a + z * b) % Q, (a - z * b) % Q)

def gsButterfly (a' b' zInv : Int) : Int × Int :=
  ((a' + b') % Q, (zInv * (b' - a')) % Q)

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

/-- One forward ML-DSA NTT layer for stage s ∈ {0..7} (len = 2^(7 - s) ∈ {128, 64, ..., 1}). -/
def nttLayer (s : Nat) (f : Fin 256 → Int) : Fin 256 → Int :=
  fun i =>
    if h : i.val % (2 * 2 ^ (7 - s)) < 2 ^ (7 - s) then
      (f i + zetaFwd s (i.val / (2 * 2 ^ (7 - s))) *
        f ⟨i.val + 2 ^ (7 - s), ntt_partner_hi_lt s i h⟩) % Q
    else
      (f ⟨i.val - 2 ^ (7 - s), ntt_partner_lo_lt s i⟩ -
        zetaFwd s (i.val / (2 * 2 ^ (7 - s))) * f i) % Q

/-- One inverse ML-DSA NTT layer for stage s ∈ {0..7} (len = 2^(7 - s) ∈ {128, 64, ..., 1}). -/
def inttLayer (s : Nat) (f : Fin 256 → Int) : Fin 256 → Int :=
  fun i =>
    if h : i.val % (2 * 2 ^ (7 - s)) < 2 ^ (7 - s) then
      (f i + f ⟨i.val + 2 ^ (7 - s), ntt_partner_hi_lt s i h⟩) % Q
    else
      (zetaInv s (i.val / (2 * 2 ^ (7 - s))) *
        (f i - f ⟨i.val - 2 ^ (7 - s), ntt_partner_lo_lt s i⟩)) % Q

theorem inttLayer_congr (s : Nat) (f g : Fin 256 → Int)
    (h : ∀ i, f i % Q = g i % Q) (i : Fin 256) :
    inttLayer s f i % Q = inttLayer s g i % Q := by
  unfold inttLayer
  split
  · rw [Int.emod_emod, Int.emod_emod, Int.add_emod, h, h, ← Int.add_emod]
  · rw [Int.emod_emod, Int.emod_emod, Int.mul_emod, Int.sub_emod, h, h, ← Int.sub_emod, ← Int.mul_emod]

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

theorem inttLayer_nttLayer (s : Nat) (hs : s < 8) (f : Fin 256 → Int) (i : Fin 256) :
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

/-- Full 8-layer ML-DSA Forward NTT (FIPS 204 Algorithm 41). -/
def ntt (f : Fin 256 → Int) : Fin 256 → Int :=
  nttLayer 7 (nttLayer 6 (nttLayer 5 (nttLayer 4 (nttLayer 3 (nttLayer 2 (nttLayer 1 (nttLayer 0 f)))))))

/-- Full 8-layer ML-DSA Inverse NTT before final 256^-1 scaling. -/
def inttUnscaled (f : Fin 256 → Int) : Fin 256 → Int :=
  inttLayer 0 (inttLayer 1 (inttLayer 2 (inttLayer 3 (inttLayer 4 (inttLayer 5 (inttLayer 6 (inttLayer 7 f)))))))

/-- Full ML-DSA Inverse NTT (FIPS 204 Algorithm 42), including final 256^-1 = 8347681 scaling. -/
def intt (f : Fin 256 → Int) : Fin 256 → Int :=
  fun i => (INV256 * inttUnscaled f i) % Q

private theorem peel_layer (s : Nat) (hs : s < 8) (c : Int) (f g : Fin 256 → Int)
    (hfg : ∀ i, g i % Q = (c * nttLayer s f i) % Q) (i : Fin 256) :
    inttLayer s g i % Q = ((2 * c) * f i) % Q := by
  rw [inttLayer_congr s g (fun j => c * nttLayer s f j) hfg i]
  rw [inttLayer_scale s c (nttLayer s f) i]
  rw [Int.mul_emod, inttLayer_nttLayer s hs f i, ← Int.mul_emod]
  have : c * (2 * f i) = (2 * c) * f i := by
    rw [← Int.mul_assoc, Int.mul_comm c 2]
  rw [this]

/-- Full 8-layer unscaled roundtrip: inttUnscaled (ntt f) i ≡ 256 * f i (mod 8380417). -/
theorem inttUnscaled_ntt (f : Fin 256 → Int) (i : Fin 256) :
    inttUnscaled (ntt f) i % Q = (256 * f i) % Q := by
  unfold inttUnscaled ntt
  have h7 : ∀ j, inttLayer 7 (nttLayer 7 (nttLayer 6 (nttLayer 5 (nttLayer 4 (nttLayer 3 (nttLayer 2 (nttLayer 1 (nttLayer 0 f)))))))) j % Q =
      (2 * nttLayer 6 (nttLayer 5 (nttLayer 4 (nttLayer 3 (nttLayer 2 (nttLayer 1 (nttLayer 0 f)))))) j) % Q :=
    fun j => inttLayer_nttLayer 7 (by decide) _ j
  have h6 := peel_layer 6 (by decide) 2 _ _ h7
  have h5 := peel_layer 5 (by decide) 4 _ _ h6
  have h4 := peel_layer 4 (by decide) 8 _ _ h5
  have h3 := peel_layer 3 (by decide) 16 _ _ h4
  have h2 := peel_layer 2 (by decide) 32 _ _ h3
  have h1 := peel_layer 1 (by decide) 64 _ _ h2
  exact peel_layer 0 (by decide) 128 _ _ h1 i

/-- FULL ML-DSA NTT/INTT ROUNDTRIP SOUNDNESS: INTT(NTT(f)) = f (mod 8380417) for ALL polynomials f! -/
theorem intt_ntt_roundtrip (f : Fin 256 → Int) (i : Fin 256) :
    intt (ntt f) i % Q = f i % Q := by
  unfold intt
  rw [Int.emod_emod, Int.mul_emod, inttUnscaled_ntt f i, ← Int.mul_emod]
  have hre : INV256 * (256 * f i) = (256 * INV256) * f i := by
    rw [← Int.mul_assoc, Int.mul_comm INV256 256]
  rw [hre, Int.mul_emod, inv256_correct, Int.one_mul, Int.emod_emod]

/-- A butterfly in an outer layer has the same endpoints in the strided
register schedule and the ordinary polynomial order, in either direction. -/
theorem nttOuterButterflyPartition (len group j r : Nat)
    (hlen : len = 16 ∨ len = 32 ∨ len = 64 ∨ len = 128)
    (hj : j < len / 16) (hr : r < 16) :
    let base := 2 * len * group + 16 * j + r
    let strided := 16 * (2 * (len / 16) * group + j) + r
    base = strided ∧ base + len = 16 * (2 * (len / 16) * group + j + len / 16) + r ∧
      base % 16 = r ∧ (base + len) % 16 = r := by
  rcases hlen with rfl | rfl | rfl | rfl <;> dsimp <;> omega

/-! ### 6. Rejection-Sampling Bounds (FIPS 204 Algs 14, 15, 29, 30, 31) -/

/-- FIPS 204 Algorithm 14 CoeffFromThreeBytes: 23-bit candidate from 3 bytes. -/
def coeffFromThreeBytes (b0 b1 b2 : Nat) : Option Nat :=
  if b0 + 256 * b1 + 65536 * (b2 % 128) < QNat
  then some (b0 + 256 * b1 + 65536 * (b2 % 128))
  else none

theorem coeffFromThreeBytes_raw_lt_2pow23 (b0 b1 b2 : Nat) (h0 : b0 < 256) (h1 : b1 < 256) :
    b0 + 256 * b1 + 65536 * (b2 % 128) < 8388608 := by
  omega

theorem coeffFromThreeBytes_lt_q (b0 b1 b2 c : Nat)
    (h : coeffFromThreeBytes b0 b1 b2 = some c) : c < QNat := by
  unfold coeffFromThreeBytes at h
  split at h <;> simp_all

/-- FIPS 204 Algorithm 15 CoeffFromHalfByte for eta = 2 (0..14 -> [-2, 2]). -/
def coeffFromHalfByteEta2 (t : Nat) : Option Int :=
  if t < 15 then some (2 - ((t % 5 : Nat) : Int)) else none

/-- Constant-time division shortcut used in Dilithium for t < 15: t % 5 = t - 5 * ((t * 205) / 1024). -/
theorem mod5_fast_eq (t : Nat) (ht : t < 15) :
    t % 5 = t - 5 * ((t * 205) / 1024) := by
  omega

theorem coeffFromHalfByteEta2_bounds (t : Nat) (c : Int)
    (h : coeffFromHalfByteEta2 t = some c) : -2 ≤ c ∧ c ≤ 2 := by
  unfold coeffFromHalfByteEta2 at h
  split at h
  · simp only [Option.some.injEq] at h
    omega
  · contradiction

/-- FIPS 204 Algorithm 15 CoeffFromHalfByte for eta = 4 (0..8 -> [-4, 4]). -/
def coeffFromHalfByteEta4 (t : Nat) : Option Int :=
  if t < 9 then some (4 - (t : Int)) else none

theorem coeffFromHalfByteEta4_bounds (t : Nat) (c : Int)
    (h : coeffFromHalfByteEta4 t = some c) : -4 ≤ c ∧ c ≤ 4 := by
  unfold coeffFromHalfByteEta4 at h
  split at h
  · simp only [Option.some.injEq] at h
    omega
  · contradiction

/-- FIPS 204 Algorithm 29 SampleInBall step:
    given polynomial c, target index i, source index j <= i, and sign bit s,
    sets c'[i] = c[j], c'[j] = (if s then -1 else 1). -/
def sampleInBallStep (c : Fin 256 → Int) (i j : Fin 256) (s : Bool) : Fin 256 → Int :=
  fun k =>
    if k = j then (if s then -1 else 1)
    else if k = i then c j
    else c k

/-- Count of non-zero coefficients in indices 0..n-1. -/
def hammingWeightAux (c : Fin 256 → Int) : (n : Nat) → n ≤ 256 → Nat
  | 0, _ => 0
  | n + 1, hn =>
    hammingWeightAux c n (by omega) + (if c ⟨n, by omega⟩ = 0 then 0 else 1)

def hammingWeight (c : Fin 256 → Int) : Nat := hammingWeightAux c 256 (Nat.le_refl 256)

/-- Predicate: all coefficients lie in {-1, 0, 1}. -/
def IsTernary (c : Fin 256 → Int) : Prop :=
  ∀ k : Fin 256, c k = -1 ∨ c k = 0 ∨ c k = 1

theorem hammingWeightAux_eq_of_eq (c1 c2 : Fin 256 → Int) (n : Nat) (hn : n ≤ 256)
    (heq : ∀ k : Fin 256, k.val < n → c1 k = c2 k) :
    hammingWeightAux c1 n hn = hammingWeightAux c2 n hn := by
  induction n with
  | zero => rfl
  | succ m ih =>
    simp only [hammingWeightAux]
    rw [ih (by omega) (fun k hk => heq k (by omega))]
    rw [heq ⟨m, by omega⟩ (Nat.lt_succ_self m)]

theorem hammingWeightAux_zero (n : Nat) (hn : n ≤ 256) :
    hammingWeightAux (fun _ => 0) n hn = 0 := by
  induction n with
  | zero => rfl
  | succ m ih => simp [hammingWeightAux, ih (by omega)]

/-- Updating a single coordinate changes Hamming weight by exact delta. -/
private theorem hammingWeightAux_update (c : Fin 256 → Int) (p : Fin 256) (v : Int)
    (n : Nat) (hn : n ≤ 256) :
    hammingWeightAux (fun k => if k = p then v else c k) n hn +
      (if p.val < n then (if c p = 0 then 0 else 1) else 0) =
    hammingWeightAux c n hn +
      (if p.val < n then (if v = 0 then 0 else 1) else 0) := by
  induction n with
  | zero => simp [hammingWeightAux]
  | succ m ih =>
    simp only [hammingWeightAux]
    have ihm := ih (by omega)
    by_cases hpm : p.val = m
    · have hp_eq : (⟨m, by omega⟩ : Fin 256) = p := Fin.ext hpm.symm
      have h1 : p.val < m + 1 := by omega
      have h2 : ¬ (p.val < m) := by omega
      simp only [hp_eq, ↓reduceIte, h1, h2] at ihm ⊢
      omega
    · have hp_ne : (⟨m, by omega⟩ : Fin 256) ≠ p := fun h => hpm (congrArg Fin.val h).symm
      by_cases hlt : p.val < m
      · have hlt' : p.val < m + 1 := by omega
        simp only [hp_ne, ↓reduceIte, hlt, hlt'] at ihm ⊢
        omega
      · have hlt' : ¬ (p.val < m + 1) := by omega
        simp only [hp_ne, ↓reduceIte, hlt, hlt'] at ihm ⊢
        omega

/-- One SampleInBall step preserves ternarity. -/
theorem sampleInBallStep_ternary (c : Fin 256 → Int) (hc : IsTernary c)
    (i j : Fin 256) (s : Bool) :
    IsTernary (sampleInBallStep c i j s) := by
  intro k
  unfold sampleInBallStep
  split
  · cases s <;> simp
  · split
    · exact hc j
    · exact hc k

/-- One SampleInBall step increases Hamming weight by at most 1. -/
theorem sampleInBallStep_weight_le (c : Fin 256 → Int) (i j : Fin 256) (s : Bool) :
    hammingWeight (sampleInBallStep c i j s) ≤ hammingWeight c + 1 := by
  unfold hammingWeight
  by_cases hij : j = i
  · subst hij
    have hfun : sampleInBallStep c j j s = fun k => if k = j then (if s then -1 else 1) else c k := by
      funext k; unfold sampleInBallStep; split <;> simp_all
    rw [hfun]
    have hu := hammingWeightAux_update c j (if s then -1 else 1) 256 (Nat.le_refl 256)
    have hlt : j.val < 256 := j.isLt
    simp only [hlt, ↓reduceIte] at hu
    have hnz : (if (if s then (-1 : Int) else 1) = 0 then 0 else 1) = 1 := by
      cases s <;> decide
    rw [hnz] at hu
    omega
  · let c1 : Fin 256 → Int := fun k => if k = i then c j else c k
    have hfun : sampleInBallStep c i j s = fun k => if k = j then (if s then -1 else 1) else c1 k := by
      funext k; unfold sampleInBallStep; simp only [c1]
    rw [hfun]
    have hu1 : hammingWeightAux c1 256 (Nat.le_refl 256) +
        (if i.val < 256 then (if c i = 0 then 0 else 1) else 0) =
      hammingWeightAux c 256 (Nat.le_refl 256) +
        (if i.val < 256 then (if c j = 0 then 0 else 1) else 0) :=
      hammingWeightAux_update c i (c j) 256 (Nat.le_refl 256)
    have hu2 := hammingWeightAux_update c1 j (if s then -1 else 1) 256 (Nat.le_refl 256)
    have hci : c1 j = c j := by simp only [c1, hij, ↓reduceIte]
    rw [hci] at hu2
    simp only [i.isLt, j.isLt, ↓reduceIte] at hu1 hu2
    have hnz : (if (if s then (-1 : Int) else 1) = 0 then 0 else 1) = 1 := by
      cases s <;> decide
    rw [hnz] at hu2
    omega

/-- Full SampleInBall loop running `steps` iterations from a sequence of (i, j, s). -/
def sampleInBallLoop (c : Fin 256 → Int) : List (Fin 256 × Fin 256 × Bool) → (Fin 256 → Int)
  | [] => c
  | (i, j, s) :: rest => sampleInBallLoop (sampleInBallStep c i j s) rest

theorem sampleInBallLoop_sound (c : Fin 256 → Int) (steps : List (Fin 256 × Fin 256 × Bool))
    (hc : IsTernary c) :
    IsTernary (sampleInBallLoop c steps) ∧
    hammingWeight (sampleInBallLoop c steps) ≤ hammingWeight c + steps.length := by
  induction steps generalizing c with
  | nil => simp [sampleInBallLoop, hc]
  | cons hd tl ih =>
    rcases hd with ⟨i, j, s⟩
    simp only [sampleInBallLoop, List.length_cons]
    have hstep_t := sampleInBallStep_ternary c hc i j s
    have hstep_w := sampleInBallStep_weight_le c i j s
    have ⟨htl_t, htl_w⟩ := ih (sampleInBallStep c i j s) hstep_t
    exact ⟨htl_t, by omega⟩

/-- Full SampleInBall soundness from zero polynomial for any τ-step schedule
    (ML-DSA-44: τ=39, ML-DSA-65: τ=49, ML-DSA-87: τ=60):
    output coefficients are in {-1, 0, 1} and Hamming weight <= τ! -/
theorem sampleInBall_sound (τ : Nat) (steps : List (Fin 256 × Fin 256 × Bool))
    (hlen : steps.length = τ) :
    let c := sampleInBallLoop (fun _ => 0) steps
    IsTernary c ∧ hammingWeight c ≤ τ := by
  have h0 : IsTernary (fun _ => 0) := fun _ => Or.inr (Or.inl rfl)
  have ⟨ht, hw⟩ := sampleInBallLoop_sound (fun _ => 0) steps h0
  have hw0 : hammingWeight (fun _ => 0) = 0 := hammingWeightAux_zero 256 (Nat.le_refl 256)
  rw [hw0, hlen, Nat.zero_add] at hw
  exact ⟨ht, hw⟩

end PqProofs.MlDsaArith
