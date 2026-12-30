/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Freestanding scalar reference & shared LUTs for Viterbi/WAVA/MLSE
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VITERBI_KERNELS_COMMON_HPP
#define BOBCAT_VITERBI_KERNELS_COMMON_HPP

#include "viterbi/kernels.hpp"

#if defined(__clang__)
#  define BOBCAT_VIT_NO_AUTOVEC _Pragma("clang loop vectorize(disable) unroll(disable)")
#elif defined(__GNUC__) && (__GNUC__ >= 14)
#  define BOBCAT_VIT_NO_AUTOVEC _Pragma("GCC novector")
#else
#  define BOBCAT_VIT_NO_AUTOVEC
#endif

namespace bobcat::viterbi::kern {

// Normative CCSDS 131.0-B-4 conventional <-> Berlekamp dual-basis GF(2^8)/0x187 VGF2P8AFFINEQB matrices
static constexpr uint64_t kConvToDualMat = 0xc75bf2ef0d6b69feULL;
static constexpr uint64_t kDualToConvMat = 0x9460b3371c3edd9bULL;

static constexpr uint8_t ce_gf2_affine_byte(uint8_t x, uint64_t mat) noexcept {
    uint32_t out = 0u;
    for (uint32_t i = 0u; i < 8u; ++i) {
        const uint32_t row = static_cast<uint32_t>((mat >> (56u - 8u * i)) & 0xFFu);
        uint32_t v = static_cast<uint32_t>(x) & row;
        v ^= (v >> 4u);
        v ^= (v >> 2u);
        v ^= (v >> 1u);
        out |= ((v & 1u) << i);
    }
    return static_cast<uint8_t>(out);
}

struct alignas(64) DualBasisLuts {
    uint8_t to_dual_byte[256];
    uint8_t to_conv_byte[256];
    alignas(16) uint8_t nib_to_dual_lo[16];
    alignas(16) uint8_t nib_to_dual_hi[16];
    alignas(16) uint8_t nib_to_conv_lo[16];
    alignas(16) uint8_t nib_to_conv_hi[16];
};

static consteval DualBasisLuts build_dual_basis_luts() noexcept {
    DualBasisLuts t{};
    for (uint32_t x = 0u; x < 256u; ++x) {
        t.to_dual_byte[x] = ce_gf2_affine_byte(static_cast<uint8_t>(x), kConvToDualMat);
        t.to_conv_byte[x] = ce_gf2_affine_byte(static_cast<uint8_t>(x), kDualToConvMat);
    }
    for (uint32_t n = 0u; n < 16u; ++n) {
        t.nib_to_dual_lo[n] = ce_gf2_affine_byte(static_cast<uint8_t>(n), kConvToDualMat);
        t.nib_to_dual_hi[n] = ce_gf2_affine_byte(static_cast<uint8_t>(n << 4u), kConvToDualMat);
        t.nib_to_conv_lo[n] = ce_gf2_affine_byte(static_cast<uint8_t>(n), kDualToConvMat);
        t.nib_to_conv_hi[n] = ce_gf2_affine_byte(static_cast<uint8_t>(n << 4u), kDualToConvMat);
    }
    return t;
}

[[maybe_unused]] static constexpr DualBasisLuts kDualLuts = build_dual_basis_luts();

[[maybe_unused]] static inline void scalar_ccsds_dual_range(
    const uint8_t *src,
    size_t start,
    size_t count,
    uint32_t to_dual,
    uint8_t *dst) noexcept {
    const uint8_t *tbl = (to_dual != 0u) ? kDualLuts.to_dual_byte : kDualLuts.to_conv_byte;
    BOBCAT_VIT_NO_AUTOVEC
    for (size_t i = start; i < count; ++i) {
        dst[i] = tbl[src[i]];
    }
}

[[maybe_unused]] static inline void scalar_conv_encode_range(
    const uint8_t *in_bytes,
    size_t start,
    size_t byte_count,
    uint8_t init_prev_byte,
    const ConvBytePlan *plan,
    uint8_t *out_coded_bytes) noexcept {
    BOBCAT_VIT_NO_AUTOVEC
    for (size_t j = start; j < byte_count; ++j) {
        const uint8_t prev = (j == 0u) ? init_prev_byte : in_bytes[j - 1u];
        const uint8_t cur = in_bytes[j];
        const uint8_t hi = static_cast<uint8_t>(
            plan->nib_prev_hi_lo[prev & 0x0Fu] ^
            plan->nib_prev_hi_hi[prev >> 4u] ^
            plan->nib_cur_hi_lo[cur & 0x0Fu] ^
            plan->nib_cur_hi_hi[cur >> 4u] ^
            plan->inv_byte);
        const uint8_t lo = static_cast<uint8_t>(
            plan->nib_prev_lo_lo[prev & 0x0Fu] ^
            plan->nib_prev_lo_hi[prev >> 4u] ^
            plan->nib_cur_lo_lo[cur & 0x0Fu] ^
            plan->nib_cur_lo_hi[cur >> 4u] ^
            plan->inv_byte);
        out_coded_bytes[2u * j] = hi;
        out_coded_bytes[2u * j + 1u] = lo;
    }
}

[[maybe_unused]] static inline int64_t scalar_conv_acs_forward(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t data_steps,
    uint32_t num_states,
    uint32_t start_state,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    int32_t *metric_b,
    uint8_t *win_out,
    uint32_t *delta_out) noexcept {
    const uint32_t half = num_states >> 1u;
    int32_t *cur = metric_a;
    int32_t *nxt = metric_b;

    BOBCAT_VIT_NO_AUTOVEC
    for (uint32_t s = 0u; s < num_states; ++s) {
        cur[s] = (s == start_state) ? 0 : kInfMetric;
    }

    int64_t total_norm = 0;
    for (uint32_t t = 0u; t < total_steps; ++t) {
        const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
        uint8_t *w_row = win_out + static_cast<size_t>(t) * num_states;
        uint32_t *d_row = (delta_out != nullptr)
            ? (delta_out + static_cast<size_t>(t) * num_states)
            : nullptr;
        const bool is_tail = (t >= data_steps);
        int32_t step_min = kInfMetric;

        BOBCAT_VIT_NO_AUTOVEC
        for (uint32_t s = 0u; s < num_states; ++s) {
            const uint32_t p0 = s >> 1u;
            const uint32_t p1 = p0 + half;
            const int32_t u0 = cur[p0];
            const int32_t u1 = cur[p1];
            int32_t c0 = (u0 >= kInfMetric) ? kInfMetric : (u0 + bm[plan->br_p0[s]]);
            int32_t c1 = (u1 >= kInfMetric) ? kInfMetric : (u1 + bm[plan->br_p1[s]]);
            if (c0 > kInfMetric) {
                c0 = kInfMetric;
            }
            if (c1 > kInfMetric) {
                c1 = kInfMetric;
            }

            uint8_t gt = (c0 > c1) ? 1u : 0u;
            if (c0 == c1 && c0 < kInfMetric) {
                gt |= 2u;
            }
            int32_t best = (c0 <= c1) ? c0 : c1;
            const bool tail_blocked = is_tail && ((s & 1u) != 0u);
            if (tail_blocked) {
                gt = 0u;
                best = kInfMetric;
            }
            w_row[s] = gt;

            if (d_row != nullptr) {
                if (c0 >= kInfMetric || c1 >= kInfMetric || tail_blocked) {
                    d_row[s] = kNoAltDelta;
                } else {
                    const int32_t hi = (c0 >= c1) ? c0 : c1;
                    d_row[s] = static_cast<uint32_t>(hi - best);
                }
            }

            if (best < step_min) {
                step_min = best;
            }
            nxt[s] = best;
        }

        if (step_min > 0 && step_min < kInfMetric) {
            total_norm += static_cast<int64_t>(step_min);
            BOBCAT_VIT_NO_AUTOVEC
            for (uint32_t s = 0u; s < num_states; ++s) {
                if (nxt[s] < kInfMetric) {
                    nxt[s] -= step_min;
                }
            }
        }

        int32_t *tmp = cur;
        cur = nxt;
        nxt = tmp;
    }

    if (cur != metric_a) {
        BOBCAT_VIT_NO_AUTOVEC
        for (uint32_t s = 0u; s < num_states; ++s) {
            metric_a[s] = cur[s];
        }
    }
    return total_norm;
}

[[maybe_unused]] static inline uint32_t scalar_circular_acs_wava4(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t num_states,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    int32_t *metric_b,
    uint8_t *pass_win_out,
    int32_t *pass1_end_metrics) noexcept {
    const uint32_t half = num_states >> 1u;
    int32_t *cur = metric_a;
    int32_t *nxt = metric_b;

    BOBCAT_VIT_NO_AUTOVEC
    for (uint32_t s = 0u; s < num_states; ++s) {
        cur[s] = 0;
    }

    for (uint32_t pass = 0u; pass < 4u; ++pass) {
        uint8_t *pass_w = pass_win_out + static_cast<size_t>(pass) * total_steps * num_states;
        for (uint32_t t = 0u; t < total_steps; ++t) {
            const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
            uint8_t *w_row = pass_w + static_cast<size_t>(t) * num_states;
            const bool do_norm = (((t + 1u) & 15u) == 0u) || ((t + 1u) == total_steps);
            int32_t step_min = kInfMetric;

            BOBCAT_VIT_NO_AUTOVEC
            for (uint32_t s = 0u; s < num_states; ++s) {
                const uint32_t p0 = s >> 1u;
                const uint32_t p1 = p0 + half;
                const int32_t c0 = cur[p0] + bm[plan->br_p0[s]];
                const int32_t c1 = cur[p1] + bm[plan->br_p1[s]];
                const uint8_t gt = (c0 > c1) ? 1u : 0u;
                const int32_t best = (c0 <= c1) ? c0 : c1;
                w_row[s] = gt;
                nxt[s] = best;
                if (do_norm && best < step_min) {
                    step_min = best;
                }
            }

            if (do_norm && step_min > 0) {
                BOBCAT_VIT_NO_AUTOVEC
                for (uint32_t s = 0u; s < num_states; ++s) {
                    nxt[s] -= step_min;
                }
            }

            int32_t *tmp = cur;
            cur = nxt;
            nxt = tmp;
        }

        if (pass == 0u) {
            BOBCAT_VIT_NO_AUTOVEC
            for (uint32_t s = 0u; s < num_states; ++s) {
                pass1_end_metrics[s] = cur[s];
            }
        }
    }

    if (cur != metric_a) {
        BOBCAT_VIT_NO_AUTOVEC
        for (uint32_t s = 0u; s < num_states; ++s) {
            metric_a[s] = cur[s];
        }
    }
    return 0u;
}

[[maybe_unused]] static inline int64_t scalar_line_acs_forward(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t line_code,
    uint32_t start_state,
    int32_t *end_metrics,
    uint8_t *win_out,
    uint32_t *delta_out) noexcept {
    if (line_code == 1u) {
        // FM0 (S = 2):
        // s = 0: p0 = 0 (br = 2), p1 = 1 (br = 0)
        // s = 1: p0 = 0 (br = 3), p1 = 1 (br = 1)
        int32_t cur0 = ((start_state & 1u) == 0u) ? 0 : kInfMetric;
        int32_t cur1 = ((start_state & 1u) == 1u) ? 0 : kInfMetric;
        int64_t total_norm = 0;

        BOBCAT_VIT_NO_AUTOVEC
        for (uint32_t t = 0u; t < total_steps; ++t) {
            const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
            uint8_t *w_row = win_out + static_cast<size_t>(t) * 2u;
            uint32_t *d_row = (delta_out != nullptr) ? (delta_out + static_cast<size_t>(t) * 2u) : nullptr;

            int32_t c0_s0 = (cur0 >= kInfMetric) ? kInfMetric : (cur0 + bm[2]);
            int32_t c1_s0 = (cur1 >= kInfMetric) ? kInfMetric : (cur1 + bm[0]);
            int32_t c0_s1 = (cur0 >= kInfMetric) ? kInfMetric : (cur0 + bm[3]);
            int32_t c1_s1 = (cur1 >= kInfMetric) ? kInfMetric : (cur1 + bm[1]);
            if (c0_s0 > kInfMetric) c0_s0 = kInfMetric;
            if (c1_s0 > kInfMetric) c1_s0 = kInfMetric;
            if (c0_s1 > kInfMetric) c0_s1 = kInfMetric;
            if (c1_s1 > kInfMetric) c1_s1 = kInfMetric;

            const uint8_t gt0 = static_cast<uint8_t>(((c0_s0 > c1_s0) ? 1u : 0u) | ((c0_s0 == c1_s0 && c0_s0 < kInfMetric) ? 2u : 0u));
            const uint8_t gt1 = static_cast<uint8_t>(((c0_s1 > c1_s1) ? 1u : 0u) | ((c0_s1 == c1_s1 && c0_s1 < kInfMetric) ? 2u : 0u));
            int32_t best0 = (c0_s0 <= c1_s0) ? c0_s0 : c1_s0;
            int32_t best1 = (c0_s1 <= c1_s1) ? c0_s1 : c1_s1;
            w_row[0] = gt0;
            w_row[1] = gt1;

            if (d_row != nullptr) {
                d_row[0] = (c0_s0 >= kInfMetric || c1_s0 >= kInfMetric)
                    ? kNoAltDelta
                    : static_cast<uint32_t>((c0_s0 >= c1_s0 ? c0_s0 : c1_s0) - best0);
                d_row[1] = (c0_s1 >= kInfMetric || c1_s1 >= kInfMetric)
                    ? kNoAltDelta
                    : static_cast<uint32_t>((c0_s1 >= c1_s1 ? c0_s1 : c1_s1) - best1);
            }

            const int32_t smin = (best0 <= best1) ? best0 : best1;
            if (smin > 0 && smin < kInfMetric) {
                total_norm += static_cast<int64_t>(smin);
                if (best0 < kInfMetric) best0 -= smin;
                if (best1 < kInfMetric) best1 -= smin;
            }
            cur0 = best0;
            cur1 = best1;
        }
        end_metrics[0] = cur0;
        end_metrics[1] = cur1;
        return total_norm;
    }

    // Miller (S = 4):
    // s = 0: p0 = 1, p1 = 2, br = 0
    // s = 1: p0 = 2, p1 = 3, br = 2
    // s = 2: p0 = 0, p1 = 3, br = 3
    // s = 3: p0 = 0, p1 = 1, br = 1
    static constexpr uint8_t kP0[4] = { 1u, 2u, 0u, 0u };
    static constexpr uint8_t kP1[4] = { 2u, 3u, 3u, 1u };
    static constexpr uint8_t kBr[4] = { 0u, 2u, 3u, 1u };

    int32_t cur[4] = { kInfMetric, kInfMetric, kInfMetric, kInfMetric };
    cur[start_state & 3u] = 0;
    int64_t total_norm = 0;

    for (uint32_t t = 0u; t < total_steps; ++t) {
        const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
        uint8_t *w_row = win_out + static_cast<size_t>(t) * 4u;
        uint32_t *d_row = (delta_out != nullptr) ? (delta_out + static_cast<size_t>(t) * 4u) : nullptr;
        int32_t nxt[4];
        int32_t smin = kInfMetric;

        BOBCAT_VIT_NO_AUTOVEC
        for (uint32_t s = 0u; s < 4u; ++s) {
            const int32_t u0 = cur[kP0[s]];
            const int32_t u1 = cur[kP1[s]];
            const int32_t bcost = bm[kBr[s]];
            int32_t c0 = (u0 >= kInfMetric) ? kInfMetric : (u0 + bcost);
            int32_t c1 = (u1 >= kInfMetric) ? kInfMetric : (u1 + bcost);
            if (c0 > kInfMetric) c0 = kInfMetric;
            if (c1 > kInfMetric) c1 = kInfMetric;
            const uint8_t gt = static_cast<uint8_t>(((c0 > c1) ? 1u : 0u) | ((c0 == c1 && c0 < kInfMetric) ? 2u : 0u));
            const int32_t best = (c0 <= c1) ? c0 : c1;
            w_row[s] = gt;
            if (d_row != nullptr) {
                d_row[s] = (c0 >= kInfMetric || c1 >= kInfMetric)
                    ? kNoAltDelta
                    : static_cast<uint32_t>((c0 >= c1 ? c0 : c1) - best);
            }
            if (best < smin) {
                smin = best;
            }
            nxt[s] = best;
        }

        if (smin > 0 && smin < kInfMetric) {
            total_norm += static_cast<int64_t>(smin);
            BOBCAT_VIT_NO_AUTOVEC
            for (uint32_t s = 0u; s < 4u; ++s) {
                if (nxt[s] < kInfMetric) {
                    nxt[s] -= smin;
                }
            }
        }
        BOBCAT_VIT_NO_AUTOVEC
        for (uint32_t s = 0u; s < 4u; ++s) {
            cur[s] = nxt[s];
        }
    }

    BOBCAT_VIT_NO_AUTOVEC
    for (uint32_t s = 0u; s < 4u; ++s) {
        end_metrics[s] = cur[s];
    }
    return total_norm;
}

[[maybe_unused]] static inline void scalar_wava_closed_origins(
    const uint8_t *pass_win_out,
    uint32_t total_steps,
    uint32_t num_states,
    uint8_t *orig_scratch,
    uint8_t *closed_out) noexcept {
    const uint32_t half = num_states >> 1u;
    const size_t pass_bytes = static_cast<size_t>(total_steps) * num_states;
    const uint32_t n_passes = (pass_bytes > 0u && pass_win_out[2u * pass_bytes] == 0xFFu) ? 2u : 4u;
    uint8_t *cur = orig_scratch;
    uint8_t *nxt = orig_scratch + num_states;
    for (uint32_t pass = 0u; pass < n_passes; ++pass) {
        const uint8_t *pw = pass_win_out + static_cast<size_t>(pass) * pass_bytes;
        BOBCAT_VIT_NO_AUTOVEC
        for (uint32_t s = 0u; s < num_states; ++s) {
            cur[s] = static_cast<uint8_t>(s);
        }
        for (uint32_t t = 0u; t < total_steps; ++t) {
            const uint8_t *w_row = pw + static_cast<size_t>(t) * num_states;
            BOBCAT_VIT_NO_AUTOVEC
            for (uint32_t u = 0u; u < half; ++u) {
                const uint8_t o0 = cur[u];
                const uint8_t o1 = cur[u + half];
                nxt[2u * u]      = ((w_row[2u * u] & 1u) == 0u)      ? o0 : o1;
                nxt[2u * u + 1u] = ((w_row[2u * u + 1u] & 1u) == 0u) ? o0 : o1;
            }
            uint8_t *tmp = cur;
            cur = nxt;
            nxt = tmp;
        }
        uint8_t *c_dst = closed_out + static_cast<size_t>(pass) * num_states;
        BOBCAT_VIT_NO_AUTOVEC
        for (uint32_t s = 0u; s < num_states; ++s) {
            c_dst[s] = (cur[s] == static_cast<uint8_t>(s)) ? 1u : 0u;
        }
        if (n_passes == 2u && pass == 1u) {
            for (uint32_t dp = 2u; dp < 4u; ++dp) {
                uint8_t *dup = closed_out + static_cast<size_t>(dp) * num_states;
                BOBCAT_VIT_NO_AUTOVEC
                for (uint32_t s = 0u; s < num_states; ++s) {
                    dup[s] = c_dst[s];
                }
            }
        }
    }
}

[[maybe_unused]] static inline void scalar_build_step_bm4_unp_range(
    const int16_t *llrs_q8,
    uint32_t start_t,
    uint32_t total_steps,
    int32_t *step_bm4) noexcept {
    BOBCAT_VIT_NO_AUTOVEC
    for (uint32_t t = start_t; t < total_steps; ++t) {
        const int32_t e0 = static_cast<int32_t>(llrs_q8[2u * t]);
        const int32_t e1 = static_cast<int32_t>(llrs_q8[2u * t + 1u]);
        const int32_t c0_0 = (e0 < 0) ? -e0 : 0;
        const int32_t c0_1 = (e0 > 0) ?  e0 : 0;
        const int32_t c1_0 = (e1 < 0) ? -e1 : 0;
        const int32_t c1_1 = (e1 > 0) ?  e1 : 0;
        int32_t *dst = step_bm4 + static_cast<size_t>(t) * 4u;
        dst[0] = c0_0 + c1_0;
        dst[1] = c0_0 + c1_1;
        dst[2] = c0_1 + c1_0;
        dst[3] = c0_1 + c1_1;
    }
}

} // namespace bobcat::viterbi::kern

#endif // BOBCAT_VITERBI_KERNELS_COMMON_HPP
