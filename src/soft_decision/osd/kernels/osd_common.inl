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
                    for (uint32_t l = 0u; l < kOsdMaxLimbs && l < out_limbs; ++l) {
                        out_vec[l] ^= mat[base_r + b][l];
                    }
                }
            }
            word >>= 1u;
        }
    }
}

// Match each plane to the lane order consumed by store_combined_u32.
// SSSE3 pairs adjacent lookup results in two contiguous groups. The
// other backends accumulate even and odd lanes separately.
template <typename B>
static inline void add_nibble_pair(
    typename B::Vec &first, typename B::Vec &last, typename B::Vec a, typename B::Vec b) noexcept {
    if constexpr (requires { B::add_pair(first, last, a, b); }) {
        B::add_pair(first, last, a, b);
    } else {
        const auto m = B::set1_u16(0x00ffu);
        first = B::add_u16(first, B::add_u16(B::bit_and(a, m), B::bit_and(b, m)));
        last = B::add_u16(last, B::add_u16(B::srli_u16_8(a), B::srli_u16_8(b)));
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
    bool high_plane) noexcept {
    if constexpr (Backend::kVecBytes > 1u) {
        const typename Backend::Vec m0f = Backend::set1_u8(0x0Fu);
        const typename Backend::Vec m00ff = Backend::set1_u16(0x00FFu);

        // A candidate has at most 64 parity bytes. Each cost plane
        // sums 128 unsigned bytes, at most 32,640 before widening.
        static_assert(((kOsdMaxN + 7u) / 8u) * 2u * 255u <= 32767u);
        typename Backend::Vec first0 = Backend::zero();
        typename Backend::Vec last0 = Backend::zero();
        typename Backend::Vec first1 = Backend::zero();
        typename Backend::Vec last1 = Backend::zero();

        BOBCAT_OSD_NO_UNROLL
        for (uint32_t b = 0u; b < p_bytes; ++b) {
            const typename Backend::Vec raw = Backend::loadu(&nw->byte_T[b][off]);
            const typename Backend::Vec lo_nib = Backend::bit_and(raw, m0f);
            const typename Backend::Vec hi_nib = Backend::srli_byte4(raw, m0f);
            const uint32_t g0 = 2u * b;
            const uint32_t g1 = g0 + 1u;

            const typename Backend::Vec v0_lo = Backend::lut16(nw->b0[g0], lo_nib);
            const typename Backend::Vec v0_hi = Backend::lut16(nw->b0[g1], hi_nib);
            add_nibble_pair<Backend>(first0, last0, v0_lo, v0_hi);

            const typename Backend::Vec lut1_lo = Backend::lut16(nw->b1[g0], lo_nib);
            const typename Backend::Vec lut1_hi = Backend::lut16(nw->b1[g1], hi_nib);
            add_nibble_pair<Backend>(first1, last1, lut1_lo, lut1_hi);
        }
        Backend::store_combined_u32(
            nw->out_costs + off, nw->piv_costs + off, first0, last0, first1, last1);

        if (high_plane) {
            typename Backend::Vec acc2_ev = Backend::zero();
            typename Backend::Vec acc2_od = Backend::zero();
            BOBCAT_OSD_NO_UNROLL
            for (uint32_t b = 0u; b < p_bytes; ++b) {
                const typename Backend::Vec raw = Backend::loadu(&nw->byte_T[b][off]);
                const typename Backend::Vec lo_nib = Backend::bit_and(raw, m0f);
                const typename Backend::Vec hi_nib = Backend::srli_byte4(raw, m0f);
                const uint32_t g0 = 2u * b;
                const uint32_t g1 = g0 + 1u;
                const typename Backend::Vec lut2_lo = Backend::lut16(nw->b2[g0], lo_nib);
                const typename Backend::Vec lut2_hi = Backend::lut16(nw->b2[g1], hi_nib);
                acc2_ev = Backend::add_u16(acc2_ev, Backend::add_u16(
                    Backend::bit_and(lut2_lo, m00ff), Backend::bit_and(lut2_hi, m00ff)));
                acc2_od = Backend::add_u16(acc2_od, Backend::add_u16(
                    Backend::srli_u16_8(lut2_lo), Backend::srli_u16_8(lut2_hi)));
            }
            Backend::add_ev_od_u16_to_u32(nw->out_costs + off, acc2_ev, acc2_od, 16u);
        }
    }
}

static uint32_t tep_score_batch64_impl(
    OsdNibbleWorkspace *nw,
    uint32_t count,
    uint32_t p_bytes,
    uint32_t p_stride) noexcept {
    if constexpr (Backend::kVecBytes == 1u) {
        // Sum each byte plane before applying its weight. Addition preserves
        // carries from the lower planes. Only read b2 when it was populated.
        // Bytes == 0 selects the runtime length, including an empty parity.
        const auto score = [&]<uint32_t Bytes, bool High>() noexcept {
            uint32_t best = 0xFFFFFFFFu;
            const uint8_t *row = nw->tile_bytes;
            BOBCAT_OSD_NO_AUTOVEC
            for (uint32_t p = 0u; p < count; ++p, row += p_stride) {
                uint32_t low = 0u, middle = 0u, high = 0u;
                BOBCAT_OSD_NO_AUTOVEC
                for (uint32_t b = 0u; b < (Bytes != 0u ? Bytes : p_bytes); ++b) {
                    const uint8_t v = row[b];
                    const uint32_t lo = static_cast<uint32_t>(v) & 0x0Fu;
                    const uint32_t hi = (static_cast<uint32_t>(v) >> 4u) & 0x0Fu;
                    const uint32_t g0 = 2u * b;
                    const uint32_t g1 = g0 + 1u;
                    low += nw->b0[g0][lo] + nw->b0[g1][hi];
                    middle += nw->b1[g0][lo] + nw->b1[g1][hi];
                    if constexpr (High) {
                        high += nw->b2[g0][lo] + nw->b2[g1][hi];
                    }
                }
                const uint32_t sum = nw->piv_costs[p] + low + (middle << 8u) + (high << 16u);
                nw->out_costs[p] = sum;
                if (sum < best) {
                    best = sum;
                }
            }
            return best;
        };
        if (p_bytes == 8u && nw->has_b2 == 0u) {
            return score.template operator()<8u, false>();
        }
        return nw->has_b2 ? score.template operator()<0u, true>() : score.template operator()<0u, false>();
    } else {
        if constexpr (Backend::kVecBytes == 32u || Backend::kVecBytes == 64u) {
            if (count == 64u && p_bytes == 8u && p_stride == 8u && nw->has_b2 == 0u) {
                const auto score_p8 = []<typename B>(OsdNibbleWorkspace *w) noexcept -> uint32_t {
                    if constexpr (B::kVecBytes == 64u) {
                        return B::score_batch64_p8_fast(w);
                    } else if constexpr (B::kVecBytes == 32u) {
                        B::transpose32x8(w, 0u);
                        B::transpose32x8(w, 32u);
                        tep_score_stripe_step(w, 0u, 8u, false);
                        tep_score_stripe_step(w, 32u, 8u, false);
                        return B::min_costs64(w->out_costs);
                    } else {
                        return 0u;
                    }
                };
                return score_p8.template operator()<Backend>(nw);
            }
        }
        const uint32_t p_bytes8 = (p_bytes + 7u) & ~7u;
        for (uint32_t rb = 0u; rb < count; rb += 8u) {
            const uint8_t *src_base = nw->tile_bytes + static_cast<size_t>(rb) * p_stride;
            for (uint32_t cb = 0u; cb < p_bytes8; cb += 8u) {
                Backend::transpose8x8(src_base + cb, p_stride, &nw->byte_T[cb][rb], 64u);
            }
        }

        const bool high_plane = nw->has_b2 != 0u;
        BOBCAT_OSD_NO_UNROLL
        for (uint32_t off = 0u; off < count; off += static_cast<uint32_t>(Backend::kVecBytes)) {
            tep_score_stripe_step(nw, off, p_bytes, high_plane);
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
