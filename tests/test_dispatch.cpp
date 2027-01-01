/*
 * Bobcat (BOBCAT_2.0) — Runtime ISA dispatch & explicit unavailable selector test
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/dispatch.hpp"
#include "rs1b/kernels.hpp"
#include "golay/kernels.hpp"
#include "viterbi/kernels.hpp"
#include "osd/kernels.hpp"
#include "ldpc/kernels.hpp"
#include "vara_hf/kernels.hpp"
#include "tpc/kernels.hpp"
#include "wireless/kernels.hpp"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__aarch64__) && (defined(__linux__) || defined(__ANDROID__)) && !defined(__APPLE__)
#include <sys/auxv.h>
#endif

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            abort();                                                           \
        }                                                                      \
    } while (0)

// A selected SIMD table must populate each slot with its own entry point.
// Some kernels share scalar tails internally.
template<class Table, class... Fields>
static void check_simd_table(uint32_t active, const Table *(*resolve)(uint32_t) noexcept,
                             Fields... fields) {
    const Table *selected = resolve(active);
    const Table *scalar = resolve(BOBCAT_ISA_SCALAR);
    CHECK(selected != nullptr && scalar != nullptr && selected != scalar);
    CHECK(((selected->*fields != nullptr && selected->*fields != scalar->*fields) && ...));
}

static void check_simd_dispatch(uint32_t active) {
    using namespace bobcat;
    check_simd_table(active, resolve_kernel_table,
        &KernelTable::normalize_llr, &KernelTable::score_terms,
        &KernelTable::llr_accumulate, &KernelTable::llr_finalize_i8);
    check_simd_table(active, rs1b::select_rs1b_kernels,
        &rs1b::Rs1bKernelTable::map_basis, &rs1b::Rs1bKernelTable::transpose_rows_to_b64,
        &rs1b::Rs1bKernelTable::transpose_b64_to_rows, &rs1b::Rs1bKernelTable::encode_1cw_aes,
        &rs1b::Rs1bKernelTable::syndromes_1cw_aes, &rs1b::Rs1bKernelTable::decode_1cw_aes,
        &rs1b::Rs1bKernelTable::encode_batch64_aes, &rs1b::Rs1bKernelTable::decode_batch64_aes,
        &rs1b::Rs1bKernelTable::decode_gmd64_from_sgamma_aes);
    check_simd_table(active, golay::select_golay_kernels,
        &golay::GolayKernelTable::turyn_ml, &golay::GolayKernelTable::turyn_runner_up,
        &golay::GolayKernelTable::turyn_batch_scan, &golay::GolayKernelTable::syndrome_acs);
    check_simd_table(active, viterbi::resolve_viterbi_kernels,
        &viterbi::ViterbiKernelTable::conv_encode_bytes, &viterbi::ViterbiKernelTable::conv_acs_forward,
        &viterbi::ViterbiKernelTable::circular_acs_wava4, &viterbi::ViterbiKernelTable::line_acs_forward,
        &viterbi::ViterbiKernelTable::ccsds_dual_xform,
        &viterbi::ViterbiKernelTable::wava_closed_origins,
        &viterbi::ViterbiKernelTable::build_step_bm4_unp);
    check_simd_table(active, osd::resolve_osd_kernels,
        &osd::OsdKernelSet::mrip_reduce, &osd::OsdKernelSet::encode_uG,
        &osd::OsdKernelSet::tep_score_batch64);
    check_simd_table(active, ldpc::resolve_ldpc_kernel_table,
        &ldpc::LdpcKernelTable::init_var_totals_q8, &ldpc::LdpcKernelTable::bp_layered_sweep,
        &ldpc::LdpcKernelTable::slice_and_check_syndrome, &ldpc::LdpcKernelTable::gauss_jordan_rref_256,
        &ldpc::LdpcKernelTable::tep_score_batch16, &ldpc::LdpcKernelTable::osd_prep_gnp_luts,
        &ldpc::LdpcKernelTable::osd_feed_prefix, &ldpc::LdpcKernelTable::pack_le64_to_msb);
    check_simd_table(active, vara_hf::resolve_vara_kernels,
        &vara_hf::VaraKernelTable::qrn_scale_tones, &vara_hf::VaraKernelTable::wava_k9_pass_64,
        &vara_hf::VaraKernelTable::qc_ldpc_row_minsum, &vara_hf::VaraKernelTable::dot_codeword_llr_q8);
    check_simd_table(active, wireless::resolve_wireless_kernels,
        &wireless::WirelessKernelTable::adsb_count_valid_sums,
        &wireless::WirelessKernelTable::ble_demap_p4_q8,
        &wireless::WirelessKernelTable::ble_k4_forward_acs_8,
        &wireless::WirelessKernelTable::reverse_bytes_lsb_msb);
    check_simd_table(active, tpc::resolve_tpc_kernels,
        &tpc::TpcKernelTable::encode_rows,
        &tpc::TpcKernelTable::transpose_bits,
        &tpc::TpcKernelTable::transpose_i16,
        &tpc::TpcKernelTable::chase_pyndiah_half_iter);
}

int main() {
#if defined(__APPLE__) && defined(__aarch64__)
    errno = ERANGE;
    (void)bobcat_sd_detected_isa();
    CHECK(errno == ERANGE);
#endif
    const uint32_t arm = bobcat::arm64_feature_bitmask();
    CHECK(arm == bobcat::arm64_feature_bitmask());
#if defined(__aarch64__) || defined(_M_ARM64)
    CHECK(bobcat::is_isa_supported(BOBCAT_ISA_NEON) == ((arm & bobcat::kArm64FeatAsimd) != 0u));
#if (defined(__linux__) || defined(__ANDROID__)) && !defined(__APPLE__)
    const unsigned long hw = getauxval(16UL);
    const unsigned long hw2 = getauxval(26UL);
    CHECK(bool(arm & bobcat::kArm64FeatAsimd)   == bool(hw & (1UL << 1)));
    CHECK(bool(arm & bobcat::kArm64FeatAes)     == bool(hw & (1UL << 3)));
    CHECK(bool(arm & bobcat::kArm64FeatPmull)   == bool(hw & (1UL << 4)));
    CHECK(bool(arm & bobcat::kArm64FeatSha256)  == bool(hw & (1UL << 6)));
    CHECK(bool(arm & bobcat::kArm64FeatSha3)    == bool(hw & (1UL << 17)));
    CHECK(bool(arm & bobcat::kArm64FeatDotprod) == bool(hw & (1UL << 20)));
    CHECK(bool(arm & bobcat::kArm64FeatI8mm)    == bool(hw2 & (1UL << 13)));
    CHECK(bool(arm & bobcat::kArm64FeatSve2)    == bool(hw2 & (1UL << 1)));
#endif
#else
    CHECK(arm == 0u);
#endif
    const bobcat_isa_t best = bobcat_sd_detected_isa();
    CHECK(best >= BOBCAT_ISA_SCALAR && best <= BOBCAT_ISA_WASM_SIMD128);
    CHECK(bobcat::is_isa_supported(BOBCAT_ISA_SCALAR));
    CHECK(bobcat::is_isa_supported(best));

    bobcat_context_t auto_ctx{};
    CHECK(bobcat_context_init(&auto_ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(auto_ctx.requested_isa == static_cast<uint32_t>(BOBCAT_ISA_AUTO));
    CHECK(auto_ctx.active_isa == static_cast<uint32_t>(best));

#if defined(__APPLE__) && defined(__aarch64__) && (!defined(BOBCAT_HAS_TU_TARGET_FLAGS) || defined(BOBCAT_HAS_KERNEL_NEON_V80))
    CHECK(best == BOBCAT_ISA_NEON);
#endif

#if defined(__x86_64__) || defined(_M_X64)
    /* NEON must fail with BOBCAT_ERR_UNSUPPORTED_ISA and leave output untouched on x86-64 */
    alignas(bobcat_context_t) uint8_t sentinel[sizeof(bobcat_context_t)];
    memset(sentinel, 0xEE, sizeof(sentinel));
    CHECK(bobcat_context_init(reinterpret_cast<bobcat_context_t *>(sentinel), BOBCAT_ISA_NEON, 0u) == BOBCAT_ERR_UNSUPPORTED_ISA);
    for (size_t i = 0u; i < sizeof(sentinel); ++i) {
        CHECK(sentinel[i] == 0xEEu);
    }
