/-
  PqProofs/Audit.lean

  Kernel-level axiom audit of every PqProofs module.

  Enumeration is by MODULE, not by name prefix: every constant whose defining module is
  an audited module is checked, including `private` declarations (whose names live under
  `_private.<module>...` and are invisible to a namespace-prefix scan) and all
  compiler-generated auxiliaries (equation lemmas, `match_` helpers, `_proof_` terms).

  The build fails if
    * any audited theorem, definition or opaque constant depends on an axiom outside
      {propext, Classical.choice, Quot.sound} (this rejects `sorryAx`,
      `Lean.ofReduceBool`, `Lean.trustCompiler`, compiler-evaluation axioms and any
      custom axiom), or any audited module declares an axiom;
    * a module's count of hand-written theorems (theorems with a source declaration
      range, i.e. written in the file, private ones included) drops below its pin.

  Reported per module: audited constants (everything checked), hand-written theorems
  (and how many are private).  For the ML-KEM / ML-DSA modules the legacy
  namespace-prefix count is also reported and pinned, unchanged.
-/
import Lean
import PqProofs.MlKemArith
import PqProofs.MlDsaArith
import PqProofs.MlDsaRounding
import PqProofs.BitPacking
import PqProofs.SlhDsaParams
import PqProofs.SlhDsaAddress
import PqProofs.SlhDsaEncoding
import PqProofs.SlhDsaWots
import PqProofs.SlhDsaTrees
import PqProofs.SlhDsaFors
import PqProofs.SlhDsaSign

open Lean

namespace PqProofs.Audit

def allowedAxioms : List Name :=
  [``propext, ``Classical.choice, ``Quot.sound]

/-- Audited modules with (minimum hand-written theorems, minimum legacy prefix count;
    0 = no legacy pin). -/
