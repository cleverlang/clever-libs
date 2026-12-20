/-
  PqProofs/MlDsaRounding.lean

  Formal verification of ML-DSA (FIPS 204 Section 8.4, Algorithms 35-40) rounding & hints:
  1. Power2Round: r = r1 * 2^13 + r0, -4096 < r0 <= 4096, 0 <= r1 < 1024, equivalence to fast shift form
  2. Decompose for BOTH gamma2 = 95232 (ML-DSA-44, m = 44) and gamma2 = 261888 (ML-DSA-65/87, m = 16):
     - recomposition: r ≡ r1 * (2 * gamma2) + r0 (mod q)
     - range bounds: pre-wrap -gamma2 < r0_raw <= gamma2, post-wrap -gamma2 <= r0 <= gamma2
       (and strictly -gamma2 < r0 <= gamma2 whenever r != q - gamma2 or r1 != 0), 0 <= r1 < m
     - wrap-around edge case: r - r0_raw = q - 1 -> (0, r0_raw - 1)
     - uniqueness theorem characterizing Decompose(r)
  3. HighBits & LowBits range and recomposition laws
  4. MakeHint & UseHint soundness for BOTH gamma2 = 95232 and gamma2 = 261888:
     - UseHint(MakeHint(z, r), r) = HighBits((r + z) mod q) for |z| <= gamma2, 0 <= r < q
     - MakeHint(z, r) = false when |z| + |LowBits(r)| < gamma2
-/

namespace PqProofs.MlDsaRounding

/-- ML-DSA prime modulus q = 2^23 - 2^13 + 1 = 8380417. -/
def Q : Int := 8380417

/-- Parameter gamma2 for ML-DSA-44: (q - 1) / 88 = 95232 (m = 44). -/
def GAMMA2_44 : Int := 95232
def M_44 : Int := 44

/-- Parameter gamma2 for ML-DSA-65 and ML-DSA-87: (q - 1) / 32 = 261888 (m = 16). -/
def GAMMA2_65_87 : Int := 261888
def M_65_87 : Int := 16

theorem gamma2_44_eq : 2 * GAMMA2_44 * M_44 = Q - 1 := by decide
theorem gamma2_65_87_eq : 2 * GAMMA2_65_87 * M_65_87 = Q - 1 := by decide

/-- Centered reduction modulo an even positive integer a:
    returns the unique r0 in (-a/2, a/2] congruent to r (mod a). -/
def modpm (r a : Int) : Int :=
  if r % a > a / 2 then r % a - a else r % a

theorem modpm_spec (r γ : Int) (hγ : 0 < γ) :
    -γ < modpm r (2 * γ) ∧ modpm r (2 * γ) ≤ γ ∧
    (r - modpm r (2 * γ)) % (2 * γ) = 0 := by
  unfold modpm
  have hhalf : (2 * γ) / 2 = γ := by omega
  have hmod_lo : 0 ≤ r % (2 * γ) := Int.emod_nonneg r (by omega)
  have hmod_hi : r % (2 * γ) < 2 * γ := Int.emod_lt_of_pos r (by omega)
  have hdiv : 2 * γ * (r / (2 * γ)) + r % (2 * γ) = r := Int.mul_ediv_add_emod r (2 * γ)
  rw [hhalf]
  split
  · refine ⟨by omega, by omega, ?_⟩
    have hsub : r - (r % (2 * γ) - 2 * γ) = (r / (2 * γ) + 1) * (2 * γ) := by
      rw [Int.add_mul, Int.one_mul, Int.mul_comm (r / (2 * γ)) (2 * γ)]; omega
    rw [hsub]; exact Int.mul_emod_left _ _
  · refine ⟨by omega, by omega, ?_⟩
    have hsub : r - r % (2 * γ) = (r / (2 * γ)) * (2 * γ) := by
      rw [Int.mul_comm (r / (2 * γ)) (2 * γ)]; omega
    rw [hsub]; exact Int.mul_emod_left _ _

