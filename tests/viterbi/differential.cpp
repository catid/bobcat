/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Cross-ISA Bit-Exact Differential Parity Suite (Viterbi/WAVA/CCSDS/MLSE)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "viterbi/kernels.hpp"

#include <stdint.h>
#include <initializer_list>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

#define REQUIRE(cond)                                                          \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);  \
            exit(1);                                                           \
        }                                                                      \
    } while (0)

struct SplitMix64 {
    uint64_t s;
    explicit SplitMix64(uint64_t seed) : s(seed) {}
    uint64_t next() {
        uint64_t z = (s += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31u);
    }
};

static inline uint32_t get_bit_msb(const uint8_t *buf, size_t idx) {
    return (static_cast<uint32_t>(buf[idx >> 3u]) >> (7u - static_cast<uint32_t>(idx & 7u))) & 1u;
}

static void *alloc_ws(size_t bytes) {
    void *ptr = nullptr;
    REQUIRE(posix_memalign(&ptr, 64u, bytes) == 0);
    return ptr;
}

static void assert_results_identical(const bobcat_soft_result_t &a, const bobcat_soft_result_t &b) {
    REQUIRE(a.verify.log_post_ratio == b.verify.log_post_ratio);
    REQUIRE(a.verify.accepted == b.verify.accepted);
    REQUIRE(a.verify.candidate_count == b.verify.candidate_count);
    REQUIRE(a.verify.pfa_bound_log2 == b.verify.pfa_bound_log2);
    REQUIRE(a.verify.flags == b.verify.flags);
    REQUIRE(a.verify.winner == b.verify.winner);
    REQUIRE(a.verify.residual_rank == b.verify.residual_rank);
    REQUIRE(a.best_metric == b.best_metric);
    REQUIRE(a.second_metric == b.second_metric);
    REQUIRE(a.kind == b.kind);
    REQUIRE(a.corrected == b.corrected);
    REQUIRE(a.iterations == b.iterations);
    REQUIRE(a.trials == b.trials);
}

} // namespace

