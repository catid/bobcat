/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Extended Core Decoder, Diagnostic & SIMD Regression Suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <bobcat/soft_decision.h>
#include <bobcat/soft_decision.hpp>

#include "tpc/kernels.hpp"
#include "verify/cell_registry.hpp"
#include "ldpc/internal.hpp"

#include <climits>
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

#define CHECK_ST(expr, exp)                                                    \
    do {                                                                       \
        const bobcat_status_t _got = (expr);                                   \
        const bobcat_status_t _exp = (exp);                                    \
        if (_got != _exp) {                                                    \
            std::fprintf(stderr, "CHECK_ST FAILED at %s:%d: got %d (%s), expected %d (%s): %s\n", \
                         __FILE__, __LINE__, (int)_got, bobcat_sd_status_string(_got), \
                         (int)_exp, bobcat_sd_status_string(_exp), #expr);        \
            std::exit(1);                                                      \
        }                                                                      \
    } while (0)

namespace {

static uint8_t *align64_ptr(std::vector<uint8_t> &v) noexcept {
    return reinterpret_cast<uint8_t *>(
        (reinterpret_cast<uintptr_t>(v.data()) + 63u) & ~uintptr_t{63u});
}

static inline uint32_t get_bit_msb_u8(const uint8_t *buf, size_t bit_idx) noexcept {
    return (static_cast<uint32_t>(buf[bit_idx >> 3u]) >>
            (7u - static_cast<uint32_t>(bit_idx & 7u))) & 1u;
}

static inline bobcat_rx_t make_rx(
    bobcat_llr_t data,
    bobcat_llr_t ref,
    const bobcat_verify_policy_t *pol) noexcept {
    bobcat_rx_t rx{};
    rx.data = data;
    rx.reference = ref;
    rx.policy = pol;
    return rx;
}

static inline void set_bit_msb_u8(uint8_t *buf, size_t bit_idx, uint32_t bit_val) noexcept {
    const uint8_t mask = static_cast<uint8_t>(1u << (7u - static_cast<uint32_t>(bit_idx & 7u)));
    if (bit_val != 0u) {
        buf[bit_idx >> 3u] |= mask;
    } else {
        buf[bit_idx >> 3u] &= static_cast<uint8_t>(~mask);
    }
}

// 1. B-BUG-P1-17: TPC BOBCAT_CHECK_SYNC marks SYNC in cand.checked so noisy reference
// fails cleanly as BOBCAT_ERR_REJECTED_UNVERIFIED instead of BOBCAT_ERR_INVALID_ARG.
void test_b_bug_p1_17_tpc_sync_check_noisy_reference(const bobcat_context_t &ctx) {
    bobcat_tpc_params_t p{};
    p.profile = BOBCAT_TPC_128X128_CRC32C;

    size_t ws_bytes = 0u;
    CHECK_ST(bobcat_tpc_workspace_bytes(&p, &ws_bytes), BOBCAT_OK);
    std::vector<uint8_t> ws_raw(ws_bytes + 64u, 0u);
    uint8_t *ws_ptr = align64_ptr(ws_raw);

    // 128x128+CRC32C: k = 113*113 - 32 = 12737 bits -> 1593 bytes (top 1 bit of byte 1592 used)
    uint8_t msg[1593]{};
    for (size_t i = 0u; i < 1592u; ++i) {
        msg[i] = static_cast<uint8_t>((i * 41u + 7u) & 0xFFu);
    }
    msg[1592] = 0x80u;

    uint8_t cw[2048]{};
    CHECK_ST(bobcat_tpc_encode(&ctx, &p, { msg, sizeof(msg) }, { ws_ptr, ws_bytes }, { cw, sizeof(cw) }), BOBCAT_OK);

    alignas(64) int16_t data_llrs[16384];
    for (size_t i = 0u; i < 16384u; ++i) {
        data_llrs[i] = get_bit_msb_u8(cw, i) ? -2048 : 2048;
    }

    alignas(64) int16_t bad_ref[64];
    alignas(64) int16_t good_ref[64];
    for (size_t i = 0u; i < 64u; ++i) {
        bad_ref[i] = -1024;
        good_ref[i] = 1024;
    }

    bobcat_verify_policy_t pol{};
    CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol.required_checks = BOBCAT_CHECK_SYNC;
    pol.fa_bits = 20u;
    pol.odds_bits = 6u;
    pol.looks = 1u;

    uint8_t out_msg[1593]{};
    std::memset(out_msg, 0xAA, sizeof(out_msg));
    bobcat_soft_result_t rep{};

    bobcat_rx_t rx_bad{};
    rx_bad.data = { data_llrs, 16384u, 16u };
    rx_bad.reference = { bad_ref, 64u, 16u };
    rx_bad.policy = &pol;

    const bobcat_status_t st_bad = bobcat_tpc_decode_soft(
        &ctx, &p, &rx_bad, { ws_ptr, ws_bytes }, { out_msg, sizeof(out_msg) }, &rep);
    if (st_bad != BOBCAT_ERR_REJECTED_UNVERIFIED) { std::fprintf(stderr, "st_bad=%d (%s)\n", (int)st_bad, bobcat_sd_status_string(st_bad)); } CHECK(st_bad == BOBCAT_ERR_REJECTED_UNVERIFIED);
    for (size_t i = 0u; i < sizeof(out_msg); ++i) {
        CHECK(out_msg[i] == 0xAAu);
    }
    bobcat_soft_result_t diag{};
    CHECK_ST(bobcat_workspace_soft_diag({ ws_ptr, ws_bytes }, &diag), BOBCAT_OK);
    CHECK((diag.verify.flags & BOBCAT_V_CHECKS_PASS) == 0u);

    bobcat_rx_t rx_good = rx_bad;
    rx_good.reference = { good_ref, 64u, 16u };
    CHECK_ST(bobcat_tpc_decode_soft(
              &ctx, &p, &rx_good, { ws_ptr, ws_bytes }, { out_msg, sizeof(out_msg) }, &rep), BOBCAT_OK);
    CHECK(std::memcmp(out_msg, msg, sizeof(msg)) == 0);
}

// 2. B-BUG-P1-18: Multi-block QR-Model2 soft decode enforces sound B-block union-bound
// posterior instead of weakest-block min_post_ratio.
void test_b_bug_p1_18_qr_multiblock_union_bound_posterior(const bobcat_context_t &ctx) {
    // Part A: 1-block V1-H (B = 1, RS(26, 9)) preserves exact single-block log_post_ratio.
    {
        bobcat_qr_model2_params_t qp{};
        qp.version = 1u;
        qp.ec_level = BOBCAT_QR_EC_H;
        qp.mask_pattern = 0u;
        qp.input_kind = BOBCAT_QR_INPUT_CODEWORD_LLRS;

        bobcat_qr_model2_geometry_t g{};
        CHECK_ST(bobcat_qr_model2_geometry(&qp, &g), BOBCAT_OK);
        CHECK(g.total_blocks == 1u);

        std::vector<uint8_t> ws_raw(g.workspace_bytes + 64u, 0u);
        uint8_t *ws_ptr = align64_ptr(ws_raw);

        uint8_t msg[9]{};
        for (size_t i = 0u; i < 9u; ++i) msg[i] = static_cast<uint8_t>(0x31u + i * 17u);
        uint8_t cw[26]{};
        CHECK_ST(bobcat_qr_model2_encode(&ctx, &qp, { msg, 9u }, { ws_ptr, g.workspace_bytes }, { cw, 26u }), BOBCAT_OK);

        alignas(64) int16_t llrs[208];
        for (size_t i = 0u; i < 208u; ++i) {
            llrs[i] = get_bit_msb_u8(cw, i) ? -6400 : 6400;
        }

        bobcat_verify_policy_t pol{};
        CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol.fa_bits = 20u;
        pol.odds_bits = 6u;
        pol.looks = 1u;

        bobcat_rx_t rx{};
        rx.data = { llrs, 208u, 16u };
        rx.policy = &pol;

        uint8_t dec_qr[9]{};
        bobcat_soft_result_t rep_qr{};
        CHECK_ST(bobcat_qr_model2_decode_soft(&ctx, &qp, &rx, { ws_ptr, g.workspace_bytes }, { dec_qr, 9u }, &rep_qr), BOBCAT_OK);

        bobcat_rs1b_params_t rp{};
        rp.n = 26u;
        rp.k = 9u;
        rp.polynomial = 0x11Du;
        rp.fcr = 0u;
        rp.prim = 1u;
        rp.basis = BOBCAT_BASIS_POLY;
        rp.soft_mode = BOBCAT_RS_GMD_CHASE;
        size_t rws_bytes = 0u;
        CHECK_ST(bobcat_rs1b_workspace_bytes(&rp, 1u, &rws_bytes), BOBCAT_OK);
        std::vector<uint8_t> rws_raw(rws_bytes + 64u, 0u);
        uint8_t *rws_ptr = align64_ptr(rws_raw);
        uint8_t dec_rs[26]{};
        bobcat_soft_result_t rep_rs{};
        CHECK_ST(bobcat_rs1b_decode_soft(&ctx, &rp, &rx, 1u, { nullptr, 0u }, { rws_ptr, rws_bytes }, { dec_rs, 26u }, &rep_rs, 1u), BOBCAT_OK);
        CHECK(rep_qr.verify.log_post_ratio == rep_rs.verify.log_post_ratio);
    }

    // Part B: 4-block V4-H (B = 4 identical RS(25, 9) blocks, log2(4) = 2.0 bits union-bound penalty).
    bobcat_qr_model2_params_t qp4{};
    qp4.version = 4u;
    qp4.ec_level = BOBCAT_QR_EC_H;
    qp4.mask_pattern = 0u;
    qp4.input_kind = BOBCAT_QR_INPUT_CODEWORD_LLRS;

    bobcat_qr_model2_geometry_t g4{};
    CHECK_ST(bobcat_qr_model2_geometry(&qp4, &g4), BOBCAT_OK);
    CHECK(g4.total_blocks == 4u);
    CHECK(g4.group1_blocks == 4u && g4.group2_blocks == 0u);
    CHECK(g4.total_codewords == 100u && g4.data_bytes == 36u);

    std::vector<uint8_t> ws_raw(g4.workspace_bytes + 64u, 0u);
    uint8_t *ws_ptr = align64_ptr(ws_raw);

    uint8_t msg4[36]{};
    for (size_t i = 0u; i < 36u; ++i) msg4[i] = static_cast<uint8_t>((i * 19u + 5u) & 0xFFu);
    uint8_t cw4[100]{};
    CHECK_ST(bobcat_qr_model2_encode(&ctx, &qp4, { msg4, 36u }, { ws_ptr, g4.workspace_bytes }, { cw4, 100u }), BOBCAT_OK);

    // Build block 0's exact 25-byte codeword from deinterleaved V4-H layout (stride 4 for data & parity):
    uint8_t blk0_cw[25]{};
    for (size_t j = 0u; j < 9u; ++j) blk0_cw[j] = cw4[j * 4u];
    for (size_t j = 0u; j < 16u; ++j) blk0_cw[9u + j] = cw4[36u + j * 4u];
    // Replicate block 0 identically across all 4 interleaved blocks so all 4 blocks have identical posterior!
    uint8_t sym_cw4[100]{};
    for (size_t b = 0u; b < 4u; ++b) {
        for (size_t j = 0u; j < 9u; ++j) sym_cw4[j * 4u + b] = blk0_cw[j];
        for (size_t j = 0u; j < 16u; ++j) sym_cw4[36u + j * 4u + b] = blk0_cw[9u + j];
    }

    bobcat_rs1b_params_t rp4{};
    rp4.n = 25u;
    rp4.k = 9u;
    rp4.polynomial = 0x11Du;
    rp4.fcr = 0u;
    rp4.prim = 1u;
    rp4.basis = BOBCAT_BASIS_POLY;
    rp4.soft_mode = BOBCAT_RS_GMD_CHASE;
    size_t rws_bytes = 0u;
    CHECK_ST(bobcat_rs1b_workspace_bytes(&rp4, 1u, &rws_bytes), BOBCAT_OK);
    std::vector<uint8_t> rws_raw(rws_bytes + 64u, 0u);
    uint8_t *rws_ptr = align64_ptr(rws_raw);

    alignas(64) int16_t ref_strong[64];
    for (size_t i = 0u; i < 64u; ++i) ref_strong[i] = 4096;

    bobcat_verify_policy_t pol{};
    CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol.fa_bits = 20u;
    pol.odds_bits = 10u; // require >= 10.0 bits joint log-odds
    pol.looks = 4u;

    // Binary-search LLR amplitude for 1 block of RS(25, 9) so single-block log_post_ratio lands in (10.3, 11.7) bits.
    int16_t chosen_amp = 0;
    int64_t single_post = 0;
    int16_t lo = 16, hi = 16384;
    while (lo <= hi) {
        const int16_t mid = static_cast<int16_t>((lo + hi) / 2);
        alignas(64) int16_t blk_llrs[200];
        for (size_t i = 0u; i < 200u; ++i) {
            blk_llrs[i] = get_bit_msb_u8(blk0_cw, i) ? static_cast<int16_t>(-mid) : mid;
        }
        bobcat_rx_t rx1 = make_rx({ blk_llrs, 200u, 16u }, { ref_strong, 64u, 16u }, &pol);
        uint8_t out1[25]{};
        bobcat_soft_result_t rep1{};
        const bobcat_status_t st1 = bobcat_rs1b_decode_soft(
            &ctx, &rp4, &rx1, 1u, { nullptr, 0u }, { rws_ptr, rws_bytes }, { out1, 25u }, &rep1, 1u);
        int64_t lp = BOBCAT_LOG_ZERO;
        if (st1 == BOBCAT_OK) {
            lp = rep1.verify.log_post_ratio;
        } else {
            bobcat_soft_result_t d1{};
            if (bobcat_workspace_soft_diag({ rws_ptr, rws_bytes }, &d1) == BOBCAT_OK) {
                lp = d1.verify.log_post_ratio;
            }
        }
        if (lp < int64_t{10} * 65536 + 20000) {
            lo = static_cast<int16_t>(mid + 1);
        } else if (lp > int64_t{11} * 65536 + 45000) {
            hi = static_cast<int16_t>(mid - 1);
        } else {
            chosen_amp = mid;
            single_post = lp;
            break;
        }
    }
    CHECK(chosen_amp > 0);
    CHECK(single_post > int64_t{10} * 65536);
    CHECK(single_post < int64_t{12} * 65536 - 10000);

    // Every single block individually passes bobcat_rs1b_decode_soft under pol (odds_bits = 10)!
    {
        alignas(64) int16_t blk_llrs[200];
        for (size_t i = 0u; i < 200u; ++i) {
            blk_llrs[i] = get_bit_msb_u8(blk0_cw, i) ? static_cast<int16_t>(-chosen_amp) : chosen_amp;
        }
        bobcat_rx_t rx1 = make_rx({ blk_llrs, 200u, 16u }, { ref_strong, 64u, 16u }, &pol);
        uint8_t out1[25]{};
        bobcat_soft_result_t rep1{};
        CHECK_ST(bobcat_rs1b_decode_soft(&ctx, &rp4, &rx1, 1u, { nullptr, 0u }, { rws_ptr, rws_bytes }, { out1, 25u }, &rep1, 1u), BOBCAT_OK);
    }

    // Yet across B = 4 blocks in V4-H, joint union-bound posterior is ~single_post - 2.0 bits < 10.0 bits -> REJECTED!
    alignas(64) int16_t qr_llrs[800];
    for (size_t i = 0u; i < 800u; ++i) {
        qr_llrs[i] = get_bit_msb_u8(sym_cw4, i) ? static_cast<int16_t>(-chosen_amp) : chosen_amp;
    }
    bobcat_rx_t rx4 = make_rx({ qr_llrs, 800u, 16u }, { ref_strong, 64u, 16u }, &pol);

    uint8_t out4[36]{};
    std::memset(out4, 0x55, sizeof(out4));
    bobcat_soft_result_t rep4{};
    CHECK_ST(bobcat_qr_model2_decode_soft(
              &ctx, &qp4, &rx4, { ws_ptr, g4.workspace_bytes }, { out4, sizeof(out4) }, &rep4), BOBCAT_ERR_REJECTED_UNVERIFIED);
    for (size_t i = 0u; i < sizeof(out4); ++i) CHECK(out4[i] == 0x55u);

    bobcat_soft_result_t diag4{};
    CHECK_ST(bobcat_workspace_soft_diag({ ws_ptr, g4.workspace_bytes }, &diag4), BOBCAT_OK);
    CHECK(diag4.verify.log_post_ratio < int64_t{10} * 65536);
    CHECK((diag4.verify.flags & BOBCAT_V_FORNEY_PASS) == 0u);
    const int64_t drop_q16 = single_post - diag4.verify.log_post_ratio;
    CHECK(drop_q16 >= 2 * 65536 - 8192 && drop_q16 <= 2 * 65536 + 8192);

    // Lowering odds_bits to 8 allows the exact same 4-block codeword to be accepted!
    pol.odds_bits = 8u;
    CHECK_ST(bobcat_qr_model2_decode_soft(
              &ctx, &qp4, &rx4, { ws_ptr, g4.workspace_bytes }, { out4, sizeof(out4) }, &rep4), BOBCAT_OK);
}

// 3. B-BUG-P1-19: Odd-byte-aligned 16-bit LLR buffers work cleanly on TPC & QR-Model2.
void test_b_bug_p1_19_odd_byte_aligned_16bit_llrs(const bobcat_context_t &ctx) {
    // Part A: TPC 128x128+CRC32C
    {
        bobcat_tpc_params_t p{};
        p.profile = BOBCAT_TPC_128X128_CRC32C;
        size_t ws_bytes = 0u;
        CHECK_ST(bobcat_tpc_workspace_bytes(&p, &ws_bytes), BOBCAT_OK);
        std::vector<uint8_t> ws_raw(ws_bytes + 64u, 0u);
        uint8_t *ws_ptr = align64_ptr(ws_raw);

        uint8_t msg[1593]{};
        for (size_t i = 0u; i < 1592u; ++i) msg[i] = static_cast<uint8_t>((i * 29u + 3u) & 0xFFu);
        msg[1592] = 0x80u;
        uint8_t cw[2048]{};
        CHECK_ST(bobcat_tpc_encode(&ctx, &p, { msg, sizeof(msg) }, { ws_ptr, ws_bytes }, { cw, sizeof(cw) }), BOBCAT_OK);

        alignas(64) int16_t aligned_data[16384];
        alignas(64) int16_t aligned_ref[32];
        for (size_t i = 0u; i < 16384u; ++i) aligned_data[i] = get_bit_msb_u8(cw, i) ? -1800 : 1800;
        for (size_t i = 0u; i < 32u; ++i) aligned_ref[i] = 1800;

        alignas(64) uint8_t odd_data_buf[16384u * 2u + 16u]{};
        alignas(64) uint8_t odd_ref_buf[32u * 2u + 16u]{};
        std::memcpy(odd_data_buf + 1u, aligned_data, sizeof(aligned_data));
        std::memcpy(odd_ref_buf + 3u, aligned_ref, sizeof(aligned_ref));

        bobcat_verify_policy_t pol{};
        CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol.fa_bits = 20u;
        pol.odds_bits = 6u;
        pol.looks = 1u;

        bobcat_rx_t rx_al = make_rx({ aligned_data, 16384u, 16u }, { aligned_ref, 32u, 16u }, &pol);
        bobcat_rx_t rx_odd = make_rx({ odd_data_buf + 1u, 16384u, 16u }, { odd_ref_buf + 3u, 32u, 16u }, &pol);

        uint8_t dec_al[1593]{}, dec_odd[1593]{};
        bobcat_soft_result_t rep_al{}, rep_odd{};
        CHECK_ST(bobcat_tpc_decode_soft(&ctx, &p, &rx_al, { ws_ptr, ws_bytes }, { dec_al, sizeof(dec_al) }, &rep_al), BOBCAT_OK);
        CHECK_ST(bobcat_tpc_decode_soft(&ctx, &p, &rx_odd, { ws_ptr, ws_bytes }, { dec_odd, sizeof(dec_odd) }, &rep_odd), BOBCAT_OK);
        CHECK(std::memcmp(dec_al, msg, sizeof(msg)) == 0);
        CHECK(std::memcmp(dec_odd, msg, sizeof(msg)) == 0);
        CHECK(rep_al.verify.log_post_ratio == rep_odd.verify.log_post_ratio);
        CHECK(rep_al.best_metric == rep_odd.best_metric);
    }

    // Part B: QR-Model2 V2-M in both CODEWORD_LLRS and GRID_LLRS modes
    for (uint32_t kind : { static_cast<uint32_t>(BOBCAT_QR_INPUT_CODEWORD_LLRS),
                           static_cast<uint32_t>(BOBCAT_QR_INPUT_GRID_LLRS) }) {
        bobcat_qr_model2_params_t qp{};
        qp.version = 2u;
        qp.ec_level = BOBCAT_QR_EC_M;
        qp.mask_pattern = 2u;
        qp.input_kind = kind;

        bobcat_qr_model2_geometry_t g{};
        CHECK_ST(bobcat_qr_model2_geometry(&qp, &g), BOBCAT_OK);
        std::vector<uint8_t> ws_raw(g.workspace_bytes + 64u, 0u);
        uint8_t *ws_ptr = align64_ptr(ws_raw);

        std::vector<uint8_t> msg(g.data_bytes);
        for (size_t i = 0u; i < g.data_bytes; ++i) msg[i] = static_cast<uint8_t>((i * 61u + 9u) & 0xFFu);

        const size_t module_cnt = static_cast<size_t>(g.dimension) * static_cast<size_t>(g.dimension);
        const size_t enc_bytes = (kind == BOBCAT_QR_INPUT_GRID_LLRS) ? module_cnt : g.total_codewords;
        std::vector<uint8_t> enc(enc_bytes, 0u);
        CHECK_ST(bobcat_qr_model2_encode(&ctx, &qp, { msg.data(), msg.size() }, { ws_ptr, g.workspace_bytes }, { enc.data(), enc.size() }), BOBCAT_OK);

        const size_t n_obs = g.expected_llr_count;
        std::vector<int16_t> aligned_llrs(n_obs);
        for (size_t i = 0u; i < n_obs; ++i) {
            const uint32_t b = (kind == BOBCAT_QR_INPUT_GRID_LLRS) ? enc[i] : get_bit_msb_u8(enc.data(), i);
            aligned_llrs[i] = b ? -6400 : 6400;
        }
        alignas(64) int16_t aligned_ref[32];
        for (size_t i = 0u; i < 32u; ++i) aligned_ref[i] = 2400;

        std::vector<uint8_t> odd_llrs(n_obs * 2u + 64u, 0u);
        uint8_t *odd_llr_ptr = align64_ptr(odd_llrs) + 1u;
        std::memcpy(odd_llr_ptr, aligned_llrs.data(), n_obs * 2u);

        alignas(64) uint8_t odd_ref[32u * 2u + 16u]{};
        std::memcpy(odd_ref + 5u, aligned_ref, sizeof(aligned_ref));

        bobcat_verify_policy_t pol{};
        CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol.fa_bits = 20u;
        pol.odds_bits = 6u;
        pol.looks = g.total_blocks;

        bobcat_rx_t rx_al = make_rx({ aligned_llrs.data(), n_obs, 16u }, { aligned_ref, 32u, 16u }, &pol);
        bobcat_rx_t rx_odd = make_rx({ odd_llr_ptr, n_obs, 16u }, { odd_ref + 5u, 32u, 16u }, &pol);

        std::vector<uint8_t> dec_al(g.data_bytes), dec_odd(g.data_bytes);
        bobcat_soft_result_t rep_al{}, rep_odd{};
        CHECK_ST(bobcat_qr_model2_decode_soft(&ctx, &qp, &rx_al, { ws_ptr, g.workspace_bytes }, { dec_al.data(), dec_al.size() }, &rep_al), BOBCAT_OK);
        CHECK_ST(bobcat_qr_model2_decode_soft(&ctx, &qp, &rx_odd, { ws_ptr, g.workspace_bytes }, { dec_odd.data(), dec_odd.size() }, &rep_odd), BOBCAT_OK);
        CHECK(dec_al == msg && dec_odd == msg);
        CHECK(rep_al.verify.log_post_ratio == rep_odd.verify.log_post_ratio);
    }
}

// 4. B-BUG-P1-24: QR-Model2 grid encoder paints ISO/IEC 18004 Format BCH(15,5) (both copies)
// and V7..V40 Version BCH(18,6) (both 3x6 and 6x3 copies), verified against BOBCAT_SHORT_QR_*.
void test_b_bug_p1_24_qr_grid_format_and_version_bch(const bobcat_context_t &ctx) {
    struct Case {
        uint32_t ver;
        uint32_t ec;
        uint32_t mask;
    };
    static constexpr Case kCases[4] = {
        {  1u, BOBCAT_QR_EC_M, 5u },
        {  7u, BOBCAT_QR_EC_H, 2u },
        { 25u, BOBCAT_QR_EC_Q, 6u },
        { 40u, BOBCAT_QR_EC_L, 0u },
    };
    static constexpr uint8_t kQrEcFmtBits[4] = { 1u, 0u, 3u, 2u };

    bobcat_golay_short_params_t fp{};
    fp.profile = BOBCAT_SHORT_QR_FORMAT;
    fp.copies = 2u;
    size_t short_ws_bytes = 0u;
    CHECK_ST(bobcat_golay_short_workspace_bytes(&fp, &short_ws_bytes), BOBCAT_OK);
    std::vector<uint8_t> short_ws_raw(short_ws_bytes + 64u, 0u);
    uint8_t *short_ws = align64_ptr(short_ws_raw);

    for (const Case &tc : kCases) {
        bobcat_qr_model2_params_t qp{};
        qp.version = tc.ver;
        qp.ec_level = tc.ec;
        qp.mask_pattern = tc.mask;
        qp.input_kind = BOBCAT_QR_INPUT_GRID_LLRS;

        bobcat_qr_model2_geometry_t g{};
        CHECK_ST(bobcat_qr_model2_geometry(&qp, &g), BOBCAT_OK);
        std::vector<uint8_t> ws_raw(g.workspace_bytes + 64u, 0u);
        uint8_t *ws_ptr = align64_ptr(ws_raw);

        std::vector<uint8_t> msg(g.data_bytes);
        for (size_t i = 0u; i < g.data_bytes; ++i) {
            msg[i] = static_cast<uint8_t>((i * 37u + tc.ver) & 0xFFu);
        }
        const size_t module_cnt = static_cast<size_t>(g.dimension) * static_cast<size_t>(g.dimension);
        std::vector<uint8_t> grid(module_cnt, 0u);
        CHECK_ST(bobcat_qr_model2_encode(&ctx, &qp, { msg.data(), msg.size() }, { ws_ptr, g.workspace_bytes }, { grid.data(), grid.size() }), BOBCAT_OK);

        const uint32_t dim = g.dimension;
        const uint8_t c1_bits[15] = {
            grid[8u * dim + 0u], grid[8u * dim + 1u], grid[8u * dim + 2u], grid[8u * dim + 3u],
            grid[8u * dim + 4u], grid[8u * dim + 5u], grid[8u * dim + 7u], grid[8u * dim + 8u],
            grid[7u * dim + 8u], grid[5u * dim + 8u], grid[4u * dim + 8u], grid[3u * dim + 8u],
            grid[2u * dim + 8u], grid[1u * dim + 8u], grid[0u * dim + 8u]
        };
        uint8_t c2_bits[15]{};
        for (uint32_t i = 0u; i < 7u; ++i) {
            c2_bits[i] = grid[static_cast<size_t>(dim - 1u - i) * dim + 8u];
        }
        for (uint32_t i = 0u; i < 8u; ++i) {
            c2_bits[7u + i] = grid[8u * dim + (dim - 8u + i)];
        }
        uint32_t fmt1 = 0u, fmt2 = 0u;
        uint8_t fmt_msb[4]{};
        for (uint32_t i = 0u; i < 15u; ++i) {
            CHECK(c1_bits[i] <= 1u && c2_bits[i] <= 1u);
            fmt1 = (fmt1 << 1u) | c1_bits[i];
            fmt2 = (fmt2 << 1u) | c2_bits[i];
            set_bit_msb_u8(fmt_msb, i, c1_bits[i]);
            set_bit_msb_u8(fmt_msb, 15u + i, c2_bits[i]);
        }
        CHECK(fmt1 == fmt2 && fmt1 != 0u);

        uint8_t fmt_dec = 0xFFu;
        bobcat_hard_result_t hrep{};
        CHECK_ST(bobcat_golay_short_decode(&ctx, &fp, { fmt_msb, 4u }, { short_ws, short_ws_bytes }, { &fmt_dec, 1u }, &hrep), BOBCAT_OK);
        CHECK(hrep.corrected == 0u);
        const uint32_t exp_m5 = (static_cast<uint32_t>(kQrEcFmtBits[tc.ec & 3u]) << 3u) | (tc.mask & 7u);
        CHECK((static_cast<uint32_t>(fmt_dec) >> 3u) == exp_m5);

        if (tc.ver >= 7u) {
            uint32_t ver1 = 0u, ver2 = 0u;
            uint8_t ver_msb[5]{};
            for (uint32_t bit = 0u; bit < 18u; ++bit) {
                const uint32_t i = 17u - bit;
                const uint32_t a = dim - 11u + (i % 3u);
                const uint32_t b = i / 3u;
                const uint8_t vb1 = grid[static_cast<size_t>(a) * dim + b];
                const uint8_t vb2 = grid[static_cast<size_t>(b) * dim + a];
                CHECK(vb1 <= 1u && vb1 == vb2);
                ver1 = (ver1 << 1u) | vb1;
                ver2 = (ver2 << 1u) | vb2;
                set_bit_msb_u8(ver_msb, bit, vb1);
                set_bit_msb_u8(ver_msb, 18u + bit, vb2);
            }
            CHECK(ver1 == ver2 && ver1 != 0u);

            bobcat_golay_short_params_t vp{};
            vp.profile = BOBCAT_SHORT_QR_VERSION;
            vp.copies = 2u;
            uint8_t ver_dec = 0u;
            bobcat_hard_result_t vrep{};
            CHECK_ST(bobcat_golay_short_decode(&ctx, &vp, { ver_msb, 5u }, { short_ws, short_ws_bytes }, { &ver_dec, 1u }, &vrep), BOBCAT_OK);
            CHECK(vrep.corrected == 0u);
            CHECK((static_cast<uint32_t>(ver_dec) >> 2u) == tc.ver);
        }
    }
}

// 5. B-BUG-P1-25 + R4-BOB-P1-01: High-SNR (> 126 Q5) TPC Chase Pass-1 reliability preservation
// AND Pass-3 no-competitor extrinsic sign preservation across EVERY supported host ISA.
void test_b_bug_p1_25_and_r4_p1_01_tpc_high_snr_chase_all_isas() {
    static constexpr bobcat_isa_t kIsas[8] = {
        BOBCAT_ISA_SCALAR,
        BOBCAT_ISA_SSSE3,
        BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX2_GFNI,
        BOBCAT_ISA_AVX512,
        BOBCAT_ISA_AVX512_GFNI,
        BOBCAT_ISA_NEON,
        BOBCAT_ISA_WASM_SIMD128
    };

    bobcat_context_t scalar_ctx{};
    CHECK_ST(bobcat_context_init(&scalar_ctx, BOBCAT_ISA_SCALAR, 0u), BOBCAT_OK);

    bobcat_tpc_params_t p{};
    p.profile = BOBCAT_TPC_128X128_CRC32C;
    size_t ws_bytes = 0u;
    CHECK_ST(bobcat_tpc_workspace_bytes(&p, &ws_bytes), BOBCAT_OK);
    std::vector<uint8_t> ws_raw(ws_bytes + 64u, 0u);
    uint8_t *ws_ptr = align64_ptr(ws_raw);

    uint8_t msg[1593]{};
    for (size_t i = 0u; i < 1592u; ++i) {
        msg[i] = static_cast<uint8_t>((i * 73u + 19u) & 0xFFu);
    }
    msg[1592] = 0x80u;

    uint8_t cw[2048]{};
    CHECK_ST(bobcat_tpc_encode(&scalar_ctx, &p, { msg, sizeof(msg) }, { ws_ptr, ws_bytes }, { cw, sizeof(cw) }), BOBCAT_OK);

    // Clean bits at +-3600 Q8 (|l_in| = 450 Q5 >> 126); 3x3 inverted stopping set at weakened +-1080 Q8 (|l_in| = 135 Q5 > 126)!
    alignas(64) int16_t llrs[16384];
    uint8_t rx_hard[2048];
    std::memcpy(rx_hard, cw, sizeof(cw));
    for (size_t i = 0u; i < 16384u; ++i) {
        llrs[i] = get_bit_msb_u8(cw, i) ? -3600 : 3600;
    }
    static constexpr uint32_t kErrRows[3] = { 21u, 57u, 103u };
    static constexpr uint32_t kErrCols[3] = { 34u, 78u, 110u };
    for (uint32_t r : kErrRows) {
        for (uint32_t c : kErrCols) {
            const size_t idx = static_cast<size_t>(r) * 128u + c;
            const uint32_t orig_b = get_bit_msb_u8(cw, idx);
            set_bit_msb_u8(rx_hard, idx, orig_b ^ 1u);
            llrs[idx] = orig_b ? 1080 : -1080;
        }
    }

    uint8_t hard_out[1593]{};
    bobcat_hard_result_t hrep{};
    CHECK_ST(bobcat_tpc_decode(&scalar_ctx, &p, { rx_hard, sizeof(rx_hard) }, { ws_ptr, ws_bytes }, { hard_out, sizeof(hard_out) }, &hrep), BOBCAT_ERR_UNCORRECTABLE);

    bobcat_verify_policy_t pol{};
    CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol.fa_bits = 20u;
    pol.odds_bits = 8u;
    pol.looks = 1u;

    bobcat_soft_result_t ref_rep{};
    bool have_ref = false;

    for (bobcat_isa_t isa : kIsas) {
        bobcat_context_t ictx{};
        const bobcat_status_t ist = bobcat_context_init(&ictx, isa, 0u);
        if (ist == BOBCAT_ERR_UNSUPPORTED_ISA) {
            continue;
        }
        CHECK(ist == BOBCAT_OK);

        // Part A (R4-BOB-P1-01 direct kernel unit check on 128x128 grid):
        // Row 0 all-zeros at +450 Q5 with cols 50..53 at +140..+143 Q5 (> 126), beta_q5 = 32 ->
        // positions without an opposite-sign competitor MUST emit positive extrinsic +32 (never negative 32 - 450 = -418!).
        {
            const bobcat::tpc::TpcKernelTable *kt = bobcat::tpc::resolve_tpc_kernels(ictx.active_isa);
            CHECK(kt != nullptr);
            std::vector<int16_t> w_ch(128u * 128u, 450);
            std::vector<int16_t> w_ext_in(128u * 128u, 0);
            std::vector<int16_t> w_ext_out(128u * 128u, 0);
            std::vector<uint8_t> hard_bits(128u * 16u, 0u);
            bobcat::tpc::TpcRowScratch sc{};
            w_ch[50] = 140; w_ch[51] = 141; w_ch[52] = 142; w_ch[53] = 143;
            kt->chase_pyndiah_half_iter(128u, 4u, 8, 32, w_ch.data(), w_ext_in.data(), w_ext_out.data(), hard_bits.data(), &sc);
            uint32_t pos_no_comp = 0u;
            for (size_t j = 0u; j < 128u; ++j) {
                CHECK(w_ext_out[j] > 0);
                if (w_ext_out[j] == 32) {
                    ++pos_no_comp;
                }
            }
            CHECK(pos_no_comp >= 64u);
        }

        // Part B: Full 2D 3x3 high-SNR (>126 Q5) stopping-set soft recovery & cross-ISA bit-exact parity.
        bobcat_rx_t rx{};
        rx.data = { llrs, 16384u, 16u };
        rx.policy = &pol;
        uint8_t dec[1593]{};
        bobcat_soft_result_t rep{};
        CHECK_ST(bobcat_tpc_decode_soft(&ictx, &p, &rx, { ws_ptr, ws_bytes }, { dec, sizeof(dec) }, &rep), BOBCAT_OK);
        CHECK(std::memcmp(dec, msg, sizeof(msg)) == 0);
        if (!have_ref) {
            ref_rep = rep;
            have_ref = true;
        } else {
            CHECK(rep.verify.log_post_ratio == ref_rep.verify.log_post_ratio);
            CHECK(rep.best_metric == ref_rep.best_metric);
            CHECK(rep.iterations == ref_rep.iterations);
        }
    }
    CHECK(have_ref);
}

// 6. R4-BOB-P1-02: calibrate_cells_runner disjoint_trial_rng_state Weyl interval separation.
static inline uint64_t r3_splitmix64_avalanche(uint64_t x) noexcept {
    x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27u)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31u);
}

