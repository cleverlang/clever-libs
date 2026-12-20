/-
  PqProofs/SlhDsaAddress.lean

  FIPS 205 (SLH-DSA) hash addresses (ADRS, §4.2) and the SHA-2 compressed address
  ADRSc (§11.2), against the kernel encoder `slhAddressBytes` in src/slhdsa/hash.clvr.

  Contents:
    * typed address record, the seven address types and their typed constructors
    * 32-byte FIPS encoding (layer 4 || tree 12 || type 4 || 3 x 4-byte words), the
      kernel 32-byte layout (`storeBe32(4, 0)` + `storeBe64(8, tree)`), equal when
      tree < 2^64
    * 32-byte decode round-trip and injectivity on legal addresses
    * setTypeAndClear zeroes exactly the trailing 12 bytes; the setters only touch
      their own field
    * ADRSc = ADRS[3] || ADRS[8:16] || ADRS[19] || ADRS[20:32] equals the kernel
      22-byte compressed layout, with round-trip / injectivity when
      layer < 256, tree < 2^64, type < 256
    * funnel-shift word packing of ADRSc || X: big-endian SHA-256 message words of the
      byte stream equal ((w[i] << 16) mod 2^32) | (w[i + 1] >> 16) over the words of X
      (and the analogous 64-bit SHA-512 identity)
-/

namespace PqProofs.SlhDsaAddress

/-! ### Address types and record -/

/-- FIPS 205 Table 1 address types. -/
inductive AdrsType where
  | wotsHash | wotsPk | tree | forsTree | forsRoots | wotsPrf | forsPrf
  deriving DecidableEq, Repr

/-- Type codes (identical to `SLH_WOTS_HASH` ... `SLH_FORS_PRF` in hash.clvr). -/
def AdrsType.code : AdrsType → Nat
  | .wotsHash => 0 | .wotsPk => 1 | .tree => 2 | .forsTree => 3
  | .forsRoots => 4 | .wotsPrf => 5 | .forsPrf => 6

theorem AdrsType.code_lt (t : AdrsType) : t.code < 7 := by cases t <;> decide

theorem AdrsType.code_injective (t u : AdrsType) (h : t.code = u.code) : t = u := by
  cases t <;> cases u <;> first | rfl | (simp [AdrsType.code] at h)

/-- Address fields as in the kernel `SlhAddress` (word1 = key pair address,
    word2 = chain address / tree height, word3 = hash address / tree index). -/
structure Adrs where
  layer : Nat
  tree : Nat
  kind : Nat
  keyPair : Nat
  heightOrChain : Nat
  indexOrStep : Nat
  deriving DecidableEq, Repr

