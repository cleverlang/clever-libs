/-
  AuthProofs/Audit.lean

  Exhaustive kernel-level axiom audit for all theorems across:
    - AuthProofs.CborMinimal
    - AuthProofs.CborKeyOrder
    - AuthProofs.Base64Url
    - AuthProofs.AuthSafety

  Fails compilation if ANY theorem in ANY module uses sorryAx, Lean.ofReduceBool,
  Lean.trustCompiler, or any custom axiom outside {propext, Classical.choice, Quot.sound}.
-/
import Lean
import AuthProofs.CborMinimal
import AuthProofs.CborKeyOrder
import AuthProofs.Base64Url
import AuthProofs.AuthSafety

open Lean

private def allowedAxioms : List Name :=
  [``propext, ``Classical.choice, ``Quot.sound]

#eval show MetaM Unit from do
  let env ← getEnv
  let prefixes := [
    `AuthProofs.CborMinimal,
    `AuthProofs.CborKeyOrder,
    `AuthProofs.Base64Url,
    `AuthProofs.AuthSafety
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

#print axioms AuthProofs.CborMinimal.decodeHead_encodeHead
#print axioms AuthProofs.CborMinimal.encodeHead_decodeHead
#print axioms AuthProofs.CborMinimal.decodeHead_injective
#print axioms AuthProofs.CborKeyOrder.rfc8949_adjacent_nodup
#print axioms AuthProofs.CborKeyOrder.ctap2_adjacent_nodup
#print axioms AuthProofs.CborKeyOrder.ctap2_vs_rfc8949_separation
#print axioms AuthProofs.Base64Url.decChar_encChar
#print axioms AuthProofs.Base64Url.encChar_decChar
#print axioms AuthProofs.Base64Url.dec1Strict_enc1
#print axioms AuthProofs.Base64Url.dec2Strict_enc2
#print axioms AuthProofs.Base64Url.decodedLen_encodedLen
#print axioms AuthProofs.AuthSafety.jwt_alg_none_never_allowed
#print axioms AuthProofs.AuthSafety.jwt_no_hmac_asymmetric_confusion
#print axioms AuthProofs.AuthSafety.cose_no_key_confusion
#print axioms AuthProofs.AuthSafety.webauthn_bs_implies_be
#print axioms AuthProofs.AuthSafety.signCount_nonzero_strict_monotone
