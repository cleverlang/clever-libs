/-
  PqProofs/SlhDsaFors.lean

  FIPS 205 FORS (Alg. 14-17) against the kernels in `src/slhdsa/slhdsa.clvr`
  (`slhForsIndex`, `slhForsSign`, `slhForsSmallTrees`, `slhForsFromSig`).

  Part A  index extraction: the kernel's per-tree `slhForsIndex` over all k trees is
          exactly indices = base_2b(md, a, k), for every approved parameter set.
  Part B  literal FIPS 205 fors_node / fors_sign / fors_pkFromSig (Alg. 15-17) over
          abstract PRF, F, H, T (ADRS fields made explicit as arguments): the Alg. 16
          auth node fors_node(i 2^(a-j) + ((idx >> j) xor 1), j) and the Alg. 17
          even/odd climb with treeIndex / 2 or (treeIndex - 1) / 2.  Round trip:
          fors_pkFromSig(fors_sign(md), md) = PK_FORS for every md.
  Part C  kernel side: the `slhForsFromSig` lane loop (index & 1 select, index >> 1)
          equals Alg. 17 per tree for EVERY signature, and the kernel's FORS signature
          (tiled `slhTreeHash` for a >= 10, `slhForsSmallTrees` for a <= 9) carries the
          Alg. 16 auth path and secret leaf.
  Part D  address uniqueness: FORS tree-node and PRF addresses of distinct
          (tree, height, index) triples serialise to distinct ADRS bytes across all k
          trees, for every parameter set.
-/

import PqProofs.SlhDsaTrees
import PqProofs.SlhDsaAddress

namespace PqProofs.SlhDsaFors

open PqProofs.SlhDsaTrees PqProofs.SlhDsaParams PqProofs.SlhDsaEncoding PqProofs.SlhDsaAddress

/-! ### Part A: index extraction -/

/-- Every kernel FORS index is an a-bit value. -/
theorem slhForsIndex_lt (p : ParamSet) (X : Nat → Nat) (hX : ∀ j, X j < 256) (t : Nat)
    (ht : t < p.geom.k) : slhForsIndex X t p.geom.a < 2 ^ p.geom.a := by
  rw [show p.geom = p.row.geom from rfl] at *
  rw [slhForsIndex_eq_base2b p.row X hX t ht, base2b_digit X _ _ t hX ht]
  exact window_lt _ _ _

/-- **FORS index extraction.**  For every approved parameter set (a in {6, 8, 9, 12, 14})
    and every digest, the k kernel windows are exactly base_2b(md, a, k). -/
theorem fors_indices_eq_base2b (p : ParamSet) (X : Nat → Nat) (hX : ∀ j, X j < 256) :
    (List.range p.geom.k).map (fun t => slhForsIndex X t p.geom.a) =
      base2b X p.geom.a p.geom.k := by
  rw [show p.geom = p.row.geom from rfl]
  apply List.ext_getElem
  · rw [List.length_map, List.length_range, base2b_length X _ _ hX]
  · intro i h1 h2
    rw [List.getElem_map, List.getElem_range]
    have hi : i < p.row.geom.k := by simpa using h1
    rw [slhForsIndex_eq_base2b p.row X hX i hi, List.getD_eq_getElem?_getD,
      List.getElem?_eq_getElem h2]
    rfl

/-! ### Part B: literal FIPS 205 FORS -/

section Spec

variable {α : Type}

/-- Abstract FORS hashes.  PK.seed, the hypertree tree address and the key-pair address
    are fixed for one signature and folded in; the remaining ADRS fields are explicit:
    `prf i`   fors_skGen at tree index i (Alg. 14),
    `F i sk`  leaf hash with tree height 0, tree index i,
    `H z i`   node hash with tree height z, tree index i,
    `T`       the FORS_ROOTS compression of the k roots. -/
structure ForsHash (α : Type) where
  prf : Nat → α
  F : Nat → α → α
  H : Nat → Nat → α → α → α
  T : List α → α

/-- Leaf i of the global forest: F(fors_skGen(i)). -/
def leafOf (Fh : ForsHash α) (i : Nat) : α := Fh.F i (Fh.prf i)