theorem modpm_eq_of_bounds (r γ k r0 : Int) (hγ : 0 < γ)
    (heq : r = k * (2 * γ) + r0) (hlo : -γ < r0) (hhi : r0 ≤ γ) :
    modpm r (2 * γ) = r0 := by
  unfold modpm
  have hhalf : (2 * γ) / 2 = γ := by omega
  rw [hhalf]
  by_cases h0 : 0 ≤ r0
  · have hmod : r % (2 * γ) = r0 := by
      rw [heq, Int.mul_add_emod_self_right, Int.emod_eq_of_lt h0 (by omega)]
    rw [hmod]; split <;> omega
  · have hrew : r = (k - 1) * (2 * γ) + (r0 + 2 * γ) := by
      rw [Int.sub_mul, Int.one_mul]; omega
    have hmod : r % (2 * γ) = r0 + 2 * γ := by
      rw [hrew, Int.mul_add_emod_self_right, Int.emod_eq_of_lt (by omega) (by omega)]
    rw [hmod]; split <;> omega

/-! ### 1. Power2Round (FIPS 204 Algorithm 35) -/

/-- FIPS 204 Algorithm 35: Power2Round(r) = ((r - r0) / 2^13, r mod± 2^13). -/
def power2Round (r : Int) : Int × Int :=
  ((r - modpm r 8192) / 8192, modpm r 8192)

/-- Equivalent fast bit-shift implementation: r1 = (r + 2^12 - 1) >> 13, r0 = r - r1 * 2^13. -/
def power2RoundFast (r : Int) : Int × Int :=
  ((r + 4095) / 8192, r - ((r + 4095) / 8192) * 8192)

theorem power2Round_eq_fast (r : Int) : power2Round r = power2RoundFast r := by
  unfold power2Round power2RoundFast modpm
  split <;> ext <;> omega

theorem power2Round_recompose (r : Int) :
    (power2Round r).1 * 8192 + (power2Round r).2 = r := by
  rw [power2Round_eq_fast]; unfold power2RoundFast; dsimp only; omega

theorem power2Round_r0_bounds (r : Int) :
    -4096 < (power2Round r).2 ∧ (power2Round r).2 ≤ 4096 := by
  rw [power2Round_eq_fast]; unfold power2RoundFast; dsimp only; omega

theorem power2Round_r1_bounds (r : Int) (h0 : 0 ≤ r) (hq : r < Q) :
    0 ≤ (power2Round r).1 ∧ (power2Round r).1 < 1024 := by
  rw [power2Round_eq_fast]; unfold power2RoundFast Q at *; dsimp only; omega

theorem power2Round_spec (r : Int) (h0 : 0 ≤ r) (hq : r < Q) :
    let (r1, r0) := power2Round r
    r = r1 * 8192 + r0 ∧ (-4096 < r0 ∧ r0 ≤ 4096) ∧ (0 ≤ r1 ∧ r1 < 1024) :=
  ⟨(power2Round_recompose r).symm, power2Round_r0_bounds r, power2Round_r1_bounds r h0 hq⟩

/-! ### 2. Decompose, HighBits, LowBits (FIPS 204 Algorithms 36-38) -/

/-- FIPS 204 Algorithm 36: Decompose(r) for parameter gamma2. -/
def decompose (γ2 r : Int) : Int × Int :=
  if r - modpm r (2 * γ2) = Q - 1 then (0, modpm r (2 * γ2) - 1)
  else ((r - modpm r (2 * γ2)) / (2 * γ2), modpm r (2 * γ2))

/-- FIPS 204 Algorithm 37: HighBits(r) = (Decompose(r)).1. -/
def highBits (γ2 r : Int) : Int := (decompose γ2 r).1

/-- FIPS 204 Algorithm 38: LowBits(r) = (Decompose(r)).2. -/
def lowBits (γ2 r : Int) : Int := (decompose γ2 r).2

/-- Wrap-around edge case theorem: when r - modpm r (2*γ2) = q - 1, Decompose returns (0, r0 - 1). -/
theorem decompose_wrap_around (γ2 r : Int) (h : r - modpm r (2 * γ2) = Q - 1) :
    decompose γ2 r = (0, modpm r (2 * γ2) - 1) := by
  unfold decompose; simp [h]

/-- Exact pre-wrap centered range of r0_raw = modpm r (2 * γ2): -γ2 < r0_raw <= γ2. -/
theorem decompose_raw_r0_bounds (γ2 r : Int) (hγ : 0 < γ2) :
    -γ2 < modpm r (2 * γ2) ∧ modpm r (2 * γ2) ≤ γ2 :=
  let ⟨h1, h2, _⟩ := modpm_spec r γ2 hγ; ⟨h1, h2⟩

