/*
 * Bobcat (BOBCAT_2.0) — Scalar GP-only KernelTable TU for Rectangular TPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "tpc/kernels_common.hpp"

namespace bobcat::tpc {
namespace {

struct ScalarBackend {
    static inline void fill_i16(int16_t *dst, uint32_t n, int16_t val) noexcept {
        for (uint32_t i = 0u; i < n; ++i) {
            dst[i] = val;
        }
    }

    static inline void as_solve16(bool is_256, const uint8_t in_c[16], uint8_t out_zt[16]) noexcept {
        const uint8_t *lo = is_256 ? kAsLo256 : kAsLo128;
        const uint8_t *hi = is_256 ? kAsHi256 : kAsHi128;
        for (uint32_t i = 0u; i < 16u; ++i) {
            const uint8_t c = in_c[i];
            out_zt[i] = static_cast<uint8_t>(lo[c & 15u] ^ hi[c >> 4u]);
        }
    }

    static inline void prep_row_pass1(
        uint32_t n_dim,
        const int16_t *w_ch,
        const int16_t *w_ext_in,
        TpcRowScratch *sc,
        int16_t &k0, int16_t &k1, int16_t &k2, int16_t &k3) noexcept {
        for (uint32_t B = 0u; B < (n_dim >> 3u); ++B) {
            uint8_t hb = 0u;
            for (uint32_t b = 0u; b < 8u; ++b) {
                const uint32_t j = B * 8u + b;
                int32_t s = static_cast<int32_t>(w_ch[j]) + static_cast<int32_t>(w_ext_in[j]);
                if (s > 1022) s = 1022;
                if (s < -1022) s = -1022;
                const int16_t lin = static_cast<int16_t>(s);
                const int16_t ab = static_cast<int16_t>(lin < 0 ? -lin : lin);
                sc->l_in[j] = lin;
                sc->abs_l[j] = ab;
                if (lin < 0) {
                    hb |= static_cast<uint8_t>(1u << (7u - b));
                }
                const int16_t cap_ab = (ab > 126) ? int16_t{126} : ab;
                const int16_t key = static_cast<int16_t>((cap_ab << 8) | static_cast<int16_t>(j));
                min4_insert_key16(key, k0, k1, k2, k3);
            }
            sc->hard_row[B] = hb;
        }
    }

    static inline void finish_row_pass3(
        uint32_t n_dim,
        int16_t m_win,
        int16_t fallback_delta,
        int16_t alpha_q3,
        const uint8_t *hard_row,
        const TpcRowScratch *sc,
        int16_t *w_ext_out) noexcept {
        for (uint32_t B = 0u; B < (n_dim >> 3u); ++B) {
            const uint8_t hb = hard_row[B];
            for (uint32_t b = 0u; b < 8u; ++b) {
                const uint32_t j = B * 8u + b;
                const int16_t opp = sc->best_in_f[j];
                const int16_t sm = (((hb >> (7u - b)) & 1u) != 0u) ? int16_t{-1} : int16_t{0};
                int16_t diff = 0;
                if (opp != 32767) {
                    const int16_t d = static_cast<int16_t>(opp - m_win);
                    const int16_t delta = (d > 1022) ? int16_t{1022} : d;
                    const int16_t soft = static_cast<int16_t>((delta ^ sm) - sm);
                    diff = static_cast<int16_t>(soft - sc->l_in[j]);
                } else {
                    diff = static_cast<int16_t>((fallback_delta ^ sm) - sm);
                }
                const int16_t prod = static_cast<int16_t>(diff * alpha_q3);
                int16_t scaled = static_cast<int16_t>((prod + 4) >> 3);
                if (scaled > 511) scaled = 511;
                if (scaled < -511) scaled = -511;
                w_ext_out[j] = scaled;
            }
        }
    }
};

static void encode_rows_scalar(
    uint32_t n_dim, const uint8_t *in_rows, uint32_t num_rows, uint8_t *out_rows) noexcept {
    const size_t stride = n_dim >> 3u;
    if (n_dim == 128u) {
        for (uint32_t r = 0u; r < num_rows; ++r) {
            uint8_t *dst = out_rows + r * stride;
            encode_one_row_128(in_rows + r * stride, dst);
            uint8_t px = 0u;
            for (uint32_t B = 0u; B < 16u; ++B) px ^= dst[B];
            dst[15] |= kEbch128.byte_par[px];
        }
    } else {
        for (uint32_t r = 0u; r < num_rows; ++r) {
            uint8_t *dst = out_rows + r * stride;
            encode_one_row_256(in_rows + r * stride, dst);
            uint8_t px = 0u;
            for (uint32_t B = 0u; B < 32u; ++B) px ^= dst[B];
            dst[31] |= kEbch128.byte_par[px];
        }
    }
}

static void transpose_bits_scalar(uint32_t n_dim, const uint8_t *src, uint8_t *dst) noexcept {
    const size_t stride = n_dim >> 3u;
    for (uint32_t rb = 0u; rb < stride; ++rb) {
        for (uint32_t cb = 0u; cb < stride; ++cb) {
            swar_transpose_8x8_msb(
                src + (rb * 8u) * stride + cb, stride,
                dst + (cb * 8u) * stride + rb, stride);
        }
    }
}

static void transpose_i16_scalar(uint32_t n_dim, const int16_t *src, int16_t *dst) noexcept {
    for (uint32_t r0 = 0u; r0 < n_dim; r0 += 8u) {
        for (uint32_t c0 = 0u; c0 < n_dim; c0 += 8u) {
            for (uint32_t r = 0u; r < 8u; ++r) {
                for (uint32_t c = 0u; c < 8u; ++c) {
                    dst[(c0 + c) * n_dim + (r0 + r)] = src[(r0 + r) * n_dim + (c0 + c)];
                }
            }
        }
    }
}

static void chase_pyndiah_half_iter_scalar(
    uint32_t n_dim,
    uint32_t chase_bits,
    int16_t alpha_q3,
    int16_t beta_q5,
    const int16_t *w_ch,
    const int16_t *w_ext_in,
    int16_t *w_ext_out,
    uint8_t *out_hard_bits,
    TpcRowScratch *sc) noexcept {
    const size_t row_bytes = n_dim >> 3u;
    for (uint32_t r = 0u; r < n_dim; ++r) {
        run_row_chase_pyndiah<ScalarBackend>(
            n_dim, chase_bits, alpha_q3, beta_q5,
            w_ch + static_cast<size_t>(r) * n_dim,
            w_ext_in + static_cast<size_t>(r) * n_dim,
            w_ext_out + static_cast<size_t>(r) * n_dim,
            out_hard_bits + static_cast<size_t>(r) * row_bytes,
            sc);
    }
}

} // namespace

extern const TpcKernelTable kTpcTableScalar = {
    &encode_rows_scalar,
    &transpose_bits_scalar,
    &transpose_i16_scalar,
    &chase_pyndiah_half_iter_scalar,
};

} // namespace bobcat::tpc
