/-
  AxiomAudit.lean
  Compile-time metaprogramming audit for `bobcat_bounds` (Section 6.1).
  Enforces:
    1. Presence, uniqueness, `ConstantInfo.thmInfo`, and non-vacuity (`type != True`) for all
       27 closed public theorems (`20/20` mandatory M0+M1 + `7` early-closed M2..M4 obligations).
    2. Strict `Challenge` import isolation (`Init`, `BobcatBounds.Defs`, `BobcatBounds.Fixtures` only).
    3. Kernel/Meta definitional equality (`isDefEq`) between every `BobcatBounds.<thm>` type,
       `Challenge.stmt_<id>_<thm>` value, and `Solution.sol_<id>_<thm>` theorem binding.
    4. Transitive `Lean.collectAxioms` subset of `{propext, Quot.sound, Classical.choice}` ONLY.
    5. Full-module scan across `BobcatBounds*`, `Challenge`, and `Solution` rejecting any custom
       axiomInfo, opaqueInfo, unsafe declaration, compiler-trust reduction (`ofReduceBool`,
       `trustCompiler`), proof hole, or vacuous `True` theorem.
-/

import Lean
import BobcatBounds
import Challenge
import Solution

namespace BobcatBounds.AxiomAudit

open Lean Meta Elab Command

structure AuditedObligation where
  ledgerId : Nat
  thmName : Name
  stmtName : Name
  solName : Name

def mandatoryM0M1Obligations : List AuditedObligation := [
  ⟨1,  `BobcatBounds.gf8_moduli_irreducible,     `Challenge.stmt_01_gf8_moduli_irreducible,     `Solution.sol_01_gf8_moduli_irreducible⟩,
  ⟨2,  `BobcatBounds.gf8_mul_inverse,            `Challenge.stmt_02_gf8_mul_inverse,            `Solution.sol_02_gf8_mul_inverse⟩,
  ⟨3,  `BobcatBounds.gfni_affine_rows,           `Challenge.stmt_03_gfni_affine_rows,           `Solution.sol_03_gfni_affine_rows⟩,
  ⟨4,  `BobcatBounds.gf8_forward_maps,           `Challenge.stmt_04_gf8_forward_maps,           `Solution.sol_04_gf8_forward_maps⟩,
  ⟨5,  `BobcatBounds.gf8_inverse_maps,           `Challenge.stmt_05_gf8_inverse_maps,           `Solution.sol_05_gf8_inverse_maps⟩,
  ⟨6,  `BobcatBounds.ccsds_trace_dual,           `Challenge.stmt_06_ccsds_trace_dual,           `Solution.sol_06_ccsds_trace_dual⟩,
  ⟨7,  `BobcatBounds.ccsds_dual_gfni,            `Challenge.stmt_07_ccsds_dual_gfni,            `Solution.sol_07_ccsds_dual_gfni⟩,
  ⟨8,  `BobcatBounds.gf8_transport_groupoid,     `Challenge.stmt_08_gf8_transport_groupoid,     `Solution.sol_08_gf8_transport_groupoid⟩,
  ⟨9,  `BobcatBounds.rs_roots_distinct,          `Challenge.stmt_09_rs_roots_distinct,          `Solution.sol_09_rs_roots_distinct⟩,
  ⟨10, `BobcatBounds.rs_systematic_shortening,   `Challenge.stmt_10_rs_systematic_shortening,   `Solution.sol_10_rs_systematic_shortening⟩,
  ⟨11, `BobcatBounds.rs_modified_syndromes,      `Challenge.stmt_11_rs_modified_syndromes,      `Solution.sol_11_rs_modified_syndromes⟩,
  ⟨19, `BobcatBounds.golay_systematic_bijection, `Challenge.stmt_19_golay_systematic_bijection, `Solution.sol_19_golay_systematic_bijection⟩,
  ⟨20, `BobcatBounds.golay_spectrum_distance,    `Challenge.stmt_20_golay_spectrum_distance,    `Solution.sol_20_golay_spectrum_distance⟩,
  ⟨21, `BobcatBounds.golay_doubly_even_self_dual,`Challenge.stmt_21_golay_doubly_even_self_dual,`Solution.sol_21_golay_doubly_even_self_dual⟩,
  ⟨22, `BobcatBounds.turyn_partition_bijective,  `Challenge.stmt_22_turyn_partition_bijective,  `Solution.sol_22_turyn_partition_bijective⟩,
  ⟨23, `BobcatBounds.turyn_ml_optimal,           `Challenge.stmt_23_turyn_ml_optimal,           `Solution.sol_23_turyn_ml_optimal⟩,
  ⟨31, `BobcatBounds.llr_clamp_safe,             `Challenge.stmt_31_llr_clamp_safe,             `Solution.sol_31_llr_clamp_safe⟩,
  ⟨34, `BobcatBounds.posterior_odds_monotone,    `Challenge.stmt_34_posterior_odds_monotone,    `Solution.sol_34_posterior_odds_monotone⟩,
  ⟨36, `BobcatBounds.forney_erasure_optimal,     `Challenge.stmt_36_forney_erasure_optimal,     `Solution.sol_36_forney_erasure_optimal⟩,
  ⟨39, `BobcatBounds.np_pfa_bound_log2,          `Challenge.stmt_39_np_pfa_bound_log2,          `Solution.sol_39_np_pfa_bound_log2⟩
]