/-- Parametric Decompose specification for any valid (γ2, m) with 2 * γ2 * m = Q - 1. -/
theorem decompose_spec_gen (γ2 m r : Int)
    (hγ : 0 < γ2) (hm : 2 ≤ m) (hQm : 2 * γ2 * m = Q - 1)
    (hr0 : 0 ≤ r) (hrq : r < Q) :
    let (r1, r0) := decompose γ2 r
    (r1 * (2 * γ2) + r0) % Q = r ∧
    (0 ≤ r1 ∧ r1 < m) ∧
    (-γ2 ≤ r0 ∧ r0 ≤ γ2) ∧
    (r1 ≠ 0 → -γ2 < r0 ∧ r0 ≤ γ2) ∧
    (r ≠ Q - γ2 → -γ2 < r0 ∧ r0 ≤ γ2) := by
  have ⟨hr0_lo, hr0_hi, hdiv0⟩ := modpm_spec r γ2 hγ
  unfold decompose
  dsimp only
  let r0 := modpm r (2 * γ2)
  change ((if r - r0 = Q - 1 then (0, r0 - 1) else ((r - r0) / (2 * γ2), r0)).1 * (2 * γ2) +
          (if r - r0 = Q - 1 then (0, r0 - 1) else ((r - r0) / (2 * γ2), r0)).2) % Q = r ∧ _
  split
  · rename_i hwrap
    dsimp only
    refine ⟨?_, ?_, ?_, ?_, ?_⟩
    · have heq : 0 * (2 * γ2) + (r0 - 1) = r - Q := by omega
      rw [heq]
      have h1 : (r - Q) % Q = r % Q := by
        have : r - Q = r + (-1) * Q := by omega
        rw [this, Int.add_mul_emod_self_right]
      rw [h1, Int.emod_eq_of_lt hr0 hrq]
    · exact ⟨Int.le_refl 0, by omega⟩
    · exact ⟨by omega, by omega⟩
    · intro hne; exact absurd rfl hne
    · intro hne
      have : r0 ≠ -γ2 + 1 := by omega
      omega
  · rename_i hnowrap
    dsimp only
    let r1 := (r - r0) / (2 * γ2)
    have hmul : r1 * (2 * γ2) = r - r0 := by
      have hd := Int.mul_ediv_add_emod (r - r0) (2 * γ2)
      rw [hdiv0, Int.add_zero, Int.mul_comm] at hd
      exact hd
    have hr1_nonneg : 0 ≤ r1 := by
      by_cases h : 0 ≤ r1
      · exact h
      · have hle : r1 ≤ -1 := by omega
        have h1 : r1 * (2 * γ2) ≤ (-1) * (2 * γ2) :=
          Int.mul_le_mul_of_nonneg_right hle (by omega)
        omega
    have hr1_lt_m : r1 < m := by
      by_cases h : r1 < m
      · exact h
      · by_cases heqm : r1 = m
        · have : r - r0 = Q - 1 := by
            rw [← hmul, heqm, Int.mul_comm m (2 * γ2), hQm]
          exact absurd this hnowrap
        · have hge : m + 1 ≤ r1 := by omega
          have h1 : (m + 1) * (2 * γ2) ≤ r1 * (2 * γ2) :=
            Int.mul_le_mul_of_nonneg_right hge (by omega)
          rw [Int.add_mul, Int.one_mul, Int.mul_comm m (2 * γ2)] at h1
          omega
    refine ⟨?_, ⟨hr1_nonneg, hr1_lt_m⟩, ⟨by omega, hr0_hi⟩, fun _ => ⟨hr0_lo, hr0_hi⟩,
            fun _ => ⟨hr0_lo, hr0_hi⟩⟩
    have : r1 * (2 * γ2) + r0 = r := by omega
    rw [this, Int.emod_eq_of_lt hr0 hrq]

/-- Uniqueness theorem characterizing Decompose(r):
    if (r1, r0) satisfies recomposition mod Q and canonical bounds, then Decompose(r) = (r1, r0). -/