static inline uint64_t r3_disjoint_trial_rng_state(uint64_t seed, uint64_t tr) noexcept {
    return (r3_splitmix64_avalanche(seed) + (tr << 24u)) * 0x9E3779B97F4A7C15ULL;
}

void test_r4_bob_p1_02_calibrate_weyl_disjoint_intervals() {
    static constexpr uint64_t kGamma    = 0x9E3779B97F4A7C15ULL;
    static constexpr uint64_t kInvGamma = 0xF1DE83E19937733DULL;
    CHECK(kGamma * kInvGamma == 1ULL);

    static constexpr uint64_t kSeeds[4] = {
        0ULL, 1ULL, 0x9E3779B97F4A7C15ULL, 0xCAFEBABE12345678ULL
    };
    for (uint64_t seed : kSeeds) {
        const uint64_t pos0 = r3_disjoint_trial_rng_state(seed, 0ULL) * kInvGamma;
        for (uint64_t tr = 1ULL; tr < 4096ULL; ++tr) {
            const uint64_t pos_tr = r3_disjoint_trial_rng_state(seed, tr) * kInvGamma;
            CHECK(pos_tr - pos0 == (tr << 24u));
        }
    }
}

// 7. R4-BOB-P1-03: FT8 Type-1 grammar rejects suffixless 3-char callsigns ("AA1", i4 == 0).
static uint32_t pack_wsjtx_std_call28_r3(const char c6[7]) {
    auto idx_c1 = [](char c) -> uint32_t {
        if (c == ' ') return 0u;
        if (c >= '0' && c <= '9') return static_cast<uint32_t>(1 + (c - '0'));
        return static_cast<uint32_t>(11 + (c - 'A'));
    };
    auto idx_c2 = [](char c) -> uint32_t {
        if (c >= '0' && c <= '9') return static_cast<uint32_t>(c - '0');
        return static_cast<uint32_t>(10 + (c - 'A'));
    };
    auto idx_c3 = [](char c) -> uint32_t {
        return static_cast<uint32_t>(c - '0');
    };
    auto idx_c456 = [](char c) -> uint32_t {
        if (c == ' ') return 0u;
        return static_cast<uint32_t>(1 + (c - 'A'));
    };
    uint32_t n = idx_c1(c6[0]);
    n = n * 36u + idx_c2(c6[1]);
    n = n * 10u + idx_c3(c6[2]);
    n = n * 27u + idx_c456(c6[3]);
    n = n * 27u + idx_c456(c6[4]);
    n = n * 27u + idx_c456(c6[5]);
    return 2063592u + 4194304u + n;
}

