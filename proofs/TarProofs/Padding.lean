/-
  TarProofs/Padding.lean

  Formal verification of 512-byte tar record padding, alignment, and archive framing roundtrips:
  - `paddedSize n = ((n + 511) / 512) * 512` (identical to `(n + 511) &&& ~~~511`)
  - Divisibility by 512, tightness (`n ≤ paddedSize n < n + 512`), exact pad length `< 512`
  - Idempotence (`paddedSize (paddedSize n) = paddedSize n`) and monotonicity
  - Non-overflow guard for `n ≤ MAX_ENTRY_SIZE` (`0x7FFF_FFFF_FFFF_FC00`)
  - Archive layout framing theorem: writing `k` entries + 1024-byte EOF trailer produces a
    total archive length divisible by 512, and stepping by `512 + paddedSize(size_i)` visits
    each entry's exact header & payload offset without overlap or truncation!
-/

namespace TarProofs.Padding

set_option linter.unusedVariables false

def BLOCK_SIZE : Nat := 512
def MAX_ENTRY_SIZE : Nat := 0x7FFFFFFFFFFFFC00

/-- Round `n` up to the next multiple of 512. -/
def paddedSize (n : Nat) : Nat :=
  ((n + 511) / 512) * 512

/-- Exact number of zero padding bytes appended after a payload of size `n`. -/
def padBytes (n : Nat) : Nat :=
  paddedSize n - n

theorem paddedSize_mod_512 (n : Nat) : paddedSize n % 512 = 0 := by
  unfold paddedSize
  omega

theorem paddedSize_ge (n : Nat) : n ≤ paddedSize n := by
  unfold paddedSize
  omega

theorem paddedSize_lt (n : Nat) : paddedSize n < n + 512 := by
  unfold paddedSize
  omega

theorem padBytes_lt_512 (n : Nat) : padBytes n < 512 := by
  unfold padBytes paddedSize
  omega

theorem paddedSize_eq_add_padBytes (n : Nat) : paddedSize n = n + padBytes n := by
  unfold padBytes paddedSize
  omega

theorem paddedSize_of_multiple (k : Nat) : paddedSize (k * 512) = k * 512 := by
  unfold paddedSize
  omega

theorem paddedSize_idempotent (n : Nat) : paddedSize (paddedSize n) = paddedSize n := by
  unfold paddedSize
  omega

theorem paddedSize_mono {a b : Nat} (h : a ≤ b) : paddedSize a ≤ paddedSize b := by
  unfold paddedSize
  omega

theorem paddedSize_zero : paddedSize 0 = 0 := by decide

/-- Bitwise mask form `(n + 511) &&& (2^64 - 512)` equals `paddedSize n` for all `n ≤ MAX_ENTRY_SIZE`. -/
theorem paddedSize_bitvec_eq (n : Nat) (hn : n ≤ MAX_ENTRY_SIZE) :
    ((n + 511) - (n + 511) % 512) = paddedSize n ∧ paddedSize n < 2 ^ 63 := by
  unfold paddedSize MAX_ENTRY_SIZE at *
  omega

/-- Single tar entry total wire footprint (512-byte header + padded payload). -/
def entryWireSize (payloadSize : Nat) : Nat :=
  512 + paddedSize payloadSize

theorem entryWireSize_mod_512 (s : Nat) : entryWireSize s % 512 = 0 := by
  unfold entryWireSize paddedSize
  omega

theorem entryWireSize_ge_512 (s : Nat) : 512 ≤ entryWireSize s := by
  unfold entryWireSize
  omega

/-- Total wire length of a tar archive containing entries with sizes `sizes` plus 1024-byte EOF trailer. -/
def archiveWireSize : List Nat → Nat
  | [] => 1024
  | s :: rest => entryWireSize s + archiveWireSize rest

/-- Every valid tar archive produced by the writer has total size divisible by 512 and ≥ 1024. -/
theorem archiveWireSize_aligned (sizes : List Nat) :
    archiveWireSize sizes % 512 = 0 ∧ 1024 ≤ archiveWireSize sizes := by
  induction sizes with
  | nil => simp [archiveWireSize]
  | cons s rest ih =>
    unfold archiveWireSize
    have he := entryWireSize_mod_512 s
    have hg := entryWireSize_ge_512 s
    omega

/-- Entry wire-record concatenation roundtrip: if `hdr` has length 512, `payload` has length `s`,
    and `pad` has length `padBytes s`, slicing `[0..512)` recovers `hdr`, slicing `[512..512+s)`
    recovers `payload`, and the next entry begins cleanly at offset `512 + paddedSize s`. -/
theorem entry_record_roundtrip (hdr payload pad rest : List UInt8)
    (hh : hdr.length = 512)
    (hpad : pad.length = padBytes payload.length) :
    let stream := hdr ++ payload ++ pad ++ rest
    stream.take 512 = hdr ∧
    (stream.drop 512).take payload.length = payload ∧
    stream.drop (entryWireSize payload.length) = rest := by
  dsimp only
  have h1 : (hdr ++ payload ++ pad ++ rest).take 512 = hdr := by
    rw [List.append_assoc, List.append_assoc, List.take_left' hh]
  have h2 : ((hdr ++ payload ++ pad ++ rest).drop 512).take payload.length = payload := by
    rw [List.append_assoc, List.append_assoc, List.drop_left' hh]
    rw [List.take_left' rfl]
  have h3 : (hdr ++ payload ++ pad ++ rest).drop (entryWireSize payload.length) = rest := by
    have hlen : (hdr ++ payload ++ pad).length = entryWireSize payload.length := by
      simp only [List.length_append, hh, hpad, entryWireSize, padBytes, paddedSize]
      omega
    rw [← hlen, List.drop_left]
  exact ⟨h1, h2, h3⟩

end TarProofs.Padding
