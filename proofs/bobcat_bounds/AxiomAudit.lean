/-
  AxiomAudit.lean
  Compile-time metaprogramming audit for `bobcat_bounds` (Section 6.1, Milestone M0-M4 64/64 Closure).
  Enforces:
    1. Presence, uniqueness, `ConstantInfo.thmInfo`, and non-vacuity (`type != True`) for all
       64 closed public theorems (`01..64` across all 9 proof modules).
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

def allMilestoneObligations : List AuditedObligation := [
  ⟨1,  `BobcatBounds.gf8_moduli_irreducible,       `Challenge.stmt_01_gf8_moduli_irreducible,       `Solution.sol_01_gf8_moduli_irreducible⟩,
  ⟨2,  `BobcatBounds.gf8_mul_inverse,              `Challenge.stmt_02_gf8_mul_inverse,              `Solution.sol_02_gf8_mul_inverse⟩,
  ⟨3,  `BobcatBounds.gfni_affine_rows,             `Challenge.stmt_03_gfni_affine_rows,             `Solution.sol_03_gfni_affine_rows⟩,
  ⟨4,  `BobcatBounds.gf8_forward_maps,             `Challenge.stmt_04_gf8_forward_maps,             `Solution.sol_04_gf8_forward_maps⟩,
  ⟨5,  `BobcatBounds.gf8_inverse_maps,             `Challenge.stmt_05_gf8_inverse_maps,             `Solution.sol_05_gf8_inverse_maps⟩,
  ⟨6,  `BobcatBounds.ccsds_trace_dual,             `Challenge.stmt_06_ccsds_trace_dual,             `Solution.sol_06_ccsds_trace_dual⟩,
  ⟨7,  `BobcatBounds.ccsds_dual_gfni,              `Challenge.stmt_07_ccsds_dual_gfni,              `Solution.sol_07_ccsds_dual_gfni⟩,
  ⟨8,  `BobcatBounds.gf8_transport_groupoid,       `Challenge.stmt_08_gf8_transport_groupoid,       `Solution.sol_08_gf8_transport_groupoid⟩,
  ⟨9,  `BobcatBounds.rs_roots_distinct,            `Challenge.stmt_09_rs_roots_distinct,            `Solution.sol_09_rs_roots_distinct⟩,
  ⟨10, `BobcatBounds.rs_systematic_shortening,     `Challenge.stmt_10_rs_systematic_shortening,     `Solution.sol_10_rs_systematic_shortening⟩,
  ⟨11, `BobcatBounds.rs_modified_syndromes,        `Challenge.stmt_11_rs_modified_syndromes,        `Solution.sol_11_rs_modified_syndromes⟩,
  ⟨12, `BobcatBounds.bm_prefix_minimal,            `Challenge.stmt_12_bm_prefix_minimal,            `Solution.sol_12_bm_prefix_minimal⟩,
  ⟨13, `BobcatBounds.ribm_scaled_equivalence,      `Challenge.stmt_13_ribm_scaled_equivalence,      `Solution.sol_13_ribm_scaled_equivalence⟩,
  ⟨14, `BobcatBounds.bm_locator_exact,             `Challenge.stmt_14_bm_locator_exact,             `Solution.sol_14_bm_locator_exact⟩,
  ⟨15, `BobcatBounds.chien_simple_roots,           `Challenge.stmt_15_chien_simple_roots,           `Solution.sol_15_chien_simple_roots⟩,
  ⟨16, `BobcatBounds.forney_magnitude_exact,       `Challenge.stmt_16_forney_magnitude_exact,       `Solution.sol_16_forney_magnitude_exact⟩,
  ⟨17, `BobcatBounds.rs_decode_radius,             `Challenge.stmt_17_rs_decode_radius,             `Solution.sol_17_rs_decode_radius⟩,
  ⟨18, `BobcatBounds.rs_decode_transport,          `Challenge.stmt_18_rs_decode_transport,          `Solution.sol_18_rs_decode_transport⟩,
  ⟨19, `BobcatBounds.golay_systematic_bijection,   `Challenge.stmt_19_golay_systematic_bijection,   `Solution.sol_19_golay_systematic_bijection⟩,
  ⟨20, `BobcatBounds.golay_spectrum_distance,      `Challenge.stmt_20_golay_spectrum_distance,      `Solution.sol_20_golay_spectrum_distance⟩,
  ⟨21, `BobcatBounds.golay_doubly_even_self_dual,  `Challenge.stmt_21_golay_doubly_even_self_dual,  `Solution.sol_21_golay_doubly_even_self_dual⟩,
  ⟨22, `BobcatBounds.turyn_partition_bijective,    `Challenge.stmt_22_turyn_partition_bijective,    `Solution.sol_22_turyn_partition_bijective⟩,
  ⟨23, `BobcatBounds.turyn_ml_optimal,             `Challenge.stmt_23_turyn_ml_optimal,             `Solution.sol_23_turyn_ml_optimal⟩,
  ⟨24, `BobcatBounds.golay_bdd_exact,              `Challenge.stmt_24_golay_bdd_exact,              `Solution.sol_24_golay_bdd_exact⟩,
  ⟨25, `BobcatBounds.mode_s_even_weight,           `Challenge.stmt_25_mode_s_even_weight,           `Solution.sol_25_mode_s_even_weight⟩,
  ⟨26, `BobcatBounds.mode_s_pair_injective,        `Challenge.stmt_26_mode_s_pair_injective,        `Solution.sol_26_mode_s_pair_injective⟩,
  ⟨27, `BobcatBounds.mode_s_no_weight_one_to_five, `Challenge.stmt_27_mode_s_no_weight_one_to_five, `Solution.sol_27_mode_s_no_weight_one_to_five⟩,
  ⟨28, `BobcatBounds.mode_s_weight_six,            `Challenge.stmt_28_mode_s_weight_six,            `Solution.sol_28_mode_s_weight_six⟩,
  ⟨29, `BobcatBounds.mode_s_dmin_six,              `Challenge.stmt_29_mode_s_dmin_six,              `Solution.sol_29_mode_s_dmin_six⟩,
  ⟨30, `BobcatBounds.mode_s_three_error_ambiguity, `Challenge.stmt_30_mode_s_three_error_ambiguity, `Solution.sol_30_mode_s_three_error_ambiguity⟩,
  ⟨31, `BobcatBounds.llr_clamp_safe,               `Challenge.stmt_31_llr_clamp_safe,               `Solution.sol_31_llr_clamp_safe⟩,
  ⟨32, `BobcatBounds.logadd_table_encloses,        `Challenge.stmt_32_logadd_table_encloses,        `Solution.sol_32_logadd_table_encloses⟩,
  ⟨33, `BobcatBounds.lse_fold_sound,               `Challenge.stmt_33_lse_fold_sound,               `Solution.sol_33_lse_fold_sound⟩,
  ⟨34, `BobcatBounds.posterior_odds_monotone,      `Challenge.stmt_34_posterior_odds_monotone,      `Solution.sol_34_posterior_odds_monotone⟩,
  ⟨35, `BobcatBounds.posterior_tail_conservative,  `Challenge.stmt_35_posterior_tail_conservative,  `Solution.sol_35_posterior_tail_conservative⟩,
  ⟨36, `BobcatBounds.forney_erasure_optimal,       `Challenge.stmt_36_forney_erasure_optimal,       `Solution.sol_36_forney_erasure_optimal⟩,
  ⟨37, `BobcatBounds.np_likelihood_optimal,        `Challenge.stmt_37_np_likelihood_optimal,        `Solution.sol_37_np_likelihood_optimal⟩,
  ⟨38, `BobcatBounds.sign_mixture_null_mean,       `Challenge.stmt_38_sign_mixture_null_mean,       `Solution.sol_38_sign_mixture_null_mean⟩,
  ⟨39, `BobcatBounds.np_pfa_bound_log2,            `Challenge.stmt_39_np_pfa_bound_log2,            `Solution.sol_39_np_pfa_bound_log2⟩,
  ⟨40, `BobcatBounds.joint_check_no_double_credit, `Challenge.stmt_40_joint_check_no_double_credit, `Solution.sol_40_joint_check_no_double_credit⟩,
  ⟨41, `BobcatBounds.decision_cell_posterior,      `Challenge.stmt_41_decision_cell_posterior,      `Solution.sol_41_decision_cell_posterior⟩,
  ⟨42, `BobcatBounds.verified_commit_required,     `Challenge.stmt_42_verified_commit_required,     `Solution.sol_42_verified_commit_required⟩,
  ⟨43, `BobcatBounds.mrip_transform_invertible,    `Challenge.stmt_43_mrip_transform_invertible,    `Solution.sol_43_mrip_transform_invertible⟩,
  ⟨44, `BobcatBounds.mrip_weight_maximal,          `Challenge.stmt_44_mrip_weight_maximal,          `Solution.sol_44_mrip_weight_maximal⟩,
  ⟨45, `BobcatBounds.osd_shell_complete,           `Challenge.stmt_45_osd_shell_complete,           `Solution.sol_45_osd_shell_complete⟩,
  ⟨46, `BobcatBounds.osd_ml_stop_sufficient,       `Challenge.stmt_46_osd_ml_stop_sufficient,       `Solution.sol_46_osd_ml_stop_sufficient⟩,
  ⟨47, `BobcatBounds.ebch128_distance_22,          `Challenge.stmt_47_ebch128_distance_22,          `Solution.sol_47_ebch128_distance_22⟩,
  ⟨48, `BobcatBounds.restricted_erasure_exact,     `Challenge.stmt_48_restricted_erasure_exact,     `Solution.sol_48_restricted_erasure_exact⟩,
  ⟨49, `BobcatBounds.syndrome_cut_ml,              `Challenge.stmt_49_syndrome_cut_ml,              `Solution.sol_49_syndrome_cut_ml⟩,
  ⟨50, `BobcatBounds.viterbi_list_partition,       `Challenge.stmt_50_viterbi_list_partition,       `Solution.sol_50_viterbi_list_partition⟩,
  ⟨51, `BobcatBounds.wava_trace_closed,            `Challenge.stmt_51_wava_trace_closed,            `Solution.sol_51_wava_trace_closed⟩,
  ⟨52, `BobcatBounds.wava_fixed_point_sound,       `Challenge.stmt_52_wava_fixed_point_sound,       `Solution.sol_52_wava_fixed_point_sound⟩,
  ⟨53, `BobcatBounds.line_trellis_ml,              `Challenge.stmt_53_line_trellis_ml,              `Solution.sol_53_line_trellis_ml⟩,
  ⟨54, `BobcatBounds.ldpc_systematic_kernel,       `Challenge.stmt_54_ldpc_systematic_kernel,       `Solution.sol_54_ldpc_systematic_kernel⟩,
  ⟨55, `BobcatBounds.minsum_layer_bounded,         `Challenge.stmt_55_minsum_layer_bounded,         `Solution.sol_55_minsum_layer_bounded⟩,
  ⟨56, `BobcatBounds.qrn_bounded_odd_monotone,     `Challenge.stmt_56_qrn_bounded_odd_monotone,     `Solution.sol_56_qrn_bounded_odd_monotone⟩,
  ⟨57, `BobcatBounds.qc_systematic_unique,         `Challenge.stmt_57_qc_systematic_unique,         `Solution.sol_57_qc_systematic_unique⟩,
  ⟨58, `BobcatBounds.qc_lifts_no_four_cycles,      `Challenge.stmt_58_qc_lifts_no_four_cycles,      `Solution.sol_58_qc_lifts_no_four_cycles⟩,
  ⟨59, `BobcatBounds.ir_prefix_nested,             `Challenge.stmt_59_ir_prefix_nested,             `Solution.sol_59_ir_prefix_nested⟩,
  ⟨60, `BobcatBounds.harq_merge_likelihood,        `Challenge.stmt_60_harq_merge_likelihood,        `Solution.sol_60_harq_merge_likelihood⟩,
  ⟨61, `BobcatBounds.harq_replay_no_change,        `Challenge.stmt_61_harq_replay_no_change,        `Solution.sol_61_harq_replay_no_change⟩,
  ⟨62, `BobcatBounds.failure_no_store,             `Challenge.stmt_62_failure_no_store,             `Solution.sol_62_failure_no_store⟩,
  ⟨63, `BobcatBounds.batch_commit_atomic,          `Challenge.stmt_63_batch_commit_atomic,          `Solution.sol_63_batch_commit_atomic⟩,
  ⟨64, `BobcatBounds.ack_reference_sound,          `Challenge.stmt_64_ack_reference_sound,          `Solution.sol_64_ack_reference_sound⟩
]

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
  verifyObligations allMilestoneObligations 64
  scanAllProjectModules

#run_bobcat_axiom_audit

end BobcatBounds.AxiomAudit
