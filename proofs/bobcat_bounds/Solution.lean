/-
  Solution.lean
  Binds the 27 machine-checked `BobcatBounds` public theorem constants directly to the
  definition-only `Challenge` propositions, enforcing kernel definitional equality (`isDefEq`)
  on every theorem statement (Section 6.1).
-/

import Challenge
import BobcatBounds

namespace Solution

theorem sol_01_gf8_moduli_irreducible : Challenge.stmt_01_gf8_moduli_irreducible := by
  exact @BobcatBounds.gf8_moduli_irreducible

theorem sol_02_gf8_mul_inverse : Challenge.stmt_02_gf8_mul_inverse := by
  exact @BobcatBounds.gf8_mul_inverse

theorem sol_03_gfni_affine_rows : Challenge.stmt_03_gfni_affine_rows := by
  exact @BobcatBounds.gfni_affine_rows

theorem sol_04_gf8_forward_maps : Challenge.stmt_04_gf8_forward_maps := by
  exact @BobcatBounds.gf8_forward_maps

theorem sol_05_gf8_inverse_maps : Challenge.stmt_05_gf8_inverse_maps := by
  exact @BobcatBounds.gf8_inverse_maps

theorem sol_06_ccsds_trace_dual : Challenge.stmt_06_ccsds_trace_dual := by
  exact @BobcatBounds.ccsds_trace_dual

theorem sol_07_ccsds_dual_gfni : Challenge.stmt_07_ccsds_dual_gfni := by
  exact @BobcatBounds.ccsds_dual_gfni

theorem sol_08_gf8_transport_groupoid : Challenge.stmt_08_gf8_transport_groupoid := by
  exact @BobcatBounds.gf8_transport_groupoid

theorem sol_09_rs_roots_distinct : Challenge.stmt_09_rs_roots_distinct := by
  exact @BobcatBounds.rs_roots_distinct

theorem sol_10_rs_systematic_shortening : Challenge.stmt_10_rs_systematic_shortening := by
  exact @BobcatBounds.rs_systematic_shortening

theorem sol_11_rs_modified_syndromes : Challenge.stmt_11_rs_modified_syndromes := by
  exact @BobcatBounds.rs_modified_syndromes

theorem sol_15_chien_simple_roots : Challenge.stmt_15_chien_simple_roots := by
  exact @BobcatBounds.chien_simple_roots

theorem sol_16_forney_magnitude_exact : Challenge.stmt_16_forney_magnitude_exact := by
  exact @BobcatBounds.forney_magnitude_exact

theorem sol_19_golay_systematic_bijection : Challenge.stmt_19_golay_systematic_bijection := by
  exact @BobcatBounds.golay_systematic_bijection

theorem sol_20_golay_spectrum_distance : Challenge.stmt_20_golay_spectrum_distance := by
  exact @BobcatBounds.golay_spectrum_distance

theorem sol_21_golay_doubly_even_self_dual : Challenge.stmt_21_golay_doubly_even_self_dual := by
  exact @BobcatBounds.golay_doubly_even_self_dual

theorem sol_22_turyn_partition_bijective : Challenge.stmt_22_turyn_partition_bijective := by
  exact @BobcatBounds.turyn_partition_bijective

theorem sol_23_turyn_ml_optimal : Challenge.stmt_23_turyn_ml_optimal := by
  exact @BobcatBounds.turyn_ml_optimal

theorem sol_24_golay_bdd_exact : Challenge.stmt_24_golay_bdd_exact := by
  exact @BobcatBounds.golay_bdd_exact

theorem sol_31_llr_clamp_safe : Challenge.stmt_31_llr_clamp_safe := by
  exact @BobcatBounds.llr_clamp_safe

theorem sol_34_posterior_odds_monotone : Challenge.stmt_34_posterior_odds_monotone := by
  exact @BobcatBounds.posterior_odds_monotone

theorem sol_36_forney_erasure_optimal : Challenge.stmt_36_forney_erasure_optimal := by
  exact @BobcatBounds.forney_erasure_optimal

theorem sol_39_np_pfa_bound_log2 : Challenge.stmt_39_np_pfa_bound_log2 := by
  exact @BobcatBounds.np_pfa_bound_log2

theorem sol_41_decision_cell_posterior : Challenge.stmt_41_decision_cell_posterior := by
  exact @BobcatBounds.decision_cell_posterior

theorem sol_42_verified_commit_required : Challenge.stmt_42_verified_commit_required := by
  exact @BobcatBounds.verified_commit_required

theorem sol_62_failure_no_store : Challenge.stmt_62_failure_no_store := by
  exact @BobcatBounds.failure_no_store

theorem sol_63_batch_commit_atomic : Challenge.stmt_63_batch_commit_atomic := by
  exact @BobcatBounds.batch_commit_atomic

end Solution
