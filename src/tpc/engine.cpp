/*
 * Bobcat (BOBCAT_2.0) — Rectangular Extended-BCH Turbo Product Code (TPC) Engine & VTC Verifier
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "tpc/internal.hpp"
#include "tpc/kernels.hpp"
#include "tpc/tables.hpp"

#include "core/arena.hpp"
#include "core/bitspan.hpp"
#include "core/checked.hpp"
#include "core/commit.hpp"
#include "core/metrics.hpp"
#include "core/dispatch.hpp"
#include "core/private.hpp"
#include "verify/internal.hpp"

#include <string.h>

namespace bobcat::tpc {

namespace {

static constexpr uint32_t kTpcTicketTagBase = 0x54504332u; // "TPC2"
static constexpr uint32_t kMaxTpcCands = 8u;

static inline void bit_set_msb_u8(uint8_t *buf, size_t bit_idx, uint32_t val) noexcept {
    const uint8_t mask = static_cast<uint8_t>(1u << (7u - static_cast<uint32_t>(bit_idx & 7u)));
    if (val != 0u) {
        buf[bit_idx >> 3u] |= mask;
    } else {
        buf[bit_idx >> 3u] &= static_cast<uint8_t>(~mask);
    }
}

static inline verify::DecoderCellSpec make_tpc_cell_tag(const bobcat_tpc_params_t &p) noexcept {
    verify::DecoderCellSpec s{};
    s.family = 110u; // Distinct TPC family ID (fails closed on BOBCAT_TAIL_CELL unless calibrated)
    s.param[0] = p.profile;
    s.param[1] = (p.half_iterations == 0u) ? 8u : p.half_iterations;
    s.param[2] = (p.chase_bits == 0u) ? 4u : p.chase_bits;
    s.param[3] = p.flags;
    return s;
}

// Algebraic 1D row syndrome check: returns true iff row[0..row_bytes-1] is a valid eBCH(n_dim, k_dim, 6) codeword.
static bool is_valid_ebch_row(uint32_t n_dim, const uint8_t *row) noexcept {
    uint8_t s1 = 0u, s3 = 0u, par = 0u;
    if (n_dim == 128u) {
        for (uint32_t B = 0u; B < 16u; ++B) {
            const uint8_t v = row[B];
            s1 ^= kEbch128.byte_s1[B][v];
            s3 ^= kEbch128.byte_s3[B][v];
            par ^= v;
        }
    } else {
        for (uint32_t B = 0u; B < 32u; ++B) {
            const uint8_t v = row[B];
            s1 ^= kEbch256.byte_s1[B][v];
            s3 ^= kEbch256.byte_s3[B][v];
            par ^= v;
        }
    }
    return (s1 == 0u) && (s3 == 0u) && (kEbch128.byte_par[par] == 0u);
}

// Algebraic Chien-free t=2 1D row decoder: corrects 1 or 2 errors in-place if algebraically valid;
// returns number of flips applied (0..2), or -1 if algebraically uncorrectable (detected >= 3 errors).
static int algebraic_correct_ebch_row(uint32_t n_dim, uint8_t *row) noexcept {
    uint8_t s1 = 0u, s3 = 0u, par = 0u;
    if (n_dim == 128u) {
        for (uint32_t B = 0u; B < 16u; ++B) {
            const uint8_t v = row[B];
            s1 ^= kEbch128.byte_s1[B][v];
            s3 ^= kEbch128.byte_s3[B][v];
            par ^= v;
        }
    } else {
        for (uint32_t B = 0u; B < 32u; ++B) {
            const uint8_t v = row[B];
            s1 ^= kEbch256.byte_s1[B][v];
            s3 ^= kEbch256.byte_s3[B][v];
            par ^= v;
        }
    }
    par = kEbch128.byte_par[par];
    if (s1 == 0u && s3 == 0u && par == 0u) {
        return 0;
    }
    const uint8_t d = (n_dim == 128u)
        ? static_cast<uint8_t>(kEbch128.cube[s1] ^ s3)
        : static_cast<uint8_t>(kEbch256.cube[s1] ^ s3);

    if (par == 1u) {
        if (s1 == 0u && s3 == 0u) {
            const uint32_t p = n_dim - 1u;
            row[p >> 3u] ^= static_cast<uint8_t>(1u << (7u - (p & 7u)));
            return 1;
        }
        if (s1 != 0u && d == 0u) {
            const uint32_t p = (n_dim == 128u) ? kEbch128.pos_of[s1] : kEbch256.pos_of[s1];
            row[p >> 3u] ^= static_cast<uint8_t>(1u << (7u - (p & 7u)));
            return 1;
        }
        return -1;
    }

    // par == 0u
    if (s1 != 0u && d == 0u) {
        const uint32_t p0 = (n_dim == 128u) ? kEbch128.pos_of[s1] : kEbch256.pos_of[s1];
        const uint32_t p1 = n_dim - 1u;
        row[p0 >> 3u] ^= static_cast<uint8_t>(1u << (7u - (p0 & 7u)));
        row[p1 >> 3u] ^= static_cast<uint8_t>(1u << (7u - (p1 & 7u)));
        return 2;
    }
    if (s1 != 0u && d != 0u) {
        const uint8_t c = (n_dim == 128u)
            ? gf128_mul(d, kEbch128.inv_cube[s1])
            : gf256_mul(d, kEbch256.inv_cube[s1]);
        const uint8_t zt = (n_dim == 128u)
            ? static_cast<uint8_t>(kAsLo128[c & 15u] ^ kAsHi128[c >> 4u])
            : static_cast<uint8_t>(kAsLo256[c & 15u] ^ kAsHi256[c >> 4u]);
        if ((zt & 1u) == 0u) {
            const uint8_t z = static_cast<uint8_t>(zt & ~uint8_t{1u});
            const uint8_t b0 = (n_dim == 128u) ? gf128_mul(s1, z) : gf256_mul(s1, z);
            const uint8_t b1 = static_cast<uint8_t>(b0 ^ s1);
            const uint32_t p0 = (n_dim == 128u) ? kEbch128.pos_of[b0] : kEbch256.pos_of[b0];
            const uint32_t p1 = (n_dim == 128u) ? kEbch128.pos_of[b1] : kEbch256.pos_of[b1];
            row[p0 >> 3u] ^= static_cast<uint8_t>(1u << (7u - (p0 & 7u)));
            row[p1 >> 3u] ^= static_cast<uint8_t>(1u << (7u - (p1 & 7u)));
            return 2;
        }
    }
    return -1;
}

static bool is_valid_2d_tpc(
    const TpcKernelTable &kt,
    uint32_t n_dim,
    const uint8_t *cw_bits,
    uint8_t *scratch_transposed) noexcept {
    const size_t stride = n_dim >> 3u;
    for (uint32_t r = 0u; r < n_dim; ++r) {
        if (!is_valid_ebch_row(n_dim, cw_bits + r * stride)) {
            return false;
        }
    }
    kt.transpose_bits(n_dim, cw_bits, scratch_transposed);
    for (uint32_t c = 0u; c < n_dim; ++c) {
        if (!is_valid_ebch_row(n_dim, scratch_transposed + c * stride)) {
            return false;
        }
    }
    return true;
}

// Pack user data (+ optional 32-bit big-endian CRC-32C) into top-left K x K quadrant of n_dim x n_dim matrix,
// then encode rows 0..K-1, transpose, encode all N columns, and transpose back to row-major N x N codeword!
static void tpc_encode_2d_internal(
    const TpcKernelTable &kt,
    const TpcProfileGeometry &geom,
    const uint8_t *user_data,
    uint8_t *mat_a,
    uint8_t *mat_b,
    uint8_t *out_cw) noexcept {
    const uint32_t n_dim = geom.n_dim;
    const uint32_t k_dim = geom.k_dim;
    const size_t stride = n_dim >> 3u;
    memset(mat_a, 0, geom.wire_bytes);

    uint32_t crc_val = 0u;
    if (geom.has_crc32c) {
        crc_val = compute_crc32c_bytes(user_data, geom.data_bytes);
    }

    size_t src_bit = 0u;
    for (uint32_t r = 0u; r < k_dim; ++r) {
        uint8_t *row_ptr = mat_a + r * stride;
        for (uint32_t c = 0u; c < k_dim; ++c) {
            uint32_t b = 0u;
            if (src_bit < geom.data_bits) {
                b = bit_get_msb(user_data, src_bit);
            } else if (geom.has_crc32c) {
                const size_t cb = src_bit - geom.data_bits; // 0..31 MSB-first
                b = (crc_val >> (31u - static_cast<uint32_t>(cb))) & 1u;
            }
            if (b != 0u) {
                row_ptr[c >> 3u] |= static_cast<uint8_t>(1u << (7u - (c & 7u)));
            }
            ++src_bit;
        }
    }

    memset(mat_b, 0, geom.wire_bytes);
    kt.encode_rows(n_dim, mat_a, k_dim, mat_b);
    kt.transpose_bits(n_dim, mat_b, mat_a);
    kt.encode_rows(n_dim, mat_a, n_dim, mat_b);
    kt.transpose_bits(n_dim, mat_b, out_cw);
}

// Extract top-left K x K systematic message quadrant into user_out[0..data_bytes-1] (zeroing trailing pad bits)
// and verify optional 32-bit Castagnoli CRC-32C!
static bool extract_systematic_and_check_crc(
    const TpcProfileGeometry &geom,
    const uint8_t *cw_bits,
    uint8_t *user_out) noexcept {
    const uint32_t n_dim = geom.n_dim;
    const uint32_t k_dim = geom.k_dim;
    const size_t stride = n_dim >> 3u;
    memset(user_out, 0, geom.data_bytes);

    uint32_t rx_crc = 0u;
    size_t dst_bit = 0u;
    for (uint32_t r = 0u; r < k_dim; ++r) {
        const uint8_t *row_ptr = cw_bits + r * stride;
        for (uint32_t c = 0u; c < k_dim; ++c) {
            const uint32_t b = (row_ptr[c >> 3u] >> (7u - (c & 7u))) & 1u;
            if (dst_bit < geom.data_bits) {
                if (b != 0u) {
                    bit_set_msb_u8(user_out, dst_bit, 1u);
                }
            } else {
                rx_crc = (rx_crc << 1u) | b;
            }
            ++dst_bit;
        }
    }
    if (!geom.has_crc32c) {
        return true;
    }
    const uint32_t exp_crc = compute_crc32c_bytes(user_out, geom.data_bytes);
    return rx_crc == exp_crc;
}

static uint32_t hamming_distance_bytes(const uint8_t *a, const uint8_t *b, size_t n_bytes) noexcept {
    uint32_t dist = 0u;
    for (size_t i = 0u; i < n_bytes; ++i) {
        const uint8_t x = static_cast<uint8_t>(a[i] ^ b[i]);
        dist += static_cast<uint32_t>(kNibblePopcnt[x & 15u] + kNibblePopcnt[x >> 4u]);
    }
    return dist;
}

static inline int64_t add_log_q16_safe(int64_t a, int64_t b) noexcept {
    if (a == BOBCAT_LOG_ZERO || b == BOBCAT_LOG_ZERO) {
        return BOBCAT_LOG_ZERO;
    }
    return a + b;
}

// Exact 15-bit (N=128) / 17-bit (N=256) parity-check column h(j) in F_2^(2m+1) for eBCH(N, K, 6)
static inline uint32_t ebch_h_col_mask(uint32_t n_dim, uint32_t j) noexcept {
    if (j >= n_dim - 1u) {
        return 1u;
    }
    if (n_dim == 128u) {
        return (static_cast<uint32_t>(kEbch128.alpha1[j]) << 8u) |
               (static_cast<uint32_t>(kEbch128.alpha3[j]) << 1u) | 1u;
    }
    return (static_cast<uint32_t>(kEbch256.alpha1[j]) << 9u) |
           (static_cast<uint32_t>(kEbch256.alpha3[j]) << 1u) | 1u;
}

// Greedily pick m_par = N - K linearly independent columns of H_ebch in descending order of `desc_ord[0..N-1]`,
// placing the weakest/highest-delta coordinates into the dependent parity basis `is_par[idx] = 1`.
static void pick_ebch_parity_basis(
    uint32_t n_dim,
    uint32_t m_par,
    const uint16_t *desc_ord,
    uint8_t *is_par) noexcept {
    memset(is_par, 0, n_dim);
    uint32_t basis[18]{};
    uint32_t cnt = 0u;
    for (uint32_t i = 0u; i < n_dim && cnt < m_par; ++i) {
        const uint32_t col = desc_ord[i];
        uint32_t v = ebch_h_col_mask(n_dim, col);
        for (uint32_t b = 0u; b < m_par; ++b) {
            if (((v >> b) & 1u) != 0u) {
                if (basis[b] == 0u) {
                    basis[b] = v;
                    is_par[col] = 1u;
                    ++cnt;
                    break;
                }
                v ^= basis[b];
            }
        }
    }
}

struct TpcTailScratch {
    int64_t line[256];
    int64_t ds_asc[256];
    int64_t rb_all[256];
    int64_t pmax_all[256];
    int64_t par_pmax[18];
    int64_t pi_desc[18];
    uint16_t ord[256];
    uint8_t is_par[256];
};

static void sort_desc_indices(const int64_t *vals, uint32_t n, uint16_t *ord) noexcept {
    static constexpr uint32_t kChunk = 16u;
    for (uint32_t base = 0u; base < n; base += kChunk) {
        const uint32_t end = (base + kChunk < n) ? (base + kChunk) : n;
        for (uint32_t i = base; i < end; ++i) {
            const uint16_t cur = static_cast<uint16_t>(i);
            const int64_t v = vals[i];
            uint32_t j = i;
            while (j > base && v > vals[ord[j - 1u]]) {
                ord[j] = ord[j - 1u];
                --j;
            }
            ord[j] = cur;
        }
    }
    bool already_sorted = true;
    for (uint32_t m = kChunk; m < n; m += kChunk) {
        if (vals[ord[m - 1u]] < vals[ord[m]]) {
            already_sorted = false;
            break;
        }
    }
    if (already_sorted) {
        return;
    }
    uint16_t tmp[256];
    uint16_t *src = ord;
    uint16_t *dst = tmp;
    for (uint32_t width = kChunk; width < n; width <<= 1u) {
        for (uint32_t left = 0u; left < n; left += (width << 1u)) {
            const uint32_t mid = (left + width < n) ? (left + width) : n;
            const uint32_t right = (left + (width << 1u) < n) ? (left + (width << 1u)) : n;
            if (mid < right && vals[src[mid - 1u]] >= vals[src[mid]]) {
                memcpy(dst + left, src + left, (right - left) * sizeof(uint16_t));
                continue;
            }
            uint32_t i = left;
            uint32_t j = mid;
            uint32_t k = left;
            while (i < mid && j < right) {
                if (vals[src[i]] >= vals[src[j]]) {
                    dst[k++] = src[i++];
                } else {
                    dst[k++] = src[j++];
                }
            }
            while (i < mid) {
                dst[k++] = src[i++];
            }
            while (j < right) {
                dst[k++] = src[j++];
            }
        }
        uint16_t *sw = src;
        src = dst;
        dst = sw;
    }
    if (src != ord) {
        memcpy(ord, src, n * sizeof(uint16_t));
    }
}

// Evaluate 1 axis (row-major or transposed) of the exact 2D MRI + Steiner-4 d_min = 36 relative bound
static int64_t eval_tpc_axis_mri_q16(
    uint32_t n_dim,
    uint32_t k_dim,
    const int64_t *delta_q16,
    bool transposed,
    TpcTailScratch *sc) noexcept {
    const uint32_t m_par = n_dim - k_dim;

    for (uint32_t r = 0u; r < n_dim; ++r) {
        for (uint32_t c = 0u; c < n_dim; ++c) {
            const size_t pos = transposed
                ? (static_cast<size_t>(c) * n_dim + r)
                : (static_cast<size_t>(r) * n_dim + c);
            sc->line[c] = delta_q16[pos];
        }

        // Bound A: MRI invertible parity basis P_col (size m_par) + K-column systematic 7-state DP
        // Exact 2^K - 1 at delta == 0 (0 bits of parity overcounting!)
        sort_desc_indices(sc->line, n_dim, sc->ord);
        pick_ebch_parity_basis(n_dim, m_par, sc->ord, sc->is_par);

        int64_t sys_dp[7] = {
            0, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO,
            BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO
        };
        uint32_t p_cnt = 0u;
        for (uint32_t c = 0u; c < n_dim; ++c) {
            const int64_t d = sc->line[c];
            if (sc->is_par[c] != 0u) {
                uint32_t j = p_cnt++;
                while (j > 0u && d > sc->pi_desc[j - 1u]) {
                    sc->pi_desc[j] = sc->pi_desc[j - 1u];
                    --j;
                }
                sc->pi_desc[j] = d;
            } else {
                const int64_t into6 = verify::logadd_hi_q16(
                    add_log_q16_safe(sys_dp[6], d),
                    add_log_q16_safe(sys_dp[5], d));
                sys_dp[6] = verify::logadd_hi_q16(sys_dp[6], into6);
                for (uint32_t s = 5u; s >= 1u; --s) {
                    sys_dp[s] = verify::logadd_hi_q16(sys_dp[s], add_log_q16_safe(sys_dp[s - 1u], d));
                }
            }
        }
        int64_t rb_sys = BOBCAT_LOG_ZERO;
        for (uint32_t s = 1u; s <= 6u; ++s) {
            if (sys_dp[s] == BOBCAT_LOG_ZERO) continue;
            const uint32_t req_p = 6u - s;
            int64_t pi_cap = 0;
            for (uint32_t t = 0u; t < req_p; ++t) {
                pi_cap += sc->pi_desc[t];
            }
            for (uint32_t t = req_p; t < m_par; ++t) {
                if (sc->pi_desc[t] > 0) {
                    pi_cap += sc->pi_desc[t];
                }
            }
            rb_sys = verify::logadd_hi_q16(rb_sys, sys_dp[s] + pi_cap);
        }

        // Bound B: Steiner 2-element removal (d_min = 6 > 4 => v -> supp_sorted(v) \ {top2} is injective!)
        for (uint32_t j = 0u; j < n_dim; ++j) {
            sc->ds_asc[j] = sc->line[sc->ord[n_dim - 1u - j]];
        }
        int64_t dp4[5] = { 0, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO };
        for (uint32_t j = 0u; j < n_dim - 2u; ++j) {
            const int64_t d = sc->ds_asc[j];
            const int64_t into4 = verify::logadd_hi_q16(
                add_log_q16_safe(dp4[4], d),
                add_log_q16_safe(dp4[3], d));
            dp4[4] = verify::logadd_hi_q16(dp4[4], into4);
            for (uint32_t s = 3u; s >= 1u; --s) {
                dp4[s] = verify::logadd_hi_q16(dp4[s], add_log_q16_safe(dp4[s - 1u], d));
            }
        }
        const int64_t rb_st = add_log_q16_safe(
            dp4[4], sc->ds_asc[n_dim - 2u] + sc->ds_asc[n_dim - 1u]);

        sc->rb_all[r] = (rb_st < rb_sys) ? rb_st : rb_sys;

        // Exact max single nonzero row weight P_max(r) (wt >= 6)
        int64_t pmax = 0;
        for (uint32_t t = 0u; t < 6u; ++t) {
            pmax += sc->ds_asc[n_dim - 1u - t];
        }
        for (uint32_t t = 6u; t < n_dim; ++t) {
            const int64_t v = sc->ds_asc[n_dim - 1u - t];
            if (v > 0) pmax += v;
            else break;
        }
        sc->pmax_all[r] = pmax;
    }

    // Select m_par weakest rows as invertible parity row basis P_row
    sort_desc_indices(sc->rb_all, n_dim, sc->ord);
    pick_ebch_parity_basis(n_dim, m_par, sc->ord, sc->is_par);

    uint32_t pr_cnt = 0u;
    int64_t outer_dp[7] = {
        0, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO,
        BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO
    };
    for (uint32_t r = 0u; r < n_dim; ++r) {
        if (sc->is_par[r] != 0u) {
            const int64_t pm = sc->pmax_all[r];
            uint32_t j = pr_cnt++;
            while (j > 0u && pm > sc->par_pmax[j - 1u]) {
                sc->par_pmax[j] = sc->par_pmax[j - 1u];
                --j;
            }
            sc->par_pmax[j] = pm;
        } else {
            const int64_t rr = sc->rb_all[r];
            if (rr == BOBCAT_LOG_ZERO) continue;
            const int64_t into6 = verify::logadd_hi_q16(
                add_log_q16_safe(outer_dp[6], rr),
                add_log_q16_safe(outer_dp[5], rr));
            outer_dp[6] = verify::logadd_hi_q16(outer_dp[6], into6);
            for (uint32_t s = 5u; s >= 1u; --s) {
                outer_dp[s] = verify::logadd_hi_q16(outer_dp[s], add_log_q16_safe(outer_dp[s - 1u], rr));
            }
        }
    }

    int64_t rel_ub = BOBCAT_LOG_ZERO;
    for (uint32_t s = 1u; s <= 6u; ++s) {
        if (outer_dp[s] == BOBCAT_LOG_ZERO) continue;
        const uint32_t req_pr = 6u - s;
        int64_t phi = 0;
        for (uint32_t t = 0u; t < req_pr; ++t) {
            phi += sc->par_pmax[t];
        }
        for (uint32_t t = req_pr; t < m_par; ++t) {
            if (sc->par_pmax[t] > 0) {
                phi += sc->par_pmax[t];
            }
        }
        rel_ub = verify::logadd_hi_q16(rel_ub, outer_dp[s] + phi);
    }
    return rel_ub;
}

// Exact integer (-5*a, +a) d_min = 6 non-decreasing smoothing on 1 row or 1 column:
// For any binary vector v with wt(v) = 0 or wt(v) >= 6 and any integer a >= 0:
//   -5*a*v_{i0} + a * sum_{j != i0} v_j >= 0!
static void smooth_tpc_line_d6_q16(
    uint32_t n_dim,
    int64_t *delta_q16,
    size_t base_off,
    size_t stride,
    TpcTailScratch *sc) noexcept {
    for (uint32_t i = 0u; i < n_dim; ++i) {
        sc->line[i] = delta_q16[base_off + i * stride];
    }
    for (uint32_t step = 0u; step < 3u; ++step) {
        uint32_t i0 = 0u;
        int64_t t0 = sc->line[0];
        int64_t t1 = BOBCAT_LOG_ZERO, t2 = BOBCAT_LOG_ZERO, t3 = BOBCAT_LOG_ZERO, t4 = BOBCAT_LOG_ZERO, t5 = BOBCAT_LOG_ZERO;
        for (uint32_t i = 1u; i < n_dim; ++i) {
            const int64_t v = sc->line[i];
            if (v >= t5) {
                if (v > t0) {
                    i0 = i;
                    t5 = t4; t4 = t3; t3 = t2; t2 = t1; t1 = t0; t0 = v;
                } else if (v >= t1) {
                    t5 = t4; t4 = t3; t3 = t2; t2 = t1; t1 = v;
                } else if (v >= t2) {
                    t5 = t4; t4 = t3; t3 = t2; t2 = v;
                } else if (v >= t3) {
                    t5 = t4; t4 = t3; t3 = v;
                } else if (v >= t4) {
                    t5 = t4; t4 = v;
                } else {
                    t5 = v;
                }
            }
        }
        const int64_t sixth_top = t5;
        if (sc->line[i0] <= sixth_top + int64_t{13107}) { // <= 0.2 bits above 6th top
            break;
        }
        const int64_t a = (sc->line[i0] - sixth_top) / int64_t{6};
        if (a <= 0) {
            break;
        }
        for (uint32_t j = 0u; j < n_dim; ++j) {
            sc->line[j] += (j == i0) ? (-int64_t{5} * a) : a;
        }
    }
    for (uint32_t i = 0u; i < n_dim; ++i) {
        delta_q16[base_off + i * stride] = sc->line[i];
    }
}

// BC-ALG-R4-02: Binary-Rank Eq. 16 Linear Product-Code Certificate (Stage-1 ~1-3 us SIMD pre-filter).
// Exact 100-digit outward-rounded Q16 constants K_n(m) = ceil(65536 * log2(Z_1(m) + Z_{>=2}(m)))
// for d_min = 6 eBCH(128,113,6) and eBCH(256,239,6) product codes (Eqs. 10-16).
static constexpr int16_t kTpc128RankThreshQ8[6] = {
    4 * 256, 5 * 256, 7 * 256, 9 * 256, 11 * 256, 13 * 256
};
static constexpr int64_t kTpc128RankCertK_Q16[6] = {
    -4915416, -9248453, -13967045, -18685637, -23404229, -28122821
};
static constexpr int16_t kTpc256RankThreshQ8[6] = {
    5 * 256, 6 * 256, 8 * 256, 10 * 256, 12 * 256, 14 * 256
};
static constexpr int64_t kTpc256RankCertK_Q16[6] = {
    -8672554, -11078968, -15797560, -20516152, -25234744, -29953336
};

static inline int64_t clamp_tpc_omitted_q16(int64_t v) noexcept {
    if (v == BOBCAT_LOG_ZERO) {
        return BOBCAT_LOG_ZERO;
    }
    if (v < -kMaxFiniteLogQ16) {
        return -kMaxFiniteLogQ16;
    }
    if (v > kMaxFiniteLogQ16) {
        return kMaxFiniteLogQ16;
    }
    return v;
}

static int64_t compute_tpc_rank_linear_bound_q16(
    uint32_t active_isa,
    uint32_t n_dim,
    const int16_t *llrs_q8,
    const uint8_t *win_cw_msb,
    int64_t win_hi_q16) noexcept {
    const int16_t *thresh_q8 = (n_dim == 128u) ? kTpc128RankThreshQ8 : kTpc256RankThreshQ8;
    const int64_t *k_q16 = (n_dim == 128u) ? kTpc128RankCertK_Q16 : kTpc256RankCertK_Q16;
    int64_t sm_q8[6] = { 0, 0, 0, 0, 0, 0 };
    dispatch_tpc_rank_excess6(active_isa, n_dim, llrs_q8, win_cw_msb, thresh_q8, sm_q8);
    int64_t best_rel = kMaxFiniteLogQ16;
    for (uint32_t idx = 0u; idx < 6u; ++idx) {
        const int64_t cand_rel = k_q16[idx] + sm_q8[idx] * int64_t{256};
        if (cand_rel < best_rel) {
            best_rel = cand_rel;
        }
    }
    return clamp_tpc_omitted_q16(add_log_q16_safe(win_hi_q16, best_rel));
}

static int64_t compute_tpc_2d_bound_q16(
    uint32_t n_dim,
    uint32_t k_dim,
    const int16_t *llrs_q8,
    const uint8_t *win_cw_msb,
    int64_t win_hi_q16,
    int64_t *delta_q16,
    TpcTailScratch *sc) noexcept {
    const size_t N2 = static_cast<size_t>(n_dim) * n_dim;
    for (size_t pos = 0u; pos < N2; ++pos) {
        const int16_t l = llrs_q8[pos];
        const uint32_t hard_b = (l < 0) ? 1u : 0u;
        const uint32_t win_b = bit_get_msb(win_cw_msb, pos);
        const int64_t mag_q16 = static_cast<int64_t>(
            l < 0 ? -static_cast<int32_t>(l) : static_cast<int32_t>(l)) * int64_t{256};
        delta_q16[pos] = (win_b == hard_b) ? -mag_q16 : mag_q16;
    }

    int64_t best_rel = eval_tpc_axis_mri_q16(n_dim, k_dim, delta_q16, /*transposed=*/false, sc);
    const int64_t rel0_c = eval_tpc_axis_mri_q16(n_dim, k_dim, delta_q16, /*transposed=*/true, sc);
    if (rel0_c < best_rel) best_rel = rel0_c;

    // 1-pass exact d_min = 6 non-decreasing row + col smoothing
    for (uint32_t r = 0u; r < n_dim; ++r) {
        smooth_tpc_line_d6_q16(n_dim, delta_q16, static_cast<size_t>(r) * n_dim, 1u, sc);
    }
    for (uint32_t c = 0u; c < n_dim; ++c) {
        smooth_tpc_line_d6_q16(n_dim, delta_q16, c, n_dim, sc);
    }
    const int64_t rel1_r = eval_tpc_axis_mri_q16(n_dim, k_dim, delta_q16, /*transposed=*/false, sc);
    const int64_t rel1_c = eval_tpc_axis_mri_q16(n_dim, k_dim, delta_q16, /*transposed=*/true, sc);
    if (rel1_r < best_rel) best_rel = rel1_r;
    if (rel1_c < best_rel) best_rel = rel1_c;

    return add_log_q16_safe(win_hi_q16, best_rel);
}

