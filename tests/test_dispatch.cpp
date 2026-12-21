/*
 * Bobcat (BOBCAT_1.0) — Runtime ISA dispatch & explicit unavailable selector test
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "core/dispatch.hpp"
#include "rs1b/kernels.hpp"
#include "golay/kernels.hpp"
#include "viterbi/kernels.hpp"
#include "osd/kernels.hpp"
#include "ldpc/kernels.hpp"
#include "vara_hf/kernels.hpp"
#include "wireless/kernels.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
}

int main() {
    const bobcat_isa_t best = bobcat_detected_isa();
    CHECK(best >= BOBCAT_ISA_SCALAR && best <= BOBCAT_ISA_NEON);
    CHECK(bobcat::is_isa_supported(BOBCAT_ISA_SCALAR));
    CHECK(bobcat::is_isa_supported(best));

    bobcat_context_t auto_ctx{};
    CHECK(bobcat_context_init(&auto_ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(auto_ctx.requested_isa == static_cast<uint32_t>(BOBCAT_ISA_AUTO));
    CHECK(auto_ctx.active_isa == static_cast<uint32_t>(best));

#if defined(__APPLE__) && defined(__aarch64__)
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

    for (int t = static_cast<int>(BOBCAT_ISA_SCALAR); t <= static_cast<int>(BOBCAT_ISA_NEON); ++t) {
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

    printf("PASS: test_dispatch (best=%s)\n", bobcat_isa_name(best));
    return 0;
}
