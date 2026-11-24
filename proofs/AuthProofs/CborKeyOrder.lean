/-
  AuthProofs/CborKeyOrder.lean

  Standalone Lean 4 kernel proofs for BOTH RFC 8949 §4.2.1 bytewise lexicographic
  canonical key order AND CTAP2 §6 length-first-then-lexicographic canonical key order:
  - Strict total order properties (irreflexive, asymmetric, transitive, trichotomous)
  - Global Duplicate-Key Freedom Theorem: adjacent strict ordering guarantees
    zero duplicate keys across the entire CBOR map!
  Pure Lean 4 stdlib (zero Mathlib, complete kernel-checked proofs).
-/

namespace AuthProofs.CborKeyOrder

/-- RFC 8949 §4.2.1 pure bytewise lexicographic strict order on encoded CBOR keys. -/
def lexLt : List Nat → List Nat → Prop
  | [], [] => False
  | [], _ :: _ => True
  | _ :: _, [] => False
  | a :: as, b :: bs => a < b ∨ (a = b ∧ lexLt as bs)

/-- CTAP2 §6 / RFC 7049 §3.9 canonical key order: shorter byte length first, then bytewise lex. -/
def ctap2Lt (a b : List Nat) : Prop :=
  a.length < b.length ∨ (a.length = b.length ∧ lexLt a b)

-- ---- 1. RFC 8949 §4.2.1 bytewise lexicographic strict total order ----

theorem lexLt_irrefl : ∀ a : List Nat, ¬ lexLt a a
  | [] => by simp [lexLt]
  | a :: as => by
    intro h
    unfold lexLt at h
    rcases h with hlt | ⟨_, hrec⟩
    · exact Nat.lt_irrefl a hlt
    · exact lexLt_irrefl as hrec

theorem lexLt_trans : ∀ {a b c : List Nat}, lexLt a b → lexLt b c → lexLt a c
  | [], [], _, h1, _ => by simp [lexLt] at h1
  | [], _ :: _, [], _, h2 => by simp [lexLt] at h2
  | [], _ :: _, _ :: _, _, _ => by simp [lexLt]
  | _ :: _, [], _, h1, _ => by simp [lexLt] at h1
  | _ :: _, _ :: _, [], _, h2 => by simp [lexLt] at h2
  | a :: as, b :: bs, c :: cs, h1, h2 => by
    unfold lexLt at h1 h2 ⊢
    rcases h1 with hlt1 | ⟨heq1, hrec1⟩
    · rcases h2 with hlt2 | ⟨heq2, _⟩
      · exact Or.inl (Nat.lt_trans hlt1 hlt2)
      · subst heq2; exact Or.inl hlt1
    · subst heq1
      rcases h2 with hlt2 | ⟨heq2, hrec2⟩
      · exact Or.inl hlt2
      · subst heq2; exact Or.inr ⟨rfl, lexLt_trans hrec1 hrec2⟩

theorem lexLt_asymm {a b : List Nat} (h1 : lexLt a b) (h2 : lexLt b a) : False :=
  lexLt_irrefl a (lexLt_trans h1 h2)

theorem lexLt_ne {a b : List Nat} (h : lexLt a b) : a ≠ b := by
  intro heq; subst heq; exact lexLt_irrefl a h

theorem lexLt_trichotomy : ∀ a b : List Nat, lexLt a b ∨ a = b ∨ lexLt b a
  | [], [] => Or.inr (Or.inl rfl)
  | [], _ :: _ => Or.inl (by simp [lexLt])
  | _ :: _, [] => Or.inr (Or.inr (by simp [lexLt]))
  | a :: as, b :: bs => by
    rcases Nat.lt_trichotomy a b with hlt | heq | hgt
    · exact Or.inl (Or.inl hlt)
    · subst heq
      rcases lexLt_trichotomy as bs with h1 | h2 | h3
      · exact Or.inl (Or.inr ⟨rfl, h1⟩)
      · subst h2; exact Or.inr (Or.inl rfl)
      · exact Or.inr (Or.inr (Or.inr ⟨rfl, h3⟩))
    · exact Or.inr (Or.inr (Or.inl hgt))

-- ---- 2. CTAP2 §6 length-first canonical strict total order ----

theorem ctap2Lt_irrefl (a : List Nat) : ¬ ctap2Lt a a := by
  intro h
  unfold ctap2Lt at h
  rcases h with hlen | ⟨_, hlex⟩
  · exact Nat.lt_irrefl _ hlen
  · exact lexLt_irrefl a hlex

theorem ctap2Lt_trans {a b c : List Nat} (h1 : ctap2Lt a b) (h2 : ctap2Lt b c) :
    ctap2Lt a c := by
  unfold ctap2Lt at h1 h2 ⊢
  rcases h1 with hl1 | ⟨he1, hx1⟩
  · rcases h2 with hl2 | ⟨he2, _⟩
    · exact Or.inl (Nat.lt_trans hl1 hl2)
    · exact Or.inl (he2 ▸ hl1)
  · rcases h2 with hl2 | ⟨he2, hx2⟩
    · exact Or.inl (he1 ▸ hl2)
    · exact Or.inr ⟨he1.trans he2, lexLt_trans hx1 hx2⟩

theorem ctap2Lt_asymm {a b : List Nat} (h1 : ctap2Lt a b) (h2 : ctap2Lt b a) : False :=
  ctap2Lt_irrefl a (ctap2Lt_trans h1 h2)

theorem ctap2Lt_ne {a b : List Nat} (h : ctap2Lt a b) : a ≠ b := by
  intro heq; subst heq; exact ctap2Lt_irrefl a h