static void slice_composite_to_bits(
    uint32_t n_dim,
    const int16_t *w_ch,
    const int16_t *w_ext,
    uint8_t *out_bits) noexcept {
    const size_t total = static_cast<size_t>(n_dim) * n_dim;
    memset(out_bits, 0, total >> 3u);
    for (size_t i = 0u; i < total; ++i) {
        if (static_cast<int32_t>(w_ch[i]) + static_cast<int32_t>(w_ext[i]) < 0) {
            out_bits[i >> 3u] |= static_cast<uint8_t>(1u << (7u - static_cast<uint32_t>(i & 7u)));
        }
    }
}

// Snap residual 1..2 bit row/col glitches via 2 fast algebraic hard sweeps into scratch_cw
static bool try_algebraic_2d_snap(
    const TpcKernelTable &kt,
    uint32_t n_dim,
    const uint8_t *in_bits,
    uint8_t *work_a,
    uint8_t *work_b) noexcept {
    const size_t wire_bytes = (static_cast<size_t>(n_dim) * n_dim) >> 3u;
    const size_t stride = n_dim >> 3u;
    memcpy(work_a, in_bits, wire_bytes);
    for (uint32_t round = 0u; round < 2u; ++round) {
        for (uint32_t r = 0u; r < n_dim; ++r) {
            (void)algebraic_correct_ebch_row(n_dim, work_a + r * stride);
        }
        kt.transpose_bits(n_dim, work_a, work_b);
        for (uint32_t c = 0u; c < n_dim; ++c) {
            (void)algebraic_correct_ebch_row(n_dim, work_b + c * stride);
        }
        kt.transpose_bits(n_dim, work_b, work_a);
        if (is_valid_2d_tpc(kt, n_dim, work_a, work_b)) {
            return true;
        }
    }
    return false;
}

} // namespace