def auditedModules : List (Name × Nat × Nat) := [
  (`PqProofs.MlKemArith, 80, 78),
  (`PqProofs.MlDsaArith, 49, 48),
  (`PqProofs.MlDsaRounding, 24, 23),
  (`PqProofs.BitPacking, 54, 54),
  (`PqProofs.SlhDsaParams, 67, 0),
  (`PqProofs.SlhDsaAddress, 34, 0),
  (`PqProofs.SlhDsaEncoding, 44, 0),
  (`PqProofs.SlhDsaWots, 60, 0),
  (`PqProofs.SlhDsaTrees, 87, 0),
  (`PqProofs.SlhDsaFors, 18, 0),
  (`PqProofs.SlhDsaSign, 25, 0)
]

structure ModuleReport where
  constants : Nat := 0
  theorems : Nat := 0
  handWritten : Nat := 0
  privateHandWritten : Nat := 0
  legacyPrefix : Nat := 0

/-- Check every constant defined in module `mod`; throw on a forbidden axiom. -/
def auditModule (mod : Name) : MetaM ModuleReport := do
  let env ← getEnv
  let some idx := env.getModuleIdx? mod
    | throwError s!"AUDIT FAILURE: module {mod} is not imported"
  let mut r : ModuleReport := {}
  for (name, cinfo) in env.constants.map₁.toList do
    if env.getModuleIdxFor? name != some idx then continue
    r := { r with constants := r.constants + 1 }
    match cinfo with
    | .axiomInfo _ => throwError s!"FORBIDDEN USER AXIOM declared: {name}"
    | .thmInfo _ | .defnInfo _ | .opaqueInfo _ =>
      for ax in ← collectAxioms name do
        if !allowedAxioms.contains ax then
          throwError s!"FORBIDDEN AXIOM {ax} used by {name}"
    | _ => pure ()
    if let .thmInfo _ := cinfo then
      r := { r with theorems := r.theorems + 1 }
      if (← findDeclarationRanges? name).isSome then
        r := { r with handWritten := r.handWritten + 1 }
        if isPrivateName name then
          r := { r with privateHandWritten := r.privateHandWritten + 1 }
      if mod.isPrefixOf name && !name.isInternalDetail then
        r := { r with legacyPrefix := r.legacyPrefix + 1 }
  return r

/-- Audit a list of modules against their pins, printing one line per module. -/
def runAudit (mods : List (Name × Nat × Nat)) : MetaM Unit := do
  let mut constants := 0
  let mut handWritten := 0
  let mut privates := 0
  for (mod, minHand, minLegacy) in mods do
    let r ← auditModule mod
    if r.handWritten < minHand then
      throwError s!"AUDIT FAILURE: {mod} has {r.handWritten} hand-written theorems, pinned {minHand}"
    if r.legacyPrefix < minLegacy then
      throwError s!"AUDIT FAILURE: {mod} legacy prefix count {r.legacyPrefix} < pinned {minLegacy}"
    let legacy := if minLegacy == 0 then "" else s!", legacy prefix count {r.legacyPrefix}"
    IO.println s!"[AUDIT PASS] {mod}: {r.constants} constants audited, {r.handWritten} hand-written theorems ({r.privateHandWritten} private){legacy}, 0 forbidden axioms"
    constants := constants + r.constants
    handWritten := handWritten + r.handWritten
    privates := privates + r.privateHandWritten
  IO.println s!"[AUDIT PASS] TOTAL: {constants} audited declarations, {handWritten} hand-written theorems ({privates} private), standard axioms only"

end PqProofs.Audit

#eval PqProofs.Audit.runAudit PqProofs.Audit.auditedModules

-- Explicit #print axioms checks on headline theorems from each module
#print axioms PqProofs.MlKemArith.montReduceUnsigned_congr
#print axioms PqProofs.MlKemArith.montReduceSigned_bound
#print axioms PqProofs.MlKemArith.barrettReduceSigned_bound_i16
#print axioms PqProofs.MlKemArith.shoupMulUnsigned_bound
#print axioms PqProofs.MlKemArith.compress_decompress
#print axioms PqProofs.MlKemArith.decompress_compress_error
#print axioms PqProofs.MlKemArith.sampleNtt_buffer_index_safe
#print axioms PqProofs.MlKemArith.intt_ntt_roundtrip

#print axioms PqProofs.MlDsaArith.montgomeryReduce_bound
#print axioms PqProofs.MlDsaArith.reduce32_bound_sharp
#print axioms PqProofs.MlDsaArith.barrett32_bound_2pow22
#print axioms PqProofs.MlDsaArith.caddq_bounds
#print axioms PqProofs.MlDsaArith.intt_ntt_roundtrip
#print axioms PqProofs.MlDsaArith.sampleInBall_sound

#print axioms PqProofs.MlDsaRounding.power2Round_spec
#print axioms PqProofs.MlDsaRounding.decompose_spec_44
#print axioms PqProofs.MlDsaRounding.decompose_spec_65_87
#print axioms PqProofs.MlDsaRounding.useHint_makeHint_44
#print axioms PqProofs.MlDsaRounding.useHint_makeHint_65_87
#print axioms PqProofs.MlDsaRounding.makeHint_false_of_small_44
#print axioms PqProofs.MlDsaRounding.makeHint_false_of_small_65_87

#print axioms PqProofs.BitPacking.byteDecode_byteEncode
#print axioms PqProofs.BitPacking.byteEncode_byteDecode
#print axioms PqProofs.BitPacking.unpack11_pack11
#print axioms PqProofs.BitPacking.unpack13_pack13
#print axioms PqProofs.BitPacking.unpackT0_packT0
#print axioms PqProofs.BitPacking.unpackGamma1_17_packGamma1_17
#print axioms PqProofs.BitPacking.unpackGamma1_19_packGamma1_19

#print axioms PqProofs.SlhDsaParams.paramSet_d_mul_hp
#print axioms PqProofs.SlhDsaParams.paramSet_len2
#print axioms PqProofs.SlhDsaParams.paramSet_sig
#print axioms PqProofs.SlhDsaParams.paramSet_digest_split
#print axioms PqProofs.SlhDsaParams.fors_leaves_lt_2pow20
#print axioms PqProofs.SlhDsaParams.treeMask_exact
#print axioms PqProofs.SlhDsaParams.sha256_F_single_block
#print axioms PqProofs.SlhDsaParams.sha512_H_single_block

#print axioms PqProofs.SlhDsaAddress.decode32_toBytes
#print axioms PqProofs.SlhDsaAddress.toBytes_injective
#print axioms PqProofs.SlhDsaAddress.codeBytes32_eq_toBytes
#print axioms PqProofs.SlhDsaAddress.setTypeAndClear_trailing_zero
#print axioms PqProofs.SlhDsaAddress.compress_toBytes
#print axioms PqProofs.SlhDsaAddress.compress_injective
#print axioms PqProofs.SlhDsaAddress.funnel32
#print axioms PqProofs.SlhDsaAddress.funnel32_boundary
#print axioms PqProofs.SlhDsaAddress.funnel64

#print axioms PqProofs.SlhDsaEncoding.base2b_spec
#print axioms PqProofs.SlhDsaEncoding.base2b_lt
#print axioms PqProofs.SlhDsaEncoding.slhForsIndex_eq_window
#print axioms PqProofs.SlhDsaEncoding.slhForsIndex_eq_base2b
#print axioms PqProofs.SlhDsaEncoding.wotsCsum_lt_4096
#print axioms PqProofs.SlhDsaEncoding.csum_digits
#print axioms PqProofs.SlhDsaEncoding.codeDigit_eq_wotsDigits
#print axioms PqProofs.SlhDsaEncoding.index_extract

#print axioms PqProofs.SlhDsaWots.chain_compose
#print axioms PqProofs.SlhDsaWots.masked_capture
#print axioms PqProofs.SlhDsaWots.wots_sign_verify
#print axioms PqProofs.SlhDsaWots.wots_sign_verify_digits
#print axioms PqProofs.SlhDsaWots.slhJobWotsSign_eq_alg7
#print axioms PqProofs.SlhDsaWots.jobLinkRoot_eq_pkFromSig
#print axioms PqProofs.SlhDsaWots.leavesPk_eq_pkGen
#print axioms PqProofs.SlhDsaWots.leavesRow_eq_sign
#print axioms PqProofs.SlhDsaWots.quad_capture_lane
#print axioms PqProofs.SlhDsaWots.run_correct
#print axioms PqProofs.SlhDsaWots.wotsFromSig_correct
#print axioms PqProofs.SlhDsaWots.slhWotsFromSig_eq_alg8

#print axioms PqProofs.SlhDsaTrees.rootFromAuth_authPath
#print axioms PqProofs.SlhDsaTrees.xmss_rootFromAuth_complete
#print axioms PqProofs.SlhDsaTrees.fors_rootFromAuth_complete
#print axioms PqProofs.SlhDsaTrees.treehash_spec
#print axioms PqProofs.SlhDsaTrees.treehash_frame
#print axioms PqProofs.SlhDsaTrees.tileAt_spec
#print axioms PqProofs.SlhDsaTrees.tileCapture_spec
#print axioms PqProofs.SlhDsaTrees.tiledRun_spec
#print axioms PqProofs.SlhDsaTrees.slhTreeHash_spec
#print axioms PqProofs.SlhDsaTrees.heapTable_spec
#print axioms PqProofs.SlhDsaTrees.cachedAuth_spec
#print axioms PqProofs.SlhDsaTrees.reduceParts_spec
#print axioms PqProofs.SlhDsaTrees.join_spec
#print axioms PqProofs.SlhDsaTrees.threadParts_auth
#print axioms PqProofs.SlhDsaTrees.kernel_guards
#print axioms PqProofs.SlhDsaTrees.xmss_tiled_sign_verify
#print axioms PqProofs.SlhDsaTrees.fors_tiled_sign_verify
#print axioms PqProofs.SlhDsaTrees.xmss_parts_live
#print axioms PqProofs.SlhDsaTrees.fors_parts_live
#print axioms PqProofs.SlhDsaTrees.fors_small_live
#print axioms PqProofs.SlhDsaTrees.fors_small_threaded
#print axioms PqProofs.SlhDsaTrees.ht_sign_verify
#print axioms PqProofs.SlhDsaTrees.htSignCached_wire
#print axioms PqProofs.SlhDsaTrees.tableCache_valid
#print axioms PqProofs.SlhDsaTrees.htSignTable_wire_verify
#print axioms PqProofs.SlhDsaTrees.keygen_root
#print axioms PqProofs.SlhDsaTrees.slh_ht_sign_verify
#print axioms PqProofs.SlhDsaTrees.slh_keygen_root
#print axioms PqProofs.SlhDsaTrees.slh_htSignTable_wire_verify
#print axioms PqProofs.SlhDsaTrees.nodeDiff_eq_zero
#print axioms PqProofs.SlhDsaTrees.jobDiff_eq_zero
#print axioms PqProofs.SlhDsaTrees.part_twin_detect
#print axioms PqProofs.SlhDsaTrees.join_twin_detect

#print axioms PqProofs.SlhDsaFors.fors_indices_eq_base2b
#print axioms PqProofs.SlhDsaFors.fors_sign_pkFromSig
#print axioms PqProofs.SlhDsaFors.fors_round_trip_live
#print axioms PqProofs.SlhDsaFors.slhForsFromSig_eq_alg17
#print axioms PqProofs.SlhDsaFors.slhForsFromSig_eq_pkFromSig
#print axioms PqProofs.SlhDsaFors.slhForsSign_eq_alg16
#print axioms PqProofs.SlhDsaFors.fors_tree_adrs_unique
#print axioms PqProofs.SlhDsaFors.fors_prf_adrs_unique

#print axioms PqProofs.SlhDsaSign.ht_sign_verify_bool
#print axioms PqProofs.SlhDsaSign.slh_ht_sign_verify_bool
#print axioms PqProofs.SlhDsaSign.ph_tables
#print axioms PqProofs.SlhDsaSign.prefix_pure
#print axioms PqProofs.SlhDsaSign.prefix_prehash
#print axioms PqProofs.SlhDsaSign.pure_ne_prehash
#print axioms PqProofs.SlhDsaSign.kernel_msg_inj
#print axioms PqProofs.SlhDsaSign.slh_sign_verify
#print axioms PqProofs.SlhDsaSign.kVerifyDigest_eq_spec
#print axioms PqProofs.SlhDsaSign.kVerifyMessage_eq_spec
#print axioms PqProofs.SlhDsaSign.hardened_release_sound
#print axioms PqProofs.SlhDsaSign.join_release_sound
#print axioms PqProofs.SlhDsaSign.kernel_accepts_honest