/-- Fields fit their FIPS 205 byte widths (tree in the kernel's 64-bit range). -/
def Adrs.Legal (a : Adrs) : Prop :=
  a.layer < 2 ^ 32 ∧ a.tree < 2 ^ 64 ∧ a.kind < 2 ^ 32 ∧
  a.keyPair < 2 ^ 32 ∧ a.heightOrChain < 2 ^ 32 ∧ a.indexOrStep < 2 ^ 32

/-- Fields fit the compressed ADRSc byte widths. -/
def Adrs.LegalC (a : Adrs) : Prop :=
  a.layer < 256 ∧ a.tree < 2 ^ 64 ∧ a.kind < 256 ∧
  a.keyPair < 2 ^ 32 ∧ a.heightOrChain < 2 ^ 32 ∧ a.indexOrStep < 2 ^ 32

/-! ### Setters (FIPS 205 §4.3) -/

def Adrs.setLayer (a : Adrs) (v : Nat) : Adrs := { a with layer := v }
def Adrs.setTree (a : Adrs) (v : Nat) : Adrs := { a with tree := v }
def Adrs.setKeyPair (a : Adrs) (v : Nat) : Adrs := { a with keyPair := v }
def Adrs.setChain (a : Adrs) (v : Nat) : Adrs := { a with heightOrChain := v }
def Adrs.setTreeHeight (a : Adrs) (v : Nat) : Adrs := { a with heightOrChain := v }
def Adrs.setHash (a : Adrs) (v : Nat) : Adrs := { a with indexOrStep := v }
def Adrs.setTreeIndex (a : Adrs) (v : Nat) : Adrs := { a with indexOrStep := v }

/-- setTypeAndClear(Y): type := Y and the three trailing words := 0. -/
def Adrs.setTypeAndClear (a : Adrs) (t : AdrsType) : Adrs :=
  { a with kind := t.code, keyPair := 0, heightOrChain := 0, indexOrStep := 0 }

/-! ### Typed constructors for the seven address types -/

def wotsHashAdrs (layer tree kp chain hash : Nat) : Adrs := ⟨layer, tree, 0, kp, chain, hash⟩
def wotsPkAdrs (layer tree kp : Nat) : Adrs := ⟨layer, tree, 1, kp, 0, 0⟩
def treeAdrs (layer tree height index : Nat) : Adrs := ⟨layer, tree, 2, 0, height, index⟩
def forsTreeAdrs (tree kp height index : Nat) : Adrs := ⟨0, tree, 3, kp, height, index⟩
def forsRootsAdrs (tree kp : Nat) : Adrs := ⟨0, tree, 4, kp, 0, 0⟩
def wotsPrfAdrs (layer tree kp chain : Nat) : Adrs := ⟨layer, tree, 5, kp, chain, 0⟩
def forsPrfAdrs (tree kp index : Nat) : Adrs := ⟨0, tree, 6, kp, 0, index⟩

/-- The typed constructors are exactly setTypeAndClear followed by the permitted setters. -/
theorem wotsPk_eq_setTypeAndClear (layer tree kp : Nat) (a : Adrs)
    (hl : a.layer = layer) (ht : a.tree = tree) :
    wotsPkAdrs layer tree kp = ((a.setTypeAndClear .wotsPk).setKeyPair kp) := by
  cases a; simp_all [wotsPkAdrs, Adrs.setTypeAndClear, Adrs.setKeyPair, AdrsType.code]

theorem treeAdrs_eq_setTypeAndClear (layer tree height index : Nat) (a : Adrs)
    (hl : a.layer = layer) (ht : a.tree = tree) :
    treeAdrs layer tree height index =
      (((a.setTypeAndClear .tree).setTreeHeight height).setTreeIndex index) := by
  cases a; simp_all [treeAdrs, Adrs.setTypeAndClear, Adrs.setTreeHeight, Adrs.setTreeIndex,
    AdrsType.code]

theorem forsRoots_eq_setTypeAndClear (tree kp : Nat) (a : Adrs)
    (hl : a.layer = 0) (ht : a.tree = tree) :
    forsRootsAdrs tree kp = ((a.setTypeAndClear .forsRoots).setKeyPair kp) := by
  cases a; simp_all [forsRootsAdrs, Adrs.setTypeAndClear, Adrs.setKeyPair, AdrsType.code]

theorem wotsPrf_eq_setTypeAndClear (layer tree kp chain : Nat) (a : Adrs)
    (hl : a.layer = layer) (ht : a.tree = tree) :
    wotsPrfAdrs layer tree kp chain =
      (((a.setTypeAndClear .wotsPrf).setKeyPair kp).setChain chain) := by
  cases a; simp_all [wotsPrfAdrs, Adrs.setTypeAndClear, Adrs.setKeyPair, Adrs.setChain,
    AdrsType.code]

theorem forsPrf_eq_setTypeAndClear (tree kp index : Nat) (a : Adrs)
    (hl : a.layer = 0) (ht : a.tree = tree) :
    forsPrfAdrs tree kp index =
      (((a.setTypeAndClear .forsPrf).setKeyPair kp).setTreeIndex index) := by
  cases a; simp_all [forsPrfAdrs, Adrs.setTypeAndClear, Adrs.setKeyPair, Adrs.setTreeIndex,
    AdrsType.code]

/-! ### Big-endian byte encodings -/

/-- toByte(w, 4). -/
def be4 (w : Nat) : List Nat := [w / 16777216 % 256, w / 65536 % 256, w / 256 % 256, w % 256]

/-- toByte(w, 8). -/
def be8 (w : Nat) : List Nat := be4 (w / 4294967296) ++ be4 w

/-- toByte(w, 12). -/
def be12 (w : Nat) : List Nat := be4 (w / 18446744073709551616) ++ be8 w

/-- FIPS 205 §4.2 32-byte ADRS. -/
def toBytes (a : Adrs) : List Nat :=
  be4 a.layer ++ be12 a.tree ++ be4 a.kind ++ be4 a.keyPair ++ be4 a.heightOrChain ++
    be4 a.indexOrStep

/-- Kernel `slhAddressBytes(out, a, compressed = false)`. -/
def codeBytes32 (a : Adrs) : List Nat :=
  be4 a.layer ++ be4 0 ++ be8 a.tree ++ be4 a.kind ++ be4 a.keyPair ++ be4 a.heightOrChain ++
    be4 a.indexOrStep

/-- Kernel `slhAddressBytes(out, a, compressed = true)` (first 22 bytes). -/
def codeBytes22 (a : Adrs) : List Nat :=
  [a.layer % 256] ++ be8 a.tree ++ [a.kind % 256] ++ be4 a.keyPair ++ be4 a.heightOrChain ++
    be4 a.indexOrStep

/-- FIPS 205 §11.2: ADRSc = ADRS[3] || ADRS[8:16] || ADRS[19] || ADRS[20:32]. -/
def compress (b : List Nat) : List Nat :=
  [b.getD 3 0] ++ (b.drop 8).take 8 ++ [b.getD 19 0] ++ b.drop 20

def beVal4 (b0 b1 b2 b3 : Nat) : Nat := ((b0 * 256 + b1) * 256 + b2) * 256 + b3

def beVal8 (b0 b1 b2 b3 b4 b5 b6 b7 : Nat) : Nat :=
  beVal4 b0 b1 b2 b3 * 4294967296 + beVal4 b4 b5 b6 b7

/-- Decoder of the 32-byte ADRS. -/
def decode32 : List Nat → Adrs
  | [l0, l1, l2, l3, t0, t1, t2, t3, t4, t5, t6, t7, t8, t9, t10, t11,
     k0, k1, k2, k3, p0, p1, p2, p3, c0, c1, c2, c3, i0, i1, i2, i3] =>
    ⟨beVal4 l0 l1 l2 l3,
     beVal4 t0 t1 t2 t3 * 18446744073709551616 + beVal8 t4 t5 t6 t7 t8 t9 t10 t11,
     beVal4 k0 k1 k2 k3, beVal4 p0 p1 p2 p3, beVal4 c0 c1 c2 c3, beVal4 i0 i1 i2 i3⟩
  | _ => ⟨0, 0, 0, 0, 0, 0⟩

/-- Decoder of the 22-byte ADRSc. -/
def decode22 : List Nat → Adrs
  | [l, t0, t1, t2, t3, t4, t5, t6, t7, k, p0, p1, p2, p3, c0, c1, c2, c3, i0, i1, i2, i3] =>
    ⟨l, beVal8 t0 t1 t2 t3 t4 t5 t6 t7, k, beVal4 p0 p1 p2 p3, beVal4 c0 c1 c2 c3,
     beVal4 i0 i1 i2 i3⟩
  | _ => ⟨0, 0, 0, 0, 0, 0⟩

theorem be4_val (w : Nat) :
    beVal4 (w / 16777216 % 256) (w / 65536 % 256) (w / 256 % 256) (w % 256) = w % 4294967296 := by
  unfold beVal4; omega

theorem be8_val (w : Nat) :
    beVal8 (w / 4294967296 / 16777216 % 256) (w / 4294967296 / 65536 % 256)
      (w / 4294967296 / 256 % 256) (w / 4294967296 % 256)
      (w / 16777216 % 256) (w / 65536 % 256) (w / 256 % 256) (w % 256) =
      w % 18446744073709551616 := by
  unfold beVal8; rw [be4_val, be4_val]; omega

/-! ### Lengths -/

theorem toBytes_length (a : Adrs) : (toBytes a).length = 32 := rfl
theorem compress_length (a : Adrs) : (compress (toBytes a)).length = 22 := rfl

theorem toBytes_lt_256 (a : Adrs) : ∀ x ∈ toBytes a, x < 256 := by
  intro x hx
  simp only [toBytes, be12, be8, be4, List.cons_append, List.nil_append,
    List.mem_cons, List.not_mem_nil, or_false] at hx
  rcases hx with h | h | h | h | h | h | h | h | h | h | h | h | h | h | h | h |
    h | h | h | h | h | h | h | h | h | h | h | h | h | h | h | h <;>
    (subst h; exact Nat.mod_lt _ (by decide))

/-! ### Kernel layout and round-trips -/

/-- The kernel's 4 zero bytes + 64-bit tree equals the FIPS 12-byte tree address
    whenever the tree index fits in 64 bits (all approved parameter sets). -/
theorem codeBytes32_eq_toBytes (a : Adrs) (ht : a.tree < 2 ^ 64) : codeBytes32 a = toBytes a := by
  have hz : a.tree / 18446744073709551616 = 0 := Nat.div_eq_of_lt ht
  simp only [codeBytes32, toBytes, be12, hz, List.append_assoc]

/-- 32-byte decode round-trip on every legal address. -/
theorem decode32_toBytes (a : Adrs) (ha : a.Legal) : decode32 (toBytes a) = a := by
  obtain ⟨l, t, k, p, c, i⟩ := a
  obtain ⟨hl, ht, hk, hp, hc, hi⟩ := ha
  simp only at hl ht hk hp hc hi
  simp only [Nat.reducePow] at hl ht hk hp hc hi
  simp only [toBytes, be12, be8, be4, List.cons_append, List.nil_append, decode32]
  simp only [be4_val, be8_val, Adrs.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega, by omega⟩

/-- **32-byte ADRS injectivity** on legal addresses. -/
theorem toBytes_injective (a b : Adrs) (ha : a.Legal) (hb : b.Legal)
    (h : toBytes a = toBytes b) : a = b := by
  rw [← decode32_toBytes a ha, ← decode32_toBytes b hb, h]

/-- Kernel 32-byte encoder injectivity on legal addresses. -/
theorem codeBytes32_injective (a b : Adrs) (ha : a.Legal) (hb : b.Legal)
    (h : codeBytes32 a = codeBytes32 b) : a = b := by
  rw [codeBytes32_eq_toBytes a ha.2.1, codeBytes32_eq_toBytes b hb.2.1] at h
  exact toBytes_injective a b ha hb h

/-! ### setTypeAndClear -/

/-- **setTypeAndClear zeroes the trailing 12 bytes** (key pair, chain/height, hash/index). -/
theorem setTypeAndClear_trailing_zero (a : Adrs) (t : AdrsType) :
    (toBytes (a.setTypeAndClear t)).drop 20 = List.replicate 12 0 := by
  simp [toBytes, Adrs.setTypeAndClear, be12, be8, be4]

/-- setTypeAndClear writes the type word and leaves layer and tree bytes untouched. -/
theorem setTypeAndClear_prefix (a : Adrs) (t : AdrsType) :
    (toBytes (a.setTypeAndClear t)).take 16 = (toBytes a).take 16 ∧
    ((toBytes (a.setTypeAndClear t)).drop 16).take 4 = be4 t.code := by
  constructor <;> rfl

/-- After setTypeAndClear, the decoded address has only the type changed and all three
    trailing words zero. -/
theorem decode_setTypeAndClear (a : Adrs) (t : AdrsType) (ha : a.Legal) :
    decode32 (toBytes (a.setTypeAndClear t)) =
      ⟨a.layer, a.tree, t.code, 0, 0, 0⟩ := by
  have hl : (a.setTypeAndClear t).Legal := by
    obtain ⟨h1, h2, _, _, _, _⟩ := ha
    have := t.code_lt
    refine ⟨h1, h2, ?_, ?_, ?_, ?_⟩ <;> simp [Adrs.setTypeAndClear] <;> omega
  rw [decode32_toBytes _ hl]; rfl

/-- Each setter changes only its own 4-byte word. -/
theorem setKeyPair_bytes (a : Adrs) (v : Nat) :
    (toBytes (a.setKeyPair v)).take 20 = (toBytes a).take 20 ∧
    (toBytes (a.setKeyPair v)).drop 24 = (toBytes a).drop 24 := by
  constructor <;> rfl

theorem setChain_bytes (a : Adrs) (v : Nat) :
    (toBytes (a.setChain v)).take 24 = (toBytes a).take 24 ∧
    (toBytes (a.setChain v)).drop 28 = (toBytes a).drop 28 := by
  constructor <;> rfl

theorem setHash_bytes (a : Adrs) (v : Nat) :
    (toBytes (a.setHash v)).take 28 = (toBytes a).take 28 := rfl

/-! ### Compressed ADRSc (SHA-2 parameter sets) -/

/-- **ADRSc projection.**  The FIPS 205 byte projection of the 32-byte ADRS is exactly
    the kernel's 22-byte compressed encoding (layer and type truncated to one byte,
    tree as its low 8 bytes). -/
theorem compress_toBytes (a : Adrs) : compress (toBytes a) = codeBytes22 a := rfl

/-- Under layer < 256, tree < 2^64, type < 256 the compressed encoding loses nothing. -/
theorem decode22_codeBytes22 (a : Adrs) (ha : a.LegalC) : decode22 (codeBytes22 a) = a := by
  obtain ⟨l, t, k, p, c, i⟩ := a
  obtain ⟨hl, ht, hk, hp, hc, hi⟩ := ha
  simp only at hl ht hk hp hc hi
  simp only [Nat.reducePow] at hl ht hk hp hc hi
  simp only [codeBytes22, be8, be4, List.cons_append, List.nil_append, decode22]
  simp only [be4_val, be8_val, Adrs.mk.injEq]
  refine ⟨by omega, by omega, by omega, by omega, by omega, by omega⟩

/-- The FIPS ADRSc of a legal compressed address decodes back to that address. -/
theorem decode22_compress (a : Adrs) (ha : a.LegalC) : decode22 (compress (toBytes a)) = a := by
  rw [compress_toBytes, decode22_codeBytes22 a ha]

/-- **ADRSc injectivity** on addresses with layer < 256, tree < 2^64, type < 256. -/
theorem compress_injective (a b : Adrs) (ha : a.LegalC) (hb : b.LegalC)
    (h : compress (toBytes a) = compress (toBytes b)) : a = b := by
  rw [← decode22_compress a ha, ← decode22_compress b hb, h]

/-- The kernel 22-byte encoding agrees with the FIPS projection of the kernel 32-byte
    encoding on every address the implementation can produce. -/
theorem compress_codeBytes32 (a : Adrs) (ht : a.tree < 2 ^ 64) :
    compress (codeBytes32 a) = codeBytes22 a := by
  rw [codeBytes32_eq_toBytes a ht, compress_toBytes]

/-! ### Funnel-shift word packing of ADRSc || X -/

/-- Byte stream ADRSc (22 bytes, c) followed by payload X. -/
def cat22 (c X : Nat → Nat) (i : Nat) : Nat := if i < 22 then c i else X (i - 22)

/-- Big-endian 32-bit word j of a byte stream (SHA-256 message schedule load). -/
def load32 (f : Nat → Nat) (j : Nat) : Nat :=
  f (4 * j) * 16777216 + f (4 * j + 1) * 65536 + f (4 * j + 2) * 256 + f (4 * j + 3)

/-- Big-endian 64-bit word j of a byte stream (SHA-512 message schedule load). -/
def load64 (f : Nat → Nat) (j : Nat) : Nat :=
  load32 f (2 * j) * 4294967296 + load32 f (2 * j + 1)

theorem load32_lt (f : Nat → Nat) (hf : ∀ i, f i < 256) (j : Nat) : load32 f j < 2 ^ 32 := by
  unfold load32
  have := hf (4 * j); have := hf (4 * j + 1); have := hf (4 * j + 2); have := hf (4 * j + 3)
  simp only [Nat.reducePow]; omega

/-- Disjoint OR of a 16-bit-shifted high half and a 16-bit low half is addition. -/
theorem or_split16 (hi lo : Nat) (hlo : lo < 2 ^ 16) : (hi <<< 16) ||| lo = hi * 65536 + lo := by
  rw [← Nat.shiftLeft_add_eq_or_of_lt hlo, Nat.shiftLeft_eq]

/-- **2-byte funnel shift (SHA-256).**  For every message word j >= 6 of the second block
    ADRSc || X, the big-endian word equals ((w[j-6] << 16) mod 2^32) | (w[j-5] >> 16)
    where w are the big-endian words of X: X starts 2 bytes into word 5. -/
theorem funnel32 (c X : Nat → Nat) (hX : ∀ i, X i < 256) (j : Nat) :
    load32 (cat22 c X) (j + 6) = ((load32 X j <<< 16) % 2 ^ 32) ||| (load32 X (j + 1) >>> 16) := by
  have hb : ∀ t, t < 4 → cat22 c X (4 * (j + 6) + t) = X (4 * j + 2 + t) := by
    intro t ht
    have hn : ¬ (4 * (j + 6) + t < 22) := by omega
    simp only [cat22, hn, ↓reduceIte]
    congr 1; omega
  have e0 := hb 0 (by decide); have e1 := hb 1 (by decide)
  have e2 := hb 2 (by decide); have e3 := hb 3 (by decide)
  simp only [Nat.add_zero] at e0
  have lhs : load32 (cat22 c X) (j + 6) =
      X (4 * j + 2) * 16777216 + X (4 * j + 3) * 65536 + X (4 * j + 4) * 256 + X (4 * j + 5) := by
    unfold load32
    rw [e0, e1, e2, e3]
  have h0 := hX (4 * j); have h1 := hX (4 * j + 1); have h2 := hX (4 * j + 2)
  have h3 := hX (4 * j + 3); have h4 := hX (4 * j + 4); have h5 := hX (4 * j + 5)
  have h6 := hX (4 * j + 6); have h7 := hX (4 * j + 7)
  have hlo : load32 X (j + 1) >>> 16 = X (4 * j + 4) * 256 + X (4 * j + 5) := by
    unfold load32
    rw [Nat.shiftRight_eq_div_pow]
    rw [show 4 * (j + 1) = 4 * j + 4 by omega, show 4 * j + 4 + 1 = 4 * j + 5 by omega,
      show 4 * j + 4 + 2 = 4 * j + 6 by omega, show 4 * j + 4 + 3 = 4 * j + 7 by omega]
    simp only [Nat.reducePow]; omega
  have hhi : (load32 X j <<< 16) % 2 ^ 32 = (X (4 * j + 2) * 256 + X (4 * j + 3)) <<< 16 := by
    unfold load32
    simp only [Nat.shiftLeft_eq, Nat.reducePow]; omega
  rw [lhs, hlo, hhi, or_split16 _ _ (by simp only [Nat.reducePow]; omega)]
  omega

/-- The boundary word 5 holds ADRSc bytes 20, 21 followed by the first two bytes of X. -/
theorem funnel32_boundary (c X : Nat → Nat) (hc : ∀ i, c i < 256) (hX : ∀ i, X i < 256) :
    load32 (cat22 c X) 5 = ((load32 c 5 >>> 16) <<< 16) ||| (load32 X 0 >>> 16) := by
  have h20 := hc 20; have h21 := hc 21; have h22 := hc 22; have h23 := hc 23
  have x0 := hX 0; have x1 := hX 1; have x2 := hX 2; have x3 := hX 3
  have hlo : load32 X 0 >>> 16 = X 0 * 256 + X 1 := by
    show (X 0 * 16777216 + X 1 * 65536 + X 2 * 256 + X 3) >>> 16 = _
    rw [Nat.shiftRight_eq_div_pow]; simp only [Nat.reducePow]; omega
  have hhi : load32 c 5 >>> 16 = c 20 * 256 + c 21 := by
    show (c 20 * 16777216 + c 21 * 65536 + c 22 * 256 + c 23) >>> 16 = _
    rw [Nat.shiftRight_eq_div_pow]; simp only [Nat.reducePow]; omega
  rw [hlo, hhi, or_split16 _ _ (by simp only [Nat.reducePow]; omega)]
  have k20 : cat22 c X 20 = c 20 := rfl
  have k21 : cat22 c X 21 = c 21 := rfl
  have k22 : cat22 c X 22 = X 0 := rfl
  have k23 : cat22 c X 23 = X 1 := rfl
  show cat22 c X 20 * 16777216 + cat22 c X 21 * 65536 + cat22 c X 22 * 256 + cat22 c X 23 = _
  rw [k20, k21, k22, k23]
  omega

/-- The first five words of the block are pure ADRSc. -/
theorem funnel32_prefix (c X : Nat → Nat) (j : Nat) (hj : j < 5) :
    load32 (cat22 c X) j = load32 c j := by
  have h0 : 4 * j < 22 := by omega
  have h1 : 4 * j + 1 < 22 := by omega
  have h2 : 4 * j + 2 < 22 := by omega
  have h3 : 4 * j + 3 < 22 := by omega
  simp only [load32, cat22, h0, h1, h2, h3, ↓reduceIte]

/-- Disjoint OR of a 48-bit-shifted high part and a 48-bit low part is addition. -/
theorem or_split48 (hi lo : Nat) (hlo : lo < 2 ^ 48) :
    (hi <<< 48) ||| lo = hi * 281474976710656 + lo := by
  rw [← Nat.shiftLeft_add_eq_or_of_lt hlo, Nat.shiftLeft_eq]

/-- **2-byte funnel shift (SHA-512).**  ADRSc is 22 = 2 * 8 + 6 bytes, so X starts 6 bytes
    into 64-bit word 2; every word j >= 3 equals ((w[j-3] << 16) mod 2^64) | (w[j-2] >> 48)
    over the big-endian 64-bit words w of X. -/
theorem funnel64 (c X : Nat → Nat) (hX : ∀ i, X i < 256) (j : Nat) :
    load64 (cat22 c X) (j + 3) =
      ((load64 X j <<< 16) % 2 ^ 64) ||| (load64 X (j + 1) >>> 48) := by
  have hw : ∀ i, load32 X i < 2 ^ 32 := load32_lt X hX
  have e0 : load32 (cat22 c X) (2 * (j + 3)) =
      ((load32 X (2 * j) <<< 16) % 2 ^ 32) ||| (load32 X (2 * j + 1) >>> 16) := by
    rw [show 2 * (j + 3) = 2 * j + 6 by omega]; exact funnel32 c X hX (2 * j)
  have e1 : load32 (cat22 c X) (2 * (j + 3) + 1) =
      ((load32 X (2 * j + 1) <<< 16) % 2 ^ 32) ||| (load32 X (2 * j + 2) >>> 16) := by
    rw [show 2 * (j + 3) + 1 = (2 * j + 1) + 6 by omega]
    rw [funnel32 c X hX (2 * j + 1)]
  have hsplit : ∀ a b, a < 2 ^ 32 → b < 2 ^ 32 →
      ((a <<< 16) % 2 ^ 32) ||| (b >>> 16) = (a % 65536) * 65536 + b / 65536 := by
    intro a b ha hb
    have h1 : (a <<< 16) % 2 ^ 32 = (a % 65536) <<< 16 := by
      simp only [Nat.shiftLeft_eq, Nat.reducePow]; omega
    have h2 : b >>> 16 < 2 ^ 16 := by
      rw [Nat.shiftRight_eq_div_pow]; simp only [Nat.reducePow] at hb ⊢; omega
    rw [h1, or_split16 _ _ h2, Nat.shiftRight_eq_div_pow]
  unfold load64
  rw [e0, e1, hsplit _ _ (hw _) (hw _), hsplit _ _ (hw _) (hw _)]
  rw [show 2 * (j + 1) = 2 * j + 2 by omega]
  have b0 := hw (2 * j); have b1 := hw (2 * j + 1); have b2 := hw (2 * j + 2)
  have b3 := hw (2 * j + 2 + 1)
  simp only [Nat.reducePow] at b0 b1 b2 b3
  have hR : ((load32 X (2 * j) * 4294967296 + load32 X (2 * j + 1)) <<< 16) % 2 ^ 64 =
      ((load32 X (2 * j) * 4294967296 + load32 X (2 * j + 1)) % 2 ^ 48) <<< 16 := by
    simp only [Nat.shiftLeft_eq, Nat.reducePow]; omega
  have hL : (load32 X (2 * j + 2) * 4294967296 + load32 X (2 * j + 2 + 1)) >>> 48 < 2 ^ 16 := by
    rw [Nat.shiftRight_eq_div_pow]; simp only [Nat.reducePow]; omega
  rw [hR, or_split16 _ _ hL, Nat.shiftRight_eq_div_pow]
  simp only [Nat.reducePow]
  omega

end PqProofs.SlhDsaAddress