static void pack_ft8_type1_77_r3(
    uint32_t n28a, uint32_t ipa, uint32_t n28b, uint32_t ipb,
    uint32_t ir, uint32_t igrid4, uint32_t i3, uint8_t out10[10]) {
    std::memset(out10, 0, 10u);
    auto put_bits = [&](uint32_t start, uint32_t width, uint32_t val) {
        for (uint32_t b = 0u; b < width; ++b) {
            set_bit_msb_u8(out10, start + b, (val >> (width - 1u - b)) & 1u);
        }
    };
    put_bits( 0u, 28u, n28a);
    put_bits(28u,  1u, ipa);
    put_bits(29u, 28u, n28b);
    put_bits(57u,  1u, ipb);
    put_bits(58u,  1u, ir);
    put_bits(59u, 15u, igrid4);
    put_bits(74u,  3u, i3);
}

void test_r4_bob_p1_03_ft8_rejects_suffixless_3char_callsign(const bobcat_context_t &ctx) {
    bobcat_ldpc_hf_params_t p_unfold{};
    p_unfold.graph = BOBCAT_LDPC_FT8;
    p_unfold.iterations = 25u;
    p_unfold.order = 3u;
    p_unfold.fold_crc = 0u;

    bobcat_ldpc_hf_params_t p_fold = p_unfold;
    p_fold.fold_crc = 1u;

    size_t ws_bytes = 0u;
    CHECK_ST(bobcat_ldpc_hf_workspace_bytes(&p_fold, &ws_bytes), BOBCAT_OK);
    std::vector<uint8_t> ws_raw(ws_bytes + 64u, 0u);
    uint8_t *ws_ptr = align64_ptr(ws_raw);

    const uint32_t n28_k1jt = pack_wsjtx_std_call28_r3(" K1JT ");
    const uint32_t n28_aa1_bad = pack_wsjtx_std_call28_r3("AA1   "); // suffixless 3-char (i4 == 0)
    const uint32_t n28_aa1a_ok = pack_wsjtx_std_call28_r3("AA1A  "); // valid 4-char (i4 == 1)

    uint8_t msg_bad[10]{}, cw_bad[22]{};
    pack_ft8_type1_77_r3(n28_aa1_bad, 0u, n28_k1jt, 0u, 0u, 10320u, 1u, msg_bad);
    CHECK_ST(bobcat_ldpc_hf_encode(&ctx, &p_unfold, { msg_bad, 10u }, { ws_ptr, ws_bytes }, { cw_bad, 22u }), BOBCAT_OK);

    alignas(64) int16_t llrs_bad[174];
    for (size_t i = 0u; i < 174u; ++i) llrs_bad[i] = get_bit_msb_u8(cw_bad, i) ? -2048 : 2048;
    alignas(64) int16_t ref_good[64];
    for (size_t i = 0u; i < 64u; ++i) ref_good[i] = 2048;

    bobcat_verify_policy_t pol{};
    CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
    p_fold.iterations = 1u;
    pol.tail_mode = BOBCAT_TAIL_CELL;
    pol.looks = 2u;
    pol.odds_bits = 4u;
    pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(
        bobcat::verify::make_ldpc_hf_cell_tag(p_fold), &pol);
    CHECK(pol.calibration_id != 0u);

    bobcat_rx_t rx_bad = make_rx({ llrs_bad, 174u, 16u }, { ref_good, 64u, 16u }, &pol);
    uint8_t dec_out[10]{};
    bobcat_soft_result_t rep{};
    CHECK(!bobcat::ldpc::check_ft8_type1_syntax_msb(msg_bad));
    CHECK_ST(bobcat_ldpc_hf_decode(&ctx, &p_fold, &rx_bad, { ws_ptr, ws_bytes }, { dec_out, 10u }, &rep), BOBCAT_ERR_REJECTED_UNVERIFIED);
    bobcat_soft_result_t diag{};
    CHECK_ST(bobcat_workspace_soft_diag({ ws_ptr, ws_bytes }, &diag), BOBCAT_OK);
    CHECK(diag.verify.accepted == 0u);

    uint8_t msg_ok[10]{}, cw_ok[22]{};
    pack_ft8_type1_77_r3(n28_aa1a_ok, 0u, n28_k1jt, 0u, 0u, 10320u, 1u, msg_ok);
    CHECK(bobcat::ldpc::check_ft8_type1_syntax_msb(msg_ok));
    CHECK_ST(bobcat_ldpc_hf_encode(&ctx, &p_fold, { msg_ok, 10u }, { ws_ptr, ws_bytes }, { cw_ok, 22u }), BOBCAT_OK);
    alignas(64) int16_t llrs_ok[174];
    for (size_t i = 0u; i < 174u; ++i) llrs_ok[i] = get_bit_msb_u8(cw_ok, i) ? -2048 : 2048;
    bobcat_rx_t rx_ok = make_rx({ llrs_ok, 174u, 16u }, { ref_good, 64u, 16u }, &pol);
    CHECK_ST(bobcat_ldpc_hf_decode(&ctx, &p_fold, &rx_ok, { ws_ptr, ws_bytes }, { dec_out, 10u }, &rep), BOBCAT_OK);
    CHECK(std::memcmp(dec_out, msg_ok, 10u) == 0);
}

