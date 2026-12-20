/-
  TarProofs/Audit.lean

  Exhaustive kernel-level axiom audit across all 5 proof modules:
    - TarProofs.Checksum
    - TarProofs.Numbers
    - TarProofs.PaxFraming
    - TarProofs.PathConfinement
    - TarProofs.Padding

  Fails compilation if ANY theorem uses sorryAx, Lean.ofReduceBool, Lean.trustCompiler,
  or any custom axiom outside {propext, Classical.choice, Quot.sound}.
-/
import Lean
import TarProofs.Checksum
import TarProofs.Numbers
import TarProofs.PaxFraming
import TarProofs.PathConfinement
import TarProofs.Padding

open Lean

private def allowedAxioms : List Name :=
  [``propext, ``Classical.choice, ``Quot.sound]

#eval show MetaM Unit from do
  let env ← getEnv
  let prefixes := [
    `TarProofs.Checksum,
    `TarProofs.Numbers,
    `TarProofs.PaxFraming,
    `TarProofs.PathConfinement,
    `TarProofs.Padding
  ]
  let mut total := 0
  for pfx in prefixes do
    let mut modCount := 0
    for (name, cinfo) in env.constants.map₁.toList do
      if pfx.isPrefixOf name && !name.isInternalDetail then
        match cinfo with
        | .thmInfo _ =>
          modCount := modCount + 1
          total := total + 1
          let axs ← Lean.collectAxioms name
          for ax in axs do
            if !allowedAxioms.contains ax then
              throwError s!"FORBIDDEN AXIOM {ax} used by theorem {name}"
        | .axiomInfo _ =>
          throwError s!"FORBIDDEN USER AXIOM declared: {name}"
        | _ => pure ()
    IO.println s!"[AUDIT PASS] {pfx}: {modCount} theorems, 0 forbidden axioms"
  IO.println s!"[AUDIT PASS] TOTAL: {total} theorems verified clean (standard axioms only)"

#print axioms TarProofs.Checksum.signed_eq_unsigned_sub_256_highBits
#print axioms TarProofs.Checksum.signed_unsigned_mod_256
#print axioms TarProofs.Checksum.unsignedChecksum_le_128776
#print axioms TarProofs.Checksum.signedChecksum_bounds
#print axioms TarProofs.Numbers.parseOctal_encodeOctal
#print axioms TarProofs.Numbers.parseOctal_lt_pow
#print axioms TarProofs.Numbers.swar_octal_byte_exact
#print axioms TarProofs.Numbers.parseBase256Pos_bound
#print axioms TarProofs.PaxFraming.paxRecordTotalLen_fixed_point
#print axioms TarProofs.PaxFraming.encodePaxRecord_length
#print axioms TarProofs.PathConfinement.confined_no_nul
#print axioms TarProofs.PathConfinement.confined_no_dotdot
#print axioms TarProofs.PathConfinement.simd_fast_path_sound
#print axioms TarProofs.PathConfinement.symlink_confinement_sound
#print axioms TarProofs.Padding.paddedSize_bitvec_eq
#print axioms TarProofs.Padding.archiveWireSize_aligned
#print axioms TarProofs.Padding.entry_record_roundtrip
