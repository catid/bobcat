/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Shared templated OSD kernel body (included per-ISA inside anonymous namespace)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__clang__)
#  define BOBCAT_OSD_NO_AUTOVEC _Pragma("clang loop vectorize(disable) interleave(disable)")
#  define BOBCAT_OSD_NO_UNROLL  _Pragma("clang loop unroll(disable)")
#elif defined(__GNUC__)
#  define BOBCAT_OSD_NO_AUTOVEC
#  define BOBCAT_OSD_NO_UNROLL  _Pragma("GCC unroll 1")
#else
#  define BOBCAT_OSD_NO_AUTOVEC
#  define BOBCAT_OSD_NO_UNROLL
#endif

static bool mrip_reduce_impl(
    uint64_t (*gu_rows)[10],
    uint32_t n,
    uint32_t k,
    const uint16_t *sorted_cols,
    uint16_t *out_piv_cols,
    uint8_t *out_is_piv) noexcept {
    BOBCAT_OSD_NO_AUTOVEC
    for (uint32_t j = 0u; j < n; ++j) {
        out_is_piv[j] = 0u;
    }

    // Fastpaths: fit32 when n <= 128 (U at [2..3], 32 B), fit64 when n <= 384 (U at [6..7], 64 B)!
    const bool fit32 = (n <= 128u);
    const bool fit64 = (n <= 384u);
    uint32_t r = 0u;
    for (uint32_t idx = 0u; idx < n && r < k; ++idx) {
        const uint32_t col = sorted_cols[idx];
        const uint32_t w = col >> 6u;
        const uint32_t bit = col & 63u;
        const uint64_t mask = (uint64_t{1} << bit);

        uint32_t piv = k;
        BOBCAT_OSD_NO_AUTOVEC
        for (uint32_t row = r; row < k; ++row) {
            if ((gu_rows[row][w] & mask) != 0ULL) {
                piv = row;
                break;
            }
        }
        if (piv == k) {
            continue;
        }
        if (fit32) {
            if (piv != r) {
                Backend::swap_row32(gu_rows[r], gu_rows[piv]);
            }
            uint64_t piv_row[4];
            Backend::copy_row32(piv_row, gu_rows[r]);
            BOBCAT_OSD_NO_UNROLL
            for (uint32_t row = 0u; row < k; ++row) {
                const uint64_t m64 = 0ULL - ((gu_rows[row][w] >> bit) & 1ULL);
                Backend::mask_xor_row32(gu_rows[row], piv_row, m64);
            }
            Backend::copy_row32(gu_rows[r], piv_row);
        } else if (fit64) {
            if (piv != r) {
                Backend::swap_row64(gu_rows[r], gu_rows[piv]);
            }
            uint64_t piv_row[8];
            Backend::copy_row64(piv_row, gu_rows[r]);
            BOBCAT_OSD_NO_UNROLL
            for (uint32_t row = 0u; row < k; ++row) {
                const uint64_t m64 = 0ULL - ((gu_rows[row][w] >> bit) & 1ULL);
                Backend::mask_xor_row64(gu_rows[row], piv_row, m64);
            }
            Backend::copy_row64(gu_rows[r], piv_row);
        } else {
            if (piv != r) {
                Backend::swap_row80(gu_rows[r], gu_rows[piv]);
            }
            uint64_t piv_row[10];
            Backend::copy_row80(piv_row, gu_rows[r]);
            BOBCAT_OSD_NO_UNROLL
            for (uint32_t row = 0u; row < k; ++row) {
                const uint64_t m64 = 0ULL - ((gu_rows[row][w] >> bit) & 1ULL);
                Backend::mask_xor_row80(gu_rows[row], piv_row, m64);
            }
            Backend::copy_row80(gu_rows[r], piv_row);
        }

        out_piv_cols[r] = static_cast<uint16_t>(col);
        out_is_piv[col] = 1u;
        ++r;
    }
    return (r == k);
}

static void encode_uG_impl(
    const uint64_t *bits,
    uint32_t num_rows,
    const uint64_t (*mat)[kOsdMaxLimbs],
    uint32_t out_limbs,
    uint64_t *out_vec) noexcept {
    BOBCAT_OSD_NO_AUTOVEC
    for (uint32_t w = 0u; w < out_limbs; ++w) {
        out_vec[w] = 0ULL;
    }
    const uint32_t num_words = (num_rows + 63u) >> 6u;
    for (uint32_t w = 0u; w < num_words; ++w) {
        uint64_t word = bits[w];
        const uint32_t base_r = w << 6u;
        if (base_r + 64u > num_rows) {
            word &= ((uint64_t{1} << (num_rows - base_r)) - 1ULL);
        }
        BOBCAT_OSD_NO_UNROLL
        for (uint32_t b = 0u; b < 64u && word != 0ULL; ++b) {
            if ((word & 1ULL) != 0ULL) {
                if (out_limbs == 8u) {
                    Backend::xor_row64(out_vec, mat[base_r + b]);
                } else {
                    BOBCAT_OSD_NO_AUTOVEC
                    for (uint32_t l = 0u; l < out_limbs; ++l) {
                        out_vec[l] ^= mat[base_r + b][l];
                    }
                }
            }
            word >>= 1u;
        }
    }
}

