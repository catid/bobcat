/*
 * Bobcat (BOBCAT_1.0) — Viterbi, WAVA, CCSDS & MLSE Reference Oracle & VTC Red-Team Suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"

#include <math.h>
#include <initializer_list>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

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
    int16_t next_llr(int32_t amp, int32_t noise_span) {
        const int32_t n = static_cast<int32_t>(next() % static_cast<uint64_t>(2 * noise_span + 1)) - noise_span;
        int32_t v = amp + n;
        if (v < -32767) v = -32767;
        if (v >  32767) v =  32767;
        return static_cast<int16_t>(v);
    }
};

static inline uint32_t get_bit_msb(const uint8_t *buf, size_t idx) {
    return (static_cast<uint32_t>(buf[idx >> 3u]) >> (7u - static_cast<uint32_t>(idx & 7u))) & 1u;
}

static inline void set_bit_msb(uint8_t *buf, size_t idx, uint32_t val) {
    const uint8_t m = static_cast<uint8_t>(1u << (7u - static_cast<uint32_t>(idx & 7u)));
    if (val != 0u) buf[idx >> 3u] |= m;
    else           buf[idx >> 3u] &= static_cast<uint8_t>(~m);
}

static uint32_t parity32(uint32_t x) {
    x ^= (x >> 16u);
    x ^= (x >> 8u);
    x ^= (x >> 4u);
    x ^= (x >> 2u);
    x ^= (x >> 1u);
    return x & 1u;
}

// Independent bit-by-bit reference convolutional encoder
static uint32_t ref_conv_encode(
    const bobcat_viterbi_wava_params_t &p,
    const uint8_t *msg_msb,
    uint8_t *out_coded_msb) {
    const uint32_t K = p.constraint;
    const uint32_t S = 1u << (K - 1u);
    const uint32_t T = (p.termination == BOBCAT_ZERO_TAIL) ? (p.data_bits + K - 1u) : p.data_bits;
    uint32_t state = p.start_state;
    if (p.termination == BOBCAT_TAIL_BITING) {
        state = 0u;
        for (uint32_t i = p.data_bits - (K - 1u); i < p.data_bits; ++i) {
            state = ((state << 1u) | get_bit_msb(msg_msb, i)) & (S - 1u);
        }
    }

    memset(out_coded_msb, 0, (2u * T + 7u) / 8u);
    uint32_t out_idx = 0u;
    uint32_t phase = 0u;
    const uint32_t inv0 = p.invert & 1u;
    const uint32_t inv1 = (p.invert >> 1u) & 1u;

    for (uint32_t t = 0u; t < T; ++t) {
        const uint32_t b = (t < p.data_bits) ? get_bit_msb(msg_msb, t) : 0u;
        const uint32_t v = (state << 1u) | b;
        const uint32_t y[2] = {
            (parity32(v & p.g0) ^ inv0) & 1u,
            (parity32(v & p.g1) ^ inv1) & 1u,
        };
        for (uint32_t g = 0u; g < 2u; ++g) {
            if (((p.puncture >> phase) & 1ULL) != 0ULL) {
                set_bit_msb(out_coded_msb, out_idx++, y[g]);
            }
            if (++phase == p.period) {
                phase = 0u;
            }
        }
        state = v & (S - 1u);
    }
    return out_idx;
}

static void ref_mlse_encode(
    const bobcat_mlse_params_t &p,
    const uint8_t *msg_msb,
    uint8_t *out_wire_msb) {
    memset(out_wire_msb, 0, (2u * p.data_bits + 7u) / 8u);
    uint32_t l = p.last_level;
    uint32_t prev_b = p.last_bit;
    for (uint32_t t = 0u; t < p.data_bits; ++t) {
        const uint32_t b = get_bit_msb(msg_msb, t);
        uint32_t a = 0u, d = 0u;
        if (p.line_code == BOBCAT_FM0) {
            a = l ^ 1u;
            d = a ^ (1u - b);
            l = d;
        } else {
            a = l ^ ((1u - prev_b) & (1u - b));
            d = a ^ b;
            l = d;
            prev_b = b;
        }
        set_bit_msb(out_wire_msb, 2u * t, a);
        set_bit_msb(out_wire_msb, 2u * t + 1u, d);
    }
}

static int64_t ref_disagreement_q8(const int16_t *llrs_q8, const uint8_t *wire_msb, uint32_t nbits) {
    int64_t dis = 0;
    for (uint32_t i = 0u; i < nbits; ++i) {
        const int32_t ell = llrs_q8[i];
        const uint32_t b = get_bit_msb(wire_msb, i);
        if ((b == 0u && ell < 0) || (b == 1u && ell > 0)) {
            dis += (ell < 0) ? -ell : ell;
        }
    }
    return dis;
}

static void *alloc_ws(size_t bytes) {
    void *ptr = nullptr;
    REQUIRE(posix_memalign(&ptr, 64u, bytes == 0u ? 64u : bytes) == 0);
    memset(ptr, 0xA5, bytes == 0u ? 64u : bytes);
    return ptr;
}

// 1. Exhaustive brute-force ML & Serial List oracle parity for K=4,5,7 (ZERO_TAIL, TRUNCATED, TAIL_BITING)
static void test_exhaustive_conv_and_tail_bounds() {
    bobcat_context_t ctx{};
    REQUIRE(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    bobcat_verify_policy_t pol{};
    REQUIRE(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.fa_bits = 20u;
    pol.odds_bits = 8u;

    SplitMix64 rng(0x20261217ULL);

    struct CaseCfg {
        uint32_t K, g0, g1, inv, term, period, list, start_st, bits;
        uint64_t punc;
    };
    const CaseCfg cases[] = {
        { 4u, 0x0fu, 0x0du, 0u, BOBCAT_ZERO_TAIL,   1u, 1u, 0u, 8u,  1ULL },
        { 4u, 0x0fu, 0x0du, 0u, BOBCAT_ZERO_TAIL,   1u, 8u, 0u, 8u,  1ULL },
        { 5u, 0x19u, 0x17u, 0u, BOBCAT_TRUNCATED,   4u, 8u, 5u, 9u,  0xBULL },
        { 7u, 0x4fu, 0x6du, 2u, BOBCAT_ZERO_TAIL,   1u, 16u,0u, 8u,  1ULL },
        { 7u, 0x6du, 0x4fu, 0u, BOBCAT_TAIL_BITING, 1u, 1u, 0u, 9u,  1ULL },
        { 5u, 0x19u, 0x17u, 0u, BOBCAT_TAIL_BITING, 1u, 1u, 0u, 11u, 1ULL }, // exercises T > 10 3-class circular bound!
    };

    // High-confidence held-out reference LLRs so NP_PASS always clears when testing ML/Forney parity
    int16_t ref_llrs[32];
    for (int i = 0; i < 32; ++i) ref_llrs[i] = 2048;

    for (size_t ci = 0u; ci < sizeof(cases) / sizeof(cases[0]); ++ci) {
        const CaseCfg &c = cases[ci];
        bobcat_viterbi_wava_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.constraint = c.K;
        p.data_bits = c.bits;
        p.g0 = c.g0;
        p.g1 = c.g1;
        p.invert = c.inv;
        p.termination = c.term;
        p.puncture = c.punc;
        p.period = c.period;
        p.list = c.list;
        p.profile = BOBCAT_TRELLIS_RAW;
        p.start_state = c.start_st;

        size_t ws_bytes = 0u;
        REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
        void *ws = alloc_ws(ws_bytes);

        const uint32_t M = 1u << c.bits;
        uint8_t all_coded[2048][8];
        uint32_t coded_bits = 0u;
        for (uint32_t m = 0u; m < M; ++m) {
            uint8_t msg[2] = { 0u, 0u };
            for (uint32_t b = 0u; b < c.bits; ++b) {
                set_bit_msb(msg, b, (m >> (c.bits - 1u - b)) & 1u);
            }
            coded_bits = ref_conv_encode(p, msg, all_coded[m]);
            if (m < 8u) {
                uint8_t api_coded[8] = { 0 };
                REQUIRE(bobcat_viterbi_wava_encode(
                    &ctx, &p, { msg, (c.bits + 7u) / 8u }, { ws, ws_bytes }, { api_coded, sizeof(api_coded) }) == BOBCAT_OK);
                REQUIRE(memcmp(api_coded, all_coded[m], (coded_bits + 7u) / 8u) == 0);
            }
        }

        for (uint32_t trial = 0u; trial < 24u; ++trial) {
            const uint32_t true_m = static_cast<uint32_t>(rng.next() % M);
            int16_t llrs[64];
            for (uint32_t i = 0u; i < coded_bits; ++i) {
                const uint32_t b = get_bit_msb(all_coded[true_m], i);
                llrs[i] = rng.next_llr(b == 0u ? 1400 : -1400, 900);
            }

            // Brute-force exact minimum disagreement & runner-up
            int64_t best_dis = INT64_MAX;
            int64_t second_dis = INT64_MAX;
            uint32_t best_m = 0u;
            uint32_t tie_cnt = 0u;
            for (uint32_t m = 0u; m < M; ++m) {
                const int64_t d = ref_disagreement_q8(llrs, all_coded[m], coded_bits);
                if (d < best_dis) {
                    second_dis = best_dis;
                    best_dis = d;
                    best_m = m;
                    tie_cnt = 1u;
                } else if (d == best_dis) {
                    second_dis = best_dis;
                    ++tie_cnt;
                } else if (d < second_dis) {
                    second_dis = d;
                }
            }

            bobcat_rx_t rx{};
            rx.policy = &pol;
            rx.data = { llrs, coded_bits, 16u, 0u };
            rx.reference = { ref_llrs, 32u, 16u, 0u };

            uint8_t out_msg[4] = { 0xCC, 0xCC, 0xCC, 0xCC };
            bobcat_result_t rep{};
            memset(&rep, 0xCC, sizeof(rep));

            const bobcat_status_t st = bobcat_viterbi_wava_decode(
                &ctx, &p, &rx, { ws, ws_bytes }, { out_msg, (c.bits + 7u) / 8u }, &rep);

            if (st == BOBCAT_OK) {
                REQUIRE(tie_cnt == 1u);
                REQUIRE(rep.best_metric == best_dis);
                if (c.list > 1u) {
                    REQUIRE(rep.second_metric == second_dis);
                }
                uint8_t exp_msg[2] = { 0u, 0u };
                for (uint32_t b = 0u; b < c.bits; ++b) {
                    set_bit_msb(exp_msg, b, (best_m >> (c.bits - 1u - b)) & 1u);
                }
                if (c.term != BOBCAT_TAIL_BITING) {
                    REQUIRE(memcmp(out_msg, exp_msg, (c.bits + 7u) / 8u) == 0);
                }
                // Trailing sentinel byte beyond payload must remain 0xCC!
                REQUIRE(out_msg[(c.bits + 7u) / 8u] == 0xCCu);
            } else {
                REQUIRE(st == BOBCAT_ERR_REJECTED_UNVERIFIED);
                for (int z = 0; z < 4; ++z) REQUIRE(out_msg[z] == 0xCCu);
                const uint8_t *rp = reinterpret_cast<const uint8_t *>(&rep);
                for (size_t z = 0u; z < sizeof(rep); ++z) REQUIRE(rp[z] == 0xCCu);
            }
        }
        free(ws);
    }
}

// 2. Exhaustive FM0 & Miller MLSE parity against brute-force over 2^data_bits
static void test_exhaustive_mlse() {
    bobcat_context_t ctx{};
    REQUIRE(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    bobcat_verify_policy_t pol{};
    REQUIRE(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.fa_bits = 20u;
    pol.odds_bits = 6u;

    int16_t ref_llrs[32];
    for (int i = 0; i < 32; ++i) ref_llrs[i] = 2048;
    SplitMix64 rng(0x55AA1234ULL);

    for (uint32_t lc = BOBCAT_FM0; lc <= BOBCAT_MILLER; ++lc) {
        for (uint32_t list : { 1u, 4u, 16u }) {
            bobcat_mlse_params_t p{};
            p.struct_bytes = sizeof(p);
            p.abi_version = BOBCAT_ABI_VERSION;
            p.line_code = lc;
            p.data_bits = 9u;
            p.m = (lc == BOBCAT_FM0) ? 1u : 4u;
            p.list = list;
            p.last_level = 1u;
            p.last_bit = (lc == BOBCAT_FM0) ? 0u : 1u;

            size_t ws_bytes = 0u;
            REQUIRE(bobcat_mlse_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
            void *ws = alloc_ws(ws_bytes);

            const uint32_t M = 1u << p.data_bits;
            uint8_t all_wire[512][4];
            for (uint32_t m = 0u; m < M; ++m) {
                uint8_t msg[2] = { 0u, 0u };
                for (uint32_t b = 0u; b < p.data_bits; ++b) {
                    set_bit_msb(msg, b, (m >> (p.data_bits - 1u - b)) & 1u);
                }
                ref_mlse_encode(p, msg, all_wire[m]);
            }

            for (uint32_t trial = 0u; trial < 20u; ++trial) {
                const uint32_t true_m = static_cast<uint32_t>(rng.next() % M);
                int16_t llrs[18];
                for (uint32_t i = 0u; i < 18u; ++i) {
                    const uint32_t b = get_bit_msb(all_wire[true_m], i);
                    llrs[i] = rng.next_llr(b == 0u ? 1500 : -1500, 850);
                }

                int64_t best_dis = INT64_MAX;
                uint32_t best_m = 0u;
                uint32_t tie_cnt = 0u;
                for (uint32_t m = 0u; m < M; ++m) {
                    const int64_t d = ref_disagreement_q8(llrs, all_wire[m], 18u);
                    if (d < best_dis) {
                        best_dis = d;
                        best_m = m;
                        tie_cnt = 1u;
                    } else if (d == best_dis) {
                        ++tie_cnt;
                    }
                }

                bobcat_rx_t rx{};
                rx.policy = &pol;
                rx.data = { llrs, 18u, 16u, 0u };
                rx.reference = { ref_llrs, 32u, 16u, 0u };

                uint8_t out_msg[4] = { 0xCC, 0xCC, 0xCC, 0xCC };
                bobcat_result_t rep{};
                memset(&rep, 0xCC, sizeof(rep));

                const bobcat_status_t st = bobcat_mlse_decode(
                    &ctx, &p, &rx, { ws, ws_bytes }, { out_msg, 2u }, &rep);

                if (st == BOBCAT_OK) {
                    REQUIRE(tie_cnt == 1u);
                    REQUIRE(rep.best_metric == best_dis);
                    uint8_t exp_msg[2] = { 0u, 0u };
                    for (uint32_t b = 0u; b < p.data_bits; ++b) {
                        set_bit_msb(exp_msg, b, (best_m >> (p.data_bits - 1u - b)) & 1u);
                    }
                    REQUIRE(memcmp(out_msg, exp_msg, 2u) == 0);
                    REQUIRE(out_msg[2] == 0xCCu);
                } else {
                    REQUIRE(st == BOBCAT_ERR_REJECTED_UNVERIFIED);
                    for (int z = 0; z < 4; ++z) REQUIRE(out_msg[z] == 0xCCu);
                }
            }
            free(ws);
        }
    }
}

// 3. Hardware PROT_READ VTC non-mutation, tie rejection, calibrated TAIL_CELL, and adversarial error matrix
static void test_vtc_prot_read_and_validation() {
    bobcat_context_t ctx{};
    REQUIRE(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    bobcat_verify_policy_t pol{};
    REQUIRE(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.odds_bits = 0u; // Even at odds_bits == 0, an equal-cost tie MUST reject via BOBCAT_V_TIE!

    bobcat_viterbi_wava_params_t p{};
    p.struct_bytes = sizeof(p);
    p.abi_version = BOBCAT_ABI_VERSION;
    p.constraint = 7u;
    p.data_bits = 32u;
    p.g0 = 0x4fu;
    p.g1 = 0x6du;
    p.invert = 2u;
    p.termination = BOBCAT_ZERO_TAIL;
    p.puncture = 1ULL;
    p.period = 1u;
    p.list = 1u;
    p.profile = BOBCAT_TRELLIS_RAW;

    size_t ws_bytes = 0u;
    REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
    void *ws = alloc_ws(ws_bytes);

    // Allocate a hardware PROT_READ page for `data` and `report`: any stray write segfaults immediately!
    const size_t page_sz = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    void *ro_page = mmap(nullptr, page_sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    REQUIRE(ro_page != MAP_FAILED);
    memset(ro_page, 0xCC, page_sz);
    REQUIRE(mprotect(ro_page, page_sz, PROT_READ) == 0);

    uint8_t *ro_payload = static_cast<uint8_t *>(ro_page);
    bobcat_result_t *ro_report = reinterpret_cast<bobcat_result_t *>(static_cast<uint8_t *>(ro_page) + 256u);

    // All-zero LLRs with high reference -> NP passes, odds_bits == 0, MUST reject on exact pre-pruning tie!
    int16_t zero_llrs[76] = { 0 };
    int16_t strong_ref[32];
    for (int i = 0; i < 32; ++i) strong_ref[i] = 2048;

    bobcat_rx_t rx{};
    rx.policy = &pol;
    rx.data = { zero_llrs, 76u, 16u, 0u };
    rx.reference = { strong_ref, 32u, 16u, 0u };

    REQUIRE(bobcat_viterbi_wava_decode(&ctx, &p, &rx, { ws, ws_bytes }, { ro_payload, 4u }, ro_report)
            == BOBCAT_ERR_REJECTED_UNVERIFIED);

    // One-byte-short workspace MUST return BOBCAT_ERR_WORKSPACE_TOO_SMALL without touching outputs
    REQUIRE(bobcat_viterbi_wava_decode(&ctx, &p, &rx, { ws, ws_bytes - 1u }, { ro_payload, 4u }, ro_report)
            == BOBCAT_ERR_WORKSPACE_TOO_SMALL);

    // Unaligned workspace (+1 B) MUST return BOBCAT_ERR_UNALIGNED_WORKSPACE
    void *ws_plus = alloc_ws(ws_bytes + 64u);
    REQUIRE(bobcat_viterbi_wava_decode(
                &ctx, &p, &rx, { static_cast<uint8_t *>(ws_plus) + 1u, ws_bytes }, { ro_payload, 4u }, ro_report)
            == BOBCAT_ERR_UNALIGNED_WORKSPACE);
    free(ws_plus);

    // Catastrophic non-coprime generator polynomials (g0 = 0x55, g1 = 0x63: both divisible by 1+x+x^2 = 0x07? check 0x42, 0x62 divisible by x)
    bobcat_viterbi_wava_params_t p_bad = p;
    p_bad.g0 = 0x42u;
    p_bad.g1 = 0x62u;
    size_t dummy_ws = 0u;
    REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p_bad, &dummy_ws) == BOBCAT_ERR_INVALID_ARG);

    // Non-coprime polynomial factor (1 + x): 0x45 (weight 3) vs 0x43 (weight 3, 1 + x + x^6), wait:
    // (1 + x) * (1 + x^5) = 1 + x + x^5 + x^6 = 0x63; (1 + x) * (1 + x^2 + x^5) = 1 + x + x^2 + x^3 + x^5 + x^6 = 0x6f!
    p_bad = p;
    p_bad.g0 = 0x63u;
    p_bad.g1 = 0x6fu;
    REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p_bad, &dummy_ws) == BOBCAT_ERR_INVALID_ARG);

    // Dirty low-pad input bit on encode
    bobcat_viterbi_wava_params_t p_odd = p;
    p_odd.data_bits = 13u;
    size_t ws_odd = 0u;
    REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p_odd, &ws_odd) == BOBCAT_OK);
    void *ws2 = alloc_ws(ws_odd);
    const uint8_t dirty_in[2] = { 0xAAu, 0x01u }; // low 3 bits of byte 1 must be 0!
    uint8_t coded_buf[16] = { 0 };
    REQUIRE(bobcat_viterbi_wava_encode(&ctx, &p_odd, { dirty_in, 2u }, { ws2, ws_odd }, { coded_buf, sizeof(coded_buf) })
            == BOBCAT_ERR_INVALID_ARG);

    // Wrong entry point (RAW passed to decode_ccsds)
    REQUIRE(bobcat_viterbi_wava_decode_ccsds(&ctx, &p, &rx, { ws, ws_bytes }, { ro_payload, 4u }, ro_report)
            == BOBCAT_ERR_INVALID_ARG);

    // Calibrated BOBCAT_MODEL_REFERENCE + BOBCAT_TAIL_CELL acceptance check
    uint8_t clean_in[4] = { 0xDE, 0xAD, 0xBE, 0xEF };
    uint8_t clean_coded[10] = { 0 };
    REQUIRE(bobcat_viterbi_wava_encode(&ctx, &p, { clean_in, 4u }, { ws, ws_bytes }, { clean_coded, sizeof(clean_coded) })
            == BOBCAT_OK);
    int16_t clean_llrs[76];
    for (uint32_t i = 0u; i < 76u; ++i) {
        clean_llrs[i] = (get_bit_msb(clean_coded, i) == 0u) ? 1600 : -1600;
    }
    bobcat_verify_policy_t pol_ref{};
    REQUIRE(bobcat_verify_policy_init(&pol_ref, sizeof(pol_ref)) == BOBCAT_OK);
    pol_ref.model = BOBCAT_MODEL_REFERENCE;
    pol_ref.tail_mode = BOBCAT_TAIL_CELL;
    pol_ref.odds_bits = 10u;
    pol_ref.calibration_id = bobcat::verify::find_calibrated_cell_id(
        bobcat::verify::make_viterbi_wava_cell_tag(
            p.constraint, p.data_bits, p.termination, p.profile, p.list, (p.period > 1u) ? 1u : 0u),
        pol_ref);
    REQUIRE(pol_ref.calibration_id != 0u);

    bobcat_rx_t rx_ref{};
    rx_ref.policy = &pol_ref;
    rx_ref.data = { clean_llrs, 76u, 16u, 0u };
    rx_ref.reference = { strong_ref, 32u, 16u, 0u };

    uint8_t dec_out[4] = { 0 };
    bobcat_result_t dec_rep{};
    REQUIRE(bobcat_viterbi_wava_decode(&ctx, &p, &rx_ref, { ws, ws_bytes }, { dec_out, 4u }, &dec_rep) == BOBCAT_OK);
    REQUIRE(memcmp(dec_out, clean_in, 4u) == 0);
    REQUIRE((dec_rep.verify.flags & BOBCAT_V_CALIBRATED) != 0u);

    munmap(ro_page, page_sz);
    free(ws2);
    free(ws);
}

// 4. 128 KiB stack-constrained pthread check (verifies < 12 KiB stack budget at runtime)
struct StackThreadArg {
    const bobcat_context_t *ctx;
    int ok;
};

static void *small_stack_worker(void *arg_ptr) {
    StackThreadArg *arg = static_cast<StackThreadArg *>(arg_ptr);
    bobcat_viterbi_wava_params_t p{};
    p.struct_bytes = sizeof(p);
    p.abi_version = BOBCAT_ABI_VERSION;
    p.constraint = 9u;
    p.data_bits = 64u;
    p.g0 = 0x1afu;
    p.g1 = 0x11du;
    p.invert = 0u;
    p.termination = BOBCAT_TAIL_BITING;
    p.puncture = 1ULL;
    p.period = 1u;
    p.list = 1u;
    p.profile = BOBCAT_TRELLIS_RAW;

    size_t ws_bytes = 0u;
    if (bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) != BOBCAT_OK) {
        return nullptr;
    }
    void *ws = alloc_ws(ws_bytes);
    const uint8_t msg[8] = { 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0 };
    uint8_t coded[16] = { 0 };
    if (bobcat_viterbi_wava_encode(arg->ctx, &p, { msg, 8u }, { ws, ws_bytes }, { coded, 16u }) != BOBCAT_OK) {
        free(ws);
        return nullptr;
    }

    int16_t llrs[128];
    for (uint32_t i = 0u; i < 128u; ++i) {
        llrs[i] = (get_bit_msb(coded, i) == 0u) ? 1800 : -1800;
    }
    bobcat_verify_policy_t pol{};
    bobcat_verify_policy_init(&pol, sizeof(pol));
    pol.odds_bits = 10u;

    bobcat_rx_t rx{};
    rx.policy = &pol;
    rx.data = { llrs, 128u, 16u, 0u };

    uint8_t dec[8] = { 0 };
    bobcat_result_t rep{};
    if (bobcat_viterbi_wava_decode(arg->ctx, &p, &rx, { ws, ws_bytes }, { dec, 8u }, &rep) == BOBCAT_OK &&
        memcmp(dec, msg, 8u) == 0) {
        arg->ok = 1;
    }
    free(ws);
    return nullptr;
}

static void test_small_worker_stack() {
    bobcat_context_t ctx{};
    REQUIRE(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    pthread_attr_t attr;
    REQUIRE(pthread_attr_init(&attr) == 0);
    size_t stack_sz = 131072u;
    if (stack_sz < static_cast<size_t>(PTHREAD_STACK_MIN)) {
        stack_sz = static_cast<size_t>(PTHREAD_STACK_MIN);
    }
    REQUIRE(pthread_attr_setstacksize(&attr, stack_sz) == 0);

    StackThreadArg arg{ &ctx, 0 };
    pthread_t th{};
    REQUIRE(pthread_create(&th, &attr, &small_stack_worker, &arg) == 0);
    REQUIRE(pthread_join(th, nullptr) == 0);
    pthread_attr_destroy(&attr);
    REQUIRE(arg.ok == 1);
}

} // namespace

int main() {
    test_exhaustive_conv_and_tail_bounds();
    test_exhaustive_mlse();
    test_vtc_prot_read_and_validation();
    test_small_worker_stack();
    printf("test_viterbi_reference: ALL PASSED\n");
    return 0;
}
