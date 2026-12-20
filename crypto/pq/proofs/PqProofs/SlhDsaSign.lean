/-
  PqProofs/SlhDsaSign.lean

  FIPS 205 end-to-end: hypertree, message encoding, Alg. 18-20 composition and the
  hardened release of the kernel signer.

  Part A  ht_sign / ht_verify round trip as a Bool check (`= true`).
  Part B  M' encodings: the kernel `slhMessagePrefix` (message.clvr) followed by M (pure)
          or PH(M) (pre-hash) is the FIPS 205 Alg. 22-25 M'; ctx > 255 is rejected;
          pure and pre-hash M' never collide, and each encoding is injective
          (context, OID and payload are recovered).  The 12-entry OID / digest tables
          are checked against the NIST arcs and output lengths.
  Part C  Alg. 18-20 over abstract hashes: slh_sign_internal / slh_verify_internal and
          the sign-then-verify round trip for every approved parameter set.
  Part D  kernel verifier `slhVerifyDigest` (slhdsa.clvr): index extraction
          (`slhIndices`, `slhForsIndex`), `slhForsFromSig`, the per-layer
          `slhWotsFromSig` scheduler + `slhRootFromAuth`, and the final `slhNodeDiff`
          check, equal Alg. 20 for EVERY digest and EVERY (possibly forged) signature.
          Both WOTS+ recovery paths are covered: the public scheduler
          (`slhWotsFromSig`) and the candidate path (`slhWotsRecoverPrivate`).
          Hardened release soundness: whenever the signer (`slhSignMessage`, which
          always runs its release checks) or `slhJoinJob` phase 1 releases a signature,
          the passed checks and the kernel verify chain imply that FIPS 205
          slh_verify_internal accepts it under PK, provided SK embeds PK (key
          consistency, as written by `slhKeygen`).

  Modelling boundary: hash functions are abstract (PK.seed folded in); a signature is
  given already parsed into its R, k FORS elements and d XMSS layers; nodes are values
  of a type α with an n-byte wire encoding `enc` that is injective on n bytes.
-/

import PqProofs.SlhDsaFors

namespace PqProofs.SlhDsaSign

open PqProofs.SlhDsaTrees PqProofs.SlhDsaParams PqProofs.SlhDsaEncoding PqProofs.SlhDsaFors
open PqProofs.SlhDsaWots

/-! ### Part A: hypertree round trip as a Bool check -/

section HtBool

variable {α σ : Type} [DecidableEq α]

/-- Alg. 13 ht_verify as the Bool the kernel returns. -/
def htVerifyB (S : HTScheme α σ) (M : α) (sig : List (XmssSig α σ)) (tree leaf : Nat)
    (pkRoot : α) : Bool :=
  decide (htVerifyAux S sig 0 M tree leaf = pkRoot)

theorem htVerifyB_iff (S : HTScheme α σ) (M : α) (sig : List (XmssSig α σ)) (tree leaf : Nat)
    (pkRoot : α) : htVerifyB S M sig tree leaf pkRoot = true ↔ htVerify S M sig tree leaf pkRoot := by
  simp [htVerifyB, htVerify]

/-- **ht_sign / ht_verify round trip (Bool).** -/
theorem ht_sign_verify_bool (S : HTScheme α σ) (hw : S.WotsComplete) (d : Nat) (M : α)
    (tree leaf : Nat) (hd : 1 ≤ d) (htree : tree < 2 ^ (S.hp * (d - 1))) (hl : leaf < 2 ^ S.hp) :
    htVerifyB S M (htSign S d M tree leaf) tree leaf (xmssRoot S (d - 1) 0) = true :=
  (htVerifyB_iff _ _ _ _ _ _).2 (ht_sign_verify S hw d M tree leaf hd htree hl)

/-- The same with WOTS+ leaves at the geometry of every approved parameter set. -/
theorem slh_ht_sign_verify_bool (p : ParamSet) (F : Nat → Nat → Nat → Nat → Nat → α → α)
    (T : Nat → Nat → Nat → List α → α) (sk : Nat → Nat → Nat → Nat → α)
    (HL : Nat → Nat → Nat → Nat → α → α → α) (enc : α → Nat → Nat) (M : α) (tree leaf : Nat)
    (htree : tree < 2 ^ (p.geom.h - p.geom.hp)) (hl : leaf < 2 ^ p.geom.hp) :
    let S := wotsScheme p.geom.hp p.geom.len p.geom.n F T sk HL enc
    htVerifyB S M (htSign S p.geom.d M tree leaf) tree leaf (xmssRoot S (p.geom.d - 1) 0) = true :=
  (htVerifyB_iff _ _ _ _ _ _).2 (slh_ht_sign_verify p.row F T sk HL enc M tree leaf htree hl)

end HtBool

/-! ### Part B: M' encodings (pure and pre-hash) -/

section Encoding

/-- Final arc of the NIST hash OID 2.16.840.1.101.3.4.2.x, by kernel ph id 1 .. 12
    (`SLH_OID_ARC`, message.clvr). -/