theorem decompose_unique (γ2 m r r1 r0 : Int)
    (hγ : 0 < γ2) (hm : 2 ≤ m) (hQm : 2 * γ2 * m = Q - 1)
    (hr_lo : 0 ≤ r) (_hr_hi : r < Q)
    (hr1_lo : 0 ≤ r1) (hr1_hi : r1 < m)
    (hrecomp : (r1 * (2 * γ2) + r0) % Q = r)
    (hr0_range : (r1 = 0 ∧ -γ2 ≤ r0 ∧ r0 ≤ γ2) ∨ (0 < r1 ∧ -γ2 < r0 ∧ r0 ≤ γ2)) :
    decompose γ2 r = (r1, r0) := by
  have h4γ : 4 * γ2 ≤ Q - 1 := by
    have h1 := Int.mul_le_mul_of_nonneg_left hm (by omega : (0 : Int) ≤ 2 * γ2)
    omega
  unfold decompose
  rcases hr0_range with ⟨rfl, hlo, hhi⟩ | ⟨hr1_pos, hlo, hhi⟩
  · -- r1 = 0
    simp only [Int.zero_mul, Int.zero_add] at hrecomp
    by_cases hneg : r0 < 0
    · -- Wrap-around region: r = Q + r0
      have hr_eq : r = Q + r0 := by
        have hmod : r0 % Q = Q + r0 := by
          have heq0 : r0 = (-1) * Q + (Q + r0) := by omega
          calc r0 % Q = ((-1) * Q + (Q + r0)) % Q := by rw [← heq0]
            _ = (Q + r0) % Q := Int.mul_add_emod_self_right (-1) Q (Q + r0)
            _ = Q + r0 := Int.emod_eq_of_lt (by omega) (by omega)
        omega
      have hmodpm : modpm r (2 * γ2) = r0 + 1 := by
        apply modpm_eq_of_bounds r γ2 m (r0 + 1) hγ
        · rw [hr_eq, Int.mul_comm m (2 * γ2)]; omega
        · omega
        · omega
      rw [hmodpm]
      have hwrap : r - (r0 + 1) = Q - 1 := by omega
      simp [hwrap]
    · -- Non-negative r0 ∈ [0, γ2]
      have hr_eq : r = r0 := by
        rw [Int.emod_eq_of_lt (by omega) (by omega)] at hrecomp
        exact hrecomp.symm
      have hmodpm : modpm r (2 * γ2) = r0 :=
        modpm_eq_of_bounds r γ2 0 r0 hγ (by omega) (by omega) hhi
      rw [hmodpm]
      have hnowrap : r - r0 ≠ Q - 1 := by unfold Q at *; omega
      rw [ite_eq_right hnowrap]
      ext
      · rw [hr_eq]; simp
      · rfl
  · -- 0 < r1 < m, -γ2 < r0 <= γ2
    have hval_lo : 0 ≤ r1 * (2 * γ2) + r0 := by
      have h1 : 1 * (2 * γ2) ≤ r1 * (2 * γ2) :=
        Int.mul_le_mul_of_nonneg_right (by omega) (by omega)
      omega
    have hval_hi : r1 * (2 * γ2) + r0 < Q := by
      have h1 : r1 * (2 * γ2) ≤ (m - 1) * (2 * γ2) :=
        Int.mul_le_mul_of_nonneg_right (by omega) (by omega)
      rw [Int.sub_mul, Int.one_mul, Int.mul_comm m (2 * γ2)] at h1
      omega
    have hr_eq : r = r1 * (2 * γ2) + r0 := by
      rw [Int.emod_eq_of_lt hval_lo hval_hi] at hrecomp
      exact hrecomp.symm
    have hmodpm : modpm r (2 * γ2) = r0 :=
      modpm_eq_of_bounds r γ2 r1 r0 hγ hr_eq hlo hhi
    rw [hmodpm]
    have hsub : r - r0 = r1 * (2 * γ2) := by omega
    have hnowrap : r - r0 ≠ Q - 1 := by
      have h1 : r1 * (2 * γ2) ≤ (m - 1) * (2 * γ2) :=
        Int.mul_le_mul_of_nonneg_right (by omega) (by omega)
      rw [Int.sub_mul, Int.one_mul, Int.mul_comm m (2 * γ2)] at h1
      omega
    rw [ite_eq_right hnowrap, hsub, Int.mul_ediv_cancel _ (by omega)]

