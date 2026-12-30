/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Shared Zero-Float Scalar Primitives for Gated Wireless
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_WIRELESS_KERNELS_COMMON_HPP
#define BOBCAT_WIRELESS_KERNELS_COMMON_HPP

#include "bobcat/soft_decision.h"
#include "wireless/kernels.hpp"

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

namespace bobcat::wireless {

static constexpr int32_t kK4InfMetric = 0x30000000;


[[maybe_unused]] static inline uint8_t bitrev8_scalar(uint8_t x) noexcept {
    x = static_cast<uint8_t>(((x & 0xF0u) >> 4u) | ((x & 0x0Fu) << 4u));
    x = static_cast<uint8_t>(((x & 0xCCu) >> 2u) | ((x & 0x33u) << 2u));
    x = static_cast<uint8_t>(((x & 0xAAu) >> 1u) | ((x & 0x55u) << 1u));
    return x;
}

[[maybe_unused]] static inline uint32_t adsb_count_valid_sums_scalar_impl(
    const int16_t *sums_q12, uint32_t burst_start, uint32_t burst_bits) noexcept {
    uint32_t good = 0u;
    for (uint32_t i = 0u; i < 112u; ++i) {
        if (burst_bits > 0u && i >= burst_start && i < burst_start + burst_bits) {
            continue;
        }
        const int16_t v = sums_q12[i];
        if (v >= 2048 && v <= 6144) {
            ++good;
        }
    }
    return good;
}

[[maybe_unused]] static inline void ble_demap_p4_q8_scalar_impl(
    const int16_t *chip_llrs_q8, size_t coded_count, int32_t *out_coded_q8) noexcept {
    for (size_t i = 0u; i < coded_count; ++i) {
        const int16_t *p = chip_llrs_q8 + (i << 2u);
        out_coded_q8[i] =
            static_cast<int32_t>(p[0]) + static_cast<int32_t>(p[1]) -
            static_cast<int32_t>(p[2]) - static_cast<int32_t>(p[3]);
    }
}

[[maybe_unused]] static inline void ble_k4_forward_acs_8_scalar_impl(
    const int32_t *coded_llrs,
    uint32_t data_steps,
    uint32_t total_steps,
    int32_t *end_metrics_out,
    uint8_t *pred_states_out,
    int32_t *runner_up_delta) noexcept {
    static constexpr uint8_t kBrEven[4] = { 0u, 2u, 3u, 1u };
    int32_t cur[8] = {
        0, kK4InfMetric, kK4InfMetric, kK4InfMetric,
        kK4InfMetric, kK4InfMetric, kK4InfMetric, kK4InfMetric
    };

    for (uint32_t t = 0u; t < total_steps; ++t) {
        const int32_t l0 = coded_llrs[2u * t];
        const int32_t l1 = coded_llrs[2u * t + 1u];
        const int32_t d00 = (l0 < 0) ? -l0 : 0;
        const int32_t d01 = (l0 > 0) ?  l0 : 0;
        const int32_t d10 = (l1 < 0) ? -l1 : 0;
        const int32_t d11 = (l1 > 0) ?  l1 : 0;
        const int32_t bm[4] = { d00 + d10, d00 + d11, d01 + d10, d01 + d11 };

        int32_t nxt[8];
        uint8_t *pred_t = pred_states_out + static_cast<size_t>(t) * 8u;
        int32_t *del_t = runner_up_delta + static_cast<size_t>(t) * 8u;
        int32_t min_m = kK4InfMetric;

        for (uint32_t h = 0u; h < 4u; ++h) {
            const uint32_t br = kBrEven[h];
            const int32_t ce = bm[br];
            const int32_t cc = bm[br ^ 3u];
            const int32_t m0 = cur[h];
            const int32_t m1 = cur[h + 4u];

            // Even next state 2*h (b = 0)
            const int32_t e0 = (m0 >= kK4InfMetric) ? kK4InfMetric : (m0 + ce);
            const int32_t e1 = (m1 >= kK4InfMetric) ? kK4InfMetric : (m1 + cc);
            const bool p1_e = (e1 < e0);
            const int32_t best_e = p1_e ? e1 : e0;
            const int32_t lose_e = p1_e ? e0 : e1;
            nxt[2u * h] = best_e;
            pred_t[2u * h] = static_cast<uint8_t>(p1_e ? (h + 4u) : h);
            del_t[2u * h] = (lose_e >= kK4InfMetric) ? INT32_MAX : (lose_e - best_e);
            if (best_e < min_m) {
                min_m = best_e;
            }

            // Odd next state 2*h + 1 (b = 1)
            if (t >= data_steps) {
                nxt[2u * h + 1u] = kK4InfMetric;
                pred_t[2u * h + 1u] = static_cast<uint8_t>(h);
                del_t[2u * h + 1u] = INT32_MAX;
            } else {
                const int32_t o0 = (m0 >= kK4InfMetric) ? kK4InfMetric : (m0 + cc);
                const int32_t o1 = (m1 >= kK4InfMetric) ? kK4InfMetric : (m1 + ce);
                const bool p1_o = (o1 < o0);
                const int32_t best_o = p1_o ? o1 : o0;
                const int32_t lose_o = p1_o ? o0 : o1;
                nxt[2u * h + 1u] = best_o;
                pred_t[2u * h + 1u] = static_cast<uint8_t>(p1_o ? (h + 4u) : h);
                del_t[2u * h + 1u] = (lose_o >= kK4InfMetric) ? INT32_MAX : (lose_o - best_o);
                if (best_o < min_m) {
                    min_m = best_o;
                }
            }
        }

        for (uint32_t s = 0u; s < 8u; ++s) {
            cur[s] = (nxt[s] >= kK4InfMetric) ? kK4InfMetric : (nxt[s] - min_m);
        }
    }

    for (uint32_t s = 0u; s < 8u; ++s) {
        end_metrics_out[s] = cur[s];
    }
}

[[maybe_unused]] static inline void reverse_bytes_lsb_msb_scalar_impl(
    const uint8_t *src, uint8_t *dst, size_t byte_count) noexcept {
    for (size_t i = 0u; i < byte_count; ++i) {
        dst[i] = bitrev8_scalar(src[i]);
    }
}

} // namespace bobcat::wireless

#endif // BOBCAT_WIRELESS_KERNELS_COMMON_HPP