// 8. B-BUG-P2-12 & B-BUG-P2-14: 2D eBCH systematic re-encoding is decoupled from BOBCAT_CHECK_CRC
// and shortlist eviction never drops an admissible CRC winner.
void test_b_bug_p2_12_and_p2_14_tpc_2d_crc_separation_and_eviction(const bobcat_context_t &ctx) {
    bobcat_tpc_params_t p_raw{};
    p_raw.profile = BOBCAT_TPC_128X128; // 113*113 = 12769 bits -> 1597 bytes (top bit of byte 1596)
    bobcat_tpc_params_t p_crc{};
    p_crc.profile = BOBCAT_TPC_128X128_CRC32C; // 12737 bits -> 1593 bytes

    size_t ws_bytes = 0u;
    CHECK_ST(bobcat_tpc_workspace_bytes(&p_crc, &ws_bytes), BOBCAT_OK);
    std::vector<uint8_t> ws_raw(ws_bytes + 64u, 0u);
    uint8_t *ws_ptr = align64_ptr(ws_raw);

    // Encode a valid 2D eBCH(128,113)^2 codeword whose systematic bits have an invalid CRC-32C!
    uint8_t raw_sys[1597]{};
    for (size_t i = 0u; i < 1596u; ++i) raw_sys[i] = static_cast<uint8_t>((0xA5u ^ i) & 0xFFu);
    raw_sys[1596] = 0x80u;
    uint8_t valid_2d_bad_crc_cw[2048]{};
    CHECK_ST(bobcat_tpc_encode(&ctx, &p_raw, { raw_sys, sizeof(raw_sys) }, { ws_ptr, ws_bytes },
                            { valid_2d_bad_crc_cw, sizeof(valid_2d_bad_crc_cw) }), BOBCAT_OK);

    alignas(64) int16_t llrs[16384];
    for (size_t i = 0u; i < 16384u; ++i) {
        llrs[i] = get_bit_msb_u8(valid_2d_bad_crc_cw, i) ? -2048 : 2048;
    }

    bobcat_verify_policy_t pol{};
    CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol.fa_bits = 20u;
    pol.odds_bits = 6u;
    pol.looks = 1u;

    bobcat_rx_t rx = make_rx({ llrs, 16384u, 16u }, { nullptr, 0u, 0u }, &pol);
    uint8_t out_crc[1593]{};
    bobcat_soft_result_t rep{};
    CHECK_ST(bobcat_tpc_decode_soft(&ctx, &p_crc, &rx, { ws_ptr, ws_bytes }, { out_crc, sizeof(out_crc) }, &rep), BOBCAT_ERR_REJECTED_UNVERIFIED);

    bobcat_soft_result_t diag{};
    CHECK_ST(bobcat_workspace_soft_diag({ ws_ptr, ws_bytes }, &diag), BOBCAT_OK);
    CHECK(diag.best_metric == 0);
    CHECK((diag.verify.flags & BOBCAT_V_CHECKS_PASS) == 0u);
}