def oidArc : List Nat := [1, 3, 11, 12, 4, 2, 5, 6, 7, 8, 9, 10]

/-- Pre-hash output bytes by ph id (`SLH_DIGEST_BYTES`, message.clvr). -/
def digestBytes : List Nat := [32, 64, 32, 64, 28, 48, 28, 32, 28, 32, 48, 64]

/-- DER prefix 06 09 60 86 48 01 65 03 04 02 of every OID 2.16.840.1.101.3.4.2.x. -/
def derPrefix : List Nat := [0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02]

/-- The 11-byte DER OID of pre-hash function ph. -/
def oidBytes (ph : Nat) : List Nat := derPrefix ++ [oidArc.getD (ph - 1) 0]

/-- Reference table (FIPS 205 Sect. 10.2.2 and the NIST CSOR hash-algorithm arcs):
    (name, OID arc, output bits), listed in the kernel's ph order. -/
def phReference : List (String × Nat × Nat) :=
  [("SHA-256", 1, 256), ("SHA-512", 3, 512), ("SHAKE128", 11, 256), ("SHAKE256", 12, 512),
   ("SHA-224", 4, 224), ("SHA-384", 2, 384), ("SHA-512/224", 5, 224), ("SHA-512/256", 6, 256),
   ("SHA3-224", 7, 224), ("SHA3-256", 8, 256), ("SHA3-384", 9, 384), ("SHA3-512", 10, 512)]

/-- The kernel OID and digest-length tables match the reference for all 12 ph ids, the
    arcs are pairwise distinct, and the DER prefix encodes 2.16.840.1.101.3.4.2. -/
theorem ph_tables :
    oidArc = phReference.map (fun e => e.2.1) ∧
    digestBytes = phReference.map (fun e => e.2.2 / 8) ∧
    oidArc.Nodup ∧ oidArc.length = 12 ∧
    derPrefix = [6, 9, 2 * 40 + 16, 0x80 + 840 / 128, 840 % 128, 1, 101, 3, 4, 2] := by
  decide

/-- Kernel `slhMessagePrefix(ctx, mode, ph)`: empty for mode = internal (0) or
    |ctx| > 255; otherwise toByte(mode == prehash) || truncU8(|ctx|) || ctx, followed by
    the OID when mode = prehash (2) and 1 <= ph <= 12. -/
def messagePrefix (ctx : List Nat) (mode ph : Nat) : List Nat :=
  if mode = 0 ∨ ctx.length > 255 then []
  else if mode = 2 ∧ 1 ≤ ph ∧ ph ≤ 12 then
    ((if mode = 2 then 1 else 0) :: ctx.length % 256 :: ctx) ++ oidBytes ph
  else (if mode = 2 then 1 else 0) :: ctx.length % 256 :: ctx

/-- FIPS 205 Alg. 22 / 24: M' = toByte(0, 1) || toByte(|ctx|, 1) || ctx || M. -/
def pureMsg (ctx M : List Nat) : List Nat := 0 :: ctx.length :: (ctx ++ M)

/-- FIPS 205 Alg. 23 / 25: M' = toByte(1, 1) || toByte(|ctx|, 1) || ctx || OID || PH_M. -/
def prehashMsg (ctx oid phm : List Nat) : List Nat := 1 :: ctx.length :: (ctx ++ oid ++ phm)

/-- The kernel prefix never exceeds its 268-byte buffer. -/
theorem messagePrefix_length (ctx : List Nat) (mode ph : Nat) :
    (messagePrefix ctx mode ph).length ≤ 268 := by
  unfold messagePrefix
  by_cases h0 : mode = 0 ∨ ctx.length > 255
  · simp [h0]
  · have hc : ctx.length ≤ 255 := by omega
    simp only [h0, ↓reduceIte]
    split <;> simp [oidBytes, derPrefix] <;> omega

theorem messagePrefix_reject (ctx : List Nat) (mode ph : Nat) (h : 255 < ctx.length) :
    messagePrefix ctx mode ph = [] := by
  simp [messagePrefix, h]

/-- **Pure M'.**  For mode = pure and |ctx| <= 255, prefix || M is FIPS 205's M'. -/
theorem prefix_pure (ctx M : List Nat) (ph : Nat) (hc : ctx.length ≤ 255) :
    messagePrefix ctx 1 ph ++ M = pureMsg ctx M := by
  have h1 : ¬ (1 = 0 ∨ ctx.length > 255) := by omega
  simp only [messagePrefix, h1, ↓reduceIte]
  simp [pureMsg, Nat.mod_eq_of_lt (show ctx.length < 256 by omega)]

/-- **Pre-hash M'.**  For mode = prehash, 1 <= ph <= 12 and |ctx| <= 255, prefix || PH(M)
    is FIPS 205's M' with the DER OID of the selected hash. -/