/-- Alg. 15 fors_node(i, z) (global tree index i, height z). -/
def forsNode (Fh : ForsHash α) (z i : Nat) : α := node (leafOf Fh) Fh.H z i

/-- One tree of a FORS signature: the secret leaf and the a auth nodes. -/
structure ForsTreeSig (α : Type) where
  sk : α
  auth : Nat → α

/-- Alg. 16, tree i with idx = indices[i]:
    SK = fors_skGen(i 2^a + idx); AUTH[j] = fors_node(i 2^(a-j) + ((idx / 2^j) xor 1), j). -/
def forsSignTree (Fh : ForsHash α) (a i idx : Nat) : ForsTreeSig α :=
  ⟨Fh.prf (i * 2 ^ a + idx), fun j => forsNode Fh j (i * 2 ^ (a - j) + ((idx / 2 ^ j) ^^^ 1))⟩

/-- Alg. 17 inner loop on (node[0], treeIndex): if idx / 2^j is even,
    treeIndex := treeIndex / 2 and node := H(node, auth[j]); otherwise
    treeIndex := (treeIndex - 1) / 2 and node := H(auth[j], node). -/
def forsClimb (H : Nat → Nat → α → α → α) (auth : Nat → α) (idx : Nat) : Nat → α × Nat → α × Nat
  | 0, s => s
  | j + 1, s =>
    if (idx / 2 ^ j) % 2 = 0 then
      (H (j + 1) ((forsClimb H auth idx j s).2 / 2) (forsClimb H auth idx j s).1 (auth j),
        (forsClimb H auth idx j s).2 / 2)
    else
      (H (j + 1) (((forsClimb H auth idx j s).2 - 1) / 2) (auth j) (forsClimb H auth idx j s).1,
        ((forsClimb H auth idx j s).2 - 1) / 2)

/-- Alg. 17, tree i: node[0] = F(i 2^a + idx, sk), then a climb levels. -/
def forsPkFromSigTree (Fh : ForsHash α) (a i idx : Nat) (sig : ForsTreeSig α) : α :=
  (forsClimb Fh.H sig.auth idx a (Fh.F (i * 2 ^ a + idx) sig.sk, i * 2 ^ a + idx)).1

/-- Alg. 16 over the index list (trees numbered from i). -/
def forsSignAux (Fh : ForsHash α) (a : Nat) : Nat → List Nat → List (ForsTreeSig α)
  | _, [] => []
  | i, idx :: rest => forsSignTree Fh a i idx :: forsSignAux Fh a (i + 1) rest

/-- The per-tree roots of Alg. 17. -/
def forsRootsAux (Fh : ForsHash α) (a : Nat) : Nat → List Nat → List (ForsTreeSig α) → List α
  | i, idx :: rest, s :: sigs => forsPkFromSigTree Fh a i idx s :: forsRootsAux Fh a (i + 1) rest sigs
  | _, _, _ => []

def forsSign (Fh : ForsHash α) (a : Nat) (indices : List Nat) : List (ForsTreeSig α) :=
  forsSignAux Fh a 0 indices

/-- Alg. 17 fors_pkFromSig. -/
def forsPkFromSig (Fh : ForsHash α) (a : Nat) (indices : List Nat) (sig : List (ForsTreeSig α)) : α :=
  Fh.T (forsRootsAux Fh a 0 indices sig)

/-- PK_FORS: T over the k tree roots fors_node(i, a). -/
def forsPk (Fh : ForsHash α) (a k : Nat) : α := Fh.T ((List.range k).map (forsNode Fh a))

