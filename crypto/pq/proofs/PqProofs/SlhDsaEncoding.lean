/-
  PqProofs/SlhDsaEncoding.lean

  FIPS 205 (SLH-DSA) bit-string encodings.

  Byte strings are total functions `X : Nat → Nat` (byte j at X j, every byte < 256).

  Part A  MSB-first bit windows: `window X p l` is the integer value of bits
          [p, p + l) of X read most-significant-bit first, with append / byte /
          nibble / middle-extraction lemmas.
  Part B  FIPS 205 Alg. 4 base_2b as the literal accumulator loop
          (in, bits, total; refill while bits < b; emit (total >> bits) mod 2^b),
          proved equal to the window specification for every b >= 1 (WOTS+ b = 4,
          FORS b = a in {6, 8, 9, 12, 14}), including digits that span bytes; every
          digit is < 2^b.
  Part C  `slhForsIndex` (src/slhdsa/slhdsa.clvr): the three-byte big-endian window,
          shift `24 - (bit & 7) - a` and mask `(1 << a) - 1` extract exactly base_2b
          digit `tree`; the early-return guard is dead for all twelve parameter sets.
  Part D  WOTS+ message digits and checksum: csum = sum (15 - msg_i) <= 15 len1 < 2^12,
          the `csum << 4` two-byte encoding yields the three hex digits of csum, and the
          spec digit vector equals the kernel `slhWotsDigits` (hi/lo nibble split,
          running sum 30 - hi - lo, digits sum >> 8, (sum >> 4) & 15, sum & 15).
  Part E  idx_tree / idx_leaf extraction: the kernel shift-or byte accumulation and
          low-bit masks equal the FIPS toInt(...) mod 2^bits.
-/
import PqProofs.SlhDsaParams

namespace PqProofs.SlhDsaEncoding

/-! ### Part A: MSB-first bit windows -/

/-- Bit p of byte string X, most significant bit of each byte first. -/
def bitAt (X : Nat → Nat) (p : Nat) : Nat := X (p / 8) / 2 ^ (7 - p % 8) % 2

/-- Integer value of bits [p, p + l) of X, MSB first. -/
def window (X : Nat → Nat) (p : Nat) : Nat → Nat
  | 0 => 0
  | l + 1 => 2 * window X p l + bitAt X (p + l)

theorem bitAt_lt (X : Nat → Nat) (p : Nat) : bitAt X p < 2 := Nat.mod_lt _ (by decide)

theorem window_lt (X : Nat → Nat) (p l : Nat) : window X p l < 2 ^ l := by
  induction l with
  | zero => simp [window]
  | succ l ih =>
    simp only [window, Nat.pow_succ]
    have := bitAt_lt X (p + l)
    omega

theorem window_append (X : Nat → Nat) (p l1 l2 : Nat) :
    window X p (l1 + l2) = window X p l1 * 2 ^ l2 + window X (p + l1) l2 := by
  induction l2 with
  | zero => simp [window]
  | succ l2 ih =>
    rw [show l1 + (l2 + 1) = (l1 + l2) + 1 from rfl]
    simp only [window]
    rw [ih, Nat.pow_succ, Nat.add_assoc p l1 l2]
    generalize window X p l1 = A
    generalize 2 ^ l2 = P
    rw [Nat.mul_add, ← Nat.mul_assoc, Nat.mul_comm 2 A, Nat.mul_assoc, Nat.mul_comm 2 P]
    omega

