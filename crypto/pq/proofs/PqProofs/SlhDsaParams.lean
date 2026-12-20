/-
  PqProofs/SlhDsaParams.lean

  FIPS 205 (SLH-DSA) parameter geometry, Table 2.

  The six tree layouts (128s, 128f, 192s, 192f, 256s, 256f) are shared by both
  hash families (SHA2, SHAKE), giving all twelve approved parameter sets.  The
  row constants below are the ones in `src/slhdsa/slhdsa.clvr` (`SLH_128S` ...).

  Every derived quantity (WOTS+ len1/len2, key and signature sizes, message
  digest split) is *computed* from the primitive row values by the FIPS 205
  formulas and then machine-checked against the published constants, so none
  of the theorems below hold by construction.

  Contents:
    * `Row`, `Family`, `ParamSet` (closed enumerations, 6 x 2 = 12 sets)
    * FIPS 205 formulas: len1, len2 (via an integer log2), len, sizes, digest split
    * per-set theorems: d * h' = h, len1 = 2n, len2 = 3, len = 2n + 3,
      |PK| = 2n, |SK| = 4n, |SIG| in {7856, 17088, 16224, 35664, 29792, 49856},
      m = mdBytes + treeBytes + leafBytes
    * kernel shift/mask non-overflow bounds used by the implementation
    * SHA-2 single-block padding bounds for F/H/T after the 64/128-byte seed block
-/

namespace PqProofs.SlhDsaParams

/-! ### Closed parameter enumerations -/

/-- The six FIPS 205 Table 2 tree layouts. -/
inductive Row where
  | s128 | f128 | s192 | f192 | s256 | f256
  deriving DecidableEq, Repr

/-- The two FIPS 205 hash families. -/
inductive Family where
  | sha2 | shake
  deriving DecidableEq, Repr

/-- One of the twelve approved SLH-DSA parameter sets. -/
structure ParamSet where
  family : Family
  row : Row
  deriving DecidableEq, Repr

/-- Primitive Table 2 values: n, h, d, h', a, k, m (lg w = 4 for every set). -/
structure Geometry where
  n : Nat
  h : Nat
  d : Nat
  hp : Nat
  a : Nat
  k : Nat
  m : Nat
  deriving DecidableEq, Repr

/-- FIPS 205 Table 2 (identical to the `SLH_*` constants in `slhdsa.clvr`). -/
def Row.geom : Row → Geometry
  | .s128 => ⟨16, 63, 7, 9, 12, 14, 30⟩
  | .f128 => ⟨16, 66, 22, 3, 6, 33, 34⟩
  | .s192 => ⟨24, 63, 7, 9, 14, 17, 39⟩
  | .f192 => ⟨24, 66, 22, 3, 8, 33, 42⟩
  | .s256 => ⟨32, 64, 8, 8, 14, 22, 47⟩
  | .f256 => ⟨32, 68, 17, 4, 9, 35, 49⟩

def ParamSet.geom (p : ParamSet) : Geometry := p.row.geom

def Row.label : Row → String
  | .s128 => "128s" | .f128 => "128f" | .s192 => "192s"
  | .f192 => "192f" | .s256 => "256s" | .f256 => "256f"

def Family.label : Family → String
  | .sha2 => "SHA2" | .shake => "SHAKE"

def ParamSet.name (p : ParamSet) : String :=
  "SLH-DSA-" ++ p.family.label ++ "-" ++ p.row.label

def allRows : List Row := [.s128, .f128, .s192, .f192, .s256, .f256]

def allFamilies : List Family := [.sha2, .shake]

/-- All twelve approved parameter sets. -/
def allParamSets : List ParamSet :=
  allFamilies.flatMap (fun f => allRows.map (fun r => ⟨f, r⟩))

theorem allRows_complete (r : Row) : r ∈ allRows := by
  cases r <;> decide

theorem allFamilies_complete (f : Family) : f ∈ allFamilies := by
  cases f <;> decide

theorem allParamSets_complete (p : ParamSet) : p ∈ allParamSets := by
  cases p with
  | mk f r => cases f <;> cases r <;> decide

theorem allParamSets_length : allParamSets.length = 12 := by decide

theorem allParamSets_nodup : allParamSets.Nodup := by decide

/-! ### FIPS 205 derived quantities -/

/-- Winternitz parameter: lg w = 4, w = 16 for every approved set. -/
def lgw : Nat := 4
def w : Nat := 16

/-- Structural floor(log2 x) (fuel = x suffices since x halves each step). -/
def ilog2Aux : Nat → Nat → Nat
  | 0, _ => 0
  | f + 1, x => if x < 2 then 0 else ilog2Aux f (x / 2) + 1

