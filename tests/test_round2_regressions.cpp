/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Core Decoder & Diagnostic Regression Suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <bobcat/soft_decision.h>
#include <bobcat/soft_decision.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__,      \
                         __LINE__, #cond);                                     \
            std::exit(1);                                                      \
        }                                                                      \
    } while (0)

namespace {

// B2-02: OSD analytic early stopping folds rival masses in sorted increasing-disagreement order
// (matching final evaluate_candidates verification) so non-associative logadd_hi_q16 never causes
// a premature stop that fails final sorted verification.
void test_b2_02_osd_analytic_early_stop_sorted_fold(const bobcat_context_t &ctx) {
    alignas(64) const uint8_t gen[2] = { 0xA0u, 0x50u };
    bobcat_osd_params_t p{};
    p.profile = BOBCAT_OSD_CUSTOM;
    p.order = 2u;
    p.n = 4u;
    p.k = 2u;
    p.generator = { gen, sizeof(gen) };

    size_t ws_bytes = 0u;
    CHECK(bobcat_osd_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
    std::vector<uint8_t> ws_raw(ws_bytes + 64u, 0u);
    uint8_t *ws_ptr = reinterpret_cast<uint8_t *>(
        (reinterpret_cast<uintptr_t>(ws_raw.data()) + 63u) & ~uintptr_t{63u});

    alignas(64) const int16_t data_llr[4] = { 1792, 2048, 257, 256 };
    alignas(64) int16_t ref_llr[24];
    for (int i = 0; i < 24; ++i) {
        ref_llr[i] = 32767;
    }

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.model = BOBCAT_MODEL_SIGN;
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol.fa_bits = 20u;
    pol.odds_bits = 6u;
    pol.looks = 1u;
    pol.llr_scale_q16 = 65536u;
    pol.log_h0_h1_q16 = 1188335;
    pol.required_checks = 0u;
    pol.calibration_id = 0u;

    bobcat_rx_t rx{};
    rx.data = { data_llr, 4u, 16u };
    rx.reference = { ref_llr, 24u, 16u };
    rx.policy = &pol;

    alignas(64) uint8_t out_data[1] = { 0xEEu };
    bobcat_soft_result_t rep{};
    const bobcat_status_t st = bobcat_osd_decode(
        &ctx, &p, &rx, { ws_ptr, ws_bytes }, { out_data, sizeof(out_data) }, &rep);
    CHECK(st == BOBCAT_OK);
    CHECK(rep.verify.accepted == 1u);
    CHECK(out_data[0] == 0x00u);
}

// B2-04: Batched RS1B RiBM (words >= 64) on high-parity RS(255,125) (r = 130) where
// syndromes S_0..S_127 = 0, S_128 = 1, S_129 = 1 drive l_deg = 129 >= 128 without 8-bit wraparound.
void test_b2_04_rs1b_batch64_ribm_high_parity_l_deg_129() {
    bobcat_rs1b_params_t p{};
    p.polynomial = 0x11Du;
    p.fcr = 1u;
    p.prim = 1u;
    p.n = 255u;
    p.k = 125u;
    p.basis = BOBCAT_BASIS_POLY;

    // Solve for a 255-byte word over GF(2^8) 0x11D (fcr=1, prim=1) whose syndromes are
    // S_0..S_127 = 0, S_128 = 1, S_129 = 1 via Vandermonde inversion over positions 0..129.
    uint8_t exp_tbl[512]{};
    uint8_t log_tbl[256]{};
    uint32_t cur = 1u;
    for (uint32_t i = 0u; i < 255u; ++i) {
        exp_tbl[i] = static_cast<uint8_t>(cur);
        exp_tbl[i + 255u] = static_cast<uint8_t>(cur);
        log_tbl[cur] = static_cast<uint8_t>(i);
        cur <<= 1u;
        if ((cur & 0x100u) != 0u) {
            cur ^= 0x11Du;
        }
    }
    auto gf_mul = [&](uint8_t a, uint8_t b) -> uint8_t {
        if (a == 0u || b == 0u) return 0u;
        return exp_tbl[static_cast<uint32_t>(log_tbl[a]) + static_cast<uint32_t>(log_tbl[b])];
    };
    auto gf_inv = [&](uint8_t a) -> uint8_t {
        return exp_tbl[255u - static_cast<uint32_t>(log_tbl[a])];
    };

    constexpr uint32_t R = 130u;
    std::vector<uint8_t> mat(R * (R + 1u), 0u);
    for (uint32_t row = 0u; row < R; ++row) {
        const uint32_t root_exp = (1u + row) % 255u; // fcr=1, prim=1
        for (uint32_t col = 0u; col < R; ++col) {
            // Bobcat polynomial RS word byte j corresponds to x^(n - 1 - j)
            const uint32_t deg = 254u - col;
            mat[row * (R + 1u) + col] = exp_tbl[(root_exp * deg) % 255u];
        }
        mat[row * (R + 1u) + R] = (row >= 128u) ? 1u : 0u;
    }
    for (uint32_t piv = 0u; piv < R; ++piv) {
        uint32_t sel = piv;
        while (sel < R && mat[sel * (R + 1u) + piv] == 0u) ++sel;
        CHECK(sel < R);
        if (sel != piv) {
            for (uint32_t c = piv; c <= R; ++c) {
                const uint8_t t = mat[piv * (R + 1u) + c];
                mat[piv * (R + 1u) + c] = mat[sel * (R + 1u) + c];
                mat[sel * (R + 1u) + c] = t;
            }
        }
        const uint8_t inv_p = gf_inv(mat[piv * (R + 1u) + piv]);
        for (uint32_t c = piv; c <= R; ++c) {
            mat[piv * (R + 1u) + c] = gf_mul(mat[piv * (R + 1u) + c], inv_p);
        }
        for (uint32_t r = 0u; r < R; ++r) {
            if (r == piv) continue;
            const uint8_t f = mat[r * (R + 1u) + piv];
            if (f == 0u) continue;
            for (uint32_t c = piv; c <= R; ++c) {
                mat[r * (R + 1u) + c] ^= gf_mul(f, mat[piv * (R + 1u) + c]);
            }
        }
    }
    uint8_t bad_word[255]{};
    for (uint32_t col = 0u; col < R; ++col) {
        bad_word[col] = mat[col * (R + 1u) + R];
    }

    const bobcat_isa_t isas[] = {
        BOBCAT_ISA_SCALAR, BOBCAT_ISA_SSSE3, BOBCAT_ISA_AVX2, BOBCAT_ISA_AVX2_GFNI,
        BOBCAT_ISA_AVX512, BOBCAT_ISA_AVX512_GFNI, BOBCAT_ISA_NEON, BOBCAT_ISA_WASM_SIMD128
    };
    for (bobcat_isa_t isa : isas) {
        bobcat_context_t ctx{};
        if (bobcat_context_init(&ctx, isa, 0u) != BOBCAT_OK) {
            continue;
        }
        size_t ws1_bytes = 0u, ws64_bytes = 0u;
        CHECK(bobcat_rs1b_workspace_bytes(&p, 1u, &ws1_bytes) == BOBCAT_OK);
        CHECK(bobcat_rs1b_workspace_bytes(&p, 64u, &ws64_bytes) == BOBCAT_OK);
        std::vector<uint8_t> ws1(ws1_bytes + 64u, 0u), ws64(ws64_bytes + 64u, 0u);
        uint8_t *ws1_p = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(ws1.data()) + 63u) & ~uintptr_t{63u});
        uint8_t *ws64_p = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(ws64.data()) + 63u) & ~uintptr_t{63u});

        uint8_t out1[255]{};
        bobcat_hard_result_t rep1{};
        const bobcat_status_t st1 = bobcat_rs1b_decode(
            &ctx, &p, 1u, { bad_word, 255u }, { nullptr, 0u }, { ws1_p, ws1_bytes }, { out1, 255u }, &rep1, 1u);
        CHECK(st1 == BOBCAT_ERR_UNCORRECTABLE);

        std::vector<uint8_t> in64(64u * 255u, 0u);
        // Word 0..62 are valid all-zero codewords; word 37 is the l_deg=129 witness!
        std::memcpy(in64.data() + 37u * 255u, bad_word, 255u);
        std::vector<uint8_t> out64(64u * 255u, 0xAAu);
        bobcat_hard_result_t rep64[64]{};
        const bobcat_status_t st64 = bobcat_rs1b_decode(
            &ctx, &p, 64u, { in64.data(), in64.size() }, { nullptr, 0u },
            { ws64_p, ws64_bytes }, { out64.data(), out64.size() }, rep64, 64u);
        CHECK(st64 == BOBCAT_ERR_UNCORRECTABLE);
        bobcat_hard_result_t diag64[64]{}; size_t diag_cnt = 0u;
        CHECK(bobcat_workspace_hard_diag({ ws64_p, ws64_bytes }, diag64, 64u, &diag_cnt) == BOBCAT_OK);
        CHECK(diag_cnt == 64u && diag64[37].status == BOBCAT_ERR_UNCORRECTABLE);
        for (size_t b = 0u; b < out64.size(); ++b) {
            CHECK(out64[b] == 0xAAu);
        }
    }
}