/-- ML-DSA-44 (gamma2 = 95232, m = 44) Decompose specification. -/
theorem decompose_spec_44 (r : Int) (hr0 : 0 ≤ r) (hrq : r < Q) :
    let (r1, r0) := decompose GAMMA2_44 r
    (r1 * (2 * GAMMA2_44) + r0) % Q = r ∧
    (0 ≤ r1 ∧ r1 < M_44) ∧
    (-GAMMA2_44 ≤ r0 ∧ r0 ≤ GAMMA2_44) ∧
    (r1 ≠ 0 → -GAMMA2_44 < r0 ∧ r0 ≤ GAMMA2_44) ∧
    (r ≠ Q - GAMMA2_44 → -GAMMA2_44 < r0 ∧ r0 ≤ GAMMA2_44) :=
  decompose_spec_gen GAMMA2_44 M_44 r (by decide) (by decide) gamma2_44_eq hr0 hrq

/-- ML-DSA-65/87 (gamma2 = 261888, m = 16) Decompose specification. -/
theorem decompose_spec_65_87 (r : Int) (hr0 : 0 ≤ r) (hrq : r < Q) :
    let (r1, r0) := decompose GAMMA2_65_87 r
    (r1 * (2 * GAMMA2_65_87) + r0) % Q = r ∧
    (0 ≤ r1 ∧ r1 < M_65_87) ∧
    (-GAMMA2_65_87 ≤ r0 ∧ r0 ≤ GAMMA2_65_87) ∧
    (r1 ≠ 0 → -GAMMA2_65_87 < r0 ∧ r0 ≤ GAMMA2_65_87) ∧
    (r ≠ Q - GAMMA2_65_87 → -GAMMA2_65_87 < r0 ∧ r0 ≤ GAMMA2_65_87) :=
  decompose_spec_gen GAMMA2_65_87 M_65_87 r (by decide) (by decide) gamma2_65_87_eq hr0 hrq

theorem highBits_lowBits_recompose_44 (r : Int) (hr0 : 0 ≤ r) (hrq : r < Q) :
    (highBits GAMMA2_44 r * (2 * GAMMA2_44) + lowBits GAMMA2_44 r) % Q = r :=
  (decompose_spec_44 r hr0 hrq).1

theorem highBits_lowBits_recompose_65_87 (r : Int) (hr0 : 0 ≤ r) (hrq : r < Q) :
    (highBits GAMMA2_65_87 r * (2 * GAMMA2_65_87) + lowBits GAMMA2_65_87 r) % Q = r :=
  (decompose_spec_65_87 r hr0 hrq).1

/-! ### 3. MakeHint & UseHint Soundness (FIPS 204 Algorithms 39 & 40) -/

/-- FIPS 204 Algorithm 39: MakeHint(z, r) returns true iff HighBits(r mod q) != HighBits((r + z) mod q). -/
def makeHint (γ2 z r : Int) : Bool :=
  highBits γ2 (r % Q) != highBits γ2 ((r + z) % Q)

/-- FIPS 204 Algorithm 40: UseHint(h, r) adjusts HighBits(r) by ±1 (mod m) according to sign of LowBits(r). -/
def useHint (γ2 m : Int) (h : Bool) (r : Int) : Int :=
  if h then
    if (decompose γ2 (r % Q)).2 > 0 then ((decompose γ2 (r % Q)).1 + 1) % m
    else ((decompose γ2 (r % Q)).1 - 1) % m
  else (decompose γ2 (r % Q)).1

private theorem mod_q_add_cancel (a b : Int) (h : a % Q = b % Q) (z : Int) :
    (a + z) % Q = (b + z) % Q := by
  rw [Int.add_emod, h, ← Int.add_emod]

/-- Parametric soundness of MakeHint / UseHint for any valid (γ2, m) with 2 * γ2 * m = Q - 1:
    for all |z| <= γ2 and 0 <= r < Q, UseHint(MakeHint(z, r), r) = HighBits((r + z) mod Q). -/