def ilog2 (x : Nat) : Nat := ilog2Aux x x

/-- FIPS 205 Eq. (5.1): len1 = ceil(8n / lg w). -/
def Geometry.len1 (g : Geometry) : Nat := (8 * g.n + lgw - 1) / lgw

/-- FIPS 205 Eq. (5.2): len2 = floor(log2(len1 (w - 1)) / lg w) + 1. -/
def Geometry.len2 (g : Geometry) : Nat := ilog2 (g.len1 * (w - 1)) / lgw + 1

/-- FIPS 205 Eq. (5.3): len = len1 + len2. -/
def Geometry.len (g : Geometry) : Nat := g.len1 + g.len2

/-- Public key = PK.seed || PK.root. -/
def Geometry.pkBytes (g : Geometry) : Nat := 2 * g.n

/-- Secret key = SK.seed || SK.prf || PK.seed || PK.root. -/
def Geometry.skBytes (g : Geometry) : Nat := 4 * g.n

/-- Signature = R || SIG_FORS (k (1 + a) n) || SIG_HT ((h + d len) n). -/
def Geometry.sigBytes (g : Geometry) : Nat :=
  g.n + g.k * (1 + g.a) * g.n + (g.h + g.d * g.len) * g.n

/-- Height of one XMSS tree computed as h / d. -/
def Geometry.hpDerived (g : Geometry) : Nat := g.h / g.d

/-- FIPS 205 Alg. 19/20 digest split: md, idx_tree, idx_leaf byte counts. -/
def Geometry.mdBytes (g : Geometry) : Nat := (g.k * g.a + 7) / 8
def Geometry.treeBits (g : Geometry) : Nat := g.h - g.hp
def Geometry.treeBytes (g : Geometry) : Nat := (g.treeBits + 7) / 8
def Geometry.leafBytes (g : Geometry) : Nat := (g.hp + 7) / 8

/-- Published signature sizes from FIPS 205 Table 2. -/
def Row.publishedSigBytes : Row → Nat
  | .s128 => 7856 | .f128 => 17088 | .s192 => 16224
  | .f192 => 35664 | .s256 => 29792 | .f256 => 49856

/-! ### Structural per-row theorems (hold for all twelve sets) -/

theorem ilog2_480 : ilog2 480 = 8 := by decide
theorem ilog2_720 : ilog2 720 = 9 := by decide
theorem ilog2_960 : ilog2 960 = 9 := by decide

theorem d_mul_hp (r : Row) : r.geom.d * r.geom.hp = r.geom.h := by
  cases r <;> decide

theorem hp_eq_h_div_d (r : Row) : r.geom.hpDerived = r.geom.hp := by
  cases r <;> decide

theorem len1_eq (r : Row) : r.geom.len1 = 2 * r.geom.n := by
  cases r <;> decide

theorem len2_eq (r : Row) : r.geom.len2 = 3 := by
  cases r <;> decide

theorem len_eq (r : Row) : r.geom.len = 2 * r.geom.n + 3 := by
  cases r <;> decide

theorem sigBytes_eq_published (r : Row) : r.geom.sigBytes = r.publishedSigBytes := by
  cases r <;> decide

theorem digest_split (r : Row) :
    r.geom.m = r.geom.mdBytes + r.geom.treeBytes + r.geom.leafBytes := by
  cases r <;> decide

theorem n_values (r : Row) : r.geom.n = 16 ∨ r.geom.n = 24 ∨ r.geom.n = 32 := by
  cases r <;> decide

/-! ### Per-set theorems quantified over all twelve parameter sets -/

theorem paramSet_d_mul_hp (p : ParamSet) : p.geom.d * p.geom.hp = p.geom.h :=
  d_mul_hp p.row

theorem paramSet_len1 (p : ParamSet) : p.geom.len1 = 2 * p.geom.n := len1_eq p.row

theorem paramSet_len2 (p : ParamSet) : p.geom.len2 = 3 := len2_eq p.row

theorem paramSet_len (p : ParamSet) : p.geom.len = 2 * p.geom.n + 3 := len_eq p.row

theorem paramSet_sig (p : ParamSet) : p.geom.sigBytes = p.row.publishedSigBytes :=
  sigBytes_eq_published p.row

theorem paramSet_digest_split (p : ParamSet) :
    p.geom.m = p.geom.mdBytes + p.geom.treeBytes + p.geom.leafBytes :=
  digest_split p.row

/-! ### Concrete sizes, one theorem per row (each shared by SHA2 and SHAKE) -/