def earlyClosedObligations : List AuditedObligation := [
  ⟨15, `BobcatBounds.chien_simple_roots,         `Challenge.stmt_15_chien_simple_roots,         `Solution.sol_15_chien_simple_roots⟩,
  ⟨16, `BobcatBounds.forney_magnitude_exact,     `Challenge.stmt_16_forney_magnitude_exact,     `Solution.sol_16_forney_magnitude_exact⟩,
  ⟨24, `BobcatBounds.golay_bdd_exact,            `Challenge.stmt_24_golay_bdd_exact,            `Solution.sol_24_golay_bdd_exact⟩,
  ⟨41, `BobcatBounds.decision_cell_posterior,    `Challenge.stmt_41_decision_cell_posterior,    `Solution.sol_41_decision_cell_posterior⟩,
  ⟨42, `BobcatBounds.verified_commit_required,   `Challenge.stmt_42_verified_commit_required,   `Solution.sol_42_verified_commit_required⟩,
  ⟨62, `BobcatBounds.failure_no_store,           `Challenge.stmt_62_failure_no_store,           `Solution.sol_62_failure_no_store⟩,
  ⟨63, `BobcatBounds.batch_commit_atomic,        `Challenge.stmt_63_batch_commit_atomic,        `Solution.sol_63_batch_commit_atomic⟩
]

def allClosedObligations : List AuditedObligation :=
  mandatoryM0M1Obligations ++ earlyClosedObligations

def permittedStandardFoundations : List Name := [
  `propext,
  `Quot.sound,
  `Classical.choice
]

private def holeAxName : Name :=
  Name.mkSimple (String.ofList ['s', 'o', 'r', 'r', 'y', 'A', 'x'])

private def forbiddenKernelRefs : List Name := [
  holeAxName,
  `Lean.ofReduceBool,
  `Lean.trustCompiler
]

private def isVacuousTrueType : Expr → Bool
  | .const n _ => n == ``True
  | .forallE _ _ body _ => isVacuousTrueType body
  | _ => false

private def isProjectModule (modName : Name) : Bool :=
  modName == `BobcatBounds ||
  (`BobcatBounds).isPrefixOf modName ||
  modName == `Challenge ||
  modName == `Solution