#elif defined(__aarch64__) || defined(_M_ARM64)
    alignas(bobcat_context_t) uint8_t sentinel[sizeof(bobcat_context_t)];
    memset(sentinel, 0xEE, sizeof(sentinel));
    CHECK(bobcat_context_init(reinterpret_cast<bobcat_context_t *>(sentinel), BOBCAT_ISA_AVX2, 0u) == BOBCAT_ERR_UNSUPPORTED_ISA);
    for (size_t i = 0u; i < sizeof(sentinel); ++i) {
        CHECK(sentinel[i] == 0xEEu);
    }
#endif

    for (int t = static_cast<int>(BOBCAT_ISA_SCALAR); t <= static_cast<int>(BOBCAT_ISA_WASM_SIMD128); ++t) {
        const auto isa = static_cast<bobcat_isa_t>(t);
        bobcat_context_t c{};
        const bobcat_status_t st = bobcat_context_init(&c, isa, 0u);
        if (bobcat::is_isa_supported(isa)) {
            CHECK(st == BOBCAT_OK);
            CHECK(c.active_isa == static_cast<uint32_t>(isa));
            CHECK(bobcat::resolve_kernel_table(c.active_isa) != nullptr);
            if (isa != BOBCAT_ISA_SCALAR) check_simd_dispatch(c.active_isa);
        } else {
            CHECK(st == BOBCAT_ERR_UNSUPPORTED_ISA);
        }
    }

