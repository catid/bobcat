/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Parameterized per-ISA SIMD backend kernel template for Rectangular TPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_TPC_KERNELS_COMMON_HPP
#define BOBCAT_TPC_KERNELS_COMMON_HPP

#include "tpc/kernels.hpp"
#include "tpc/tables.hpp"
#include <string.h>

#if defined(_MSC_VER)
#  define BOBCAT_TPC_NOINLINE __declspec(noinline)
#  define BOBCAT_TPC_FORCEINLINE __forceinline
#elif defined(__GNUC__) || defined(__clang__)
#  define BOBCAT_TPC_NOINLINE __attribute__((noinline))
#  define BOBCAT_TPC_FORCEINLINE __attribute__((always_inline)) inline
#else
#  define BOBCAT_TPC_NOINLINE
#  define BOBCAT_TPC_FORCEINLINE inline
#endif

namespace bobcat::tpc {

static BOBCAT_TPC_FORCEINLINE void min4_insert_key16(int16_t v, int16_t &k0, int16_t &k1, int16_t &k2, int16_t &k3) noexcept {
    if (v < k0) { const int16_t t = k0; k0 = v; v = t; }
    if (v < k1) { const int16_t t = k1; k1 = v; v = t; }
    if (v < k2) { const int16_t t = k2; k2 = v; v = t; }
    if (v < k3) { k3 = v; }
}

// Portable 64-bit SWAR 8x8 MSB-first bit-block transpose:
// Input: 8 rows src[0..7 * row_stride], bit (r, c) is (src[r * row_stride] >> (7 - c)) & 1.
// Output: 8 rows dst[0..7 * dst_stride], bit (c, r) is (dst[c * dst_stride] >> (7 - r)) & 1.
static BOBCAT_TPC_FORCEINLINE void swar_transpose_8x8_msb(
    const uint8_t *src, size_t src_stride,
    uint8_t *dst, size_t dst_stride) noexcept {
    uint64_t x =
        (static_cast<uint64_t>(src[0u * src_stride]) << 56u) |
        (static_cast<uint64_t>(src[1u * src_stride]) << 48u) |
        (static_cast<uint64_t>(src[2u * src_stride]) << 40u) |
        (static_cast<uint64_t>(src[3u * src_stride]) << 32u) |
        (static_cast<uint64_t>(src[4u * src_stride]) << 24u) |
        (static_cast<uint64_t>(src[5u * src_stride]) << 16u) |
        (static_cast<uint64_t>(src[6u * src_stride]) <<  8u) |
        (static_cast<uint64_t>(src[7u * src_stride]));
    uint64_t t = (x ^ (x >> 7u)) & 0x00AA00AA00AA00AAULL;
    x = x ^ t ^ (t << 7u);
    t = (x ^ (x >> 14u)) & 0x0000CCCC0000CCCCULL;
    x = x ^ t ^ (t << 14u);
    t = (x ^ (x >> 28u)) & 0x00000000F0F0F0F0ULL;
    x = x ^ t ^ (t << 28u);
    dst[0u * dst_stride] = static_cast<uint8_t>(x >> 56u);
    dst[1u * dst_stride] = static_cast<uint8_t>(x >> 48u);
    dst[2u * dst_stride] = static_cast<uint8_t>(x >> 40u);
    dst[3u * dst_stride] = static_cast<uint8_t>(x >> 32u);
    dst[4u * dst_stride] = static_cast<uint8_t>(x >> 24u);
    dst[5u * dst_stride] = static_cast<uint8_t>(x >> 16u);
    dst[6u * dst_stride] = static_cast<uint8_t>(x >>  8u);
    dst[7u * dst_stride] = static_cast<uint8_t>(x);
}

// Shared exact 1D eBCH(N, K, 6) row encoder (used by all backends after ISA parity reduction)
static BOBCAT_TPC_FORCEINLINE void encode_one_row_128(const uint8_t *in_row, uint8_t *out_row) noexcept {
    memcpy(out_row, in_row, 14u);
    const uint8_t b14 = static_cast<uint8_t>(in_row[14] & 0x80u); // bit 112
    uint16_t rem = kEbch128.enc_byte_rem[14][b14];
    for (uint32_t B = 0u; B < 14u; ++B) {
        rem ^= kEbch128.enc_byte_rem[B][in_row[B]];
    }
    // Pack bit 112 (MSB of byte 14), bits 113..119 (top 7 bits of 14-bit rem),
    // bits 120..126 (low 7 bits of 14-bit rem << 1), and bit 127 (overall even parity).
    out_row[14] = static_cast<uint8_t>(b14 | ((rem >> 7u) & 0x7Fu));
    out_row[15] = static_cast<uint8_t>((rem & 0x7Fu) << 1u);
}

static BOBCAT_TPC_FORCEINLINE void encode_one_row_256(const uint8_t *in_row, uint8_t *out_row) noexcept {
    memcpy(out_row, in_row, 29u);
    const uint8_t b29 = static_cast<uint8_t>(in_row[29] & 0xFEu); // bits 232..238 (7 bits)
    uint16_t rem = kEbch256.enc_byte_rem[29][b29];
    for (uint32_t B = 0u; B < 29u; ++B) {
        rem ^= kEbch256.enc_byte_rem[B][in_row[B]];
    }
    // Pack bits 232..238 + bit 239 (MSB of 16-bit rem), bits 240..254 (low 15 bits of rem), and bit 255 (parity).
    out_row[29] = static_cast<uint8_t>(b29 | ((rem >> 15u) & 1u));
    out_row[30] = static_cast<uint8_t>((rem >> 7u) & 0xFFu);
    out_row[31] = static_cast<uint8_t>((rem & 0x7Fu) << 1u);
}

// Complete bit-exact Pyndiah candidate scoring & soft_out assembly for 1 row given Backend's
// vectorized Pass-1 outputs (sc->l_in, sc->abs_l, sc->hard_row, k0..k3) and Backend::as_solve16.
template <typename Backend>
static BOBCAT_TPC_NOINLINE void run_row_chase_pyndiah(
    uint32_t n_dim,
    uint32_t chase_bits,
    int16_t alpha_q3,
    int16_t beta_q5,
    const int16_t *w_ch_row,
    const int16_t *w_ext_in_row,
    int16_t *w_ext_out_row,
    uint8_t *out_hard_row,
    TpcRowScratch *sc) noexcept {
    int16_t k0 = 32767, k1 = 32767, k2 = 32767, k3 = 32767;
    Backend::prep_row_pass1(n_dim, w_ch_row, w_ext_in_row, sc, k0, k1, k2, k3);

    const uint32_t row_bytes = n_dim >> 3u;
    uint8_t s1_0 = 0u, s3_0 = 0u, par_0 = 0u;
    if (n_dim == 128u) {
        for (uint32_t B = 0u; B < 16u; ++B) {
            const uint8_t v = sc->hard_row[B];
            s1_0 ^= kEbch128.byte_s1[B][v];
            s3_0 ^= kEbch128.byte_s3[B][v];
            par_0 ^= v;
        }
    } else {
        for (uint32_t B = 0u; B < 32u; ++B) {
            const uint8_t v = sc->hard_row[B];
            s1_0 ^= kEbch256.byte_s1[B][v];
            s3_0 ^= kEbch256.byte_s3[B][v];
            par_0 ^= v;
        }
    }
    par_0 = kEbch128.byte_par[par_0];

    uint32_t sel0 = static_cast<uint32_t>(static_cast<uint16_t>(k0));
    uint32_t sel1 = static_cast<uint32_t>(static_cast<uint16_t>(k1));
    uint32_t sel2 = static_cast<uint32_t>(static_cast<uint16_t>(k2));
    uint32_t sel3 = static_cast<uint32_t>(static_cast<uint16_t>(k3));
    if ((k3 >> 8) >= 126) {
        if constexpr (requires { Backend::rescan_min4_u32(n_dim, sc->abs_l, sel0, sel1, sel2, sel3); }) {
            Backend::rescan_min4_u32(n_dim, sc->abs_l, sel0, sel1, sel2, sel3);
        } else {
            sel0 = 0xFFFFFFFFu;
            sel1 = 0xFFFFFFFFu;
            sel2 = 0xFFFFFFFFu;
            sel3 = 0xFFFFFFFFu;
            for (uint32_t j = 0u; j < n_dim; ++j) {
                uint32_t v = (static_cast<uint32_t>(static_cast<uint16_t>(sc->abs_l[j])) << 8u) | j;
                if (v < sel3) {
                    const uint32_t lo2 = (v < sel2) ? v : sel2;
                    sel3 = (v < sel2) ? sel2 : v;
                    const uint32_t lo1 = (lo2 < sel1) ? lo2 : sel1;
                    sel2 = (lo2 < sel1) ? sel1 : lo2;
                    const uint32_t lo0 = (lo1 < sel0) ? lo1 : sel0;
                    sel1 = (lo1 < sel0) ? sel0 : lo1;
                    sel0 = lo0;
                }
            }
        }
    }
    const uint8_t idx[4] = {
        static_cast<uint8_t>(sel0 & 0xFFu),
        static_cast<uint8_t>(sel1 & 0xFFu),
        static_cast<uint8_t>(sel2 & 0xFFu),
        static_cast<uint8_t>(sel3 & 0xFFu)
    };
    const int16_t p_cost[4] = {
        sc->abs_l[idx[0]],
        sc->abs_l[idx[1]],
        sc->abs_l[idx[2]],
        sc->abs_l[idx[3]]
    };
    uint8_t a1[4], a3[4];
    if (n_dim == 128u) {
        for (uint32_t b = 0u; b < 4u; ++b) {
            a1[b] = kEbch128.alpha1[idx[b]];
            a3[b] = kEbch128.alpha3[idx[b]];
        }
    } else {
        for (uint32_t b = 0u; b < 4u; ++b) {
            a1[b] = kEbch256.alpha1[idx[b]];
            a3[b] = kEbch256.alpha3[idx[b]];
        }
    }

    const uint32_t num_steps = 1u << chase_bits; // 8 or 16
    uint8_t cur_s1 = s1_0;
    uint8_t cur_s3 = s3_0;
    uint8_t cur_par = par_0;
    for (uint32_t step = 0u; step < 16u; ++step) {
        if (step > 0u) {
            const uint32_t fb = kGrayStepFlipBit[step];
            cur_s1 ^= a1[fb];
            cur_s3 ^= a3[fb];
            cur_par ^= 1u;
        }
        sc->s1_arr[step] = cur_s1;
        sc->s3_arr[step] = cur_s3;
        sc->par_arr[step] = cur_par;
        if (step < num_steps) {
            if (n_dim == 128u) {
                const uint8_t d = static_cast<uint8_t>(kEbch128.cube[cur_s1] ^ cur_s3);
                sc->c_arr[step] = (cur_s1 != 0u && d != 0u) ? gf128_mul(d, kEbch128.inv_cube[cur_s1]) : 0u;
            } else {
                const uint8_t d = static_cast<uint8_t>(kEbch256.cube[cur_s1] ^ cur_s3);
                sc->c_arr[step] = (cur_s1 != 0u && d != 0u) ? gf256_mul(d, kEbch256.inv_cube[cur_s1]) : 0u;
            }
        } else {
            sc->c_arr[step] = 0u;
        }
    }

    // Vectorized 16-lane Artin-Schreier + Trace evaluation (VGF2P8AFFINEQB on GFNI, 2x nibble shuffle on SIMD)!
    Backend::as_solve16(n_dim == 256u, sc->c_arr, sc->zt_arr);

    Backend::fill_i16(sc->best_in_f, n_dim, int16_t{32767});

    int16_t m_win = 32767;
    int16_t m_second = 32767;
    uint32_t win_step = 16u;

    for (uint32_t step = 0u; step < num_steps; ++step) {
        const uint8_t g = kGrayCode16[step];
        const uint8_t s1 = sc->s1_arr[step];
        const uint8_t s3 = sc->s3_arr[step];
        const uint8_t par = sc->par_arr[step];
        const uint8_t d = (n_dim == 128u)
            ? static_cast<uint8_t>(kEbch128.cube[s1] ^ s3)
            : static_cast<uint8_t>(kEbch256.cube[s1] ^ s3);

        bool ok = false;
        uint32_t n_alg = 0u;
        uint8_t e0 = 0u, e1 = 0u;

        if (par == 0u) {
            if (s1 == 0u && s3 == 0u) {
                ok = true;
            } else if (s1 != 0u && d == 0u) {
                ok = true;
                n_alg = 2u;
                e0 = (n_dim == 128u) ? kEbch128.pos_of[s1] : kEbch256.pos_of[s1];
                e1 = static_cast<uint8_t>(n_dim - 1u);
            } else if (s1 != 0u && d != 0u) {
                const uint8_t zt = sc->zt_arr[step];
                if ((zt & 1u) == 0u) {
                    const uint8_t z = static_cast<uint8_t>(zt & ~uint8_t{1u});
                    const uint8_t b0 = (n_dim == 128u) ? gf128_mul(s1, z) : gf256_mul(s1, z);
                    const uint8_t b1 = static_cast<uint8_t>(b0 ^ s1);
                    e0 = (n_dim == 128u) ? kEbch128.pos_of[b0] : kEbch256.pos_of[b0];
                    e1 = (n_dim == 128u) ? kEbch128.pos_of[b1] : kEbch256.pos_of[b1];
                    ok = true;
                    n_alg = 2u;
                }
            }
        } else {
            if (s1 == 0u && s3 == 0u) {
                ok = true;
                n_alg = 1u;
                e0 = static_cast<uint8_t>(n_dim - 1u);
            } else if (s1 != 0u && d == 0u) {
                ok = true;
                n_alg = 1u;
                e0 = (n_dim == 128u) ? kEbch128.pos_of[s1] : kEbch256.pos_of[s1];
            }
        }

        if (!ok) {
            sc->valid_arr[step] = 0u;
            sc->flen_arr[step] = 0u;
            sc->m_arr[step] = 32767;
            continue;
        }

        // Build exact symmetric-difference flip list F_step relative to hard_row (size <= 6)
        uint8_t flist[6];
        uint32_t flen = 0u;
        uint8_t g_rem = g;
        if (n_alg >= 1u) {
            bool matched = false;
            for (uint32_t b = 0u; b < chase_bits; ++b) {
                if (((g_rem >> b) & 1u) != 0u && idx[b] == e0) {
                    g_rem &= static_cast<uint8_t>(~(1u << b));
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                flist[flen++] = e0;
            }
        }
        if (n_alg == 2u) {
            bool matched = false;
            for (uint32_t b = 0u; b < chase_bits; ++b) {
                if (((g_rem >> b) & 1u) != 0u && idx[b] == e1) {
                    g_rem &= static_cast<uint8_t>(~(1u << b));
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                flist[flen++] = e1;
            }
        }
        int32_t cost = 0;
        for (uint32_t u = 0u; u < flen; ++u) {
            cost += sc->abs_l[flist[u]];
        }
        for (uint32_t b = 0u; b < chase_bits; ++b) {
            if (((g_rem >> b) & 1u) != 0u) {
                flist[flen++] = idx[b];
                cost += p_cost[b];
            }
        }
        // Sort small flist (<= 6 elements) ascending so duplicate codeword identity test is exact
        for (uint32_t i = 1u; i < flen; ++i) {
            const uint8_t key = flist[i];
            uint32_t j = i;
            while (j > 0u && key < flist[j - 1u]) {
                flist[j] = flist[j - 1u];
                --j;
            }
            flist[j] = key;
        }

        const int16_t m_s = static_cast<int16_t>(cost);
        sc->valid_arr[step] = 1u;
        sc->flen_arr[step] = static_cast<uint8_t>(flen);
        sc->m_arr[step] = m_s;
        for (uint32_t u = 0u; u < flen; ++u) {
            sc->fidx_arr[step][u] = flist[u];
            if (m_s < sc->best_in_f[flist[u]]) {
                sc->best_in_f[flist[u]] = m_s;
            }
        }
        if (m_s < m_win) {
            win_step = step;
            m_win = m_s;
        }
    }

    memcpy(out_hard_row, sc->hard_row, row_bytes);
    if (win_step >= num_steps) {
        // Zero valid candidates in Chase sphere -> emit 0 extrinsic
        memset(w_ext_out_row, 0, n_dim * sizeof(int16_t));
        return;
    }

    const uint32_t win_flen = sc->flen_arr[win_step];
    const uint8_t *win_f = sc->fidx_arr[win_step];
    for (uint32_t u = 0u; u < win_flen; ++u) {
        const uint8_t p = win_f[u];
        out_hard_row[p >> 3u] ^= static_cast<uint8_t>(1u << (7u - (p & 7u)));
    }

    (void)m_second;
    const int16_t fallback_delta = beta_q5;

    // For all j not in F_win, M_opp[j] == sc->best_in_f[j]!
    // Overwrite the <= 6 positions j in F_win with min_{valid s : j not in F_s} M_s.
    for (uint32_t u = 0u; u < win_flen; ++u) {
        const uint8_t p = win_f[u];
        int16_t best_not_in = 32767;
        for (uint32_t step = 0u; step < num_steps; ++step) {
            if (sc->valid_arr[step] == 0u) continue;
            bool has_p = false;
            for (uint32_t q = 0u; q < sc->flen_arr[step]; ++q) {
                if (sc->fidx_arr[step][q] == p) {
                    has_p = true;
                    break;
                }
            }
            if (!has_p && sc->m_arr[step] < best_not_in) {
                best_not_in = sc->m_arr[step];
            }
        }
        sc->best_in_f[p] = best_not_in;
    }

    // Vectorized Pass 3: compute signed soft output & damped clamped Pyndiah extrinsic across all n_dim bits!
    Backend::finish_row_pass3(
        n_dim, m_win, fallback_delta, alpha_q3, out_hard_row, sc, w_ext_out_row);
}

} // namespace bobcat::tpc

#endif // BOBCAT_TPC_KERNELS_COMMON_HPP
