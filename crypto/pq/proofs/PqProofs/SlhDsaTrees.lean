/-
  PqProofs/SlhDsaTrees.lean

  Parametric Merkle / XMSS / FORS trees for FIPS 205 (SLH-DSA).

  Hashes are abstract: a tree is given by a leaf function and a tweakable node
  hash `H height index left right` (FIPS 205 sets ADRS tree height/index before
  every H call).  Correctness of signing/verification never needs collision
  resistance, so every theorem holds for *any* deterministic H.

  Part A  recursive node spec (FIPS 205 Alg. 9 xmss_node / Alg. 15 fors_node),
          authentication path, `rootFromAuth` (Alg. 11 / Alg. 17 loop, exactly as
          `slhRootFromAuth` in `src/slhdsa/trees.clvr`) and its completeness:
          rootFromAuth(leaf idx, authPath idx, idx, z) = node z (idx / 2^z) for ALL idx.
  Part B  generic frontier climb (one slot per level; `level == height` emits the root,
          `(index ^ 1) == target >> level` captures the auth node, even index parks,
          odd index hashes with the parked sibling) from any base level `lo`.
  Part B2 the live tiled `slhTreeHash` (default build `PQ_SLH_PROFILE = 0`):
          tileHeight = min(h, 5), low = tileHeight - 2, 2^(h - tileHeight) groups; each
          group fills a 2^tileHeight tile, captures auth levels < low in-tile, reduces
          in place in 4-wide batches, and climbs four level-`low` nodes.  Theorem
          `slhTreeHash_spec`: root = node h s, full auth path on all levels < h when the
          target is inside the subtree, auth buffer untouched otherwise.
  Part B3 `slhBuildTreeTable` heaps (slot 2^(h-l) - 1 + i = node l i) and
          `slhCachedAuth` (= FIPS auth path on every level).
  Part B4 part-job stitching: `slhForsPartJob` / `slhXmssPartJob` rows joined by
          `slhReduceParts` (`slhJoinFors` / `slhJoinXmss`) = full root and auth path.
          Instances: tile/part geometry of all 12 parameter sets, XMSS / FORS / part /
          small-FORS (`slhForsSmallTrees`) correctness at the live geometry.
  Part C  d-layer hypertree sign-then-verify completeness; cached-top-layer signing
          serialises exactly ht_sign, with the cache built from heap tables (validity
          proved, not assumed).
  Part D  the hypertree instantiated with WOTS+ leaves (SlhDsaWots) and FIPS 205 digit
          vectors (SlhDsaEncoding) for every approved parameter set.
  Part E  `slhNodeDiff` / `slhJobDiff` release checks and primary/twin detection.

  Modelled build: `PQ_SLH_PROFILE = 0` (`PQ_SLH_M5` on, `PQ_SLH_ZEN5` / `PQ_SLH_WASM`
  off).  Leaf generation is abstract (`leaf i`): every batched leaf generator (4-lane,
  M5 3-lane SHAKE, narrow 8-lane SHA-256) is assumed to put leaf start + k into tile
  slot k; for the SHA2-192/256 sets the in-tile level reduction is the M5 SHA-512
  `reduceLevel` kernel, assumed to write the same parents as the generic 4-wide loop
  modelled here.  The Zen5 and Wasm paths are not modelled.
-/

import PqProofs.SlhDsaWots

namespace PqProofs.SlhDsaTrees

/-! ### Arithmetic helpers -/

theorem xor_one_even (m : Nat) : (2 * m) ^^^ 1 = 2 * m + 1 := by
  have hd : ((2 * m) ^^^ 1) / 2 = m := by
    rw [Nat.xor_div_two]; simp
  have hm : ((2 * m) ^^^ 1) % 2 = 1 := by
    rw [Nat.xor_mod_two_eq_one]; omega
  have := Nat.div_add_mod ((2 * m) ^^^ 1) 2
  omega

theorem xor_one_odd (m : Nat) : (2 * m + 1) ^^^ 1 = 2 * m := by
  have hd : ((2 * m + 1) ^^^ 1) / 2 = m := by
    rw [Nat.xor_div_two]
    have h1 : (2 * m + 1) / 2 = m := by omega
    simp [h1]
  have hm : ((2 * m + 1) ^^^ 1) % 2 = 0 := by
    have h := (@Nat.xor_mod_two_eq_one (2 * m + 1) 1)
    have : ¬ (((2 * m + 1) ^^^ 1) % 2 = 1) := by rw [h]; omega
    omega
  have := Nat.div_add_mod ((2 * m + 1) ^^^ 1) 2
  omega

/-- Sibling index: `q ^^^ 1` flips the low bit. -/
theorem xor_one_eq (q : Nat) : q ^^^ 1 = if q % 2 = 0 then q + 1 else q - 1 := by
  have hq := Nat.div_add_mod q 2
  split
  · have : q = 2 * (q / 2) := by omega
    conv => lhs; rw [this]
    rw [xor_one_even]; omega
  · have : q = 2 * (q / 2) + 1 := by omega
    conv => lhs; rw [this]
    rw [xor_one_odd]; omega

theorem div_two_pow_succ (x l : Nat) : x / 2 ^ (l + 1) = x / 2 ^ l / 2 := by
  rw [Nat.div_div_eq_div_mul, Nat.pow_succ]

/-! ### Part A: recursive Merkle node and authentication paths -/

section Merkle

variable {α : Type} (leaf : Nat → α) (H : Nat → Nat → α → α → α)

/-- FIPS 205 xmss_node / fors_node: node at height z and index i. -/
def node : Nat → Nat → α
  | 0, i => leaf i
  | z + 1, i => H (z + 1) i (node z (2 * i)) (node z (2 * i + 1))

/-- Authentication path entry at height j for leaf `idx`: the sibling node. -/
def authPath (idx j : Nat) : α := node leaf H j ((idx / 2 ^ j) ^^^ 1)

/-- `slhRootFromAuth`: climb l levels from `start` (leaf index `idx`) using `auth`. -/
def rootFromAuth (auth : Nat → α) (start : α) (idx : Nat) : Nat → α
  | 0 => start
  | l + 1 =>
    let nd := rootFromAuth auth start idx l
    let index := idx / 2 ^ l
    if index % 2 = 0 then H (l + 1) (index / 2) nd (auth l)
    else H (l + 1) (index / 2) (auth l) nd

theorem node_succ (z i : Nat) :
    node leaf H (z + 1) i = H (z + 1) i (node leaf H z (2 * i)) (node leaf H z (2 * i + 1)) := rfl

/-- Authentication-path completeness at every intermediate level, for every leaf index. -/
theorem rootFromAuth_authPath (idx l : Nat) :
    rootFromAuth H (authPath leaf H idx) (leaf idx) idx l = node leaf H l (idx / 2 ^ l) := by
  induction l with
  | zero => simp [rootFromAuth, node]
  | succ l ih =>
    simp only [rootFromAuth, ih, authPath]
    rw [div_two_pow_succ]
    generalize idx / 2 ^ l = q
    obtain ⟨m, hm⟩ : ∃ m, q = 2 * m ∨ q = 2 * m + 1 := ⟨q / 2, by omega⟩
    rcases hm with rfl | rfl
    · have h1 : 2 * m / 2 = m := by omega
      have h2 : 2 * m % 2 = 0 := by omega
      simp only [h1, h2, xor_one_even, ↓reduceIte]
      rfl
    · have h1 : (2 * m + 1) / 2 = m := by omega
      have h2 : ¬ ((2 * m + 1) % 2 = 0) := by omega
      simp only [h1, h2, xor_one_odd, ↓reduceIte]
      rfl

/-- XMSS completeness: for idx < 2^h the recovered root is the tree root node h 0. -/
theorem xmss_rootFromAuth_complete (h idx : Nat) (hidx : idx < 2 ^ h) :
    rootFromAuth H (authPath leaf H idx) (leaf idx) idx h = node leaf H h 0 := by
  rw [rootFromAuth_authPath, Nat.div_eq_of_lt hidx]

/-- FORS completeness: leaf `t * 2^a + i` of the global forest recovers root of tree t. -/
theorem fors_rootFromAuth_complete (a t i : Nat) (hi : i < 2 ^ a) :
    rootFromAuth H (authPath leaf H (t * 2 ^ a + i)) (leaf (t * 2 ^ a + i)) (t * 2 ^ a + i) a =
      node leaf H a t := by
  rw [rootFromAuth_authPath]
  have hp : 0 < 2 ^ a := Nat.two_pow_pos a
  rw [Nat.mul_comm, Nat.mul_add_div hp, Nat.div_eq_of_lt hi, Nat.add_zero]

/-- The authentication path of any leaf, verified against any candidate, is unique:
    a mismatched root can only come from a mismatched leaf/auth/H input. -/
theorem rootFromAuth_congr (auth1 auth2 : Nat → α) (s : α) (idx l : Nat)
    (h : ∀ j, j < l → auth1 j = auth2 j) :
    rootFromAuth H auth1 s idx l = rootFromAuth H auth2 s idx l := by
  induction l with
  | zero => rfl
  | succ l ih =>
    simp only [rootFromAuth]
    rw [ih (fun j hj => h j (by omega)), h l (by omega)]

end Merkle

/-! ### Part B: single-pass streaming treehash (frontier array, `slhTreeHash`) -/

section Treehash

variable {α : Type}

/-- Treehash state: frontier slots (one per level), captured auth nodes, emitted root. -/
structure THState (α : Type) where
  stack : Nat → α
  auth : Nat → α
  root : α

def upd (f : Nat → α) (k : Nat) (v : α) : Nat → α := fun j => if j = k then v else f j

variable (H : Nat → Nat → α → α → α) (h target : Nat)

/-- One climb of the inner `for level in low ..= height` loop of `slhTreeHash`:
    emit at the top, capture an auth node, park an even node, or hash an odd
    node with its parked left sibling and continue one level up. -/
def climb : Nat → Nat → Nat → α → THState α → THState α
  | 0, _, _, _, st => st
  | f + 1, level, index, nd, st =>
    if level = h then { st with root := nd }
    else
      let st1 := if index ^^^ 1 = target >>> level then { st with auth := upd st.auth level nd }
                 else st
      if index &&& 1 = 0 then { st1 with stack := upd st1.stack level nd }
      else climb f (level + 1) (index >>> 1) (H (level + 1) (index >>> 1) (st1.stack level) nd) st1

/-- Climb from `level` with exactly the fuel of the code's level loop. -/
def climbFrom (level index : Nat) (nd : α) (st : THState α) : THState α :=
  climb H h target (h + 1 - level) level index nd st

variable (leaf : Nat → α) (lo : Nat)

/-- Linear single pass: feed `count` consecutive base nodes (level `lo`) from `base`. -/
def runLinear (base : Nat) : Nat → THState α → THState α
  | 0, st => st
  | c + 1, st =>
    climbFrom H h target lo (base + c) (node leaf H lo (base + c)) (runLinear base c st)

/-- The same pass, grouped by aligned subtree of height `lo + z` and index s. -/
def runTree : Nat → Nat → THState α → THState α
  | 0, s, st => climbFrom H h target lo s (node leaf H lo s) st
  | z + 1, s, st => runTree z (2 * s + 1) (runTree z (2 * s) st)

/-- Capture the spec auth path on levels [lo, z) iff target lies in subtree (z, s). -/
def authFill (z s : Nat) (st : THState α) : THState α :=
  { st with auth := fun b =>
      if lo ≤ b ∧ b < z ∧ target / 2 ^ z = s then node leaf H b ((target / 2 ^ b) ^^^ 1)
      else st.auth b }

/-- States agree except possibly on dead frontier slots strictly below level z. -/
def Agree (z : Nat) (s1 s2 : THState α) : Prop :=
  (∀ b, z ≤ b → s1.stack b = s2.stack b) ∧ s1.auth = s2.auth ∧ s1.root = s2.root

theorem Agree.refl (z : Nat) (s : THState α) : Agree z s s := ⟨fun _ _ => rfl, rfl, rfl⟩

theorem Agree.trans {z : Nat} {s1 s2 s3 : THState α} (h1 : Agree z s1 s2) (h2 : Agree z s2 s3) :
    Agree z s1 s3 :=
  ⟨fun b hb => (h1.1 b hb).trans (h2.1 b hb), h1.2.1.trans h2.2.1, h1.2.2.trans h2.2.2⟩

theorem Agree.mono {z z' : Nat} {s1 s2 : THState α} (h1 : Agree z s1 s2) (hz : z ≤ z') :
    Agree z' s1 s2 :=
  ⟨fun b hb => h1.1 b (by omega), h1.2.1, h1.2.2⟩

theorem climb_congr (f level index : Nat) (nd : α) (z : Nat) (s1 s2 : THState α)
    (hz : z ≤ level) (hs : Agree z s1 s2) :
    Agree z (climb H h target f level index nd s1) (climb H h target f level index nd s2) := by
  induction f generalizing level index nd s1 s2 with
  | zero => exact hs
  | succ f ih =>
    obtain ⟨hst, hau, hro⟩ := hs
    by_cases hl : level = h
    · simp only [climb, hl, ↓reduceIte]; exact ⟨hst, hau, rfl⟩
    · have hstu : ∀ b, z ≤ b → upd s1.stack level nd b = upd s2.stack level nd b := by
        intro b hb; simp only [upd]; split
        · rfl
        · exact hst b hb
      by_cases hc : index ^^^ 1 = target >>> level
      · by_cases he : index &&& 1 = 0
        · simp only [climb, hl, hc, he, ↓reduceIte]
          exact ⟨hstu, by rw [hau], hro⟩
        · simp only [climb, hl, hc, he, ↓reduceIte]
          rw [hst level hz]
          exact ih _ _ _ _ _ (by omega) ⟨hst, by rw [hau], hro⟩
      · by_cases he : index &&& 1 = 0
        · simp only [climb, hl, hc, he, ↓reduceIte]
          exact ⟨hstu, hau, hro⟩
        · simp only [climb, hl, hc, he, ↓reduceIte]
          rw [hst level hz]
          exact ih _ _ _ _ _ (by omega) ⟨hst, hau, hro⟩

theorem authFill_congr (z s : Nat) (zz : Nat) (s1 s2 : THState α) (hs : Agree zz s1 s2) :
    Agree zz (authFill H target leaf lo z s s1) (authFill H target leaf lo z s s2) := by
  obtain ⟨hst, hau, hro⟩ := hs
  refine ⟨hst, ?_, hro⟩
  simp only [authFill, hau]

theorem runLinear_add (base a b : Nat) (st : THState α) :
    runLinear H h target leaf lo base (a + b) st =
      runLinear H h target leaf lo (base + a) b (runLinear H h target leaf lo base a st) := by
  induction b with
  | zero => rfl
  | succ b ih =>
    rw [← Nat.add_assoc, runLinear, ih, runLinear, Nat.add_assoc]