int main() {
    const bobcat_isa_t all_isas[] = {
        BOBCAT_ISA_SCALAR,
        BOBCAT_ISA_SSSE3,
        BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX2_GFNI,
        BOBCAT_ISA_AVX512,
        BOBCAT_ISA_AVX512_GFNI,
        BOBCAT_ISA_NEON,
        BOBCAT_ISA_AUTO,
    };

    bobcat_context_t ctxs[8];
    size_t num_ctx = 0u;
    for (size_t i = 0u; i < 8u; ++i) {
        bobcat_context_t c{};
        if (bobcat_context_init(&c, all_isas[i], 0u) == BOBCAT_OK) {
            ctxs[num_ctx++] = c;
        }
    }
    REQUIRE(num_ctx >= 2u);
    REQUIRE(ctxs[0].active_isa == BOBCAT_ISA_SCALAR);

    // Widen before negating the signed minimum. Include every tail length
    // and check that stores stop after the last four-cost record.
    const int16_t pairs[] = {-32768, -32768, 1, 0, 32767, -1, 0, -32768,
                             32767, 32767, -1, 1, -32768, 32767, 0, 0};
    for (uint32_t steps = 1; steps <= 8; ++steps) {
        int32_t ref[32]{};
        bobcat::viterbi::kViterbiScalar.build_step_bm4_unp(pairs, steps, ref);
        for (size_t i = 0; i < num_ctx; ++i) {
            int32_t got[32]{};
            const auto *table = bobcat::viterbi::resolve_viterbi_kernels(ctxs[i].active_isa);
            table->build_step_bm4_unp(pairs, steps, got);
            REQUIRE(memcmp(ref, got, sizeof(ref)) == 0);
        }
    }

    bobcat_verify_policy_t pol{};
    REQUIRE(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.odds_bits = 8u;

    SplitMix64 rng(0xD1FF2026ULL);

    // 1. Differential sweep across K=4, 5, 7, 9 (ZERO_TAIL, TRUNCATED, TAIL_BITING, M17_LSF)
    struct TrellisCfg {
        uint32_t profile, K, bits, g0, g1, inv, term, period, list, start_st, coded_bits;
        uint64_t punc;
    };
    const TrellisCfg cfgs[] = {
        { BOBCAT_TRELLIS_RAW,     4u, 272u, 0x0fu, 0x0du, 0u, BOBCAT_ZERO_TAIL,   1u,  8u,  0u, 550u, 1ULL },
        { BOBCAT_TRELLIS_M17_LSF, 5u, 240u, 0x19u, 0x17u, 0u, BOBCAT_ZERO_TAIL,   61u, 8u,  0u, 368u, 0x1bbbbbbbbbbbbbbbULL },
        { BOBCAT_TRELLIS_RAW,     7u, 520u, 0x4fu, 0x6du, 2u, BOBCAT_TRUNCATED,   6u,  16u, 19u,694u, 0x27ULL },
        { BOBCAT_TRELLIS_RAW,     7u, 64u,  0x6du, 0x4fu, 0u, BOBCAT_TAIL_BITING, 1u,  1u,  0u, 128u, 1ULL },
        { BOBCAT_TRELLIS_RAW,     9u, 64u,  0x1afu,0x11du,0u, BOBCAT_TAIL_BITING, 1u,  1u,  0u, 128u, 1ULL },
        { BOBCAT_TRELLIS_RAW,     9u, 528u, 0x1afu,0x11du,0u, BOBCAT_TAIL_BITING, 1u,  1u,  0u, 1056u,1ULL },
    };

    for (size_t ci = 0u; ci < sizeof(cfgs) / sizeof(cfgs[0]); ++ci) {
        const TrellisCfg &tc = cfgs[ci];
        bobcat_viterbi_wava_params_t p{};
        p.constraint = tc.K;
        p.data_bits = tc.bits;
        p.g0 = tc.g0;
        p.g1 = tc.g1;
        p.invert = tc.inv;
        p.termination = tc.term;
        p.puncture = tc.punc;
        p.period = tc.period;
        p.list = tc.list;
        p.profile = tc.profile;
        p.start_state = tc.start_st;

        size_t ws_bytes = 0u;
        REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
        void *ws = alloc_ws(ws_bytes);

        const size_t msg_bytes = (tc.profile == BOBCAT_TRELLIS_M17_LSF) ? 28u : ((tc.bits + 7u) / 8u);
        const size_t coded_bytes = (tc.coded_bits + 7u) / 8u;

        for (uint32_t trial = 0u; trial < 20u; ++trial) {
            uint8_t msg[160] = { 0 };
            for (size_t j = 0u; j < msg_bytes; ++j) {
                msg[j] = static_cast<uint8_t>(rng.next() & 0xFFu);
            }
            if (tc.profile == BOBCAT_TRELLIS_RAW && (tc.bits & 7u) != 0u) {
                msg[msg_bytes - 1u] &= static_cast<uint8_t>(0xFFu << (8u - (tc.bits & 7u)));
            }

            uint8_t ref_coded[160] = { 0 };
            REQUIRE(bobcat_viterbi_wava_encode(&ctxs[0], &p, { msg, msg_bytes }, { ws, ws_bytes }, { ref_coded, coded_bytes }) == BOBCAT_OK);

            // Verify bit-identical encoding across every active ISA (including 32/64-byte SIMD + tail)
            for (size_t k = 1u; k < num_ctx; ++k) {
                uint8_t isa_coded[160] = { 0 };
                REQUIRE(bobcat_viterbi_wava_encode(&ctxs[k], &p, { msg, msg_bytes }, { ws, ws_bytes }, { isa_coded, coded_bytes }) == BOBCAT_OK);
                REQUIRE(memcmp(ref_coded, isa_coded, coded_bytes) == 0);
            }

            // Build noisy / clamped / tied LLRs covering both accept and reject regimes
            int16_t llrs[1200];
            const int32_t amp = (trial % 4u == 0u) ? 250 : ((trial % 4u == 1u) ? 0 : 1250);
            for (uint32_t b = 0u; b < tc.coded_bits; ++b) {
                if (trial % 7u == 6u && b == 0u) {
                    llrs[b] = -32768; // exercises minimum-code clamping flag BOBCAT_V_CLAMPED
                } else {
                    const int32_t sgn = (get_bit_msb(ref_coded, b) == 0u) ? amp : -amp;
                    const int32_t noise = static_cast<int32_t>(rng.next() % 1401ULL) - 700;
                    llrs[b] = static_cast<int16_t>(sgn + noise);
                }
            }

            bobcat_rx_t rx{};
            rx.policy = &pol;
            rx.data = { llrs, tc.coded_bits, 16u };

            uint8_t ref_out[160];
            memset(ref_out, 0xCC, sizeof(ref_out));
            bobcat_soft_result_t ref_rep{};
            memset(&ref_rep, 0xCC, sizeof(ref_rep));
            const bobcat_status_t ref_st = bobcat_viterbi_wava_decode(
                &ctxs[0], &p, &rx, { ws, ws_bytes }, { ref_out, msg_bytes }, &ref_rep);

            for (size_t k = 1u; k < num_ctx; ++k) {
                uint8_t isa_out[160];
                memset(isa_out, 0xCC, sizeof(isa_out));
                bobcat_soft_result_t isa_rep{};
                memset(&isa_rep, 0xCC, sizeof(isa_rep));
                const bobcat_status_t isa_st = bobcat_viterbi_wava_decode(
                    &ctxs[k], &p, &rx, { ws, ws_bytes }, { isa_out, msg_bytes }, &isa_rep);
                REQUIRE(isa_st == ref_st);
                REQUIRE(memcmp(ref_out, isa_out, sizeof(ref_out)) == 0);
                if (ref_st == BOBCAT_OK) {
                    assert_results_identical(ref_rep, isa_rep);
                } else {
                    REQUIRE(memcmp(&ref_rep, &isa_rep, sizeof(ref_rep)) == 0);
                }
            }
        }
        free(ws);
    }

    // 1b. S4-P1-14 (S3A-P2-02): K=7 list-1 terminated/zero-tail u16 max_bm=6550 vs 6551 boundary, ties, start_state=63 & normalization residues
    {
        const uint32_t data_lens[4] = { 128u, 129u, 130u, 131u };
        const int16_t boundary_amps[4] = { 3275, 3276, 32767, 2400 };
        for (size_t di = 0u; di < 4u; ++di) {
            for (uint32_t term : { static_cast<uint32_t>(BOBCAT_ZERO_TAIL), static_cast<uint32_t>(BOBCAT_TRUNCATED) }) {
                bobcat_viterbi_wava_params_t p{};
                p.constraint = 7u;
                p.data_bits = data_lens[di];
                p.g0 = 0x4fu;
                p.g1 = 0x6du;
                p.invert = 0u;
                p.termination = term;
                p.puncture = 1ULL;
                p.period = 1u;
                p.list = 1u;
                p.profile = BOBCAT_TRELLIS_RAW;
                p.start_state = (term == BOBCAT_TRUNCATED) ? 63u : 0u;

                size_t ws_bytes = 0u;
                REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
                void *ws = alloc_ws(ws_bytes);
                const size_t msg_bytes = (p.data_bits + 7u) / 8u;
                const uint32_t total_steps = p.data_bits + ((term == BOBCAT_ZERO_TAIL) ? 6u : 0u);
                const uint32_t coded_bits = total_steps * 2u;
                const size_t coded_bytes = (coded_bits + 7u) / 8u;

                uint8_t msg[32]{}, coded[64]{};
                for (size_t j = 0u; j < msg_bytes; ++j) msg[j] = static_cast<uint8_t>(0x35u ^ (j * 29u + di));
                if ((p.data_bits & 7u) != 0u) msg[msg_bytes - 1u] &= static_cast<uint8_t>(0xFFu << (8u - (p.data_bits & 7u)));
                REQUIRE(bobcat_viterbi_wava_encode(&ctxs[0], &p, { msg, msg_bytes }, { ws, ws_bytes }, { coded, coded_bytes }) == BOBCAT_OK);

                for (size_t ai = 0u; ai < 4u; ++ai) {
                    int16_t llrs[300];
                    REQUIRE(coded_bits <= 300u);
                    // ai==0: exact max_bm == 6550 (all |llr| == 3275 -> takes conv_acs_k7_u16_avx512!)
                    // ai==1: exact max_bm == 6551 (only b==0 has |llr| == 3276, all others 3275 -> takes conv_acs_k7_list1_avx512 fallback!)
                    // ai==2: extreme saturation |llr| == 32767 (max_bm == 65534 -> fallback)
                    // ai==3: tie-heavy |llr| == 1600 with zero-LLR ties
                    const int16_t base_amp = (ai == 1u) ? static_cast<int16_t>(3275) : boundary_amps[ai];
                    for (uint32_t b = 0u; b < coded_bits; ++b) {
                        int16_t use_amp = base_amp;
                        if (ai == 1u && b == 0u) {
                            use_amp = 3276; // step 0 pair: 3276 + 3275 == 6551 exact! All other steps: 3275 + 3275 == 6550!
                        } else if (ai == 3u && (b % 17u == 0u) && (b + 4u < coded_bits)) {
                            use_amp = 0;
                        }
                        llrs[b] = (get_bit_msb(coded, b) == 0u) ? use_amp : static_cast<int16_t>(-use_amp);
                    }
                    int32_t computed_max_bm = 0;
                    for (uint32_t step = 0u; step < total_steps; ++step) {
                        const int32_t a0 = llrs[2u * step] < 0 ? -llrs[2u * step] : llrs[2u * step];
                        const int32_t a1 = llrs[2u * step + 1u] < 0 ? -llrs[2u * step + 1u] : llrs[2u * step + 1u];
                        if (a0 + a1 > computed_max_bm) computed_max_bm = a0 + a1;
                    }
                    if (ai == 0u) REQUIRE(computed_max_bm == 6550);
                    if (ai == 1u) REQUIRE(computed_max_bm == 6551);
                    if (ai == 2u) REQUIRE(computed_max_bm == 65534);

                    int16_t ref64_k7[64];
                    for (int r = 0; r < 64; ++r) ref64_k7[r] = 2400;
                    bobcat_rx_t rx{ &pol, { llrs, coded_bits, 16u }, { ref64_k7, 64u, 16u } };
                    uint8_t ref_out[32];
                    memset(ref_out, 0xCC, sizeof(ref_out));
                    bobcat_soft_result_t ref_rep{}, ref_diag{};
                    memset(&ref_rep, 0xCC, sizeof(ref_rep));
                    const bobcat_status_t ref_st = bobcat_viterbi_wava_decode(&ctxs[0], &p, &rx, { ws, ws_bytes }, { ref_out, msg_bytes }, &ref_rep);
                    REQUIRE(ref_st == BOBCAT_OK && ref_rep.verify.accepted == 1u && memcmp(ref_out, msg, msg_bytes) == 0);
                    const bobcat_status_t ref_dst = bobcat_workspace_soft_diag({ ws, ws_bytes }, &ref_diag);
                    for (size_t k = 1u; k < num_ctx; ++k) {
                        uint8_t isa_out[32];
                        memset(isa_out, 0xCC, sizeof(isa_out));
                        bobcat_soft_result_t isa_rep{}, isa_diag{};
                        memset(&isa_rep, 0xCC, sizeof(isa_rep));
                        const bobcat_status_t isa_st = bobcat_viterbi_wava_decode(&ctxs[k], &p, &rx, { ws, ws_bytes }, { isa_out, msg_bytes }, &isa_rep);
                        REQUIRE(isa_st == ref_st);
                        REQUIRE(memcmp(ref_out, isa_out, msg_bytes) == 0);
                        REQUIRE(memcmp(&ref_rep, &isa_rep, sizeof(ref_rep)) == 0);
                        if (ref_st != BOBCAT_OK) {
                            REQUIRE(bobcat_workspace_soft_diag({ ws, ws_bytes }, &isa_diag) == ref_dst);
                            if (ref_dst == BOBCAT_OK) REQUIRE(memcmp(&ref_diag, &isa_diag, sizeof(ref_diag)) == 0);
                        }
                    }
                }
                free(ws);
            }
        }
    }

    // 1c. S2BT-P0-01 / R3-P2-07: Sampled 32-vector CCSDS RS(255,223) cross-ISA encode parity +
    // independent rate-1/2 K=7 de-convolution & GF(2^8)/0x187 dual-basis 32-syndrome oracle
    {
        auto ccsds_gf_mul = [](uint8_t a, uint8_t b) noexcept -> uint8_t {
            uint8_t acc = 0u;
            for (uint32_t i = 0u; i < 8u; ++i) {
                if ((b & 1u) != 0u) acc ^= a;
                const bool hi = (a & 0x80u) != 0u;
                a = static_cast<uint8_t>(a << 1u);
                if (hi) a ^= 0x87u; // CCSDS 131.0-B primitive polynomial x^8 + x^7 + x^2 + x + 1 (0x187)
                b >>= 1u;
            }
            return acc;
        };
        auto ccsds_dual_to_conv = [](uint8_t x) noexcept -> uint8_t {
            static constexpr uint64_t kDualToConv = 0x9460b3371c3edd9bULL;
            uint32_t out = 0u;
            for (uint32_t i = 0u; i < 8u; ++i) {
                const uint32_t row = static_cast<uint32_t>((kDualToConv >> (56u - 8u * i)) & 0xFFu);
                uint32_t v = static_cast<uint32_t>(x) & row;
                v ^= v >> 4u; v ^= v >> 2u; v ^= v >> 1u;
                out |= (v & 1u) << i;
            }
            return static_cast<uint8_t>(out);
        };
        uint8_t gf_exp[512]{};
        uint8_t cur_a = 1u;
        for (uint32_t e = 0u; e < 255u; ++e) {
            gf_exp[e] = cur_a;
            gf_exp[e + 255u] = cur_a;
            cur_a = ccsds_gf_mul(cur_a, 2u);
        }
        auto bit_parity7 = [](uint32_t v) noexcept -> uint32_t {
            v ^= v >> 4u; v ^= v >> 2u; v ^= v >> 1u;
            return v & 1u;
        };

        bobcat_viterbi_wava_params_t pcc{};
        pcc.constraint = 7u; pcc.data_bits = 2040u; pcc.g0 = 0x4fu; pcc.g1 = 0x6du; pcc.invert = 2u;
        pcc.termination = BOBCAT_ZERO_TAIL; pcc.puncture = 1ULL; pcc.period = 1u; pcc.list = 32u;
        pcc.profile = BOBCAT_TRELLIS_CCSDS_RS; pcc.interleave = 1u;
        size_t ws_bytes = 0u;
        REQUIRE(bobcat_viterbi_wava_workspace_bytes(&pcc, &ws_bytes) == BOBCAT_OK);
        void *ws = alloc_ws(ws_bytes);
        uint8_t msg[223]{}, coded_ref[512]{}, coded_isa[512]{}, dec_msg[223]{};
        int16_t ccsds_llrs[4092]{};
        int16_t ref64_cc[64];
        for (int r = 0; r < 64; ++r) ref64_cc[r] = 2400;
        for (uint32_t bv = 0u; bv < 32u; ++bv) {
            memset(msg, 0, sizeof(msg));
            msg[(bv * 7u) % 223u] = static_cast<uint8_t>(1u << (bv & 7u));
            REQUIRE(bobcat_viterbi_wava_encode(&ctxs[0], &pcc, { msg, 223u }, { ws, ws_bytes }, { coded_ref, 512u }) == BOBCAT_OK);
            for (size_t k = 1u; k < num_ctx; ++k) {
                REQUIRE(bobcat_viterbi_wava_encode(&ctxs[k], &pcc, { msg, 223u }, { ws, ws_bytes }, { coded_isa, 512u }) == BOBCAT_OK);
                REQUIRE(memcmp(coded_ref, coded_isa, 512u) == 0);
            }
            // Independent rate-1/2 K=7 (0x4f, 0x6d, invert=2) de-convolution recovering the 255-byte dual-basis RS codeword
            uint8_t rs_dual[255]{};
            uint32_t reg = 0u;
            for (uint32_t step = 0u; step < 2046u; ++step) {
                const uint32_t y0 = get_bit_msb(coded_ref, 2u * step);
                const uint32_t y1 = get_bit_msb(coded_ref, 2u * step + 1u);
                // g0 = 0x4f = 0b1001111 -> bit 0 is input bit u, bits 1..6 are shift-register history
                const uint32_t hist_par = bit_parity7((reg << 1u) & 0x4eu);
                const uint32_t u = y0 ^ hist_par;
                reg = ((reg << 1u) | u) & 0x7fu;
                const uint32_t exp_y1 = bit_parity7(reg & 0x6du) ^ 1u; // invert=2 inverts C2
                REQUIRE(y1 == exp_y1);
                if (step < 2040u) {
                    if (u != 0u) rs_dual[step >> 3u] |= static_cast<uint8_t>(1u << (7u - (step & 7u)));
                } else {
                    REQUIRE(u == 0u); // zero-tail termination bits
                }
            }
            REQUIRE(memcmp(rs_dual, msg, 223u) == 0); // systematic message bytes intact
            // Independent GF(2^8)/0x187 (fcr=112, prim=11) 32-syndrome check in conventional basis
            uint8_t rs_conv[255]{};
            for (uint32_t i = 0u; i < 255u; ++i) rs_conv[i] = ccsds_dual_to_conv(rs_dual[i]);
            for (uint32_t j = 0u; j < 32u; ++j) {
                const uint8_t root = gf_exp[(11u * (112u + j)) % 255u];
                uint8_t syn = 0u;
                for (uint32_t i = 0u; i < 255u; ++i) {
                    syn = static_cast<uint8_t>(ccsds_gf_mul(syn, root) ^ rs_conv[i]);
                }
                REQUIRE(syn == 0u);
            }
            if (bv < 4u) {
                for (uint32_t b = 0u; b < 4092u; ++b) {
                    ccsds_llrs[b] = (get_bit_msb(coded_ref, b) == 0u) ? 2400 : -2400;
                }
                bobcat_rx_t rx_cc{ &pol, { ccsds_llrs, 4092u, 16u }, { ref64_cc, 64u, 16u } };
                bobcat_soft_result_t rep_cc{};
                REQUIRE(bobcat_viterbi_wava_decode(&ctxs[0], &pcc, &rx_cc, { ws, ws_bytes }, { dec_msg, 223u }, &rep_cc) == BOBCAT_OK);
                REQUIRE(rep_cc.verify.accepted == 1u && memcmp(dec_msg, msg, 223u) == 0);
            }
        }
        free(ws);
    }

    // 2. Differential sweep across Concatenated CCSDS_RS (exercises dual-basis GFNI vs pshufb vs scalar)
    {
        bobcat_viterbi_wava_params_t p{};
        p.constraint = 7u;
        p.data_bits = 2040u;
        p.g0 = 0x4fu;
        p.g1 = 0x6du;
        p.invert = 2u;
        p.termination = BOBCAT_ZERO_TAIL;
        p.puncture = 1ULL;
        p.period = 1u;
        p.list = 32u;
        p.profile = BOBCAT_TRELLIS_CCSDS_RS;
        p.interleave = 1u;

        size_t ws_bytes = 0u;
        REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
        void *ws = alloc_ws(ws_bytes);

        for (uint32_t trial = 0u; trial < 6u; ++trial) {
            uint8_t msg[223];
            for (size_t j = 0u; j < 223u; ++j) msg[j] = static_cast<uint8_t>(rng.next() & 0xFFu);

            uint8_t ref_coded[512] = { 0 };
            REQUIRE(bobcat_viterbi_wava_encode(&ctxs[0], &p, { msg, 223u }, { ws, ws_bytes }, { ref_coded, 512u }) == BOBCAT_OK);
            for (size_t k = 1u; k < num_ctx; ++k) {
                uint8_t isa_coded[512] = { 0 };
                REQUIRE(bobcat_viterbi_wava_encode(&ctxs[k], &p, { msg, 223u }, { ws, ws_bytes }, { isa_coded, 512u }) == BOBCAT_OK);
                REQUIRE(memcmp(ref_coded, isa_coded, 512u) == 0);
            }

            int16_t llrs[4092];
            const int32_t amp = (trial < 4u) ? 620 : 120;
            for (uint32_t b = 0u; b < 4092u; ++b) {
                const int32_t sgn = (get_bit_msb(ref_coded, b) == 0u) ? amp : -amp;
                const int32_t noise = static_cast<int32_t>(rng.next() % 1101ULL) - 550;
                llrs[b] = static_cast<int16_t>(sgn + noise);
            }
            bobcat_rx_t rx{};
            rx.policy = &pol;
            rx.data = { llrs, 4092u, 16u };

            uint8_t ref_out[223];
            memset(ref_out, 0xCC, sizeof(ref_out));
            bobcat_soft_result_t ref_rep{};
            memset(&ref_rep, 0xCC, sizeof(ref_rep));
            const bobcat_status_t ref_st = bobcat_viterbi_wava_decode(
                &ctxs[0], &p, &rx, { ws, ws_bytes }, { ref_out, 223u }, &ref_rep);

            for (size_t k = 1u; k < num_ctx; ++k) {
                uint8_t isa_out[223];
                memset(isa_out, 0xCC, sizeof(isa_out));
                bobcat_soft_result_t isa_rep{};
                memset(&isa_rep, 0xCC, sizeof(isa_rep));
                const bobcat_status_t isa_st = bobcat_viterbi_wava_decode(
                    &ctxs[k], &p, &rx, { ws, ws_bytes }, { isa_out, 223u }, &isa_rep);
                REQUIRE(isa_st == ref_st);
                REQUIRE(memcmp(ref_out, isa_out, 223u) == 0);
                if (ref_st == BOBCAT_OK) {
                    assert_results_identical(ref_rep, isa_rep);
                } else {
                    REQUIRE(memcmp(&ref_rep, &isa_rep, sizeof(ref_rep)) == 0);
                }
            }
        }
        free(ws);
    }

    // 3. Differential sweep across FM0 & Miller MLSE (list = 1 and list = 8, width = 8)
    for (uint32_t lc = BOBCAT_FM0; lc <= BOBCAT_MILLER; ++lc) {
        for (uint32_t list : { 1u, 8u }) {
            bobcat_mlse_params_t p{};
            p.line_code = lc;
            p.data_bits = 128u;
            p.m = (lc == BOBCAT_FM0) ? 1u : 4u;
            p.list = list;
            p.last_level = 1u;
            p.last_bit = (lc == BOBCAT_FM0) ? 0u : 1u;

            size_t ws_bytes = 0u;
            REQUIRE(bobcat_mlse_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
            void *ws = alloc_ws(ws_bytes);

            for (uint32_t trial = 0u; trial < 16u; ++trial) {
                int8_t llrs8[256];
                for (uint32_t i = 0u; i < 256u; ++i) {
                    llrs8[i] = static_cast<int8_t>(static_cast<int32_t>(rng.next() % 256ULL) - 128);
                }
                bobcat_rx_t rx{};
                rx.policy = &pol;
                rx.data = { llrs8, 256u, 8u };

                uint8_t ref_out[16];
                memset(ref_out, 0xCC, sizeof(ref_out));
                bobcat_soft_result_t ref_rep{};
                memset(&ref_rep, 0xCC, sizeof(ref_rep));
                const bobcat_status_t ref_st = bobcat_mlse_decode(
                    &ctxs[0], &p, &rx, { ws, ws_bytes }, { ref_out, 16u }, &ref_rep);

                for (size_t k = 1u; k < num_ctx; ++k) {
                    uint8_t isa_out[16];
                    memset(isa_out, 0xCC, sizeof(isa_out));
                    bobcat_soft_result_t isa_rep{};
                    memset(&isa_rep, 0xCC, sizeof(isa_rep));
                    const bobcat_status_t isa_st = bobcat_mlse_decode(
                        &ctxs[k], &p, &rx, { ws, ws_bytes }, { isa_out, 16u }, &isa_rep);
                    REQUIRE(isa_st == ref_st);
                    REQUIRE(memcmp(ref_out, isa_out, 16u) == 0);
                    if (ref_st == BOBCAT_OK) {
                        assert_results_identical(ref_rep, isa_rep);
                    } else {
                        REQUIRE(memcmp(&ref_rep, &isa_rep, sizeof(ref_rep)) == 0);
                    }
                }
            }
            free(ws);
        }
    }

    printf("test_viterbi_differential: ALL PASSED across %zu active ISAs\n", num_ctx);
    return 0;
}