bobcat_status_t validate_tpc_params(
    const bobcat_tpc_params_t *p,
    TpcProfileGeometry *out_geom) noexcept {
    if (p == nullptr || !is_aligned_ptr(p, alignof(bobcat_tpc_params_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(p, sizeof(*p))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (p->flags != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const uint32_t hi = (p->half_iterations == 0u) ? 8u : p->half_iterations;
    if (hi < 2u || hi > 16u || (hi & 1u) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const uint32_t cb = (p->chase_bits == 0u) ? 4u : p->chase_bits;
    if (cb != 3u && cb != 4u) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    TpcProfileGeometry g{};
    g.eff_half_iters = hi;
    g.eff_chase_bits = cb;
    switch (p->profile) {
        case BOBCAT_TPC_128X128:
            g.n_dim = 128u; g.k_dim = 113u; g.has_crc32c = false;
            g.workspace_bytes = 524288u;
            break;
        case BOBCAT_TPC_128X128_CRC32C:
            g.n_dim = 128u; g.k_dim = 113u; g.has_crc32c = true;
            g.workspace_bytes = 524288u;
            break;
        case BOBCAT_TPC_256X256:
            g.n_dim = 256u; g.k_dim = 239u; g.has_crc32c = false;
            g.workspace_bytes = 1048576u;
            break;
        case BOBCAT_TPC_256X256_CRC32C:
            g.n_dim = 256u; g.k_dim = 239u; g.has_crc32c = true;
            g.workspace_bytes = 1048576u;
            break;
        default:
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    g.k2_bits = static_cast<size_t>(g.k_dim) * g.k_dim;
    g.data_bits = g.has_crc32c ? (g.k2_bits - 32u) : g.k2_bits;
    g.data_bytes = packed_bit_bytes(g.data_bits);
    g.wire_bits = static_cast<size_t>(g.n_dim) * g.n_dim;
    g.wire_bytes = g.wire_bits >> 3u;
    g.mandatory_checks = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_PARITY | BOBCAT_CHECK_REENCODE |
                         (g.has_crc32c ? static_cast<uint32_t>(BOBCAT_CHECK_CRC) : 0u);
    if (out_geom != nullptr) {
        *out_geom = g;
    }
    return BOBCAT_OK;
}

bobcat_status_t tpc_workspace_bytes_entry(
    const bobcat_tpc_params_t *p,
    size_t *bytes) noexcept {
    if (bytes == nullptr || !is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(bytes, sizeof(*bytes))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (ranges_overlap(p, (p != nullptr ? sizeof(*p) : 0u), bytes, sizeof(*bytes))) {
        return BOBCAT_ERR_OVERLAP;
    }
    TpcProfileGeometry geom{};
    const bobcat_status_t st = validate_tpc_params(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    *bytes = geom.workspace_bytes;
    return BOBCAT_OK;
}

bobcat_status_t tpc_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_tpc_params_t *p,
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t codeword) noexcept {
    bobcat_status_t st = validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.data == nullptr || workspace.data == nullptr || codeword.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(data.data, data.bytes) ||
        !span_address_valid(workspace.data, workspace.bytes) ||
        !span_address_valid(codeword.data, codeword.bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    TpcProfileGeometry geom{};
    st = validate_tpc_params(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { data.data, data.bytes, false },
        { workspace.data, workspace.bytes, true },
        { codeword.data, codeword.bytes, true },
    };
    st = check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.bytes != geom.data_bytes) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (codeword.bytes < geom.wire_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = validate_workspace_span(workspace, geom.workspace_bytes);
    if (st != BOBCAT_OK) {
        return st;
    }
    const uint8_t *in_ptr = static_cast<const uint8_t *>(data.data);
    if (has_dirty_low_pad(in_ptr, geom.data_bits)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    uint8_t *mat_a = arena.alloc_array<uint8_t>(geom.wire_bytes);
    uint8_t *mat_b = arena.alloc_array<uint8_t>(geom.wire_bytes);
    uint8_t *staged_cw = arena.alloc_array<uint8_t>(geom.wire_bytes);
    if (mat_a == nullptr || mat_b == nullptr || staged_cw == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const TpcKernelTable *kt = resolve_tpc_kernels(ctx->active_isa);
    tpc_encode_2d_internal(*kt, geom, in_ptr, mat_a, mat_b, staged_cw);
    memcpy(codeword.data, staged_cw, geom.wire_bytes);
    return BOBCAT_OK;
}

bobcat_status_t tpc_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_tpc_params_t *p,
    bobcat_ro_t received,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_hard_result_t *report) noexcept {
    bobcat_status_t st = validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (received.data == nullptr || workspace.data == nullptr || data.data == nullptr ||
        report == nullptr || !is_aligned_ptr(report, alignof(bobcat_hard_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(received.data, received.bytes) ||
        !span_address_valid(workspace.data, workspace.bytes) ||
        !span_address_valid(data.data, data.bytes) ||
        !span_address_valid(report, sizeof(*report))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[6] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { received.data, received.bytes, false },
        { workspace.data, workspace.bytes, true },
        { data.data, data.bytes, true },
        { report, sizeof(*report), true },
    };
    st = check_no_writable_overlaps(spans, 6u);
    if (st != BOBCAT_OK) {
        return st;
    }
    TpcProfileGeometry geom{};
    st = validate_tpc_params(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.bytes < geom.workspace_bytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    if (received.bytes != geom.wire_bytes) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (data.bytes < geom.data_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    clear_workspace_diag(workspace);

    // Reserve head of workspace for hard diag staging before ArenaCursor subrange if needed,
    // orrewind on failure before stage_workspace_hard_diag!
    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    // Skip first 256 B of workspace so stage_workspace_hard_diag never aliases working buffers
    (void)arena.alloc_array<uint8_t>(256u);
    uint8_t *cur_cw = arena.alloc_array<uint8_t>(geom.wire_bytes);
    uint8_t *tr_cw = arena.alloc_array<uint8_t>(geom.wire_bytes);
    uint8_t *reenc_a = arena.alloc_array<uint8_t>(geom.wire_bytes);
    uint8_t *reenc_b = arena.alloc_array<uint8_t>(geom.wire_bytes);
    uint8_t *reenc_cw = arena.alloc_array<uint8_t>(geom.wire_bytes);
    uint8_t *staged_data = arena.alloc_array<uint8_t>(geom.data_bytes);
    if (cur_cw == nullptr || tr_cw == nullptr || reenc_a == nullptr ||
        reenc_b == nullptr || reenc_cw == nullptr || staged_data == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const TpcKernelTable *kt = resolve_tpc_kernels(ctx->active_isa);
    const uint8_t *rx_bytes = static_cast<const uint8_t *>(received.data);
    memcpy(cur_cw, rx_bytes, geom.wire_bytes);

    const uint32_t n_dim = geom.n_dim;
    const size_t stride = n_dim >> 3u;
    bool valid_2d = is_valid_2d_tpc(*kt, n_dim, cur_cw, tr_cw);
    uint32_t used_iters = 0u;

    if (!valid_2d) {
        for (uint32_t hi = 0u; hi < geom.eff_half_iters; ++hi) {
            ++used_iters;
            uint32_t flips = 0u;
            if ((hi & 1u) == 0u) {
                for (uint32_t r = 0u; r < n_dim; ++r) {
                    const int f = algebraic_correct_ebch_row(n_dim, cur_cw + r * stride);
                    if (f > 0) flips += static_cast<uint32_t>(f);
                }
            } else {
                kt->transpose_bits(n_dim, cur_cw, tr_cw);
                for (uint32_t c = 0u; c < n_dim; ++c) {
                    const int f = algebraic_correct_ebch_row(n_dim, tr_cw + c * stride);
                    if (f > 0) flips += static_cast<uint32_t>(f);
                }
                kt->transpose_bits(n_dim, tr_cw, cur_cw);
            }
            if (is_valid_2d_tpc(*kt, n_dim, cur_cw, tr_cw)) {
                valid_2d = true;
                break;
            }
            if (flips == 0u && (hi & 1u) == 1u) {
                break;
            }
        }
    }
    (void)used_iters;

    auto fail_hard = [&]() noexcept -> bobcat_status_t {
        bobcat_hard_result_t hrep{};
        hrep.status = BOBCAT_ERR_UNCORRECTABLE;
        hrep.kind = 0u;
        hrep.failing_word_index = 0u;
        stage_workspace_hard_diag(workspace, &hrep, 1u);
        return BOBCAT_ERR_UNCORRECTABLE;
    };

    if (!valid_2d) {
        return fail_hard();
    }
    if (!extract_systematic_and_check_crc(geom, cur_cw, staged_data)) {
        return fail_hard();
    }
    tpc_encode_2d_internal(*kt, geom, staged_data, reenc_a, reenc_b, reenc_cw);
    if (memcmp(reenc_cw, cur_cw, geom.wire_bytes) != 0) {
        return fail_hard();
    }

    const uint32_t corr = hamming_distance_bytes(rx_bytes, cur_cw, geom.wire_bytes);
    memcpy(data.data, staged_data, geom.data_bytes);
    bobcat_hard_result_t out_rep{};
    out_rep.status = BOBCAT_OK;
    out_rep.kind = (corr == 0u) ? BOBCAT_ORIGINAL_VALID : BOBCAT_ALGEBRAIC_CORRECTED;
    out_rep.corrected = corr;
    out_rep.erased_used = 0u;
    out_rep.failing_word_index = BOBCAT_NO_INDEX;
    memcpy(report, &out_rep, sizeof(*report));
    clear_workspace_diag(workspace);
    return BOBCAT_OK;
}

bobcat_status_t tpc_decode_soft_entry(
    const bobcat_context_t *ctx,
    const bobcat_tpc_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept {
    bobcat_status_t st = validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (rx == nullptr || !is_aligned_ptr(rx, alignof(bobcat_rx_t)) ||
        workspace.data == nullptr || data.data == nullptr ||
        report == nullptr || !is_aligned_ptr(report, alignof(bobcat_soft_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(rx, sizeof(*rx)) ||
        !span_address_valid(workspace.data, workspace.bytes) ||
        !span_address_valid(data.data, data.bytes) ||
        !span_address_valid(report, sizeof(*report))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (rx->policy == nullptr || !is_aligned_ptr(rx->policy, alignof(bobcat_verify_policy_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(rx->policy, sizeof(*rx->policy))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    st = validate_policy(rx->policy);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (rx->data.data == nullptr || (rx->data.width != 8u && rx->data.width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (rx->reference.count > BOBCAT_MAX_OBSERVATIONS) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (rx->reference.count == 0u) {
        if (rx->reference.data != nullptr || rx->reference.width != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        if (rx->reference.data == nullptr || (rx->reference.width != 8u && rx->reference.width != 16u)) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }

    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    const size_t data_llr_bytes = rx->data.count * (rx->data.width == 16u ? 2u : 1u);
    const size_t ref_llr_bytes = rx->reference.count * (rx->reference.width == 16u ? 2u : 1u);
    if (!span_address_valid(rx->data.data, data_llr_bytes) ||
        (rx->reference.data != nullptr && !span_address_valid(rx->reference.data, ref_llr_bytes))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    const SpanRef spans[8] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { rx, sizeof(*rx), false },
        { rx->policy, sizeof(*rx->policy), false },
        { rx->data.data, data_llr_bytes, false },
        { rx->reference.data, ref_llr_bytes, false },
        { workspace.data, workspace.bytes, true },
        { data.data, data.bytes, true },
    };
    st = check_no_writable_overlaps(spans, 8u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (ranges_overlap(workspace.data, workspace.bytes, report, sizeof(*report)) ||
        ranges_overlap(data.data, data.bytes, report, sizeof(*report)) ||
        ranges_overlap(ctx, sizeof(*ctx), report, sizeof(*report)) ||
        ranges_overlap(p, sizeof(*p), report, sizeof(*report)) ||
        ranges_overlap(rx, sizeof(*rx), report, sizeof(*report)) ||
        ranges_overlap(rx->policy, sizeof(*rx->policy), report, sizeof(*report)) ||
        ranges_overlap(rx->data.data, data_llr_bytes, report, sizeof(*report)) ||
        ranges_overlap(rx->reference.data, ref_llr_bytes, report, sizeof(*report))) {
        return BOBCAT_ERR_OVERLAP;
    }
    st = check_rx_data_ref_disjoint(*rx);
    if (st != BOBCAT_OK) {
        return st;
    }

    TpcProfileGeometry geom{};
    st = validate_tpc_params(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.bytes < geom.workspace_bytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    if (rx->data.count != geom.wire_bits) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (data.bytes < geom.data_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    const bobcat_verify_policy_t &pol = *rx->policy;
    if (pol.tail_mode == BOBCAT_TAIL_CELL) {
        const verify::DecoderCellSpec tag = verify::with_rx_widths(make_tpc_cell_tag(*p), *rx);
        verify::CalibratedCellInfo cell{};
        if (!verify::lookup_calibrated_cell(pol.calibration_id, tag, pol, &cell)) {
            return BOBCAT_ERR_CALIBRATION;
        }
    }
    clear_workspace_diag(workspace);

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    // Reserve first 256 B so stage_workspace_soft_diag never aliases arena allocations
    (void)arena.alloc_array<uint8_t>(256u);

    const size_t N2 = geom.wire_bits;
    int16_t *llr_q8 = arena.alloc_array<int16_t>(N2);
    uint8_t *hard_bits = arena.alloc_array<uint8_t>(geom.wire_bytes);
    uint8_t *hard_bits_t = arena.alloc_array<uint8_t>(geom.wire_bytes);
    uint8_t *snap_a = arena.alloc_array<uint8_t>(geom.wire_bytes);
    uint8_t *snap_b = arena.alloc_array<uint8_t>(geom.wire_bytes);
    uint8_t *reenc_cw = arena.alloc_array<uint8_t>(geom.wire_bytes);
    uint8_t *cand_cws = arena.alloc_array<uint8_t>(kMaxTpcCands * geom.wire_bytes);
    uint8_t *staged_data = arena.alloc_array<uint8_t>(geom.data_bytes);
    uint8_t *tmp_data = arena.alloc_array<uint8_t>(geom.data_bytes);
    TpcRowScratch *row_sc = arena.alloc_array<TpcRowScratch>(1u);
    bobcat_candidate_t *cands = arena.alloc_array<bobcat_candidate_t>(kMaxTpcCands);
    uint8_t *verify_ws = arena.alloc_array<uint8_t>(4608u);

    const size_t iter_scratch_mark = arena.mark();
    int16_t *w_ch = arena.alloc_array<int16_t>(N2);
    int16_t *w_ch_t = arena.alloc_array<int16_t>(N2);
    int16_t *w_ext = arena.alloc_array<int16_t>(N2);
    int16_t *w_ext_t = arena.alloc_array<int16_t>(N2);
    int16_t *w_ext_tmp = arena.alloc_array<int16_t>(N2);

    if (llr_q8 == nullptr || w_ch == nullptr || w_ch_t == nullptr ||
        w_ext == nullptr || w_ext_t == nullptr || w_ext_tmp == nullptr ||
        hard_bits == nullptr || hard_bits_t == nullptr || snap_a == nullptr ||
        snap_b == nullptr || reenc_cw == nullptr || cand_cws == nullptr ||
        staged_data == nullptr || tmp_data == nullptr || row_sc == nullptr ||
        cands == nullptr || verify_ws == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const KernelTable *core_tbl = resolve_kernel_table(ctx->active_isa);
    const TpcKernelTable *kt = resolve_tpc_kernels(ctx->active_isa);

    uint32_t clamped = 0u;
    st = verify::ingest_llr_span_q8(*core_tbl, rx->data, pol.llr_scale_q16, llr_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }

    int64_t ref_lo = 0;
    bool has_nz_ref = false;
    st = verify::stream_score_reference_q8(
        *core_tbl, rx->reference, pol.llr_scale_q16, &clamped, &ref_lo, &has_nz_ref);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bool sync_ok = (rx->reference.count > 0u && has_nz_ref && ref_lo >= 0);

    bool saw_erasure = false;
    memset(hard_bits, 0, geom.wire_bytes);
    for (size_t i = 0u; i < N2; ++i) {
        const int16_t l = llr_q8[i];
        if (l == 0) {
            saw_erasure = true;
        }
        if (l < 0) {
            hard_bits[i >> 3u] |= static_cast<uint8_t>(1u << (7u - static_cast<uint32_t>(i & 7u)));
        }
        const int32_t l32 = static_cast<int32_t>(l);
        int32_t q5 = (l32 >= 0) ? ((l32 + 4) >> 3) : -((-l32 + 4) >> 3);
        if (q5 > 511) q5 = 511;
        if (q5 < -511) q5 = -511;
        w_ch[i] = static_cast<int16_t>(q5);
    }

    uint32_t num_cands = 0u;
    int64_t cand_dis[kMaxTpcCands]{};
    bool cand_crc_ok[kMaxTpcCands]{};
    auto try_add_2d_cand = [&](const uint8_t *cw) noexcept -> bool {
        if (!is_valid_2d_tpc(*kt, geom.n_dim, cw, snap_b)) {
            return false;
        }
        for (uint32_t c = 0u; c < num_cands; ++c) {
            if (memcmp(cand_cws + c * geom.wire_bytes, cw, geom.wire_bytes) == 0) {
                return true;
            }
        }
        int64_t new_dis = 0;
        verify::score_disagreement_q8(*core_tbl, llr_q8, cw, geom.wire_bits, &new_dis);
        const bool new_crc = extract_systematic_and_check_crc(geom, cw, tmp_data);
        if (num_cands < kMaxTpcCands) {
            memcpy(cand_cws + num_cands * geom.wire_bytes, cw, geom.wire_bytes);
            cand_dis[num_cands] = new_dis;
            cand_crc_ok[num_cands] = new_crc;
            ++num_cands;
            return true;
        }
        uint32_t victim = 0u;
        for (uint32_t c = 1u; c < kMaxTpcCands; ++c) {
            bool c_worse = false;
            if (cand_crc_ok[c] != cand_crc_ok[victim]) {
                c_worse = !cand_crc_ok[c];
            } else if (cand_dis[c] != cand_dis[victim]) {
                c_worse = (cand_dis[c] > cand_dis[victim]);
            } else {
                c_worse = (memcmp(cand_cws + c * geom.wire_bytes,
                                  cand_cws + victim * geom.wire_bytes,
                                  geom.wire_bytes) > 0);
            }
            if (c_worse) {
                victim = c;
            }
        }
        bool beats_victim = false;
        if (new_crc != cand_crc_ok[victim]) {
            beats_victim = new_crc;
        } else if (new_dis != cand_dis[victim]) {
            beats_victim = (new_dis < cand_dis[victim]);
        } else {
            beats_victim = (memcmp(cw, cand_cws + victim * geom.wire_bytes, geom.wire_bytes) < 0);
        }
        if (!beats_victim) {
            return false;
        }
        memcpy(cand_cws + victim * geom.wire_bytes, cw, geom.wire_bytes);
        cand_dis[victim] = new_dis;
        cand_crc_ok[victim] = new_crc;
        return true;
    };

    uint32_t used_half_iters = 0u;
    uint32_t total_trials = 1u;

    const bool raw_already_valid = try_add_2d_cand(hard_bits);
    const bool raw_crc_ok = raw_already_valid && cand_crc_ok[0];

    if (!raw_crc_ok) {
        kt->transpose_i16(geom.n_dim, w_ch, w_ch_t);
        memset(w_ext, 0, N2 * sizeof(int16_t));

        static constexpr int16_t kAlphaQ3[16] = {
            2, 3, 4, 4, 5, 5, 6, 6, 6, 6, 7, 7, 7, 7, 7, 7
        };
        static constexpr int16_t kBetaQ5[16] = {
            12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 60, 64, 64, 64
        };

        for (uint32_t hi = 0u; hi < geom.eff_half_iters; ++hi) {
            ++used_half_iters;
            total_trials += geom.n_dim * (1u << geom.eff_chase_bits);
            const int16_t alpha = kAlphaQ3[hi];
            const int16_t beta = kBetaQ5[hi];

            if ((hi & 1u) == 0u) {
                kt->chase_pyndiah_half_iter(
                    geom.n_dim, geom.eff_chase_bits, alpha, beta,
                    w_ch, w_ext, w_ext_tmp, hard_bits, row_sc);
                kt->transpose_i16(geom.n_dim, w_ext_tmp, w_ext_t);

                (void)try_add_2d_cand(hard_bits);
                slice_composite_to_bits(geom.n_dim, w_ch, w_ext_tmp, snap_a);
                if (try_add_2d_cand(snap_a) && extract_systematic_and_check_crc(geom, snap_a, tmp_data)) {
                    break;
                }
            } else {
                kt->chase_pyndiah_half_iter(
                    geom.n_dim, geom.eff_chase_bits, alpha, beta,
                    w_ch_t, w_ext_t, w_ext_tmp, hard_bits_t, row_sc);
                kt->transpose_i16(geom.n_dim, w_ext_tmp, w_ext);
                kt->transpose_bits(geom.n_dim, hard_bits_t, hard_bits);

                bool hit_valid = try_add_2d_cand(hard_bits);
                if (hit_valid && extract_systematic_and_check_crc(geom, hard_bits, tmp_data)) {
                    break;
                }
                slice_composite_to_bits(geom.n_dim, w_ch, w_ext, snap_a);
                if (try_add_2d_cand(snap_a) && extract_systematic_and_check_crc(geom, snap_a, tmp_data)) {
                    break;
                }
                if (try_algebraic_2d_snap(*kt, geom.n_dim, snap_a, hard_bits, snap_b)) {
                    if (try_add_2d_cand(hard_bits) && extract_systematic_and_check_crc(geom, hard_bits, tmp_data)) {
                        break;
                    }
                }
            }
        }
    }

    if (num_cands == 0u) {
        bobcat_soft_result_t fail_rep{};
        fail_rep.verify.winner = BOBCAT_NO_INDEX;
        fail_rep.verify.log_post_ratio = BOBCAT_LOG_ZERO;
        fail_rep.verify.flags =
            (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
            (saw_erasure ? static_cast<uint32_t>(BOBCAT_V_ERASURE) : 0u);
        fail_rep.best_metric = INT64_MAX;
        fail_rep.second_metric = INT64_MAX;
        fail_rep.kind = 0u;
        fail_rep.iterations = used_half_iters;
        fail_rep.trials = total_trials;
        stage_workspace_soft_diag(workspace, fail_rep);
        return BOBCAT_ERR_UNCORRECTABLE;
    }

    // Score all distinct 2D-valid candidates and sort ascending by exact Q8 disagreement!
    int64_t orig_common_lo = 0, orig_common_hi = 0, unused_zero_dis = 0;
    verify::score_template_q8(
        *core_tbl, llr_q8, nullptr, geom.wire_bits, 0u,
        &orig_common_lo, &orig_common_hi, &unused_zero_dis);
    const int64_t prior_q16 = static_cast<int64_t>(geom.k2_bits) * int64_t{65536};
    const int64_t base_lo = (orig_common_lo + unused_zero_dis * int64_t{256}) - prior_q16;
    const int64_t base_hi = (orig_common_hi + unused_zero_dis * int64_t{256}) - prior_q16;

    uint32_t ord[kMaxTpcCands]{};
    for (uint32_t i = 0u; i < num_cands; ++i) {
        ord[i] = i;
    }
    for (uint32_t i = 1u; i < num_cands; ++i) {
        const uint32_t ki = ord[i];
        uint32_t j = i;
        while (j > 0u) {
            const uint32_t pj = ord[j - 1u];
            const bool better = (cand_dis[ki] != cand_dis[pj])
                ? (cand_dis[ki] < cand_dis[pj])
                : (memcmp(cand_cws + ki * geom.wire_bytes, cand_cws + pj * geom.wire_bytes, geom.wire_bytes) < 0);
            if (!better) break;
            ord[j] = pj;
            --j;
        }
        ord[j] = ki;
    }

    const bool sync_req = ((pol.required_checks & BOBCAT_CHECK_SYNC) != 0u);
    const uint32_t sync_flag = (sync_ok || sync_req) ? static_cast<uint32_t>(BOBCAT_CHECK_SYNC) : 0u;
    const uint32_t sync_fail = (sync_req && !sync_ok) ? static_cast<uint32_t>(BOBCAT_CHECK_SYNC) : 0u;

    const size_t row_stride = geom.n_dim >> 3u;
    const uint32_t k_full_bytes = geom.k_dim >> 3u;
    const uint8_t k_tail_mask = ((geom.k_dim & 7u) != 0u)
        ? static_cast<uint8_t>(0xFFu << (8u - (geom.k_dim & 7u)))
        : 0u;

    for (uint32_t i = 0u; i < num_cands; ++i) {
        const uint32_t ci = ord[i];
        const uint8_t *cw = cand_cws + ci * geom.wire_bytes;
        const bool crc_ok = cand_crc_ok[ci];

        memset(snap_a, 0, geom.wire_bytes);
        for (uint32_t r = 0u; r < geom.k_dim; ++r) {
            memcpy(snap_a + r * row_stride, cw + r * row_stride, k_full_bytes);
            if (k_tail_mask != 0u) {
                snap_a[r * row_stride + k_full_bytes] =
                    static_cast<uint8_t>(cw[r * row_stride + k_full_bytes] & k_tail_mask);
            }
        }
        memset(snap_b, 0, geom.wire_bytes);
        kt->encode_rows(geom.n_dim, snap_a, geom.k_dim, snap_b);
        kt->transpose_bits(geom.n_dim, snap_b, snap_a);
        kt->encode_rows(geom.n_dim, snap_a, geom.n_dim, snap_b);
        kt->transpose_bits(geom.n_dim, snap_b, reenc_cw);
        const bool reenc_ok = (memcmp(reenc_cw, cw, geom.wire_bytes) == 0);

        uint32_t checked = geom.mandatory_checks | sync_flag;
        uint32_t failed = sync_fail;
        if (!reenc_ok) {
            failed |= (BOBCAT_CHECK_REENCODE | BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_PARITY);
        }
        if (geom.has_crc32c && !crc_ok) {
            failed |= BOBCAT_CHECK_CRC;
        }
        cands[i].log_mass_lo = base_lo - cand_dis[ci] * int64_t{256};
        cands[i].log_mass_hi = base_hi - cand_dis[ci] * int64_t{256};
        cands[i].index = i;
        cands[i].checked = checked;
        cands[i].failed = failed;
        cands[i].residual_rank = 0u;
    }

    uint32_t lead_slot = 0u;
    bool any_admissible = false;
    bool has_tie = false;
    for (uint32_t i = 0u; i < num_cands; ++i) {
        if (cands[i].failed == 0u) {
            if (!any_admissible) {
                lead_slot = i;
                any_admissible = true;
            } else {
                if (cand_dis[ord[i]] == cand_dis[ord[lead_slot]]) {
                    has_tie = true;
                }
                break;
            }
        }
    }
    const uint32_t lead_ci = ord[lead_slot];
    const uint8_t *lead_cw = cand_cws + lead_ci * geom.wire_bytes;

    bobcat_evidence_t ev{};
    ev.reference_lo = ref_lo;
    ev.flags = (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
               (saw_erasure ? static_cast<uint32_t>(BOBCAT_V_ERASURE) : 0u) |
               (has_tie ? static_cast<uint32_t>(BOBCAT_V_TIE) : 0u);
    ev.omitted_hi = BOBCAT_LOG_ZERO;

    const auto tpc_cell_spec = verify::with_rx_widths(make_tpc_cell_tag(*p), *rx);
    const uint32_t tpc_obs_ref = static_cast<uint32_t>(rx->reference.count);
    bobcat_verify_result_t vr{};

    if (pol.tail_mode == BOBCAT_TAIL_ANALYTIC && any_admissible) {
        // Stage 1 (~1-3 us SIMD): Binary-Rank Eq. 16 Linear Product-Code Certificate pre-filter.
        const int64_t fast_hi = compute_tpc_rank_linear_bound_q16(
            ctx->active_isa, geom.n_dim, llr_q8, lead_cw, cands[lead_slot].log_mass_hi);
        ev.omitted_hi = fast_hi;
        st = verify::evaluate_candidates(
            *core_tbl, pol, ev, cands, num_cands, { verify_ws, 4608u }, &vr,
            tpc_cell_spec, tpc_obs_ref);
        if (st != BOBCAT_OK) {
            return st;
        }
        // Stage 2 fallback: seamless 2D MRI/Steiner/d6-smoothing analytic bound whenever Stage 1
        // does not already certify acceptance (preserving 100% of 4.5-7.5 dB AWGN sensitivity & diag).
        if (vr.accepted != 1u) {
            arena.rewind(iter_scratch_mark);
            int64_t *delta_q16 = arena.alloc_array<int64_t>(N2);
            TpcTailScratch *tail_sc = arena.alloc_array<TpcTailScratch>(1u);
            if (delta_q16 == nullptr || tail_sc == nullptr) {
                return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
            }
            const int64_t mri_hi = clamp_tpc_omitted_q16(compute_tpc_2d_bound_q16(
                geom.n_dim, geom.k_dim, llr_q8, lead_cw, cands[lead_slot].log_mass_hi,
                delta_q16, tail_sc));
            if (mri_hi < fast_hi) {
                ev.omitted_hi = mri_hi;
                st = verify::evaluate_candidates(
                    *core_tbl, pol, ev, cands, num_cands, { verify_ws, 4608u }, &vr,
                    tpc_cell_spec, tpc_obs_ref);
                if (st != BOBCAT_OK) {
                    return st;
                }
            }
        }
    } else {
        st = verify::evaluate_candidates(
            *core_tbl, pol, ev, cands, num_cands, { verify_ws, 4608u }, &vr,
            tpc_cell_spec, tpc_obs_ref);
        if (st != BOBCAT_OK) {
            return st;
        }
    }

    const int64_t best_m = cand_dis[ord[0]];
    const int64_t second_m = (num_cands >= 2u) ? cand_dis[ord[1]] : INT64_MAX;

    if (vr.accepted != 1u || vr.winner >= num_cands) {
        bobcat_soft_result_t fail_rep{};
        fail_rep.verify = vr;
        fail_rep.best_metric = best_m;
        fail_rep.second_metric = second_m;
        fail_rep.kind = 0u;
        fail_rep.iterations = used_half_iters;
        fail_rep.trials = total_trials;
        stage_workspace_soft_diag(workspace, fail_rep);
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    const uint32_t win_ci = ord[vr.winner];
    const uint8_t *win_cw = cand_cws + win_ci * geom.wire_bytes;
    bool post_ok = extract_systematic_and_check_crc(geom, win_cw, staged_data);
    if (post_ok) {
        tpc_encode_2d_internal(*kt, geom, staged_data, snap_a, snap_b, reenc_cw);
        post_ok = (memcmp(reenc_cw, win_cw, geom.wire_bytes) == 0);
    }
    if (!post_ok) {
        bobcat_soft_result_t fail_rep{};
        fail_rep.verify = vr;
        fail_rep.verify.accepted = 0u;
        fail_rep.verify.winner = BOBCAT_NO_INDEX;
        fail_rep.best_metric = best_m;
        fail_rep.second_metric = second_m;
        fail_rep.kind = 0u;
        fail_rep.iterations = used_half_iters;
        fail_rep.trials = total_trials;
        stage_workspace_soft_diag(workspace, fail_rep);
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    // Count corrected bits vs raw channel hard slice
    uint32_t corr_bits = 0u;
    for (size_t i = 0u; i < N2; ++i) {
        const uint32_t ch_b = (llr_q8[i] < 0) ? 1u : 0u;
        if (bit_get_msb(win_cw, i) != ch_b) {
            ++corr_bits;
        }
    }

    bobcat_soft_result_t staged_rep{};
    staged_rep.verify = vr;
    staged_rep.best_metric = cand_dis[win_ci];
    staged_rep.second_metric = (vr.winner == 0u) ? second_m : best_m;
    staged_rep.kind = (corr_bits == 0u) ? BOBCAT_ORIGINAL_VALID : BOBCAT_SOFT_LIST_CONFIRMED;
    staged_rep.corrected = corr_bits;
    staged_rep.iterations = used_half_iters;
    staged_rep.trials = total_trials;

    const uint32_t profile_tag = kTpcTicketTagBase ^ static_cast<uint32_t>(p->profile);
    VerifiedTicket ticket{};
    if (!VerifiedTicket::issue(&ticket, staged_data, geom.data_bytes, profile_tag, vr.winner + 1u, vr)) {
        stage_workspace_soft_diag(workspace, staged_rep);
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
    st = ticket.commit_soft(data, staged_data, geom.data_bytes, profile_tag, vr.winner + 1u, staged_rep, report);
    if (st == BOBCAT_OK) {
        clear_workspace_diag(workspace);
    }
    return st;
}

} // namespace bobcat::tpc