theorem useHint_makeHint_gen (γ2 m z r : Int)
    (hγ : 0 < γ2) (hm : 2 ≤ m) (hQm : 2 * γ2 * m = Q - 1)
    (hz_lo : -γ2 ≤ z) (hz_hi : z ≤ γ2)
    (hr_lo : 0 ≤ r) (hr_hi : r < Q) :
    useHint γ2 m (makeHint γ2 z r) r = highBits γ2 ((r + z) % Q) := by
  have hr_mod : r % Q = r := Int.emod_eq_of_lt hr_lo hr_hi
  have hspec := decompose_spec_gen γ2 m r hγ hm hQm hr_lo hr_hi
  dsimp only at hspec
  obtain ⟨hrecomp, ⟨hr1_lo, hr1_hi⟩, ⟨hr0_lo, hr0_hi⟩, hr0_nz, _⟩ := hspec
  let r1 := (decompose γ2 r).1
  let r0 := (decompose γ2 r).2
  have hsum_mod : (r + z) % Q = (r1 * (2 * γ2) + (r0 + z)) % Q := by
    have h1 : (r1 * (2 * γ2) + r0 + z) % Q = (r + z) % Q := by
      apply mod_q_add_cancel
      rw [hrecomp, hr_mod]
    have h2 : r1 * (2 * γ2) + r0 + z = r1 * (2 * γ2) + (r0 + z) := by omega
    rw [← h2]; exact h1.symm
  have hrz_lo : 0 ≤ (r + z) % Q := Int.emod_nonneg _ (by unfold Q; omega)
  have hrz_hi : (r + z) % Q < Q := Int.emod_lt_of_pos _ (by unfold Q; omega)
  unfold useHint makeHint
  rw [hr_mod]
  change (if (r1 != highBits γ2 ((r + z) % Q)) = true then
    if r0 > 0 then (r1 + 1) % m else (r1 - 1) % m else r1) = highBits γ2 ((r + z) % Q)
  by_cases hsame : r1 = highBits γ2 ((r + z) % Q)
  · simp [hsame]
  · have hne_bool : (r1 != highBits γ2 ((r + z) % Q)) = true := by
      simp [bne_iff_ne, hsame]
    rw [hne_bool, ite_eq_left rfl]
    by_cases hgt : r0 + z > γ2
    · have hr0_pos : r0 > 0 := by omega
      rw [ite_eq_left hr0_pos]
      by_cases htop : r1 + 1 < m
      · have hmod_m : (r1 + 1) % m = r1 + 1 := Int.emod_eq_of_lt (by omega) htop
        rw [hmod_m]
        have hdec : decompose γ2 ((r + z) % Q) = (r1 + 1, r0 + z - 2 * γ2) := by
          apply decompose_unique γ2 m ((r + z) % Q) (r1 + 1) (r0 + z - 2 * γ2)
            hγ hm hQm hrz_lo hrz_hi (by omega) htop
          · rw [hsum_mod]
            have : (r1 + 1) * (2 * γ2) + (r0 + z - 2 * γ2) = r1 * (2 * γ2) + (r0 + z) := by
              rw [Int.add_mul, Int.one_mul]; omega
            rw [this]
          · exact Or.inr ⟨by omega, by omega, by omega⟩
        unfold highBits; rw [hdec]
      · have hr1_eq : r1 = m - 1 := by omega
        have hmod_m : (r1 + 1) % m = 0 := by rw [hr1_eq]; simp
        rw [hmod_m]
        have hdec : decompose γ2 ((r + z) % Q) = (0, r0 + z - 2 * γ2 - 1) := by
          apply decompose_unique γ2 m ((r + z) % Q) 0 (r0 + z - 2 * γ2 - 1)
            hγ hm hQm hrz_lo hrz_hi (Int.le_refl 0) (by omega)
          · rw [hsum_mod, hr1_eq]
            have heq : (m - 1) * (2 * γ2) + (r0 + z) = Q + (r0 + z - 2 * γ2 - 1) := by
              rw [Int.sub_mul, Int.one_mul, Int.mul_comm m (2 * γ2)]; omega
            rw [heq, Int.zero_mul, Int.zero_add]
            have : Q + (r0 + z - 2 * γ2 - 1) = (r0 + z - 2 * γ2 - 1) + 1 * Q := by omega
            rw [this, Int.add_mul_emod_self_right]
          · exact Or.inl ⟨rfl, by omega, by omega⟩
        unfold highBits; rw [hdec]
    · by_cases hlt : r0 + z ≤ -γ2
      · by_cases hstay0 : r1 = 0 ∧ r0 + z = -γ2
        · exfalso
          have hdec : decompose γ2 ((r + z) % Q) = (0, -γ2) := by
            apply decompose_unique γ2 m ((r + z) % Q) 0 (-γ2)
              hγ hm hQm hrz_lo hrz_hi (Int.le_refl 0) (by omega)
            · rw [hsum_mod, hstay0.1, hstay0.2]
            · exact Or.inl ⟨rfl, Int.le_refl _, by omega⟩
          have : highBits γ2 ((r + z) % Q) = 0 := by unfold highBits; rw [hdec]
          omega
        · have hr0_le0 : ¬ (r0 > 0) := by omega
          rw [ite_eq_right hr0_le0]
          by_cases hbot : 0 < r1
          · have hmod_m : (r1 - 1) % m = r1 - 1 := Int.emod_eq_of_lt (by omega) (by omega)
            rw [hmod_m]
            have hr0_strict := (hr0_nz (by omega)).1
            have hdec : decompose γ2 ((r + z) % Q) = (r1 - 1, r0 + z + 2 * γ2) := by
              apply decompose_unique γ2 m ((r + z) % Q) (r1 - 1) (r0 + z + 2 * γ2)
                hγ hm hQm hrz_lo hrz_hi (by omega) (by omega)
              · rw [hsum_mod]
                have : (r1 - 1) * (2 * γ2) + (r0 + z + 2 * γ2) = r1 * (2 * γ2) + (r0 + z) := by
                  rw [Int.sub_mul, Int.one_mul]; omega
                rw [this]
              · by_cases h1 : r1 - 1 = 0
                · exact Or.inl ⟨h1, by omega, by omega⟩
                · exact Or.inr ⟨by omega, by omega, by omega⟩
            unfold highBits; rw [hdec]
          · have hr1_eq : r1 = 0 := by omega
            have hmod_m : (r1 - 1) % m = m - 1 := by
              rw [hr1_eq]
              have : (0 - 1 : Int) = (-1) * m + (m - 1) := by omega
              rw [this, Int.mul_add_emod_self_right, Int.emod_eq_of_lt (by omega) (by omega)]
            rw [hmod_m]
            have hdec : decompose γ2 ((r + z) % Q) = (m - 1, r0 + z + 2 * γ2 + 1) := by
              apply decompose_unique γ2 m ((r + z) % Q) (m - 1) (r0 + z + 2 * γ2 + 1)
                hγ hm hQm hrz_lo hrz_hi (by omega) (by omega)
              · rw [hsum_mod, hr1_eq, Int.zero_mul, Int.zero_add]
                have heq : (m - 1) * (2 * γ2) + (r0 + z + 2 * γ2 + 1) = (r0 + z) + 1 * Q := by
                  rw [Int.sub_mul, Int.one_mul, Int.mul_comm m (2 * γ2)]; omega
                rw [heq, Int.add_mul_emod_self_right]
              · exact Or.inr ⟨by omega, by omega, by omega⟩
            unfold highBits; rw [hdec]
      · exfalso
        have hdec : decompose γ2 ((r + z) % Q) = (r1, r0 + z) := by
          apply decompose_unique γ2 m ((r + z) % Q) r1 (r0 + z)
            hγ hm hQm hrz_lo hrz_hi hr1_lo hr1_hi hsum_mod.symm
          · by_cases h0 : r1 = 0
            · exact Or.inl ⟨h0, by omega, by omega⟩
            · exact Or.inr ⟨by omega, by omega, by omega⟩
        have : highBits γ2 ((r + z) % Q) = r1 := by unfold highBits; rw [hdec]
        exact hsame this.symm

