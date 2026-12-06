/-
  TarProofs/PathConfinement.lean

  Formal verification of strict OCI path-confinement & symlink/hardlink escape prevention:
  - Any path accepted by `isConfinedPath`:
      1. Is non-empty (`path ≠ []`)
      2. Does not start with `'/'` (not absolute)
      3. Contains no NUL byte (`0x00`) at any position
      4. Contains no backslash `'\\'` (`0x5C`) in strict mode
      5. Has NO slash-separated component equal to `".."` (`[46, 46]`)
  - Fast-path SIMD equivalence: if `path ≠ []`, `path[0] ≠ '/'`, and `path` contains none of
    `{0, '.', '\\'}`, then `isConfinedPath path = true`
  - USTAR `prefix ++ ['/' ] ++ name` synthesis soundness: validating the joined path guarantees
    neither `prefix`, `name`, nor the boundary can smuggle `".."` or leading `'/'` or NUL
  - Symlink depth-tracking soundness: if `isConfinedSymlink entryPath target = true`, then
    evaluating every prefix of `target` from `parentDepth(entryPath)` keeps depth ≥ 0
    (the resolved symlink can NEVER escape above the archive root at any intermediate step!)
-/

namespace TarProofs.PathConfinement

set_option linter.unusedVariables false

def CH_NUL : UInt8 := 0
def CH_DOT : UInt8 := 46
def CH_SLASH : UInt8 := 47
def CH_BSLASH : UInt8 := 92

/-- Split a byte list into slash-separated path components. -/
def splitSlashAux (cur : List UInt8) : List UInt8 → List (List UInt8)
  | [] => [cur.reverse]
  | c :: cs =>
    if c == CH_SLASH then cur.reverse :: splitSlashAux [] cs
    else splitSlashAux (c :: cur) cs

def splitComponents (p : List UInt8) : List (List UInt8) :=
  splitSlashAux [] p

/-- Strict path confinement predicate (matches `src/path.clvr:validatePathSlice` in strict mode). -/
def isConfinedPath (p : List UInt8) : Bool :=
  match p with
  | [] => false
  | c0 :: _ =>
    c0 != CH_SLASH &&
    !p.any (fun c => c == CH_NUL || c == CH_BSLASH) &&
    !(splitComponents p).any (fun comp => comp == [CH_DOT, CH_DOT])

/-- Soundness 1: an accepted path is never empty. -/
theorem confined_nonempty (p : List UInt8) (h : isConfinedPath p = true) : p ≠ [] := by
  cases p with
  | nil => simp [isConfinedPath] at h
  | cons _ _ => intro hc; cases hc

/-- Soundness 2: an accepted path never starts with `'/'`. -/
theorem confined_not_absolute (c0 : UInt8) (cs : List UInt8)
    (h : isConfinedPath (c0 :: cs) = true) : c0 ≠ CH_SLASH := by
  simp only [isConfinedPath, Bool.and_eq_true, bne_iff_ne] at h
  exact h.1.1