#if defined(__aarch64__) || defined(_M_ARM64)
    {
        using namespace bobcat;
        const Arm64Subtier det_sub = detected_arm64_subtier();
        CHECK(active_arm64_subtier() == det_sub);
        CHECK(is_arm64_subtier_supported(Arm64Subtier::kNeonV80));
        CHECK(arm64_subtier_name(det_sub) != nullptr);

        const Arm64Subtier kAllSubs[4] = {
            Arm64Subtier::kNeonV80,
            Arm64Subtier::kNeonPmull,
            Arm64Subtier::kNeonDotprod,
            Arm64Subtier::kNeonSha3,
        };

        CHECK(set_arm64_subtier_override(Arm64Subtier::kNeonV80));
        CHECK(active_arm64_subtier() == Arm64Subtier::kNeonV80);
        const KernelTable *v80_verify = resolve_kernel_table(BOBCAT_ISA_NEON);
        const rs1b::Rs1bKernelTable *v80_rs1b = rs1b::select_rs1b_kernels(BOBCAT_ISA_NEON);
        const golay::GolayKernelTable *v80_golay = golay::select_golay_kernels(BOBCAT_ISA_NEON);
        const viterbi::ViterbiKernelTable *v80_vit = viterbi::resolve_viterbi_kernels(BOBCAT_ISA_NEON);
        const osd::OsdKernelSet *v80_osd = osd::resolve_osd_kernels(BOBCAT_ISA_NEON);
        const ldpc::LdpcKernelTable *v80_ldpc = ldpc::resolve_ldpc_kernel_table(BOBCAT_ISA_NEON);
        const vara_hf::VaraKernelTable *v80_vara = vara_hf::resolve_vara_kernels(BOBCAT_ISA_NEON);
        const wireless::WirelessKernelTable *v80_wl = wireless::resolve_wireless_kernels(BOBCAT_ISA_NEON);

        for (Arm64Subtier sub : kAllSubs) {
            if (is_arm64_subtier_supported(sub)) {
                CHECK(set_arm64_subtier_override(sub));
                CHECK(active_arm64_subtier() == sub);
                check_simd_dispatch(BOBCAT_ISA_NEON);

                if (sub == Arm64Subtier::kNeonPmull) {
                    CHECK(rs1b::select_rs1b_kernels(BOBCAT_ISA_NEON) != v80_rs1b);
                    CHECK(golay::select_golay_kernels(BOBCAT_ISA_NEON) != v80_golay);
                    CHECK(osd::resolve_osd_kernels(BOBCAT_ISA_NEON) != v80_osd);
                    CHECK(ldpc::resolve_ldpc_kernel_table(BOBCAT_ISA_NEON) != v80_ldpc);
                } else if (sub == Arm64Subtier::kNeonDotprod) {
                    CHECK(resolve_kernel_table(BOBCAT_ISA_NEON) != v80_verify);
                    CHECK(osd::resolve_osd_kernels(BOBCAT_ISA_NEON) != v80_osd);
                    CHECK(ldpc::resolve_ldpc_kernel_table(BOBCAT_ISA_NEON) != v80_ldpc);
                    CHECK(vara_hf::resolve_vara_kernels(BOBCAT_ISA_NEON) != v80_vara);
                    CHECK(wireless::resolve_wireless_kernels(BOBCAT_ISA_NEON) != v80_wl);
                } else if (sub == Arm64Subtier::kNeonSha3) {
                    CHECK(resolve_kernel_table(BOBCAT_ISA_NEON) != v80_verify);
                    CHECK(rs1b::select_rs1b_kernels(BOBCAT_ISA_NEON) != v80_rs1b);
                    CHECK(golay::select_golay_kernels(BOBCAT_ISA_NEON) != v80_golay);
                    CHECK(viterbi::resolve_viterbi_kernels(BOBCAT_ISA_NEON) != v80_vit);
                    CHECK(osd::resolve_osd_kernels(BOBCAT_ISA_NEON) != v80_osd);
                    CHECK(ldpc::resolve_ldpc_kernel_table(BOBCAT_ISA_NEON) != v80_ldpc);
                    CHECK(vara_hf::resolve_vara_kernels(BOBCAT_ISA_NEON) != v80_vara);
                    CHECK(wireless::resolve_wireless_kernels(BOBCAT_ISA_NEON) != v80_wl);
                }
            } else {
                CHECK(!set_arm64_subtier_override(sub));
            }
        }

        clear_arm64_subtier_override();
        CHECK(active_arm64_subtier() == det_sub);
        printf("ARM64 sub-tier dispatch verified (detected=%s, mask=0x%x)\n",
               arm64_subtier_name(det_sub), arm64_feature_bitmask());
    }
#endif

    printf("PASS: test_dispatch (best=%s)\n", bobcat_sd_isa_name(best));
    return 0;
}