/-- Global index of a node: G / 2^j = i 2^(a-j) + idx / 2^j for j <= a. -/
theorem global_div (a i idx j : Nat) (hj : j ≤ a) :
    (i * 2 ^ a + idx) / 2 ^ j = i * 2 ^ (a - j) + idx / 2 ^ j := by
  have e1 : 2 ^ a = 2 ^ j * 2 ^ (a - j) := by
    rw [← Nat.pow_add, Nat.add_sub_cancel' hj]
  rw [e1, Nat.mul_left_comm, Nat.mul_add_div (Nat.two_pow_pos _)]

/-- The Alg. 16 auth node is the Merkle sibling of the global leaf i 2^a + idx. -/
theorem forsSign_auth (Fh : ForsHash α) (a i idx j : Nat) (hj : j < a) :
    (forsSignTree Fh a i idx).auth j = authPath (leafOf Fh) Fh.H (i * 2 ^ a + idx) j := by
  show forsNode Fh j _ = node (leafOf Fh) Fh.H j _
  rw [global_div a i idx j (by omega), xor_one_add_even _ _ (by
    rw [pow_sub_succ a j hj, Nat.mul_left_comm]; exact Nat.mul_mod_right 2 _)]
  rfl

/-- Alg. 17 climb invariant: with the true auth path, after j levels the state is
    (fors_node(G / 2^j, j), G / 2^j) for the global leaf G = i 2^a + idx. -/
theorem forsClimb_spec (Fh : ForsHash α) (a i idx : Nat) (auth : Nat → α)
    (hauth : ∀ j, j < a → auth j = authPath (leafOf Fh) Fh.H (i * 2 ^ a + idx) j) (j : Nat)
    (hj : j ≤ a) :
    forsClimb Fh.H auth idx j (leafOf Fh (i * 2 ^ a + idx), i * 2 ^ a + idx) =
      (forsNode Fh j ((i * 2 ^ a + idx) / 2 ^ j), (i * 2 ^ a + idx) / 2 ^ j) := by
  induction j with
  | zero => simp [forsClimb, forsNode, node]
  | succ j ih =>
    rw [forsClimb, ih (by omega), hauth j (by omega)]
    have hq := global_div a i idx j (by omega)
    have hpar : (idx / 2 ^ j) % 2 = ((i * 2 ^ a + idx) / 2 ^ j) % 2 := by
      have hE : i * 2 ^ (a - j) = 2 * (i * 2 ^ (a - (j + 1))) := by
        rw [pow_sub_succ a j (by omega), Nat.mul_left_comm]
      rw [hq, hE]; omega
    rw [hpar, div_two_pow_succ]
    unfold authPath forsNode
    generalize (i * 2 ^ a + idx) / 2 ^ j = q
    rw [xor_one_eq]
    by_cases he : q % 2 = 0
    · simp only [he, ↓reduceIte]
      rw [node_succ, show 2 * (q / 2) = q by omega]
    · simp only [he, ↓reduceIte]
      rw [node_succ, show (q - 1) / 2 = q / 2 by omega, show 2 * (q / 2) = q - 1 by omega,
        show q - 1 + 1 = q by omega]

/-- Per-tree round trip: Alg. 17 on the Alg. 16 signature returns fors_node(i, a). -/
theorem forsTree_round_trip (Fh : ForsHash α) (a i idx : Nat) (hidx : idx < 2 ^ a) :
    forsPkFromSigTree Fh a i idx (forsSignTree Fh a i idx) = forsNode Fh a i := by
  unfold forsPkFromSigTree
  have h := forsClimb_spec Fh a i idx (forsSignTree Fh a i idx).auth
    (fun j hj => forsSign_auth Fh a i idx j hj) a (Nat.le_refl _)
  have hG : (i * 2 ^ a + idx) / 2 ^ a = i := by
    rw [global_div a i idx a (Nat.le_refl _), Nat.sub_self, Nat.pow_zero, Nat.mul_one,
      Nat.div_eq_of_lt hidx, Nat.add_zero]
  rw [hG] at h
  exact congrArg Prod.fst h

theorem forsRoots_round_trip (Fh : ForsHash α) (a : Nat) :
    ∀ (indices : List Nat) (i : Nat), (∀ x ∈ indices, x < 2 ^ a) →
      forsRootsAux Fh a i indices (forsSignAux Fh a i indices) =
        (List.range' i indices.length).map (forsNode Fh a)
  | [], _, _ => rfl
  | idx :: rest, i, h => by
    simp only [forsSignAux, forsRootsAux, List.length_cons, List.range'_succ, List.map_cons]
    rw [forsTree_round_trip Fh a i idx (h idx (List.mem_cons_self ..)),
      forsRoots_round_trip Fh a rest (i + 1) (fun x hx => h x (List.mem_cons_of_mem _ hx))]

/-- **FORS round trip (Alg. 16 / 17).**  For every index list with entries < 2^a (in
    particular indices = base_2b(md, a, k)), fors_pkFromSig(fors_sign(md), md) = PK_FORS. -/
theorem fors_sign_pkFromSig (Fh : ForsHash α) (a : Nat) (indices : List Nat)
    (h : ∀ x ∈ indices, x < 2 ^ a) :
    forsPkFromSig Fh a indices (forsSign Fh a indices) = forsPk Fh a indices.length := by
  unfold forsPkFromSig forsSign forsPk
  rw [forsRoots_round_trip Fh a indices 0 h, List.range_eq_range']

/-- Round trip at the live geometry: md digest bytes X, indices from the kernel windows. -/
theorem fors_round_trip_live (Fh : ForsHash α) (p : ParamSet) (X : Nat → Nat)
    (hX : ∀ j, X j < 256) :
    let indices := (List.range p.geom.k).map (fun t => slhForsIndex X t p.geom.a)
    forsPkFromSig Fh p.geom.a indices (forsSign Fh p.geom.a indices) = forsPk Fh p.geom.a p.geom.k := by
  intro indices
  have h : ∀ x ∈ indices, x < 2 ^ p.geom.a := by
    intro x hx
    obtain ⟨t, ht, rfl⟩ := List.mem_map.1 hx
    exact slhForsIndex_lt p X hX t (List.mem_range.1 ht)
  rw [fors_sign_pkFromSig Fh _ indices h]
  simp [indices]

end Spec

/-! ### Part C: kernel FORS -/

section Kernel

variable {α : Type}

/-- One lane of `slhForsFromSig`: index starts at (tree << a) + idx and node at
    F(index, sk); per level, `index & 1 == 0` keeps (node, auth[level]) else
    (auth[level], node), then index >>= 1 and node := H(level + 1, index, left, right). -/
def laneClimb (H : Nat → Nat → α → α → α) (auth : Nat → α) : Nat → α × Nat → α × Nat
  | 0, s => s
  | l + 1, s =>
    if (laneClimb H auth l s).2 &&& 1 = 0 then
      (H (l + 1) ((laneClimb H auth l s).2 >>> 1) (laneClimb H auth l s).1 (auth l),
        (laneClimb H auth l s).2 >>> 1)
    else
      (H (l + 1) ((laneClimb H auth l s).2 >>> 1) (auth l) (laneClimb H auth l s).1,
        (laneClimb H auth l s).2 >>> 1)

def slhForsFromSigLane (Fh : ForsHash α) (a tree idx : Nat) (sig : ForsTreeSig α) : α :=
  (laneClimb Fh.H sig.auth a (Fh.F (tree * 2 ^ a + idx) sig.sk, tree * 2 ^ a + idx)).1

theorem laneClimb_eq (H : Nat → Nat → α → α → α) (auth : Nat → α) (a i idx : Nat) (x : α)
    (l : Nat) (hl : l ≤ a) :
    laneClimb H auth l (x, i * 2 ^ a + idx) = forsClimb H auth idx l (x, i * 2 ^ a + idx) ∧
    (forsClimb H auth idx l (x, i * 2 ^ a + idx)).2 = (i * 2 ^ a + idx) / 2 ^ l := by
  induction l with
  | zero => exact ⟨rfl, by simp [forsClimb]⟩
  | succ l ih =>
    obtain ⟨h1, h2⟩ := ih (by omega)
    have hq := global_div a i idx l (by omega)
    have hpar : (idx / 2 ^ l) % 2 = ((i * 2 ^ a + idx) / 2 ^ l) % 2 := by
      have hE : i * 2 ^ (a - l) = 2 * (i * 2 ^ (a - (l + 1))) := by
        rw [pow_sub_succ a l (by omega), Nat.mul_left_comm]
      rw [hq, hE]; omega
    simp only [laneClimb, forsClimb]
    rw [h1, h2, Nat.and_one_is_mod, Nat.shiftRight_eq_div_pow, Nat.pow_one, hpar,
      div_two_pow_succ]
    generalize (i * 2 ^ a + idx) / 2 ^ l = q
    generalize (forsClimb H auth idx l (x, i * 2 ^ a + idx)).1 = nd
    by_cases he : q % 2 = 0
    · simp [he]
    · simp only [he, ↓reduceIte]
      rw [show (q - 1) / 2 = q / 2 by omega]
      exact ⟨rfl, rfl⟩

/-- **Kernel verification equals Alg. 17** on every tree for every (possibly forged)
    signature: the `slhForsFromSig` lane loop computes fors_pkFromSig's tree root. -/
theorem slhForsFromSig_eq_alg17 (Fh : ForsHash α) (a i idx : Nat) (sig : ForsTreeSig α) :
    slhForsFromSigLane Fh a i idx sig = forsPkFromSigTree Fh a i idx sig := by
  unfold slhForsFromSigLane forsPkFromSigTree
  rw [(laneClimb_eq Fh.H sig.auth a i idx _ a (Nat.le_refl _)).1]

/-- Kernel FORS root list: one lane per tree (the four lanes of a group are hashed
    independently by `slhTweakBatch4`), roots stored at tree * n. -/
def slhForsRoots (Fh : ForsHash α) (a : Nat) : Nat → List Nat → List (ForsTreeSig α) → List α
  | i, idx :: rest, s :: sigs => slhForsFromSigLane Fh a i idx s :: slhForsRoots Fh a (i + 1) rest sigs
  | _, _, _ => []

theorem slhForsRoots_eq (Fh : ForsHash α) (a : Nat) :
    ∀ (i : Nat) (idxs : List Nat) (sigs : List (ForsTreeSig α)),
      slhForsRoots Fh a i idxs sigs = forsRootsAux Fh a i idxs sigs
  | _, [], _ => rfl
  | _, _ :: _, [] => rfl
  | i, idx :: rest, s :: sigs => by
    simp only [slhForsRoots, forsRootsAux]
    rw [slhForsFromSig_eq_alg17, slhForsRoots_eq Fh a (i + 1) rest sigs]

/-- `slhForsFromSig` output (T over the lane roots) = Alg. 17 fors_pkFromSig. -/
theorem slhForsFromSig_eq_pkFromSig (Fh : ForsHash α) (a : Nat) (indices : List Nat)
    (sig : List (ForsTreeSig α)) :
    Fh.T (slhForsRoots Fh a 0 indices sig) = forsPkFromSig Fh a indices sig := by
  rw [slhForsRoots_eq]; rfl

/-- **Kernel FORS signing = Alg. 16 (all 12 parameter sets).**  For tree t and leaf
    idx < 2^a, the kernel's FORS signature element — secret leaf PRF((t << a) + idx), as
    in Alg. 16 by construction — carries the Alg. 16 auth path on every level, and the
    emitted root is fors_node(t, a):
    * a >= 10 (and the generic path): the tiled `slhTreeHash(height = a)`;
    * a <= 9: `slhForsSmallTrees`, four height-(a - 2) subtree passes sharing the
      signature buffer, then the two upper levels on the 4-node top array. -/
theorem slhForsSign_eq_alg16 (Fh : ForsHash α) (p : ParamSet) (t idx : Nat) (st0 : THState α)
    (hidx : idx < 2 ^ p.geom.a) :
    (slhTreeHashM Fh.H (leafOf Fh) p.geom.a (t * 2 ^ p.geom.a) (t * 2 ^ p.geom.a + idx) st0).root =
      forsNode Fh p.geom.a t ∧
    (∀ j, j < p.geom.a →
      (slhTreeHashM Fh.H (leafOf Fh) p.geom.a (t * 2 ^ p.geom.a) (t * 2 ^ p.geom.a + idx) st0).auth j =
        (forsSignTree Fh p.geom.a t idx).auth j) ∧
    (p.geom.a ≤ 9 →
      joinRoot Fh.H (leafOf Fh) (p.geom.a - 2) 2 t idx st0 = forsNode Fh p.geom.a t ∧
      (∀ j, j < p.geom.a - 2 →
        (threadParts Fh.H (leafOf Fh) (p.geom.a - 2) 2 t idx 4 st0).auth j =
          (forsSignTree Fh p.geom.a t idx).auth j) ∧
      ∀ lv, lv < 2 → smallAuth (leafOf Fh) Fh.H p.geom.a t idx st0 lv =
        (forsSignTree Fh p.geom.a t idx).auth (p.geom.a - 2 + lv)) := by
  have hg := kernel_guards p
  have hts : (t * 2 ^ p.geom.a + idx) / 2 ^ p.geom.a = t := by
    rw [Nat.mul_comm, Nat.mul_add_div (Nat.two_pow_pos _), Nat.div_eq_of_lt hidx, Nat.add_zero]
  obtain ⟨hR, hA, _⟩ := slhTreeHash_spec Fh.H (leafOf Fh) p.geom.a t (t * 2 ^ p.geom.a + idx) st0
    (by omega)
  refine ⟨hR, fun j hj => by rw [hA hts j hj, forsSign_auth Fh _ t idx j hj], fun hs => ?_⟩
  obtain ⟨s1, _, s3⟩ := fors_small_live (leafOf Fh) Fh.H p t idx st0 hidx hs
  refine ⟨s1, fun j hj => ?_, fun lv hlv => ?_⟩
  · rw [fors_small_threaded (leafOf Fh) Fh.H p t idx st0 hidx hs j hj,
      forsSign_auth Fh _ t idx j (by omega)]
  · rw [s3 lv hlv, forsSign_auth Fh _ t idx _ (by omega)]

end Kernel

/-! ### Part D: address uniqueness across the k trees -/

/-- Tree index of node (tree i, height z, local index j) in a height-a FORS forest. -/
def forsIndex (a i z j : Nat) : Nat := i * 2 ^ (a - z) + j

theorem forsIndex_lt (p : ParamSet) (i z j : Nat) (hi : i < p.geom.k) (hz : z ≤ p.geom.a)
    (hj : j < 2 ^ (p.geom.a - z)) : forsIndex p.geom.a i z j < 2 ^ 32 := by
  unfold forsIndex
  have hk := k_le_35 p.row
  have ha := a_le_14 p.row
  have h1 : i * 2 ^ (p.geom.a - z) + j < (i + 1) * 2 ^ (p.geom.a - z) := by
    rw [Nat.add_mul, Nat.one_mul]; omega
  have h2 : (i + 1) * 2 ^ (p.geom.a - z) ≤ 35 * 2 ^ 14 :=
    Nat.mul_le_mul (by show i + 1 ≤ 35; have : i < p.row.geom.k := hi; omega)
      (Nat.pow_le_pow_right (by decide) (by have : p.geom.a ≤ 14 := ha; omega))
  have h3 : 35 * 2 ^ 14 < 2 ^ 32 := by decide
  omega

theorem forsIndex_inj (a i1 i2 z j1 j2 : Nat) (hj1 : j1 < 2 ^ (a - z)) (hj2 : j2 < 2 ^ (a - z))
    (h : forsIndex a i1 z j1 = forsIndex a i2 z j2) : i1 = i2 ∧ j1 = j2 := by
  unfold forsIndex at h
  have hd : ∀ i j, j < 2 ^ (a - z) → (i * 2 ^ (a - z) + j) / 2 ^ (a - z) = i := by
    intro i j hj
    rw [Nat.mul_comm, Nat.mul_add_div (Nat.two_pow_pos _), Nat.div_eq_of_lt hj, Nat.add_zero]
  have hi : i1 = i2 := by rw [← hd i1 j1 hj1, h, hd i2 j2 hj2]
  subst hi
  exact ⟨rfl, by omega⟩

/-- **FORS ADRS uniqueness.**  Within one FORS instance (hypertree tree T < 2^64,
    key pair kp < 2^32), two FORS_TREE addresses (tree i, height z, local index j) with
    i < k, z <= a, j < 2^(a-z) serialise to the same 32 ADRS bytes only if the triples
    are equal, for every approved parameter set. -/
theorem fors_tree_adrs_unique (p : ParamSet) (T kp : Nat) (hT : T < 2 ^ 64) (hkp : kp < 2 ^ 32)
    (i1 z1 j1 i2 z2 j2 : Nat) (hi1 : i1 < p.geom.k) (hi2 : i2 < p.geom.k)
    (hz1 : z1 ≤ p.geom.a) (hz2 : z2 ≤ p.geom.a)
    (hj1 : j1 < 2 ^ (p.geom.a - z1)) (hj2 : j2 < 2 ^ (p.geom.a - z2))
    (h : toBytes (forsTreeAdrs T kp z1 (forsIndex p.geom.a i1 z1 j1)) =
      toBytes (forsTreeAdrs T kp z2 (forsIndex p.geom.a i2 z2 j2))) :
    i1 = i2 ∧ z1 = z2 ∧ j1 = j2 := by
  have ha := a_le_14 p.row
  have hl1 := forsIndex_lt p i1 z1 j1 hi1 hz1 hj1
  have hl2 := forsIndex_lt p i2 z2 j2 hi2 hz2 hj2
  have e := toBytes_injective _ _
    ⟨by show (0 : Nat) < 2 ^ 32; decide, hT, by show (3 : Nat) < 2 ^ 32; decide, hkp,
      by show z1 < 2 ^ 32; have : p.geom.a ≤ 14 := ha; omega, hl1⟩
    ⟨by show (0 : Nat) < 2 ^ 32; decide, hT, by show (3 : Nat) < 2 ^ 32; decide, hkp,
      by show z2 < 2 ^ 32; have : p.geom.a ≤ 14 := ha; omega, hl2⟩ h
  simp only [forsTreeAdrs, Adrs.mk.injEq, true_and] at e
  obtain ⟨hz, hidx⟩ := e
  subst hz
  obtain ⟨hi, hj⟩ := forsIndex_inj p.geom.a i1 i2 z1 j1 j2 hj1 hj2 hidx
  exact ⟨hi, rfl, hj⟩

/-- **FORS PRF ADRS uniqueness.**  The k secret-leaf PRF addresses (tree index
    i 2^a + idx) are pairwise distinct as bytes, and never collide with a FORS_TREE
    address (different type field). -/
theorem fors_prf_adrs_unique (p : ParamSet) (T kp : Nat) (hT : T < 2 ^ 64) (hkp : kp < 2 ^ 32)
    (i1 idx1 i2 idx2 : Nat) (hi1 : i1 < p.geom.k) (hi2 : i2 < p.geom.k)
    (hx1 : idx1 < 2 ^ p.geom.a) (hx2 : idx2 < 2 ^ p.geom.a) :
    (toBytes (forsPrfAdrs T kp (forsIndex p.geom.a i1 0 idx1)) =
      toBytes (forsPrfAdrs T kp (forsIndex p.geom.a i2 0 idx2)) → i1 = i2 ∧ idx1 = idx2) ∧
    ∀ z j, toBytes (forsPrfAdrs T kp (forsIndex p.geom.a i1 0 idx1)) ≠
      toBytes (forsTreeAdrs T kp z j) := by
  have hl1 := forsIndex_lt p i1 0 idx1 hi1 (Nat.zero_le _) (by simpa using hx1)
  have hl2 := forsIndex_lt p i2 0 idx2 hi2 (Nat.zero_le _) (by simpa using hx2)
  refine ⟨fun h => ?_, fun z j h => ?_⟩
  · have e := toBytes_injective _ _
      ⟨by show (0 : Nat) < 2 ^ 32; decide, hT, by show (6 : Nat) < 2 ^ 32; decide, hkp,
        by show (0 : Nat) < 2 ^ 32; decide, hl1⟩
      ⟨by show (0 : Nat) < 2 ^ 32; decide, hT, by show (6 : Nat) < 2 ^ 32; decide, hkp,
        by show (0 : Nat) < 2 ^ 32; decide, hl2⟩ h
    simp only [forsPrfAdrs, Adrs.mk.injEq, true_and] at e
    exact forsIndex_inj p.geom.a i1 i2 0 idx1 idx2 (by simpa using hx1) (by simpa using hx2) e
  · -- byte 19 is the low byte of the 4-byte type field: 6 vs 3
    have := congrArg (fun l => l.getD 19 0) h
    simp [toBytes, forsPrfAdrs, forsTreeAdrs, be4, be8, be12] at this

end PqProofs.SlhDsaFors