theorem prefix_prehash (ctx phm : List Nat) (ph : Nat) (hc : ctx.length ≤ 255)
    (hph : 1 ≤ ph ∧ ph ≤ 12) :
    messagePrefix ctx 2 ph ++ phm = prehashMsg ctx (oidBytes ph) phm := by
  have h1 : ¬ (2 = 0 ∨ ctx.length > 255) := by omega
  have h2 : 2 = 2 ∧ 1 ≤ ph ∧ ph ≤ 12 := ⟨rfl, hph⟩
  simp only [messagePrefix, h1, h2, ↓reduceIte]
  simp [prehashMsg, Nat.mod_eq_of_lt (show ctx.length < 256 by omega)]

/-- **Domain separation.**  No pure M' equals any pre-hash M'. -/
theorem pure_ne_prehash (c1 M c2 oid phm : List Nat) : pureMsg c1 M ≠ prehashMsg c2 oid phm := by
  intro h
  have := (List.cons.inj h).1
  exact absurd this (by decide)

/-- Pure M' is injective in (ctx, M). -/
theorem pureMsg_inj (c1 M1 c2 M2 : List Nat) (h : pureMsg c1 M1 = pureMsg c2 M2) :
    c1 = c2 ∧ M1 = M2 := by
  unfold pureMsg at h
  obtain ⟨_, h⟩ := List.cons.inj h
  obtain ⟨hl, h⟩ := List.cons.inj h
  exact List.append_inj h hl

theorem oidBytes_length (ph : Nat) : (oidBytes ph).length = 11 := by
  simp [oidBytes, derPrefix]

/-- Distinct ph ids in 1 .. 12 have distinct OIDs. -/
theorem oidBytes_inj (ph1 ph2 : Nat) (h1 : 1 ≤ ph1 ∧ ph1 ≤ 12) (h2 : 1 ≤ ph2 ∧ ph2 ≤ 12)
    (h : oidBytes ph1 = oidBytes ph2) : ph1 = ph2 := by
  have harc : oidArc.getD (ph1 - 1) 0 = oidArc.getD (ph2 - 1) 0 := by
    have := congrArg (fun l => l.getD 10 0) h
    simpa [oidBytes, derPrefix] using this
  have key : ∀ x, x < 12 → ∀ y, y < 12 → oidArc.getD x 0 = oidArc.getD y 0 → x = y := by decide
  have := key (ph1 - 1) (by omega) (ph2 - 1) (by omega) harc
  omega

/-- Pre-hash M' is injective in (ctx, ph, PH_M) for ph in 1 .. 12. -/
theorem prehashMsg_inj (c1 c2 phm1 phm2 : List Nat) (ph1 ph2 : Nat)
    (h1 : 1 ≤ ph1 ∧ ph1 ≤ 12) (h2 : 1 ≤ ph2 ∧ ph2 ≤ 12)
    (h : prehashMsg c1 (oidBytes ph1) phm1 = prehashMsg c2 (oidBytes ph2) phm2) :
    c1 = c2 ∧ ph1 = ph2 ∧ phm1 = phm2 := by
  unfold prehashMsg at h
  obtain ⟨_, h⟩ := List.cons.inj h
  obtain ⟨hl, h⟩ := List.cons.inj h
  rw [List.append_assoc, List.append_assoc] at h
  obtain ⟨hc, h⟩ := List.append_inj h hl
  obtain ⟨ho, hp⟩ := List.append_inj h (by rw [oidBytes_length, oidBytes_length])
  exact ⟨hc, oidBytes_inj ph1 ph2 h1 h2 ho, hp⟩

/-- **Kernel M' injectivity.**  Over all accepted inputs (|ctx| <= 255, valid ph), the
    kernel's prefix || payload determines the mode, the context, the pre-hash id and
    the payload: distinct (mode, ctx, ph, payload) never yield the same M'. -/
theorem kernel_msg_inj (c1 c2 x1 x2 : List Nat) (m1 m2 ph1 ph2 : Nat)
    (hc1 : c1.length ≤ 255) (hc2 : c2.length ≤ 255)
    (hm1 : m1 = 1 ∨ (m1 = 2 ∧ 1 ≤ ph1 ∧ ph1 ≤ 12)) (hm2 : m2 = 1 ∨ (m2 = 2 ∧ 1 ≤ ph2 ∧ ph2 ≤ 12))
    (h : messagePrefix c1 m1 ph1 ++ x1 = messagePrefix c2 m2 ph2 ++ x2) :
    m1 = m2 ∧ c1 = c2 ∧ x1 = x2 ∧ (m1 = 2 → ph1 = ph2) := by
  rcases hm1 with rfl | ⟨rfl, hp1⟩ <;> rcases hm2 with rfl | ⟨rfl, hp2⟩
  · rw [prefix_pure c1 x1 ph1 hc1, prefix_pure c2 x2 ph2 hc2] at h
    obtain ⟨hc, hx⟩ := pureMsg_inj _ _ _ _ h
    exact ⟨rfl, hc, hx, fun h => absurd h (by decide)⟩
  · rw [prefix_pure c1 x1 ph1 hc1, prefix_prehash c2 x2 ph2 hc2 hp2] at h
    exact absurd h (pure_ne_prehash _ _ _ _ _)
  · rw [prefix_prehash c1 x1 ph1 hc1 hp1, prefix_pure c2 x2 ph2 hc2] at h
    exact absurd h.symm (pure_ne_prehash _ _ _ _ _)
  · rw [prefix_prehash c1 x1 ph1 hc1 hp1, prefix_prehash c2 x2 ph2 hc2 hp2] at h
    obtain ⟨hc, hph, hx⟩ := prehashMsg_inj _ _ _ _ _ _ hp1 hp2 h
    exact ⟨rfl, hc, hx, fun _ => hph⟩