/-- Parametric small-norm theorem: if |z| + |LowBits(r)| < γ2, then MakeHint(z, r) = false. -/
theorem makeHint_false_of_small_gen (γ2 m z r : Int)
    (hγ : 0 < γ2) (hm : 2 ≤ m) (hQm : 2 * γ2 * m = Q - 1)
    (hr_lo : 0 ≤ r) (hr_hi : r < Q)
    (hsmall : (z.natAbs : Int) + ((lowBits γ2 r).natAbs : Int) < γ2) :
    makeHint γ2 z r = false := by
  have hr_mod : r % Q = r := Int.emod_eq_of_lt hr_lo hr_hi
  have hspec := decompose_spec_gen γ2 m r hγ hm hQm hr_lo hr_hi
  dsimp only at hspec
  obtain ⟨hrecomp, ⟨hr1_lo, hr1_hi⟩, _, _, _⟩ := hspec
  let r1 := (decompose γ2 r).1
  let r0 := (decompose γ2 r).2
  have hlb : lowBits γ2 r = r0 := rfl
  rw [hlb] at hsmall
  have hsum_mod : (r + z) % Q = (r1 * (2 * γ2) + (r0 + z)) % Q := by
    have h1 : (r1 * (2 * γ2) + r0 + z) % Q = (r + z) % Q := by
      apply mod_q_add_cancel
      rw [hrecomp, hr_mod]
    have h2 : r1 * (2 * γ2) + r0 + z = r1 * (2 * γ2) + (r0 + z) := by omega
    rw [← h2]; exact h1.symm
  have hrz_lo : 0 ≤ (r + z) % Q := Int.emod_nonneg _ (by unfold Q; omega)
  have hrz_hi : (r + z) % Q < Q := Int.emod_lt_of_pos _ (by unfold Q; omega)
  have hdec : decompose γ2 ((r + z) % Q) = (r1, r0 + z) := by
    apply decompose_unique γ2 m ((r + z) % Q) r1 (r0 + z)
      hγ hm hQm hrz_lo hrz_hi hr1_lo hr1_hi hsum_mod.symm
    · by_cases h0 : r1 = 0
      · exact Or.inl ⟨h0, by omega, by omega⟩
      · exact Or.inr ⟨by omega, by omega, by omega⟩
  unfold makeHint
  rw [hr_mod]
  have h1 : highBits γ2 r = r1 := rfl
  have h2 : highBits γ2 ((r + z) % Q) = r1 := by unfold highBits; rw [hdec]
  simp [h1, h2]