/-- The linear single pass over 2^z base nodes equals the grouped subtree pass. -/
theorem runLinear_eq_runTree (z s : Nat) (st : THState α) :
    runLinear H h target leaf lo (s * 2 ^ z) (2 ^ z) st = runTree H h target leaf lo z s st := by
  induction z generalizing s st with
  | zero => simp [runLinear, runTree]
  | succ z ih =>
    have h2 : 2 ^ (z + 1) = 2 ^ z + 2 ^ z := by rw [Nat.pow_succ]; omega
    rw [h2, runLinear_add]
    have hb1 : s * (2 ^ z + 2 ^ z) = 2 * s * 2 ^ z := by
      rw [Nat.mul_add, Nat.two_mul, Nat.add_mul]
    have hb2 : s * (2 ^ z + 2 ^ z) + 2 ^ z = (2 * s + 1) * 2 ^ z := by
      rw [hb1, Nat.add_mul, Nat.one_mul]
    rw [hb2, hb1, ih, ih]
    rfl

/-- Auth capture performed by one climb step. -/
def capture (Z q : Nat) (nd : α) (S : THState α) : THState α :=
  { S with auth := if q ^^^ 1 = target / 2 ^ Z then upd S.auth Z nd else S.auth }

theorem climbFrom_even (Z q : Nat) (nd : α) (S : THState α) (hZ : Z < h) (hq : q % 2 = 0) :
    climbFrom H h target Z q nd S =
      { stack := upd S.stack Z nd, auth := (capture target Z q nd S).auth, root := S.root } := by
  have hf : h + 1 - Z = (h - Z) + 1 := by omega
  have hZne : ¬ Z = h := by omega
  have hev : q &&& 1 = 0 := by rw [Nat.and_one_is_mod]; exact hq
  unfold climbFrom capture
  rw [hf]
  simp only [climb, hZne, hev, ↓reduceIte, Nat.shiftRight_eq_div_pow]
  by_cases hc : q ^^^ 1 = target / 2 ^ Z <;> simp [hc]