end Encoding

/-! ### Part C: FIPS 205 Alg. 18-20 over abstract hashes -/

section Spec

variable {α : Type} [DecidableEq α]

/-- An SLH-DSA signature, parsed: R (n bytes), k FORS elements, d XMSS signatures. -/
structure SlhSig (α : Type) where
  R : List Nat
  fors : List (ForsTreeSig α)
  ht : List (XmssSig α (Nat → α))

/-- Abstract SLH-DSA hash suite for one key (PK.seed folded into every function):
    `Hmsg R root M'` is the m-byte digest H_msg(R, PK.seed, PK.root, M');
    `fors tree leaf` is the FORS instance at ADRS (layer 0, tree, keypair leaf);
    `F`, `T`, `HL` the WOTS+ chain, WOTS+ compression and XMSS node hashes;
    `enc` the n-byte wire encoding of a node. -/
structure Suite (α : Type) where
  Hmsg : List Nat → List Nat → List Nat → Nat → Nat
  fors : Nat → Nat → ForsHash α
  F : Nat → Nat → Nat → Nat → Nat → α → α
  T : Nat → Nat → Nat → List α → α
  HL : Nat → Nat → Nat → Nat → α → α → α
  enc : α → Nat → Nat

/-- The hypertree of a suite with WOTS+ secret chain starts `sk`. -/
def Suite.ht (S : Suite α) (p : ParamSet) (sk : Nat → Nat → Nat → Nat → α) : HTScheme α (Nat → α) :=
  wotsScheme p.geom.hp p.geom.len p.geom.n S.F S.T sk S.HL S.enc

/-- The n wire bytes of a node, as a list. -/
def wire (S : Suite α) (p : ParamSet) (x : α) : List Nat := (List.range p.geom.n).map (S.enc x)

/-- Alg. 19 / 20 digest split: idx_tree = toInt(digest[md .. md + treeBytes]) mod 2^(h - h'),
    idx_leaf = toInt(next leafBytes) mod 2^h'. -/
def idxTree (p : ParamSet) (X : Nat → Nat) : Nat :=
  toInt X p.geom.mdBytes p.geom.treeBytes % 2 ^ (p.geom.h - p.geom.hp)

def idxLeaf (p : ParamSet) (X : Nat → Nat) : Nat :=
  toInt X (p.geom.mdBytes + p.geom.treeBytes) p.geom.leafBytes % 2 ^ p.geom.hp

/-- Alg. 19 slh_sign_internal with randomizer R (= PRF_msg(SK.prf, opt_rand, M')). -/
def signInternal (S : Suite α) (p : ParamSet) (sk : Nat → Nat → Nat → Nat → α) (pkRoot : α)
    (R M' : List Nat) : SlhSig α :=
  let X := S.Hmsg R (wire S p pkRoot) M'
  let tree := idxTree p X
  let leaf := idxLeaf p X
  let indices := base2b X p.geom.a p.geom.k
  let sigF := forsSign (S.fors tree leaf) p.geom.a indices
  let pkF := forsPkFromSig (S.fors tree leaf) p.geom.a indices sigF
  ⟨R, sigF, htSign (S.ht p sk) p.geom.d pkF tree leaf⟩

/-- Alg. 20 slh_verify_internal (on a parsed signature). -/
def verifyInternal (S : Suite α) (p : ParamSet) (sk : Nat → Nat → Nat → Nat → α) (pkRoot : α)
    (M' : List Nat) (sig : SlhSig α) : Bool :=
  let X := S.Hmsg sig.R (wire S p pkRoot) M'
  let tree := idxTree p X
  let leaf := idxLeaf p X
  let pkF := forsPkFromSig (S.fors tree leaf) p.geom.a (base2b X p.geom.a p.geom.k) sig.fors
  htVerifyB (S.ht p sk) pkF sig.ht tree leaf pkRoot

/-- PK.root of the key: the root of the single top-layer XMSS tree. -/
def pkRootOf (S : Suite α) (p : ParamSet) (sk : Nat → Nat → Nat → Nat → α) : α :=
  xmssRoot (S.ht p sk) (p.geom.d - 1) 0

/-- **SLH-DSA sign-then-verify (Alg. 19 / 20).**  For every approved parameter set, every
    key, randomizer and M', slh_verify_internal accepts slh_sign_internal. -/
theorem slh_sign_verify (S : Suite α) (p : ParamSet) (sk : Nat → Nat → Nat → Nat → α)
    (R M' : List Nat) :
    verifyInternal S p sk (pkRootOf S p sk) M' (signInternal S p sk (pkRootOf S p sk) R M') = true := by
  unfold verifyInternal signInternal pkRootOf
  simp only
  have htree : idxTree p (S.Hmsg R (wire S p (xmssRoot (S.ht p sk) (p.geom.d - 1) 0)) M') <
      2 ^ (p.geom.h - p.geom.hp) := Nat.mod_lt _ (Nat.two_pow_pos _)
  have hl : idxLeaf p (S.Hmsg R (wire S p (xmssRoot (S.ht p sk) (p.geom.d - 1) 0)) M') <
      2 ^ p.geom.hp := Nat.mod_lt _ (Nat.two_pow_pos _)
  exact slh_ht_sign_verify_bool p S.F S.T sk S.HL S.enc _ _ _ htree hl

omit [DecidableEq α] in
/-- The FORS public key signed by the hypertree is the honest PK_FORS of the selected
    FORS instance (FORS round trip on the message digest). -/
theorem slh_sign_fors_pk (S : Suite α) (p : ParamSet) (X : Nat → Nat) (hX : ∀ j, X j < 256)
    (tree leaf : Nat) :
    forsPkFromSig (S.fors tree leaf) p.geom.a (base2b X p.geom.a p.geom.k)
        (forsSign (S.fors tree leaf) p.geom.a (base2b X p.geom.a p.geom.k)) =
      forsPk (S.fors tree leaf) p.geom.a p.geom.k := by
  have h := fors_round_trip_live (S.fors tree leaf) p X hX
  simp only at h
  rw [fors_indices_eq_base2b p X hX] at h
  exact h

end Spec

/-! ### Part D: the kernel verifier and hardened release soundness -/

section Kernel

variable {α : Type} [DecidableEq α]

/-- One layer of `slhVerifyDigest`: WOTS+ public-key recovery, then `slhRootFromAuth`.
    Public verification (`candidate = false`) runs the 4-lane `slhWotsFromSig` scheduler
    with kernel digits `codeDigit & 15`; candidate verification inside the signer and
    `slhJoinJob` (`candidate = true`) runs `slhWotsRecoverPrivate`, the fixed 15-step
    masked loop (`linkLoop`, lanes independent) over the `slhWotsDigits` digits. -/
def kLayer (S : Suite α) (p : ParamSet) (z : α) (cand : Bool) (L tree leaf : Nat)
    (sig : XmssSig α (Nat → α)) (M : α) : α :=
  rootFromAuth (S.HL L tree) sig.auth
    (if cand then
      jobLinkRoot p.geom.len (S.F L tree leaf) (S.T L tree leaf) sig.wots
        (codeDigit p.geom.n (S.enc M))
    else
      S.T L tree leaf ((List.range p.geom.len).map
        (wotsFromSigRun p.geom.len (S.F L tree leaf)
          (fun c => codeDigit p.geom.n (S.enc M) c &&& 15) sig.wots z).ends))
    leaf p.geom.hp

/-- The layer loop of `slhVerifyDigest`: leaf := truncU32(tree) & (2^h' - 1),
    tree := tree >> h'. -/
def kHt (S : Suite α) (p : ParamSet) (z : α) (cand : Bool) :
    List (XmssSig α (Nat → α)) → Nat → α → Nat → Nat → α
  | [], _, M, _, _ => M
  | sig :: rest, L, M, tree, leaf =>
    kHt S p z cand rest (L + 1) (kLayer S p z cand L tree leaf sig M) (tree >>> p.geom.hp)
      ((tree % 2 ^ 32) &&& (2 ^ p.geom.hp - 1))

/-- `slhVerifyDigest(root, digest, sig)` (slhdsa.clvr): indices by `slhIndices`
    (shift-or accumulation, masks 2^(h-h') - 1 and 2^h' - 1), FORS by the
    `slhForsFromSig` lanes over the `slhForsIndex` windows, d layers, and
    `slhNodeDiff(node, root, n) == 0` against `rootBytes` of length blen. -/
def kVerifyDigest (S : Suite α) (p : ParamSet) (z : α) (cand : Bool) (rootBytes : Nat → Nat) (blen : Nat)
    (X : Nat → Nat) (sig : SlhSig α) : Bool :=
  let tree := beAccum X p.geom.mdBytes p.geom.treeBytes &&& (2 ^ p.geom.treeBits - 1)
  let leaf := beAccum X (p.geom.mdBytes + p.geom.treeBytes) p.geom.leafBytes &&& (2 ^ p.geom.hp - 1)
  let idxs := (List.range p.geom.k).map (fun t => slhForsIndex X t p.geom.a)
  let pkF := (S.fors tree leaf).T (slhForsRoots (S.fors tree leaf) p.geom.a 0 idxs sig.fors)
  nodeDiff (S.enc (kHt S p z cand sig.ht 0 pkF tree leaf)) rootBytes p.geom.n blen == 0

/-- `slhVerifyMessage(root, prefix, msg, sig)`: digest = H_msg(R, root, prefix || msg). -/
def kVerifyMessage (S : Suite α) (p : ParamSet) (z : α) (cand : Bool) (rootBytes : Nat → Nat) (blen : Nat)
    (M' : List Nat) (sig : SlhSig α) : Bool :=
  kVerifyDigest S p z cand rootBytes blen
    (S.Hmsg sig.R ((List.range p.geom.n).map rootBytes) M') sig

/-- Alg. 20 on a given digest (the part of slh_verify_internal after H_msg). -/
def specVerifyDigest (S : Suite α) (p : ParamSet) (sk : Nat → Nat → Nat → Nat → α) (pkRoot : α)
    (X : Nat → Nat) (sig : SlhSig α) : Bool :=
  htVerifyB (S.ht p sk)
    (forsPkFromSig (S.fors (idxTree p X) (idxLeaf p X)) p.geom.a (base2b X p.geom.a p.geom.k) sig.fors)
    sig.ht (idxTree p X) (idxLeaf p X) pkRoot

theorem leafMask_eq (p : ParamSet) (tree : Nat) :
    (tree % 2 ^ 32) &&& (2 ^ p.geom.hp - 1) = tree % 2 ^ p.geom.hp := by
  have hp : p.geom.hp ≤ 32 := by have := hp_le_9 p.row; exact Nat.le_trans this (by decide)
  rw [Nat.and_two_pow_sub_one_eq_mod, Nat.mod_mod_of_dvd _ (Nat.pow_dvd_pow 2 hp)]

omit [DecidableEq α] in
/-- A kernel layer (either WOTS+ recovery path) is Alg. 11 xmss_pkFromSig with Alg. 8
    wots_pkFromSig, for every signature and message node. -/
theorem kLayer_eq (S : Suite α) (p : ParamSet) (sk : Nat → Nat → Nat → Nat → α) (z : α) (cand : Bool)
    (henc : ∀ x j, S.enc x j < 256) (L tree leaf : Nat) (sig : XmssSig α (Nat → α)) (M : α) :
    kLayer S p z cand L tree leaf sig M = xmssPkFromSig (S.ht p sk) L tree leaf sig M := by
  unfold kLayer xmssPkFromSig
  congr 1
  cases cand
  · exact (slhWotsFromSig_eq_alg8 p (S.F L tree leaf) (S.T L tree leaf) sig.wots (S.enc M)
      (henc M) z).2.2
  · have hn : p.geom.n ≤ 32 := by
      rcases n_values p.row with h | h | h <;> simp [ParamSet.geom, h]
    show jobLinkRoot _ _ _ _ _ = wotsPkFromSig _ _ _ _ _
    rw [jobLinkRoot_eq_pkFromSig]
    unfold wotsPkFromSig wotsEndpoint
    refine congrArg _ (List.map_congr_left ?_)
    intro c hc
    rw [List.mem_range, paramSet_len p] at hc
    rw [codeDigit_eq_wotsDigits p.geom.n (S.enc M) (henc M) hn c hc]

omit [DecidableEq α] in
theorem kHt_eq (S : Suite α) (p : ParamSet) (sk : Nat → Nat → Nat → Nat → α) (z : α) (cand : Bool)
    (henc : ∀ x j, S.enc x j < 256) :
    ∀ (sigs : List (XmssSig α (Nat → α))) (L : Nat) (M : α) (tree leaf : Nat),
      kHt S p z cand sigs L M tree leaf = htVerifyAux (S.ht p sk) sigs L M tree leaf
  | [], _, _, _, _ => rfl
  | sig :: rest, L, M, tree, leaf => by
    simp only [kHt, htVerifyAux]
    rw [kLayer_eq S p sk z cand henc, leafMask_eq, Nat.shiftRight_eq_div_pow]
    exact kHt_eq S p sk z cand henc rest _ _ _ _

/-- **Kernel verifier = Alg. 20, for every digest and every signature.**  With an n-byte
    node encoding (`enc` injective on n bytes, bytes < 256) and a root buffer whose first
    n bytes are enc(PK.root), `slhVerifyDigest` returns exactly slh_verify_internal's
    answer — on forged and malformed signatures as well as honest ones. -/
theorem kVerifyDigest_eq_spec (S : Suite α) (p : ParamSet) (sk : Nat → Nat → Nat → Nat → α)
    (z : α) (cand : Bool) (henc : ∀ x j, S.enc x j < 256)
    (hinj : ∀ x y, (∀ i, i < p.geom.n → S.enc x i = S.enc y i) → x = y)
    (pkRoot : α) (rootBytes : Nat → Nat) (blen : Nat) (hblen : p.geom.n ≤ blen)
    (hroot : ∀ i, i < p.geom.n → rootBytes i = S.enc pkRoot i)
    (X : Nat → Nat) (hX : ∀ j, X j < 256) (sig : SlhSig α) :
    kVerifyDigest S p z cand rootBytes blen X sig = specVerifyDigest S p sk pkRoot X sig := by
  have hn : p.geom.n ≤ 32 := by
    rcases n_values p.row with h | h | h <;> simp [ParamSet.geom, h]
  have hw := index_windows p.row
  have hT : beAccum X p.geom.mdBytes p.geom.treeBytes &&& (2 ^ p.geom.treeBits - 1) = idxTree p X :=
    (index_extract X _ _ _ hX hw.2.1).1
  have hL : beAccum X (p.geom.mdBytes + p.geom.treeBytes) p.geom.leafBytes &&& (2 ^ p.geom.hp - 1) =
      idxLeaf p X := (index_extract X _ _ _ hX hw.2.2).1
  unfold kVerifyDigest specVerifyDigest htVerifyB
  simp only
  rw [hT, hL, slhForsFromSig_eq_pkFromSig, fors_indices_eq_base2b p X hX, kHt_eq S p sk z cand henc]
  generalize htVerifyAux (S.ht p sk) sig.ht 0 _ (idxTree p X) (idxLeaf p X) = node
  have hd : nodeDiff (S.enc node) rootBytes p.geom.n blen = 0 ↔ node = pkRoot := by
    rw [nodeDiff_eq_zero _ _ _ _ hn hblen]
    constructor
    · intro h; exact hinj _ _ (fun i hi => (h i hi).trans (hroot i hi))
    · intro h i hi; rw [h, hroot i hi]
  rw [Bool.eq_iff_iff, beq_iff_eq, decide_eq_true_iff]
  exact hd

/-- `slhVerifyMessage` = slh_verify_internal (Alg. 20) for every message and signature. -/
theorem kVerifyMessage_eq_spec (S : Suite α) (p : ParamSet) (sk : Nat → Nat → Nat → Nat → α)
    (z : α) (cand : Bool) (henc : ∀ x j, S.enc x j < 256)
    (hinj : ∀ x y, (∀ i, i < p.geom.n → S.enc x i = S.enc y i) → x = y)
    (hHmsg : ∀ R root M' j, S.Hmsg R root M' j < 256)
    (pkRoot : α) (rootBytes : Nat → Nat) (blen : Nat) (hblen : p.geom.n ≤ blen)
    (hroot : ∀ i, i < p.geom.n → rootBytes i = S.enc pkRoot i) (M' : List Nat) (sig : SlhSig α) :
    kVerifyMessage S p z cand rootBytes blen M' sig = verifyInternal S p sk pkRoot M' sig := by
  have hw : (List.range p.geom.n).map rootBytes = wire S p pkRoot := by
    unfold wire
    exact List.map_congr_left (fun i hi => hroot i (List.mem_range.1 hi))
  unfold kVerifyMessage
  rw [hw, kVerifyDigest_eq_spec S p sk z cand henc hinj pkRoot rootBytes blen hblen hroot _
    (hHmsg _ _ _) sig]
  rfl

/-- The kernel's `diff = diff | x` accumulator is zero iff every term is zero. -/
theorem foldl_or_eq_zero (ds : List Nat) (acc : Nat) :
    ds.foldl (· ||| ·) acc = 0 ↔ acc = 0 ∧ ∀ d ∈ ds, d = 0 := by
  induction ds generalizing acc with
  | nil => simp
  | cons d ds ih =>
    rw [List.foldl_cons, ih, Nat.or_eq_zero_iff]
    simp only [List.mem_cons, forall_eq_or_imp]
    exact ⟨fun ⟨⟨h1, h2⟩, h3⟩ => ⟨h1, h2, h3⟩, fun ⟨h1, h2, h3⟩ => ⟨⟨h1, h2⟩, h3⟩⟩

/-- One release check `slhNodeDiff(primary, reference, n)` of the hardened signer, with
    the reference buffer's length. -/
structure Check where
  primary : Nat → Nat
  reference : Nat → Nat
  blen : Nat

/-- Release of `slhSignMessage`: the checks are (R, twin R), (FORS root, independently
    regenerated twin FORS root), (layer-L root, twin root) for every lower layer,
    (top-layer root, SK.root) and (R, staged signature R); the signer returns false on
    the first nonzero `slhNodeDiff` (equivalently: it continues iff the OR of all
    checks is zero), and finally returns
    `slhVerifyMessage(SK.root, prefix, msg, candidate = true)`. -/
def hardenedRelease (S : Suite α) (p : ParamSet) (z : α) (skRootBytes : Nat → Nat)
    (checks : List Check) (M' : List Nat) (sig : SlhSig α) : Bool :=
  ((checks.map (fun c => nodeDiff c.primary c.reference p.geom.n c.blen)).foldl (· ||| ·) 0 == 0) &&
    kVerifyMessage S p z true skRootBytes p.geom.n M' sig

/-- **Hardened release soundness.**  For every approved parameter set, every (possibly
    fault-corrupted) candidate signature and every M' = prefix || payload produced by
    `slhMessagePrefix`: if the signer releases (every check zero and the candidate
    kernel verify chain accepts against the SK-embedded root), then
    (1) every release check held byte for byte on all n bytes: each primary node equals
        its twin / SK.root / recomputed R (with `part_twin_detect` the twin is the spec
        node, so no released root byte was faulted), and
    (2) FIPS 205 slh_verify_internal accepts the released signature under PK, provided
        SK embeds PK.root (key consistency: SK[3n .. 4n] = PK[n .. 2n], which
        `slhKeygen` writes from the same root, with the same PK.seed).
    Conclusion (2) follows from the verify chain alone; the diff accumulator adds (1). -/
theorem hardened_release_sound (S : Suite α) (p : ParamSet) (sk : Nat → Nat → Nat → Nat → α)
    (z : α) (henc : ∀ x j, S.enc x j < 256)
    (hinj : ∀ x y, (∀ i, i < p.geom.n → S.enc x i = S.enc y i) → x = y)
    (hHmsg : ∀ R root M' j, S.Hmsg R root M' j < 256)
    (pkRoot : α) (skRootBytes : Nat → Nat)
    (hkey : ∀ i, i < p.geom.n → skRootBytes i = S.enc pkRoot i)
    (checks : List Check) (hchecks : ∀ c ∈ checks, p.geom.n ≤ c.blen)
    (M' : List Nat) (sig : SlhSig α)
    (hrel : hardenedRelease S p z skRootBytes checks M' sig = true) :
    (∀ c ∈ checks, ∀ i, i < p.geom.n → c.primary i = c.reference i) ∧
    verifyInternal S p sk pkRoot M' sig = true := by
  have hn : p.geom.n ≤ 32 := by
    rcases n_values p.row with h | h | h <;> simp [ParamSet.geom, h]
  unfold hardenedRelease at hrel
  rw [Bool.and_eq_true, beq_iff_eq] at hrel
  obtain ⟨hd, hv⟩ := hrel
  refine ⟨fun c hc => ?_, ?_⟩
  · have h0 := ((foldl_or_eq_zero _ 0).1 hd).2 _ (List.mem_map_of_mem hc)
    exact (nodeDiff_eq_zero _ _ _ _ hn (hchecks c hc)).1 h0
  · rw [← kVerifyMessage_eq_spec S p sk z true henc hinj hHmsg pkRoot skRootBytes p.geom.n
      (Nat.le_refl _) hkey M' sig]
    exact hv

/-- **Join-job release soundness (`slhJoinJob`, phase 1).**  The join recomputes R and the
    digest from (SK.prf, M'), requires R to match the staged signature's R
    (`slhNodeDiff(r, stage)`) and releases the stage only if
    `slhVerifyDigest(SK.root, digest, stage)` accepts.  Any released stage is accepted by
    FIPS 205 slh_verify_internal under PK, under the same key consistency. -/
theorem join_release_sound (S : Suite α) (p : ParamSet) (sk : Nat → Nat → Nat → Nat → α)
    (z : α) (henc : ∀ x j, S.enc x j < 256)
    (hinj : ∀ x y, (∀ i, i < p.geom.n → S.enc x i = S.enc y i) → x = y)
    (hHmsg : ∀ R root M' j, S.Hmsg R root M' j < 256)
    (pkRoot : α) (skRootBytes : Nat → Nat)
    (hkey : ∀ i, i < p.geom.n → skRootBytes i = S.enc pkRoot i)
    (r : List Nat) (M' : List Nat) (sig : SlhSig α) (hr : r = sig.R)
    (hv : kVerifyDigest S p z true skRootBytes p.geom.n
      (S.Hmsg r ((List.range p.geom.n).map skRootBytes) M') sig = true) :
    verifyInternal S p sk pkRoot M' sig = true := by
  rw [← kVerifyMessage_eq_spec S p sk z true henc hinj hHmsg pkRoot skRootBytes p.geom.n
    (Nat.le_refl _) hkey M' sig]
  rw [hr] at hv
  exact hv

/-- **Kernel completeness.**  The kernel verifier accepts every honest signature
    (consequence of the equivalence and Alg. 19 / 20 round trip). -/
theorem kernel_accepts_honest (S : Suite α) (p : ParamSet) (sk : Nat → Nat → Nat → Nat → α)
    (z : α) (cand : Bool) (henc : ∀ x j, S.enc x j < 256)
    (hinj : ∀ x y, (∀ i, i < p.geom.n → S.enc x i = S.enc y i) → x = y)
    (hHmsg : ∀ R root M' j, S.Hmsg R root M' j < 256) (R M' : List Nat) :
    kVerifyMessage S p z cand (S.enc (pkRootOf S p sk)) p.geom.n M'
      (signInternal S p sk (pkRootOf S p sk) R M') = true := by
  rw [kVerifyMessage_eq_spec S p sk z cand henc hinj hHmsg (pkRootOf S p sk) _ p.geom.n
    (Nat.le_refl _) (fun _ _ => rfl)]
  exact slh_sign_verify S p sk R M'

end Kernel

end PqProofs.SlhDsaSign