#if defined(__aarch64__) || defined(_M_ARM64)
[[maybe_unused]] __attribute__((noinline)) static void tep_score_stripe_step(
#else
static inline void tep_score_stripe_step(
#endif
    OsdNibbleWorkspace *nw,
    uint32_t off,
    uint32_t p_bytes,
    bool single_chunk_fast) noexcept {
    if constexpr (Backend::kVecBytes > 1u) {
        const typename Backend::Vec m0f = Backend::set1_u8(0x0Fu);
        const typename Backend::Vec m00ff = Backend::set1_u16(0x00FFu);

        if (single_chunk_fast) {
            typename Backend::Vec acc0_ev = Backend::zero();
            typename Backend::Vec acc0_od = Backend::zero();
            typename Backend::Vec acc1_ev = Backend::zero();
            typename Backend::Vec acc1_od = Backend::zero();

            BOBCAT_OSD_NO_UNROLL
            for (uint32_t b = 0u; b < p_bytes; ++b) {
                const typename Backend::Vec raw = Backend::loadu(&nw->byte_T[b][off]);
                const typename Backend::Vec lo_nib = Backend::bit_and(raw, m0f);
                const typename Backend::Vec hi_nib = Backend::srli_byte4(raw, m0f);
                const uint32_t g0 = 2u * b;
                const uint32_t g1 = g0 + 1u;

                const typename Backend::Vec v0_lo = Backend::lut16(nw->b0[g0], lo_nib);
                const typename Backend::Vec v0_hi = Backend::lut16(nw->b0[g1], hi_nib);
                acc0_ev = Backend::add_u16(acc0_ev, Backend::add_u16(
                    Backend::bit_and(v0_lo, m00ff), Backend::bit_and(v0_hi, m00ff)));
                acc0_od = Backend::add_u16(acc0_od, Backend::add_u16(
                    Backend::srli_u16_8(v0_lo), Backend::srli_u16_8(v0_hi)));

                const typename Backend::Vec v1_lo = Backend::lut16(nw->b1[g0], lo_nib);
                const typename Backend::Vec v1_hi = Backend::lut16(nw->b1[g1], hi_nib);
                acc1_ev = Backend::add_u16(acc1_ev, Backend::add_u16(
                    Backend::bit_and(v1_lo, m00ff), Backend::bit_and(v1_hi, m00ff)));
                acc1_od = Backend::add_u16(acc1_od, Backend::add_u16(
                    Backend::srli_u16_8(v1_lo), Backend::srli_u16_8(v1_hi)));
            }
            Backend::store_combined_u32(
                nw->out_costs + off, nw->piv_costs + off, acc0_ev, acc0_od, acc1_ev, acc1_od);
            return;
        }

        for (uint32_t b_start = 0u; b_start < p_bytes; b_start += 16u) {
            const uint32_t b_end = ((b_start + 16u) < p_bytes) ? (b_start + 16u) : p_bytes;
            typename Backend::Vec acc0_ev = Backend::zero();
            typename Backend::Vec acc0_od = Backend::zero();
            typename Backend::Vec acc1_ev = Backend::zero();
            typename Backend::Vec acc1_od = Backend::zero();

            BOBCAT_OSD_NO_UNROLL
            for (uint32_t b = b_start; b < b_end; ++b) {
                const typename Backend::Vec raw = Backend::loadu(&nw->byte_T[b][off]);
                const typename Backend::Vec lo_nib = Backend::bit_and(raw, m0f);
                const typename Backend::Vec hi_nib = Backend::srli_byte4(raw, m0f);

                const uint32_t g0 = 2u * b;
                const uint32_t g1 = g0 + 1u;

                const typename Backend::Vec v0_lo = Backend::lut16(nw->b0[g0], lo_nib);
                const typename Backend::Vec v0_hi = Backend::lut16(nw->b0[g1], hi_nib);
                acc0_ev = Backend::add_u16(acc0_ev, Backend::add_u16(
                    Backend::bit_and(v0_lo, m00ff), Backend::bit_and(v0_hi, m00ff)));
                acc0_od = Backend::add_u16(acc0_od, Backend::add_u16(
                    Backend::srli_u16_8(v0_lo), Backend::srli_u16_8(v0_hi)));

                const typename Backend::Vec v1_lo = Backend::lut16(nw->b1[g0], lo_nib);
                const typename Backend::Vec v1_hi = Backend::lut16(nw->b1[g1], hi_nib);
                acc1_ev = Backend::add_u16(acc1_ev, Backend::add_u16(
                    Backend::bit_and(v1_lo, m00ff), Backend::bit_and(v1_hi, m00ff)));
                acc1_od = Backend::add_u16(acc1_od, Backend::add_u16(
                    Backend::srli_u16_8(v1_lo), Backend::srli_u16_8(v1_hi)));
            }

            Backend::add_ev_od_u16_to_u32(nw->out_costs + off, acc0_ev, acc0_od, 0u);
            Backend::add_ev_od_u16_to_u32(nw->out_costs + off, acc1_ev, acc1_od, 8u);

            if (nw->has_b2 != 0u) {
                typename Backend::Vec acc2_ev = Backend::zero();
                typename Backend::Vec acc2_od = Backend::zero();
                BOBCAT_OSD_NO_UNROLL
                for (uint32_t b = b_start; b < b_end; ++b) {
                    const typename Backend::Vec raw = Backend::loadu(&nw->byte_T[b][off]);
                    const typename Backend::Vec lo_nib = Backend::bit_and(raw, m0f);
                    const typename Backend::Vec hi_nib = Backend::srli_byte4(raw, m0f);
                    const uint32_t g0 = 2u * b;
                    const uint32_t g1 = g0 + 1u;
                    const typename Backend::Vec v2_lo = Backend::lut16(nw->b2[g0], lo_nib);
                    const typename Backend::Vec v2_hi = Backend::lut16(nw->b2[g1], hi_nib);
                    acc2_ev = Backend::add_u16(acc2_ev, Backend::add_u16(
                        Backend::bit_and(v2_lo, m00ff), Backend::bit_and(v2_hi, m00ff)));
                    acc2_od = Backend::add_u16(acc2_od, Backend::add_u16(
                        Backend::srli_u16_8(v2_lo), Backend::srli_u16_8(v2_hi)));
                }
                Backend::add_ev_od_u16_to_u32(nw->out_costs + off, acc2_ev, acc2_od, 16u);
            }
        }
    }
}

static uint32_t tep_score_batch64_impl(
    OsdNibbleWorkspace *nw,
    uint32_t count,
    uint32_t p_bytes,
    uint32_t p_stride) noexcept {
    if constexpr (Backend::kVecBytes == 1u) {
        uint32_t best = 0xFFFFFFFFu;
        const uint8_t *row = nw->tile_bytes;
        BOBCAT_OSD_NO_AUTOVEC
        for (uint32_t p = 0u; p < count; ++p, row += p_stride) {
            uint32_t sum = nw->piv_costs[p];
            BOBCAT_OSD_NO_AUTOVEC
            for (uint32_t b = 0u; b < p_bytes; ++b) {
                const uint8_t v = row[b];
                const uint32_t lo = static_cast<uint32_t>(v) & 0x0Fu;
                const uint32_t hi = (static_cast<uint32_t>(v) >> 4u) & 0x0Fu;
                const uint32_t g0 = 2u * b;
                const uint32_t g1 = g0 + 1u;
                sum += static_cast<uint32_t>(nw->b0[g0][lo]) | (static_cast<uint32_t>(nw->b1[g0][lo]) << 8u);
                sum += static_cast<uint32_t>(nw->b0[g1][hi]) | (static_cast<uint32_t>(nw->b1[g1][hi]) << 8u);
                if (nw->has_b2 != 0u) {
                    sum += (static_cast<uint32_t>(nw->b2[g0][lo]) << 16u) +
                           (static_cast<uint32_t>(nw->b2[g1][hi]) << 16u);
                }
            }
            nw->out_costs[p] = sum;
            if (sum < best) {
                best = sum;
            }
        }
        return best;
    } else {
        const auto try_fast_p8 = []<typename B>(OsdNibbleWorkspace *w) noexcept -> uint32_t {
            if constexpr (B::kVecBytes == 64u) {
                return B::score_batch64_p8_fast(w);
            } else {
                (void)w;
                return 0u;
            }
        };
        if constexpr (Backend::kVecBytes == 64u) {
            if (count == 64u && p_bytes == 8u && p_stride == 8u && nw->has_b2 == 0u) {
                return try_fast_p8.template operator()<Backend>(nw);
            }
        }
        const uint32_t p_bytes8 = (p_bytes + 7u) & ~7u;
        for (uint32_t rb = 0u; rb < count; rb += 8u) {
            const uint8_t *src_base = nw->tile_bytes + static_cast<size_t>(rb) * p_stride;
            for (uint32_t cb = 0u; cb < p_bytes8; cb += 8u) {
                Backend::transpose8x8(src_base + cb, p_stride, &nw->byte_T[cb][rb], 64u);
            }
        }

        const bool single_chunk_fast = (nw->has_b2 == 0u); // max sum <= 64 * 510 = 32640 <= 65535
        if (!single_chunk_fast) {
            Backend::copy_costs64(nw->out_costs, nw->piv_costs);
        }

        BOBCAT_OSD_NO_UNROLL
        for (uint32_t off = 0u; off < count; off += static_cast<uint32_t>(Backend::kVecBytes)) {
            tep_score_stripe_step(nw, off, p_bytes, single_chunk_fast);
        }

        if (count == 64u) {
            return Backend::min_costs64(nw->out_costs);
        }
        uint32_t best = 0xFFFFFFFFu;
        BOBCAT_OSD_NO_AUTOVEC
        for (uint32_t p = 0u; p < count; ++p) {
            if (nw->out_costs[p] < best) {
                best = nw->out_costs[p];
            }
        }
        return best;
    }
}