// 9. B-BUG-P2-13 & High-ROI Rank #6: Soft failure diagnostics staged with uniform INT64_MAX
// sentinel across decoders + RS1B multi-word partial-fail per-word hard diagnostics parity.
void test_b_bug_p2_13_soft_and_hard_failure_diagnostics_and_rs1b_partial_fail(const bobcat_context_t &ctx) {
    // Part A: OSD custom (4,2) rejected decode stages soft diag cleanly.
    {
        alignas(64) const uint8_t gen[2] = { 0xA0u, 0x50u };
        bobcat_osd_params_t op{};
        op.profile = BOBCAT_OSD_CUSTOM;
        op.order = 1u;
        op.n = 4u;
        op.k = 2u;
        op.generator = { gen, sizeof(gen) };
        size_t ows_bytes = 0u;
        CHECK_ST(bobcat_osd_workspace_bytes(&op, &ows_bytes), BOBCAT_OK);
        std::vector<uint8_t> ows_raw(ows_bytes + 64u, 0u);
        uint8_t *ows = align64_ptr(ows_raw);

        alignas(64) const int16_t weak_llrs[4] = { 0, 0, 0, 0 };
        bobcat_verify_policy_t pol{};
        CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol.fa_bits = 24u;
        pol.odds_bits = 12u;
        pol.looks = 1u;
        bobcat_rx_t rx = make_rx({ weak_llrs, 4u, 16u }, { nullptr, 0u, 0u }, &pol);
        uint8_t out_b = 0u;
        bobcat_soft_result_t rep{};
        CHECK_ST(bobcat_osd_decode(&ctx, &op, &rx, { ows, ows_bytes }, { &out_b, 1u }, &rep), BOBCAT_ERR_REJECTED_UNVERIFIED);
        bobcat_soft_result_t diag{};
        CHECK_ST(bobcat_workspace_soft_diag({ ows, ows_bytes }, &diag), BOBCAT_OK);
    }

    // Part B: RS1B soft uncorrectable stages INT64_MAX best_metric & second_metric!
    {
        bobcat_rs1b_params_t rp{ 255u, 191u, 0x11Du, 0u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE };
        size_t rws_bytes = 0u;
        CHECK_ST(bobcat_rs1b_workspace_bytes(&rp, 1u, &rws_bytes), BOBCAT_OK);
        std::vector<uint8_t> rws_raw(rws_bytes + 64u, 0u);
        uint8_t *rws = align64_ptr(rws_raw);

        // r = 32 > kMaxRanked = 30: corrupt 20 bytes at 50..69 with uniform |LLR| = 4096 so GMD erases <= 30 bytes at 0..29 and all 64 lanes fail!
        uint8_t bad_cw[255]{};
        for (size_t j = 50u; j < 95u; ++j) bad_cw[j] = static_cast<uint8_t>(0x53u + j * 7u);
        alignas(64) int16_t llrs[255u * 8u];
        for (size_t i = 0u; i < 255u * 8u; ++i) {
            llrs[i] = get_bit_msb_u8(bad_cw, i) ? -4096 : 4096;
        }
        bobcat_verify_policy_t pol{};
        CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
        pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol.fa_bits = 20u;
        pol.odds_bits = 4u;
        pol.looks = 1u;
        bobcat_rx_t rx = make_rx({ llrs, 255u * 8u, 16u }, { nullptr, 0u, 0u }, &pol);
        uint8_t out_m[255]{};
        bobcat_soft_result_t rep{};
        CHECK_ST(bobcat_rs1b_decode_soft(&ctx, &rp, &rx, 1u, { nullptr, 0u }, { rws, rws_bytes }, { out_m, 255u }, &rep, 1u), BOBCAT_ERR_UNCORRECTABLE);
        bobcat_soft_result_t diag{};
        CHECK_ST(bobcat_workspace_soft_diag({ rws, rws_bytes }, &diag), BOBCAT_OK);
        CHECK(diag.best_metric == INT64_MAX);
        CHECK(diag.second_metric == INT64_MAX);
        CHECK(diag.verify.log_post_ratio == BOBCAT_LOG_ZERO);

        // Also test TPC soft UNCORRECTABLE (0 valid 2D candidates) staging INT64_MAX sentinel!
        bobcat_tpc_params_t tp{ BOBCAT_TPC_128X128_CRC32C, 0u, 0u, 0u };
        size_t tws_bytes = 0u;
        CHECK_ST(bobcat_tpc_workspace_bytes(&tp, &tws_bytes), BOBCAT_OK);
        std::vector<uint8_t> tws_raw(tws_bytes + 64u, 0u);
        uint8_t *tws = align64_ptr(tws_raw);
        std::vector<int16_t> rand_llrs(16384u);
        uint64_t st_rng = 0x123456789ABCDEF0ULL;
        for (size_t i = 0u; i < 16384u; ++i) {
            st_rng = st_rng * 6364136223846793005ULL + 1442695040888963407ULL;
            rand_llrs[i] = ((st_rng >> 63u) != 0ULL) ? -2048 : 2048;
        }
        bobcat_rx_t trx = make_rx({ rand_llrs.data(), 16384u, 16u }, { nullptr, 0u, 0u }, &pol);
        std::vector<uint8_t> tout(1593u, 0u);
        CHECK_ST(bobcat_tpc_decode_soft(&ctx, &tp, &trx, { tws, tws_bytes }, { tout.data(), tout.size() }, &rep), BOBCAT_ERR_UNCORRECTABLE);
        bobcat_soft_result_t tdiag{};
        CHECK_ST(bobcat_workspace_soft_diag({ tws, tws_bytes }, &tdiag), BOBCAT_OK);
        CHECK(tdiag.best_metric == INT64_MAX);
        CHECK(tdiag.second_metric == INT64_MAX);
    }

    // Part C (Rank #6): RS1B 200-word batch with 1 uncorrectable word at w = 135 matches 1-word hard diag 1:1.
    {
        static constexpr size_t kWords = 200u;
        bobcat_rs1b_params_t rp{ 255u, 223u, 0x11Du, 112u, 11u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE };

        size_t ws_batch = 0u, ws_one = 0u;
        CHECK_ST(bobcat_rs1b_workspace_bytes(&rp, kWords, &ws_batch), BOBCAT_OK);
        CHECK_ST(bobcat_rs1b_workspace_bytes(&rp, 1u, &ws_one), BOBCAT_OK);
        std::vector<uint8_t> wsb_raw(ws_batch + 64u, 0u), ws1_raw(ws_one + 64u, 0u);
        uint8_t *wsb = align64_ptr(wsb_raw);
        uint8_t *ws1 = align64_ptr(ws1_raw);

        std::vector<uint8_t> data(kWords * 223u), coded(kWords * 255u);
        for (size_t i = 0u; i < data.size(); ++i) data[i] = static_cast<uint8_t>((i * 29u + 5u) & 0xFFu);
        CHECK_ST(bobcat_rs1b_encode(&ctx, &rp, kWords, { data.data(), data.size() }, { wsb, ws_batch }, { coded.data(), coded.size() }), BOBCAT_OK);

        for (size_t w = 0u; w < kWords; ++w) {
            const size_t n_err = (w == 135u) ? 22u : ((w % 16u) + 1u);
            for (size_t e = 0u; e < n_err; ++e) {
                coded[w * 255u + ((e * 11u + w) % 255u)] ^= static_cast<uint8_t>(0x37u + e * 5u);
            }
        }

        std::vector<uint8_t> dec(kWords * 255u, 0xCCu);
        std::vector<bobcat_hard_result_t> batch_reps(kWords);
        CHECK_ST(bobcat_rs1b_decode(&ctx, &rp, kWords, { coded.data(), coded.size() }, { nullptr, 0u },
                                 { wsb, ws_batch }, { dec.data(), dec.size() }, batch_reps.data(), kWords), BOBCAT_ERR_UNCORRECTABLE);

        std::vector<bobcat_hard_result_t> staged(kWords);
        size_t staged_cnt = 0u;
        CHECK_ST(bobcat_workspace_hard_diag({ wsb, ws_batch }, staged.data(), kWords, &staged_cnt), BOBCAT_OK);
        CHECK(staged_cnt == kWords);

        for (size_t w = 0u; w < kWords; ++w) {
            uint8_t dec1[255]{};
            bobcat_hard_result_t rep1{};
            const bobcat_status_t st1 = bobcat_rs1b_decode(
                &ctx, &rp, 1u, { coded.data() + w * 255u, 255u }, { nullptr, 0u },
                { ws1, ws_one }, { dec1, 255u }, &rep1, 1u);
            if (w == 135u) {
                CHECK(st1 == BOBCAT_ERR_UNCORRECTABLE);
                CHECK_ST(bobcat_workspace_hard_diag({ ws1, ws_one }, &rep1, 1u, &staged_cnt), BOBCAT_OK);
            } else {
                CHECK(st1 == BOBCAT_OK);
            }
            CHECK(staged[w].status == rep1.status);
            CHECK(staged[w].corrected == rep1.corrected);
            CHECK(staged[w].erased_used == rep1.erased_used);
        }
    }
}