theorem sig_128s : Row.s128.geom.sigBytes = 7856 := by decide
theorem sig_128f : Row.f128.geom.sigBytes = 17088 := by decide
theorem sig_192s : Row.s192.geom.sigBytes = 16224 := by decide
theorem sig_192f : Row.f192.geom.sigBytes = 35664 := by decide
theorem sig_256s : Row.s256.geom.sigBytes = 29792 := by decide
theorem sig_256f : Row.f256.geom.sigBytes = 49856 := by decide

theorem pk_128 : Row.s128.geom.pkBytes = 32 ∧ Row.f128.geom.pkBytes = 32 := by decide
theorem pk_192 : Row.s192.geom.pkBytes = 48 ∧ Row.f192.geom.pkBytes = 48 := by decide
theorem pk_256 : Row.s256.geom.pkBytes = 64 ∧ Row.f256.geom.pkBytes = 64 := by decide
theorem sk_128 : Row.s128.geom.skBytes = 64 ∧ Row.f128.geom.skBytes = 64 := by decide
theorem sk_192 : Row.s192.geom.skBytes = 96 ∧ Row.f192.geom.skBytes = 96 := by decide
theorem sk_256 : Row.s256.geom.skBytes = 128 ∧ Row.f256.geom.skBytes = 128 := by decide

theorem len_128 : Row.s128.geom.len = 35 ∧ Row.f128.geom.len = 35 := by decide
theorem len_192 : Row.s192.geom.len = 51 ∧ Row.f192.geom.len = 51 := by decide
theorem len_256 : Row.s256.geom.len = 67 ∧ Row.f256.geom.len = 67 := by decide

/-! ### Shift / mask / buffer non-overflow bounds used by the kernels -/

/-- FORS height fits the 24-bit three-byte window (`slhForsIndex` guard `a > 14`). -/
theorem a_le_14 (r : Row) : r.geom.a ≤ 14 := by cases r <;> decide

theorem a_ge_6 (r : Row) : 6 ≤ r.geom.a := by cases r <;> decide

theorem a_values (r : Row) :
    r.geom.a = 6 ∨ r.geom.a = 8 ∨ r.geom.a = 9 ∨ r.geom.a = 12 ∨ r.geom.a = 14 := by
  cases r <;> decide

/-- XMSS height fits the 2-byte leaf index and the 32-bit leaf mask. -/
theorem hp_le_9 (r : Row) : r.geom.hp ≤ 9 := by cases r <;> decide

theorem hp_ge_3 (r : Row) : 3 ≤ r.geom.hp := by cases r <;> decide

/-- Tree index fits a 64-bit word. -/
theorem treeBits_le_64 (r : Row) : r.geom.h - r.geom.hp ≤ 64 := by cases r <;> decide

theorem treeBits_pos (r : Row) : 1 ≤ r.geom.h - r.geom.hp := by cases r <;> decide

theorem k_le_35 (r : Row) : r.geom.k ≤ 35 := by cases r <;> decide

theorem len_le_67 (r : Row) : r.geom.len ≤ 67 := by cases r <;> decide

/-- Total FORS leaves k 2^a fit comfortably in a 32-bit leaf address. -/
theorem fors_leaves_lt_2pow20 (r : Row) : r.geom.k * 2 ^ r.geom.a < 2 ^ 20 := by
  cases r <;> decide

/-- `treeMask = 0xffffffffffffffff >> ((64 - treeBits) & 63)` is exactly 2^treeBits - 1,
    including the 256f case treeBits = 64 where the shift is 0. -/
theorem treeMask_exact (r : Row) :
    0xffffffffffffffff >>> ((64 - r.geom.treeBits) &&& 63) = 2 ^ r.geom.treeBits - 1 := by
  cases r <;> decide

/-- `leafMask = (1 << (hp & 31)) - 1` is exactly 2^hp - 1. -/
theorem leafMask_exact (r : Row) :
    (1 <<< (r.geom.hp &&& 31)) - 1 = 2 ^ r.geom.hp - 1 := by
  cases r <;> decide

/-- The tree and leaf index byte windows hold enough bits. -/
theorem treeBytes_cover (r : Row) :
    r.geom.treeBits ≤ 8 * r.geom.treeBytes ∧ r.geom.treeBytes ≤ 8 := by
  cases r <;> decide

theorem leafBytes_cover (r : Row) :
    r.geom.hp ≤ 8 * r.geom.leafBytes ∧ r.geom.leafBytes ≤ 2 := by
  cases r <;> decide

/-- The whole digest fits the 64-byte digest buffer. -/
theorem m_le_64 (r : Row) : r.geom.m ≤ 64 := by cases r <;> decide