// B2-05: Viterbi tail-biting post-pass distinguishes strictly better unextracted circular path
// (BOBCAT_V_TIE == 0) from true equal-metric tie (BOBCAT_V_TIE != 0).
void test_b2_05_viterbi_tail_biting_unextracted_better_no_false_tie(const bobcat_context_t &ctx) {
    bobcat_viterbi_wava_params_t p{};
    p.profile = BOBCAT_TRELLIS_RAW;
    p.constraint = 4u;
    p.termination = BOBCAT_TAIL_BITING;
    p.list = 1u;
    p.data_bits = 4u;
    p.g0 = 0xDu;
    p.g1 = 0xFu;
    p.puncture = 1ULL;
    p.period = 1u;

    size_t ws_bytes = 0u;
    CHECK(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
    std::vector<uint8_t> ws_raw(ws_bytes + 64u, 0u);
    uint8_t *ws_ptr = reinterpret_cast<uint8_t *>(
        (reinterpret_cast<uintptr_t>(ws_raw.data()) + 63u) & ~uintptr_t{63u});

    // All-zero LLRs produce an exact circular metric tie -> BOBCAT_V_TIE must be set.
    alignas(64) int16_t tie_llr[8] = {};
    alignas(64) int16_t ref_llr[32];
    for (int i = 0; i < 32; ++i) ref_llr[i] = 32767;

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.model = BOBCAT_MODEL_SIGN;
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol.fa_bits = 20u;
    pol.odds_bits = 4u;
    pol.looks = 1u;

    bobcat_rx_t rx{};
    rx.data = { tie_llr, 8u, 16u };
    rx.reference = { ref_llr, 32u, 16u };
    rx.policy = &pol;

    uint8_t out_data[1] = { 0xCCu };
    bobcat_soft_result_t rep{};
    CHECK(bobcat_viterbi_wava_decode(&ctx, &p, &rx, { ws_ptr, ws_bytes }, { out_data, 1u }, &rep) ==
          BOBCAT_ERR_REJECTED_UNVERIFIED);
    bobcat_soft_result_t diag{};
    CHECK(bobcat_workspace_soft_diag({ ws_ptr, ws_bytes }, &diag) == BOBCAT_OK);
    CHECK((diag.verify.flags & BOBCAT_V_TIE) != 0u);

    // Search deterministic 3-step (K=4, data_bits=3 -> 6 LLRs) vectors: any rejected decode without an
    // equal-metric tie (e.g. strictly better unextracted closed path) must NEVER report BOBCAT_V_TIE when
    // all branch costs are distinct powers of two (100, 200, 400, 800, 1600, 3200 -> all subset sums unique!).
    p.data_bits = 3u;
    const int16_t pow2_abs[6] = { 256, 512, 1024, 2048, 4096, 8192 };
    for (uint32_t signs = 0u; signs < 64u; ++signs) {
        alignas(64) int16_t u_llr[6];
        for (uint32_t b = 0u; b < 6u; ++b) {
            u_llr[b] = ((signs >> b) & 1u) ? -pow2_abs[b] : pow2_abs[b];
        }
        bobcat_rx_t urx{};
        urx.data = { u_llr, 6u, 16u };
        urx.reference = { ref_llr, 32u, 16u };
        urx.policy = &pol;
        pol.odds_bits = 24u; // force post-pass & rejection so we can inspect diag.verify.flags
        bobcat_soft_result_t urep{};
        const bobcat_status_t ust = bobcat_viterbi_wava_decode(
            &ctx, &p, &urx, { ws_ptr, ws_bytes }, { out_data, 1u }, &urep);
        if (ust == BOBCAT_ERR_REJECTED_UNVERIFIED) {
            bobcat_soft_result_t udiag{};
            CHECK(bobcat_workspace_soft_diag({ ws_ptr, ws_bytes }, &udiag) == BOBCAT_OK);
            // Powers-of-two LLR magnitudes guarantee EVERY distinct codeword has a strictly unique disagreement cost!
            // Before B2-05 fix, any unextracted cheaper circular path falsely set BOBCAT_V_TIE; now it MUST be 0!
            CHECK((udiag.verify.flags & BOBCAT_V_TIE) == 0u);
        }
    }
}

// B2-07, B2-08, B2-09, B2-31: Workspace diagnostic preservation across preflight failures in
// VARA-HF control, P25 analytic batch, and wireless (ADS-B / BLE / RFID), plus TC63 ignored filler clamp.
void test_b2_07_08_09_31_diag_preservation_and_tc63_filler(const bobcat_context_t &ctx) {
    // 1. B2-31: TC63 with BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER and -32768 at filler index 63
    bobcat_golay_short_params_t tc{};
    tc.profile = BOBCAT_SHORT_TC63;
    tc.algorithm = BOBCAT_SHORT_ML;
    tc.flags = BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER;
    
    size_t gws_bytes = 0u;
    CHECK(bobcat_golay_short_workspace_bytes(&tc, &gws_bytes) == BOBCAT_OK);
    std::vector<uint8_t> gws_raw(524288u + 64u, 0u);
    uint8_t *gws_ptr = reinterpret_cast<uint8_t *>(
        (reinterpret_cast<uintptr_t>(gws_raw.data()) + 63u) & ~uintptr_t{63u});

    // Encode all-zero TC63 codeword (all-zero wire bits -> +4096 LLRs)
    alignas(64) int16_t tc_llr[64];
    for (int i = 0; i < 63; ++i) tc_llr[i] = 4096;
    tc_llr[63] = -32768; // ignored filler bit must NOT trigger BOBCAT_V_CLAMPED!
    alignas(64) int16_t ref_llr[32];
    for (int i = 0; i < 32; ++i) ref_llr[i] = 8192;

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.model = BOBCAT_MODEL_SIGN;
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol.fa_bits = 20u;
    pol.odds_bits = 4u;
    pol.looks = 1u;

    bobcat_rx_t rx{};
    rx.data = { tc_llr, 64u, 16u };
    rx.reference = { ref_llr, 32u, 16u };
    rx.policy = &pol;

    uint8_t tc_out[8]{};
    bobcat_soft_result_t tc_rep{};
    CHECK(bobcat_golay_short_decode_soft(
              &ctx, &tc, &rx, { gws_ptr, gws_bytes }, { tc_out, sizeof(tc_out) }, &tc_rep) == BOBCAT_OK);
    CHECK((tc_rep.verify.flags & BOBCAT_V_CLAMPED) == 0u);

    // Same check for batch path!
    bobcat_short_batch_result_t brep{};
    CHECK(bobcat_short_decode_batch(
              &ctx, &tc, &rx, 1u, { gws_ptr, 524288u }, { tc_out, sizeof(tc_out) }, &brep, nullptr, 0u) == BOBCAT_OK);
    CHECK((brep.verify.flags & BOBCAT_V_CLAMPED) == 0u);

    // 2. Stage a valid soft diagnostic in gws_ptr via a rejected RFID query decode
    bobcat_rfid_params_t rfid_p{};
    rfid_p.profile = BOBCAT_RFID_QUERY;
    alignas(64) int16_t zero22[22] = {};
    bobcat_rx_t rfid_rx{};
    rfid_rx.data = { zero22, 22u, 16u };
    rfid_rx.policy = &pol;
    uint8_t rfid_out[3]{};
    bobcat_soft_result_t rfid_rep{};
    CHECK(bobcat_rfid_decode(&ctx, &rfid_p, &rfid_rx, { gws_ptr, 16384u }, { rfid_out, 3u }, &rfid_rep) ==
          BOBCAT_ERR_REJECTED_UNVERIFIED);
    bobcat_soft_result_t saved_diag{};
    CHECK(bobcat_workspace_soft_diag({ gws_ptr, 16384u }, &saved_diag) == BOBCAT_OK);

    // B2-09a: RFID with undersized workspace 128 B (>= 64, < req_ws) must NOT clobber saved_diag!
    CHECK(bobcat_rfid_decode(&ctx, &rfid_p, &rfid_rx, { gws_ptr, 128u }, { rfid_out, 3u }, &rfid_rep) ==
          BOBCAT_ERR_WORKSPACE_TOO_SMALL);
    bobcat_soft_result_t check_diag{};
    CHECK(bobcat_workspace_soft_diag({ gws_ptr, 16384u }, &check_diag) == BOBCAT_OK);
    CHECK(std::memcmp(&saved_diag, &check_diag, sizeof(saved_diag)) == 0);

    // B2-09b: BLE with undersized workspace 128 B must NOT clobber saved_diag!
    bobcat_ble_params_t ble_p{};
    ble_p.spreading = 8u;
    ble_p.pdu_bits = 88u;
    ble_p.list = 8u;
    std::vector<int16_t> ble_llr(296u + 8u * (88u + 27u), 0);
    bobcat_rx_t ble_rx{};
    ble_rx.data = { ble_llr.data(), ble_llr.size(), 16u };
    ble_rx.policy = &pol;
    uint8_t ble_out[11]{};
    CHECK(bobcat_ble_decode(&ctx, &ble_p, &ble_rx, { gws_ptr, 128u }, { ble_out, sizeof(ble_out) }, &rfid_rep) ==
          BOBCAT_ERR_WORKSPACE_TOO_SMALL);
    CHECK(bobcat_workspace_soft_diag({ gws_ptr, 16384u }, &check_diag) == BOBCAT_OK);
    CHECK(std::memcmp(&saved_diag, &check_diag, sizeof(saved_diag)) == 0);

    // B2-07: VARA HF control with undersized workspace 128 B must NOT clobber saved_diag!
    bobcat_vara_hf_params_t vara_p{};
    vara_p.control = BOBCAT_CONTROL_WAVA;
    vara_p.k = 256u;
    vara_p.rate = BOBCAT_RATE_1_2;
    alignas(64) int16_t ctrl_llr[128] = {};
    bobcat_verify_policy_t vpol = pol;
    vpol.fa_bits = 24u;
    vpol.odds_bits = 20u;
    bobcat_rx_t ctrl_rx{};
    ctrl_rx.data = { ctrl_llr, 128u, 16u };
    ctrl_rx.policy = &vpol;
    bobcat_round_t rnd{};
    CHECK(bobcat_vara_hf_control_decode(&ctx, &vara_p, &ctrl_rx, { gws_ptr, 128u }, &rnd, &rfid_rep) ==
          BOBCAT_ERR_WORKSPACE_TOO_SMALL);
    CHECK(bobcat_workspace_soft_diag({ gws_ptr, 16384u }, &check_diag) == BOBCAT_OK);
    CHECK(std::memcmp(&saved_diag, &check_diag, sizeof(saved_diag)) == 0);

    // B2-08: P25 analytic batch with 13,576 looks and look_reports != nullptr in 524,288 B workspace
    // must fail preflight cleanly with BOBCAT_ERR_WORKSPACE_TOO_SMALL WITHOUT clobbering saved_diag!
    bobcat_golay_short_params_t p25{};
    p25.profile = BOBCAT_SHORT_P25_NID;
    p25.algorithm = BOBCAT_SHORT_ML;
        std::vector<int16_t> p25_llr(13576u * 64u, 0);
    std::vector<bobcat_short_look_t> lk_reps(13576u);
    bobcat_verify_policy_t p25_pol = pol;
    p25_pol.looks = 13576u;
    bobcat_rx_t p25_rx{};
    p25_rx.data = { p25_llr.data(), p25_llr.size(), 16u };
    p25_rx.policy = &p25_pol;
    uint8_t p25_out[2]{};
    CHECK(bobcat_short_decode_batch(
              &ctx, &p25, &p25_rx, 13576u, { gws_ptr, 524288u }, { p25_out, 2u },
              &brep, lk_reps.data(), 13576u) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);
    CHECK(bobcat_workspace_soft_diag({ gws_ptr, 524288u }, &check_diag) == BOBCAT_OK);
    CHECK(std::memcmp(&saved_diag, &check_diag, sizeof(saved_diag)) == 0);
}


// Carbon B2-02: C++20 PlanView::decode & PlanView::decode_soft reject max_batch > 1 plans cleanly with BOBCAT_ERR_INVALID_ARG.
void test_carbon_b2_02_cpp_plan_view_single_decode_rejects_multiword() {
    bobcat_rs1b_params_t p{};
    p.polynomial = 0x11Du;
    p.fcr = 0u;
    p.prim = 1u;
    p.n = 26u;
    p.k = 19u;
    p.basis = BOBCAT_BASIS_POLY;
    p.soft_mode = BOBCAT_RS_GMD_CHASE;

    const bobcat_plan_spec_t spec = bobcat_plan_for_rs1b(&p, 2u);
    size_t plan_bytes = 0u;
    CHECK(bobcat_plan_storage_bytes(&spec, &plan_bytes) == BOBCAT_OK);
    std::vector<std::byte> plan_raw(plan_bytes + 64u);
    std::byte *plan_ptr = reinterpret_cast<std::byte *>(
        (reinterpret_cast<uintptr_t>(plan_raw.data()) + 63u) & ~uintptr_t{63u});

    bobcat::soft_decision::Context cpp_ctx{};
    CHECK(bobcat::soft_decision::Context::create(&cpp_ctx) == BOBCAT_OK);
    bobcat::soft_decision::PlanView pv{};
    CHECK(bobcat::soft_decision::PlanView::init(cpp_ctx, spec, std::span<std::byte>(plan_ptr, plan_bytes), &pv) == BOBCAT_OK);

    std::vector<std::byte> ws_raw(pv.geometry().workspace_bytes + 64u);
    std::byte *ws_ptr = reinterpret_cast<std::byte *>(
        (reinterpret_cast<uintptr_t>(ws_raw.data()) + 63u) & ~uintptr_t{63u});
    bobcat::soft_decision::WorkspaceView wv{ std::span<std::byte>(ws_ptr, pv.geometry().workspace_bytes) };

    uint8_t rx_hard[52]{};
    uint8_t out_hard[52]{};
    const bobcat::soft_decision::HardOutcome ho = pv.decode(rx_hard, wv, out_hard);
    CHECK(ho.status == BOBCAT_ERR_INVALID_ARG);

    alignas(64) int16_t llrs[208]{};
    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.looks = 2u;
    bobcat_rx_t rx_one{};
    rx_one.data = { llrs, 208u, 16u };
    rx_one.policy = &pol;
    const bobcat::soft_decision::SoftOutcome so = pv.decode_soft(rx_one, wv, out_hard);
    CHECK(so.status == BOBCAT_ERR_INVALID_ARG);
}

} // namespace

int main() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    test_b2_02_osd_analytic_early_stop_sorted_fold(ctx);
    test_b2_04_rs1b_batch64_ribm_high_parity_l_deg_129();
    test_b2_05_viterbi_tail_biting_unextracted_better_no_false_tie(ctx);
    test_b2_07_08_09_31_diag_preservation_and_tc63_filler(ctx);
    test_carbon_b2_02_cpp_plan_view_single_decode_rejects_multiword();

    std::printf("test_round2_regressions: ALL PASS\n");
    return 0;
}