private def allowedChallengeImports : List Name := [
  `Init,
  `BobcatBounds.Defs,
  `BobcatBounds.Fixtures
]

def verifyChallengeImports : CommandElabM Unit := do
  let env ← getEnv
  let modNames := env.header.moduleNames
  let modData := env.header.moduleData
  let mut foundChallenge := false
  for idx in [:modNames.size] do
    if modNames[idx]! == `Challenge then
      foundChallenge := true
      for imp in modData[idx]!.imports do
        if !allowedChallengeImports.contains imp.module then
          throwError "AxiomAudit: Challenge imports forbidden implementation module '{imp.module}'"
  if !foundChallenge then
    throwError "AxiomAudit: Challenge module missing from environment header"

def verifyObligations (items : List AuditedObligation) (expectedCount : Nat) : CommandElabM Unit := do
  if items.length != expectedCount then
    throwError "AxiomAudit: expected {expectedCount} obligations, got {items.length}"
  let env ← getEnv
  let mut seenIds : List Nat := []
  let mut seenThms : List Name := []
  let mut seenStmts : List Name := []
  let mut seenSols : List Name := []
  for ob in items do
    if seenIds.contains ob.ledgerId then
      throwError "AxiomAudit: duplicate ledger ID {ob.ledgerId}"
    if seenThms.contains ob.thmName then
      throwError "AxiomAudit: duplicate theorem {ob.thmName}"
    if seenStmts.contains ob.stmtName then
      throwError "AxiomAudit: duplicate Challenge proposition {ob.stmtName}"
    if seenSols.contains ob.solName then
      throwError "AxiomAudit: duplicate Solution binding {ob.solName}"
    seenIds := ob.ledgerId :: seenIds
    seenThms := ob.thmName :: seenThms
    seenStmts := ob.stmtName :: seenStmts
    seenSols := ob.solName :: seenSols

    let tv ← match env.find? ob.thmName with
      | some (ConstantInfo.thmInfo tv) => pure tv
      | some _ => throwError "AxiomAudit: '{ob.thmName}' is not ConstantInfo.thmInfo"
      | none => throwError "AxiomAudit: missing public theorem '{ob.thmName}'"

    if isVacuousTrueType tv.type then
      throwError "AxiomAudit: public theorem '{ob.thmName}' has vacuous True conclusion"

    let dv ← match env.find? ob.stmtName with
      | some (ConstantInfo.defnInfo dv) => pure dv
      | some _ => throwError "AxiomAudit: Challenge entry '{ob.stmtName}' must be a Prop definition"
      | none => throwError "AxiomAudit: missing Challenge proposition '{ob.stmtName}'"

    if !dv.type.isProp then
      throwError "AxiomAudit: Challenge entry '{ob.stmtName}' does not have type Prop"

    let sv ← match env.find? ob.solName with
      | some (ConstantInfo.thmInfo sv) => pure sv
      | some _ => throwError "AxiomAudit: Solution entry '{ob.solName}' is not ConstantInfo.thmInfo"
      | none => throwError "AxiomAudit: missing Solution theorem '{ob.solName}'"

    let thmMatchesChallenge ← liftTermElabM (Meta.isDefEq tv.type dv.value)
    if !thmMatchesChallenge then
      throwError "AxiomAudit: '{ob.thmName}' type is not definitionally equal to '{ob.stmtName}'"

    let solMatchesChallenge ← liftTermElabM (Meta.isDefEq sv.type (mkConst ob.stmtName))
    if !solMatchesChallenge then
      throwError "AxiomAudit: '{ob.solName}' does not bind directly to '{ob.stmtName}'"

    for checkName in [ob.thmName, ob.solName] do
      let axs ← liftCoreM (Lean.collectAxioms checkName)
      for ax in axs do
        if !permittedStandardFoundations.contains ax then
          throwError "AxiomAudit: forbidden foundation '{ax}' in transitive closure of '{checkName}'"

def scanAllProjectModules : CommandElabM Unit := do
  let env ← getEnv
  let modNames := env.header.moduleNames
  let modData := env.header.moduleData
  let mut scannedModules : Nat := 0
  for idx in [:modNames.size] do
    let mName := modNames[idx]!
    if isProjectModule mName then
      scannedModules := scannedModules + 1
      for ci in modData[idx]!.constants do
        match ci with
        | .axiomInfo _ =>
          throwError "AxiomAudit: custom declaration '{ci.name}' in '{mName}' uses forbidden axiomInfo"
        | .opaqueInfo _ =>
          throwError "AxiomAudit: declaration '{ci.name}' in '{mName}' uses forbidden opaqueInfo"
        | .thmInfo tv =>
          if tv.type.isConstOf ``True then
            throwError "AxiomAudit: vacuous True theorem '{ci.name}' in '{mName}'"
        | _ => pure ()
        if ci.isUnsafe then
          throwError "AxiomAudit: unsafe declaration '{ci.name}' in '{mName}'"
        for used in ci.type.getUsedConstants do
          if forbiddenKernelRefs.contains used then
            throwError "AxiomAudit: forbidden reference '{used}' in type of '{ci.name}' ('{mName}')"
        if let some val := ci.value? then
          for used in val.getUsedConstants do
            if forbiddenKernelRefs.contains used then
              throwError "AxiomAudit: forbidden reference '{used}' in body of '{ci.name}' ('{mName}')"
  if scannedModules < 14 then
    throwError "AxiomAudit: expected at least 14 project modules scanned, got {scannedModules}"

elab "#run_bobcat_axiom_audit" : command => do
  verifyChallengeImports
  verifyObligations mandatoryM0M1Obligations 20
  verifyObligations earlyClosedObligations 7
  verifyObligations allClosedObligations 27
  scanAllProjectModules

#run_bobcat_axiom_audit

end BobcatBounds.AxiomAudit
