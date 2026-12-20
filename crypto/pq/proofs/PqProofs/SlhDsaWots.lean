/-
  PqProofs/SlhDsaWots.lean

  FIPS 205 (SLH-DSA) WOTS+ (w = 16) over an abstract tweakable chain hash, and models of
  the live CleverLang kernels in `src/slhdsa/` that compute it.

  `F c j x` is the chain function of chain `c` at hash address `j` (FIPS 205 sets ADRS
  chain address c and hash address j before every F call).  Every theorem holds for any
  deterministic F, T and PRF.

  Part A  chain(X, i, s) (Alg. 5) and composition.
  Part B  Alg. 6 wots_pkGen, Alg. 7 wots_sign, Alg. 8 wots_pkFromSig, sign-then-verify.
  Part C  Signing kernels.
          * `slhJobWotsSign` (jobs.clvr): 15 fixed F steps per chain,
            selected := select(digit == step + 1, node, selected).  Equal to Alg. 7.
          * `slhWotsRecoverPrivate` (trees.clvr; used by `slhJobLinkRoot` and by the
            candidate verifier in `slhVerifyDigest`): independent lanes, 15 fixed
            steps, node := select(step >= digit, F(node), node).  Equal to Alg. 8;
            with `slhJobWotsSign` it recovers Alg. 6, so the `slhCacheBuildJob`
            phase-1 check accepts honest rows.
          * `slhWotsLeaves4` (trees.clvr) over `slhSha256WotsChain4`,
            `slhShakeWotsChain4`, `slhShakeWotsChain3`: L lanes (key pairs first + l)
            stepped in lockstep with one `selected` register for the capture lane.
            Lane public keys are Alg. 6; the captured row is Alg. 7.  The lockstep
            model is generic in the lane count L.  In the `slhTreeHash` batch loops
            (4-, 3- and 8-leaf batches) exactly one batch has a capture lane.
            In the default build the SHA2-128 XMSS leaves come from the 8-lane
            `slhNarrowSha2WotsLeaves8` kernel and the SHAKE-128/192 triple batches
            from `slhM5ShakeWotsLeaves3`; these vendor kernels are assumed to follow
            the same lockstep semantics (only their batch routing is proved here).
  Part D  Verification kernel `slhWotsFromSig` (trees.clvr): counting-sort job
          order (lines 79-92), 4 lanes with cursor refill when `steps == 15`
          (lines 103-112), `advance` = least remaining chain length (lines 113-116),
          `break` when `advance == 16` (line 118), a batch hash of `advance` steps on
          every lane (lines 119-124), and a store when a lane reaches step 15
          (lines 125-133).  Proven: the loop always breaks within its `count` = len
          ticks, every chain receives exactly 15 - digit F steps, the total number of
          useful F steps is the sum of (15 - digit), and the T_len input is
          exactly the Alg. 8 input, for all 12 parameter sets.
-/
import PqProofs.SlhDsaEncoding

namespace PqProofs.SlhDsaWots

/-! ### Part A: chains -/

section Chain

variable {α : Type} (F : Nat → α → α)

/-- FIPS 205 Alg. 5 chain(X, i, s): F at hash addresses i, i + 1, ..., i + s - 1. -/
def chain (x : α) (i : Nat) : Nat → α
  | 0 => x
  | s + 1 => F (i + s) (chain x i s)

/-- **WOTS+ chain composition.**  Holds for all i, s1, s2 (no range bound is needed). -/
theorem chain_compose (x : α) (i s1 s2 : Nat) :
    chain F (chain F x i s1) (i + s1) s2 = chain F x i (s1 + s2) := by
  induction s2 with
  | zero => rfl
  | succ s2 ih =>
    rw [← Nat.add_assoc s1 s2 1]
    simp only [chain]
    rw [ih, Nat.add_assoc]