theorem climbFrom_odd (Z q : Nat) (nd : α) (S : THState α) (hZ : Z < h) (hq : q % 2 = 1) :
    climbFrom H h target Z q nd S =
      climbFrom H h target (Z + 1) (q / 2) (H (Z + 1) (q / 2) (S.stack Z) nd)
        (capture target Z q nd S) := by
  have hf : h + 1 - Z = (h - Z) + 1 := by omega
  have hf' : h + 1 - (Z + 1) = h - Z := by omega
  have hZne : ¬ Z = h := by omega
  have hod : ¬ q &&& 1 = 0 := by rw [Nat.and_one_is_mod]; omega
  unfold climbFrom capture
  rw [hf, hf']
  simp only [climb, hZne, hod, ↓reduceIte, Nat.shiftRight_eq_div_pow, Nat.pow_one]
  by_cases hc : q ^^^ 1 = target / 2 ^ Z <;> simp [hc]

/-- One parked-even then hashed-odd step: the two children of (Z+1, s) at level Z
    combine into the parent and continue as a single climb from level Z+1. -/
theorem climb_pair (Z s : Nat) (st : THState α) (hZ : Z < h) (hlo : lo ≤ Z) :
    Agree (Z + 1)
      (climbFrom H h target Z (2 * s + 1) (node leaf H Z (2 * s + 1))
        (authFill H target leaf lo Z (2 * s + 1)
          (climbFrom H h target Z (2 * s) (node leaf H Z (2 * s))
            (authFill H target leaf lo Z (2 * s) st))))
      (climbFrom H h target (Z + 1) s (node leaf H (Z + 1) s)
        (authFill H target leaf lo (Z + 1) s st)) := by
  rw [climbFrom_even H h target Z (2 * s) _ _ hZ (by omega)]
  rw [climbFrom_odd H h target Z (2 * s + 1) _ _ hZ (by omega)]
  have hs2 : (2 * s + 1) / 2 = s := by omega
  rw [hs2]
  have hpar : H (Z + 1) s
      ((authFill H target leaf lo Z (2 * s + 1)
        { stack := upd (authFill H target leaf lo Z (2 * s) st).stack Z (node leaf H Z (2 * s)),
          auth := (capture target Z (2 * s) (node leaf H Z (2 * s))
            (authFill H target leaf lo Z (2 * s) st)).auth,
          root := (authFill H target leaf lo Z (2 * s) st).root }).stack Z)
      (node leaf H Z (2 * s + 1)) = node leaf H (Z + 1) s := by
    simp only [authFill, upd, ↓reduceIte]; rfl
  rw [hpar]
  apply climb_congr H h target _ (Z + 1) s _ (Z + 1) _ _ (Nat.le_refl _)
  refine ⟨?_, ?_, rfl⟩
  · intro b hb
    have hbZ : ¬ b = Z := by omega
    simp only [capture, authFill, upd, hbZ, ↓reduceIte]
  · funext b
    have hdiv : target / 2 ^ (Z + 1) = target / 2 ^ Z / 2 := div_two_pow_succ target Z
    simp only [capture, authFill, hdiv, xor_one_even, xor_one_odd]
    by_cases hbZ : b = Z
    · subst hbZ
      have hlt : ¬ b < b := Nat.lt_irrefl b
      have hlt1 : b < b + 1 := by omega
      by_cases h1 : target / 2 ^ b = 2 * s + 1
      · have hq : (2 * s + 1) / 2 = s := by omega
        simp [upd, xor_one_odd, h1, hq, hlo, hlt]
      · have h1' : ¬ 2 * s + 1 = target / 2 ^ b := fun e => h1 e.symm
        by_cases h0 : target / 2 ^ b = 2 * s
        · have hq : 2 * s / 2 = s := by omega
          simp [upd, xor_one_even, h0, hq, hlo]
        · have h0' : ¬ 2 * s = target / 2 ^ b := fun e => h0 e.symm
          have hq : ¬ target / 2 ^ b / 2 = s := by omega
          simp [h0, h1, h0', h1', hq, hlt]
    · by_cases hbl : lo ≤ b ∧ b < Z
      · have hlt : b < Z + 1 := by omega
        by_cases h1 : target / 2 ^ Z = 2 * s + 1
        · have hq : (2 * s + 1) / 2 = s := by omega
          simp [hbl, h1, hq, hlt]
        · have h1' : ¬ 2 * s + 1 = target / 2 ^ Z := fun e => h1 e.symm
          by_cases h0 : target / 2 ^ Z = 2 * s
          · have hq : 2 * s / 2 = s := by omega
            simp [upd, hbZ, hbl, h0, hq, hlt]
          · have h0' : ¬ 2 * s = target / 2 ^ Z := fun e => h0 e.symm
            have hq : ¬ target / 2 ^ Z / 2 = s := by omega
            simp [hbl, h0, h1, h0', h1', hq]
      · have hc0 : ∀ P : Prop, ¬ (lo ≤ b ∧ b < Z ∧ P) := fun P hh => hbl ⟨hh.1, hh.2.1⟩
        have hc1 : ∀ P : Prop, ¬ (lo ≤ b ∧ b < Z + 1 ∧ P) := fun P hh => hbl ⟨hh.1, by omega⟩
        simp only [hc1, ↓reduceIte]
        split <;> split <;> simp [upd, hbZ, hc0]

/-- Subtree induction: streaming all base nodes of the aligned subtree (lo + z, s)
    is, up to dead frontier slots below level lo + z, the same as capturing that
    subtree's auth nodes and climbing its root as a single node. -/
theorem runTree_agree (z s : Nat) (st : THState α) (hz : lo + z ≤ h) :
    Agree (lo + z) (runTree H h target leaf lo z s st)
      (climbFrom H h target (lo + z) s (node leaf H (lo + z) s)
        (authFill H target leaf lo (lo + z) s st)) := by
  induction z generalizing s st with
  | zero =>
    have hfill : authFill H target leaf lo (lo + 0) s st = st := by
      have hc : ∀ b, ¬ (lo ≤ b ∧ b < lo + 0 ∧ target / 2 ^ (lo + 0) = s) := by
        intro b hb; omega
      cases st
      simp only [authFill, hc, ↓reduceIte]
    rw [hfill]
    exact Agree.refl _ _
  | succ z ih =>
    have h1 := ih (2 * s) st (by omega)
    have h2 := ih (2 * s + 1) (runTree H h target leaf lo z (2 * s) st) (by omega)
    have hc := climb_congr H h target (h + 1 - (lo + z)) (lo + z) (2 * s + 1)
      (node leaf H (lo + z) (2 * s + 1)) (lo + z) _ _ (Nat.le_refl _)
      (authFill_congr H target leaf lo (lo + z) (2 * s + 1) (lo + z) _ _ h1)
    have hp := climb_pair H h target leaf lo (lo + z) s st (by omega) (by omega)
    exact ((h2.trans hc).mono (by omega)).trans hp

theorem climbFrom_top (s : Nat) (nd : α) (S : THState α) :
    climbFrom H h target h s nd S = { S with root := nd } := by
  unfold climbFrom
  rw [show h + 1 - h = 0 + 1 by omega]
  simp [climb]

/-- **Frontier-climb theorem.**  Streaming the 2^(h - lo) base nodes of the aligned
    subtree (h, s) through the frontier climb (the part of `slhTreeHash` above the tile
    level `low`; Part B2 composes it with the tiles) emits the
    recursive Merkle root `node h s`, and, when the target leaf lies in that
    subtree, captures exactly the recursive authentication path on every level
    lo <= b < h.  The frontier uses one slot per level (O(h) memory). -/
theorem treehash_spec (s : Nat) (st0 : THState α) (hlo : lo ≤ h) :
    (runLinear H h target leaf lo (s * 2 ^ (h - lo)) (2 ^ (h - lo)) st0).root = node leaf H h s ∧
    (target / 2 ^ h = s → ∀ b, lo ≤ b → b < h →
      (runLinear H h target leaf lo (s * 2 ^ (h - lo)) (2 ^ (h - lo)) st0).auth b =
        authPath leaf H target b) := by
  rw [runLinear_eq_runTree]
  have hA := runTree_agree H h target leaf lo (h - lo) s st0 (by omega)
  have hh : lo + (h - lo) = h := by omega
  rw [hh, climbFrom_top] at hA
  obtain ⟨_, hau, hro⟩ := hA
  refine ⟨hro, ?_⟩
  intro hts b hb1 hb2
  rw [hau]
  simp [authFill, hb1, hb2, hts, authPath]

/-- The frontier never writes a slot above level h - 1: one slot per level suffices. -/
theorem climb_stack_above (f level index : Nat) (nd : α) (st : THState α) (b : Nat)
    (hlv : level ≤ h) (hb : h < b) :
    (climb H h target f level index nd st).stack b = st.stack b := by
  induction f generalizing level index nd st with
  | zero => rfl
  | succ f ih =>
    have hne : ¬ b = level := by omega
    by_cases hl : level = h
    · simp only [climb, hl, ↓reduceIte]
    · by_cases hc : index ^^^ 1 = target >>> level <;> by_cases he : index &&& 1 = 0
      · simp only [climb, hl, hc, he, ↓reduceIte, upd, hne]
      · simp only [climb, hl, hc, he, ↓reduceIte]
        rw [ih (level + 1) _ _ _ (by omega)]
      · simp only [climb, hl, hc, he, ↓reduceIte, upd, hne]
      · simp only [climb, hl, hc, he, ↓reduceIte]
        rw [ih (level + 1) _ _ _ (by omega)]

end Treehash

/-! ### Part B2: the live tiled `slhTreeHash` (trees.clvr, default build `PQ_SLH_PROFILE = 0`)

`slhTreeHash` does not stream single leaves.  With tileHeight = min(height, 5) and
low = tileHeight - 2 it processes 2^(height - tileHeight) aligned tiles of
2^tileHeight leaves.  Per tile it (1) reduces `low` levels in place, four parents per
batch, capturing the authentication node of each of those levels from the tile, and
(2) pushes the four remaining level-`low` nodes through the frontier climb
(`climb` above) starting at level `low`.  We prove the tiled pass emits the recursive
root and the full authentication path for every height >= 2 (the kernel requires
3 <= height <= 14), and leaves the authentication buffer untouched when the target
leaf is outside the tree. -/

section Tiled

variable {α : Type}

theorem mul_pow_div (m a b : Nat) (hb : b ≤ a) : m * 2 ^ a / 2 ^ b = m * 2 ^ (a - b) := by
  have e : 2 ^ a = 2 ^ (a - b) * 2 ^ b := by rw [← Nat.pow_add, Nat.sub_add_cancel hb]
  rw [e, ← Nat.mul_assoc, Nat.mul_div_cancel _ (Nat.two_pow_pos b)]

theorem div_eq_iff_range (x m K : Nat) (hK : 0 < K) : x / K = m ↔ m * K ≤ x ∧ x < m * K + K := by
  constructor
  · intro h
    refine ⟨(Nat.le_div_iff_mul_le hK).1 (by omega), ?_⟩
    have := (Nat.div_lt_iff_lt_mul hK).1 (show x / K < m + 1 by omega)
    rw [Nat.succ_mul] at this
    exact this
  · rintro ⟨h1, h2⟩
    have a := (Nat.le_div_iff_mul_le hK).2 h1
    have b := (Nat.div_lt_iff_lt_mul hK).2 (show x < (m + 1) * K by rw [Nat.succ_mul]; exact h2)
    omega

/-- Agreement on frontier, root and every auth level >= lo. -/
def AgreeHi (lo : Nat) (s1 s2 : THState α) : Prop :=
  s1.stack = s2.stack ∧ s1.root = s2.root ∧ ∀ b, lo ≤ b → s1.auth b = s2.auth b

theorem AgreeHi.trans {lo : Nat} {s1 s2 s3 : THState α} (h1 : AgreeHi lo s1 s2)
    (h2 : AgreeHi lo s2 s3) : AgreeHi lo s1 s3 :=
  ⟨h1.1.trans h2.1, h1.2.1.trans h2.2.1, fun b hb => (h1.2.2 b hb).trans (h2.2.2 b hb)⟩

/-- A climb from `level` never writes an auth slot below `level`. -/
theorem climb_auth_below (H : Nat → Nat → α → α → α) (h target f level index : Nat) (nd : α)
    (st : THState α) (b : Nat) (hb : b < level) :
    (climb H h target f level index nd st).auth b = st.auth b := by
  induction f generalizing level index nd st with
  | zero => rfl
  | succ f ih =>
    have hne : ¬ b = level := by omega
    by_cases hl : level = h
    · simp only [climb, hl, ↓reduceIte]
    · by_cases hc : index ^^^ 1 = target >>> level <;> by_cases he : index &&& 1 = 0
      · simp only [climb, hl, hc, he, ↓reduceIte, upd, hne]
      · simp only [climb, hl, hc, he, ↓reduceIte]
        rw [ih (level + 1) _ _ _ (by omega)]
        simp [upd, hne]
      · simp only [climb, hl, hc, he, ↓reduceIte]
      · simp only [climb, hl, hc, he, ↓reduceIte]
        rw [ih (level + 1) _ _ _ (by omega)]

theorem climb_agreeHi (H : Nat → Nat → α → α → α) (h target lo f level index : Nat) (nd : α)
    (s1 s2 : THState α) (hlv : lo ≤ level) (hs : AgreeHi lo s1 s2) :
    AgreeHi lo (climb H h target f level index nd s1) (climb H h target f level index nd s2) := by
  induction f generalizing level index nd s1 s2 with
  | zero => exact hs
  | succ f ih =>
    obtain ⟨hst, hro, hau⟩ := hs
    by_cases hl : level = h
    · simp only [climb, hl, ↓reduceIte]; exact ⟨hst, rfl, hau⟩
    · have hau' : ∀ b, lo ≤ b → upd s1.auth level nd b = upd s2.auth level nd b := by
        intro b hb; simp only [upd]; split
        · rfl
        · exact hau b hb
      by_cases hc : index ^^^ 1 = target >>> level <;> by_cases he : index &&& 1 = 0
      · simp only [climb, hl, hc, he, ↓reduceIte]
        exact ⟨by rw [hst], hro, hau'⟩
      · simp only [climb, hl, hc, he, ↓reduceIte]
        rw [hst]
        exact ih _ _ _ _ _ (by omega) ⟨rfl, hro, hau'⟩
      · simp only [climb, hl, hc, he, ↓reduceIte]
        exact ⟨by rw [hst], hro, hau⟩
      · simp only [climb, hl, hc, he, ↓reduceIte]
        rw [hst]
        exact ih _ _ _ _ _ (by omega) ⟨hst, hro, hau⟩

theorem runLinear_agreeHi (H : Nat → Nat → α → α → α) (h target : Nat) (leaf : Nat → α)
    (lo base count : Nat) (s1 s2 : THState α) (hs : AgreeHi lo s1 s2) :
    AgreeHi lo (runLinear H h target leaf lo base count s1)
      (runLinear H h target leaf lo base count s2) := by
  induction count with
  | zero => exact hs
  | succ c ih =>
    simp only [runLinear, climbFrom]
    exact climb_agreeHi H h target lo _ lo _ _ _ _ (Nat.le_refl _) ih

theorem runLinear_auth_below (H : Nat → Nat → α → α → α) (h target : Nat) (leaf : Nat → α)
    (lo base count : Nat) (st : THState α) (b : Nat) (hb : b < lo) :
    (runLinear H h target leaf lo base count st).auth b = st.auth b := by
  induction count with
  | zero => rfl
  | succ c ih =>
    simp only [runLinear, climbFrom]
    rw [climb_auth_below H h target _ lo _ _ _ b hb, ih]

/-- Frame: when the target leaf is outside the subtree, the single pass leaves the
    authentication buffer untouched. -/
theorem treehash_frame (H : Nat → Nat → α → α → α) (h target : Nat) (leaf : Nat → α) (lo s : Nat)
    (st0 : THState α) (hlo : lo ≤ h) (hts : target / 2 ^ h ≠ s) :
    (runLinear H h target leaf lo (s * 2 ^ (h - lo)) (2 ^ (h - lo)) st0).auth = st0.auth := by
  rw [runLinear_eq_runTree]
  have hA := runTree_agree H h target leaf lo (h - lo) s st0 (by omega)
  have hh : lo + (h - lo) = h := by omega
  rw [hh, climbFrom_top] at hA
  obtain ⟨_, hau, _⟩ := hA
  rw [hau]
  funext b
  simp [authFill, hts]

/-- In-place reduction of `B` batches of width `w`: batch b reads slots 2j, 2j + 1 for
    j in [w b, w b + w) and then writes parent `P j` into slot j.  This is the tile
    loop of `slhTreeHash` (trees.clvr, w = 4) and the root loop of
    `slhReduceParts` (jobs.clvr, w = 1). -/
def reduceInPlace (w : Nat) (P : Nat → α → α → α) (tile : Nat → α) : Nat → Nat → α
  | 0 => tile
  | B + 1 => fun j =>
    if w * B ≤ j ∧ j < w * B + w then
      P j (reduceInPlace w P tile B (2 * j)) (reduceInPlace w P tile B (2 * j + 1))
    else reduceInPlace w P tile B j

/-- In-place reduction is safe: no batch reads a slot an earlier batch overwrote. -/
theorem reduceInPlace_spec (w : Nat) (P : Nat → α → α → α) (tile : Nat → α) (B j : Nat) :
    reduceInPlace w P tile B j =
      if j < w * B then P j (tile (2 * j)) (tile (2 * j + 1)) else tile j := by
  induction B generalizing j with
  | zero => simp [reduceInPlace]
  | succ B ih =>
    simp only [reduceInPlace]
    rw [Nat.mul_succ]
    by_cases hj : w * B ≤ j ∧ j < w * B + w
    · rw [ite_eq_left_of_eq_true _ _ (eq_true hj), ih, ih]
      have h1 : ¬ 2 * j < w * B := by omega
      have h2 : ¬ 2 * j + 1 < w * B := by omega
      have h3 : j < w * B + w := hj.2
      simp only [h1, h2, h3, ↓reduceIte]
    · rw [ite_eq_right_of_eq_false _ _ (eq_false hj), ih]
      by_cases h : j < w * B
      · have h3 : j < w * B + w := by omega
        simp only [h, h3, ↓reduceIte]
      · have h3 : ¬ j < w * B + w := by omega
        simp only [h, h3, ↓reduceIte]

/-- Tile contents of the group starting at leaf `start` after `lv` in-tile levels: level 0
    holds the 2^tH leaves; level lv + 1 is the in-place reduction with parent index
    (firstChild >> 1) + j, firstChild = start >> lv, over parents / 4 batches,
    parents = leaves >> (lv + 1). -/
def tileAt (H : Nat → Nat → α → α → α) (leaf : Nat → α) (tH start : Nat) : Nat → Nat → α
  | 0 => fun j => leaf (start + j)
  | lv + 1 => reduceInPlace 4 (fun j => H (lv + 1) (start / 2 ^ lv / 2 + j))
      (tileAt H leaf tH start lv) (2 ^ tH / 2 ^ (lv + 1) / 4)

/-- The tile at level lv holds the recursive Merkle nodes of the aligned tile. -/
theorem tileAt_spec (H : Nat → Nat → α → α → α) (leaf : Nat → α) (tH m lv : Nat)
    (hlv : lv + 2 ≤ tH) :
    ∀ j, j < 2 ^ (tH - lv) →
      tileAt H leaf tH (m * 2 ^ tH) lv j = node leaf H lv (m * 2 ^ (tH - lv) + j) := by
  induction lv with
  | zero => intro j _; simp [tileAt, node]
  | succ lv ih =>
    intro j hj
    have ih' := ih (by omega)
    have e1 : 2 ^ (tH - lv) = 2 * 2 ^ (tH - (lv + 1)) := by
      rw [show tH - lv = (tH - (lv + 1)) + 1 by omega, Nat.pow_succ, Nat.mul_comm]
    have e2 : 2 ^ (tH - (lv + 1)) = 4 * 2 ^ (tH - (lv + 3)) := by
      rw [show tH - (lv + 1) = (tH - (lv + 3)) + 2 by omega, Nat.pow_add]
      simp [Nat.mul_comm]
    have hP : 4 * (2 ^ tH / 2 ^ (lv + 1) / 4) = 2 ^ (tH - (lv + 1)) := by
      rw [Nat.pow_div (by omega) (by decide), e2, Nat.mul_div_cancel_left _ (by decide)]
    have hS : m * 2 ^ tH / 2 ^ lv / 2 = m * 2 ^ (tH - (lv + 1)) := by
      rw [mul_pow_div m tH lv (by omega), e1, ← Nat.mul_assoc, Nat.mul_comm m 2, Nat.mul_assoc,
        Nat.mul_div_cancel_left _ (by decide)]
    simp only [tileAt]
    rw [reduceInPlace_spec, hP]
    simp only [hj, ↓reduceIte]
    rw [ih' (2 * j) (by omega), ih' (2 * j + 1) (by omega), hS, e1]
    have hx : m * (2 * 2 ^ (tH - (lv + 1))) + 2 * j = 2 * (m * 2 ^ (tH - (lv + 1)) + j) := by
      rw [Nat.mul_add, Nat.mul_left_comm]
    rw [← Nat.add_assoc, hx]
    rfl

/-- In-tile authentication capture at level lv (trees.clvr): sibling =
    (target >> lv) ^ 1, local = sibling - firstChild; the tile node is stored when
    sibling >= firstChild, local < 32 and local < 2 * parents. -/
def tileCapture (H : Nat → Nat → α → α → α) (leaf : Nat → α) (target tH start lv : Nat)
    (st : THState α) : THState α :=
  if start / 2 ^ lv ≤ (target / 2 ^ lv) ^^^ 1 ∧ ((target / 2 ^ lv) ^^^ 1) - start / 2 ^ lv < 32 ∧
      ((target / 2 ^ lv) ^^^ 1) - start / 2 ^ lv < 2 * (2 ^ tH / 2 ^ (lv + 1)) then
    { st with
      auth := upd st.auth lv (tileAt H leaf tH start lv (((target / 2 ^ lv) ^^^ 1) - start / 2 ^ lv)) }
  else st

/-- The in-tile capture writes exactly the FIPS authentication node when the target leaf
    lies in the tile, and nothing otherwise. -/
theorem tileCapture_spec (H : Nat → Nat → α → α → α) (leaf : Nat → α) (target tH m lv : Nat)
    (st : THState α) (hlv : lv + 2 ≤ tH) (htH : tH ≤ 5) :
    tileCapture H leaf target tH (m * 2 ^ tH) lv st =
      if target / 2 ^ tH = m then { st with auth := upd st.auth lv (authPath leaf H target lv) }
      else st := by
  have hF : m * 2 ^ tH / 2 ^ lv = m * 2 ^ (tH - lv) := mul_pow_div m tH lv (by omega)
  have hK2 : 2 ^ (tH - lv) = 2 * 2 ^ (tH - lv - 1) := by
    rw [show tH - lv = (tH - lv - 1) + 1 by omega, Nat.pow_succ, Nat.mul_comm]; rfl
  have hpar : 2 * (2 ^ tH / 2 ^ (lv + 1)) = 2 ^ (tH - lv) := by
    rw [Nat.pow_div (by omega) (by decide), hK2]; congr 2
  have hK32 : 2 ^ (tH - lv) ≤ 32 :=
    Nat.le_trans (Nat.pow_le_pow_right (by decide) (show tH - lv ≤ 5 by omega)) (by decide)
  have hKpos : 0 < 2 ^ (tH - lv) := Nat.two_pow_pos _
  have hdiv : target / 2 ^ tH = target / 2 ^ lv / 2 ^ (tH - lv) := by
    rw [Nat.div_div_eq_div_mul, ← Nat.pow_add, Nat.add_sub_cancel' (by omega)]
  have hrange := div_eq_iff_range (target / 2 ^ lv) m (2 ^ (tH - lv)) hKpos
  have hmK : m * 2 ^ (tH - lv) = 2 * (m * 2 ^ (tH - lv - 1)) := by
    rw [hK2, Nat.mul_left_comm]
  have hx : (target / 2 ^ lv % 2 = 0 ∧ (target / 2 ^ lv) ^^^ 1 = target / 2 ^ lv + 1) ∨
      (target / 2 ^ lv % 2 = 1 ∧ (target / 2 ^ lv) ^^^ 1 = target / 2 ^ lv - 1) := by
    rw [xor_one_eq]; split <;> omega
  unfold tileCapture authPath
  rw [hF, hpar, hdiv]
  generalize (target / 2 ^ lv) ^^^ 1 = y at hx ⊢
  generalize target / 2 ^ lv = x at hx hrange ⊢
  by_cases hin : m * 2 ^ (tH - lv) ≤ x ∧ x < m * 2 ^ (tH - lv) + 2 ^ (tH - lv)
  · have hc : m * 2 ^ (tH - lv) ≤ y ∧ y - m * 2 ^ (tH - lv) < 32 ∧
        y - m * 2 ^ (tH - lv) < 2 ^ (tH - lv) := by omega
    simp only [hc, hrange.2 hin, and_self, ↓reduceIte]
    rw [tileAt_spec H leaf tH m lv hlv _ (by omega), Nat.add_sub_cancel' hc.1]
  · have hc : ¬ (m * 2 ^ (tH - lv) ≤ y ∧ y - m * 2 ^ (tH - lv) < 32 ∧
        y - m * 2 ^ (tH - lv) < 2 ^ (tH - lv)) := by omega
    have hne : ¬ x / 2 ^ (tH - lv) = m := fun h => hin (hrange.1 h)
    simp only [hc, hne, ↓reduceIte]

/-- The in-tile captures of levels 0 .. k - 1 (the `for (level in 0 until low)` loop). -/
def tileCaptures (H : Nat → Nat → α → α → α) (leaf : Nat → α) (target tH start : Nat) :
    Nat → THState α → THState α
  | 0, st => st
  | lv + 1, st => tileCapture H leaf target tH start lv (tileCaptures H leaf target tH start lv st)

theorem tileCaptures_spec (H : Nat → Nat → α → α → α) (leaf : Nat → α) (target tH m k : Nat)
    (st : THState α) (hk : k + 2 ≤ tH) (htH : tH ≤ 5) :
    (tileCaptures H leaf target tH (m * 2 ^ tH) k st).stack = st.stack ∧
    (tileCaptures H leaf target tH (m * 2 ^ tH) k st).root = st.root ∧
    ∀ b, (tileCaptures H leaf target tH (m * 2 ^ tH) k st).auth b =
      if b < k ∧ target / 2 ^ tH = m then authPath leaf H target b else st.auth b := by
  induction k with
  | zero => exact ⟨rfl, rfl, fun b => by simp [tileCaptures]⟩
  | succ k ih =>
    obtain ⟨h1, h2, h3⟩ := ih (by omega)
    simp only [tileCaptures]
    rw [tileCapture_spec H leaf target tH m k _ (by omega) htH]
    by_cases ht : target / 2 ^ tH = m
    · simp only [ht, ↓reduceIte]
      refine ⟨h1, h2, fun b => ?_⟩
      simp only [upd, h3, ht, and_true]
      by_cases hb : b = k
      · subst hb; simp
      · by_cases hb2 : b < k
        · have : b < k + 1 := by omega
          simp [hb, hb2, this]
        · have : ¬ b < k + 1 := by omega
          simp [hb, hb2, this]
    · simp only [ht, ↓reduceIte, and_false]
      refine ⟨h1, h2, fun b => ?_⟩
      rw [h3]; simp [ht]

/-- The four level-`low` tile nodes climb the frontier in lane order (trees.clvr):
    index (start >> low) + lane, starting at level `low`. -/
def pushTile (H : Nat → Nat → α → α → α) (leaf : Nat → α) (h target tH start : Nat) :
    Nat → THState α → THState α
  | 0, st => st
  | k + 1, st => climbFrom H h target (tH - 2) (start / 2 ^ (tH - 2) + k)
      (tileAt H leaf tH start (tH - 2) k) (pushTile H leaf h target tH start k st)

theorem pushTile_eq (H : Nat → Nat → α → α → α) (leaf : Nat → α) (h target tH m k : Nat)
    (st : THState α) (htH : 2 ≤ tH) (hk : k ≤ 4) :
    pushTile H leaf h target tH (m * 2 ^ tH) k st =
      runLinear H h target leaf (tH - 2) (m * 4) k st := by
  have e4 : 2 ^ (tH - (tH - 2)) = 4 := by rw [show tH - (tH - 2) = 2 by omega]
  induction k with
  | zero => rfl
  | succ k ih =>
    simp only [pushTile, runLinear]
    rw [ih (by omega), mul_pow_div m tH (tH - 2) (by omega), e4,
      tileAt_spec H leaf tH m (tH - 2) (by omega) k (by rw [e4]; omega), e4]

/-- One tile group (trees.clvr): captures, then the four-node climb. -/
def tileGroup (H : Nat → Nat → α → α → α) (leaf : Nat → α) (h target tH first g : Nat)
    (st : THState α) : THState α :=
  pushTile H leaf h target tH (first + g * 2 ^ tH) 4
    (tileCaptures H leaf target tH (first + g * 2 ^ tH) (tH - 2) st)

/-- The `for (group in 0 until groups)` loop. -/
def tiledRun (H : Nat → Nat → α → α → α) (leaf : Nat → α) (h target tH first : Nat) :
    Nat → THState α → THState α
  | 0, st => st
  | g + 1, st => tileGroup H leaf h target tH first g (tiledRun H leaf h target tH first g st)

/-- Model of `slhTreeHash(height = h, first, target)`: tileHeight = min(h, 5),
    groups = 2^(h - tileHeight). -/
def slhTreeHashM (H : Nat → Nat → α → α → α) (leaf : Nat → α) (h first target : Nat)
    (st : THState α) : THState α :=
  tiledRun H leaf h target (min h 5) first (2 ^ (h - min h 5)) st

theorem tiledRun_spec (H : Nat → Nat → α → α → α) (leaf : Nat → α) (h target tH M G : Nat)
    (st0 : THState α) (htH : 2 ≤ tH) (htH5 : tH ≤ 5) :
    AgreeHi (tH - 2) (tiledRun H leaf h target tH (M * 2 ^ tH) G st0)
      (runLinear H h target leaf (tH - 2) (M * 4) (4 * G) st0) ∧
    ∀ b, b < tH - 2 → (tiledRun H leaf h target tH (M * 2 ^ tH) G st0).auth b =
      if M ≤ target / 2 ^ tH ∧ target / 2 ^ tH < M + G then authPath leaf H target b
      else st0.auth b := by
  induction G with
  | zero =>
    refine ⟨⟨rfl, rfl, fun _ _ => rfl⟩, fun b _ => ?_⟩
    have : ¬ (M ≤ target / 2 ^ tH ∧ target / 2 ^ tH < M + 0) := by omega
    simp only [this, ↓reduceIte]; rfl
  | succ G ih =>
    obtain ⟨hA, hL⟩ := ih
    have hst : M * 2 ^ tH + G * 2 ^ tH = (M + G) * 2 ^ tH := (Nat.add_mul M G _).symm
    simp only [tiledRun, tileGroup]
    rw [hst, pushTile_eq H leaf h target tH (M + G) 4 _ htH (Nat.le_refl _)]
    obtain ⟨c1, c2, c3⟩ := tileCaptures_spec H leaf target tH (M + G) (tH - 2)
      (tiledRun H leaf h target tH (M * 2 ^ tH) G st0) (by omega) htH5
    have hcap : AgreeHi (tH - 2)
        (tileCaptures H leaf target tH ((M + G) * 2 ^ tH) (tH - 2)
          (tiledRun H leaf h target tH (M * 2 ^ tH) G st0))
        (tiledRun H leaf h target tH (M * 2 ^ tH) G st0) :=
      ⟨c1, c2, fun b hb => by rw [c3]; simp [show ¬ b < tH - 2 by omega]⟩
    refine ⟨?_, fun b hb => ?_⟩
    · have e : runLinear H h target leaf (tH - 2) (M * 4) (4 * (G + 1)) st0 =
          runLinear H h target leaf (tH - 2) ((M + G) * 4) 4
            (runLinear H h target leaf (tH - 2) (M * 4) (4 * G) st0) := by
        rw [show 4 * (G + 1) = 4 * G + 4 by omega, runLinear_add,
          show M * 4 + 4 * G = (M + G) * 4 by rw [Nat.add_mul, Nat.mul_comm G]]
      rw [e]
      exact (runLinear_agreeHi H h target leaf _ _ 4 _ _ hcap).trans
        (runLinear_agreeHi H h target leaf _ _ 4 _ _ hA)
    · rw [runLinear_auth_below H h target leaf _ _ _ _ b hb, c3, hL b hb]
      by_cases ht : target / 2 ^ tH = M + G
      · simp only [hb, ht, and_self, ↓reduceIte]
        have h1 : M + G ≤ M + G ∧ M + G < M + (G + 1) := by omega
        simp [h1]
      · by_cases hin : M ≤ target / 2 ^ tH ∧ target / 2 ^ tH < M + G
        · have h1 : M ≤ target / 2 ^ tH ∧ target / 2 ^ tH < M + (G + 1) := by omega
          simp [ht, hin, h1]
        · have h1 : ¬ (M ≤ target / 2 ^ tH ∧ target / 2 ^ tH < M + (G + 1)) := by omega
          simp only [ht, hin, h1, and_false, ↓reduceIte]

/-- **Live tiled treehash theorem.**  For every height h >= 2 (the kernel accepts
    3 <= h <= 14), every aligned subtree index s and every target leaf, the
    `slhTreeHash` tile pass with tileHeight = min(h, 5) and low = tileHeight - 2
    (1) emits the recursive Merkle root node(h, s);
    (2) when the target leaf lies in the subtree, captures the full FIPS
        authentication path on every level 0 <= b < h (levels < low from the tiles,
        levels >= low from the frontier);
    (3) when the target is outside the subtree, leaves the auth buffer untouched. -/
theorem slhTreeHash_spec (H : Nat → Nat → α → α → α) (leaf : Nat → α) (h s target : Nat)
    (st0 : THState α) (hh : 2 ≤ h) :
    (slhTreeHashM H leaf h (s * 2 ^ h) target st0).root = node leaf H h s ∧
    (target / 2 ^ h = s → ∀ b, b < h →
      (slhTreeHashM H leaf h (s * 2 ^ h) target st0).auth b = authPath leaf H target b) ∧
    (target / 2 ^ h ≠ s → (slhTreeHashM H leaf h (s * 2 ^ h) target st0).auth = st0.auth) := by
  have htH : 2 ≤ min h 5 := by omega
  have htH5 : min h 5 ≤ 5 := Nat.min_le_right _ _
  have htHh : min h 5 ≤ h := Nat.min_le_left _ _
  have hfirst : s * 2 ^ h = s * 2 ^ (h - min h 5) * 2 ^ min h 5 := by
    rw [Nat.mul_assoc, ← Nat.pow_add, Nat.sub_add_cancel htHh]
  have hlo : h - (min h 5 - 2) = (h - min h 5) + 2 := by omega
  have hcount : 4 * 2 ^ (h - min h 5) = 2 ^ (h - (min h 5 - 2)) := by
    rw [hlo, Nat.pow_add]; simp [Nat.mul_comm]
  have hbase : s * 2 ^ (h - min h 5) * 4 = s * 2 ^ (h - (min h 5 - 2)) := by
    rw [hlo, Nat.pow_add, Nat.mul_assoc]
  have hrange : (s * 2 ^ (h - min h 5) ≤ target / 2 ^ min h 5 ∧
      target / 2 ^ min h 5 < s * 2 ^ (h - min h 5) + 2 ^ (h - min h 5)) ↔ target / 2 ^ h = s := by
    rw [← div_eq_iff_range _ _ _ (Nat.two_pow_pos _), Nat.div_div_eq_div_mul, ← Nat.pow_add,
      Nat.add_sub_cancel' htHh]
  obtain ⟨hA, hL⟩ := tiledRun_spec H leaf h target (min h 5) (s * 2 ^ (h - min h 5))
    (2 ^ (h - min h 5)) st0 htH htH5
  rw [← hfirst, hcount, hbase] at hA
  rw [← hfirst] at hL
  unfold slhTreeHashM
  obtain ⟨hTr, hTa⟩ := treehash_spec H h target leaf (min h 5 - 2) s st0 (by omega)
  refine ⟨hA.2.1.trans hTr, fun hts b hb => ?_, fun hts => ?_⟩
  · by_cases hlow : b < min h 5 - 2
    · rw [hL b hlow, ite_eq_left_of_eq_true _ _ (eq_true (hrange.2 hts))]
    · rw [hA.2.2 b (by omega)]
      exact hTa hts b (by omega) hb
  · funext b
    by_cases hlow : b < min h 5 - 2
    · rw [hL b hlow, ite_eq_right_of_eq_false _ _ (eq_false (fun h => hts (hrange.1 h)))]
    · rw [hA.2.2 b (by omega), treehash_frame H h target leaf _ s st0 (by omega) hts]

end Tiled

/-! ### Part B3: heap tables (`slhBuildTreeTable`) and cached auth paths (`slhCachedAuth`) -/

section Heap

variable {α : Type}

theorem xor_one_add_even (E q : Nat) (hE : E % 2 = 0) : (E + q) ^^^ 1 = E + (q ^^^ 1) := by
  rw [xor_one_eq, xor_one_eq]
  have : (E + q) % 2 = q % 2 := by omega
  rw [this]
  split <;> omega

theorem xor_one_lt (q P : Nat) (hq : q < 2 * P) : q ^^^ 1 < 2 * P := by
  rw [xor_one_eq]; split <;> omega

theorem pow_sub_succ (h l : Nat) (hl : l < h) : 2 ^ (h - l) = 2 * 2 ^ (h - (l + 1)) := by
  rw [show h - l = (h - (l + 1)) + 1 by omega, Nat.pow_succ, Nat.mul_comm]

/-- One level of `slhBuildTreeTable`: slots [2^(h-l) - 1, 2^(h-l+1) - 1) receive the
    level-l parents H(l, i, T[2s+1], T[2s+2]) with i = s - (2^(h-l) - 1).  The kernel's
    four-wide batches and its scalar tail write the same values, and they only read
    level-(l-1) slots, which lie at or above 2^(h-l+1) - 1, so the write order inside
    one level is irrelevant. -/
def heapLevel (H : Nat → Nat → α → α → α) (h l : Nat) (T : Nat → α) : Nat → α := fun s =>
  if 2 ^ (h - l) - 1 ≤ s ∧ s < 2 * 2 ^ (h - l) - 1 then
    H l (s - (2 ^ (h - l) - 1)) (T (2 * s + 1)) (T (2 * s + 2))
  else T s

/-- `slhBuildTreeTable` after levels 1 .. l, on top of the zeroed buffer T0; the leaf
    batches put leaf i into slot 2^h - 1 + i. -/
def heapTable (leaf : Nat → α) (H : Nat → Nat → α → α → α) (h : Nat) (T0 : Nat → α) :
    Nat → Nat → α
  | 0 => fun s => if 2 ^ h - 1 ≤ s ∧ s < 2 * 2 ^ h - 1 then leaf (s - (2 ^ h - 1)) else T0 s
  | l + 1 => heapLevel H h (l + 1) (heapTable leaf H h T0 l)

/-- Heap layout invariant: after building levels 0 .. l, slot 2^(h-l') - 1 + i holds
    the recursive node (l', i) for every l' <= l. -/
theorem heapTable_spec (leaf : Nat → α) (H : Nat → Nat → α → α → α) (h : Nat) (T0 : Nat → α)
    (l : Nat) (hl : l ≤ h) :
    ∀ l', l' ≤ l → ∀ i, i < 2 ^ (h - l') →
      heapTable leaf H h T0 l (2 ^ (h - l') - 1 + i) = node leaf H l' i := by
  induction l with
  | zero =>
    intro l' hl' i hi
    have h0 : l' = 0 := by omega
    subst h0
    simp only [Nat.sub_zero] at hi ⊢
    have h1 : 2 ^ h - 1 ≤ 2 ^ h - 1 + i ∧ 2 ^ h - 1 + i < 2 * 2 ^ h - 1 := by omega
    simp only [heapTable]
    rw [ite_eq_left_of_eq_true _ _ (eq_true h1), show 2 ^ h - 1 + i - (2 ^ h - 1) = i by omega]
    rfl
  | succ l ih =>
    intro l' hl' i hi
    have hP := pow_sub_succ h l (by omega)
    have hPpos := Nat.two_pow_pos (h - (l + 1))
    simp only [heapTable, heapLevel]
    by_cases he : l' = l + 1
    · subst he
      have h1 : 2 ^ (h - (l + 1)) - 1 ≤ 2 ^ (h - (l + 1)) - 1 + i ∧
          2 ^ (h - (l + 1)) - 1 + i < 2 * 2 ^ (h - (l + 1)) - 1 := by omega
      rw [ite_eq_left_of_eq_true _ _ (eq_true h1)]
      have e1 : 2 * (2 ^ (h - (l + 1)) - 1 + i) + 1 = 2 ^ (h - l) - 1 + 2 * i := by omega
      have e2 : 2 * (2 ^ (h - (l + 1)) - 1 + i) + 2 = 2 ^ (h - l) - 1 + (2 * i + 1) := by omega
      rw [e1, e2, ih (by omega) l (Nat.le_refl _) (2 * i) (by omega),
        ih (by omega) l (Nat.le_refl _) (2 * i + 1) (by omega),
        show 2 ^ (h - (l + 1)) - 1 + i - (2 ^ (h - (l + 1)) - 1) = i by omega]
      rfl
    · have hle : 2 ^ (h - l) ≤ 2 ^ (h - l') := Nat.pow_le_pow_right (by decide) (by omega)
      have h1 : ¬ (2 ^ (h - (l + 1)) - 1 ≤ 2 ^ (h - l') - 1 + i ∧
          2 ^ (h - l') - 1 + i < 2 * 2 ^ (h - (l + 1)) - 1) := by omega
      rw [ite_eq_right_of_eq_false _ _ (eq_false h1)]
      exact ih (by omega) l' (by omega) i hi

/-- Slot 0 of the finished heap is the tree root (read by `slhReduceJobs` as the cached
    layer's node, and compared with PK.root for the top tree in `slhCacheBuildJob`). -/
theorem heapTable_root (leaf : Nat → α) (H : Nat → Nat → α → α → α) (h : Nat) (T0 : Nat → α) :
    heapTable leaf H h T0 h 0 = node leaf H h 0 := by
  have := heapTable_spec leaf H h T0 h (Nat.le_refl _) h (Nat.le_refl _) 0
    (by simp)
  simpa using this

/-- Heap slot visited by `slhCachedAuth` at each level: leaves - 1 + leaf, then
    slot = (slot - 1) >> 1. -/
def cachedSlot (leaves leaf : Nat) : Nat → Nat
  | 0 => leaves - 1 + leaf
  | l + 1 => (cachedSlot leaves leaf l - 1) / 2

/-- `slhCachedAuth` output at level l: table[((slot + 1) ^ 1) - 1]. -/
def cachedAuth (T : Nat → α) (leaves leaf l : Nat) : α :=
  T (((cachedSlot leaves leaf l + 1) ^^^ 1) - 1)

theorem cachedSlot_spec (h leaf l : Nat) (hl : l ≤ h) :
    cachedSlot (2 ^ h) leaf l = 2 ^ (h - l) - 1 + leaf / 2 ^ l := by
  induction l with
  | zero => simp [cachedSlot]
  | succ l ih =>
    simp only [cachedSlot]
    rw [ih (by omega), div_two_pow_succ, pow_sub_succ h l (by omega)]
    have := Nat.two_pow_pos (h - (l + 1))
    generalize 2 ^ (h - (l + 1)) = P at this ⊢
    generalize leaf / 2 ^ l = q
    clear ih
    obtain ⟨P', rfl⟩ : ∃ P', P = P' + 1 := ⟨P - 1, by omega⟩
    rw [show 2 * (P' + 1) - 1 + q - 1 = 2 * P' + q by omega, Nat.mul_add_div (by decide)]
    omega

/-- **Cached authentication path.**  For every leaf of a height-h heap and every level
    l < h, the node `slhCachedAuth` copies is the FIPS 205 authentication node. -/
theorem cachedAuth_spec (leaf : Nat → α) (H : Nat → Nat → α → α → α) (h : Nat) (T0 : Nat → α)
    (idx l : Nat) (hidx : idx < 2 ^ h) (hl : l < h) :
    cachedAuth (heapTable leaf H h T0 h) (2 ^ h) idx l = authPath leaf H idx l := by
  unfold cachedAuth authPath
  rw [cachedSlot_spec h idx l (by omega)]
  have hP := pow_sub_succ h l hl
  have hq : idx / 2 ^ l < 2 ^ (h - l) := by
    rw [Nat.div_lt_iff_lt_mul (Nat.two_pow_pos l), ← Nat.pow_add, Nat.sub_add_cancel (by omega)]
    exact hidx
  have e : 2 ^ (h - l) - 1 + idx / 2 ^ l + 1 = 2 ^ (h - l) + idx / 2 ^ l := by
    have := Nat.two_pow_pos (h - l); omega
  rw [e, xor_one_add_even _ _ (by rw [hP]; omega)]
  have hx : (idx / 2 ^ l) ^^^ 1 < 2 ^ (h - l) := by
    rw [hP]; exact xor_one_lt _ _ (by rw [← hP]; exact hq)
  rw [show 2 ^ (h - l) + ((idx / 2 ^ l) ^^^ 1) - 1 = 2 ^ (h - l) - 1 + ((idx / 2 ^ l) ^^^ 1) by
    have := Nat.two_pow_pos (h - l); omega]
  exact heapTable_spec leaf H h T0 h (Nat.le_refl _) l (by omega) _ hx

end Heap

/-! ### Part B4: part-job stitching (`slhReduceParts`, `slhJoinFors`, `slhJoinXmss`) -/

section Parts

variable {α : Type}

/-- The `roots` array of `slhReduceParts` after lv upper levels.  Level lv + 1 overwrites
    slot `pair` with H(bh + lv + 1, (first >> (lv + 1)) + pair, roots[2 pair],
    roots[2 pair + 1]) for pair < parts >> (lv + 1), in increasing order (an in-place
    reduction of width 1). -/
def partsAt (H : Nat → Nat → α → α → α) (roots : Nat → α) (bh upper first : Nat) :
    Nat → Nat → α
  | 0 => roots
  | lv + 1 => reduceInPlace 1 (fun j => H (bh + lv + 1) (first / 2 ^ (lv + 1) + j))
      (partsAt H roots bh upper first lv) (2 ^ upper / 2 ^ (lv + 1))

theorem partsAt_spec (leaf : Nat → α) (H : Nat → Nat → α → α → α) (bh upper M : Nat)
    (roots : Nat → α) (hroots : ∀ p, p < 2 ^ upper → roots p = node leaf H bh (M * 2 ^ upper + p))
    (lv : Nat) (hlv : lv ≤ upper) :
    ∀ j, j < 2 ^ (upper - lv) →
      partsAt H roots bh upper (M * 2 ^ upper) lv j = node leaf H (bh + lv) (M * 2 ^ (upper - lv) + j) := by
  induction lv with
  | zero =>
    intro j hj
    simp only [partsAt, Nat.sub_zero, Nat.add_zero] at hj ⊢
    exact hroots j hj
  | succ lv ih =>
    intro j hj
    have ih' := ih (by omega)
    have e1 := pow_sub_succ upper lv (by omega)
    have hB : 1 * (2 ^ upper / 2 ^ (lv + 1)) = 2 ^ (upper - (lv + 1)) := by
      rw [Nat.one_mul, Nat.pow_div (by omega) (by decide)]
    simp only [partsAt]
    rw [reduceInPlace_spec, hB]
    simp only [hj, ↓reduceIte]
    rw [ih' (2 * j) (by omega), ih' (2 * j + 1) (by omega), mul_pow_div M upper (lv + 1) (by omega),
      e1]
    have hx : M * (2 * 2 ^ (upper - (lv + 1))) + 2 * j = 2 * (M * 2 ^ (upper - (lv + 1)) + j) := by
      rw [Nat.mul_add, Nat.mul_left_comm]
    rw [← Nat.add_assoc, hx]
    rfl

/-- Auth node `slhReduceParts` stores at height bh + lv (primary only):
    roots[((target >> bh) >> lv) ^ 1] before level lv is reduced. -/
def reduceAuth (H : Nat → Nat → α → α → α) (roots : Nat → α) (bh upper first target lv : Nat) : α :=
  partsAt H roots bh upper first lv ((target / 2 ^ bh / 2 ^ lv) ^^^ 1)

/-- `slhReduceParts` over 2^upper part roots of the tree with global index M emits the
    tree root and the auth nodes of levels bh .. bh + upper - 1 for the global leaf
    M 2^(bh+upper) + target (`target` is local to the tree, as in the kernel). -/
theorem reduceParts_spec (leaf : Nat → α) (H : Nat → Nat → α → α → α) (bh upper M target : Nat)
    (roots : Nat → α) (hroots : ∀ p, p < 2 ^ upper → roots p = node leaf H bh (M * 2 ^ upper + p))
    (ht : target < 2 ^ (bh + upper)) :
    partsAt H roots bh upper (M * 2 ^ upper) upper 0 = node leaf H (bh + upper) M ∧
    ∀ lv, lv < upper → reduceAuth H roots bh upper (M * 2 ^ upper) target lv =
      authPath leaf H (M * 2 ^ (bh + upper) + target) (bh + lv) := by
  refine ⟨?_, fun lv hlv => ?_⟩
  · have := partsAt_spec leaf H bh upper M roots hroots upper (Nat.le_refl _) 0 (by simp)
    simpa using this
  · unfold reduceAuth authPath
    have e1 : 2 ^ (bh + upper) = 2 ^ (bh + lv) * 2 ^ (upper - lv) := by
      rw [← Nat.pow_add, show bh + lv + (upper - lv) = bh + upper by omega]
    have hG : (M * 2 ^ (bh + upper) + target) / 2 ^ (bh + lv) =
        M * 2 ^ (upper - lv) + target / 2 ^ (bh + lv) := by
      rw [e1, Nat.mul_left_comm, Nat.mul_add_div (Nat.two_pow_pos _)]
    have hP := pow_sub_succ upper lv hlv
    have hq : target / 2 ^ (bh + lv) < 2 ^ (upper - lv) := by
      rw [Nat.div_lt_iff_lt_mul (Nat.two_pow_pos _), Nat.mul_comm, ← e1]; exact ht
    have hx : (target / 2 ^ (bh + lv)) ^^^ 1 < 2 ^ (upper - lv) := by
      rw [hP]; exact xor_one_lt _ _ (by rw [← hP]; exact hq)
    rw [Nat.div_div_eq_div_mul, ← Nat.pow_add, hG, xor_one_add_even _ _ (by
      rw [hP, Nat.mul_left_comm]; exact Nat.mul_mod_right 2 _)]
    exact partsAt_spec leaf H bh upper M roots hroots lv (by omega) _ hx

/-- Row of part p of tree M (`slhForsPartJob` / `slhXmssPartJob`): a height-bh
    `slhTreeHash` from leaf (M 2^upper + p) 2^bh towards the global target. -/
def partRow (H : Nat → Nat → α → α → α) (leaf : Nat → α) (bh upper M target : Nat)
    (st0 : THState α) (p : Nat) : THState α :=
  slhTreeHashM H leaf bh ((M * 2 ^ upper + p) * 2 ^ bh) (M * 2 ^ (bh + upper) + target) st0

/-- Joined auth path (`slhJoinFors` / `slhJoinXmss`): levels below bh are copied from the
    selected part's row (part target >> bh), levels bh .. come from `slhReduceParts`. -/
def joinAuth (H : Nat → Nat → α → α → α) (leaf : Nat → α) (bh upper M target : Nat)
    (st0 : THState α) (b : Nat) : α :=
  if b < bh then (partRow H leaf bh upper M target st0 (target / 2 ^ bh)).auth b
  else reduceAuth H (fun p => (partRow H leaf bh upper M target st0 p).root) bh upper
    (M * 2 ^ upper) target (b - bh)

/-- Joined root: the single remaining slot of `slhReduceParts`. -/
def joinRoot (H : Nat → Nat → α → α → α) (leaf : Nat → α) (bh upper M target : Nat)
    (st0 : THState α) : α :=
  partsAt H (fun p => (partRow H leaf bh upper M target st0 p).root) bh upper (M * 2 ^ upper) upper 0

/-- **Tile/part stitching theorem.**  Splitting tree M of height bh + upper into 2^upper
    independent height-bh part jobs, then joining, yields exactly the recursive root
    node(bh + upper, M) and the full FIPS 205 authentication path of the global leaf
    M 2^(bh+upper) + target on every level < bh + upper. -/
theorem join_spec (H : Nat → Nat → α → α → α) (leaf : Nat → α) (bh upper M target : Nat)
    (st0 : THState α) (hbh : 2 ≤ bh) (ht : target < 2 ^ (bh + upper)) :
    joinRoot H leaf bh upper M target st0 = node leaf H (bh + upper) M ∧
    ∀ b, b < bh + upper →
      joinAuth H leaf bh upper M target st0 b = authPath leaf H (M * 2 ^ (bh + upper) + target) b := by
  have hroots : ∀ p, p < 2 ^ upper →
      (partRow H leaf bh upper M target st0 p).root = node leaf H bh (M * 2 ^ upper + p) :=
    fun p _ => (slhTreeHash_spec H leaf bh (M * 2 ^ upper + p) _ st0 hbh).1
  obtain ⟨hR, hA⟩ := reduceParts_spec leaf H bh upper M target _ hroots ht
  refine ⟨hR, fun b hb => ?_⟩
  unfold joinAuth
  by_cases hlow : b < bh
  · simp only [hlow, ↓reduceIte]
    have hsel : (M * 2 ^ (bh + upper) + target) / 2 ^ bh = M * 2 ^ upper + target / 2 ^ bh := by
      rw [Nat.pow_add, Nat.mul_left_comm, Nat.mul_add_div (Nat.two_pow_pos _)]
    exact (slhTreeHash_spec H leaf bh (M * 2 ^ upper + target / 2 ^ bh) _ st0 hbh).2.1 hsel b hlow
  · simp only [hlow, ↓reduceIte]
    rw [hA (b - bh) (by omega), Nat.add_sub_cancel' (by omega)]

/-- Parts 0 .. q - 1 of tree M run one after another on ONE shared buffer, as
    `slhForsSmallTrees` runs its four subtree passes against the same signature buffer
    (part jobs, by contrast, each start from a fresh zeroed row). -/
def threadParts (H : Nat → Nat → α → α → α) (leaf : Nat → α) (bh upper M target : Nat) :
    Nat → THState α → THState α
  | 0, st => st
  | q + 1, st => slhTreeHashM H leaf bh ((M * 2 ^ upper + q) * 2 ^ bh)
      (M * 2 ^ (bh + upper) + target) (threadParts H leaf bh upper M target q st)

/-- Sharing the buffer is harmless: after parts 0 .. q - 1, the levels below bh hold the
    FIPS auth path iff the target's part was among them, and are untouched otherwise. -/
theorem threadParts_auth (H : Nat → Nat → α → α → α) (leaf : Nat → α) (bh upper M target : Nat)
    (st0 : THState α) (hbh : 2 ≤ bh) (q : Nat) :
    ∀ b, b < bh → (threadParts H leaf bh upper M target q st0).auth b =
      if target / 2 ^ bh < q then authPath leaf H (M * 2 ^ (bh + upper) + target) b
      else st0.auth b := by
  induction q with
  | zero => intro b _; simp [threadParts]
  | succ q ih =>
    intro b hb
    have hsel : (M * 2 ^ (bh + upper) + target) / 2 ^ bh = M * 2 ^ upper + target / 2 ^ bh := by
      rw [Nat.pow_add, Nat.mul_left_comm, Nat.mul_add_div (Nat.two_pow_pos _)]
    obtain ⟨_, hA, hF⟩ := slhTreeHash_spec H leaf bh (M * 2 ^ upper + q)
      (M * 2 ^ (bh + upper) + target) (threadParts H leaf bh upper M target q st0) hbh
    simp only [threadParts]
    by_cases hq : target / 2 ^ bh = q
    · rw [hA (by rw [hsel, hq]) b hb]
      simp [hq]
    · rw [hF (by rw [hsel]; omega), ih b hb]
      by_cases hlt : target / 2 ^ bh < q
      · simp [hlt, show target / 2 ^ bh < q + 1 by omega]
      · simp [hlt, show ¬ target / 2 ^ bh < q + 1 by omega]

end Parts

/-! ### Live-geometry instances for all 12 FIPS 205 parameter sets -/

section Instances

open PqProofs.SlhDsaParams

variable {α : Type} (leaf : Nat → α) (H : Nat → Nat → α → α → α)

/-- `slhTreeHash` geometry for a tree of the given height:
    (height, tileHeight = min(height, 5), low = tileHeight - 2, groups = 2^(height - tileHeight)). -/
def tileGeom (h : Nat) : Nat × Nat × Nat × Nat := (h, min h 5, min h 5 - 2, 2 ^ (h - min h 5))

/-- Full XMSS trees (keygen, `slhSignMessage`, `slhBuildTreeTable` link checks), rows
    s128, f128, s192, f192, s256, f256 (each row covers its SHA2 and SHAKE set). -/
theorem xmss_tile_geometry :
    allRows.map (fun r => tileGeom r.geom.hp) =
      [(9, 5, 3, 16), (3, 3, 1, 1), (9, 5, 3, 16), (3, 3, 1, 1), (8, 5, 3, 8), (4, 4, 2, 1)] := by
  decide

/-- Full FORS trees (`slhForsSign` for a >= 10 in the default build). -/
theorem fors_tile_geometry :
    allRows.map (fun r => tileGeom r.geom.a) =
      [(12, 5, 3, 128), (6, 5, 3, 2), (14, 5, 3, 512), (8, 5, 3, 8), (14, 5, 3, 512),
        (9, 5, 3, 16)] := by
  decide

/-- XMSS part jobs (`slhXmssPartJob`): part height min(h', 5), upper = h' - part height. -/
theorem xmss_part_geometry :
    allRows.map (fun r => (tileGeom (min r.geom.hp 5), r.geom.hp - min r.geom.hp 5)) =
      [((5, 5, 3, 1), 4), ((3, 3, 1, 1), 0), ((5, 5, 3, 1), 4), ((3, 3, 1, 1), 0),
        ((5, 5, 3, 1), 3), ((4, 4, 2, 1), 0)] := by
  decide

/-- FORS part jobs (`slhForsPartJob`): part height min(a, 10), upper = a - part height. -/
theorem fors_part_geometry :
    allRows.map (fun r => (tileGeom (min r.geom.a 10), r.geom.a - min r.geom.a 10)) =
      [((10, 5, 3, 32), 2), ((6, 5, 3, 2), 0), ((10, 5, 3, 32), 4), ((8, 5, 3, 8), 0),
        ((10, 5, 3, 32), 4), ((9, 5, 3, 16), 0)] := by
  decide

/-- Small FORS trees (`slhForsSmallTrees`, a <= 9): four subtrees of height a - 2. -/
theorem fors_small_geometry :
    (allRows.filter (fun r => r.geom.a ≤ 9)).map (fun r => tileGeom (r.geom.a - 2)) =
      [(4, 4, 2, 1), (6, 5, 3, 2), (7, 5, 3, 4)] := by
  decide

/-- Every tree height handed to `slhTreeHash` passes its 3 <= height <= 14 guard, and
    every `slhReduceParts` call passes upper <= 4, baseHeight <= 10. -/
theorem kernel_guards (p : ParamSet) :
    3 ≤ p.geom.hp ∧ p.geom.hp ≤ 14 ∧ 3 ≤ p.geom.a ∧ p.geom.a ≤ 14 ∧
    3 ≤ min p.geom.hp 5 ∧ p.geom.hp - min p.geom.hp 5 ≤ 4 ∧
    3 ≤ min p.geom.a 10 ∧ min p.geom.a 10 ≤ 10 ∧ p.geom.a - min p.geom.a 10 ≤ 4 ∧
    (p.geom.a ≤ 9 → 3 ≤ p.geom.a - 2) := by
  obtain ⟨f, r⟩ := p
  cases f <;> cases r <;> decide

/-- **XMSS tree, live geometry.**  For every approved parameter set and every leaf
    idx < 2^h', the tiled `slhTreeHash(height = h', first = 0, target = idx)` emits the
    XMSS root node(h', 0), and its captured auth path verifies back to that root. -/
theorem xmss_tiled_sign_verify (p : ParamSet) (idx : Nat) (st0 : THState α)
    (hidx : idx < 2 ^ p.geom.hp) :
    (slhTreeHashM H leaf p.geom.hp 0 idx st0).root = node leaf H p.geom.hp 0 ∧
    rootFromAuth H (slhTreeHashM H leaf p.geom.hp 0 idx st0).auth (leaf idx) idx p.geom.hp =
      (slhTreeHashM H leaf p.geom.hp 0 idx st0).root := by
  have hh : 2 ≤ p.geom.hp := by have := (kernel_guards p).1; omega
  have hs := slhTreeHash_spec H leaf p.geom.hp 0 idx st0 hh
  simp only [Nat.zero_mul] at hs
  obtain ⟨hroot, hauth, _⟩ := hs
  refine ⟨hroot, ?_⟩
  have hts : idx / 2 ^ p.geom.hp = 0 := Nat.div_eq_of_lt hidx
  rw [hroot, rootFromAuth_congr H _ (authPath leaf H idx) (leaf idx) idx p.geom.hp
    (fun j hj => hauth hts j hj)]
  exact xmss_rootFromAuth_complete leaf H p.geom.hp idx hidx

/-- **FORS tree, live geometry.**  For every approved parameter set, FORS tree t and
    leaf i < 2^a, the tiled `slhTreeHash(height = a, first = t 2^a, target = t 2^a + i)`
    emits node(a, t) of the global forest, and the captured a-node auth path
    (all levels, including level 0) verifies back to it. -/
theorem fors_tiled_sign_verify (p : ParamSet) (t i : Nat) (st0 : THState α)
    (hi : i < 2 ^ p.geom.a) :
    (slhTreeHashM H leaf p.geom.a (t * 2 ^ p.geom.a) (t * 2 ^ p.geom.a + i) st0).root =
      node leaf H p.geom.a t ∧
    rootFromAuth H (slhTreeHashM H leaf p.geom.a (t * 2 ^ p.geom.a) (t * 2 ^ p.geom.a + i) st0).auth
      (leaf (t * 2 ^ p.geom.a + i)) (t * 2 ^ p.geom.a + i) p.geom.a =
      (slhTreeHashM H leaf p.geom.a (t * 2 ^ p.geom.a) (t * 2 ^ p.geom.a + i) st0).root := by
  have hh : 2 ≤ p.geom.a := by have := (kernel_guards p).2.2.1; omega
  obtain ⟨hroot, hauth, _⟩ := slhTreeHash_spec H leaf p.geom.a t (t * 2 ^ p.geom.a + i) st0 hh
  refine ⟨hroot, ?_⟩
  have hts : (t * 2 ^ p.geom.a + i) / 2 ^ p.geom.a = t := by
    rw [Nat.mul_comm, Nat.mul_add_div (Nat.two_pow_pos _), Nat.div_eq_of_lt hi, Nat.add_zero]
  rw [hroot, rootFromAuth_congr H _ (authPath leaf H (t * 2 ^ p.geom.a + i))
    _ _ _ (fun j hj => hauth hts j hj)]
  exact fors_rootFromAuth_complete leaf H p.geom.a t i hi

/-- **XMSS part jobs + join, live geometry.**  For every approved parameter set, the
    `slhXmssPartJob` rows (part height min(h', 5)) joined by `slhJoinXmss` give the root
    node(h', M) and the full h'-level auth path of leaf M 2^h' + target. -/
theorem xmss_parts_live (p : ParamSet) (M target : Nat) (st0 : THState α)
    (ht : target < 2 ^ p.geom.hp) :
    joinRoot H leaf (min p.geom.hp 5) (p.geom.hp - min p.geom.hp 5) M target st0 =
      node leaf H p.geom.hp M ∧
    ∀ b, b < p.geom.hp →
      joinAuth H leaf (min p.geom.hp 5) (p.geom.hp - min p.geom.hp 5) M target st0 b =
        authPath leaf H (M * 2 ^ p.geom.hp + target) b := by
  have hg := kernel_guards p
  have e : min p.geom.hp 5 + (p.geom.hp - min p.geom.hp 5) = p.geom.hp := by omega
  have hj := join_spec H leaf (min p.geom.hp 5) (p.geom.hp - min p.geom.hp 5) M target st0
    (by omega) (by rw [e]; exact ht)
  rw [e] at hj
  exact hj

/-- **FORS part jobs + join, live geometry.**  For every approved parameter set, the
    `slhForsPartJob` rows (part height min(a, 10)) joined by `slhJoinFors` give the root
    node(a, t) of FORS tree t and the full a-level auth path of leaf t 2^a + i. -/
theorem fors_parts_live (p : ParamSet) (t i : Nat) (st0 : THState α) (hi : i < 2 ^ p.geom.a) :
    joinRoot H leaf (min p.geom.a 10) (p.geom.a - min p.geom.a 10) t i st0 =
      node leaf H p.geom.a t ∧
    ∀ b, b < p.geom.a →
      joinAuth H leaf (min p.geom.a 10) (p.geom.a - min p.geom.a 10) t i st0 b =
        authPath leaf H (t * 2 ^ p.geom.a + i) b := by
  have hg := kernel_guards p
  have e : min p.geom.a 10 + (p.geom.a - min p.geom.a 10) = p.geom.a := by omega
  have hj := join_spec H leaf (min p.geom.a 10) (p.geom.a - min p.geom.a 10) t i st0
    (by omega) (by rw [e]; exact hi)
  rw [e] at hj
  exact hj

/-- **Small FORS trees, shared buffer.**  The four subtree passes of
    `slhForsSmallTrees`, run in order on one signature buffer, leave the FIPS auth path
    on every level below a - 2. -/
theorem fors_small_threaded (p : ParamSet) (t i : Nat) (st0 : THState α) (hi : i < 2 ^ p.geom.a)
    (hsmall : p.geom.a ≤ 9) :
    ∀ b, b < p.geom.a - 2 →
      (threadParts H leaf (p.geom.a - 2) 2 t i 4 st0).auth b =
        authPath leaf H (t * 2 ^ p.geom.a + i) b := by
  have hg := kernel_guards p
  have e : p.geom.a - 2 + 2 = p.geom.a := by omega
  intro b hb
  rw [threadParts_auth H leaf (p.geom.a - 2) 2 t i st0 (by omega) 4 b hb, e]
  have h4 : i / 2 ^ (p.geom.a - 2) < 4 := by
    rw [Nat.div_lt_iff_lt_mul (Nat.two_pow_pos _), show 4 = 2 ^ 2 from rfl, ← Nat.pow_add,
      Nat.add_comm, e]
    exact hi
  simp [h4]

/-- Auth node `slhForsSmallTrees` stores at height a - 2 + lv: the 4-subtree top array
    indexed by ((target >> childHeight) ^ 1) & ((count << 1) - 1), with the global
    target t 2^a + i and count << 1 = 2^(2 - lv). -/
def smallAuth (a t i : Nat) (st0 : THState α) (lv : Nat) : α :=
  partsAt H (fun p => (partRow H leaf (a - 2) 2 t i st0 p).root) (a - 2) 2 (t * 2 ^ 2) lv
    ((((t * 2 ^ a + i) / 2 ^ (a - 2 + lv)) ^^^ 1) &&& (2 ^ (2 - lv) - 1))

/-- **Small FORS trees, live geometry (a in {6, 8, 9}).**  The masked global sibling
    index of `slhForsSmallTrees` selects the same top-array node as the local
    `slhReduceParts` index, so the four height-(a-2) subtrees plus the two upper levels
    yield node(a, t) and the full auth path. -/
theorem fors_small_live (p : ParamSet) (t i : Nat) (st0 : THState α) (hi : i < 2 ^ p.geom.a)
    (hsmall : p.geom.a ≤ 9) :
    joinRoot H leaf (p.geom.a - 2) 2 t i st0 = node leaf H p.geom.a t ∧
    (∀ b, b < p.geom.a - 2 →
      (partRow H leaf (p.geom.a - 2) 2 t i st0 (i / 2 ^ (p.geom.a - 2))).auth b =
        authPath leaf H (t * 2 ^ p.geom.a + i) b) ∧
    ∀ lv, lv < 2 → smallAuth leaf H p.geom.a t i st0 lv =
      authPath leaf H (t * 2 ^ p.geom.a + i) (p.geom.a - 2 + lv) := by
  have hg := kernel_guards p
  have e : p.geom.a - 2 + 2 = p.geom.a := by omega
  have hj := join_spec H leaf (p.geom.a - 2) 2 t i st0 (by omega) (by rw [e]; exact hi)
  rw [e] at hj
  obtain ⟨hR, hA⟩ := hj
  refine ⟨hR, fun b hb => ?_, fun lv hlv => ?_⟩
  · have := hA b (by omega)
    unfold joinAuth at this
    simpa [hb] using this
  · have := hA (p.geom.a - 2 + lv) (by omega)
    unfold joinAuth at this
    simp only [show ¬ p.geom.a - 2 + lv < p.geom.a - 2 by omega, ↓reduceIte,
      Nat.add_sub_cancel_left] at this
    rw [← this]
    unfold smallAuth reduceAuth
    congr 1
    rw [Nat.and_two_pow_sub_one_eq_mod]
    have e1 : 2 ^ p.geom.a = 2 ^ (p.geom.a - 2 + lv) * 2 ^ (2 - lv) := by
      rw [← Nat.pow_add]; congr 1; omega
    have hG : (t * 2 ^ p.geom.a + i) / 2 ^ (p.geom.a - 2 + lv) =
        t * 2 ^ (2 - lv) + i / 2 ^ (p.geom.a - 2 + lv) := by
      rw [e1, Nat.mul_left_comm, Nat.mul_add_div (Nat.two_pow_pos _)]
    have hP := pow_sub_succ 2 lv hlv
    have hq : i / 2 ^ (p.geom.a - 2 + lv) < 2 ^ (2 - lv) := by
      rw [Nat.div_lt_iff_lt_mul (Nat.two_pow_pos _), Nat.mul_comm, ← e1]; exact hi
    have hx : (i / 2 ^ (p.geom.a - 2 + lv)) ^^^ 1 < 2 ^ (2 - lv) := by
      rw [hP]; exact xor_one_lt _ _ (by rw [← hP]; exact hq)
    rw [hG, xor_one_add_even _ _ (by rw [hP, Nat.mul_left_comm]; exact Nat.mul_mod_right 2 _),
      Nat.add_comm, Nat.add_mul_mod_self_right, Nat.mod_eq_of_lt hx, Nat.div_div_eq_div_mul,
      ← Nat.pow_add]

end Instances

/-! ### Part C: d-layer hypertree -/

section Hypertree

variable {α σ : Type}

/-- Hypertree data: XMSS height h', WOTS+ public keys and node hash for every
    (layer, tree), and a WOTS+ sign / public-key-from-signature pair. -/
structure HTScheme (α σ : Type) where
  hp : Nat
  wpk : Nat → Nat → Nat → α
  HL : Nat → Nat → Nat → Nat → α → α → α
  wsign : Nat → Nat → Nat → α → σ
  wverify : Nat → Nat → Nat → σ → α → α

/-- WOTS+ sign-then-recover completeness of the scheme's one-time signatures. -/
def HTScheme.WotsComplete (S : HTScheme α σ) : Prop :=
  ∀ L t i M, S.wverify L t i (S.wsign L t i M) M = S.wpk L t i

/-- Root of XMSS tree `t` on layer `L` (leaves are WOTS+ public keys). -/
def xmssRoot (S : HTScheme α σ) (L t : Nat) : α := node (S.wpk L t) (S.HL L t) S.hp 0

/-- XMSS signature: WOTS+ signature and authentication path. -/
structure XmssSig (α σ : Type) where
  wots : σ
  auth : Nat → α

/-- FIPS 205 Alg. 10 xmss_sign. -/
def xmssSign (S : HTScheme α σ) (L t i : Nat) (M : α) : XmssSig α σ :=
  ⟨S.wsign L t i M, authPath (S.wpk L t) (S.HL L t) i⟩

/-- FIPS 205 Alg. 11 xmss_pkFromSig. -/
def xmssPkFromSig (S : HTScheme α σ) (L t i : Nat) (sig : XmssSig α σ) (M : α) : α :=
  rootFromAuth (S.HL L t) sig.auth (S.wverify L t i sig.wots M) i S.hp

/-- FIPS 205 Alg. 12 ht_sign, from layer L for c layers. -/
def htSignAux (S : HTScheme α σ) : Nat → Nat → α → Nat → Nat → List (XmssSig α σ)
  | 0, _, _, _, _ => []
  | c + 1, L, M, tree, leaf =>
    let sig := xmssSign S L tree leaf M
    sig :: htSignAux S c (L + 1) (xmssPkFromSig S L tree leaf sig M)
      (tree / 2 ^ S.hp) (tree % 2 ^ S.hp)

/-- FIPS 205 Alg. 13 ht_verify (returns the recomputed top root). -/
def htVerifyAux (S : HTScheme α σ) : List (XmssSig α σ) → Nat → α → Nat → Nat → α
  | [], _, M, _, _ => M
  | sig :: rest, L, M, tree, leaf =>
    htVerifyAux S rest (L + 1) (xmssPkFromSig S L tree leaf sig M)
      (tree / 2 ^ S.hp) (tree % 2 ^ S.hp)

def htSign (S : HTScheme α σ) (d : Nat) (M : α) (tree leaf : Nat) : List (XmssSig α σ) :=
  htSignAux S d 0 M tree leaf

/-- ht_verify accepts iff the recomputed top root equals PK.root. -/
def htVerify (S : HTScheme α σ) (M : α) (sig : List (XmssSig α σ)) (tree leaf : Nat)
    (pkRoot : α) : Prop :=
  htVerifyAux S sig 0 M tree leaf = pkRoot

theorem tree_decomp (tree P : Nat) : tree / P * P + tree % P = tree := by
  rw [Nat.mul_comm]; exact Nat.div_add_mod tree P

/-- XMSS sign-then-verify completeness on every layer and tree. -/
theorem xmss_sign_verify (S : HTScheme α σ) (hw : S.WotsComplete) (L t i : Nat) (M : α)
    (hi : i < 2 ^ S.hp) :
    xmssPkFromSig S L t i (xmssSign S L t i M) M = xmssRoot S L t := by
  unfold xmssPkFromSig xmssSign xmssRoot
  simp only [hw L t i M]
  exact xmss_rootFromAuth_complete (S.wpk L t) (S.HL L t) S.hp i hi

theorem htVerify_htSignAux (S : HTScheme α σ) (hw : S.WotsComplete) (c L : Nat) (M : α)
    (tree leaf : Nat) (hl : leaf < 2 ^ S.hp) :
    htVerifyAux S (htSignAux S (c + 1) L M tree leaf) L M tree leaf =
      xmssRoot S (L + c) (tree / 2 ^ (S.hp * c)) := by
  induction c generalizing L M tree leaf with
  | zero =>
    simp only [htSignAux, htVerifyAux, Nat.mul_zero, Nat.pow_zero, Nat.div_one, Nat.add_zero]
    exact xmss_sign_verify S hw L tree leaf M hl
  | succ c ih =>
    have hmod : tree % 2 ^ S.hp < 2 ^ S.hp := Nat.mod_lt _ (Nat.two_pow_pos S.hp)
    rw [htSignAux, htVerifyAux]
    rw [ih (L + 1) _ (tree / 2 ^ S.hp) (tree % 2 ^ S.hp) hmod]
    rw [Nat.div_div_eq_div_mul, ← Nat.pow_add]
    have e1 : L + 1 + c = L + (c + 1) := by omega
    have e2 : S.hp + S.hp * c = S.hp * (c + 1) := by rw [Nat.mul_succ]; omega
    rw [e1, e2]

/-- **Hypertree completeness.**  For every message node M, tree index < 2^(h - h'),
    leaf index < 2^h' and d >= 1 layers, ht_verify accepts ht_sign against
    PK.root = root of the single top-layer tree. -/
theorem ht_sign_verify (S : HTScheme α σ) (hw : S.WotsComplete) (d : Nat) (M : α)
    (tree leaf : Nat) (hd : 1 ≤ d) (htree : tree < 2 ^ (S.hp * (d - 1))) (hl : leaf < 2 ^ S.hp) :
    htVerify S M (htSign S d M tree leaf) tree leaf (xmssRoot S (d - 1) 0) := by
  unfold htVerify htSign
  obtain ⟨c, rfl⟩ : ∃ c, d = c + 1 := ⟨d - 1, by omega⟩
  rw [htVerify_htSignAux S hw c 0 M tree leaf hl]
  simp only [Nat.add_sub_cancel, Nat.zero_add] at htree ⊢
  rw [Nat.div_eq_of_lt htree]

/-- Each intermediate layer signs the true root of the child XMSS tree below it. -/
theorem htSign_layer_message (S : HTScheme α σ) (hw : S.WotsComplete) (c L : Nat) (M : α)
    (tree leaf : Nat) (hl : leaf < 2 ^ S.hp) :
    htSignAux S (c + 1) L M tree leaf =
      xmssSign S L tree leaf M ::
        htSignAux S c (L + 1) (xmssRoot S L tree) (tree / 2 ^ S.hp) (tree % 2 ^ S.hp) := by
  rw [htSignAux, xmss_sign_verify S hw L tree leaf M hl]

/-- Signer that serves layers >= c0 from a precomputed cache of XMSS signatures and
    roots (top layers depend only on high bits of the tree index). -/
def htSignCachedAux (S : HTScheme α σ) (c0 : Nat) (cache : Nat → Nat → Nat → XmssSig α σ)
    (croot : Nat → Nat → α) : Nat → Nat → α → Nat → Nat → List (XmssSig α σ)
  | 0, _, _, _, _ => []
  | c + 1, L, M, tree, leaf =>
    if c0 ≤ L then
      cache L tree leaf :: htSignCachedAux S c0 cache croot c (L + 1) (croot L tree)
        (tree / 2 ^ S.hp) (tree % 2 ^ S.hp)
    else
      let sig := xmssSign S L tree leaf M
      sig :: htSignCachedAux S c0 cache croot c (L + 1) (xmssPkFromSig S L tree leaf sig M)
        (tree / 2 ^ S.hp) (tree % 2 ^ S.hp)

/-- Two hypertree signatures are equal on the wire: per layer, the same WOTS+ signature
    and the same h' authentication nodes (the only auth levels a signature serialises). -/
def WireEq (hp : Nat) : List (XmssSig α σ) → List (XmssSig α σ) → Prop
  | [], [] => True
  | x :: xs, y :: ys => (x.wots = y.wots ∧ ∀ l, l < hp → x.auth l = y.auth l) ∧ WireEq hp xs ys
  | _, _ => False

theorem WireEq.refl (hp : Nat) : ∀ xs : List (XmssSig α σ), WireEq hp xs xs
  | [] => trivial
  | _ :: xs => ⟨⟨rfl, fun _ _ => rfl⟩, WireEq.refl hp xs⟩

/-- ht_verify only reads the serialised part of a signature. -/
theorem htVerifyAux_wire (S : HTScheme α σ) :
    ∀ (xs ys : List (XmssSig α σ)) (L : Nat) (M : α) (tree leaf : Nat), WireEq S.hp xs ys →
      htVerifyAux S xs L M tree leaf = htVerifyAux S ys L M tree leaf
  | [], [], _, _, _, _, _ => rfl
  | x :: xs, y :: ys, L, M, tree, leaf, ⟨⟨hw, ha⟩, hrest⟩ => by
    simp only [htVerifyAux, xmssPkFromSig]
    rw [hw, rootFromAuth_congr _ x.auth y.auth _ leaf S.hp ha]
    exact htVerifyAux_wire S xs ys _ _ _ _ hrest
  | [], _ :: _, _, _, _, _, h => absurd h id
  | _ :: _, [], _, _, _, _, h => absurd h id

/-- A cache is valid if each cached layer-L entry carries the WOTS+ signature of the root
    of child tree t 2^h' + i on layer L - 1 and that leaf's h' authentication nodes, and
    cached roots are the true roots.  This is a property, not an assumption about the
    kernel: `tableCache_valid` proves it for the cache `slhCacheBuildJob` builds. -/
def CacheValid (S : HTScheme α σ) (c0 : Nat) (cache : Nat → Nat → Nat → XmssSig α σ)
    (croot : Nat → Nat → α) : Prop :=
  (∀ L t i, c0 ≤ L → i < 2 ^ S.hp →
    (cache L t i).wots = S.wsign L t i (xmssRoot S (L - 1) (t * 2 ^ S.hp + i)) ∧
    ∀ l, l < S.hp → (cache L t i).auth l = authPath (S.wpk L t) (S.HL L t) i l) ∧
  (∀ L t, c0 ≤ L → croot L t = xmssRoot S L t)

theorem htSignCachedAux_wire (S : HTScheme α σ) (hw : S.WotsComplete) (c0 : Nat)
    (cache : Nat → Nat → Nat → XmssSig α σ) (croot : Nat → Nat → α)
    (hv : CacheValid S c0 cache croot) (c L : Nat) (M : α) (tree leaf : Nat)
    (hl : leaf < 2 ^ S.hp) (hM : 1 ≤ L → M = xmssRoot S (L - 1) (tree * 2 ^ S.hp + leaf))
    (hc0 : 1 ≤ c0) :
    WireEq S.hp (htSignCachedAux S c0 cache croot c L M tree leaf) (htSignAux S c L M tree leaf) := by
  induction c generalizing L M tree leaf with
  | zero => exact trivial
  | succ c ih =>
    have hmod : tree % 2 ^ S.hp < 2 ^ S.hp := Nat.mod_lt _ (Nat.two_pow_pos S.hp)
    have hnext : 1 ≤ L + 1 → xmssRoot S L tree =
        xmssRoot S (L + 1 - 1) (tree / 2 ^ S.hp * 2 ^ S.hp + tree % 2 ^ S.hp) := by
      intro _; rw [tree_decomp, Nat.add_sub_cancel]
    rw [htSignCachedAux, htSignAux]
    by_cases hL : c0 ≤ L
    · simp only [hL, ↓reduceIte]
      rw [xmss_sign_verify S hw L tree leaf M hl, hv.2 L tree hL]
      obtain ⟨hwots, hauth⟩ := hv.1 L tree leaf hL hl
      refine ⟨⟨?_, hauth⟩, ih (L + 1) _ (tree / 2 ^ S.hp) (tree % 2 ^ S.hp) hmod hnext⟩
      rw [hwots, ← hM (by omega)]
      rfl
    · simp only [hL, ↓reduceIte]
      rw [xmss_sign_verify S hw L tree leaf M hl]
      exact ⟨⟨rfl, fun _ _ => rfl⟩, ih (L + 1) _ (tree / 2 ^ S.hp) (tree % 2 ^ S.hp) hmod hnext⟩

/-- **Cached-top-layers equivalence.**  With any valid cache of layers >= c0 >= 1, the
    cached signer serialises exactly the uncached ht_sign, for every message and index. -/
theorem htSignCached_wire (S : HTScheme α σ) (hw : S.WotsComplete) (c0 d : Nat)
    (cache : Nat → Nat → Nat → XmssSig α σ) (croot : Nat → Nat → α)
    (hc0 : 1 ≤ c0) (hv : CacheValid S c0 cache croot) (M : α) (tree leaf : Nat)
    (hl : leaf < 2 ^ S.hp) :
    WireEq S.hp (htSignCachedAux S c0 cache croot d 0 M tree leaf) (htSign S d M tree leaf) :=
  htSignCachedAux_wire S hw c0 cache croot hv d 0 M tree leaf hl
    (fun h0 => absurd h0 (by omega)) hc0

/-- Cached signatures verify exactly like uncached ones. -/
theorem htSignCached_verify (S : HTScheme α σ) (hw : S.WotsComplete) (c0 d : Nat)
    (cache : Nat → Nat → Nat → XmssSig α σ) (croot : Nat → Nat → α)
    (hc0 : 1 ≤ c0) (hv : CacheValid S c0 cache croot) (M : α) (tree leaf : Nat)
    (hd : 1 ≤ d) (htree : tree < 2 ^ (S.hp * (d - 1))) (hl : leaf < 2 ^ S.hp) :
    htVerify S M (htSignCachedAux S c0 cache croot d 0 M tree leaf) tree leaf
      (xmssRoot S (d - 1) 0) := by
  unfold htVerify
  rw [htVerifyAux_wire S _ _ 0 M tree leaf (htSignCached_wire S hw c0 d cache croot hc0 hv M tree leaf hl)]
  exact ht_sign_verify S hw d M tree leaf hd htree hl

/-- Heap table of XMSS tree (L, t) built by `slhBuildTreeTable` (zeroed buffer T0). -/
def tableOf (S : HTScheme α σ) (T0 : Nat → α) (L t : Nat) : Nat → α :=
  heapTable (S.wpk L t) (S.HL L t) S.hp T0 S.hp

/-- The cache `slhCacheBuildJob` / `slhReduceJobs` serve: auth nodes from `slhCachedAuth`
    over the heap, cached root from heap slot 0, and the WOTS+ signature of the cached
    child root (phase-1 link signatures / phase-1 XMSS jobs sign the heap's slot 0). -/
def tableCache (S : HTScheme α σ) (T0 : Nat → α) : Nat → Nat → Nat → XmssSig α σ := fun L t i =>
  ⟨S.wsign L t i (tableOf S T0 (L - 1) (t * 2 ^ S.hp + i) 0),
    cachedAuth (tableOf S T0 L t) (2 ^ S.hp) i⟩

def tableRoot (S : HTScheme α σ) (T0 : Nat → α) (L t : Nat) : α := tableOf S T0 L t 0

theorem tableOf_root (S : HTScheme α σ) (T0 : Nat → α) (L t : Nat) :
    tableOf S T0 L t 0 = xmssRoot S L t :=
  heapTable_root (S.wpk L t) (S.HL L t) S.hp T0

/-- **The heap-table cache is valid** (closes audit A-4: `CacheValid` is now derived from
    the `slhBuildTreeTable` / `slhCachedAuth` model, not assumed). -/
theorem tableCache_valid (S : HTScheme α σ) (T0 : Nat → α) (c0 : Nat) :
    CacheValid S c0 (tableCache S T0) (tableRoot S T0) := by
  refine ⟨fun L t i _ hi => ⟨?_, fun l hl => ?_⟩, fun L t _ => tableOf_root S T0 L t⟩
  · show S.wsign L t i (tableOf S T0 (L - 1) (t * 2 ^ S.hp + i) 0) = _
    rw [tableOf_root]
  · exact cachedAuth_spec (S.wpk L t) (S.HL L t) S.hp T0 i l hi hl

/-- Hypertree signing with heap-table cached top layers (any c0 >= 1, i.e. any
    `layers` in {0, 1, 2} below d) serialises exactly ht_sign and verifies. -/
theorem htSignTable_wire_verify (S : HTScheme α σ) (hw : S.WotsComplete) (T0 : Nat → α)
    (c0 d : Nat) (hc0 : 1 ≤ c0) (M : α) (tree leaf : Nat) (hd : 1 ≤ d)
    (htree : tree < 2 ^ (S.hp * (d - 1))) (hl : leaf < 2 ^ S.hp) :
    WireEq S.hp (htSignCachedAux S c0 (tableCache S T0) (tableRoot S T0) d 0 M tree leaf)
      (htSign S d M tree leaf) ∧
    htVerify S M (htSignCachedAux S c0 (tableCache S T0) (tableRoot S T0) d 0 M tree leaf)
      tree leaf (xmssRoot S (d - 1) 0) :=
  ⟨htSignCached_wire S hw c0 d _ _ hc0 (tableCache_valid S T0 c0) M tree leaf hl,
    htSignCached_verify S hw c0 d _ _ hc0 (tableCache_valid S T0 c0) M tree leaf hd htree hl⟩

/-- PK.root written by `slhKeygen` (the tiled `slhTreeHash(height = h', first = 0)` over
    the top layer) equals the hypertree root that ht_verify checks against. -/
theorem keygen_root (S : HTScheme α σ) (d target : Nat) (st0 : THState α) (hp : 2 ≤ S.hp) :
    (slhTreeHashM (S.HL (d - 1) 0) (S.wpk (d - 1) 0) S.hp 0 target st0).root =
      xmssRoot S (d - 1) 0 := by
  have hs := (slhTreeHash_spec (S.HL (d - 1) 0) (S.wpk (d - 1) 0) S.hp 0 target st0 hp).1
  simp only [Nat.zero_mul] at hs
  exact hs

end Hypertree


/-! ### Part D: hypertree with concrete WOTS+ leaves -/

section WotsHypertree

variable {α : Type}

/-- Hypertree whose leaves are WOTS+ key pairs: chain hash `F L t i c j`, secret chain
    starts `sk L t i c`, compression `T L t i`, and message nodes turned into the
    FIPS 205 WOTS+ digit vector of their n-byte encoding `toBytes`. -/
def wotsScheme (hp len n : Nat) (F : Nat → Nat → Nat → Nat → Nat → α → α)
    (T : Nat → Nat → Nat → List α → α) (sk : Nat → Nat → Nat → Nat → α)
    (HL : Nat → Nat → Nat → Nat → α → α → α) (toBytes : α → Nat → Nat) :
    HTScheme α (Nat → α) where
  hp := hp
  wpk L t i := PqProofs.SlhDsaWots.wotsPkGen len (F L t i) (T L t i) (sk L t i)
  HL := HL
  wsign L t i M :=
    PqProofs.SlhDsaWots.wotsSign (F L t i) (sk L t i)
      (PqProofs.SlhDsaEncoding.wotsDigits n (toBytes M))
  wverify L t i σ M :=
    PqProofs.SlhDsaWots.wotsPkFromSig len (F L t i) (T L t i) σ
      (PqProofs.SlhDsaEncoding.wotsDigits n (toBytes M))

theorem wotsScheme_complete (hp len n : Nat) (F : Nat → Nat → Nat → Nat → Nat → α → α)
    (T : Nat → Nat → Nat → List α → α) (sk : Nat → Nat → Nat → Nat → α)
    (HL : Nat → Nat → Nat → Nat → α → α → α) (toBytes : α → Nat → Nat) :
    (wotsScheme hp len n F T sk HL toBytes).WotsComplete := by
  intro L t i M
  exact PqProofs.SlhDsaWots.wots_sign_verify_digits len (F L t i) (T L t i) n (toBytes M) (sk L t i)

/-- Tree-index width h - h' = h' (d - 1) for every approved parameter set. -/
theorem treeBits_eq (r : PqProofs.SlhDsaParams.Row) :
    r.geom.h - r.geom.hp = r.geom.hp * (r.geom.d - 1) := by
  cases r <;> decide

theorem d_pos (r : PqProofs.SlhDsaParams.Row) : 1 ≤ r.geom.d := by cases r <;> decide

/-- **SLH-DSA hypertree completeness with WOTS+ leaves.**  For every approved parameter
    set geometry, every message node, every idx_tree < 2^(h - h') and idx_leaf < 2^h',
    ht_verify accepts ht_sign under PK.root (no hypotheses on the hash functions). -/
theorem slh_ht_sign_verify (r : PqProofs.SlhDsaParams.Row) (F : Nat → Nat → Nat → Nat → Nat → α → α)
    (T : Nat → Nat → Nat → List α → α) (sk : Nat → Nat → Nat → Nat → α)
    (HL : Nat → Nat → Nat → Nat → α → α → α) (toBytes : α → Nat → Nat) (M : α) (tree leaf : Nat)
    (htree : tree < 2 ^ (r.geom.h - r.geom.hp)) (hl : leaf < 2 ^ r.geom.hp) :
    let S := wotsScheme r.geom.hp r.geom.len r.geom.n F T sk HL toBytes
    htVerify S M (htSign S r.geom.d M tree leaf) tree leaf (xmssRoot S (r.geom.d - 1) 0) := by
  intro S
  rw [treeBits_eq] at htree
  exact ht_sign_verify S (wotsScheme_complete _ _ _ F T sk HL toBytes) r.geom.d M tree leaf
    (d_pos r) htree hl

/-- **Keygen, WOTS+ leaves, all parameter sets.**  The PK.root that `slhKeygen` computes
    with the tiled treehash is the root ht_verify checks against, and ht_verify accepts
    ht_sign under it. -/
theorem slh_keygen_root (r : PqProofs.SlhDsaParams.Row) (F : Nat → Nat → Nat → Nat → Nat → α → α)
    (T : Nat → Nat → Nat → List α → α) (sk : Nat → Nat → Nat → Nat → α)
    (HL : Nat → Nat → Nat → Nat → α → α → α) (toBytes : α → Nat → Nat) (st0 : THState α) :
    let S := wotsScheme r.geom.hp r.geom.len r.geom.n F T sk HL toBytes
    (slhTreeHashM (S.HL (r.geom.d - 1) 0) (S.wpk (r.geom.d - 1) 0) S.hp 0 0 st0).root =
      xmssRoot S (r.geom.d - 1) 0 := by
  intro S
  exact keygen_root S r.geom.d 0 st0 (by have := PqProofs.SlhDsaParams.hp_ge_3 r; exact Nat.le_trans (by decide) this)

/-- **Cached top layers, WOTS+ leaves, all parameter sets.**  For every approved geometry
    and any c0 >= 1, signing with the `slhBuildTreeTable` heap cache serialises exactly
    ht_sign and verifies under PK.root (no hypotheses on the hashes or the cache). -/
theorem slh_htSignTable_wire_verify (r : PqProofs.SlhDsaParams.Row)
    (F : Nat → Nat → Nat → Nat → Nat → α → α)
    (T : Nat → Nat → Nat → List α → α) (sk : Nat → Nat → Nat → Nat → α)
    (HL : Nat → Nat → Nat → Nat → α → α → α) (toBytes : α → Nat → Nat) (T0 : Nat → α) (c0 : Nat)
    (hc0 : 1 ≤ c0) (M : α) (tree leaf : Nat)
    (htree : tree < 2 ^ (r.geom.h - r.geom.hp)) (hl : leaf < 2 ^ r.geom.hp) :
    let S := wotsScheme r.geom.hp r.geom.len r.geom.n F T sk HL toBytes
    WireEq S.hp (htSignCachedAux S c0 (tableCache S T0) (tableRoot S T0) r.geom.d 0 M tree leaf)
      (htSign S r.geom.d M tree leaf) ∧
    htVerify S M (htSignCachedAux S c0 (tableCache S T0) (tableRoot S T0) r.geom.d 0 M tree leaf)
      tree leaf (xmssRoot S (r.geom.d - 1) 0) := by
  intro S
  rw [treeBits_eq] at htree
  exact htSignTable_wire_verify S (wotsScheme_complete _ _ _ F T sk HL toBytes) T0 c0 r.geom.d hc0
    M tree leaf (d_pos r) htree hl

end WotsHypertree

/-! ### Part E: release checks (`slhNodeDiff`, `slhJobDiff`) and primary/twin detection -/

section Diff

variable {α : Type}

theorem xor_eq_zero_iff (x y : Nat) : x ^^^ y = 0 ↔ x = y := by
  constructor
  · intro h
    have := congrArg (· ^^^ y) h
    simpa [Nat.xor_assoc, Nat.xor_self] using this
  · intro h; subst h; exact Nat.xor_self x

/-- `slhNodeDiff(a, b, n)` (trees.clvr) with `b` of length blen: the OR over i < k of
    a[i] ^ b[i] restricted to i < n and i < blen.  The kernel runs k = 32. -/
def diffAcc (a b : Nat → Nat) (n blen : Nat) : Nat → Nat
  | 0 => 0
  | i + 1 => diffAcc a b n blen i ||| (if i < n ∧ i < blen then a i ^^^ b i else 0)

def nodeDiff (a b : Nat → Nat) (n blen : Nat) : Nat := diffAcc a b n blen 32

theorem diffAcc_eq_zero (a b : Nat → Nat) (n blen k : Nat) :
    diffAcc a b n blen k = 0 ↔ ∀ i, i < k → i < n → i < blen → a i = b i := by
  induction k with
  | zero => simp [diffAcc]
  | succ k ih =>
    simp only [diffAcc, Nat.or_eq_zero_iff, ih]
    constructor
    · intro hk i hi hn hb
      by_cases hik : i < k
      · exact hk.1 i hik hn hb
      · have hik' : i = k := by omega
        subst hik'
        have h2 := hk.2
        rw [ite_eq_left_of_eq_true _ _ (eq_true ⟨hn, hb⟩)] at h2
        exact (xor_eq_zero_iff _ _).1 h2
    · intro h
      refine ⟨fun i hi => h i (by omega), ?_⟩
      by_cases hc : k < n ∧ k < blen
      · rw [ite_eq_left_of_eq_true _ _ (eq_true hc)]
        exact (xor_eq_zero_iff _ _).2 (h k (by omega) hc.1 hc.2)
      · rw [ite_eq_right_of_eq_false _ _ (eq_false hc)]

/-- `slhNodeDiff` is zero exactly when the first n bytes agree (n <= 32, n <= |b|). -/
theorem nodeDiff_eq_zero (a b : Nat → Nat) (n blen : Nat) (hn : n ≤ 32) (hb : n ≤ blen) :
    nodeDiff a b n blen = 0 ↔ ∀ i, i < n → a i = b i := by
  unfold nodeDiff
  rw [diffAcc_eq_zero]
  exact ⟨fun h i hi => h i (by omega) hi (by omega), fun h i _ hi _ => h i hi⟩

/-- `slhJobDiff(a, b)` (jobs.clvr): 1 on a length mismatch, else the OR of byte xors. -/
def jobDiff (a b : List Nat) : Nat :=
  if a.length ≠ b.length then 1
  else diffAcc (fun i => a.getD i 0) (fun i => b.getD i 0) a.length b.length a.length

theorem jobDiff_eq_zero (a b : List Nat) : jobDiff a b = 0 ↔ a = b := by
  unfold jobDiff
  by_cases hl : a.length = b.length
  · rw [ite_eq_right_of_eq_false _ _ (eq_false (fun h => h hl)), diffAcc_eq_zero]
    constructor
    · intro h
      apply List.ext_getElem hl
      intro i h1 h2
      have := h i h1 h1 h2
      simpa [List.getD_eq_getElem?_getD, h1, h2] using this
    · intro h; subst h; intro _ _ _ _; rfl
  · rw [ite_eq_left_of_eq_true _ _ (eq_true hl)]
    exact ⟨fun h => absurd h (by decide), fun h => absurd (congrArg List.length h) hl⟩

/-- **Primary/twin detection soundness (part jobs).**  `slhForsPartJob` and
    `slhXmssPartJob` compute each part root twice (primary with auth capture, twin
    without), and every consumer compares them with `slhNodeDiff`.  The twin is the
    spec node; hence the check passes exactly when the primary's n wire bytes equal the
    spec root's: a fault that changes a released root byte is always detected, and a
    fault-free primary always passes. -/
theorem part_twin_detect (H : Nat → Nat → α → α → α) (leaf : Nat → α) (enc : α → Nat → Nat)
    (bh s target : Nat) (st0 st1 : THState α) (primary : Nat → Nat) (n blen : Nat)
    (hbh : 2 ≤ bh) (hn : n ≤ 32) (hb : n ≤ blen) :
    (nodeDiff primary (enc (slhTreeHashM H leaf bh (s * 2 ^ bh) target st1).root) n blen = 0 ↔
      ∀ i, i < n → primary i = enc (node leaf H bh s) i) ∧
    nodeDiff (enc (slhTreeHashM H leaf bh (s * 2 ^ bh) target st0).root)
      (enc (slhTreeHashM H leaf bh (s * 2 ^ bh) target st1).root) n blen = 0 := by
  rw [nodeDiff_eq_zero _ _ n blen hn hb, nodeDiff_eq_zero _ _ n blen hn hb,
    (slhTreeHash_spec H leaf bh s target st0 hbh).1, (slhTreeHash_spec H leaf bh s target st1 hbh).1]
  exact ⟨Iff.rfl, fun _ _ => rfl⟩

/-- **Primary/twin detection soundness (joins).**  `slhJoinFors` / `slhJoinXmss` reduce
    the primary column and, independently, the twin column of the part rows; the twin
    join is node(bh + upper, M), so `slhNodeDiff(out, twin)` accepts exactly when the
    primary joined root matches the spec root on all n bytes. -/
theorem join_twin_detect (H : Nat → Nat → α → α → α) (leaf : Nat → α) (enc : α → Nat → Nat)
    (bh upper M target : Nat) (st1 : THState α) (primary : Nat → Nat) (n blen : Nat)
    (hbh : 2 ≤ bh) (ht : target < 2 ^ (bh + upper)) (hn : n ≤ 32) (hb : n ≤ blen) :
    nodeDiff primary (enc (joinRoot H leaf bh upper M target st1)) n blen = 0 ↔
      ∀ i, i < n → primary i = enc (node leaf H (bh + upper) M) i := by
  rw [nodeDiff_eq_zero _ _ n blen hn hb, (join_spec H leaf bh upper M target st1 hbh ht).1]

end Diff

end PqProofs.SlhDsaTrees