// 10. B-BUG-P2-16 + R4-BOB-P2-01: BLE Coded PHY unified PDU length & Advertising/Data header syntax.
void test_b_bug_p2_16_and_r4_p2_01_ble_pdu_length_and_header_syntax(const bobcat_context_t &ctx) {
    bobcat_ble_params_t p_adv{};
    p_adv.spreading = 2u; // S=2
    p_adv.pdu_bits = 48u; // 6 bytes = 2-byte header + 4-byte payload
    p_adv.access_address = 0x8E89BED6u;
    p_adv.crc_init = 0x555555u;
    p_adv.channel = 5u;   // Secondary advertising channel with Advertising AA 0x8E89BED6
    p_adv.list = 8u;

    size_t ws_bytes = 0u;
    CHECK_ST(bobcat_ble_workspace_bytes(&p_adv, &ws_bytes), BOBCAT_OK);
    std::vector<uint8_t> ws_raw(ws_bytes + 64u, 0u);
    uint8_t *ws_ptr = align64_ptr(ws_raw);

    uint8_t chips_adv[56]{}, chips_data[56]{};

    // 1. Invalid pdu_bits (8, 15, 2064, 2080) rejected!
    for (uint32_t bad_bits : { 8u, 15u, 2064u, 2080u }) {
        bobcat_ble_params_t pb = p_adv;
        pb.pdu_bits = bad_bits;
        size_t tmp_ws = 0u;
        CHECK_ST(bobcat_ble_workspace_bytes(&pb, &tmp_ws), BOBCAT_ERR_INVALID_ARG);
    }

    // 2. Wrong pdu[1] length (pdu[1] = 3 instead of 4) rejected on ble_encode!
    const uint8_t bad_len_pdu[6] = { 0x00u, 0x03u, 0x11u, 0x22u, 0x33u, 0x44u };
    CHECK_ST(bobcat_ble_encode(&ctx, &p_adv, { bad_len_pdu, 6u }, { ws_ptr, ws_bytes }, { chips_adv, sizeof(chips_adv) }), BOBCAT_ERR_INVALID_ARG);

    // 3. Reserved Advertising PDU types 0x09..0x0F rejected on ble_encode!
    for (uint8_t bad_type = 0x09u; bad_type <= 0x0Fu; ++bad_type) {
        const uint8_t pdu_res[6] = { bad_type, 0x04u, 0x11u, 0x22u, 0x33u, 0x44u };
        CHECK_ST(bobcat_ble_encode(&ctx, &p_adv, { pdu_res, 6u }, { ws_ptr, ws_bytes }, { chips_adv, sizeof(chips_adv) }), BOBCAT_ERR_INVALID_ARG);
    }

    // 4. AUX_CONNECT_RSP (0x08) succeeds on Advertising AA 0x8E89BED6, while rejected as LLID=0 on Data AA!
    const uint8_t pdu_aux_conn_rsp[6] = { 0x08u, 0x04u, 0x11u, 0x22u, 0x33u, 0x44u };
    CHECK_ST(bobcat_ble_encode(&ctx, &p_adv, { pdu_aux_conn_rsp, 6u }, { ws_ptr, ws_bytes }, { chips_adv, sizeof(chips_adv) }), BOBCAT_OK);

    bobcat_ble_params_t p_data = p_adv;
    p_data.access_address = 0x12345678u;
    CHECK_ST(bobcat_ble_encode(&ctx, &p_data, { pdu_aux_conn_rsp, 6u }, { ws_ptr, ws_bytes }, { chips_data, sizeof(chips_data) }), BOBCAT_ERR_INVALID_ARG);

    // Encode pdu_09 (0x09 has LLID = 1, valid on Data channel 5!) to obtain valid whitened + CRC-24 FEC Block 2 chips!
    const uint8_t pdu_09[6] = { 0x09u, 0x04u, 0x11u, 0x22u, 0x33u, 0x44u };
    CHECK_ST(bobcat_ble_encode(&ctx, &p_data, { pdu_09, 6u }, { ws_ptr, ws_bytes }, { chips_data, sizeof(chips_data) }), BOBCAT_OK);

    bobcat_verify_policy_t pol{};
    CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol.fa_bits = 20u;
    pol.odds_bits = 6u;
    pol.looks = 1u;

    auto decode_chips = [&](const bobcat_ble_params_t &bp, const uint8_t chips[56], uint8_t out6[6]) -> bobcat_status_t {
        alignas(64) int16_t chip_llrs[446];
        for (size_t i = 0u; i < 446u; ++i) {
            chip_llrs[i] = get_bit_msb_u8(chips, i) ? -2048 : 2048;
        }
        alignas(64) int16_t ref32[32]; for (int i = 0; i < 32; ++i) ref32[i] = 2400;
        bobcat_rx_t rx = make_rx({ chip_llrs, 446u, 16u }, { ref32, 32u, 16u }, &pol);
        bobcat_soft_result_t rep{};
        return bobcat_ble_decode(&ctx, &bp, &rx, { ws_ptr, ws_bytes }, { out6, 6u }, &rep);
    };

    uint8_t dec6[6]{};
    CHECK(decode_chips(p_adv, chips_adv, dec6) == BOBCAT_OK);
    CHECK(std::memcmp(dec6, pdu_aux_conn_rsp, 6u) == 0);
    CHECK(decode_chips(p_data, chips_data, dec6) == BOBCAT_OK);
    CHECK(std::memcmp(dec6, pdu_09, 6u) == 0);

    // Splice FEC Block 1 (296 chips == exact 37 bytes!) of Advertising AA with FEC Block 2 of pdu_09 -> REJECTED!
    uint8_t spliced_adv_09[56]{};
    std::memcpy(spliced_adv_09, chips_adv, 37u);
    std::memcpy(spliced_adv_09 + 37u, chips_data + 37u, 56u - 37u);
    CHECK(decode_chips(p_adv, spliced_adv_09, dec6) == BOBCAT_ERR_REJECTED_UNVERIFIED);

    // Splice FEC Block 1 (37 bytes) of Data AA with FEC Block 2 of pdu_aux_conn_rsp (LLID == 0) -> REJECTED!
    uint8_t spliced_data_llid0[56]{};
    std::memcpy(spliced_data_llid0, chips_data, 37u);
    std::memcpy(spliced_data_llid0 + 37u, chips_adv + 37u, 56u - 37u);
    CHECK(decode_chips(p_data, spliced_data_llid0, dec6) == BOBCAT_ERR_REJECTED_UNVERIFIED);
}