theorem ctap2Lt_trichotomy (a b : List Nat) : ctap2Lt a b ∨ a = b ∨ ctap2Lt b a := by
  rcases Nat.lt_trichotomy a.length b.length with hlt | heq | hgt
  · exact Or.inl (Or.inl hlt)
  · rcases lexLt_trichotomy a b with hx1 | hx2 | hx3
    · exact Or.inl (Or.inr ⟨heq, hx1⟩)
    · exact Or.inr (Or.inl hx2)
    · exact Or.inr (Or.inr (Or.inr ⟨heq.symm, hx3⟩))
  · exact Or.inr (Or.inr (Or.inl hgt))

/-- When two keys have equal encoded byte length, CTAP2 and RFC 8949 orders coincide. -/
theorem ctap2_eq_lex_of_same_len {a b : List Nat} (hlen : a.length = b.length) :
    ctap2Lt a b ↔ lexLt a b := by
  unfold ctap2Lt
  constructor
  · intro h
    rcases h with hlt | ⟨_, hx⟩
    · omega
    · exact hx
  · intro hx
    exact Or.inr ⟨hlen, hx⟩

/-- Classic RFC 8949 vs CTAP2 separation: key `-1` (`[0x20]`) vs key `24` (`[0x18, 0x18]`). -/
theorem ctap2_vs_rfc8949_separation :
    ctap2Lt [0x20] [0x18, 0x18] ∧ lexLt [0x18, 0x18] [0x20] := by
  constructor
  · unfold ctap2Lt; left; decide
  · unfold lexLt; left; decide

-- ---- 3. Global Duplicate-Key Freedom from Adjacent Comparison ----

/-- Adjacent strict ordering check matching our O(1)-stack-per-depth CBOR map validator. -/
def AdjacentSorted {α : Type} (lt : α → α → Prop) : List α → Prop
  | [] => True
  | [_] => True
  | a :: b :: rest => lt a b ∧ AdjacentSorted lt (b :: rest)

/-- All elements in a list are strictly greater than `x`. -/
def AllGt {α : Type} (lt : α → α → Prop) (x : α) : List α → Prop
  | [] => True
  | y :: ys => lt x y ∧ AllGt lt x ys

/-- Global pairwise distinctness (zero duplicate keys anywhere in the map). -/
def NoDupKeys {α : Type} : List α → Prop
  | [] => True
  | x :: xs => (∀ y, y ∈ xs → x ≠ y) ∧ NoDupKeys xs

theorem allGt_of_lt_and_sorted {α : Type} (lt : α → α → Prop)
    (htrans : ∀ u v w, lt u v → lt v w → lt u w)
    {x : α} : ∀ {xs : List α}, AdjacentSorted lt (x :: xs) → AllGt lt x xs
  | [], _ => trivial
  | y :: ys, ⟨hxy, hrest⟩ => by
    refine ⟨hxy, ?_⟩
    have hy_gt : AllGt lt y ys := allGt_of_lt_and_sorted lt htrans hrest
    clear hrest
    induction ys with
    | nil => trivial
    | cons z zs ih =>
      rcases hy_gt with ⟨hyz, hys⟩
      exact ⟨htrans x y z hxy hyz, ih hys⟩

theorem ne_of_allGt {α : Type} (lt : α → α → Prop)
    (hirrefl : ∀ u, ¬ lt u u)
    {x : α} : ∀ {xs : List α}, AllGt lt x xs → ∀ y, y ∈ xs → x ≠ y
  | [], _, _, hmem => by cases hmem
  | z :: zs, ⟨hxz, hrest⟩, y, hmem => by
    cases hmem with
    | head =>
      intro heq; subst heq; exact hirrefl x hxz
    | tail _ hmem' =>
      exact ne_of_allGt lt hirrefl hrest y hmem'

/-- Master theorem: adjacent strict ordering under ANY irreflexive transitive order
    guarantees globally zero duplicate keys. -/
theorem adjacentSorted_implies_noDupKeys {α : Type} (lt : α → α → Prop)
    (hirrefl : ∀ u, ¬ lt u u)
    (htrans : ∀ u v w, lt u v → lt v w → lt u w) :
    ∀ keys : List α, AdjacentSorted lt keys → NoDupKeys keys
  | [], _ => trivial
  | [_], _ => ⟨(fun _ h => by cases h), trivial⟩
  | x :: y :: rest, h => by
    have hgt : AllGt lt x (y :: rest) := allGt_of_lt_and_sorted lt htrans h
    exact ⟨ne_of_allGt lt hirrefl hgt, adjacentSorted_implies_noDupKeys lt hirrefl htrans (y :: rest) h.2⟩

/-- Corollary 1: RFC 8949 §4.2.1 adjacent key validation guarantees ZERO duplicate keys. -/
theorem rfc8949_adjacent_nodup (keys : List (List Nat)) (h : AdjacentSorted lexLt keys) :
    NoDupKeys keys :=
  adjacentSorted_implies_noDupKeys lexLt lexLt_irrefl (fun _ _ _ => lexLt_trans) keys h

/-- Corollary 2: CTAP2 §6 adjacent key validation guarantees ZERO duplicate keys. -/
theorem ctap2_adjacent_nodup (keys : List (List Nat)) (h : AdjacentSorted ctap2Lt keys) :
    NoDupKeys keys :=
  adjacentSorted_implies_noDupKeys ctap2Lt ctap2Lt_irrefl (fun _ _ _ => ctap2Lt_trans) keys h

end AuthProofs.CborKeyOrder