/-- Every FORS three-byte window read (`start, start+1, start+2`, `start = tree*a/8`)
    lies inside the m-byte digest, and the `start > 61` guard is never taken. -/
theorem fors_window_in_digest (r : Row) :
    ∀ t, t < r.geom.k → (t * r.geom.a) / 8 + 2 < r.geom.m ∧ (t * r.geom.a) / 8 ≤ 61 := by
  cases r <;> decide

/-- The md bits of all k FORS indices lie inside the first mdBytes digest bytes. -/
theorem fors_bits_in_md (r : Row) : r.geom.k * r.geom.a ≤ 8 * r.geom.mdBytes := by
  cases r <;> decide

/-- FORS roots buffer `Array<_, 1120>` = 35 * 32 holds k n bytes. -/
theorem fors_roots_fit (r : Row) : r.geom.k * r.geom.n ≤ 1120 := by cases r <;> decide

/-- WOTS+ endpoint buffer `Array<_, 2144>` = 67 * 32 holds len 32-byte slots. -/
theorem wots_ends_fit (r : Row) : 32 * r.geom.len ≤ 2144 := by cases r <;> decide

/-- Treehash frontier `Array<_, 480>` = 15 * 32 holds a slot per level 0..14. -/
theorem treehash_stack_fit (r : Row) :
    32 * (r.geom.a + 1) ≤ 480 ∧ 32 * (r.geom.hp + 1) ≤ 480 := by
  cases r <;> decide

/-- Treehash height guard `3 <= height <= 14` holds for both XMSS and FORS trees. -/
theorem treehash_height_guard (r : Row) :
    3 ≤ r.geom.hp ∧ r.geom.hp ≤ 14 ∧ 3 ≤ r.geom.a ∧ r.geom.a ≤ 14 := by
  cases r <;> decide

/-- WOTS+ checksum never overflows 12 bits (3 hex digits): len1 * 15 < 2^12. -/
theorem wots_checksum_fits (r : Row) : r.geom.len1 * (w - 1) < 2 ^ (lgw * r.geom.len2) := by
  cases r <;> decide

/-- Signature fits the maximum 49,856-byte candidate buffer. -/
theorem sig_le_max (r : Row) : r.geom.sigBytes ≤ 49856 := by cases r <;> decide

/-- Signature layout offsets: FORS then d XMSS layers of (len + h') n bytes each. -/
theorem sig_layout (r : Row) :
    r.geom.sigBytes =
      r.geom.n + r.geom.k * (1 + r.geom.a) * r.geom.n +
        r.geom.d * ((r.geom.len + r.geom.hp) * r.geom.n) := by
  cases r <;> decide

/-! ### SHA-2 single-block padding bounds

  After the cached PK.seed block, F/H/T inputs are ADRSc (22 bytes) || payload.
  SHA-256 needs payload + 9 bytes (0x80 + 64-bit length) in one 64-byte block,
  i.e. 22 + payload < 56; SHA-512 needs 17 bytes in one 128-byte block. -/

/-- SHA-256 F for every n: 22 + n < 56 (one final block). -/
theorem sha256_F_single_block (r : Row) : 22 + r.geom.n < 56 := by
  cases r <;> decide

/-- SHA-256 H/T2 at n = 16: 22 + 2 * 16 < 56. -/
theorem sha256_H_single_block_n16 : 22 + 2 * 16 < 56 := by decide

/-- SHA-512 H/T2 at n in {24, 32}: 22 + 2n < 120 (and tighter, + 17 <= 128). -/
theorem sha512_H_single_block (r : Row) (hn : r.geom.n ≠ 16) :
    22 + 2 * r.geom.n < 120 ∧ 22 + 2 * r.geom.n + 17 ≤ 128 := by
  cases r <;> simp_all [Row.geom]

theorem sha256_F_pad_fits (n : Nat) (hn : n = 16 ∨ n = 24 ∨ n = 32) :
    22 + n + 9 ≤ 64 := by omega

theorem sha512_H_pad_fits (n : Nat) (hn : n = 24 ∨ n = 32) :
    22 + 2 * n < 120 ∧ 22 + 2 * n + 17 ≤ 128 := by omega

/-- Family-dispatched H block: SHA-256 for category 1, SHA-512 otherwise. -/
theorem sha2_H_single_block (r : Row) :
    (r.geom.n = 16 ∧ 22 + 2 * r.geom.n < 56) ∨ (r.geom.n ≠ 16 ∧ 22 + 2 * r.geom.n < 120) := by
  cases r <;> decide

end PqProofs.SlhDsaParams