/-- Remaining-step completion: chain(chain(sk, 0, d), d, 15 - d) = chain(sk, 0, 15). -/
theorem chain_complete (sk : α) (d : Nat) (hd : d ≤ 15) :
    chain F (chain F sk 0 d) d (15 - d) = chain F sk 0 15 := by
  have h := chain_compose F sk 0 d (15 - d)
  rw [Nat.zero_add] at h
  rw [h, Nat.add_sub_cancel' hd]

end Chain

/-! ### Part B: FIPS 205 Alg. 6 / 7 / 8 -/

section Spec

variable {α : Type} (len : Nat) (F : Nat → Nat → α → α) (T : List α → α)

/-- FIPS 205 Alg. 6 wots_pkGen: T_len of all chain endpoints. -/
def wotsPkGen (sk : Nat → α) : α :=
  T ((List.range len).map (fun c => chain (F c) (sk c) 0 15))

/-- FIPS 205 Alg. 7 wots_sign (digits already computed). -/
def wotsSign (sk : Nat → α) (msg : Nat → Nat) : Nat → α :=
  fun c => chain (F c) (sk c) 0 (msg c)

/-- Alg. 8 per-chain endpoint chain(sig_c, msg_c, w - 1 - msg_c). -/
def wotsEndpoint (sig : Nat → α) (msg : Nat → Nat) (c : Nat) : α :=
  chain (F c) (sig c) (msg c) (15 - msg c)

/-- FIPS 205 Alg. 8 wots_pkFromSig. -/
def wotsPkFromSig (sig : Nat → α) (msg : Nat → Nat) : α :=
  T ((List.range len).map (wotsEndpoint F sig msg))

/-- **WOTS+ sign-then-verify completeness** for every digit vector with digits <= 15. -/
theorem wots_sign_verify (sk : Nat → α) (msg : Nat → Nat) (hmsg : ∀ c, c < len → msg c ≤ 15) :
    wotsPkFromSig len F T (wotsSign F sk msg) msg = wotsPkGen len F T sk := by
  unfold wotsPkFromSig wotsPkGen
  refine congrArg _ (List.map_congr_left ?_)
  intro c hc
  rw [List.mem_range] at hc
  exact chain_complete (F c) (sk c) (msg c) (hmsg c hc)

/-- Same, with the FIPS 205 digit vector (message base_2b || checksum) of any n-byte
    message: its digits are always <= 15, so no hypothesis is needed. -/
theorem wots_sign_verify_digits (n : Nat) (M : Nat → Nat) (sk : Nat → α) :
    wotsPkFromSig len F T (wotsSign F sk (PqProofs.SlhDsaEncoding.wotsDigits n M))
        (PqProofs.SlhDsaEncoding.wotsDigits n M) =
      wotsPkGen len F T sk :=
  wots_sign_verify len F T sk _ (fun c _ => PqProofs.SlhDsaEncoding.wotsDigits_le_15 n M c)

end Spec

/-! ### Part C: signing kernels -/

section SignKernels

variable {α : Type}

/-- Branch-free select (`select(take, a, b)` on 64-bit words in the kernels). -/
def select (b : Bool) (x y : α) : α := if b then x else y

/-- Inner loop of `slhJobWotsSign` for one chain (jobs.clvr): from
    node = selected = PRF output, for step = 0 .. k - 1:
    node := F step node; selected := select(digit == step + 1, node, selected). -/
def maskedLoop (G : Nat → α → α) (d : Nat) : Nat → α × α → α × α
  | 0, st => st
  | k + 1, st =>
    let st' := maskedLoop G d k st
    let nd := G k st'.1
    (nd, select (d == k + 1) nd st'.2)

theorem maskedLoop_spec (G : Nat → α → α) (sk : α) (d k : Nat) :
    (maskedLoop G d k (sk, sk)).1 = chain G sk 0 k ∧
    (maskedLoop G d k (sk, sk)).2 = chain G sk 0 (if d ≤ k then d else 0) := by
  induction k with
  | zero =>
    refine ⟨rfl, ?_⟩
    simp only [maskedLoop]
    split <;> rename_i h
    · have : d = 0 := by omega
      subst this; rfl
    · rfl
  | succ k ih =>
    obtain ⟨h1, h2⟩ := ih
    simp only [maskedLoop]
    refine ⟨by rw [h1]; simp only [chain, Nat.zero_add], ?_⟩
    simp only [select]
    by_cases hd : d = k + 1
    · subst hd
      simp only [beq_self_eq_true, ↓reduceIte, Nat.le_refl]
      rw [h1]; simp only [chain, Nat.zero_add]
    · have hb : (d == k + 1) = false := by simp [hd]
      simp only [hb, Bool.false_eq_true, ↓reduceIte]
      rw [h2]
      by_cases hk : d ≤ k
      · have : d ≤ k + 1 := by omega
        simp [hk, this]
      · have : ¬ d ≤ k + 1 := by omega
        simp [hk, this]

/-- **Masked capture.**  After the fixed 15-step loop the selected value is exactly
    chain(sk, 0, d) for every digit d <= 15, and the running value is the public
    chain endpoint chain(sk, 0, 15). -/
theorem masked_capture (G : Nat → α → α) (sk : α) (d : Nat) (hd : d ≤ 15) :
    (maskedLoop G d 15 (sk, sk)).2 = chain G sk 0 d ∧
    (maskedLoop G d 15 (sk, sk)).1 = chain G sk 0 15 := by
  obtain ⟨h1, h2⟩ := maskedLoop_spec G sk d 15
  refine ⟨?_, h1⟩
  rw [h2]; simp only [hd, ↓reduceIte]

/-- `slhJobWotsSign`: row[c] = selected value of chain c after the fixed 15-step loop,
    starting from the PRF output `sk c`. -/
def jobWotsSign (F : Nat → Nat → α → α) (sk : Nat → α) (digits : Nat → Nat) (c : Nat) : α :=
  (maskedLoop (F c) (digits c) 15 (sk c, sk c)).2

/-- `slhJobWotsSign` emits Alg. 7 wots_sign for every chain whose digit is <= 15. -/
theorem jobWotsSign_eq_wotsSign (F : Nat → Nat → α → α) (sk : Nat → α) (digits : Nat → Nat)
    (c : Nat) (hd : digits c ≤ 15) :
    jobWotsSign F sk digits c = wotsSign F sk digits c :=
  (masked_capture (F c) (sk c) (digits c) hd).1

/-- **Independent WOTS+ signing job = sequential FIPS signing.**  With the digits the
    kernel computes (`slhWotsDigits`, modelled by `codeDigit`) from any n-byte message,
    n <= 32, every chain c < len = 2n + 3 of the `slhJobWotsSign` row equals
    Alg. 7 wots_sign on the FIPS 205 digit vector. -/
theorem slhJobWotsSign_eq_alg7 (n : Nat) (X : Nat → Nat) (hX : ∀ j, X j < 256) (hn : n ≤ 32)
    (F : Nat → Nat → α → α) (sk : Nat → α) (c : Nat) (hc : c < 2 * n + 3) :
    jobWotsSign F sk (PqProofs.SlhDsaEncoding.codeDigit n X) c =
      wotsSign F sk (PqProofs.SlhDsaEncoding.wotsDigits n X) c := by
  have hd := PqProofs.SlhDsaEncoding.codeDigit_eq_wotsDigits n X hX hn c hc
  rw [jobWotsSign_eq_wotsSign F sk _ c
    (by rw [hd]; exact PqProofs.SlhDsaEncoding.wotsDigits_le_15 n X c)]
  unfold wotsSign
  rw [hd]

/-- Per-chain loop of `slhWotsRecoverPrivate` (trees.clvr): previous := node;
    node := select(step >= digit, F step previous, previous). -/
def linkLoop (G : Nat → α → α) (d : Nat) : Nat → α → α
  | 0, x => x
  | k + 1, x =>
    let p := linkLoop G d k x
    select (decide (d ≤ k)) (G k p) p

theorem linkLoop_spec (G : Nat → α → α) (d k : Nat) (x : α) :
    linkLoop G d k x = chain G x d (k - d) := by
  induction k with
  | zero => simp [linkLoop, chain]
  | succ k ih =>
    simp only [linkLoop, select, ih]
    by_cases h : d ≤ k
    · have e : k + 1 - d = (k - d) + 1 := by omega
      simp only [h, decide_true, ↓reduceIte, e, chain]
      rw [Nat.add_sub_cancel' h]
    · have e1 : k - d = 0 := by omega
      have e2 : k + 1 - d = 0 := by omega
      simp only [h, decide_false, Bool.false_eq_true, ↓reduceIte, e1, e2]

/-- `slhWotsRecoverPrivate` / `slhJobLinkRoot`: T_len of the link-loop endpoints of a
    WOTS+ row. -/
def jobLinkRoot (len : Nat) (F : Nat → Nat → α → α) (T : List α → α) (row : Nat → α)
    (digits : Nat → Nat) : α :=
  T ((List.range len).map (fun c => linkLoop (F c) (digits c) 15 (row c)))

/-- `slhJobLinkRoot` computes Alg. 8 wots_pkFromSig exactly (no hypotheses). -/
theorem jobLinkRoot_eq_pkFromSig (len : Nat) (F : Nat → Nat → α → α) (T : List α → α)
    (row : Nat → α) (digits : Nat → Nat) :
    jobLinkRoot len F T row digits = wotsPkFromSig len F T row digits := by
  unfold jobLinkRoot wotsPkFromSig wotsEndpoint
  refine congrArg _ (List.map_congr_left ?_)
  intro c _
  rw [linkLoop_spec]

/-- **`slhCacheBuildJob` phase-1 link check is complete**: a row produced by
    `slhJobWotsSign` always recovers the Alg. 6 public key under `slhJobLinkRoot`. -/
theorem jobLink_complete (len : Nat) (F : Nat → Nat → α → α) (T : List α → α) (sk : Nat → α)
    (digits : Nat → Nat) (hd : ∀ c, c < len → digits c ≤ 15) :
    jobLinkRoot len F T (jobWotsSign F sk digits) digits = wotsPkGen len F T sk := by
  rw [jobLinkRoot_eq_pkFromSig, ← wots_sign_verify len F T sk digits hd]
  unfold wotsPkFromSig wotsEndpoint
  refine congrArg _ (List.map_congr_left ?_)
  intro c hc
  rw [List.mem_range] at hc
  rw [jobWotsSign_eq_wotsSign F sk digits c (hd c hc)]

/-- One chain of `slhWotsLeaves4` across all lanes: every lane l steps its own node with
    its own chain function `G l` (key pair first + l) in lockstep; the single `selected`
    register follows lane `cap` with select(digit == step + 1, ...). -/
def lockstep (G : Nat → Nat → α → α) (cap d : Nat) : Nat → (Nat → α) × α → (Nat → α) × α
  | 0, st => st
  | k + 1, st =>
    let st' := lockstep G cap d k st
    let nodes := fun l => G l k (st'.1 l)
    (nodes, select (d == k + 1) (nodes cap) st'.2)

theorem lockstep_spec (G : Nat → Nat → α → α) (cap d k : Nat) (sk : Nat → α) :
    (∀ l, (lockstep G cap d k (sk, sk cap)).1 l = chain (G l) (sk l) 0 k) ∧
    (lockstep G cap d k (sk, sk cap)).2 = chain (G cap) (sk cap) 0 (if d ≤ k then d else 0) := by
  induction k with
  | zero =>
    refine ⟨fun _ => rfl, ?_⟩
    simp only [lockstep]
    split <;> rename_i h
    · have : d = 0 := by omega
      subst this; rfl
    · rfl
  | succ k ih =>
    obtain ⟨h1, h2⟩ := ih
    refine ⟨fun l => by simp only [lockstep]; rw [h1 l]; simp only [chain, Nat.zero_add], ?_⟩
    simp only [lockstep, select]
    by_cases hd : d = k + 1
    · subst hd
      simp only [beq_self_eq_true, ↓reduceIte, Nat.le_refl]
      rw [h1 cap]; simp only [chain, Nat.zero_add]
    · have hb : (d == k + 1) = false := by simp [hd]
      simp only [hb, Bool.false_eq_true, ↓reduceIte]
      rw [h2]
      by_cases hk : d ≤ k
      · have : d ≤ k + 1 := by omega
        simp [hk, this]
      · have : ¬ d ≤ k + 1 := by omega
        simp [hk, this]

/-- Lane-l WOTS+ public key produced by `slhWotsLeaves4` (T_len absorbed per lane by
    `slhWotsHashUpdate4` in chain order).  `F l c j`: lane l, chain c, address j;
    `sk l c`: PRF output of lane l, chain c. -/
def leavesPk (count : Nat) (F : Nat → Nat → Nat → α → α) (T : Nat → List α → α)
    (sk : Nat → Nat → α) (digits : Nat → Nat) (cap l : Nat) : α :=
  T l ((List.range count).map (fun c =>
    (lockstep (fun l' => F l' c) cap (digits c) 15 (fun l' => sk l' c, sk cap c)).1 l))

/-- Signature row stored by `slhWotsLeaves4` (stored only when the capture lane is
    < L; the three-lane variant is called with capture lane < 3). -/
def leavesRow (L count : Nat) (F : Nat → Nat → Nat → α → α) (sk : Nat → Nat → α)
    (digits : Nat → Nat) (cap : Nat) (row0 : Nat → α) (c : Nat) : α :=
  if cap < L ∧ c < count then
    (lockstep (fun l' => F l' c) cap (digits c) 15 (fun l' => sk l' c, sk cap c)).2
  else row0 c

/-- **4-lane WOTS+ key generation = Alg. 6** on every lane. -/
theorem leavesPk_eq_pkGen (count : Nat) (F : Nat → Nat → Nat → α → α) (T : Nat → List α → α)
    (sk : Nat → Nat → α) (digits : Nat → Nat) (cap l : Nat) :
    leavesPk count F T sk digits cap l = wotsPkGen count (F l) (T l) (sk l) := by
  unfold leavesPk wotsPkGen
  refine congrArg _ (List.map_congr_left ?_)
  intro c _
  exact (lockstep_spec (fun l' => F l' c) cap (digits c) 15 (fun l' => sk l' c)).1 l

/-- **Fused 4-lane WOTS+ signing capture = Alg. 7** on the capture lane. -/
theorem leavesRow_eq_sign (L count : Nat) (F : Nat → Nat → Nat → α → α) (sk : Nat → Nat → α)
    (digits : Nat → Nat) (cap : Nat) (row0 : Nat → α) (c : Nat) (hcap : cap < L)
    (hc : c < count) (hd : digits c ≤ 15) :
    leavesRow L count F sk digits cap row0 c = wotsSign (F cap) (sk cap) digits c := by
  unfold leavesRow wotsSign
  simp only [hcap, hc, and_self, ↓reduceIte]
  rw [(lockstep_spec (fun l' => F l' c) cap (digits c) 15 (fun l' => sk l' c)).2]
  simp only [hd, ↓reduceIte]

/-- Capture lane routing in the four-leaf batches of `slhTreeHash` (trees.clvr):
    batch b covers leaves start + 4b .. start + 4b + 3 and passes lane target - leaf
    (or 4 when target < leaf).  Exactly the batch (target - start) / 4 captures. -/
theorem quad_capture_unique (start target b : Nat) (h : start ≤ target) :
    (start + 4 * b ≤ target ∧ target - (start + 4 * b) < 4) ↔ b = (target - start) / 4 := by
  omega

/-- The capturing four-leaf batch uses lane (target - start) % 4. -/
theorem quad_capture_lane (start target : Nat) (h : start ≤ target) :
    target - (start + 4 * ((target - start) / 4)) = (target - start) % 4 := by
  omega

/-- Same for the three-leaf SHAKE batches (trees.clvr, capture lane < 3). -/
theorem triple_capture_unique (start target b : Nat) (h : start ≤ target) :
    (start + 3 * b ≤ target ∧ target - (start + 3 * b) < 3) ↔ b = (target - start) / 3 := by
  omega

/-- Same for the eight-leaf batches of `slhNarrowSha2WotsLeaves8` (capture lane < 8). -/
theorem oct_capture_unique (start target b : Nat) (h : start ≤ target) :
    (start + 8 * b ≤ target ∧ target - (start + 8 * b) < 8) ↔ b = (target - start) / 8 := by
  omega

end SignKernels

/-! ### Part D: the `advance` verification scheduler of `slhWotsFromSig` -/

section Verify

variable {α : Type} (F : Nat → Nat → α → α) (start : Nat → Nat) (sig : Nat → α) (jobs : List Nat)

/-- One SIMD lane: `chains[lane]`, `steps[lane]` (15 = idle), `nodes[lane]`. -/
structure Lane (α : Type) where
  chain : Nat
  step : Nat
  val : α

def upd (e : Nat → α) (k : Nat) (v : α) : Nat → α := fun j => if j = k then v else e j

/-- Refill of one lane (trees.clvr): an idle lane takes `jobs[cursor]` when
    `cursor < total` and `cursor < 67`, loading the chain, its start digit and its
    signature node if `chain < 67`; the cursor advances in either case. -/
def refillLane (l : Lane α) (cur : Nat) : Lane α × Nat :=
  if l.step = 15 ∧ cur < jobs.length ∧ cur < 67 then
    (if jobs.getD cur 0 < 67 then
      ⟨jobs.getD cur 0, start (jobs.getD cur 0), sig (jobs.getD cur 0)⟩ else l, cur + 1)
  else (l, cur)

/-- The lane pass at the top of a tick (trees.clvr): per lane in order, refill,
    then `advance := min(advance, 15 - steps[lane])` for a busy lane. -/
def refill : List (Lane α) → Nat → Nat → List (Lane α) × Nat × Nat
  | [], cur, adv => ([], cur, adv)
  | l :: ls, cur, adv =>
    let r0 := refillLane start sig jobs l cur
    let adv' := if r0.1.step < 15 then min adv (15 - r0.1.step) else adv
    let r := refill ls r0.2 adv'
    (r0.1 :: r.1, r.2.1, r.2.2)

/-- Batch hash (`slhSha256Verify4` / `slhShakeVerifyChain4`, lines 119-124): every
    lane, busy or idle, applies `adv` chain steps from hash address `steps[lane]`. -/
def hashLanes (adv : Nat) (ls : List (Lane α)) : List (Lane α) :=
  ls.map (fun l => { l with val := chain (F l.chain) l.val l.step adv })

/-- Completion pass (lines 125-133): a busy lane advances its step; reaching step 15
    with `chain < 67` stores its node into `ends[chain]`. -/
def finish (adv : Nat) : List (Lane α) → (Nat → α) → List (Lane α) × (Nat → α)
  | [], e => ([], e)
  | l :: ls, e =>
    if l.step < 15 then
      let e' := if l.step + adv = 15 ∧ l.chain < 67 then upd e l.chain l.val else e
      let r := finish adv ls e'
      ({ l with step := l.step + adv } :: r.1, r.2)
    else
      let r := finish adv ls e
      (l :: r.1, r.2)

/-- Number of busy lanes. -/
def busy : List (Lane α) → Nat
  | [] => 0
  | l :: ls => (if l.step < 15 then 1 else 0) + busy ls

/-- Remaining F steps of the busy lanes. -/
def laneW : List (Lane α) → Nat
  | [] => 0
  | l :: ls => (if l.step < 15 then 15 - l.step else 0) + laneW ls

/-- Remaining F steps of queued jobs. -/
def queueW (q : List Nat) : Nat := (q.map (fun c => 15 - start c)).sum

/-- Scheduler state; `work` is a ghost counter of useful F steps (adv per busy lane). -/
structure VState (α : Type) where
  lanes : List (Lane α)
  cursor : Nat
  ends : Nat → α
  work : Nat

/-- One iteration of `for (tick in 0 until count)`: `none` is the `break`. -/
def tick (st : VState α) : Option (VState α) :=
  let r := refill start sig jobs st.lanes st.cursor 16
  if r.2.2 = 16 then none
  else
    let f := finish r.2.2 (hashLanes F r.2.2 r.1) st.ends
    some ⟨f.1, r.2.1, f.2, st.work + r.2.2 * busy r.1⟩

/-- The tick loop with fuel. -/
def run : Nat → VState α → VState α
  | 0, st => st
  | n + 1, st =>
    match tick F start sig jobs st with
    | none => st
    | some st' => run n st'

/-- The scalar endpoint Alg. 8 feeds to T_len. -/
def endp (c : Nat) : α := chain (F c) (sig c) (start c) (15 - start c)

/-- Lane invariant: step <= 15, and a busy lane holds its chain's partial value. -/
def LaneOK (l : Lane α) : Prop :=
  l.step ≤ 15 ∧ (l.step < 15 → l.chain < 67 ∧ start l.chain ≤ l.step ∧
    l.val = chain (F l.chain) (sig l.chain) (start l.chain) (l.step - start l.chain))

def Busy (c : Nat) (ls : List (Lane α)) : Prop := ∃ l ∈ ls, l.step < 15 ∧ l.chain = c

/-- Job list hypotheses: every job is a chain with digit < 15 and id < 67, at most 67 jobs. -/
def JobsOK : Prop := (∀ c ∈ jobs, start c < 15 ∧ c < 67) ∧ jobs.length ≤ 67

/-! #### List helpers -/

theorem getD_mem (cur : Nat) (h : cur < jobs.length) : jobs.getD cur 0 ∈ jobs := by
  rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem h, Option.getD_some]
  exact List.getElem_mem h

theorem drop_getD (cur : Nat) (h : cur < jobs.length) :
    jobs.drop cur = jobs.getD cur 0 :: jobs.drop (cur + 1) := by
  rw [List.drop_eq_getElem_cons h, List.getD_eq_getElem?_getD, List.getElem?_eq_getElem h,
    Option.getD_some]

/-! #### One-lane refill -/

theorem refillLane_cur (l : Lane α) (cur : Nat) : cur ≤ (refillLane start sig jobs l cur).2 := by
  unfold refillLane; split <;> simp

theorem refillLane_ok (hJ : JobsOK start jobs) (l : Lane α) (cur : Nat) (hl : LaneOK F start sig l) :
    LaneOK F start sig (refillLane start sig jobs l cur).1 := by
  unfold refillLane
  split
  · rename_i h
    have hm := hJ.1 _ (getD_mem jobs cur h.2.1)
    split
    · rename_i hc
      exact ⟨by simp only; omega, fun _ => ⟨hc, Nat.le_refl _, by simp [chain]⟩⟩
    · exact hl
  · exact hl

theorem refillLane_pending (hJ : JobsOK start jobs) (l : Lane α) (cur : Nat) :
    (if (refillLane start sig jobs l cur).1.step < 15 then 1 else 0) +
        (jobs.length - (refillLane start sig jobs l cur).2) =
      (if l.step < 15 then 1 else 0) + (jobs.length - cur) := by
  unfold refillLane
  split
  · rename_i h
    have hm := hJ.1 _ (getD_mem jobs cur h.2.1)
    have hc := h.2.1
    simp only [hm.2, ↓reduceIte, hm.1, h.1, Nat.lt_irrefl]
    omega
  · rfl

theorem refillLane_work (hJ : JobsOK start jobs) (l : Lane α) (cur : Nat) :
    (if (refillLane start sig jobs l cur).1.step < 15 then
        15 - (refillLane start sig jobs l cur).1.step else 0) +
        queueW start (jobs.drop (refillLane start sig jobs l cur).2) =
      (if l.step < 15 then 15 - l.step else 0) + queueW start (jobs.drop cur) := by
  unfold refillLane
  split
  · rename_i h
    have hm := hJ.1 _ (getD_mem jobs cur h.2.1)
    rw [drop_getD jobs cur h.2.1]
    simp only [queueW, List.map_cons, List.sum_cons, hm.2, hm.1, h.1, ↓reduceIte, Nat.lt_irrefl]
    omega
  · rfl

theorem refillLane_cover (hJ : JobsOK start jobs) (l : Lane α) (cur c : Nat)
    (h : (l.step < 15 ∧ l.chain = c) ∨ c ∈ jobs.drop cur) :
    ((refillLane start sig jobs l cur).1.step < 15 ∧ (refillLane start sig jobs l cur).1.chain = c) ∨
      c ∈ jobs.drop (refillLane start sig jobs l cur).2 := by
  unfold refillLane
  split
  · rename_i hc
    have hm := hJ.1 _ (getD_mem jobs cur hc.2.1)
    simp only [hm.2, ↓reduceIte]
    rcases h with h | h
    · omega
    · rw [drop_getD jobs cur hc.2.1, List.mem_cons] at h
      rcases h with h | h
      · exact Or.inl ⟨hm.1, h.symm⟩
      · exact Or.inr h
  · exact h

theorem refillLane_idle (hJ : JobsOK start jobs) (l : Lane α) (cur : Nat) (hl : l.step ≤ 15)
    (hidle : ¬ (refillLane start sig jobs l cur).1.step < 15) :
    jobs.length ≤ (refillLane start sig jobs l cur).2 := by
  unfold refillLane at hidle ⊢
  by_cases h : l.step = 15 ∧ cur < jobs.length ∧ cur < 67
  · have hm := hJ.1 _ (getD_mem jobs cur h.2.1)
    simp only [h, and_self, ↓reduceIte, hm.2] at hidle
    exact absurd hm.1 hidle
  · simp only [h, ↓reduceIte] at hidle ⊢
    have h15 : l.step = 15 := by omega
    have := hJ.2
    exact Nat.le_of_not_lt (fun hc => h ⟨h15, hc, by omega⟩)

/-! #### Refill pass -/

theorem refill_length (ls : List (Lane α)) (cur adv : Nat) :
    (refill start sig jobs ls cur adv).1.length = ls.length := by
  induction ls generalizing cur adv with
  | nil => rfl
  | cons l ls ih => simp [refill, ih]

theorem refill_cur (ls : List (Lane α)) (cur adv : Nat) :
    cur ≤ (refill start sig jobs ls cur adv).2.1 := by
  induction ls generalizing cur adv with
  | nil => exact Nat.le_refl _
  | cons l ls ih =>
    simp only [refill]
    exact Nat.le_trans (refillLane_cur start sig jobs l cur) (ih _ _)

theorem refill_ok (hJ : JobsOK start jobs) (ls : List (Lane α)) (cur adv : Nat)
    (hl : ∀ l ∈ ls, LaneOK F start sig l) :
    ∀ l ∈ (refill start sig jobs ls cur adv).1, LaneOK F start sig l := by
  induction ls generalizing cur adv with
  | nil => simp [refill]
  | cons l0 ls ih =>
    intro l hm
    simp only [refill, List.mem_cons] at hm
    rcases hm with hm | hm
    · subst hm; exact refillLane_ok F start sig jobs hJ l0 cur (hl l0 List.mem_cons_self)
    · exact ih _ _ (fun l h => hl l (List.mem_cons_of_mem _ h)) l hm

theorem refill_pending (hJ : JobsOK start jobs) (ls : List (Lane α)) (cur adv : Nat) :
    busy (refill start sig jobs ls cur adv).1 + (jobs.length - (refill start sig jobs ls cur adv).2.1) =
      busy ls + (jobs.length - cur) := by
  induction ls generalizing cur adv with
  | nil => rfl
  | cons l ls ih =>
    simp only [refill, busy]
    have h1 := refillLane_pending start sig jobs hJ l cur
    have h2 := ih (refillLane start sig jobs l cur).2
      (if (refillLane start sig jobs l cur).1.step < 15 then
        min adv (15 - (refillLane start sig jobs l cur).1.step) else adv)
    omega

theorem refill_work (hJ : JobsOK start jobs) (ls : List (Lane α)) (cur adv : Nat) :
    laneW (refill start sig jobs ls cur adv).1 +
        queueW start (jobs.drop (refill start sig jobs ls cur adv).2.1) =
      laneW ls + queueW start (jobs.drop cur) := by
  induction ls generalizing cur adv with
  | nil => rfl
  | cons l ls ih =>
    simp only [refill, laneW]
    have h1 := refillLane_work start sig jobs hJ l cur
    have h2 := ih (refillLane start sig jobs l cur).2
      (if (refillLane start sig jobs l cur).1.step < 15 then
        min adv (15 - (refillLane start sig jobs l cur).1.step) else adv)
    omega

theorem refill_cover (hJ : JobsOK start jobs) (ls : List (Lane α)) (cur adv c : Nat)
    (h : Busy c ls ∨ c ∈ jobs.drop cur) :
    Busy c (refill start sig jobs ls cur adv).1 ∨
      c ∈ jobs.drop (refill start sig jobs ls cur adv).2.1 := by
  induction ls generalizing cur adv with
  | nil =>
    rcases h with ⟨l, hl, _⟩ | h
    · simp at hl
    · exact Or.inr h
  | cons l0 ls ih =>
    simp only [refill]
    have hsplit : (l0.step < 15 ∧ l0.chain = c) ∨ Busy c ls ∨ c ∈ jobs.drop cur := by
      rcases h with ⟨l, hl, hs, hc⟩ | h
      · rcases List.mem_cons.1 hl with rfl | hl
        · exact Or.inl ⟨hs, hc⟩
        · exact Or.inr (Or.inl ⟨l, hl, hs, hc⟩)
      · exact Or.inr (Or.inr h)
    rcases hsplit with h0 | hb | hq
    · rcases refillLane_cover start sig jobs hJ l0 cur c (Or.inl h0) with h1 | h1
      · exact Or.inl ⟨_, List.mem_cons_self, h1⟩
      · rcases ih _ _ (Or.inr h1) with ⟨l, hl, hs⟩ | h2
        · exact Or.inl ⟨l, List.mem_cons_of_mem _ hl, hs⟩
        · exact Or.inr h2
    · rcases ih (refillLane start sig jobs l0 cur).2
        (if (refillLane start sig jobs l0 cur).1.step < 15 then
          min adv (15 - (refillLane start sig jobs l0 cur).1.step) else adv) (Or.inl hb) with
        ⟨l, hl, hs⟩ | h2
      · exact Or.inl ⟨l, List.mem_cons_of_mem _ hl, hs⟩
      · exact Or.inr h2
    · rcases refillLane_cover start sig jobs hJ l0 cur c (Or.inr hq) with h1 | h1
      · exact Or.inl ⟨_, List.mem_cons_self, h1⟩
      · rcases ih _ _ (Or.inr h1) with ⟨l, hl, hs⟩ | h2
        · exact Or.inl ⟨l, List.mem_cons_of_mem _ hl, hs⟩
        · exact Or.inr h2

theorem busy_zero (ls : List (Lane α)) (h : busy ls = 0) : ∀ l ∈ ls, ¬ l.step < 15 := by
  induction ls with
  | nil => simp
  | cons l0 ls ih =>
    intro l hm
    simp only [busy] at h
    rcases List.mem_cons.1 hm with rfl | hm
    · intro hs; simp [hs] at h
    · exact ih (by split at h <;> omega) l hm

/-- Exhaustion: if no lane is busy after the refill pass, the job queue is empty. -/
theorem refill_idle (hJ : JobsOK start jobs) (ls : List (Lane α)) (cur adv : Nat) (hne : ls ≠ [])
    (hl : ∀ l ∈ ls, l.step ≤ 15) (h0 : busy (refill start sig jobs ls cur adv).1 = 0) :
    jobs.length ≤ (refill start sig jobs ls cur adv).2.1 := by
  cases ls with
  | nil => exact absurd rfl hne
  | cons l0 ls =>
    have hz := busy_zero _ h0
    simp only [refill] at hz ⊢
    have h1 := refillLane_idle start sig jobs hJ l0 cur (hl l0 List.mem_cons_self)
      (hz _ List.mem_cons_self)
    exact Nat.le_trans h1 (refill_cur start sig jobs ls _ _)

/-! #### The interleaved `advance` is the minimum over busy lanes -/

/-- min(a, 15 - step) over busy lanes. -/
def minAdv : List (Lane α) → Nat → Nat
  | [], a => a
  | l :: ls, a => minAdv ls (if l.step < 15 then min a (15 - l.step) else a)

theorem refill_adv (ls : List (Lane α)) (cur adv : Nat) :
    (refill start sig jobs ls cur adv).2.2 = minAdv (refill start sig jobs ls cur adv).1 adv := by
  induction ls generalizing cur adv with
  | nil => rfl
  | cons l ls ih => simp only [refill, minAdv]; exact ih _ _

theorem minAdv_le (ls : List (Lane α)) (a : Nat) : minAdv ls a ≤ a := by
  induction ls generalizing a with
  | nil => exact Nat.le_refl _
  | cons l ls ih =>
    simp only [minAdv]
    refine Nat.le_trans (ih _) ?_
    split
    · exact Nat.min_le_left _ _
    · exact Nat.le_refl _

theorem minAdv_le_lane (ls : List (Lane α)) (a : Nat) :
    ∀ l ∈ ls, l.step < 15 → minAdv ls a ≤ 15 - l.step := by
  induction ls generalizing a with
  | nil => simp
  | cons l0 ls ih =>
    intro l hm hs
    simp only [minAdv]
    rcases List.mem_cons.1 hm with rfl | hm
    · refine Nat.le_trans (minAdv_le _ _) ?_
      simp only [hs, ↓reduceIte]
      exact Nat.min_le_right _ _
    · exact ih _ l hm hs

theorem minAdv_attained (ls : List (Lane α)) (a : Nat) :
    minAdv ls a = a ∨ ∃ l ∈ ls, l.step < 15 ∧ minAdv ls a = 15 - l.step := by
  induction ls generalizing a with
  | nil => exact Or.inl rfl
  | cons l0 ls ih =>
    simp only [minAdv]
    rcases ih (if l0.step < 15 then min a (15 - l0.step) else a) with h | ⟨l, hl, hs, he⟩
    · rw [h]
      split
      · rename_i hs
        rcases Nat.le_total a (15 - l0.step) with hle | hle
        · left; exact Nat.min_eq_left hle
        · right; exact ⟨l0, List.mem_cons_self, hs, Nat.min_eq_right hle⟩
      · left; rfl
    · exact Or.inr ⟨l, List.mem_cons_of_mem _ hl, hs, he⟩

/-! #### Hash + completion pass -/

/-- The lane list after the completion pass does not depend on `ends`. -/
theorem finish_fst (adv : Nat) (ls : List (Lane α)) (e : Nat → α) :
    (finish adv ls e).1 =
      ls.map (fun l => if l.step < 15 then { l with step := l.step + adv } else l) := by
  induction ls generalizing e with
  | nil => rfl
  | cons l ls ih =>
    simp only [finish]
    split <;> simp [*]

theorem finish_length (adv : Nat) (ls : List (Lane α)) (e : Nat → α) :
    (finish adv (hashLanes F adv ls) e).1.length = ls.length := by
  rw [finish_fst]; simp [hashLanes]

/-- Every lane entering the completion pass has `adv` within its remaining length. -/
def AdvOK (adv : Nat) (ls : List (Lane α)) : Prop := ∀ l ∈ ls, l.step < 15 → adv ≤ 15 - l.step

/-- The hashed value of a busy lane is the partial chain advanced by `adv` steps. -/
theorem hashed_val (l : Lane α) (adv : Nat) (hl : LaneOK F start sig l) (hs : l.step < 15) :
    chain (F l.chain) l.val l.step adv =
      chain (F l.chain) (sig l.chain) (start l.chain) (l.step - start l.chain + adv) := by
  obtain ⟨_, h⟩ := hl
  obtain ⟨_, hst, hv⟩ := h hs
  rw [hv]
  have := chain_compose (F l.chain) (sig l.chain) (start l.chain) (l.step - start l.chain) adv
  rw [Nat.add_sub_cancel' hst] at this
  exact this

theorem finish_ok (adv : Nat) (ls : List (Lane α)) (e : Nat → α)
    (hl : ∀ l ∈ ls, LaneOK F start sig l) (ha : AdvOK adv ls) :
    ∀ l ∈ (finish adv (hashLanes F adv ls) e).1, LaneOK F start sig l := by
  induction ls generalizing e with
  | nil => simp [hashLanes, finish]
  | cons l0 ls ih =>
    have hl' : ∀ l ∈ ls, LaneOK F start sig l := fun l h => hl l (List.mem_cons_of_mem _ h)
    have ha' : AdvOK adv ls := fun l h => ha l (List.mem_cons_of_mem _ h)
    have h0 := hl l0 List.mem_cons_self
    simp only [hashLanes, List.map_cons, finish] at ih ⊢
    split
    · rename_i hs
      intro l hm
      rcases List.mem_cons.1 hm with rfl | hm
      · have hadv := ha l0 List.mem_cons_self hs
        refine ⟨by simp only; omega, fun hs' => ?_⟩
        obtain ⟨hc, hst, _⟩ := h0.2 hs
        refine ⟨hc, by simp only; omega, ?_⟩
        simp only
        rw [hashed_val F start sig l0 adv h0 hs]
        congr 1; omega
      · exact ih _ hl' ha' l hm
    · rename_i hs
      intro l hm
      rcases List.mem_cons.1 hm with rfl | hm
      · exact ⟨h0.1, fun h => absurd h hs⟩
      · exact ih _ hl' ha' l hm

theorem finish_ends (adv : Nat) (ls : List (Lane α)) (e : Nat → α)
    (hl : ∀ l ∈ ls, LaneOK F start sig l) (ha : AdvOK adv ls) (c : Nat)
    (h : e c = endp F start sig c ∨ Busy c ls) :
    (finish adv (hashLanes F adv ls) e).2 c = endp F start sig c ∨
      Busy c (finish adv (hashLanes F adv ls) e).1 := by
  induction ls generalizing e with
  | nil =>
    rcases h with h | ⟨l, hl, _⟩
    · exact Or.inl h
    · simp at hl
  | cons l0 ls ih =>
    have hl' : ∀ l ∈ ls, LaneOK F start sig l := fun l h => hl l (List.mem_cons_of_mem _ h)
    have ha' : AdvOK adv ls := fun l h => ha l (List.mem_cons_of_mem _ h)
    have h0 := hl l0 List.mem_cons_self
    have hsplit : e c = endp F start sig c ∨ (l0.step < 15 ∧ l0.chain = c) ∨ Busy c ls := by
      rcases h with h | ⟨l, hm, hs, hc⟩
      · exact Or.inl h
      · rcases List.mem_cons.1 hm with rfl | hm
        · exact Or.inr (Or.inl ⟨hs, hc⟩)
        · exact Or.inr (Or.inr ⟨l, hm, hs, hc⟩)
    simp only [hashLanes, List.map_cons, finish] at ih ⊢
    split
    · rename_i hs
      obtain ⟨hc67, _, _⟩ := h0.2 hs
      have key : (if l0.step + adv = 15 ∧ l0.chain < 67 then
            upd e l0.chain (chain (F l0.chain) l0.val l0.step adv) else e) c = endp F start sig c ∨
          (l0.step + adv < 15 ∧ l0.chain = c) ∨ Busy c ls := by
        by_cases hfin : l0.step + adv = 15
        · simp only [hfin, hc67, and_self, ↓reduceIte, upd]
          by_cases hcc : c = l0.chain
          · left
            subst hcc
            simp only [↓reduceIte, endp]
            rw [hashed_val F start sig l0 adv h0 hs]
            have := (h0.2 hs).2.1
            congr 1; omega
          · simp only [hcc, ↓reduceIte]
            rcases hsplit with h1 | ⟨_, h1⟩ | h1
            · exact Or.inl h1
            · exact absurd h1.symm hcc
            · exact Or.inr (Or.inr h1)
        · have hnf : ¬ (l0.step + adv = 15 ∧ l0.chain < 67) := fun h => hfin h.1
          simp only [hnf, ↓reduceIte]
          have hadv := ha l0 List.mem_cons_self hs
          rcases hsplit with h1 | ⟨_, h1⟩ | h1
          · exact Or.inl h1
          · exact Or.inr (Or.inl ⟨by omega, h1⟩)
          · exact Or.inr (Or.inr h1)
      rcases key with k | k | k
      · rcases ih _ hl' ha' (Or.inl k) with r | ⟨l, hm, hs', hc⟩
        · exact Or.inl r
        · exact Or.inr ⟨l, List.mem_cons_of_mem _ hm, hs', hc⟩
      · exact Or.inr ⟨_, List.mem_cons_self, k⟩
      · rcases ih _ hl' ha' (Or.inr k) with r | ⟨l, hm, hs', hc⟩
        · exact Or.inl r
        · exact Or.inr ⟨l, List.mem_cons_of_mem _ hm, hs', hc⟩
    · rename_i hs
      have h' : e c = endp F start sig c ∨ Busy c ls := by
        rcases hsplit with h1 | h1 | h1
        · exact Or.inl h1
        · exact absurd h1.1 hs
        · exact Or.inr h1
      rcases ih _ hl' ha' h' with r | ⟨l, hm, hs', hc⟩
      · exact Or.inl r
      · exact Or.inr ⟨l, List.mem_cons_of_mem _ hm, hs', hc⟩

theorem finish_busy_le (adv : Nat) (ls : List (Lane α)) (e : Nat → α) :
    busy (finish adv (hashLanes F adv ls) e).1 ≤ busy ls := by
  rw [finish_fst]
  induction ls with
  | nil => exact Nat.le_refl _
  | cons l ls ih =>
    simp only [hashLanes, List.map_cons, busy] at ih ⊢
    by_cases hs : l.step < 15
    · by_cases hb : l.step + adv < 15 <;> simp only [hs, hb, ↓reduceIte] <;> omega
    · simp only [hs, ↓reduceIte]; omega

/-- The lane attaining the minimum finishes, so the busy count strictly drops. -/
theorem finish_busy_lt (adv : Nat) (ls : List (Lane α)) (e : Nat → α)
    (hfin : ∃ l ∈ ls, l.step < 15 ∧ adv = 15 - l.step) :
    busy (finish adv (hashLanes F adv ls) e).1 < busy ls := by
  have hle : ∀ ls : List (Lane α), busy ((hashLanes F adv ls).map
      (fun l => if l.step < 15 then { l with step := l.step + adv } else l)) ≤ busy ls := by
    intro ls
    have := finish_busy_le F adv ls e
    rwa [finish_fst] at this
  rw [finish_fst]
  induction ls with
  | nil => obtain ⟨l, hl, _⟩ := hfin; simp at hl
  | cons l0 ls ih =>
    obtain ⟨l, hm, hs, he⟩ := hfin
    have hle' := hle ls
    simp only [hashLanes, List.map_cons, busy] at ih hle' ⊢
    rcases List.mem_cons.1 hm with rfl | hm
    · have hn : ¬ l.step + adv < 15 := by omega
      simp only [hs, hn, ↓reduceIte]
      omega
    · have := ih ⟨l, hm, hs, he⟩
      by_cases hs0 : l0.step < 15
      · by_cases hb : l0.step + adv < 15 <;> simp only [hs0, hb, ↓reduceIte] <;> omega
      · simp only [hs0, ↓reduceIte]; omega

theorem finish_work (adv : Nat) (ls : List (Lane α)) (e : Nat → α) (ha : AdvOK adv ls) :
    laneW (finish adv (hashLanes F adv ls) e).1 + adv * busy ls = laneW ls := by
  rw [finish_fst]
  induction ls with
  | nil => simp [hashLanes, laneW, busy]
  | cons l ls ih =>
    have ha' : AdvOK adv ls := fun l h => ha l (List.mem_cons_of_mem _ h)
    have ih' := ih ha'
    simp only [hashLanes, List.map_cons, laneW, busy] at ih' ⊢
    by_cases hs : l.step < 15
    · have hadv := ha l List.mem_cons_self hs
      rw [Nat.mul_add]
      by_cases hb : l.step + adv < 15 <;> simp only [hs, hb, ↓reduceIte] <;> omega
    · simp only [hs, ↓reduceIte, Nat.zero_add]; omega

/-! #### Invariant, measure and termination -/

/-- Scheduler invariant for the chains c < count. -/
def Inv (count : Nat) (st : VState α) : Prop :=
  st.lanes ≠ [] ∧ (∀ l ∈ st.lanes, LaneOK F start sig l) ∧
  (∀ c, c < count → st.ends c = endp F start sig c ∨ Busy c st.lanes ∨ c ∈ jobs.drop st.cursor)

/-- Pending jobs: busy lanes plus unread queue entries. -/
def pending (st : VState α) : Nat := busy st.lanes + (jobs.length - st.cursor)

/-- Remaining F steps. -/
def remW (st : VState α) : Nat := laneW st.lanes + queueW start (jobs.drop st.cursor)

theorem exists_busy (ls : List (Lane α)) (h : 0 < busy ls) : ∃ l ∈ ls, l.step < 15 := by
  induction ls with
  | nil => simp [busy] at h
  | cons l ls ih =>
    simp only [busy] at h
    by_cases hs : l.step < 15
    · exact ⟨l, List.mem_cons_self, hs⟩
    · simp only [hs, ↓reduceIte, Nat.zero_add] at h
      obtain ⟨l', hm, hs'⟩ := ih h
      exact ⟨l', List.mem_cons_of_mem _ hm, hs'⟩

theorem laneW_zero (ls : List (Lane α)) (h : busy ls = 0) : laneW ls = 0 := by
  induction ls with
  | nil => rfl
  | cons l ls ih =>
    have hz := busy_zero _ h l List.mem_cons_self
    simp only [busy, hz, ↓reduceIte, Nat.zero_add] at h
    simp only [laneW, hz, ↓reduceIte, Nat.zero_add]
    exact ih h

theorem tick_some (hJ : JobsOK start jobs) (count : Nat) (st st' : VState α)
    (hI : Inv F start sig jobs count st) (ht : tick F start sig jobs st = some st') :
    Inv F start sig jobs count st' ∧ pending jobs st' < pending jobs st ∧
      st'.work + remW start jobs st' = st.work + remW start jobs st := by
  obtain ⟨hne, hl, hc⟩ := hI
  have hrl := refill_ok F start sig jobs hJ st.lanes st.cursor 16 hl
  have hadv := refill_adv start sig jobs st.lanes st.cursor 16
  have hpend := refill_pending start sig jobs hJ st.lanes st.cursor 16
  have hwork := refill_work start sig jobs hJ st.lanes st.cursor 16
  have hlen := refill_length start sig jobs st.lanes st.cursor 16
  have hcov := refill_cover start sig jobs hJ st.lanes st.cursor 16
  unfold tick at ht
  generalize refill start sig jobs st.lanes st.cursor 16 = r at ht hrl hadv hpend hwork hlen hcov
  by_cases h16 : r.2.2 = 16
  · simp [h16] at ht
  · simp only [h16, ↓reduceIte, Option.some.injEq] at ht
    subst ht
    have hAdv : AdvOK r.2.2 r.1 := fun l hm hs => by
      rw [hadv]; exact minAdv_le_lane r.1 16 l hm hs
    refine ⟨⟨?_, finish_ok F start sig _ _ _ hrl hAdv, ?_⟩, ?_, ?_⟩
    · intro hnil
      have := congrArg List.length hnil
      simp only [List.length_nil] at this
      rw [finish_length, hlen] at this
      exact hne (List.eq_nil_of_length_eq_zero this)
    · intro c hcnt
      have hc' : st.ends c = endp F start sig c ∨ Busy c r.1 ∨ c ∈ jobs.drop r.2.1 := by
        rcases hc c hcnt with h | h | h
        · exact Or.inl h
        · exact Or.inr (hcov c (Or.inl h))
        · exact Or.inr (hcov c (Or.inr h))
      rcases hc' with h | h | h
      · rcases finish_ends F start sig _ _ _ hrl hAdv c (Or.inl h) with h2 | h2
        · exact Or.inl h2
        · exact Or.inr (Or.inl h2)
      · rcases finish_ends F start sig _ _ _ hrl hAdv c (Or.inr h) with h2 | h2
        · exact Or.inl h2
        · exact Or.inr (Or.inl h2)
      · exact Or.inr (Or.inr h)
    · unfold pending
      simp only
      rcases minAdv_attained r.1 16 with h | ⟨l, hm, hs, he⟩
      · exact absurd (hadv.trans h) h16
      · have := finish_busy_lt F r.2.2 r.1 st.ends ⟨l, hm, hs, hadv.trans he⟩
        omega
    · unfold remW
      simp only
      have := finish_work F r.2.2 r.1 st.ends hAdv
      omega

theorem tick_none (hJ : JobsOK start jobs) (count : Nat) (st : VState α)
    (hI : Inv F start sig jobs count st) (ht : tick F start sig jobs st = none) :
    (∀ c, c < count → st.ends c = endp F start sig c) ∧ remW start jobs st = 0 := by
  obtain ⟨hne, hl, hc⟩ := hI
  have hadv := refill_adv start sig jobs st.lanes st.cursor 16
  have hidle := refill_idle start sig jobs hJ st.lanes st.cursor 16 hne (fun l h => (hl l h).1)
  have hcov := refill_cover start sig jobs hJ st.lanes st.cursor 16
  have hw := refill_work start sig jobs hJ st.lanes st.cursor 16
  unfold tick at ht
  generalize refill start sig jobs st.lanes st.cursor 16 = r at ht hadv hidle hcov hw
  by_cases h16 : r.2.2 = 16
  · have hb : busy r.1 = 0 := by
      rcases Nat.eq_zero_or_pos (busy r.1) with h | h
      · exact h
      · exfalso
        obtain ⟨l, hm, hs⟩ := exists_busy r.1 h
        have := minAdv_le_lane r.1 16 l hm hs
        omega
    have hdrop : jobs.drop r.2.1 = [] := List.drop_eq_nil_of_le (hidle hb)
    have hz := busy_zero r.1 hb
    refine ⟨fun c hcnt => ?_, ?_⟩
    · rcases hc c hcnt with h | h | h
      · exact h
      · rcases hcov c (Or.inl h) with ⟨l, hm, hs, _⟩ | h2
        · exact absurd hs (hz l hm)
        · rw [hdrop] at h2; simp at h2
      · rcases hcov c (Or.inr h) with ⟨l, hm, hs, _⟩ | h2
        · exact absurd hs (hz l hm)
        · rw [hdrop] at h2; simp at h2
    · rw [hdrop, laneW_zero r.1 hb, show queueW start ([] : List Nat) = 0 from rfl] at hw
      unfold remW
      omega
  · simp [h16] at ht

/-- **Termination and correctness of the tick loop.**  From any invariant state with at
    most n pending jobs, n ticks end in a state where the next tick breaks, every chain
    c < count holds its Alg. 8 endpoint, and the ghost F-step counter has grown by
    exactly the remaining work. -/
theorem run_correct (hJ : JobsOK start jobs) (count n : Nat) (st : VState α)
    (hI : Inv F start sig jobs count st) (hP : pending jobs st ≤ n) :
    tick F start sig jobs (run F start sig jobs n st) = none ∧
    (∀ c, c < count → (run F start sig jobs n st).ends c = endp F start sig c) ∧
    (run F start sig jobs n st).work = st.work + remW start jobs st := by
  induction n generalizing st with
  | zero =>
    have hb : busy st.lanes = 0 := by unfold pending at hP; omega
    have hcur : jobs.length ≤ st.cursor := by unfold pending at hP; omega
    have hpend := refill_pending start sig jobs hJ st.lanes st.cursor 16
    have hcur' := refill_cur start sig jobs st.lanes st.cursor 16
    have hb' : busy (refill start sig jobs st.lanes st.cursor 16).1 = 0 := by omega
    have ht : tick F start sig jobs st = none := by
      have hadv := refill_adv start sig jobs st.lanes st.cursor 16
      have hm : minAdv (refill start sig jobs st.lanes st.cursor 16).1 16 = 16 := by
        rcases minAdv_attained (refill start sig jobs st.lanes st.cursor 16).1 16 with
          h | ⟨l, hm, hs, _⟩
        · exact h
        · exact absurd hs (busy_zero _ hb' l hm)
      unfold tick
      simp [hadv, hm]
    obtain ⟨h1, h2⟩ := tick_none F start sig jobs hJ count st hI ht
    exact ⟨ht, h1, by simp [run, h2]⟩
  | succ n ih =>
    simp only [run]
    split
    · rename_i hnone
      obtain ⟨h1, h2⟩ := tick_none F start sig jobs hJ count st hI hnone
      exact ⟨hnone, h1, by rw [h2]; rfl⟩
    · rename_i st' hsome
      obtain ⟨hI', hlt, hw⟩ := tick_some F start sig jobs hJ count st st' hI hsome
      obtain ⟨r1, r2, r3⟩ := ih st' hI' (by omega)
      exact ⟨r1, r2, r3.trans hw⟩

end Verify

/-! #### Counting-sort job order (trees.clvr) -/

section CountSort

/-- Bucket order produced by the `bins` prefix sums: all chains with digit 0 (in chain
    order), then digit 1, ..., then digit D - 1. -/
def buckets (start : Nat → Nat) (l : List Nat) : Nat → List Nat
  | 0 => []
  | D + 1 => buckets start l D ++ l.filter (fun c => start c == D)

theorem mem_buckets (start : Nat → Nat) (l : List Nat) (D c : Nat) :
    c ∈ buckets start l D ↔ c ∈ l ∧ start c < D := by
  induction D with
  | zero => simp [buckets]
  | succ D ih =>
    simp only [buckets, List.mem_append, ih, List.mem_filter, beq_iff_eq]
    constructor
    · rintro (⟨h1, h2⟩ | ⟨h1, h2⟩) <;> exact ⟨h1, by omega⟩
    · rintro ⟨h1, h2⟩
      by_cases h : start c < D
      · exact Or.inl ⟨h1, h⟩
      · exact Or.inr ⟨h1, by omega⟩

/-- Weighted size of a filter splits along the last bucket. -/
theorem filter_split (start : Nat → Nat) (g : Nat → Nat) (l : List Nat) (D : Nat) :
    ((l.filter (fun c => decide (start c < D + 1))).map g).sum =
      ((l.filter (fun c => decide (start c < D))).map g).sum +
        ((l.filter (fun c => start c == D)).map g).sum := by
  induction l with
  | nil => rfl
  | cons x xs ih =>
    simp only [List.filter_cons, beq_iff_eq]
    by_cases h1 : start x < D
    · have h2 : start x < D + 1 := by omega
      have h3 : ¬ start x = D := by omega
      simp [h1, h2, h3, ih]; omega
    · by_cases h3 : start x = D
      · simp [h3, ih]; omega
      · have h2 : ¬ start x < D + 1 := by omega
        simp [h1, h2, h3, ih]

theorem buckets_sum (start : Nat → Nat) (g : Nat → Nat) (l : List Nat) (D : Nat) :
    ((buckets start l D).map g).sum = ((l.filter (fun c => decide (start c < D))).map g).sum := by
  induction D with
  | zero =>
    simp only [buckets, List.map_nil, List.sum_nil]
    induction l with
    | nil => rfl
    | cons x xs ih =>
      rw [List.filter_cons]
      simp only [Nat.not_lt_zero, decide_false, Bool.false_eq_true, ↓reduceIte]
      exact ih
  | succ D ih =>
    rw [buckets, List.map_append, List.sum_append, ih, filter_split]

theorem buckets_length (start : Nat → Nat) (count : Nat) :
    (buckets start (List.range count) 15).length ≤ count := by
  have h := buckets_sum start (fun _ => 1) (List.range count) 15
  have e : ∀ l : List Nat, (l.map (fun _ => 1)).sum = l.length := by
    intro l; induction l with
    | nil => rfl
    | cons x xs ih => simp [ih]; omega
  rw [e, e] at h
  rw [h]
  exact Nat.le_trans (List.length_filter_le _ _) (Nat.le_of_eq List.length_range)

/-- The work of the job queue is the work of every chain c < count. -/
theorem buckets_work (start : Nat → Nat) (count : Nat) (hs : ∀ c, start c ≤ 15) :
    queueW start (buckets start (List.range count) 15) =
      ((List.range count).map (fun c => 15 - start c)).sum := by
  unfold queueW
  rw [buckets_sum]
  generalize List.range count = l
  induction l with
  | nil => rfl
  | cons x xs ih =>
    simp only [List.filter_cons]
    by_cases h : start x < 15
    · simp [h, ih]
    · have : start x = 15 := by have := hs x; omega
      simp [ih, this]

theorem buckets_jobsOK (start : Nat → Nat) (count : Nat) (hc : count ≤ 67) :
    JobsOK start (buckets start (List.range count) 15) := by
  refine ⟨fun c hm => ?_, Nat.le_trans (buckets_length start count) hc⟩
  rw [mem_buckets, List.mem_range] at hm
  exact ⟨hm.2, by omega⟩

end CountSort

/-! #### `slhWotsFromSig` end to end -/

section FromSig

variable {α : Type}

/-- Initial `ends` (trees.clvr): digit-15 chains copy their signature node. -/
def initEnds (start : Nat → Nat) (sig : Nat → α) (z : α) (c : Nat) : α :=
  if start c = 15 then sig c else z

/-- Initial state (lines 94-97): 4 idle lanes (`steps = 15`), cursor 0, zero counter. -/
def initState (start : Nat → Nat) (sig : Nat → α) (z : α) : VState α :=
  ⟨List.replicate 4 ⟨0, 15, z⟩, 0, initEnds start sig z, 0⟩

/-- The tick loop of `slhWotsFromSig` with its `count` budget and counting-sort jobs. -/
def wotsFromSigRun (count : Nat) (F : Nat → Nat → α → α) (start : Nat → Nat) (sig : Nat → α)
    (z : α) : VState α :=
  run F start sig (buckets start (List.range count) 15) count (initState start sig z)

theorem initState_inv (count : Nat) (F : Nat → Nat → α → α) (start : Nat → Nat)
    (sig : Nat → α) (z : α) (hs : ∀ c, start c ≤ 15) :
    Inv F start sig (buckets start (List.range count) 15) count (initState start sig z) := by
  refine ⟨by simp [initState], fun l hm => ?_, fun c hc => ?_⟩
  · simp only [initState, List.mem_replicate] at hm
    rw [hm.2]
    exact ⟨Nat.le_refl _, fun h => absurd h (Nat.lt_irrefl _)⟩
  · by_cases h15 : start c = 15
    · left
      simp only [initState, initEnds, h15, ↓reduceIte, endp, Nat.sub_self]
      rfl
    · right; right
      simp only [initState, List.drop_zero]
      rw [mem_buckets, List.mem_range]
      exact ⟨hc, by have := hs c; omega⟩

/-- **`slhWotsFromSig` scheduler theorem.**  For every count <= 67 and every start-digit
    vector with digits <= 15:
    (1) the `break` fires within the `count`-tick budget (the next tick after the loop
        would break, so the budget is never the binding constraint);
    (2) every chain c < count holds chain(sig_c, d_c, 15 - d_c), i.e. exactly
        15 - d_c F steps at hash addresses d_c .. 14;
    (3) the number of useful F steps is exactly the sum of (15 - d_c) over c < count;
    (4) T_len receives exactly the Alg. 8 wots_pkFromSig input. -/
theorem wotsFromSig_correct (count : Nat) (hcount : count ≤ 67) (F : Nat → Nat → α → α)
    (T : List α → α) (start : Nat → Nat) (sig : Nat → α) (z : α) (hs : ∀ c, start c ≤ 15) :
    tick F start sig (buckets start (List.range count) 15) (wotsFromSigRun count F start sig z) = none ∧
    (∀ c, c < count → (wotsFromSigRun count F start sig z).ends c =
      chain (F c) (sig c) (start c) (15 - start c)) ∧
    (wotsFromSigRun count F start sig z).work = ((List.range count).map (fun c => 15 - start c)).sum ∧
    T ((List.range count).map (wotsFromSigRun count F start sig z).ends) =
      wotsPkFromSig count F T sig start := by
  have hJ := buckets_jobsOK start count hcount
  have hP : pending (buckets start (List.range count) 15) (initState start sig z) ≤ count := by
    unfold pending
    have hb : busy (initState start sig z).lanes = 0 := by simp [initState, busy]
    rw [hb]
    have := buckets_length start count
    simp only [initState]; omega
  obtain ⟨h1, h2, h3⟩ := run_correct F start sig _ hJ count count (initState start sig z)
    (initState_inv count F start sig z hs) hP
  refine ⟨h1, h2, ?_, ?_⟩
  · unfold wotsFromSigRun
    rw [h3]
    simp only [initState, remW, List.drop_zero, Nat.zero_add]
    have hl : laneW (List.replicate 4 (⟨0, 15, z⟩ : Lane α)) = 0 := by
      simp [List.replicate, laneW]
    rw [hl, Nat.zero_add, buckets_work start count hs]
  · unfold wotsPkFromSig wotsEndpoint
    refine congrArg _ (List.map_congr_left ?_)
    intro c hc
    rw [List.mem_range] at hc
    exact h2 c hc

/-- **All twelve parameter sets.**  With the kernel digits `codeDigit n X & 15`
    (`declassify(digits[chain]).toU32() & 15u32`, trees.clvr) of any n-byte WOTS+
    message, `slhWotsFromSig` terminates within len = 2n + 3 <= 67 ticks, applies
    exactly the sum of (15 - d_c) F steps, and feeds T_len exactly the input of FIPS 205
    Alg. 8 wots_pkFromSig on the FIPS digit vector. -/
theorem slhWotsFromSig_eq_alg8 (p : PqProofs.SlhDsaParams.ParamSet) (F : Nat → Nat → α → α)
    (T : List α → α) (sig : Nat → α) (X : Nat → Nat) (hX : ∀ j, X j < 256) (z : α) :
    let start := fun c => PqProofs.SlhDsaEncoding.codeDigit p.geom.n X c &&& 15
    let st := wotsFromSigRun p.geom.len F start sig z
    tick F start sig (buckets start (List.range p.geom.len) 15) st = none ∧
    st.work = ((List.range p.geom.len).map
      (fun c => 15 - PqProofs.SlhDsaEncoding.wotsDigits p.geom.n X c)).sum ∧
    T ((List.range p.geom.len).map st.ends) =
      wotsPkFromSig p.geom.len F T sig (PqProofs.SlhDsaEncoding.wotsDigits p.geom.n X) := by
  intro start st
  have hlen : p.geom.len = 2 * p.geom.n + 3 := PqProofs.SlhDsaParams.paramSet_len p
  have hn : p.geom.n ≤ 32 := by
    rcases PqProofs.SlhDsaParams.n_values p.row with h | h | h <;>
      simp [PqProofs.SlhDsaParams.ParamSet.geom, h]
  have hs : ∀ c, start c ≤ 15 := fun c => Nat.and_le_right
  have hdig : ∀ c, c < p.geom.len →
      start c = PqProofs.SlhDsaEncoding.wotsDigits p.geom.n X c := by
    intro c hc
    simp only [start]
    rw [PqProofs.SlhDsaEncoding.codeDigit_eq_wotsDigits p.geom.n X hX hn c (by omega)]
    have := PqProofs.SlhDsaEncoding.wotsDigits_le_15 p.geom.n X c
    exact Nat.and_two_pow_sub_one_of_lt_two_pow (show _ < 2 ^ 4 by omega)
  obtain ⟨h1, _, h3, h4⟩ := wotsFromSig_correct p.geom.len
    (PqProofs.SlhDsaParams.len_le_67 p.row) F T start sig z hs
  refine ⟨h1, ?_, ?_⟩
  · rw [h3]
    refine congrArg _ (List.map_congr_left ?_)
    intro c hc
    rw [List.mem_range] at hc
    rw [hdig c hc]
  · rw [h4]
    unfold wotsPkFromSig wotsEndpoint
    refine congrArg _ (List.map_congr_left ?_)
    intro c hc
    rw [List.mem_range] at hc
    rw [hdig c hc]

end FromSig

end PqProofs.SlhDsaWots