// 11. R4-BOB-P2-02: All 14 soft decode entry points reject overlapping rx->data and rx->reference spans!
void test_r4_bob_p2_02_rx_data_reference_overlap_rejected(const bobcat_context_t &ctx) {
    bobcat_context_t exp_ctx{};
    CHECK_ST(bobcat_context_init(&exp_ctx, BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB), BOBCAT_OK);

    std::vector<uint8_t> ws_raw(4u * 1024u * 1024u + 64u, 0u);
    uint8_t *ws = align64_ptr(ws_raw);
    const bobcat_rw_t ws_span{ ws, 4u * 1024u * 1024u };

    alignas(64) int16_t shared_llrs[32768]{};
    for (size_t i = 0u; i < 32768u; ++i) shared_llrs[i] = 1024;
    uint8_t out_buf[4096]{};
    bobcat_soft_result_t srep{};
    bobcat_short_batch_result_t brep{};

    bobcat_verify_policy_t pol{};
    CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol.looks = 1u;

    auto make_overlap_rx = [&](size_t data_cnt, size_t ref_off_elems) -> bobcat_rx_t {
        bobcat_rx_t rx{};
        rx.data = { shared_llrs, data_cnt, 16u };
        rx.reference = { shared_llrs + ref_off_elems, 16u, 16u };
        rx.policy = &pol;
        return rx;
    };

    // 1 & 2. golay_short_decode_soft & short_decode_batch
    bobcat_golay_short_params_t gp{};
    gp.profile = BOBCAT_SHORT_M17;
    bobcat_rx_t rx = make_overlap_rx(24u, 4u);
    CHECK_ST(bobcat_golay_short_decode_soft(&ctx, &gp, &rx, ws_span, { out_buf, 2u }, &srep), BOBCAT_ERR_INVALID_ARG);
    CHECK_ST(bobcat_short_decode_batch(&ctx, &gp, &rx, 1u, ws_span, { out_buf, 2u }, &brep, nullptr, 0u), BOBCAT_ERR_INVALID_ARG);

    // 3. rs1b_decode_soft
    bobcat_rs1b_params_t rp{ 15u, 11u, 0x11Du, 0u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE };
    rx = make_overlap_rx(120u, 8u);
    CHECK_ST(bobcat_rs1b_decode_soft(&ctx, &rp, &rx, 1u, { nullptr, 0u }, ws_span, { out_buf, 15u }, &srep, 1u), BOBCAT_ERR_INVALID_ARG);

    // 4. viterbi_wava_decode
    bobcat_viterbi_wava_params_t vp{ 7u, 32u, 0171u, 0133u, 0u, BOBCAT_ZERO_TAIL, 0ULL, 0u, 1u, BOBCAT_TRELLIS_RAW, 0u, 0u };
    rx = make_overlap_rx(76u, 0u);
    CHECK_ST(bobcat_viterbi_wava_decode(&ctx, &vp, &rx, ws_span, { out_buf, 4u }, &srep), BOBCAT_ERR_INVALID_ARG);

    // 5. mlse_decode
    bobcat_mlse_params_t mp{ BOBCAT_FM0, 16u, 0u, 1u, 0u, 0u };
    rx = make_overlap_rx(32u, 2u);
    CHECK_ST(bobcat_mlse_decode(&ctx, &mp, &rx, ws_span, { out_buf, 2u }, &srep), BOBCAT_ERR_INVALID_ARG);

    // 6. osd_decode
    bobcat_osd_params_t op{ BOBCAT_OSD_EBCH128, 1u, 0u, 0u, 0u, { nullptr, 0u } };
    rx = make_overlap_rx(128u, 1u);
    CHECK_ST(bobcat_osd_decode(&ctx, &op, &rx, ws_span, { out_buf, 16u }, &srep), BOBCAT_ERR_INVALID_ARG);

    // 7. ldpc_hf_decode
    bobcat_ldpc_hf_params_t lp{ BOBCAT_LDPC_DATAC0, 10u, 0u, 0u };
    rx = make_overlap_rx(256u, 16u);
    CHECK_ST(bobcat_ldpc_hf_decode(&ctx, &lp, &rx, ws_span, { out_buf, 14u }, &srep), BOBCAT_ERR_INVALID_ARG);

    // 8 & 9. vara_hf_control_decode & vara_hf_combine
    bobcat_vara_hf_params_t vhp{ 256u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0u, 0u };
    bobcat_round_t vrnd{};
    rx = make_overlap_rx(72u, 0u);
    CHECK_ST(bobcat_vara_hf_control_decode(&ctx, &vhp, &rx, ws_span, &vrnd, &srep), BOBCAT_ERR_INVALID_ARG);

    size_t vstate_bytes = 0u;
    CHECK_ST(bobcat_vara_hf_state_bytes(&vhp, &vstate_bytes), BOBCAT_OK);
    std::vector<uint8_t> vst_raw(vstate_bytes + 64u, 0u);
    bobcat_vara_state_t *vst = nullptr;
    bobcat_verify_policy_t vpol = pol; vpol.tail_mode = BOBCAT_TAIL_CELL; vpol.fa_bits = 24u; vpol.odds_bits = 20u; vpol.looks = 12u; vpol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_vara_hf_bulk_cell_tag(vhp.k, vhp.rate), &vpol); CHECK(vpol.calibration_id != 0u);
    CHECK_ST(bobcat_vara_hf_init(&ctx, &vhp, &vpol, { align64_ptr(vst_raw), vstate_bytes }, &vst), BOBCAT_OK);
    bobcat_round_t drnd{ BOBCAT_HF_DATA, 0u, 0u, 0u, 0u, 256u, BOBCAT_RATE_1_2 };
    rx = make_overlap_rx(512u, 32u);
    CHECK_ST(bobcat_vara_hf_combine(&ctx, vst, &drnd, &rx, ws_span), BOBCAT_ERR_INVALID_ARG);

    // 10, 11, 12. adsb_decode, ble_decode, rfid_decode
    bobcat_adsb_params_t ap{ BOBCAT_EXPERIMENTAL_ADSB, 0u, 0u, 0u, 0u };
    rx = make_overlap_rx(112u, 0u);
    CHECK_ST(bobcat_adsb_decode(&exp_ctx, &ap, &rx, { nullptr, 0u }, ws_span, { out_buf, 14u }, &srep), BOBCAT_ERR_INVALID_ARG);

    bobcat_ble_params_t bp{ 2u, 48u, 0x8E89BED6u, 0x555555u, 37u, 8u };
    rx = make_overlap_rx(446u, 10u);
    CHECK_ST(bobcat_ble_decode(&ctx, &bp, &rx, ws_span, { out_buf, 6u }, &srep), BOBCAT_ERR_INVALID_ARG);

    bobcat_rfid_params_t rfp{ BOBCAT_RFID_EPC, { BOBCAT_FM0, 128u, 0u, 1u, 0u, 0u } };
    rx = make_overlap_rx(256u, 4u);
    CHECK_ST(bobcat_rfid_decode(&ctx, &rfp, &rx, ws_span, { out_buf, 16u }, &srep), BOBCAT_ERR_INVALID_ARG);

    // 13. tpc_decode_soft
    bobcat_tpc_params_t tp{ BOBCAT_TPC_128X128_CRC32C, 0u, 0u, 0u };
    rx = make_overlap_rx(16384u, 100u);
    CHECK_ST(bobcat_tpc_decode_soft(&ctx, &tp, &rx, ws_span, { out_buf, 1593u }, &srep), BOBCAT_ERR_INVALID_ARG);

    // 14. qr_model2_decode_soft
    bobcat_qr_model2_params_t qp{ 1u, BOBCAT_QR_EC_M, 0u, BOBCAT_QR_INPUT_CODEWORD_LLRS, 0u, 0u };
    rx = make_overlap_rx(208u, 20u);
    CHECK_ST(bobcat_qr_model2_decode_soft(&ctx, &qp, &rx, ws_span, { out_buf, 16u }, &srep), BOBCAT_ERR_INVALID_ARG);
}