/-! ### 4. Instantiated Soundness Theorems for ML-DSA-44 and ML-DSA-65/87 -/

/-- ML-DSA-44 (gamma2 = 95232, m = 44): UseHint(MakeHint(z, r), r) = HighBits((r + z) mod q). -/
theorem useHint_makeHint_44 (z r : Int)
    (hz_lo : -GAMMA2_44 ≤ z) (hz_hi : z ≤ GAMMA2_44)
    (hr_lo : 0 ≤ r) (hr_hi : r < Q) :
    useHint GAMMA2_44 M_44 (makeHint GAMMA2_44 z r) r = highBits GAMMA2_44 ((r + z) % Q) :=
  useHint_makeHint_gen GAMMA2_44 M_44 z r (by decide) (by decide) gamma2_44_eq hz_lo hz_hi hr_lo hr_hi

/-- ML-DSA-65/87 (gamma2 = 261888, m = 16): UseHint(MakeHint(z, r), r) = HighBits((r + z) mod q). -/
theorem useHint_makeHint_65_87 (z r : Int)
    (hz_lo : -GAMMA2_65_87 ≤ z) (hz_hi : z ≤ GAMMA2_65_87)
    (hr_lo : 0 ≤ r) (hr_hi : r < Q) :
    useHint GAMMA2_65_87 M_65_87 (makeHint GAMMA2_65_87 z r) r = highBits GAMMA2_65_87 ((r + z) % Q) :=
  useHint_makeHint_gen GAMMA2_65_87 M_65_87 z r (by decide) (by decide) gamma2_65_87_eq hz_lo hz_hi hr_lo hr_hi

/-- ML-DSA-44: MakeHint(z, r) = false whenever |z| + |LowBits(r)| < 95232. -/
theorem makeHint_false_of_small_44 (z r : Int) (hr_lo : 0 ≤ r) (hr_hi : r < Q)
    (hsmall : (z.natAbs : Int) + ((lowBits GAMMA2_44 r).natAbs : Int) < GAMMA2_44) :
    makeHint GAMMA2_44 z r = false :=
  makeHint_false_of_small_gen GAMMA2_44 M_44 z r (by decide) (by decide) gamma2_44_eq hr_lo hr_hi hsmall

/-- ML-DSA-65/87: MakeHint(z, r) = false whenever |z| + |LowBits(r)| < 261888. -/
theorem makeHint_false_of_small_65_87 (z r : Int) (hr_lo : 0 ≤ r) (hr_hi : r < Q)
    (hsmall : (z.natAbs : Int) + ((lowBits GAMMA2_65_87 r).natAbs : Int) < GAMMA2_65_87) :
    makeHint GAMMA2_65_87 z r = false :=
  makeHint_false_of_small_gen GAMMA2_65_87 M_65_87 z r (by decide) (by decide) gamma2_65_87_eq hr_lo hr_hi hsmall

end PqProofs.MlDsaRounding