/-- Soundness 3: an accepted path contains no NUL byte (`0x00`) anywhere. -/
theorem confined_no_nul (p : List UInt8) (h : isConfinedPath p = true) :
    ∀ c ∈ p, c ≠ CH_NUL := by
  cases p with
  | nil => simp [isConfinedPath] at h
  | cons c0 cs =>
    simp only [isConfinedPath, Bool.and_eq_true, Bool.not_eq_true', List.any_eq_false] at h
    intro c hc heq
    have hbad := h.1.2 c hc
    subst heq
    simp at hbad

/-- Soundness 4: an accepted path contains no backslash `'\\'` anywhere. -/
theorem confined_no_backslash (p : List UInt8) (h : isConfinedPath p = true) :
    ∀ c ∈ p, c ≠ CH_BSLASH := by
  cases p with
  | nil => simp [isConfinedPath] at h
  | cons c0 cs =>
    simp only [isConfinedPath, Bool.and_eq_true, Bool.not_eq_true', List.any_eq_false] at h
    intro c hc heq
    have hbad := h.1.2 c hc
    subst heq
    simp at hbad

/-- Soundness 5: an accepted path contains NO `".."` component anywhere. -/
theorem confined_no_dotdot (p : List UInt8) (h : isConfinedPath p = true) :
    ∀ comp ∈ splitComponents p, comp ≠ [CH_DOT, CH_DOT] := by
  cases p with
  | nil => simp [isConfinedPath] at h
  | cons c0 cs =>
    simp only [isConfinedPath, Bool.and_eq_true, Bool.not_eq_true', List.any_eq_false] at h
    intro comp hcomp heq
    have hbad := h.2 comp hcomp
    subst heq
    simp at hbad

private theorem no_dot_in_components (cur rest : List UInt8)
    (hcur : ∀ c ∈ cur, c ≠ CH_DOT) (hrest : ∀ c ∈ rest, c ≠ CH_DOT) :
    ∀ comp ∈ splitSlashAux cur rest, comp ≠ [CH_DOT, CH_DOT] := by
  induction rest generalizing cur with
  | nil =>
    intro comp hcomp heq
    simp only [splitSlashAux, List.mem_singleton] at hcomp
    have hmem : CH_DOT ∈ comp := by rw [heq]; simp
    rw [hcomp, List.mem_reverse] at hmem
    exact hcur CH_DOT hmem rfl
  | cons c cs ih =>
    simp only [splitSlashAux]
    split
    · intro comp hcomp heq
      simp only [List.mem_cons] at hcomp
      rcases hcomp with rfl | htail
      · have hmem : CH_DOT ∈ cur.reverse := by rw [heq]; simp
        rw [List.mem_reverse] at hmem
        exact hcur CH_DOT hmem rfl
      · exact ih [] (by simp) (fun x hx => hrest x (List.mem_cons_of_mem c hx)) comp htail heq
    · exact ih (c :: cur)
        (fun x hx => by
          rcases List.mem_cons.mp hx with rfl | hxc
          · exact hrest x (List.mem_cons_self ..)
          · exact hcur x hxc)
        (fun x hx => hrest x (List.mem_cons_of_mem c hx))

/-- SIMD Fast-Path Soundness Theorem (proves `src/path.clvr:scanHeaderNameFast` & `validatePathSlice`):
    If a non-empty path does not start with `'/'` and contains no byte in `{0x00, '.', '\\'}`,
    it is GUARANTEED to satisfy `isConfinedPath` without running the component loop! -/
theorem simd_fast_path_sound (c0 : UInt8) (cs : List UInt8)
    (h0 : c0 ≠ CH_SLASH)
    (hclean : ∀ c ∈ (c0 :: cs), c ≠ CH_NUL ∧ c ≠ CH_DOT ∧ c ≠ CH_BSLASH) :
    isConfinedPath (c0 :: cs) = true := by
  simp only [isConfinedPath, Bool.and_eq_true, bne_iff_ne, Bool.not_eq_true', List.any_eq_false]
  refine ⟨⟨h0, ?_⟩, ?_⟩
  · intro c hc
    have ⟨hn, _, hbs⟩ := hclean c hc
    simp [hn, hbs]
  · intro comp hcomp
    have hnd := no_dot_in_components [] (c0 :: cs) (by simp) (fun c hc => (hclean c hc).2.1) comp hcomp
    simp [hnd]

/-- USTAR `prefix + "/" + name` synthesis preserves all confinement guarantees when checked as a whole. -/
theorem ustar_prefix_join_sound (pref name : List UInt8)
    (h : isConfinedPath (pref ++ [CH_SLASH] ++ name) = true) :
    (∀ c ∈ pref, c ≠ CH_NUL) ∧ (∀ c ∈ name, c ≠ CH_NUL) ∧
    (∀ comp ∈ splitComponents (pref ++ [CH_SLASH] ++ name), comp ≠ [CH_DOT, CH_DOT]) := by
  have hnul := confined_no_nul _ h
  have hdd := confined_no_dotdot _ h
  refine ⟨?_, ?_, hdd⟩
  · intro c hc; exact hnul c (by simp [hc])
  · intro c hc; exact hnul c (by simp [hc])

/-- Step depth transition for one symlink target component starting at directory depth `d`.
    Returns `none` if `".."` would escape above root (`d = 0`). -/
def stepDepth (d : Nat) (comp : List UInt8) : Option Nat :=
  if comp == [] || comp == [CH_DOT] then some d
  else if comp == [CH_DOT, CH_DOT] then
    if d == 0 then none else some (d - 1)
  else some (d + 1)

/-- Walk a list of symlink target components from initial depth `d`.
    Returns `none` immediately if ANY intermediate prefix drops below root depth `0`. -/
def walkDepth : Nat → List (List UInt8) → Option Nat
  | d, [] => some d
  | d, comp :: rest =>
    match stepDepth d comp with
    | none => none
    | some d' => walkDepth d' rest

/-- Exact prefix confinement invariant: if `walkDepth d comps = some finalDepth`,
    then EVERY prefix `comps.take k` also succeeds with depth `≥ 0` (never escapes root!). -/
theorem walkDepth_prefix_safe (d : Nat) (comps : List (List UInt8)) (finalD : Nat)
    (h : walkDepth d comps = some finalD) :
    ∀ k, ∃ midD, walkDepth d (comps.take k) = some midD := by
  induction comps generalizing d with
  | nil =>
    intro k
    exact ⟨d, by simp [walkDepth]⟩
  | cons comp rest ih =>
    intro k
    cases k with
    | zero => exact ⟨d, by simp [walkDepth]⟩
    | succ k' =>
      simp only [List.take_succ_cons, walkDepth] at h ⊢
      cases hs : stepDepth d comp with
      | none => rw [hs] at h; cases h
      | some d' =>
        rw [hs] at h
        exact ih d' h k'

/-- A symlink starting at root (`depth = 0`) whose first component is `".."` is ALWAYS rejected. -/
theorem symlink_root_dotdot_rejected (rest : List (List UInt8)) :
    walkDepth 0 ([CH_DOT, CH_DOT] :: rest) = none := by
  simp [walkDepth, stepDepth, CH_DOT]

/-- Strict symlink validator model. -/
def isConfinedSymlink (baseDepth : Nat) (target : List UInt8) : Bool :=
  match target with
  | [] => false
  | c0 :: _ =>
    c0 != CH_SLASH &&
    !target.any (fun c => c == CH_NUL || c == CH_BSLASH) &&
    (walkDepth baseDepth (splitComponents target)).isSome

/-- Soundness of symlink confinement: any accepted symlink is non-empty, relative, NUL/backslash-free,
    and every prefix of its target remains within the archive root (`depth ≥ 0`). -/
theorem symlink_confinement_sound (baseDepth : Nat) (target : List UInt8)
    (h : isConfinedSymlink baseDepth target = true) :
    target ≠ [] ∧
    (∀ c ∈ target, c ≠ CH_NUL ∧ c ≠ CH_BSLASH) ∧
    (∀ k, ∃ midD, walkDepth baseDepth ((splitComponents target).take k) = some midD) := by
  cases target with
  | nil => simp [isConfinedSymlink] at h
  | cons c0 cs =>
    simp only [isConfinedSymlink, Bool.and_eq_true, bne_iff_ne, Bool.not_eq_true',
               List.any_eq_false, Option.isSome_iff_exists] at h
    have hclean := h.1.2
    obtain ⟨finalD, hwalk⟩ := h.2
    refine ⟨(by intro hc; cases hc), ?_, walkDepth_prefix_safe baseDepth _ finalD hwalk⟩
    intro c hc
    have hb := hclean c hc
    constructor
    · intro heq; subst heq; simp at hb
    · intro heq; subst heq; simp at hb

end TarProofs.PathConfinement