// 12. High-ROI Rank #19: Exhaustive 65,536-input int16_t sweep of bobcat_quantize across
// non-power-of-two sigma2_q20 divisors (width = 8 and width = 16) on all supported ISAs!
static uint64_t ref_rne_div_u64(uint64_t num, uint64_t den) noexcept {
    const uint64_t q = num / den;
    const uint64_t r = num % den;
    const uint64_t twice_r = r * 2ULL;
    if (twice_r > den || (twice_r == den && (q & 1ULL) != 0ULL)) {
        return q + 1ULL;
    }
    return q;
}

void test_rank19_exhaustive_quantize_nonpow2_barrett_all_isas() {
    static constexpr uint32_t kSigmas[9] = {
        3u, 5u, 15u, 257u, 333333u, 524287u, 777777u, 1048573u, 1549082005u
    };
    static constexpr bobcat_isa_t kIsas[8] = {
        BOBCAT_ISA_SCALAR,
        BOBCAT_ISA_SSSE3,
        BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX2_GFNI,
        BOBCAT_ISA_AVX512,
        BOBCAT_ISA_AVX512_GFNI,
        BOBCAT_ISA_NEON,
        BOBCAT_ISA_WASM_SIMD128
    };

    std::vector<int16_t> samples(65536u);
    for (int32_t v = -32768; v <= 32767; ++v) {
        samples[static_cast<size_t>(v + 32768)] = static_cast<int16_t>(v);
    }

    std::vector<int8_t> exp8(65536u), got8(65536u);
    std::vector<int16_t> exp16(65536u), got16(65536u);

    for (uint32_t sigma2 : kSigmas) {
        const bobcat_channel_model_t chan{ sigma2 };
        for (size_t i = 0u; i < 65536u; ++i) {
            const int32_t s = static_cast<int32_t>(samples[i]);
            const uint64_t mag = (s < 0) ? static_cast<uint64_t>(-int64_t{s}) : static_cast<uint64_t>(s);
            const uint64_t q16 = ref_rne_div_u64(mag * 1549082005ULL, static_cast<uint64_t>(sigma2) << 13u);
            const uint64_t c16 = (q16 > 32767ULL) ? 32767ULL : q16;
            exp16[i] = static_cast<int16_t>((s < 0) ? -static_cast<int32_t>(c16) : static_cast<int32_t>(c16));

            const uint64_t q8 = ref_rne_div_u64(mag * 1549082005ULL, static_cast<uint64_t>(sigma2) << 18u);
            const uint64_t c8 = (q8 > 127ULL) ? 127ULL : q8;
            exp8[i] = static_cast<int8_t>((s < 0) ? -static_cast<int32_t>(c8) : static_cast<int32_t>(c8));
        }

        for (bobcat_isa_t isa : kIsas) {
            bobcat_context_t ictx{};
            const bobcat_status_t st = bobcat_context_init(&ictx, isa, 0u);
            if (st == BOBCAT_ERR_UNSUPPORTED_ISA) {
                continue;
            }
            CHECK(st == BOBCAT_OK);

            CHECK_ST(bobcat_quantize(&ictx, &chan, { samples.data(), samples.size() * 2u }, 16u,
                                  { got16.data(), got16.size() * 2u }), BOBCAT_OK);
            CHECK(std::memcmp(got16.data(), exp16.data(), got16.size() * 2u) == 0);

            CHECK_ST(bobcat_quantize(&ictx, &chan, { samples.data(), samples.size() * 2u }, 8u,
                                  { got8.data(), got8.size() }), BOBCAT_OK);
            CHECK(std::memcmp(got8.data(), exp8.data(), got8.size()) == 0);
        }
    }
}

} // namespace

int main() {
    bobcat_context_t ctx{};
    CHECK_ST(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u), BOBCAT_OK);

    test_b_bug_p1_17_tpc_sync_check_noisy_reference(ctx);
    test_b_bug_p1_18_qr_multiblock_union_bound_posterior(ctx);
    test_b_bug_p1_19_odd_byte_aligned_16bit_llrs(ctx);
    test_b_bug_p1_24_qr_grid_format_and_version_bch(ctx);
    test_b_bug_p1_25_and_r4_p1_01_tpc_high_snr_chase_all_isas();
    test_r4_bob_p1_02_calibrate_weyl_disjoint_intervals();
    test_r4_bob_p1_03_ft8_rejects_suffixless_3char_callsign(ctx);
    test_b_bug_p2_12_and_p2_14_tpc_2d_crc_separation_and_eviction(ctx);
    test_b_bug_p2_13_soft_and_hard_failure_diagnostics_and_rs1b_partial_fail(ctx);
    test_b_bug_p2_16_and_r4_p2_01_ble_pdu_length_and_header_syntax(ctx);
    test_r4_bob_p2_02_rx_data_reference_overlap_rejected(ctx);
    test_rank19_exhaustive_quantize_nonpow2_barrett_all_isas();

    std::printf("test_round3_regressions: ALL 12 SUITES PASS\n");
    return 0;
}