/-- Prefix of an aligned byte: the top l bits of byte j. -/
theorem window_byte_prefix (X : Nat → Nat) (j l : Nat) (hX : X j < 256) (hl : l ≤ 8) :
    window X (8 * j) l = X j / 2 ^ (8 - l) := by
  induction l with
  | zero =>
    simp only [window, Nat.sub_zero]
    exact (Nat.div_eq_of_lt (by simpa using hX)).symm
  | succ l ih =>
    simp only [window]
    rw [ih (by omega)]
    have hd : (8 * j + l) / 8 = j := by omega
    have hm : (8 * j + l) % 8 = l := by omega
    unfold bitAt
    rw [hd, hm]
    have he : 8 - l = (7 - l) + 1 := by omega
    have he' : 8 - (l + 1) = 7 - l := by omega
    rw [he, he', Nat.pow_succ, ← Nat.div_div_eq_div_mul]
    have := Nat.div_add_mod (X j / 2 ^ (7 - l)) 2
    omega

/-- An aligned 8-bit window is the byte itself. -/
theorem window_byte (X : Nat → Nat) (j : Nat) (hX : X j < 256) : window X (8 * j) 8 = X j := by
  rw [window_byte_prefix X j 8 hX (Nat.le_refl 8)]; simp

/-- High nibble of byte j. -/
theorem window_hi_nibble (X : Nat → Nat) (j : Nat) (hX : X j < 256) :
    window X (8 * j) 4 = X j / 16 := by
  rw [window_byte_prefix X j 4 hX (by decide)]

/-- Low nibble of byte j. -/
theorem window_lo_nibble (X : Nat → Nat) (j : Nat) (hX : X j < 256) :
    window X (8 * j + 4) 4 = X j % 16 := by
  have h8 := window_byte X j hX
  have happ : window X (8 * j) 8 = window X (8 * j) 4 * 2 ^ 4 + window X (8 * j + 4) 4 :=
    window_append X (8 * j) 4 4
  rw [h8, window_hi_nibble X j hX] at happ
  have := window_lt X (8 * j + 4) 4
  simp only [Nat.reducePow] at happ this
  omega

/-- Three aligned bytes, big-endian. -/
theorem window_three_bytes (X : Nat → Nat) (s : Nat)
    (h0 : X s < 256) (h1 : X (s + 1) < 256) (h2 : X (s + 2) < 256) :
    window X (8 * s) 24 = X s * 65536 + X (s + 1) * 256 + X (s + 2) := by
  have e1 : window X (8 * s) 24 = window X (8 * s) 16 * 2 ^ 8 + window X (8 * s + 16) 8 :=
    window_append X (8 * s) 16 8
  have e2 : window X (8 * s) 16 = window X (8 * s) 8 * 2 ^ 8 + window X (8 * s + 8) 8 :=
    window_append X (8 * s) 8 8
  rw [e1, e2, window_byte X s h0, show 8 * s + 8 = 8 * (s + 1) by omega, window_byte X (s + 1) h1,
    show 8 * s + 16 = 8 * (s + 2) by omega, window_byte X (s + 2) h2]
  simp only [Nat.reducePow]
  omega

/-- Middle extraction: shifting out the low l3 bits and masking l2 bits of a window
    yields the inner window. -/
theorem window_mid (X : Nat → Nat) (p l1 l2 l3 : Nat) :
    window X p (l1 + l2 + l3) / 2 ^ l3 % 2 ^ l2 = window X (p + l1) l2 := by
  rw [window_append, window_append]
  have hC := window_lt X (p + (l1 + l2)) l3
  have hB := window_lt X (p + l1) l2
  have hp3 : 0 < 2 ^ l3 := Nat.two_pow_pos l3
  rw [Nat.add_comm, Nat.add_mul_div_right _ _ hp3, Nat.div_eq_of_lt hC, Nat.zero_add]
  rw [Nat.add_comm, Nat.add_mul_mod_self_right, Nat.mod_eq_of_lt hB]

/-! ### Part B: FIPS 205 Alg. 4 base_2b as the accumulator loop -/

/-- Inner `while bits < b` refill: total <- (total << 8) + X[in]; in++; bits += 8. -/
def refill (X : Nat → Nat) (b : Nat) : Nat → Nat × Nat × Nat → Nat × Nat × Nat
  | 0, s => s
  | f + 1, (inp, bits, total) =>
    if bits < b then refill X b f (inp + 1, bits + 8, (total <<< 8) + X inp)
    else (inp, bits, total)

/-- Alg. 4 outer loop: emit `k` digits from state (in, bits, total). -/
def base2bAux (X : Nat → Nat) (b : Nat) : Nat → Nat × Nat × Nat → List Nat
  | 0, _ => []
  | k + 1, s =>
    let r := refill X b (b + 1) s
    (r.2.2 >>> (r.2.1 - b)) % 2 ^ b :: base2bAux X b k (r.1, r.2.1 - b, r.2.2)

/-- FIPS 205 Alg. 4 base_2b(X, b, outLen). -/
def base2b (X : Nat → Nat) (b outLen : Nat) : List Nat := base2bAux X b outLen (0, 0, 0)

/-- The window digits w(i), w(i+1), ..., w(i+k-1). -/
def digitsFrom (w : Nat → Nat) : Nat → Nat → List Nat
  | _, 0 => []
  | i, k + 1 => w i :: digitsFrom w (i + 1) k

/-- Loop invariant: bits consumed so far end at bit 8 in, and the low `bits` bits of
    total are exactly the pending window starting at bit p. -/
def LoopInv (X : Nat → Nat) (p : Nat) (s : Nat × Nat × Nat) : Prop :=
  8 * s.1 = p + s.2.1 ∧ s.2.2 % 2 ^ s.2.1 = window X p s.2.1

theorem refill_inv (X : Nat → Nat) (b p : Nat) (hX : ∀ j, X j < 256) (f : Nat) (s : Nat × Nat × Nat)
    (hI : LoopInv X p s) (hf : b ≤ s.2.1 + 8 * f) :
    LoopInv X p (refill X b f s) ∧ b ≤ (refill X b f s).2.1 := by
  induction f generalizing s with
  | zero => exact ⟨hI, by simp only [refill]; omega⟩
  | succ f ih =>
    obtain ⟨inp, bits, total⟩ := s
    obtain ⟨h8, hw⟩ := hI
    simp only at h8 hw hf
    simp only [refill]
    split
    · apply ih
      · refine ⟨by simp only; omega, ?_⟩
        simp only
        rw [window_append, ← hw]
        have hpos : 8 * inp = p + bits := h8
        rw [show p + bits = 8 * inp from hpos.symm, window_byte X inp (hX inp)]
        rw [Nat.shiftLeft_eq, Nat.pow_add]
        rw [Nat.mul_comm (2 ^ bits) (2 ^ 8), Nat.mod_mul]
        have hlt : X inp < 2 ^ 8 := hX inp
        rw [Nat.mul_comm total (2 ^ 8), Nat.mul_add_mod, Nat.mod_eq_of_lt hlt]
        rw [Nat.mul_add_div (Nat.two_pow_pos 8), Nat.div_eq_of_lt hlt, Nat.add_zero]
        rw [Nat.mul_comm (2 ^ 8) (total % 2 ^ bits)]
        omega
      · simp only; omega
    · exact ⟨⟨h8, hw⟩, by simp only; omega⟩

theorem emit_spec (X : Nat → Nat) (b p inp bits total : Nat)
    (hI : LoopInv X p (inp, bits, total)) (hb : b ≤ bits) :
    (total >>> (bits - b)) % 2 ^ b = window X p b ∧
    LoopInv X (p + b) (inp, bits - b, total) := by
  obtain ⟨h8, hw⟩ := hI
  simp only at h8 hw
  have hsplit : bits = b + (bits - b) := by omega
  have happ := window_append X p b (bits - b)
  rw [← hsplit] at happ
  have hR := window_lt X (p + b) (bits - b)
  have hk : 0 < 2 ^ (bits - b) := Nat.two_pow_pos _
  constructor
  · rw [Nat.shiftRight_eq_div_pow, ← Nat.mod_mul_right_div_self, ← Nat.pow_add,
      Nat.add_comm (bits - b) b, ← hsplit, hw, happ]
    rw [Nat.add_comm, Nat.add_mul_div_right _ _ hk, Nat.div_eq_of_lt hR, Nat.zero_add]
  · refine ⟨by simp only; omega, ?_⟩
    simp only
    have hdvd : 2 ^ (bits - b) ∣ 2 ^ bits := Nat.pow_dvd_pow 2 (by omega)
    rw [← Nat.mod_mod_of_dvd total hdvd, hw, happ]
    rw [Nat.add_comm, Nat.add_mul_mod_self_right, Nat.mod_eq_of_lt hR]

theorem base2bAux_spec (X : Nat → Nat) (b : Nat) (hX : ∀ j, X j < 256) (k i : Nat)
    (s : Nat × Nat × Nat) (hI : LoopInv X (i * b) s) :
    base2bAux X b k s = digitsFrom (fun j => window X (j * b) b) i k := by
  induction k generalizing i s with
  | zero => rfl
  | succ k ih =>
    have hr := refill_inv X b (i * b) hX (b + 1) s hI (by omega)
    simp only [base2bAux, digitsFrom]
    generalize hrs : refill X b (b + 1) s = r at hr
    obtain ⟨inp, bits, total⟩ := r
    obtain ⟨hI', hb⟩ := hr
    have he := emit_spec X b (i * b) inp bits total hI' hb
    simp only
    rw [he.1]
    congr 1
    apply ih
    have : i * b + b = (i + 1) * b := by rw [Nat.add_mul, Nat.one_mul]
    rw [← this]
    exact he.2

/-- **base_2b correctness.**  The FIPS 205 Alg. 4 loop emits exactly the MSB-first
    b-bit windows of X, for every b and every output length. -/
theorem base2b_spec (X : Nat → Nat) (b outLen : Nat) (hX : ∀ j, X j < 256) :
    base2b X b outLen = digitsFrom (fun j => window X (j * b) b) 0 outLen := by
  apply base2bAux_spec X b hX outLen 0
  refine ⟨by simp, ?_⟩
  simp [window]

theorem digitsFrom_length (w : Nat → Nat) (i k : Nat) : (digitsFrom w i k).length = k := by
  induction k generalizing i with
  | zero => rfl
  | succ k ih => simp [digitsFrom, ih]

theorem digitsFrom_getD (w : Nat → Nat) (i k j : Nat) (hj : j < k) :
    (digitsFrom w i k).getD j 0 = w (i + j) := by
  induction k generalizing i j with
  | zero => omega
  | succ k ih =>
    cases j with
    | zero => simp [digitsFrom]
    | succ j =>
      simp only [digitsFrom, List.getD_cons_succ]
      rw [ih (i + 1) j (by omega)]
      congr 1; omega

theorem mem_digitsFrom (w : Nat → Nat) (i k d : Nat) (hd : d ∈ digitsFrom w i k) :
    ∃ j, j < k ∧ d = w (i + j) := by
  induction k generalizing i with
  | zero => simp [digitsFrom] at hd
  | succ k ih =>
    simp only [digitsFrom, List.mem_cons] at hd
    rcases hd with h | h
    · exact ⟨0, by omega, by simpa using h⟩
    · obtain ⟨j, hj, hw⟩ := ih (i + 1) h
      exact ⟨j + 1, by omega, by rw [hw]; congr 1; omega⟩

theorem base2b_length (X : Nat → Nat) (b outLen : Nat) (hX : ∀ j, X j < 256) :
    (base2b X b outLen).length = outLen := by
  rw [base2b_spec X b outLen hX, digitsFrom_length]

/-- Digit i of base_2b is the window of bits [i b, (i + 1) b). -/
theorem base2b_digit (X : Nat → Nat) (b outLen i : Nat) (hX : ∀ j, X j < 256) (hi : i < outLen) :
    (base2b X b outLen).getD i 0 = window X (i * b) b := by
  rw [base2b_spec X b outLen hX, digitsFrom_getD _ _ _ _ hi, Nat.zero_add]

/-- Every base_2b output digit is < 2^b. -/
theorem base2b_lt (X : Nat → Nat) (b outLen : Nat) (hX : ∀ j, X j < 256) :
    ∀ d ∈ base2b X b outLen, d < 2 ^ b := by
  intro d hd
  rw [base2b_spec X b outLen hX] at hd
  obtain ⟨j, _, rfl⟩ := mem_digitsFrom _ _ _ _ hd
  exact window_lt X _ b

/-- WOTS+ (b = 4) digits are hex digits. -/
theorem base2b_wots_lt (X : Nat → Nat) (outLen : Nat) (hX : ∀ j, X j < 256) :
    ∀ d ∈ base2b X 4 outLen, d < 16 := base2b_lt X 4 outLen hX

/-- FORS digits are a-bit leaf indices for every approved a. -/
theorem base2b_fors_lt (r : PqProofs.SlhDsaParams.Row) (X : Nat → Nat) (hX : ∀ j, X j < 256) :
    ∀ d ∈ base2b X r.geom.a r.geom.k, d < 2 ^ r.geom.a := base2b_lt X _ _ hX

/-! ### Part C: `slhForsIndex` three-byte window extraction -/

/-- Model of `slhForsIndex(digest, tree, a)` in `src/slhdsa/slhdsa.clvr`. -/
def slhForsIndex (X : Nat → Nat) (tree a : Nat) : Nat :=
  let bit := tree * a
  let start := bit >>> 3
  if start > 61 ∨ a > 14 then 0
  else
    let w := (X start <<< 16) ||| (X (start + 1) <<< 8) ||| X (start + 2)
    let shift := 24 - (bit &&& 7) - a
    (w >>> shift) &&& ((1 <<< a) - 1)

theorem or3_eq_add (x y z : Nat) (hy : y < 256) (hz : z < 256) :
    (x <<< 16) ||| (y <<< 8) ||| z = x * 65536 + y * 256 + z := by
  have hy' : y <<< 8 < 2 ^ 16 := by rw [Nat.shiftLeft_eq]; simp only [Nat.reducePow]; omega
  rw [← Nat.shiftLeft_add_eq_or_of_lt hy' x]
  have hxy : x <<< 16 + y <<< 8 = (x * 256 + y) <<< 8 := by
    simp only [Nat.shiftLeft_eq, Nat.reducePow]; omega
  rw [hxy, ← Nat.shiftLeft_add_eq_or_of_lt (show z < 2 ^ 8 by simpa using hz)]
  simp only [Nat.shiftLeft_eq, Nat.reducePow]; omega

/-- **FORS index extraction.**  For a <= 14 and an in-range window, `slhForsIndex`
    returns exactly the MSB-first a-bit window at bit tree * a, i.e. base_2b digit
    `tree` of the message digest. -/
theorem slhForsIndex_eq_window (X : Nat → Nat) (tree a : Nat) (hX : ∀ j, X j < 256)
    (ha : a ≤ 14) (hs : (tree * a) / 8 ≤ 61) :
    slhForsIndex X tree a = window X (tree * a) a := by
  unfold slhForsIndex
  have h3 : (tree * a) >>> 3 = tree * a / 8 := by rw [Nat.shiftRight_eq_div_pow]
  have h7 : (tree * a) &&& 7 = tree * a % 8 := Nat.and_two_pow_sub_one_eq_mod _ 3
  have hm : (1 <<< a) - 1 = 2 ^ a - 1 := by rw [Nat.shiftLeft_eq, Nat.one_mul]
  simp only [h3, h7, hm]
  have hg : ¬ (tree * a / 8 > 61 ∨ a > 14) := by omega
  simp only [hg, ↓reduceIte]
  generalize hbit : tree * a = bit
  rw [hbit] at hs
  rw [or3_eq_add _ _ _ (hX _) (hX _), Nat.and_two_pow_sub_one_eq_mod, Nat.shiftRight_eq_div_pow]
  rw [← window_three_bytes X (bit / 8) (hX _) (hX _) (hX _)]
  have hq : bit % 8 + a + (24 - bit % 8 - a) = 24 := by omega
  have hmid := window_mid X (8 * (bit / 8)) (bit % 8) a (24 - bit % 8 - a)
  rw [hq] at hmid
  rw [hmid]
  congr 1
  omega

/-- The `slhForsIndex` guard is dead and the extraction is exact for all twelve
    parameter sets and all k FORS trees: it equals base_2b(md, a, k)[tree]. -/
theorem slhForsIndex_eq_base2b (r : PqProofs.SlhDsaParams.Row) (X : Nat → Nat)
    (hX : ∀ j, X j < 256) (tree : Nat) (ht : tree < r.geom.k) :
    slhForsIndex X tree r.geom.a = (base2b X r.geom.a r.geom.k).getD tree 0 := by
  rw [base2b_digit X _ _ tree hX ht]
  have hw := (PqProofs.SlhDsaParams.fors_window_in_digest r tree ht).2
  exact slhForsIndex_eq_window X tree r.geom.a hX (PqProofs.SlhDsaParams.a_le_14 r) hw

/-! ### Part D: WOTS+ digits and checksum -/

/-- WOTS+ message digit i: base_2b(M, 4, len1)[i]. -/
def msgDigit (X : Nat → Nat) (i : Nat) : Nat := window X (4 * i) 4

/-- csum = sum over the first k message digits of (w - 1 - msg_i). -/
def wotsCsum (X : Nat → Nat) : Nat → Nat
  | 0 => 0
  | k + 1 => wotsCsum X k + (15 - msgDigit X k)

/-- FIPS 205 toByte(x, 2), big-endian. -/
def toByte2 (x : Nat) (j : Nat) : Nat :=
  if j = 0 then x / 256 % 256 else if j = 1 then x % 256 else 0

/-- Checksum shift: (8 - ((len2 lg w) mod 8)) mod 8 = 4 for len2 = 3, lg w = 4. -/
theorem csum_shift_eq_4 : (8 - ((3 * 4) % 8)) % 8 = 4 := by decide

/-- Bytes of the shifted checksum: ceil(len2 lg w / 8) = 2. -/
theorem csum_bytes_eq_2 : (3 * 4 + 7) / 8 = 2 := by decide

/-- FIPS 205 Alg. 6/7/8 WOTS+ digit vector of length len = 2n + 3:
    msg = base_2b(M, 4, len1) || base_2b(toByte(csum << 4, 2), 4, len2). -/
def wotsDigits (n : Nat) (X : Nat → Nat) (i : Nat) : Nat :=
  if i < 2 * n then msgDigit X i
  else window (toByte2 (wotsCsum X (2 * n) <<< 4)) (4 * (i - 2 * n)) 4

theorem msgDigit_le_15 (X : Nat → Nat) (i : Nat) : msgDigit X i ≤ 15 := by
  have := window_lt X (4 * i) 4; unfold msgDigit; simp only [Nat.reducePow] at this; omega

/-- Every WOTS+ digit is in [0, w - 1] = [0, 15] (no hypotheses needed). -/
theorem wotsDigits_le_15 (n : Nat) (X : Nat → Nat) (i : Nat) : wotsDigits n X i ≤ 15 := by
  unfold wotsDigits
  split
  · exact msgDigit_le_15 X i
  · have := window_lt (toByte2 (wotsCsum X (2 * n) <<< 4)) (4 * (i - 2 * n)) 4
    simp only [Nat.reducePow] at this; omega

/-- csum <= 15 len1. -/
theorem wotsCsum_le (X : Nat → Nat) (k : Nat) : wotsCsum X k ≤ 15 * k := by
  induction k with
  | zero => simp [wotsCsum]
  | succ k ih => simp only [wotsCsum]; omega

/-- **Checksum bound.**  For every approved n (len1 = 2n <= 64): csum <= 15 len1 < 2^12,
    so the three 4-bit checksum digits never overflow. -/
theorem wotsCsum_lt_4096 (X : Nat → Nat) (n : Nat) (hn : n ≤ 32) :
    wotsCsum X (2 * n) ≤ 15 * (2 * n) ∧ wotsCsum X (2 * n) < 2 ^ 12 := by
  have := wotsCsum_le X (2 * n)
  exact ⟨this, by simp only [Nat.reducePow]; omega⟩

theorem hi_eq (x : Nat) : x >>> 4 = x / 16 := by rw [Nat.shiftRight_eq_div_pow]
theorem lo_eq (x : Nat) : x &&& 15 = x % 16 := Nat.and_two_pow_sub_one_eq_mod x 4

theorem toByte2_lt (x j : Nat) : toByte2 x j < 256 := by
  unfold toByte2; split
  · exact Nat.mod_lt _ (by decide)
  · split
    · exact Nat.mod_lt _ (by decide)
    · decide

/-- **`csum << 4` encoding correctness.**  For csum < 2^12 the three base-16 digits of
    toByte(csum << 4, 2) are csum >> 8, (csum >> 4) & 15, csum & 15, and they
    reassemble csum exactly. -/
theorem csum_digits (cs : Nat) (hcs : cs < 4096) :
    window (toByte2 (cs <<< 4)) 0 4 = cs >>> 8 % 256 ∧
    window (toByte2 (cs <<< 4)) 4 4 = (cs >>> 4) &&& 15 ∧
    window (toByte2 (cs <<< 4)) 8 4 = cs &&& 15 ∧
    256 * window (toByte2 (cs <<< 4)) 0 4 + 16 * window (toByte2 (cs <<< 4)) 4 4 +
      window (toByte2 (cs <<< 4)) 8 4 = cs := by
  have hB := toByte2_lt (cs <<< 4)
  have hB0 : toByte2 (cs <<< 4) 0 = cs / 16 := by
    show (cs <<< 4) / 256 % 256 = cs / 16
    rw [Nat.shiftLeft_eq]; simp only [Nat.reducePow]; omega
  have hB1 : toByte2 (cs <<< 4) 1 = cs % 16 * 16 := by
    show (cs <<< 4) % 256 = cs % 16 * 16
    rw [Nat.shiftLeft_eq]; simp only [Nat.reducePow]; omega
  have e0 : window (toByte2 (cs <<< 4)) 0 4 = toByte2 (cs <<< 4) 0 / 16 :=
    window_hi_nibble _ 0 (hB 0)
  have e1 : window (toByte2 (cs <<< 4)) 4 4 = toByte2 (cs <<< 4) 0 % 16 :=
    window_lo_nibble _ 0 (hB 0)
  have e2 : window (toByte2 (cs <<< 4)) 8 4 = toByte2 (cs <<< 4) 1 / 16 :=
    window_hi_nibble _ 1 (hB 1)
  rw [e0, e1, e2, hB0, hB1]
  simp only [lo_eq, Nat.shiftRight_eq_div_pow, Nat.reducePow, true_and]
  omega

/-! #### Kernel `slhWotsDigits` -/

/-- Running checksum of `slhWotsDigits`: sum + 30 - hi - lo per message byte. -/
def codeSum (X : Nat → Nat) : Nat → Nat
  | 0 => 0
  | i + 1 => codeSum X i + 30 - (X i >>> 4) - (X i &&& 15)

/-- Digit vector written by `slhWotsDigits` (src/slhdsa/trees.clvr). -/
def codeDigit (n : Nat) (X : Nat → Nat) (j : Nat) : Nat :=
  if j < 2 * n then
    (if j % 2 = 0 then X (j / 2) >>> 4 else X (j / 2) &&& 15)
  else if j = 2 * n then (codeSum X n >>> 8) &&& 15
  else if j = 2 * n + 1 then (codeSum X n >>> 4) &&& 15
  else codeSum X n &&& 15

theorem msgDigit_even (X : Nat → Nat) (i : Nat) (hX : X i < 256) :
    msgDigit X (2 * i) = X i / 16 := by
  unfold msgDigit; rw [show 4 * (2 * i) = 8 * i by omega, window_hi_nibble X i hX]

theorem msgDigit_odd (X : Nat → Nat) (i : Nat) (hX : X i < 256) :
    msgDigit X (2 * i + 1) = X i % 16 := by
  unfold msgDigit; rw [show 4 * (2 * i + 1) = 8 * i + 4 by omega, window_lo_nibble X i hX]

theorem codeSum_eq (X : Nat → Nat) (hX : ∀ j, X j < 256) (n : Nat) :
    codeSum X n = wotsCsum X (2 * n) := by
  induction n with
  | zero => rfl
  | succ n ih =>
    rw [show 2 * (n + 1) = 2 * n + 1 + 1 by omega]
    simp only [codeSum, wotsCsum]
    rw [ih, msgDigit_even X n (hX n), msgDigit_odd X n (hX n), hi_eq, lo_eq]
    have : X n / 16 < 16 := by have := hX n; omega
    have : X n % 16 < 16 := Nat.mod_lt _ (by decide)
    omega

/-- **Kernel digits = FIPS digits.**  For all n <= 32 and every byte string, the digit
    vector of `slhWotsDigits` equals the FIPS 205 base_2b message || checksum digits. -/
theorem codeDigit_eq_wotsDigits (n : Nat) (X : Nat → Nat) (hX : ∀ j, X j < 256) (hn : n ≤ 32)
    (j : Nat) (hj : j < 2 * n + 3) :
    codeDigit n X j = wotsDigits n X j := by
  unfold codeDigit wotsDigits
  have hcs := (wotsCsum_lt_4096 X n hn).2
  simp only [Nat.reducePow] at hcs
  obtain ⟨c0, c1, c2, _⟩ := csum_digits (wotsCsum X (2 * n)) hcs
  rw [codeSum_eq X hX n]
  by_cases hlt : j < 2 * n
  · simp only [hlt, ↓reduceIte]
    split
    · rename_i he
      rw [show j = 2 * (j / 2) by omega, msgDigit_even X _ (hX _), hi_eq]
      congr 2; omega
    · rename_i ho
      rw [show j = 2 * (j / 2) + 1 by omega, msgDigit_odd X _ (hX _), lo_eq]
      congr 2; omega
  · simp only [hlt, ↓reduceIte]
    by_cases h0 : j = 2 * n
    · simp only [h0, ↓reduceIte, Nat.sub_self, Nat.mul_zero]
      rw [c0, lo_eq, Nat.shiftRight_eq_div_pow]
      simp only [Nat.reducePow]
      omega
    · by_cases h1 : j = 2 * n + 1
      · have hne : ¬ (2 * n + 1 = 2 * n) := by omega
        simp only [h1, hne, ↓reduceIte]
        rw [show 2 * n + 1 - 2 * n = 1 by omega]; exact c1.symm
      · simp only [h0, h1, ↓reduceIte]
        rw [show 4 * (j - 2 * n) = 8 by omega]; exact c2.symm

/-- The message part of the digit vector is FIPS base_2b(M, 4, len1). -/
theorem wotsDigits_msg_base2b (n : Nat) (X : Nat → Nat) (hX : ∀ j, X j < 256) (i : Nat)
    (hi : i < 2 * n) :
    wotsDigits n X i = (base2b X 4 (2 * n)).getD i 0 := by
  unfold wotsDigits msgDigit
  simp only [hi, ↓reduceIte]
  rw [base2b_digit X 4 (2 * n) i hX hi, Nat.mul_comm i 4]

/-- The checksum part of the digit vector is FIPS base_2b(toByte(csum << 4, 2), 4, 3). -/
theorem wotsDigits_csum_base2b (n : Nat) (X : Nat → Nat) (i : Nat) (hi : 2 * n ≤ i)
    (hi' : i < 2 * n + 3) :
    wotsDigits n X i =
      (base2b (toByte2 (wotsCsum X (2 * n) <<< 4)) 4 3).getD (i - 2 * n) 0 := by
  unfold wotsDigits
  have hn : ¬ i < 2 * n := by omega
  simp only [hn, ↓reduceIte]
  rw [base2b_digit _ 4 3 (i - 2 * n) (toByte2_lt _) (by omega), Nat.mul_comm (i - 2 * n) 4]

/-! ### Part E: idx_tree / idx_leaf extraction -/

/-- Kernel accumulation `acc = (acc << 8) | X[off + i]` over `cnt` bytes. -/
def beAccum (X : Nat → Nat) (off : Nat) : Nat → Nat
  | 0 => 0
  | i + 1 => (beAccum X off i <<< 8) ||| X (off + i)

/-- FIPS 205 toInt(X[off .. off + cnt]), big-endian. -/
def toInt (X : Nat → Nat) (off : Nat) : Nat → Nat
  | 0 => 0
  | i + 1 => 256 * toInt X off i + X (off + i)

theorem beAccum_eq_toInt (X : Nat → Nat) (off : Nat) (hX : ∀ j, X j < 256) (cnt : Nat) :
    beAccum X off cnt = toInt X off cnt := by
  induction cnt with
  | zero => rfl
  | succ i ih =>
    simp only [beAccum, toInt]
    rw [ih, ← Nat.shiftLeft_add_eq_or_of_lt (show X (off + i) < 2 ^ 8 from hX _),
      Nat.shiftLeft_eq, Nat.mul_comm]

theorem toInt_eq_window (X : Nat → Nat) (off : Nat) (hX : ∀ j, X j < 256) (cnt : Nat) :
    toInt X off cnt = window X (8 * off) (8 * cnt) := by
  induction cnt with
  | zero => rfl
  | succ i ih =>
    rw [show 8 * (i + 1) = 8 * i + 8 by omega, window_append, ← ih,
      show 8 * off + 8 * i = 8 * (off + i) by omega, window_byte X _ (hX _)]
    simp only [toInt, Nat.reducePow]
    omega

/-- **Index extraction.**  The kernel's shift-or accumulation followed by the low-bit
    mask `& (2^bits - 1)` equals the FIPS 205 toInt(...) mod 2^bits, i.e. the low
    `bits` bits of the big-endian window. -/
theorem index_extract (X : Nat → Nat) (off cnt bits : Nat) (hX : ∀ j, X j < 256)
    (hb : bits ≤ 8 * cnt) :
    beAccum X off cnt &&& (2 ^ bits - 1) = toInt X off cnt % 2 ^ bits ∧
    toInt X off cnt % 2 ^ bits = window X (8 * off + (8 * cnt - bits)) bits := by
  rw [Nat.and_two_pow_sub_one_eq_mod, beAccum_eq_toInt X off hX]
  refine ⟨rfl, ?_⟩
  rw [toInt_eq_window X off hX, show 8 * cnt = (8 * cnt - bits) + bits by omega,
    window_append, Nat.add_sub_cancel]
  rw [Nat.add_comm, Nat.add_mul_mod_self_right, Nat.mod_eq_of_lt (window_lt _ _ _)]

/-- For every parameter set the tree and leaf indices are read from disjoint byte
    windows after the md bytes and masked to h - h' and h' bits. -/
theorem index_windows (r : PqProofs.SlhDsaParams.Row) :
    r.geom.mdBytes + r.geom.treeBytes + r.geom.leafBytes ≤ 64 ∧
    r.geom.treeBits ≤ 8 * r.geom.treeBytes ∧ r.geom.hp ≤ 8 * r.geom.leafBytes := by
  cases r <;> decide

end PqProofs.SlhDsaEncoding
