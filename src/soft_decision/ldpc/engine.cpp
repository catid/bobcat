/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — M3-A LDPC_HF Encoder, Layered Min-Sum BP & OSD-1..3 Rescue Engine
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <type_traits>
#include <string.h>
#include "ldpc/internal.hpp"
#include "ldpc/kernels.hpp"
#include "core/bitspan.hpp"
#include "core/checked.hpp"
#include "core/commit.hpp"
#include "core/metrics.hpp"
#include "core/private.hpp"
#include "verify/internal.hpp"

namespace bobcat::ldpc {

namespace {

struct LdpcArena {
    uint8_t *base;
    size_t capacity;
    size_t offset;

    static BOBCAT_FORCEINLINE bool init(LdpcArena *out, bobcat_rw_t ws) noexcept {
        if (ws.data == nullptr || !is_aligned_ptr(ws.data, BOBCAT_WORKSPACE_ALIGN) ||
            !span_address_valid(ws.data, ws.bytes)) {
            return false;
        }
        out->base = static_cast<uint8_t *>(ws.data);
        out->capacity = ws.bytes;
        out->offset = 0u;
        return true;
    }

    BOBCAT_FORCEINLINE size_t mark() const noexcept { return offset; }

    BOBCAT_FORCEINLINE bool rewind(size_t saved) noexcept {
        if (saved > offset || (saved & 63u) != 0u) {
            return false;
        }
        offset = saved;
        return true;
    }

    template <typename T>
    BOBCAT_FORCEINLINE T *alloc_array(size_t count) noexcept {
        size_t raw_bytes = 0u;
        size_t aligned_bytes = 0u;
        size_t next_off = 0u;
        if (!checked_mul_size(count, sizeof(T), &raw_bytes) ||
            !round_up_64(raw_bytes, &aligned_bytes) ||
            !checked_add_size(offset, aligned_bytes, &next_off) ||
            next_off > capacity) {
            return nullptr;
        }
        void *ptr = base + offset;
        offset = next_off;
        return static_cast<T *>(ptr);
    }
};


static constexpr uint32_t kProfileTagLdpcBase = 0x4C445000u; // 'LDP\0' | graph_id

static bobcat_status_t validate_ldpc_params(
    const bobcat_ldpc_hf_params_t *p,
    const LdpcProfileSpec **out_spec,
    ParentGraphInfo *out_parent) noexcept {
    if (p == nullptr || !is_aligned_ptr(p, alignof(bobcat_ldpc_hf_params_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const LdpcProfileSpec *spec = get_profile_spec(p->graph);
    if (spec == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    if (p->iterations > 32u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->order > spec->max_order) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->fold_crc != 0u) {
        if (p->fold_crc != 1u || p->graph != BOBCAT_LDPC_FT8) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }
    if (!get_parent_graph(spec->parent_id, out_parent)) {
        return BOBCAT_ERR_INTERNAL;
    }
    *out_spec = spec;
    return BOBCAT_OK;
}

// Encodes u_bits user payload (user_msb) into both parent_cw_words (parent.n LE64 bits)
// and wire_cw_words (spec.n_wire LE64 bits). Uses small caller-supplied arena scratch arrays.
static void encode_user_to_le64(
    const LdpcProfileSpec &spec,
    const ParentGraphInfo &parent,
    const uint8_t *user_msb,
    uint8_t *sys_msb_scratch,
    uint8_t *sys_bits_scratch,
    uint64_t *parent_cw_words,
    uint64_t *wire_cw_words) noexcept {
    build_systematic_with_outer_msb(spec, user_msb, sys_msb_scratch);

    const uint32_t parent_words = (parent.n + 63u) >> 6u;
    const uint32_t wire_words   = (spec.n_wire + 63u) >> 6u;
    for (uint32_t w = 0u; w < parent_words; ++w) {
        parent_cw_words[w] = 0ULL;
    }

    if (parent.dense_gen_rows != nullptr) {
        for (uint32_t r = 0u; r < parent.k; ++r) {
            const uint64_t mask = 0ULL - static_cast<uint64_t>(get_bit_msb(sys_msb_scratch, r));
            const uint64_t *grow = parent.dense_gen_rows + static_cast<size_t>(r) * parent_words;
            for (uint32_t w = 0u; w < parent_words; ++w) {
                parent_cw_words[w] ^= (grow[w] & mask);
            }
        }
        for (uint32_t w = 0u; w < wire_words; ++w) {
            wire_cw_words[w] = parent_cw_words[w];
        }
        return;
    }

    // Running-XOR Repeat-Accumulate encoder (IDs 9..22, codec2 1.2.0 + FreeDV shortened wire profiles)
    for (uint32_t w = 0u; w < wire_words; ++w) {
        wire_cw_words[w] = 0ULL;
    }
    for (uint32_t j = 0u; j < spec.s_sent; ++j) {
        const uint64_t bit = static_cast<uint64_t>(get_bit_msb(sys_msb_scratch, j));
        sys_bits_scratch[j] = static_cast<uint8_t>(bit);
        parent_cw_words[j >> 6u] |= (bit << (j & 63u));
        wire_cw_words[j >> 6u]   |= (bit << (j & 63u));
    }
    for (uint32_t j = spec.s_sent; j < parent.k; ++j) {
        sys_bits_scratch[j] = 1u;
        parent_cw_words[j >> 6u] |= (uint64_t{1} << (j & 63u));
    }

    uint8_t p_acc = 0u;
    for (uint32_t r = 0u; r < parent.m; ++r) {
        const uint32_t e0 = parent.row_offsets[r];
        const uint32_t e1 = parent.row_offsets[r + 1u];
        for (uint32_t e = e0; e < e1; ++e) {
            const uint32_t col = parent.check_cols[e];
            if (col < parent.k) {
                p_acc ^= sys_bits_scratch[col];
            }
        }
        const uint64_t b = static_cast<uint64_t>(p_acc & 1u);
        const uint32_t p_parent = static_cast<uint32_t>(parent.k) + r;
        const uint32_t p_wire   = static_cast<uint32_t>(spec.s_sent) + r;
        parent_cw_words[p_parent >> 6u] |= (b << (p_parent & 63u));
        wire_cw_words[p_wire >> 6u]     |= (b << (p_wire & 63u));
    }
}

static void extract_wire_words_from_parent(
    const LdpcProfileSpec &spec,
    const ParentGraphInfo &parent,
    const uint64_t *parent_cw_words,
    uint64_t *wire_cw_words) noexcept {
    const uint32_t wire_words = (spec.n_wire + 63u) >> 6u;
    if (spec.fixed_ones == 0u) {
        for (uint32_t w = 0u; w < wire_words; ++w) {
            wire_cw_words[w] = parent_cw_words[w];
        }
        if ((spec.n_wire & 63u) != 0u) {
            wire_cw_words[wire_words - 1u] &= ((uint64_t{1} << (spec.n_wire & 63u)) - 1ULL);
        }
        return;
    }
    for (uint32_t w = 0u; w < wire_words; ++w) {
        wire_cw_words[w] = 0ULL;
    }
    for (uint32_t i = 0u; i < spec.s_sent; ++i) {
        if (get_bit_le64(parent_cw_words, i) != 0u) {
            wire_cw_words[i >> 6u] |= (uint64_t{1} << (i & 63u));
        }
    }
    for (uint32_t r = 0u; r < parent.m; ++r) {
        const uint32_t p_col = static_cast<uint32_t>(parent.k) + r;
        const uint32_t w_col = static_cast<uint32_t>(spec.s_sent) + r;
        if (get_bit_le64(parent_cw_words, p_col) != 0u) {
            wire_cw_words[w_col >> 6u] |= (uint64_t{1} << (w_col & 63u));
        }
    }
}

// Dual parity-check reweighting lower bound (proved in Lean 4 `dual_check_reweighting_lb`):
// pushes non-pivot parity disagreements into `dual_floor_q8` using single CSR rows and adjacent 2-row XOR checks,
// producing sound effective per-coordinate `(eff_hard_words, eff_abs_q8)` for every rival codeword in C.
static uint32_t append_linear_crc_check_rows_256(
    const LdpcProfileSpec *spec,
    uint32_t n_parent,
    uint32_t base_m,
    uint32_t max_rows,
    uint64_t *rows_4w) noexcept {
    if (spec == nullptr || n_parent > 256u) {
        return base_m;
    }
    uint32_t w_crc = 0u;
    switch (spec->outer_kind) {
        case kOuterCrc14Ft8:   w_crc = 14u; break;
        case kOuterCrc13Msk90: w_crc = 13u; break;
        case kOuterCrc24Fst:   w_crc = 24u; break;
        case kOuterCrc16Datac: w_crc = 16u; break;
        default: return base_m;
    }
    if (static_cast<uint32_t>(spec->u_bits) + w_crc > n_parent || base_m + w_crc > max_rows) {
        return base_m;
    }
    for (uint32_t t = 0u; t < w_crc; ++t) {
        uint64_t *dst = rows_4w + 4u * (base_m + t);
        dst[0] = 0ULL; dst[1] = 0ULL; dst[2] = 0ULL; dst[3] = 0ULL;
        const uint32_t ccol = static_cast<uint32_t>(spec->u_bits) + t;
        dst[ccol >> 6u] |= (uint64_t{1} << (ccol & 63u));
    }
    for (uint32_t u = 0u; u < spec->u_bits; ++u) {
        uint64_t unit_w[4] = { 0ULL, 0ULL, 0ULL, 0ULL };
        unit_w[u >> 6u] = (uint64_t{1} << (u & 63u));
        const uint32_t syn = compute_linear_crc_syndrome_le64(*spec, unit_w, /*is_homogeneous_row=*/true);
        const uint32_t uw = u >> 6u;
        const uint64_t umask = (uint64_t{1} << (u & 63u));
        for (uint32_t t = 0u; t < w_crc; ++t) {
            if (((syn >> (w_crc - 1u - t)) & 1u) != 0u) {
                rows_4w[4u * (base_m + t) + uw] |= umask;
            }
        }
    }
    return base_m + w_crc;
}

static constexpr uint8_t kDeBruijnCtz64[64] = {
     0u,  1u, 48u,  2u, 57u, 49u, 28u,  3u,
    61u, 58u, 50u, 42u, 38u, 29u, 17u,  4u,
    62u, 55u, 59u, 36u, 53u, 51u, 43u, 22u,
    45u, 39u, 33u, 30u, 24u, 18u, 12u,  5u,
    63u, 47u, 56u, 27u, 60u, 41u, 37u, 16u,
    54u, 35u, 52u, 21u, 44u, 32u, 23u, 11u,
    46u, 26u, 40u, 15u, 34u, 20u, 31u, 10u,
    25u, 14u, 19u,  9u, 13u,  8u,  7u,  6u
};

static constexpr uint32_t ctz64_gpr(uint64_t x) noexcept {
    const uint64_t lsb = x & (uint64_t{0} - x);
    uint64_t idx = (lsb * 0x03F79D71B4CB0A89ULL) >> 58u;
#if defined(__GNUC__) || defined(__clang__)
    if (!std::is_constant_evaluated()) {
        asm("" : "+r"(idx));
    }
#endif
    return static_cast<uint32_t>(kDeBruijnCtz64[idx]);
}

consteval bool verify_debruijn_ctz64_all64() noexcept {
    for (uint32_t b = 0u; b < 64u; ++b) {
        if (ctz64_gpr(uint64_t{1} << b) != b) return false;
        if (ctz64_gpr((~uint64_t{0}) << b) != b) return false;
    }
    return true;
}
static_assert(verify_debruijn_ctz64_all64(), "De Bruijn ctz64 all-64-bit bijection");

BOBCAT_NOINLINE static int64_t compute_ldpc_dual_reweight_q8(
    const ParentGraphInfo &parent,
    uint32_t s_sent,
    const uint64_t *ref_cw_words,
    const uint64_t *chan_hard_words,
    const uint16_t *chan_abs_q8,
    int32_t *err_rem,
    int32_t *clean_rem,
    uint64_t *eff_hard_words,
    uint16_t *eff_abs_q8,
    const uint8_t *protect_piv_mask = nullptr,
    int32_t piv_keep_quarters = 2,
    const LdpcProfileSpec *spec = nullptr) noexcept {
    const uint32_t n = parent.n;
    const uint32_t k_par = parent.k;
    const uint32_t parent_words = (n + 63u) >> 6u;
    for (uint32_t v = 0u; v < n; ++v) {
        if (v >= s_sent && v < k_par) {
            err_rem[v] = 0;
            clean_rem[v] = 0;
            continue;
        }
        const uint32_t r_bit = get_bit_le64(ref_cw_words, v);
        const uint32_t y_bit = get_bit_le64(chan_hard_words, v);
        const int32_t mag = static_cast<int32_t>(chan_abs_q8[v]);
        if (r_bit != y_bit) {
            err_rem[v] = mag;
            clean_rem[v] = 0;
        } else {
            err_rem[v] = 0;
            clean_rem[v] = mag;
        }
    }

    int64_t dual_floor_q8 = 0;
    auto relax_subset = [&](const uint32_t *vars, uint32_t deg, int32_t div_share, bool skip_if_piv_clean) noexcept {
        if (deg < 2u) {
            return;
        }
        uint32_t err_cnt = 0u;
        uint32_t err_idx = 0u;
        int32_t min_clean = INT32_MAX;
        for (uint32_t i = 0u; i < deg; ++i) {
            const uint32_t v = vars[i];
            if (err_rem[v] > 0) {
                ++err_cnt;
                err_idx = v;
            } else {
                int32_t avail = clean_rem[v];
                if (protect_piv_mask != nullptr && protect_piv_mask[v] != 0u) {
                    if (skip_if_piv_clean || piv_keep_quarters >= 4) {
                        return;
                    }
                    const int32_t floor_keep = (static_cast<int32_t>(chan_abs_q8[v]) * piv_keep_quarters + 3) >> 2;
                    avail = (avail > floor_keep) ? (avail - floor_keep) : 0;
                }
                if (avail < min_clean) {
                    min_clean = avail;
                }
            }
        }
        if (err_cnt == 1u && min_clean > 0) {
            int32_t alpha = 0;
            if (div_share > 1) {
                const int32_t c_cap = min_clean / div_share;
                const int32_t e_cap = (err_rem[err_idx] + div_share - 1) / div_share;
                alpha = (e_cap < c_cap) ? e_cap : c_cap;
            } else {
                alpha = (err_rem[err_idx] < min_clean) ? err_rem[err_idx] : min_clean;
            }
            if (alpha > 0) {
                dual_floor_q8 += alpha;
                err_rem[err_idx] -= alpha;
                for (uint32_t i = 0u; i < deg; ++i) {
                    const uint32_t v = vars[i];
                    if (v != err_idx) {
                        clean_rem[v] -= alpha;
                    }
                }
            }
        }
    };

    uint32_t row_vars[64];
    for (uint32_t pass = 0u; pass < 2u; ++pass) {
        const int32_t div_share = (pass == 0u) ? 2 : 1;
        for (uint32_t r = 0u; r < parent.m; ++r) {
            uint32_t deg = 0u;
            const uint32_t e0 = parent.row_offsets[r];
            const uint32_t e1 = parent.row_offsets[r + 1u];
            for (uint32_t e = e0; e < e1 && deg < 64u; ++e) {
                const uint32_t col = parent.check_cols[e];
                if (col >= s_sent && col < k_par) {
                    continue;
                }
                row_vars[deg++] = col;
            }
            relax_subset(row_vars, deg, div_share, false);
        }
    }

    // Pass 3: Iterative sparse dual peeling (1-row + 2-row pop<=12 + 3-row pop<=14) until convergence on short codes
    if (n <= 256u && parent.m >= 2u && parent.m <= 192u) {
        uint64_t srows[192 * 4];
        uint8_t col_rdeg[256] = { 0u };
        uint8_t col_rlist[256][8];
        for (uint32_t r = 0u; r < parent.m; ++r) {
            srows[4u * r + 0u] = 0ULL; srows[4u * r + 1u] = 0ULL;
            srows[4u * r + 2u] = 0ULL; srows[4u * r + 3u] = 0ULL;
            for (uint32_t e = parent.row_offsets[r]; e < parent.row_offsets[r + 1u]; ++e) {
                const uint32_t col = parent.check_cols[e];
                if (col >= s_sent && col < k_par) continue;
                srows[4u * r + (col >> 6u)] |= (uint64_t{1} << (col & 63u));
                if (col_rdeg[col] < 8u) col_rlist[col][col_rdeg[col]++] = static_cast<uint8_t>(r);
            }
        }
        uint64_t emask[4] = { 0ULL, 0ULL, 0ULL, 0ULL };
        uint64_t zmask[4] = { 0ULL, 0ULL, 0ULL, 0ULL };
        auto refresh_v = [&](uint32_t v) noexcept {
            const uint32_t w = v >> 6u;
            const uint64_t b = (uint64_t{1} << (v & 63u));
            if (err_rem[v] > 0) { emask[w] |= b; zmask[w] &= ~b; }
            else {
                emask[w] &= ~b;
                int32_t av = clean_rem[v];
                if (protect_piv_mask != nullptr && protect_piv_mask[v] != 0u) {
                    if (piv_keep_quarters >= 4) av = 0;
                    else {
                        const int32_t fk = (static_cast<int32_t>(chan_abs_q8[v]) * piv_keep_quarters + 3) >> 2;
                        av = (av > fk) ? (av - fk) : 0;
                    }
                }
                if (av <= 0) zmask[w] |= b;
                else zmask[w] &= ~b;
            }
        };
        for (uint32_t v = 0u; v < n; ++v) {
            if (v >= s_sent && v < k_par) continue;
            refresh_v(v);
        }

        uint32_t xvars[32];
        auto try_relax_mask = [&](uint64_t m0, uint64_t m1, uint64_t m2, uint64_t m3, uint32_t max_pop, int32_t dsh) noexcept -> bool {
            if (((m0 & zmask[0]) | (m1 & zmask[1]) | (m2 & zmask[2]) | (m3 & zmask[3])) != 0ULL) return false;
            const uint32_t ec = static_cast<uint32_t>(
                popcount64(m0 & emask[0]) + popcount64(m1 & emask[1]) +
                popcount64(m2 & emask[2]) + popcount64(m3 & emask[3]));
            if (ec != 1u) return false;
            const uint32_t pop = static_cast<uint32_t>(
                popcount64(m0) + popcount64(m1) +
                popcount64(m2) + popcount64(m3));
            if (pop < 2u || pop > max_pop) return false;
            uint32_t deg = 0u;
            const uint64_t mw[4] = { m0, m1, m2, m3 };
            for (uint32_t w = 0u; w < 4u; ++w) {
                uint64_t m = mw[w];
                while (m != 0ULL) {
                    const uint32_t b = ctz64_gpr(m);
                    m &= (m - 1ULL);
                    xvars[deg++] = (w << 6u) + b;
                }
            }
            const int64_t pdf = dual_floor_q8;
            relax_subset(xvars, deg, dsh, false);
            if (dual_floor_q8 != pdf) {
                for (uint32_t i = 0u; i < deg; ++i) refresh_v(xvars[i]);
                return true;
            }
            return false;
        };

        for (uint32_t peel_round = 0u; peel_round < 6u; ++peel_round) {
            if ((emask[0] | emask[1] | emask[2] | emask[3]) == 0ULL) break;
            const int64_t round_start_df = dual_floor_q8;

            // (a) Re-sweep single sparse rows (errors peeled in earlier 2/3-row steps unblock degree-6 leaf checks!)
            for (uint32_t r = 0u; r < parent.m; ++r) {
                (void)try_relax_mask(srows[4u * r + 0u], srows[4u * r + 1u], srows[4u * r + 2u], srows[4u * r + 3u], 16u, 1);
            }

            auto build_row_nbr_mask = [&](uint32_t ra, uint64_t nbr_mask[3]) noexcept {
                nbr_mask[0] = 0ULL; nbr_mask[1] = 0ULL; nbr_mask[2] = 0ULL;
                bool overflow_deg = false;
                for (uint32_t e = parent.row_offsets[ra]; e < parent.row_offsets[ra + 1u]; ++e) {
                    const uint32_t col = parent.check_cols[e];
                    if (col >= s_sent && col < k_par) continue;
                    const uint32_t cd = col_rdeg[col];
                    if (cd >= 8u) { overflow_deg = true; break; }
                    for (uint32_t ri = 0u; ri < cd; ++ri) {
                        const uint32_t rb = col_rlist[col][ri];
                        if (rb > ra) {
                            nbr_mask[rb >> 6u] |= (uint64_t{1} << (rb & 63u));
                        }
                    }
                }
                if (overflow_deg) {
                    const uint64_t a0 = srows[4u * ra + 0u], a1 = srows[4u * ra + 1u];
                    const uint64_t a2 = srows[4u * ra + 2u], a3 = srows[4u * ra + 3u];
                    for (uint32_t rb = ra + 1u; rb < parent.m; ++rb) {
                        if (((a0 & srows[4u * rb + 0u]) | (a1 & srows[4u * rb + 1u]) |
                             (a2 & srows[4u * rb + 2u]) | (a3 & srows[4u * rb + 3u])) != 0ULL) {
                            nbr_mask[rb >> 6u] |= (uint64_t{1} << (rb & 63u));
                        }
                    }
                }
            };

            // (b) Intersecting 2-row sparse XORs (half-share first on round 0, then full-share)
            const uint32_t dsh_start = (peel_round == 0u) ? 0u : 1u;
            for (uint32_t dp = dsh_start; dp < 2u; ++dp) {
                if ((emask[0] | emask[1] | emask[2] | emask[3]) == 0ULL) break;
                const int32_t dsh = (dp == 0u) ? 2 : 1;
                for (uint32_t ra = 0u; ra < parent.m; ++ra) {
                    const uint64_t a0 = srows[4u * ra + 0u], a1 = srows[4u * ra + 1u];
                    const uint64_t a2 = srows[4u * ra + 2u], a3 = srows[4u * ra + 3u];
                    uint64_t nbr_mask[3];
                    build_row_nbr_mask(ra, nbr_mask);
                    for (uint32_t nw = 0u; nw < 3u; ++nw) {
                        uint64_t nm = nbr_mask[nw];
                        while (nm != 0ULL) {
                            const uint32_t rb = (nw << 6u) + ctz64_gpr(nm);
                            nm &= (nm - 1ULL);
                            const uint32_t pop2_lim = (2u * parent.max_row_deg > 14u)
                                ? ((2u * parent.max_row_deg - 2u < 20u) ? (2u * parent.max_row_deg - 2u) : 20u)
                                : 12u;
                            (void)try_relax_mask(
                                a0 ^ srows[4u * rb + 0u], a1 ^ srows[4u * rb + 1u],
                                a2 ^ srows[4u * rb + 2u], a3 ^ srows[4u * rb + 3u], pop2_lim, dsh);
                        }
                    }
                }
            }

            // (c) 3-row sparse cancellation (pop <= 15) for 2-row checks with (ec==1,zc==1) or (ec==2,zc==0)
            if ((emask[0] | emask[1] | emask[2] | emask[3]) != 0ULL) {
                for (uint32_t ra = 0u; ra < parent.m; ++ra) {
                    const uint64_t a0 = srows[4u * ra + 0u], a1 = srows[4u * ra + 1u];
                    const uint64_t a2 = srows[4u * ra + 2u], a3 = srows[4u * ra + 3u];
                    uint64_t nbr_mask[3];
                    build_row_nbr_mask(ra, nbr_mask);
                    for (uint32_t nw = 0u; nw < 3u; ++nw) {
                        uint64_t nm = nbr_mask[nw];
                        while (nm != 0ULL) {
                            const uint32_t rb = (nw << 6u) + ctz64_gpr(nm);
                            nm &= (nm - 1ULL);
                            const uint64_t x0 = a0 ^ srows[4u * rb + 0u], x1 = a1 ^ srows[4u * rb + 1u];
                            const uint64_t x2 = a2 ^ srows[4u * rb + 2u], x3 = a3 ^ srows[4u * rb + 3u];
                            const uint64_t zw[4] = { x0 & zmask[0], x1 & zmask[1], x2 & zmask[2], x3 & zmask[3] };
                            const uint64_t ew[4] = { x0 & emask[0], x1 & emask[1], x2 & emask[2], x3 & emask[3] };
                            const uint32_t zc = static_cast<uint32_t>(
                                popcount64(zw[0]) + popcount64(zw[1]) +
                                popcount64(zw[2]) + popcount64(zw[3]));
                            const uint32_t ec = static_cast<uint32_t>(
                                popcount64(ew[0]) + popcount64(ew[1]) +
                                popcount64(ew[2]) + popcount64(ew[3]));
                            uint32_t cp[2];
                            uint32_t n_cp = 0u;
                            if (ec == 1u && zc == 1u) {
                                for (uint32_t w = 0u; w < 4u; ++w) {
                                    if (zw[w] != 0ULL) { cp[n_cp++] = (w << 6u) + ctz64_gpr(zw[w]); break; }
                                }
                            } else if (ec == 2u && zc == 0u) {
                                for (uint32_t w = 0u; w < 4u && n_cp < 2u; ++w) {
                                    uint64_t m = ew[w];
                                    while (m != 0ULL && n_cp < 2u) {
                                        const uint32_t b = ctz64_gpr(m);
                                        m &= (m - 1ULL);
                                        cp[n_cp++] = (w << 6u) + b;
                                    }
                                }
                            } else {
                                continue;
                            }
                            bool hit = false;
                            for (uint32_t ci = 0u; ci < n_cp && !hit; ++ci) {
                                const uint32_t pcol = cp[ci];
                                for (uint32_t ri = 0u; ri < col_rdeg[pcol]; ++ri) {
                                    const uint32_t rc = col_rlist[pcol][ri];
                                    if (rc == ra || rc == rb) continue;
                                    const uint32_t pop3_lim = (3u * parent.max_row_deg > 19u)
                                        ? ((3u * parent.max_row_deg - 4u < 22u) ? (3u * parent.max_row_deg - 4u) : 22u)
                                        : 15u;
                                    if (try_relax_mask(
                                            x0 ^ srows[4u * rc + 0u], x1 ^ srows[4u * rc + 1u],
                                            x2 ^ srows[4u * rc + 2u], x3 ^ srows[4u * rc + 3u], pop3_lim, 1)) {
                                        hit = true;
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // (d) Single degree-6 row with (ec==1, zc==2) or (ec==2, zc==1) or (ec==3, zc==0) cancelled by 2 neighbor rows
            if ((emask[0] | emask[1] | emask[2] | emask[3]) != 0ULL) {
                for (uint32_t ra = 0u; ra < parent.m; ++ra) {
                    const uint64_t a0 = srows[4u * ra + 0u], a1 = srows[4u * ra + 1u];
                    const uint64_t a2 = srows[4u * ra + 2u], a3 = srows[4u * ra + 3u];
                    const uint64_t zw[4] = { a0 & zmask[0], a1 & zmask[1], a2 & zmask[2], a3 & zmask[3] };
                    const uint64_t ew[4] = { a0 & emask[0], a1 & emask[1], a2 & emask[2], a3 & emask[3] };
                    const uint32_t zc = static_cast<uint32_t>(
                        popcount64(zw[0]) + popcount64(zw[1]) +
                        popcount64(zw[2]) + popcount64(zw[3]));
                    const uint32_t ec = static_cast<uint32_t>(
                        popcount64(ew[0]) + popcount64(ew[1]) +
                        popcount64(ew[2]) + popcount64(ew[3]));
                    uint32_t p1 = 0xFFFFFFFFu, p2 = 0xFFFFFFFFu;
                    if (ec == 1u && zc == 2u) {
                        for (uint32_t w = 0u; w < 4u; ++w) {
                            uint64_t m = zw[w];
                            while (m != 0ULL) {
                                const uint32_t c = (w << 6u) + ctz64_gpr(m);
                                m &= (m - 1ULL);
                                if (p1 == 0xFFFFFFFFu) p1 = c; else p2 = c;
                            }
                        }
                    } else if (ec == 2u && zc == 1u) {
                        for (uint32_t w = 0u; w < 4u; ++w) {
                            if (zw[w] != 0ULL) { p1 = (w << 6u) + ctz64_gpr(zw[w]); break; }
                        }
                        for (uint32_t w = 0u; w < 4u; ++w) {
                            if (ew[w] != 0ULL) { p2 = (w << 6u) + ctz64_gpr(ew[w]); break; }
                        }
                    } else if (ec == 3u && zc == 0u) {
                        for (uint32_t w = 0u; w < 4u; ++w) {
                            uint64_t m = ew[w];
                            while (m != 0ULL && p2 == 0xFFFFFFFFu) {
                                const uint32_t c = (w << 6u) + ctz64_gpr(m);
                                m &= (m - 1ULL);
                                if (p1 == 0xFFFFFFFFu) p1 = c; else p2 = c;
                            }
                        }
                    } else {
                        continue;
                    }
                    if (p1 == 0xFFFFFFFFu || p2 == 0xFFFFFFFFu) continue;
                    bool hit = false;
                    for (uint32_t i1 = 0u; i1 < col_rdeg[p1] && !hit; ++i1) {
                        const uint32_t rb = col_rlist[p1][i1];
                        if (rb == ra) continue;
                        for (uint32_t i2 = 0u; i2 < col_rdeg[p2] && !hit; ++i2) {
                            const uint32_t rc = col_rlist[p2][i2];
                            if (rc == ra || rc == rb) continue;
                            const uint32_t pop3b_lim = (3u * parent.max_row_deg > 19u)
                                ? ((3u * parent.max_row_deg - 4u < 22u) ? (3u * parent.max_row_deg - 4u) : 22u)
                                : 15u;
                            if (try_relax_mask(
                                    a0 ^ srows[4u * rb + 0u] ^ srows[4u * rc + 0u],
                                    a1 ^ srows[4u * rb + 1u] ^ srows[4u * rc + 1u],
                                    a2 ^ srows[4u * rb + 2u] ^ srows[4u * rc + 2u],
                                    a3 ^ srows[4u * rb + 3u] ^ srows[4u * rc + 3u], pop3b_lim, 1)) {
                                hit = true;
                            }
                        }
                    }
                }
            }

            if (dual_floor_q8 == round_start_df) break;
        }
    } else if (parent.m >= 2u && parent.m <= 512u) {
        uint32_t xor_vars[64];
        for (uint32_t r = 0u; r + 1u < parent.m; ++r) {
            const uint32_t a0 = parent.row_offsets[r], a1 = parent.row_offsets[r + 1u];
            const uint32_t b0 = parent.row_offsets[r + 1u], b1 = parent.row_offsets[r + 2u];
            if ((a1 - a0) + (b1 - b0) > 64u) continue;
            uint32_t deg = 0u;
            for (uint32_t ea = a0; ea < a1; ++ea) {
                const uint32_t ca = parent.check_cols[ea];
                if (ca >= s_sent && ca < k_par) continue;
                bool in_b = false;
                for (uint32_t eb = b0; eb < b1; ++eb) { if (parent.check_cols[eb] == ca) { in_b = true; break; } }
                if (!in_b) xor_vars[deg++] = ca;
            }
            for (uint32_t eb = b0; eb < b1; ++eb) {
                const uint32_t cb = parent.check_cols[eb];
                if (cb >= s_sent && cb < k_par) continue;
                bool in_a = false;
                for (uint32_t ea = a0; ea < a1; ++ea) { if (parent.check_cols[ea] == cb) { in_a = true; break; } }
                if (!in_a) xor_vars[deg++] = cb;
            }
            relax_subset(xor_vars, deg, 1, false);
        }
    }

    (void)spec;

    for (uint32_t w = 0u; w < parent_words; ++w) {
        eff_hard_words[w] = 0ULL;
    }
    for (uint32_t v = 0u; v < n; ++v) {
        const uint32_t r_bit = get_bit_le64(ref_cw_words, v);
        uint32_t h_bit = r_bit;
        uint16_t a_val = 0u;
        if (err_rem[v] > 0) {
            h_bit = r_bit ^ 1u;
            a_val = static_cast<uint16_t>(err_rem[v] > 65535 ? 65535 : err_rem[v]);
        } else if (clean_rem[v] > 0) {
            h_bit = r_bit;
            a_val = static_cast<uint16_t>(clean_rem[v] > 65535 ? 65535 : clean_rem[v]);
        }
        if (h_bit != 0u) {
            eff_hard_words[v >> 6u] |= (uint64_t{1} << (v & 63u));
        }
        eff_abs_q8[v] = a_val;
    }
    return dual_floor_q8;
}

// Builds the exact u_bits-row homogeneous outer-CRC + inner-LDPC generator basis for short codes (n <= 256)
// when outer_kind is a linear/affine CRC (FT8 CRC-14, MSK90 CRC-13, FST CRC-24, DATAC CRC-16).
// For any two valid codewords c', c* in C, c' ^ c* lies in the span of these u_bits rows, eliminating
// 2^(k - u_bits) phantom non-CRC-valid codewords from the analytic tail!
static uint32_t build_analytic_code_rows_256(
    const LdpcProfileSpec &spec,
    const ParentGraphInfo &parent,
    bool fold_crc,
    uint64_t *out_rows_4w) noexcept {
    const uint32_t parent_words = (parent.n + 63u) >> 6u;
    const bool has_linear_crc =
        (spec.outer_kind == kOuterCrc14Ft8) ||
        (spec.outer_kind == kOuterCrc13Msk90) ||
        (spec.outer_kind == kOuterCrc24Fst) ||
        (spec.outer_kind == kOuterCrc16Datac);

    if (fold_crc || spec.outer_kind == kOuterCrc14Ft8) {
        const uint64_t *fg = get_ft8_folded_gen_rows();
        memset(out_rows_4w, 0, 77u * 32u);
        for (uint32_t r = 0u; r < 77u; ++r) {
            out_rows_4w[4u * r + 0u] = fg[3u * r + 0u];
            out_rows_4w[4u * r + 1u] = fg[3u * r + 1u];
            out_rows_4w[4u * r + 2u] = fg[3u * r + 2u];
        }
        return 77u;
    }

    if (has_linear_crc && spec.u_bits <= 128u && parent.n <= 256u && parent.k <= 144u) {
        const uint32_t u_bits = spec.u_bits;
        const uint32_t k_g = parent.k;
        uint32_t w_crc = 0u;
        switch (spec.outer_kind) {
            case kOuterCrc14Ft8:   w_crc = 14u; break;
            case kOuterCrc13Msk90: w_crc = 13u; break;
            case kOuterCrc24Fst:   w_crc = 24u; break;
            case kOuterCrc16Datac: w_crc = 16u; break;
            default:               w_crc = 0u;  break;
        }
        if (w_crc > 0u && u_bits + w_crc <= k_g) {
            uint64_t inner_rows[144 * 4];
            memset(inner_rows, 0, static_cast<size_t>(k_g) * 32u);
            if (parent.dense_gen_rows != nullptr) {
                for (uint32_t r = 0u; r < k_g; ++r) {
                    for (uint32_t l = 0u; l < parent_words; ++l) {
                        inner_rows[4u * r + l] = parent.dense_gen_rows[r * parent_words + l];
                    }
                }
            } else {
                for (uint32_t r = 0u; r < k_g; ++r) {
                    set_bit_le64(inner_rows + 4u * r, r, 1u);
                }
                uint64_t acc0 = 0ULL, acc1 = 0ULL, acc2 = 0ULL;
                for (uint32_t t = 0u; t < parent.m; ++t) {
                    for (uint32_t e = parent.row_offsets[t]; e < parent.row_offsets[t + 1u]; ++e) {
                        const uint32_t col = parent.check_cols[e];
                        if (col < k_g) {
                            if (col < 64u)       acc0 ^= (uint64_t{1} << col);
                            else if (col < 128u) acc1 ^= (uint64_t{1} << (col - 64u));
                            else                 acc2 ^= (uint64_t{1} << (col - 128u));
                        }
                    }
                    const uint32_t pcol = k_g + t;
                    const uint32_t pw = pcol >> 6u;
                    const uint64_t pb = (uint64_t{1} << (pcol & 63u));
                    uint64_t m0 = acc0;
                    while (m0 != 0ULL) { const uint32_t r = ctz64_gpr(m0); m0 &= (m0 - 1ULL); inner_rows[4u * r + pw] |= pb; }
                    uint64_t m1 = acc1;
                    while (m1 != 0ULL) { const uint32_t r = 64u + ctz64_gpr(m1); m1 &= (m1 - 1ULL); inner_rows[4u * r + pw] |= pb; }
                    uint64_t m2 = acc2;
                    while (m2 != 0ULL) { const uint32_t r = 128u + ctz64_gpr(m2); m2 &= (m2 - 1ULL); inner_rows[4u * r + pw] |= pb; }
                }
            }
            for (uint32_t u = 0u; u < u_bits; ++u) {
                uint64_t unit_w[4] = { 0ULL, 0ULL, 0ULL, 0ULL };
                unit_w[u >> 6u] = (uint64_t{1} << (u & 63u));
                const uint32_t syn = compute_linear_crc_syndrome_le64(spec, unit_w, /*is_homogeneous_row=*/true);
                uint64_t *dst = out_rows_4w + 4u * u;
                dst[0] = inner_rows[4u * u + 0u];
                dst[1] = inner_rows[4u * u + 1u];
                dst[2] = inner_rows[4u * u + 2u];
                dst[3] = inner_rows[4u * u + 3u];
                for (uint32_t t = 0u; t < w_crc; ++t) {
                    if (((syn >> (w_crc - 1u - t)) & 1u) != 0u) {
                        const uint64_t *cr = inner_rows + 4u * (u_bits + t);
                        dst[0] ^= cr[0]; dst[1] ^= cr[1]; dst[2] ^= cr[2]; dst[3] ^= cr[3];
                    }
                }
            }
            return u_bits;
        }
    }

    const uint32_t k_g = parent.k;
    memset(out_rows_4w, 0, static_cast<size_t>(k_g) * 32u);
    if (parent.dense_gen_rows != nullptr) {
        for (uint32_t r = 0u; r < k_g; ++r) {
            for (uint32_t l = 0u; l < parent_words; ++l) {
                out_rows_4w[4u * r + l] = parent.dense_gen_rows[r * parent_words + l];
            }
        }
    } else {
        for (uint32_t u = 0u; u < k_g; ++u) {
            set_bit_le64(out_rows_4w + 4u * u, u, 1u);
        }
        uint64_t acc0 = 0ULL;
        uint64_t acc1 = 0ULL;
        for (uint32_t t = 0u; t < parent.m; ++t) {
            for (uint32_t e = parent.row_offsets[t]; e < parent.row_offsets[t + 1u]; ++e) {
                const uint32_t col = parent.check_cols[e];
                if (col < k_g) {
                    if (col < 64u) acc0 ^= (uint64_t{1} << col);
                    else           acc1 ^= (uint64_t{1} << (col - 64u));
                }
            }
            const uint32_t pcol = k_g + t;
            for (uint32_t u = 0u; u < k_g; ++u) {
                const uint64_t b = (u < 64u) ? ((acc0 >> u) & 1ULL) : ((acc1 >> (u - 64u)) & 1ULL);
                out_rows_4w[4u * u + (pcol >> 6u)] |= (b << (pcol & 63u));
            }
        }
    }
    return k_g;
}

static inline int64_t ceil_div_pos_s64(int64_t num, int64_t den) noexcept {
    return (num >= 0) ? ((num + den - 1) / den) : (num / den);
}

// M-color Holder-packed CSR parity-check super-coordinate DP with conserved parity budget across all M colors:
// Since D(c') >= dual_floor + (1/M) * sum_{c=0..M-1} (D_I(c') + M * D_{P,c}(c')) for every codeword c',
// Holder's inequality gives log2 sum_{c' in U} 2^{-256 D(c')} <= base_hi + ceil((1/M) * sum_{c=0..M-1} rel_hi_c),
// packing up to 100% of CSR check rows into info-disjoint color classes instead of discarding overlapping rows!
static int64_t compute_holder_check_rival_bound_impl_q16(
    const ParentGraphInfo &parent,
    uint32_t s_sent,
    const uint16_t *info_cols,
    uint32_t k_info,
    const uint64_t *cstar_parent_words,
    const uint64_t *eff_hard_words,
    const uint16_t *eff_abs_q8,
    int64_t base_hi_q16,
    uint32_t min_flips,
    uint32_t num_colors,
    bool reverse_rows,
    bool split_parity_half,
    uint8_t *col_flags,
    uint16_t *rem_par_abs,
    uint8_t *row_used) noexcept {
    auto add_q16 = [](int64_t base, int64_t delta) noexcept -> int64_t {
        return (base == BOBCAT_LOG_ZERO || delta == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (base + delta);
    };

    memset(col_flags, 0, parent.n);
    for (uint32_t i = 0u; i < k_info; ++i) {
        col_flags[info_cols[i]] = 1u;
    }
    for (uint32_t v = 0u; v < parent.n; ++v) {
        rem_par_abs[v] = ((col_flags[v] & 1u) == 0u) ? eff_abs_q8[v] : 0u;
    }
    memset(row_used, 0, parent.m);

    int64_t sum_rel_q16 = 0;
    const int64_t m_mult = static_cast<int64_t>(num_colors);

    for (uint32_t color = 0u; color < num_colors; ++color) {
        for (uint32_t i = 0u; i < k_info; ++i) {
            col_flags[info_cols[i]] &= ~uint8_t{2u};
        }

        int64_t dp0 = 0;
        int64_t dp1 = BOBCAT_LOG_ZERO;
        int64_t dp_ge2 = BOBCAT_LOG_ZERO;

        for (uint32_t step = 0u; step < parent.m; ++step) {
            const uint32_t r = reverse_rows ? (parent.m - 1u - step) : step;
            if (row_used[r] != 0u) {
                continue;
            }
            const uint32_t e0 = parent.row_offsets[r];
            const uint32_t e1 = parent.row_offsets[r + 1u];
            uint16_t i_cols[64];
            uint16_t p_cols[64];
            uint32_t n_i = 0u;
            uint32_t n_p = 0u;
            bool ok = true;
            bool any_pos_par = false;
            for (uint32_t e = e0; e < e1; ++e) {
                const uint32_t col = parent.check_cols[e];
                if (col >= s_sent && col < parent.k) {
                    continue;
                }
                const uint8_t fl = col_flags[col];
                if ((fl & 1u) != 0u) {
                    if ((fl & 2u) != 0u || n_i >= 64u) {
                        ok = false;
                        break;
                    }
                    i_cols[n_i++] = static_cast<uint16_t>(col);
                } else {
                    if (n_p >= 64u) {
                        ok = false;
                        break;
                    }
                    if (rem_par_abs[col] > 0u) {
                        any_pos_par = true;
                    }
                    p_cols[n_p++] = static_cast<uint16_t>(col);
                }
            }
            if (!ok || n_i == 0u || n_p == 0u || !any_pos_par) {
                continue;
            }

            uint16_t alloc_arr[64];
            int64_t pe = 0;
            int64_t po = int64_t{1} << 50;
            for (uint32_t b = 0u; b < n_p; ++b) {
                const uint32_t col = p_cols[b];
                const uint16_t avail = rem_par_abs[col];
                const uint16_t alloc = split_parity_half
                    ? static_cast<uint16_t>((avail + 1u) >> 1u)
                    : avail;
                alloc_arr[b] = alloc;
                const bool diff = (get_bit_le64(cstar_parent_words, col) != get_bit_le64(eff_hard_words, col));
                const int64_t mag = static_cast<int64_t>(alloc) * m_mult;
                const int64_t c_same = diff ? mag : int64_t{0};
                const int64_t c_flip = diff ? int64_t{0} : mag;
                const int64_t n_pe = ((pe + c_same) < (po + c_flip)) ? (pe + c_same) : (po + c_flip);
                const int64_t n_po = ((po + c_same) < (pe + c_flip)) ? (po + c_same) : (pe + c_flip);
                pe = n_pe;
                po = n_po;
            }
            if (po == pe) {
                continue;
            }
            row_used[r] = 1u;
            for (uint32_t a = 0u; a < n_i; ++a) {
                col_flags[i_cols[a]] |= 2u;
            }
            for (uint32_t b = 0u; b < n_p; ++b) {
                rem_par_abs[p_cols[b]] = static_cast<uint16_t>(rem_par_abs[p_cols[b]] - alloc_arr[b]);
            }

            int64_t s_e0 = 0;
            int64_t s_o1 = BOBCAT_LOG_ZERO;
            int64_t s_ege2 = BOBCAT_LOG_ZERO;
            int64_t s_oge2 = BOBCAT_LOG_ZERO;
            for (uint32_t a = 0u; a < n_i; ++a) {
                const uint32_t col = i_cols[a];
                const bool diff = (get_bit_le64(cstar_parent_words, col) != get_bit_le64(eff_hard_words, col));
                const int64_t neg_mag = -static_cast<int64_t>(eff_abs_q8[col]) * int64_t{256};
                const int64_t keep_q = diff ? neg_mag : int64_t{0};
                const int64_t flip_q = diff ? int64_t{0} : neg_mag;

                int64_t n_ege2 = verify::logadd_hi_q16(add_q16(s_ege2, keep_q), add_q16(s_oge2, flip_q));
                n_ege2 = verify::logadd_hi_q16(n_ege2, add_q16(s_o1, flip_q));
                const int64_t n_oge2 = verify::logadd_hi_q16(add_q16(s_oge2, keep_q), add_q16(s_ege2, flip_q));
                const int64_t n_o1 = verify::logadd_hi_q16(add_q16(s_o1, keep_q), add_q16(s_e0, flip_q));
                s_e0 = add_q16(s_e0, keep_q);
                s_o1 = n_o1;
                s_ege2 = n_ege2;
                s_oge2 = n_oge2;
            }

            const int64_t pe_q16 = -pe * int64_t{256};
            const int64_t po_q16 = -po * int64_t{256};
            const int64_t g_w0 = add_q16(s_e0, pe_q16);
            const int64_t g_w1 = add_q16(s_o1, po_q16);
            const int64_t g_wge2 = verify::logadd_hi_q16(add_q16(s_ege2, pe_q16), add_q16(s_oge2, po_q16));
            const int64_t g_all = verify::logadd_hi_q16(verify::logadd_hi_q16(g_w0, g_w1), g_wge2);

            int64_t next_ge2 = add_q16(dp_ge2, g_all);
            if (g_w1 != BOBCAT_LOG_ZERO) {
                next_ge2 = verify::logadd_hi_q16(next_ge2, add_q16(dp1, g_w1));
            }
            if (g_wge2 != BOBCAT_LOG_ZERO) {
                next_ge2 = verify::logadd_hi_q16(next_ge2, add_q16(dp1, g_wge2));
                next_ge2 = verify::logadd_hi_q16(next_ge2, add_q16(dp0, g_wge2));
            }
            int64_t next_dp1 = add_q16(dp1, g_w0);
            if (g_w1 != BOBCAT_LOG_ZERO) {
                next_dp1 = verify::logadd_hi_q16(next_dp1, add_q16(dp0, g_w1));
            }
            dp0 = add_q16(dp0, g_w0);
            dp1 = next_dp1;
            dp_ge2 = next_ge2;
        }

        for (uint32_t idx = 0u; idx < k_info; ++idx) {
            const uint32_t col = info_cols[idx];
            if ((col_flags[col] & 2u) != 0u) {
                continue;
            }
            const uint32_t c_bit = get_bit_le64(cstar_parent_words, col);
            const uint32_t y_bit = get_bit_le64(eff_hard_words, col);
            const int64_t neg_mag_q16 = -static_cast<int64_t>(eff_abs_q8[col]) * int64_t{256};
            const int64_t cost_match = (c_bit != y_bit) ? neg_mag_q16 : int64_t{0};
            const int64_t cost_flip  = (c_bit == y_bit) ? neg_mag_q16 : int64_t{0};
            const int64_t both_q16   = verify::logadd_hi_q16(int64_t{0}, neg_mag_q16);

            const int64_t next_ge2 = verify::logadd_hi_q16(add_q16(dp_ge2, both_q16), add_q16(dp1, cost_flip));
            const int64_t next_dp1 = verify::logadd_hi_q16(add_q16(dp1, cost_match), add_q16(dp0, cost_flip));
            dp0 = add_q16(dp0, cost_match);
            dp1 = next_dp1;
            dp_ge2 = next_ge2;
        }

        const int64_t tail_rel = (min_flips >= 2u)
            ? dp_ge2
            : verify::logadd_hi_q16(dp1, dp_ge2);
        if (tail_rel == BOBCAT_LOG_ZERO) {
            return BOBCAT_LOG_ZERO;
        }
        sum_rel_q16 += tail_rel;
    }

    return base_hi_q16 + ceil_div_pos_s64(sum_rel_q16, m_mult);
}

static int64_t compute_disjoint_check_rival_bound_q16(
    const ParentGraphInfo &parent,
    uint32_t s_sent,
    const uint16_t *info_cols,
    uint32_t k_info,
    const uint64_t *cstar_parent_words,
    const uint64_t *eff_hard_words,
    const uint16_t *eff_abs_q8,
    int64_t base_hi_q16,
    uint32_t min_flips,
    uint8_t *col_flags,
    uint16_t *rem_par_abs) noexcept {
    uint8_t row_used[4096];
    if (parent.m > 4096u) {
        return BOBCAT_LOG_ZERO;
    }
    static constexpr uint32_t kColors[3] = { 1u, 4u, 8u };
    int64_t best = compute_holder_check_rival_bound_impl_q16(
        parent, s_sent, info_cols, k_info, cstar_parent_words,
        eff_hard_words, eff_abs_q8, base_hi_q16, min_flips, 1u, false, true, col_flags, rem_par_abs, row_used);
    for (uint32_t ci = 0u; ci < 3u; ++ci) {
        const uint32_t mc = kColors[ci];
        const int64_t lane_word_1 = compute_holder_check_rival_bound_impl_q16(
            parent, s_sent, info_cols, k_info, cstar_parent_words,
            eff_hard_words, eff_abs_q8, base_hi_q16, min_flips, mc, false, mc > 1u, col_flags, rem_par_abs, row_used);
        if (lane_word_1 < best) best = lane_word_1;
        const int64_t lane_word_2 = compute_holder_check_rival_bound_impl_q16(
            parent, s_sent, info_cols, k_info, cstar_parent_words,
            eff_hard_words, eff_abs_q8, base_hi_q16, min_flips, mc, true, mc > 1u, col_flags, rem_par_abs, row_used);
        if (lane_word_2 < best) best = lane_word_2;
    }
    return best;
}


BOBCAT_NOINLINE static uint32_t build_eliminated_check_rows_256(
    const ParentGraphInfo &parent,
    uint32_t s_sent,
    const uint8_t *col_flags,
    const uint32_t *eff_abs_q8,
    uint32_t min_par_q8,
    uint32_t max_elim_pop,
    uint64_t *out_rows_4w,
    const LdpcProfileSpec *spec = nullptr) noexcept {
    if (parent.n > 256u || parent.m > 192u) {
        return 0u;
    }
    uint64_t rows[192 * 4];
    uint8_t dead[192] = { 0u };
    for (uint32_t r = 0u; r < parent.m; ++r) {
        rows[4u * r + 0u] = 0ULL;
        rows[4u * r + 1u] = 0ULL;
        rows[4u * r + 2u] = 0ULL;
        rows[4u * r + 3u] = 0ULL;
        const uint32_t e0 = parent.row_offsets[r];
        const uint32_t e1 = parent.row_offsets[r + 1u];
        for (uint32_t e = e0; e < e1; ++e) {
            const uint32_t col = parent.check_cols[e];
            if (col >= s_sent && col < parent.k) {
                continue; // shortened zero-pinned systematic bit: d_col == 0 always
            }
            rows[4u * r + (col >> 6u)] |= (uint64_t{1} << (col & 63u));
        }
    }
    const uint32_t total_m = append_linear_crc_check_rows_256(spec, parent.n, parent.m, 192u, rows);

    // Eliminate weak/zero non-pivot parity columns using sparsest available row
    for (uint32_t col = 0u; col < parent.n; ++col) {
        if (col >= s_sent && col < parent.k) continue;
        if ((col_flags[col] & 1u) != 0u) continue; // keep all basis pivots
        if (eff_abs_q8[col] >= min_par_q8) continue;

        const uint32_t w = col >> 6u;
        const uint64_t mask = (uint64_t{1} << (col & 63u));
        uint32_t best_r = total_m;
        uint32_t best_pop = 0xFFFFFFFFu;
        for (uint32_t r = 0u; r < total_m; ++r) {
            if (dead[r] != 0u || (rows[4u * r + w] & mask) == 0ULL) continue;
            const uint32_t pop = static_cast<uint32_t>(
                popcount64(rows[4u * r + 0u]) +
                popcount64(rows[4u * r + 1u]) +
                popcount64(rows[4u * r + 2u]) +
                popcount64(rows[4u * r + 3u]));
            if (pop < best_pop) {
                best_pop = pop;
                best_r = r;
            }
        }
        if (best_r == total_m || best_pop > max_elim_pop) continue;
        dead[best_r] = 1u;
        const uint64_t p0 = rows[4u * best_r + 0u];
        const uint64_t p1 = rows[4u * best_r + 1u];
        const uint64_t p2 = rows[4u * best_r + 2u];
        const uint64_t p3 = rows[4u * best_r + 3u];
        for (uint32_t r = 0u; r < total_m; ++r) {
            if (dead[r] != 0u || (rows[4u * r + w] & mask) == 0ULL) continue;
            rows[4u * r + 0u] ^= p0;
            rows[4u * r + 1u] ^= p1;
            rows[4u * r + 2u] ^= p2;
            rows[4u * r + 3u] ^= p3;
        }
    }

    uint64_t piv_mask[4] = { 0ULL, 0ULL, 0ULL, 0ULL };
    for (uint32_t col = 0u; col < parent.n; ++col) {
        if ((col_flags[col] & 1u) != 0u) {
            piv_mask[col >> 6u] |= (uint64_t{1} << (col & 63u));
        }
    }

    uint32_t out_m = 0u;
    uint16_t keys[192];
    for (uint32_t r = 0u; r < total_m; ++r) {
        if (dead[r] != 0u) continue;
        const uint64_t r0 = rows[4u * r + 0u];
        const uint64_t r1 = rows[4u * r + 1u];
        const uint64_t r2 = rows[4u * r + 2u];
        const uint64_t r3 = rows[4u * r + 3u];
        const uint32_t ni = static_cast<uint32_t>(
            popcount64(r0 & piv_mask[0]) +
            popcount64(r1 & piv_mask[1]) +
            popcount64(r2 & piv_mask[2]) +
            popcount64(r3 & piv_mask[3]));
        const uint32_t np = static_cast<uint32_t>(
            popcount64(r0 & ~piv_mask[0]) +
            popcount64(r1 & ~piv_mask[1]) +
            popcount64(r2 & ~piv_mask[2]) +
            popcount64(r3 & ~piv_mask[3]));
        if (ni == 0u || ni > 64u || np == 0u || np > 64u) continue;

        // Check min parity weight > 0 before emitting
        uint16_t min_p = 0xFFFFu;
        for (uint32_t w = 0u; w < 4u; ++w) {
            uint64_t pm = rows[4u * r + w] & ~piv_mask[w];
            while (pm != 0ULL) {
                const uint32_t b = ctz64_gpr(pm);
                pm &= (pm - 1ULL);
                const uint16_t aw = eff_abs_q8[(w << 6u) + b];
                if (aw < min_p) min_p = aw;
            }
        }
        if (min_p == 0u) continue;

        // Sort key: prefer small ni and large min_p -> key = (ni << 8) - min(255, min_p >> 2)
        const uint16_t bonus = (min_p >> 2u) > 255u ? 255u : static_cast<uint16_t>(min_p >> 2u);
        const uint16_t k_cur = static_cast<uint16_t>((ni << 8u) + (255u - bonus));

        uint32_t pos = out_m++;
        while (pos > 0u && keys[pos - 1u] > k_cur) {
            keys[pos] = keys[pos - 1u];
            out_rows_4w[4u * pos + 0u] = out_rows_4w[4u * (pos - 1u) + 0u];
            out_rows_4w[4u * pos + 1u] = out_rows_4w[4u * (pos - 1u) + 1u];
            out_rows_4w[4u * pos + 2u] = out_rows_4w[4u * (pos - 1u) + 2u];
            out_rows_4w[4u * pos + 3u] = out_rows_4w[4u * (pos - 1u) + 3u];
            --pos;
        }
        keys[pos] = k_cur;
        out_rows_4w[4u * pos + 0u] = r0;
        out_rows_4w[4u * pos + 1u] = r1;
        out_rows_4w[4u * pos + 2u] = r2;
        out_rows_4w[4u * pos + 3u] = r3;
    }
    return out_m;
}

static int64_t compute_holder_check_osd3_unvisited_impl_q16(
    const ParentGraphInfo &parent,
    uint32_t s_sent,
    const uint16_t *piv_cols,
    uint32_t k_eff,
    const uint64_t *cstar_parent_words,
    const uint64_t *eff_hard_words,
    const uint16_t *eff_abs_q8,
    int64_t base_hi_q16,
    uint32_t num_colors,
    bool reverse_rows,
    uint32_t share_mode,
    uint8_t *col_flags,
    uint16_t *rem_par_abs,
    uint8_t *row_used,
    uint32_t m3_cap = 32u) noexcept {
    auto add_q16 = [](int64_t base, int64_t delta) noexcept -> int64_t {
        return (base == BOBCAT_LOG_ZERO || delta == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (base + delta);
    };
    static constexpr uint8_t kWtOf[6]  = { 0u, 1u, 1u, 2u, 2u, 3u };
    static constexpr uint8_t kStrOf[6] = { 0u, 0u, 1u, 0u, 1u, 0u };
    auto comb_state = [](uint32_t sa, uint32_t sb) noexcept -> uint32_t {
        if (sa >= 6u || sb >= 6u) {
            return 6u;
        }
        const uint32_t wt = static_cast<uint32_t>(kWtOf[sa]) + static_cast<uint32_t>(kWtOf[sb]);
        const uint32_t st = static_cast<uint32_t>(kStrOf[sa]) | static_cast<uint32_t>(kStrOf[sb]);
        if (wt == 0u) return 0u;
        if (wt == 1u) return st != 0u ? 2u : 1u;
        if (wt == 2u) return st != 0u ? 4u : 3u;
        if (wt == 3u) return st != 0u ? 6u : 5u;
        return 6u;
    };

    memset(col_flags, 0, parent.n);
    for (uint32_t i = 0u; i < k_eff; ++i) {
        col_flags[piv_cols[i]] = static_cast<uint8_t>(1u | ((i >= m3_cap) ? 4u : 0u));
    }
    uint8_t par_deg[512] = { 0u };
    for (uint32_t v = 0u; v < parent.n; ++v) {
        rem_par_abs[v] = ((col_flags[v] & 1u) == 0u) ? eff_abs_q8[v] : 0u;
    }
    if (share_mode == 2u && parent.n <= 512u) {
        for (uint32_t r = 0u; r < parent.m; ++r) {
            const uint32_t e0 = parent.row_offsets[r], e1 = parent.row_offsets[r + 1u];
            for (uint32_t e = e0; e < e1; ++e) {
                const uint32_t c = parent.check_cols[e];
                if (c >= s_sent && c < parent.k) continue;
                if ((col_flags[c] & 1u) == 0u && par_deg[c] < 255u) ++par_deg[c];
            }
        }
    }
    memset(row_used, 0, parent.m);

    int64_t sum_rel_q16 = 0;
    const int64_t m_mult = static_cast<int64_t>(num_colors);

    for (uint32_t color = 0u; color < num_colors; ++color) {
        for (uint32_t i = 0u; i < k_eff; ++i) {
            col_flags[piv_cols[i]] &= ~uint8_t{2u};
        }

        int64_t B[7] = {
            0, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO,
            BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO
        };

        for (uint32_t step = 0u; step < parent.m; ++step) {
            const uint32_t r = reverse_rows ? (parent.m - 1u - step) : step;
            if (row_used[r] != 0u) {
                continue;
            }
            const uint32_t e0 = parent.row_offsets[r];
            const uint32_t e1 = parent.row_offsets[r + 1u];
            uint16_t i_cols[64];
            uint16_t p_cols[64];
            uint32_t n_i = 0u;
            uint32_t n_p = 0u;
            bool ok = true;
            bool any_pos_par = false;
            for (uint32_t e = e0; e < e1; ++e) {
                const uint32_t col = parent.check_cols[e];
                if (col >= s_sent && col < parent.k) {
                    continue;
                }
                const uint8_t fl = col_flags[col];
                if ((fl & 1u) != 0u) {
                    if ((fl & 2u) != 0u || n_i >= 64u) {
                        ok = false;
                        break;
                    }
                    i_cols[n_i++] = static_cast<uint16_t>(col);
                } else {
                    if (n_p >= 64u) {
                        ok = false;
                        break;
                    }
                    if (rem_par_abs[col] > 0u) {
                        any_pos_par = true;
                    }
                    p_cols[n_p++] = static_cast<uint16_t>(col);
                }
            }
            if (!ok || n_i == 0u || n_p == 0u || !any_pos_par) {
                continue;
            }

            uint16_t min_avail = 0xFFFFu;
            uint32_t err_par_cnt = 0u;
            for (uint32_t b = 0u; b < n_p; ++b) {
                const uint32_t col = p_cols[b];
                uint16_t av = rem_par_abs[col];
                if (share_mode == 2u && par_deg[col] > 1u) {
                    av = static_cast<uint16_t>((static_cast<uint32_t>(av) + par_deg[col] - 1u) / par_deg[col]);
                }
                if (av < min_avail) min_avail = av;
                if (get_bit_le64(cstar_parent_words, col) != get_bit_le64(eff_hard_words, col)) ++err_par_cnt;
            }
            const uint16_t delta_par = (share_mode == 1u)
                ? static_cast<uint16_t>((min_avail + 1u) >> 1u)
                : min_avail;
            if (delta_par == 0u) {
                continue;
            }
            const int64_t mag_par = static_cast<int64_t>(delta_par) * m_mult;
            const int64_t pe = ((err_par_cnt & 1u) == 0u) ? int64_t{0} : mag_par;
            const int64_t po = ((err_par_cnt & 1u) == 0u) ? mag_par : int64_t{0};

            row_used[r] = 1u;
            for (uint32_t a = 0u; a < n_i; ++a) {
                col_flags[i_cols[a]] |= 2u;
            }
            for (uint32_t b = 0u; b < n_p; ++b) {
                const uint32_t col = p_cols[b];
                rem_par_abs[col] = static_cast<uint16_t>(rem_par_abs[col] - delta_par);
                if (par_deg[col] > 1u) --par_deg[col];
            }

            int64_t v0 = 0;
            int64_t v1w = BOBCAT_LOG_ZERO, v1s = BOBCAT_LOG_ZERO;
            int64_t v2w = BOBCAT_LOG_ZERO, v2s = BOBCAT_LOG_ZERO;
            int64_t v3w = BOBCAT_LOG_ZERO;
            int64_t ue = BOBCAT_LOG_ZERO, uo = BOBCAT_LOG_ZERO;

            for (uint32_t a = 0u; a < n_i; ++a) {
                const uint32_t col = i_cols[a];
                const bool strong = (col_flags[col] & 4u) != 0u;
                const bool diff = (get_bit_le64(cstar_parent_words, col) != get_bit_le64(eff_hard_words, col));
                const int64_t neg_mag = -static_cast<int64_t>(eff_abs_q8[col]) * int64_t{256};
                const int64_t s = diff ? neg_mag : int64_t{0};
                const int64_t f = diff ? int64_t{0} : neg_mag;

                int64_t nue = verify::logadd_hi_q16(add_q16(ue, s), add_q16(uo, f));
                nue = verify::logadd_hi_q16(nue, add_q16(v3w, f));

                int64_t nuo = verify::logadd_hi_q16(add_q16(uo, s), add_q16(ue, f));
                nuo = verify::logadd_hi_q16(nuo, add_q16(v2s, f));
                if (strong) {
                    nuo = verify::logadd_hi_q16(nuo, add_q16(v2w, f));
                }

                const int64_t nv3w = strong ? add_q16(v3w, s) : verify::logadd_hi_q16(add_q16(v3w, s), add_q16(v2w, f));
                int64_t nv2s = add_q16(v2s, s);
                if (strong) {
                    nv2s = verify::logadd_hi_q16(nv2s, verify::logadd_hi_q16(add_q16(v1w, f), add_q16(v1s, f)));
                } else {
                    nv2s = verify::logadd_hi_q16(nv2s, add_q16(v1s, f));
                }
                const int64_t nv2w = strong ? add_q16(v2w, s) : verify::logadd_hi_q16(add_q16(v2w, s), add_q16(v1w, f));
                const int64_t nv1s = strong ? verify::logadd_hi_q16(add_q16(v1s, s), add_q16(v0, f)) : add_q16(v1s, s);
                const int64_t nv1w = strong ? add_q16(v1w, s) : verify::logadd_hi_q16(add_q16(v1w, s), add_q16(v0, f));
                v0 = add_q16(v0, s);
                v1w = nv1w; v1s = nv1s;
                v2w = nv2w; v2s = nv2s;
                v3w = nv3w;
                ue = nue; uo = nuo;
            }

            const int64_t pe_q = -pe * int64_t{256};
            const int64_t po_q = -po * int64_t{256};
            const int64_t G[7] = {
                add_q16(v0, pe_q),
                add_q16(v1w, po_q),
                add_q16(v1s, po_q),
                add_q16(v2w, pe_q),
                add_q16(v2s, pe_q),
                add_q16(v3w, po_q),
                verify::logadd_hi_q16(add_q16(ue, pe_q), add_q16(uo, po_q))
            };

            int64_t nxt[7] = {
                BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO,
                BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO
            };
            for (uint32_t sa = 0u; sa < 7u; ++sa) {
                if (B[sa] == BOBCAT_LOG_ZERO) continue;
                for (uint32_t sb = 0u; sb < 7u; ++sb) {
                    if (G[sb] == BOBCAT_LOG_ZERO) continue;
                    const uint32_t dst = comb_state(sa, sb);
                    nxt[dst] = verify::logadd_hi_q16(nxt[dst], B[sa] + G[sb]);
                }
            }
            for (uint32_t q = 0u; q < 7u; ++q) B[q] = nxt[q];
        }

        for (uint32_t i = 0u; i < k_eff; ++i) {
            const uint32_t col = piv_cols[i];
            if ((col_flags[col] & 2u) != 0u) {
                continue;
            }
            const bool strong = (i >= m3_cap);
            const bool diff = (get_bit_le64(cstar_parent_words, col) != get_bit_le64(eff_hard_words, col));
            const int64_t neg_mag = -static_cast<int64_t>(eff_abs_q8[col]) * int64_t{256};
            const int64_t s = diff ? neg_mag : int64_t{0};
            const int64_t f = diff ? int64_t{0} : neg_mag;

            int64_t nxt[7] = {
                BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO,
                BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO
            };
            const uint32_t flip_st = strong ? 2u : 1u;
            for (uint32_t sa = 0u; sa < 7u; ++sa) {
                if (B[sa] == BOBCAT_LOG_ZERO) continue;
                nxt[sa] = verify::logadd_hi_q16(nxt[sa], B[sa] + s);
                const uint32_t dst = comb_state(sa, flip_st);
                nxt[dst] = verify::logadd_hi_q16(nxt[dst], B[sa] + f);
            }
            for (uint32_t q = 0u; q < 7u; ++q) B[q] = nxt[q];
        }

        if (B[6] == BOBCAT_LOG_ZERO) {
            return BOBCAT_LOG_ZERO;
        }
        sum_rel_q16 += B[6];
    }

    return base_hi_q16 + ceil_div_pos_s64(sum_rel_q16, m_mult);
}

static int64_t compute_disjoint_check_osd3_unvisited_q16(
    const ParentGraphInfo &parent,
    uint32_t s_sent,
    const uint16_t *piv_cols,
    uint32_t k_eff,
    const uint64_t *cstar_parent_words,
    const uint64_t *eff_hard_words,
    const uint16_t *eff_abs_q8,
    int64_t base_hi_q16,
    uint8_t *col_flags,
    uint16_t *rem_par_abs,
    uint32_t m3_cap = 32u) noexcept {
    uint8_t row_used[512];
    if (parent.m > 512u) {
        return BOBCAT_LOG_ZERO;
    }
    static constexpr uint32_t kColors[4] = { 1u, 2u, 3u, 4u };
    int64_t best = compute_holder_check_osd3_unvisited_impl_q16(
        parent, s_sent, piv_cols, k_eff, cstar_parent_words,
        eff_hard_words, eff_abs_q8, base_hi_q16, 1u, false, 1u, col_flags, rem_par_abs, row_used, m3_cap);
    for (uint32_t ci = 0u; ci < 4u; ++ci) {
        const uint32_t mc = kColors[ci];
        const int64_t lane_word_1 = compute_holder_check_osd3_unvisited_impl_q16(
            parent, s_sent, piv_cols, k_eff, cstar_parent_words,
            eff_hard_words, eff_abs_q8, base_hi_q16, mc, false, 2u, col_flags, rem_par_abs, row_used, m3_cap);
        if (lane_word_1 < best) best = lane_word_1;
        const int64_t lane_word_2 = compute_holder_check_osd3_unvisited_impl_q16(
            parent, s_sent, piv_cols, k_eff, cstar_parent_words,
            eff_hard_words, eff_abs_q8, base_hi_q16, mc, true, 2u, col_flags, rem_par_abs, row_used, m3_cap);
        if (lane_word_2 < best) best = lane_word_2;
    }
    return best;
}


// 9-state parity-coupled DP for full W <= 3 visited + weakest m4_cap pivots W == 4 visited:
// Unvisited set U = {W == 4 with >= 1 pivot >= m4_cap} U {W >= 5}.
BOBCAT_NOINLINE static int64_t compute_holder_check_osd4_unvisited_impl_q16(
    const ParentGraphInfo &parent,
    uint32_t s_sent,
    const uint16_t *piv_cols,
    uint32_t k_eff,
    const uint64_t *cstar_parent_words,
    const uint64_t *eff_hard_words,
    const uint32_t *eff_abs_q8,
    int64_t base_hi_q16,
    uint32_t num_colors,
    bool reverse_rows,
    uint32_t share_mode,
    uint8_t *col_flags,
    uint32_t *rem_par_abs,
    uint8_t *row_used,
    uint32_t m4_cap,
    const uint64_t *custom_rows_4w = nullptr,
    uint32_t custom_m = 0u,
    const uint32_t *init_rem_par_abs = nullptr,
    uint32_t m5_cap = 0u) noexcept {
    auto add_q16 = [](int64_t base, int64_t delta) noexcept -> int64_t {
        return (base == BOBCAT_LOG_ZERO || delta == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (base + delta);
    };
    const bool use_w5 = (m5_cap > 0u && m4_cap >= k_eff);
    const uint32_t n_st = use_w5 ? 11u : 9u;
    const uint32_t unvis_st = n_st - 1u;
    static constexpr uint8_t kWt5[10]  = { 0u, 1u, 1u, 2u, 2u, 3u, 3u, 4u, 4u, 5u };
    static constexpr uint8_t kStr5[10] = { 0u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 0u };
    auto comb_state4 = [use_w5, unvis_st](uint32_t sa, uint32_t sb) noexcept -> uint32_t {
        if (sa >= unvis_st || sb >= unvis_st) return unvis_st;
        const uint32_t wt = static_cast<uint32_t>(kWt5[sa]) + static_cast<uint32_t>(kWt5[sb]);
        const uint32_t st = static_cast<uint32_t>(kStr5[sa]) | static_cast<uint32_t>(kStr5[sb]);
        if (wt == 0u) return 0u;
        if (wt == 1u) return st != 0u ? 2u : 1u;
        if (wt == 2u) return st != 0u ? 4u : 3u;
        if (wt == 3u) return st != 0u ? 6u : 5u;
        if (!use_w5) {
            if (wt == 4u) return st != 0u ? 8u : 7u;
            return 8u;
        }
        if (wt == 4u) return st != 0u ? 8u : 7u;
        if (wt == 5u) return st != 0u ? 10u : 9u;
        return 10u;
    };

    memset(col_flags, 0, parent.n);
    const uint32_t str_cap = use_w5 ? m5_cap : m4_cap;
    for (uint32_t i = 0u; i < k_eff; ++i) {
        col_flags[piv_cols[i]] = static_cast<uint8_t>(1u | ((i >= str_cap) ? 4u : 0u));
    }
    uint8_t par_deg[512] = { 0u };
    for (uint32_t v = 0u; v < parent.n; ++v) {
        rem_par_abs[v] = ((col_flags[v] & 1u) == 0u)
            ? ((init_rem_par_abs != nullptr) ? init_rem_par_abs[v] : eff_abs_q8[v])
            : 0u;
    }
    if (share_mode == 2u && parent.n <= 512u) {
        const uint32_t dm = (custom_rows_4w != nullptr) ? custom_m : parent.m;
        for (uint32_t r = 0u; r < dm; ++r) {
            if (custom_rows_4w != nullptr) {
                for (uint32_t w = 0u; w < 4u; ++w) {
                    uint64_t mask = custom_rows_4w[4u * r + w];
                    while (mask != 0ULL) {
                        const uint32_t b = ctz64_gpr(mask);
                        mask &= (mask - 1ULL);
                        const uint32_t c = (w << 6u) + b;
                        if (c < parent.n && (col_flags[c] & 1u) == 0u && par_deg[c] < 255u) ++par_deg[c];
                    }
                }
            } else {
                const uint32_t e0 = parent.row_offsets[r], e1 = parent.row_offsets[r + 1u];
                for (uint32_t e = e0; e < e1; ++e) {
                    const uint32_t c = parent.check_cols[e];
                    if (c >= s_sent && c < parent.k) continue;
                    if ((col_flags[c] & 1u) == 0u && par_deg[c] < 255u) ++par_deg[c];
                }
            }
        }
    }
    memset(row_used, 0, 512u);

    int64_t sum_rel_q16 = 0;
    const int64_t m_mult = static_cast<int64_t>(num_colors);

    for (uint32_t color = 0u; color < num_colors; ++color) {
        for (uint32_t i = 0u; i < k_eff; ++i) {
            col_flags[piv_cols[i]] &= ~uint8_t{2u};
        }

        int64_t B[11] = {
            0, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO,
            BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO,
            BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO
        };

        const uint32_t eff_m = (custom_rows_4w != nullptr) ? custom_m : parent.m;
        uint16_t row_ord[512];
        int32_t  row_key[512];
        for (uint32_t r0 = 0u; r0 < eff_m; ++r0) {
            const uint32_t r_idx = reverse_rows ? (eff_m - 1u - r0) : r0;
            row_ord[r0] = static_cast<uint16_t>(r_idx);
            if (row_used[r_idx] != 0u) { row_key[r_idx] = -1; continue; }
            uint32_t min_av = 0xFFFFFFFFu;
            uint32_t ni_c = 0u, np_c = 0u;
            if (custom_rows_4w != nullptr) {
                for (uint32_t w = 0u; w < 4u; ++w) {
                    uint64_t mask = custom_rows_4w[4u * r_idx + w];
                    while (mask != 0ULL) {
                        const uint32_t b = ctz64_gpr(mask);
                        mask &= (mask - 1ULL);
                        const uint32_t col = (w << 6u) + b;
                        if ((col_flags[col] & 1u) != 0u) ++ni_c;
                        else {
                            ++np_c;
                            uint32_t av = rem_par_abs[col];
                            if (share_mode == 2u && par_deg[col] > 1u) {
                                av = (av + par_deg[col] - 1u) / par_deg[col];
                            }
                            if (av < min_av) min_av = av;
                        }
                    }
                }
            } else {
                for (uint32_t e = parent.row_offsets[r_idx]; e < parent.row_offsets[r_idx + 1u]; ++e) {
                    const uint32_t col = parent.check_cols[e];
                    if (col >= s_sent && col < parent.k) continue;
                    if ((col_flags[col] & 1u) != 0u) ++ni_c;
                    else {
                        ++np_c;
                        uint32_t av = rem_par_abs[col];
                        if (share_mode == 2u && par_deg[col] > 1u) {
                            av = (av + par_deg[col] - 1u) / par_deg[col];
                        }
                        if (av < min_av) min_av = av;
                    }
                }
            }
            row_key[r_idx] = (ni_c > 0u && np_c > 0u && min_av > 0u && min_av != 0xFFFFFFFFu)
                ? static_cast<int32_t>((static_cast<uint64_t>(min_av) * 16ULL) / (ni_c + 2u))
                : 0;
        }
        for (uint32_t i = 1u; i < eff_m; ++i) {
            const uint16_t rv = row_ord[i];
            const int32_t kv = row_key[rv];
            uint32_t pos = i;
            while (pos > 0u && row_key[row_ord[pos - 1u]] < kv) {
                row_ord[pos] = row_ord[pos - 1u];
                --pos;
            }
            row_ord[pos] = rv;
        }
        auto extract_valid_row = [&](uint32_t r_id, uint16_t *ic, uint32_t *nic, uint16_t *pc, uint32_t *npc,
                                     uint32_t *out_delta, uint32_t *out_epar) noexcept -> bool {
            if (row_used[r_id] != 0u) return false;
            uint32_t ni = 0u, np = 0u;
            bool ok = true, any_pos = false;
            if (custom_rows_4w != nullptr) {
                for (uint32_t w = 0u; w < 4u && ok; ++w) {
                    uint64_t mask = custom_rows_4w[4u * r_id + w];
                    while (mask != 0ULL) {
                        const uint32_t b = ctz64_gpr(mask);
                        mask &= (mask - 1ULL);
                        const uint32_t col = (w << 6u) + b;
                        const uint8_t fl = col_flags[col];
                        if ((fl & 1u) != 0u) {
                            if ((fl & 2u) != 0u || ni >= 64u) { ok = false; break; }
                            ic[ni++] = static_cast<uint16_t>(col);
                        } else {
                            if (np >= 64u) { ok = false; break; }
                            if (rem_par_abs[col] > 0u) any_pos = true;
                            pc[np++] = static_cast<uint16_t>(col);
                        }
                    }
                }
            } else {
                for (uint32_t e = parent.row_offsets[r_id]; e < parent.row_offsets[r_id + 1u]; ++e) {
                    const uint32_t col = parent.check_cols[e];
                    if (col >= s_sent && col < parent.k) continue;
                    const uint8_t fl = col_flags[col];
                    if ((fl & 1u) != 0u) {
                        if ((fl & 2u) != 0u || ni >= 64u) { ok = false; break; }
                        ic[ni++] = static_cast<uint16_t>(col);
                    } else {
                        if (np >= 64u) { ok = false; break; }
                        if (rem_par_abs[col] > 0u) any_pos = true;
                        pc[np++] = static_cast<uint16_t>(col);
                    }
                }
            }
            if (!ok || ni == 0u || np == 0u || !any_pos) return false;
            uint32_t min_avail = 0xFFFFFFFFu;
            uint32_t epar = 0u;
            for (uint32_t b = 0u; b < np; ++b) {
                const uint32_t col = pc[b];
                uint32_t av = rem_par_abs[col];
                if (share_mode == 2u && par_deg[col] > 1u) {
                    av = (av + par_deg[col] - 1u) / par_deg[col];
                }
                if (av < min_avail) min_avail = av;
                if (get_bit_le64(cstar_parent_words, col) != get_bit_le64(eff_hard_words, col)) ++epar;
            }
            const uint32_t dpar = (share_mode == 1u) ? ((min_avail + 1u) >> 1u) : min_avail;
            if (dpar == 0u) return false;
            *nic = ni; *npc = np; *out_delta = dpar; *out_epar = (epar & 1u);
            return true;
        };

        // Pack K <= 4 overlapping check rows per 16-state coupled-syndrome super-coordinate!
        const uint32_t max_cluster_k = (!use_w5 || reverse_rows) ? 1u : 2u;
        for (uint32_t step = 0u; step < eff_m; ++step) {
            const uint32_t r0 = row_ord[step];
            uint16_t ic_tmp[64], pc_tmp[64];
            uint32_t ni_tmp = 0u, np_tmp = 0u, dpar_0 = 0u, epar_0 = 0u;
            if (!extract_valid_row(r0, ic_tmp, &ni_tmp, pc_tmp, &np_tmp, &dpar_0, &epar_0)) {
                continue;
            }
            if (ni_tmp > 32u && max_cluster_k > 1u) {
                // High-degree H_sys row: run as K=1
            }
            uint16_t cl_pivs[64];
            uint8_t  cl_rmask[64];
            uint32_t cl_npiv = 0u;
            uint32_t cl_dpar[4] = { dpar_0, 0u, 0u, 0u };
            uint32_t cl_epar[4] = { epar_0, 0u, 0u, 0u };
            uint32_t cl_k = 1u;

            row_used[r0] = 1u;
            for (uint32_t b = 0u; b < np_tmp; ++b) {
                const uint32_t col = pc_tmp[b];
                rem_par_abs[col] = (rem_par_abs[col] > dpar_0) ? (rem_par_abs[col] - dpar_0) : 0u;
                if (par_deg[col] > 1u) --par_deg[col];
            }
            for (uint32_t a = 0u; a < ni_tmp; ++a) {
                cl_pivs[cl_npiv] = ic_tmp[a];
                cl_rmask[cl_npiv] = 1u;
                ++cl_npiv;
            }

            const uint32_t target_k = (ni_tmp <= 16u) ? max_cluster_k : 1u;
            while (cl_k < target_k) {
                uint32_t best_rn = eff_m;
                int32_t  best_sc = 0;
                uint16_t best_ic[64], best_pc[64];
                uint32_t best_ni = 0u, best_np = 0u, best_dp = 0u, best_ep = 0u;
                for (uint32_t s2 = step + 1u; s2 < eff_m; ++s2) {
                    const uint32_t cand_r = row_ord[s2];
                    uint16_t cic[64], cpc[64];
                    uint32_t cni = 0u, cnp = 0u, cdp = 0u, cep = 0u;
                    if (!extract_valid_row(cand_r, cic, &cni, cpc, &cnp, &cdp, &cep)) continue;
                    if (cni > 16u) continue;
                    uint32_t shared = 0u;
                    for (uint32_t a = 0u; a < cni; ++a) {
                        for (uint32_t u = 0u; u < cl_npiv; ++u) {
                            if (cic[a] == cl_pivs[u]) { ++shared; break; }
                        }
                    }
                    if (shared == 0u) continue; // Only couple overlapping rows; disjoint rows start their own cluster!
                    if (cl_npiv + (cni - shared) > 28u) continue;
                    const int32_t sc = static_cast<int32_t>((static_cast<uint64_t>(cdp) * (16ULL + 8ULL * shared)) / (cni - shared + 2u));
                    if (sc > best_sc) {
                        best_sc = sc; best_rn = cand_r;
                        best_ni = cni; best_np = cnp; best_dp = cdp; best_ep = cep;
                        for (uint32_t a = 0u; a < cni; ++a) best_ic[a] = cic[a];
                        for (uint32_t b = 0u; b < cnp; ++b) best_pc[b] = cpc[b];
                    }
                }
                if (best_rn == eff_m) break;
                row_used[best_rn] = 1u;
                for (uint32_t b = 0u; b < best_np; ++b) {
                    const uint32_t col = best_pc[b];
                    rem_par_abs[col] = (rem_par_abs[col] > best_dp) ? (rem_par_abs[col] - best_dp) : 0u;
                    if (par_deg[col] > 1u) --par_deg[col];
                }
                const uint8_t bit_k = static_cast<uint8_t>(1u << cl_k);
                for (uint32_t a = 0u; a < best_ni; ++a) {
                    bool found = false;
                    for (uint32_t u = 0u; u < cl_npiv; ++u) {
                        if (cl_pivs[u] == best_ic[a]) {
                            cl_rmask[u] |= bit_k;
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        cl_pivs[cl_npiv] = best_ic[a];
                        cl_rmask[cl_npiv] = bit_k;
                        ++cl_npiv;
                    }
                }
                cl_dpar[cl_k] = best_dp;
                cl_epar[cl_k] = best_ep;
                ++cl_k;
            }

            // Mark all pivots in this coupled cluster as used in this color
            for (uint32_t u = 0u; u < cl_npiv; ++u) {
                col_flags[cl_pivs[u]] |= 2u;
            }

            const uint32_t n_syn = (1u << cl_k);
            int64_t L[11][16];
            int64_t NL[11][16];
            for (uint32_t q = 0u; q < n_st; ++q) {
                for (uint32_t sy = 0u; sy < n_syn; ++sy) L[q][sy] = BOBCAT_LOG_ZERO;
            }
            L[0][0] = 0;

            for (uint32_t u = 0u; u < cl_npiv; ++u) {
                const uint32_t col = cl_pivs[u];
                const uint32_t rmask = cl_rmask[u];
                const bool strong = ((col_flags[col] & 4u) != 0u);
                const bool diff = (get_bit_le64(cstar_parent_words, col) != get_bit_le64(eff_hard_words, col));
                const int64_t neg_mag = -static_cast<int64_t>(eff_abs_q8[col]) * int64_t{256};
                const int64_t s = diff ? neg_mag : int64_t{0};
                const int64_t f = diff ? int64_t{0} : neg_mag;
                const uint32_t flip_st = strong ? 2u : 1u;

                for (uint32_t q = 0u; q < n_st; ++q) {
                    for (uint32_t sy = 0u; sy < n_syn; ++sy) NL[q][sy] = BOBCAT_LOG_ZERO;
                }
                for (uint32_t q = 0u; q < n_st; ++q) {
                    const uint32_t dq = comb_state4(q, flip_st);
                    for (uint32_t sy = 0u; sy < n_syn; ++sy) {
                        const int64_t cur = L[q][sy];
                        if (cur == BOBCAT_LOG_ZERO) continue;
                        NL[q][sy] = verify::logadd_hi_q16(NL[q][sy], cur + s);
                        NL[dq][sy ^ rmask] = verify::logadd_hi_q16(NL[dq][sy ^ rmask], cur + f);
                    }
                }
                for (uint32_t q = 0u; q < n_st; ++q) {
                    for (uint32_t sy = 0u; sy < n_syn; ++sy) L[q][sy] = NL[q][sy];
                }
            }

            int64_t pcost_q16[16];
            for (uint32_t sy = 0u; sy < n_syn; ++sy) {
                int64_t pc_sum = 0;
                for (uint32_t t = 0u; t < cl_k; ++t) {
                    if (((sy >> t) & 1u) != cl_epar[t]) {
                        pc_sum += static_cast<int64_t>(cl_dpar[t]) * m_mult * int64_t{256};
                    }
                }
                pcost_q16[sy] = -pc_sum;
            }

            int64_t G[11];
            for (uint32_t q = 0u; q < n_st; ++q) {
                int64_t gq = BOBCAT_LOG_ZERO;
                for (uint32_t sy = 0u; sy < n_syn; ++sy) {
                    gq = verify::logadd_hi_q16(gq, add_q16(L[q][sy], pcost_q16[sy]));
                }
                G[q] = gq;
            }

            int64_t nxt[11];
            for (uint32_t q = 0u; q < n_st; ++q) nxt[q] = BOBCAT_LOG_ZERO;
            for (uint32_t sa = 0u; sa < n_st; ++sa) {
                if (B[sa] == BOBCAT_LOG_ZERO) continue;
                for (uint32_t sb = 0u; sb < n_st; ++sb) {
                    if (G[sb] == BOBCAT_LOG_ZERO) continue;
                    const uint32_t dst = comb_state4(sa, sb);
                    nxt[dst] = verify::logadd_hi_q16(nxt[dst], B[sa] + G[sb]);
                }
            }
            for (uint32_t q = 0u; q < n_st; ++q) B[q] = nxt[q];
        }

        for (uint32_t i = 0u; i < k_eff; ++i) {
            const uint32_t col = piv_cols[i];
            if ((col_flags[col] & 2u) != 0u) continue;
            const bool strong = (i >= str_cap);
            const bool diff = (get_bit_le64(cstar_parent_words, col) != get_bit_le64(eff_hard_words, col));
            const int64_t neg_mag = -static_cast<int64_t>(eff_abs_q8[col]) * int64_t{256};
            const int64_t s = diff ? neg_mag : int64_t{0};
            const int64_t f = diff ? int64_t{0} : neg_mag;

            int64_t nxt[11];
            for (uint32_t q = 0u; q < n_st; ++q) nxt[q] = BOBCAT_LOG_ZERO;
            const uint32_t flip_st = strong ? 2u : 1u;
            for (uint32_t sa = 0u; sa < n_st; ++sa) {
                if (B[sa] == BOBCAT_LOG_ZERO) continue;
                nxt[sa] = verify::logadd_hi_q16(nxt[sa], B[sa] + s);
                const uint32_t dst = comb_state4(sa, flip_st);
                nxt[dst] = verify::logadd_hi_q16(nxt[dst], B[sa] + f);
            }
            for (uint32_t q = 0u; q < n_st; ++q) B[q] = nxt[q];
        }

        if (B[unvis_st] == BOBCAT_LOG_ZERO) return BOBCAT_LOG_ZERO;
        sum_rel_q16 += B[unvis_st];
    }

    return base_hi_q16 + ceil_div_pos_s64(sum_rel_q16, m_mult);
}


static inline int64_t ceil_log2_u64_gpr(uint64_t n) noexcept {
    int64_t e = 0;
    while ((uint64_t{1} << static_cast<uint32_t>(e)) < n) ++e;
    return e;
}

struct LogAddHiTree {
    int64_t  stk[32];
    uint32_t mask = 0u;
    void push_skipped_upper_bound(int64_t cutoff_hi, uint64_t n_skipped) noexcept {
        if (n_skipped == 0ULL) return;
        push(cutoff_hi + ceil_log2_u64_gpr(n_skipped) * int64_t{65536});
    }
    void push(int64_t x) noexcept {
        if (x == BOBCAT_LOG_ZERO) return;
        int64_t cur = x; uint32_t lvl = 0u;
        while (lvl < 31u && ((mask >> lvl) & 1u) != 0u) {
            cur = verify::logadd_hi_q16(stk[lvl], cur);
            mask &= ~(uint32_t{1} << lvl); ++lvl;
        }
        if (lvl == 31u && ((mask >> 31u) & 1u) != 0u) stk[31] = verify::logadd_hi_q16(stk[31], cur);
        else { stk[lvl] = cur; mask |= (uint32_t{1} << lvl); }
    }
    int64_t value() const noexcept {
        int64_t acc = BOBCAT_LOG_ZERO; uint32_t m = mask;
        while (m != 0u) { const uint32_t b = ctz64_gpr(m); m &= (m - 1u); acc = verify::logadd_hi_q16(acc, stk[b]); }
        return acc;
    }
};

BOBCAT_NOINLINE static int64_t compute_coupled_hsys_osd_unvisited_q16(
    uint32_t n_parent, uint32_t k_parent, uint32_t s_sent,
    const uint16_t *piv_cols, uint32_t k_eff, const uint64_t *sys_r4_4w,
    const uint64_t *cstar_parent_words, const uint64_t *eff_hard_words,
    const uint32_t *eff_abs_q8, int64_t base_hi_q16,
    uint32_t m4_cap, uint32_t m5_cap, uint32_t m6_cap,
    uint32_t num_colors, uint32_t cluster_k, int64_t *dp_buf) noexcept {
    if (sys_r4_4w == nullptr || dp_buf == nullptr || cluster_k == 0u || cluster_k > 9u || num_colors == 0u) return int64_t{1} << 60;
    const bool use_w6_full = (m6_cap >= k_eff && m5_cap >= k_eff && m4_cap >= k_eff);
    const bool use_w6_part = (!use_w6_full && m6_cap > 0u && m5_cap >= k_eff && m4_cap >= k_eff);
    const bool use_w5_full = (!use_w6_full && !use_w6_part && m5_cap >= k_eff && m4_cap >= k_eff);
    const bool use_w5_part = (!use_w6_full && !use_w6_part && !use_w5_full && m5_cap > 0u && m4_cap >= k_eff);
    const uint32_t n_st = use_w6_full ? 8u : (use_w6_part ? 13u : (use_w5_full ? 7u : (use_w5_part ? 11u : 9u)));
    const uint32_t unvis_st = n_st - 1u;
    const uint32_t str_cap = use_w6_full ? k_eff : (use_w6_part ? m6_cap : (use_w5_full ? k_eff : (use_w5_part ? m5_cap : m4_cap)));
    static constexpr uint8_t kWt6[12]  = { 0u, 1u, 1u, 2u, 2u, 3u, 3u, 4u, 4u, 5u, 5u, 6u };
    static constexpr uint8_t kStr6[12] = { 0u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 0u };
    auto comb_st = [use_w6_full, use_w6_part, use_w5_full, use_w5_part, unvis_st](uint32_t sa, uint32_t sb) noexcept -> uint32_t {
        if (sa >= unvis_st || sb >= unvis_st) return unvis_st;
        if (use_w6_full) {
            const uint32_t w = sa + 1u;
            return (w >= 7u) ? 7u : w;
        }
        if (use_w5_full) {
            const uint32_t w = sa + 1u;
            return (w >= 6u) ? 6u : w;
        }
        const uint32_t wt = static_cast<uint32_t>(kWt6[sa]) + static_cast<uint32_t>(kStr6[sb] * 0u + kWt6[sb]);
        const uint32_t st = static_cast<uint32_t>(kStr6[sa]) | static_cast<uint32_t>(kStr6[sb]);
        if (wt == 0u) return 0u;
        if (wt <= 3u) return 2u * wt - 1u + st;
        if (!use_w5_part && !use_w6_part) return (wt == 4u) ? (st != 0u ? 8u : 7u) : 8u;
        if (wt == 4u) return st != 0u ? 8u : 7u;
        if (!use_w6_part) return (wt == 5u) ? (st != 0u ? 10u : 9u) : 10u;
        if (wt == 5u) return st != 0u ? 10u : 9u;
        if (wt == 6u) return st != 0u ? 12u : 11u;
        return 12u;
    };
    uint8_t is_piv[512] = { 0u };
    for (uint32_t i = 0u; i < k_eff; ++i) is_piv[piv_cols[i]] = 1u;
    uint16_t np_cols[256]; int32_t np_keys[256]; uint32_t n_np = 0u;
    for (uint32_t c = 0u; c < n_parent && n_np < 256u; ++c) {
        if (c >= s_sent && c < k_parent) continue;
        if (is_piv[c] != 0u || eff_abs_q8[c] == 0u) continue;
        const bool diff = (get_bit_le64(cstar_parent_words, c) != get_bit_le64(eff_hard_words, c));
        const int32_t key = static_cast<int32_t>(eff_abs_q8[c]) * (diff ? 3 : 2);
        uint32_t pos = n_np++;
        while (pos > 0u && np_keys[pos - 1u] < key) { np_cols[pos] = np_cols[pos - 1u]; np_keys[pos] = np_keys[pos - 1u]; --pos; }
        np_cols[pos] = static_cast<uint16_t>(c); np_keys[pos] = key;
    }
    if (n_np == 0u) return int64_t{1} << 60;
    const int64_t m_mult = static_cast<int64_t>(num_colors);
    int64_t sum_rel_q16 = 0;
    const uint32_t stride = uint32_t{1} << cluster_k;
    for (uint32_t color = 0u; color < num_colors; ++color) {
        uint16_t cl_np[9]; uint32_t cl_epar[9]; uint32_t cl_dpar[9]; uint32_t cl_k = 0u;
        for (uint32_t t = 0u; t < cluster_k; ++t) {
            const uint32_t idx = color + t * num_colors;
            if (idx >= n_np) break;
            const uint16_t npc = np_cols[idx];
            cl_np[cl_k] = npc;
            cl_epar[cl_k] = (get_bit_le64(cstar_parent_words, npc) != get_bit_le64(eff_hard_words, npc)) ? 1u : 0u;
            cl_dpar[cl_k] = eff_abs_q8[npc];
            ++cl_k;
        }
        const uint32_t n_syn = (uint32_t{1} << cl_k);
        for (uint32_t q = 0u; q < n_st; ++q) {
            int64_t *Lq = dp_buf + q * stride;
            for (uint32_t sy = 0u; sy < n_syn; ++sy) Lq[sy] = BOBCAT_LOG_ZERO;
        }
        dp_buf[0] = 0;
        for (uint32_t i = 0u; i < k_eff; ++i) {
            const uint32_t col = piv_cols[i];
            const bool strong = (i >= str_cap);
            const bool diff = (get_bit_le64(cstar_parent_words, col) != get_bit_le64(eff_hard_words, col));
            const int64_t neg_mag = -static_cast<int64_t>(eff_abs_q8[col]) * int64_t{256};
            const int64_t s = diff ? neg_mag : int64_t{0};
            const int64_t f = diff ? int64_t{0} : neg_mag;
            const uint32_t flip_st = strong ? 2u : 1u;
            uint32_t rmask = 0u;
            const uint64_t *rrow = sys_r4_4w + 4u * i;
            for (uint32_t t = 0u; t < cl_k; ++t) {
                const uint32_t npc = cl_np[t];
                if (((rrow[npc >> 6u] >> (npc & 63u)) & 1ULL) != 0ULL) rmask |= (uint32_t{1} << t);
            }
            int64_t *Lunv = dp_buf + unvis_st * stride;
            if (rmask == 0u) {
                for (uint32_t sy = 0u; sy < n_syn; ++sy) {
                    const int64_t cur = Lunv[sy];
                    if (cur != BOBCAT_LOG_ZERO) Lunv[sy] = verify::logadd_hi_q16(cur + s, cur + f);
                }
                for (int32_t qi = static_cast<int32_t>(unvis_st) - 1; qi >= 0; --qi) {
                    const uint32_t q = static_cast<uint32_t>(qi), dq = comb_st(q, flip_st);
                    int64_t *Lq = dp_buf + q * stride;
                    int64_t *Ldq = dp_buf + dq * stride;
                    for (uint32_t sy = 0u; sy < n_syn; ++sy) {
                        const int64_t cur = Lq[sy];
                        if (cur == BOBCAT_LOG_ZERO) continue;
                        Ldq[sy] = verify::logadd_hi_q16(Ldq[sy], cur + f);
                        Lq[sy] = cur + s;
                    }
                }
            } else {
                const uint32_t lowb = rmask & (0u - rmask);
                for (uint32_t sy = 0u; sy < n_syn; ++sy) {
                    if ((sy & lowb) != 0u) continue;
                    const uint32_t sy2 = sy ^ rmask;
                    const int64_t a = Lunv[sy], b = Lunv[sy2];
                    Lunv[sy] = verify::logadd_hi_q16(a == BOBCAT_LOG_ZERO ? BOBCAT_LOG_ZERO : (a + s), b == BOBCAT_LOG_ZERO ? BOBCAT_LOG_ZERO : (b + f));
                    Lunv[sy2] = verify::logadd_hi_q16(b == BOBCAT_LOG_ZERO ? BOBCAT_LOG_ZERO : (b + s), a == BOBCAT_LOG_ZERO ? BOBCAT_LOG_ZERO : (a + f));
                }
                for (int32_t qi = static_cast<int32_t>(unvis_st) - 1; qi >= 0; --qi) {
                    const uint32_t q = static_cast<uint32_t>(qi), dq = comb_st(q, flip_st);
                    int64_t *Lq = dp_buf + q * stride;
                    int64_t *Ldq = dp_buf + dq * stride;
                    for (uint32_t sy = 0u; sy < n_syn; ++sy) {
                        const int64_t cur = Lq[sy];
                        if (cur == BOBCAT_LOG_ZERO) continue;
                        Ldq[sy ^ rmask] = verify::logadd_hi_q16(Ldq[sy ^ rmask], cur + f);
                        Lq[sy] = cur + s;
                    }
                }
            }
        }
        int64_t col_z = BOBCAT_LOG_ZERO;
        const int64_t *Lunv = dp_buf + unvis_st * stride;
        for (uint32_t sy = 0u; sy < n_syn; ++sy) {
            const int64_t cur = Lunv[sy];
            if (cur == BOBCAT_LOG_ZERO) continue;
            int64_t pc_sum = 0;
            for (uint32_t t = 0u; t < cl_k; ++t) if (((sy >> t) & 1u) != cl_epar[t]) pc_sum += static_cast<int64_t>(cl_dpar[t]) * m_mult * int64_t{256};
            col_z = verify::logadd_hi_q16(col_z, cur - pc_sum);
        }
        if (col_z == BOBCAT_LOG_ZERO) return BOBCAT_LOG_ZERO;
        sum_rel_q16 += col_z;
    }
    return base_hi_q16 + ceil_div_pos_s64(sum_rel_q16, m_mult);
}

BOBCAT_NOINLINE static int64_t compute_disjoint_check_osd4_unvisited_q16(
    const ParentGraphInfo &parent,
    uint32_t s_sent,
    const uint16_t *piv_cols,
    uint32_t k_eff,
    const uint64_t *cstar_parent_words,
    const uint64_t *eff_hard_words,
    const uint32_t *eff_abs_q8,
    int64_t base_hi_q16,
    uint8_t *col_flags,
    uint32_t *rem_par_abs,
    uint32_t m4_cap,
    const LdpcProfileSpec *spec = nullptr,
    const uint64_t *sys_r4_4w = nullptr,
    uint32_t m5_cap = 0u,
    uint32_t m6_cap = 0u,
    int64_t *dp_buf = nullptr,
    uint32_t hsys_k = 7u) noexcept {
    uint8_t row_used[512];
    if (parent.m > 512u) return BOBCAT_LOG_ZERO;
    static constexpr uint32_t kColors[6] = { 1u, 2u, 3u, 4u, 6u, 8u };
    const uint32_t base_nc = (m5_cap > 0u) ? 6u : 4u;
    int64_t best = compute_holder_check_osd4_unvisited_impl_q16(
        parent, s_sent, piv_cols, k_eff, cstar_parent_words,
        eff_hard_words, eff_abs_q8, base_hi_q16, 1u, false, 0u, col_flags, rem_par_abs, row_used, m4_cap, nullptr, 0u, nullptr, m5_cap);
    for (uint32_t ci = 0u; ci < base_nc; ++ci) {
        const uint32_t mc = kColors[ci];
        const int64_t lane_word_1 = compute_holder_check_osd4_unvisited_impl_q16(
            parent, s_sent, piv_cols, k_eff, cstar_parent_words,
            eff_hard_words, eff_abs_q8, base_hi_q16, mc, false, (mc > 1u ? 2u : 0u), col_flags, rem_par_abs, row_used, m4_cap, nullptr, 0u, nullptr, m5_cap);
        if (lane_word_1 < best) best = lane_word_1;
        if (mc <= 4u) {
            const int64_t lane_word_2 = compute_holder_check_osd4_unvisited_impl_q16(
                parent, s_sent, piv_cols, k_eff, cstar_parent_words,
                eff_hard_words, eff_abs_q8, base_hi_q16, mc, false, 1u, col_flags, rem_par_abs, row_used, m4_cap, nullptr, 0u, nullptr, m5_cap);
            if (lane_word_2 < best) best = lane_word_2;
        }
    }
    if (parent.n <= 256u && parent.m <= 192u) {
        uint64_t elim_rows[192 * 4];
        memset(col_flags, 0, parent.n);
        for (uint32_t i = 0u; i < k_eff; ++i) col_flags[piv_cols[i]] = 1u;
        if (sys_r4_4w != nullptr && dp_buf != nullptr && (m5_cap > 0u || (spec != nullptr && (spec->graph_id == BOBCAT_LDPC_FT8 || spec->graph_id == BOBCAT_LDPC_DATAC0))) && parent.n <= 256u) {
            if (spec != nullptr && spec->graph_id == BOBCAT_LDPC_DATAC0) {
                static constexpr uint32_t kDc0Colors[3] = { 1u, 2u, 4u };
                for (uint32_t ci = 0u; ci < 3u; ++ci) {
                    const int64_t cv = compute_coupled_hsys_osd_unvisited_q16(
                        parent.n, parent.k, s_sent, piv_cols, k_eff, sys_r4_4w,
                        cstar_parent_words, eff_hard_words, eff_abs_q8, base_hi_q16,
                        m4_cap, m5_cap, m6_cap, kDc0Colors[ci], 9u, dp_buf);
                    if (cv < best) best = cv;
                }
                return best;
            }
            static constexpr uint32_t kCoupledColors[5] = { 1u, 2u, 3u, 4u, 6u };
            for (uint32_t ci = 0u; ci < 5u; ++ci) {
                const int64_t cv = compute_coupled_hsys_osd_unvisited_q16(
                    parent.n, parent.k, s_sent, piv_cols, k_eff, sys_r4_4w,
                    cstar_parent_words, eff_hard_words, eff_abs_q8, base_hi_q16,
                    m4_cap, m5_cap, m6_cap, kCoupledColors[ci], hsys_k, dp_buf);
                if (cv < best) best = cv;
            }
            if (m5_cap > 0u) return best;
        }
        static constexpr uint32_t kWideColors[9] = { 1u, 2u, 3u, 4u, 6u, 8u, 12u, 16u, 24u };
        const uint32_t ep_start = (m5_cap > 0u) ? 0u : 1u;
        for (uint32_t ep_mode = ep_start; ep_mode < 2u; ++ep_mode) {
            const uint32_t max_ep = (ep_mode == 0u) ? 14u : 64u;
            const uint32_t min_pq = (ep_mode == 0u) ? 1u : 96u;
            const uint32_t em = build_eliminated_check_rows_256(
                parent, s_sent, col_flags, eff_abs_q8, min_pq, max_ep, elim_rows, spec);
            if (em > 0u) {
                const uint32_t nc_try = (m5_cap == 0u) ? 4u : ((ep_mode == 0u) ? 6u : 9u);
                for (uint32_t ci = 0u; ci < nc_try; ++ci) {
                    const uint32_t mc = kWideColors[ci];
                    const int64_t ev1 = compute_holder_check_osd4_unvisited_impl_q16(
                        parent, s_sent, piv_cols, k_eff, cstar_parent_words,
                        eff_hard_words, eff_abs_q8, base_hi_q16, mc, false, (mc > 1u ? 2u : 0u),
                        col_flags, rem_par_abs, row_used, m4_cap, elim_rows, em, nullptr, m5_cap);
                    if (ev1 < best) best = ev1;
                }
            }
        }
        // Exact RREF H_sys = [P^T | I_{n-k}] fallback when dp_buf == nullptr:
        if (sys_r4_4w != nullptr && dp_buf == nullptr && m5_cap > 0u) {
            memset(col_flags, 0, parent.n);
            for (uint32_t i = 0u; i < k_eff; ++i) col_flags[piv_cols[i]] = 1u;
            uint32_t hm = 0u;
            for (uint32_t npc = 0u; npc < parent.n && hm < 192u; ++npc) {
                if (npc >= s_sent && npc < parent.k) continue;
                if ((col_flags[npc] & 1u) != 0u || eff_abs_q8[npc] == 0u) continue;
                uint64_t *hr = elim_rows + 4u * hm;
                hr[0] = 0ULL; hr[1] = 0ULL; hr[2] = 0ULL; hr[3] = 0ULL;
                hr[npc >> 6u] |= (uint64_t{1} << (npc & 63u));
                const uint32_t nw = npc >> 6u;
                const uint64_t nb_bit = (uint64_t{1} << (npc & 63u));
                for (uint32_t i = 0u; i < k_eff; ++i) {
                    if ((sys_r4_4w[4u * i + nw] & nb_bit) != 0ULL) {
                        const uint32_t pc = piv_cols[i];
                        hr[pc >> 6u] |= (uint64_t{1} << (pc & 63u));
                    }
                }
                ++hm;
            }
            if (hm > 0u) {
                static constexpr uint32_t kSysColors[5] = { 8u, 12u, 16u, 24u, 32u };
                for (uint32_t ci = 0u; ci < 5u; ++ci) {
                    const uint32_t mc = (kSysColors[ci] < hm) ? kSysColors[ci] : hm;
                    const int64_t sv = compute_holder_check_osd4_unvisited_impl_q16(
                        parent, s_sent, piv_cols, k_eff, cstar_parent_words,
                        eff_hard_words, eff_abs_q8, base_hi_q16, mc, false, 0u,
                        col_flags, rem_par_abs, row_used, m4_cap, elim_rows, hm, nullptr, m5_cap);
                    if (sv < best) best = sv;
                }
            }
        }
    }
    return best;
}

// Exact Repeat-Accumulate first-row bucket DP for IDs 9..22 (including rate-3/4 H2064_516 and n=8192):
// Partitions all systematic columns u in [0, s_sent) into disjoint buckets B_r = {u : first_row(u) == r}.
// For any codeword difference d != 0, at the earliest active bucket r* = min {r : d|_{B_r} != 0},
// d_{k + t} == 0 for all t < r* and therefore d_{k + r*} == XOR_{u in B_{r*}} d_u holds with 100% equality!
static int64_t compute_ra_firstrow_wge2_bound_q16(
    const ParentGraphInfo &parent,
    uint32_t s_sent,
    const uint64_t *cstar_parent_words,
    const uint64_t *eff_hard_words,
    const uint16_t *eff_abs_q8,
    int64_t base_hi_q16,
    int32_t *first_row_of,
    int32_t *next_in_bucket,
    int32_t *bucket_head) noexcept {
    auto add_q16 = [](int64_t base, int64_t delta) noexcept -> int64_t {
        return (base == BOBCAT_LOG_ZERO || delta == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (base + delta);
    };

    for (uint32_t u = 0u; u < s_sent; ++u) {
        first_row_of[u] = -1;
        next_in_bucket[u] = -1;
    }
    for (uint32_t r = 0u; r < parent.m; ++r) {
        bucket_head[r] = -1;
    }
    for (uint32_t r = 0u; r < parent.m; ++r) {
        const uint32_t e0 = parent.row_offsets[r];
        const uint32_t e1 = parent.row_offsets[r + 1u];
        for (uint32_t e = e0; e < e1; ++e) {
            const uint32_t col = parent.check_cols[e];
            if (col < s_sent && first_row_of[col] < 0) {
                first_row_of[col] = static_cast<int32_t>(r);
            }
        }
    }
    for (uint32_t u = 0u; u < s_sent; ++u) {
        const int32_t r = first_row_of[u];
        if (r >= 0) {
            next_in_bucket[u] = bucket_head[r];
            bucket_head[r] = static_cast<int32_t>(u);
        }
    }

    // States across buckets r = 0 .. parent.m - 1:
    // dp0:   0 systematic flips in buckets 0..r-1 (so d_{k+r-1} == 0 holds!)
    // dp1:   exactly 1 systematic flip in buckets 0..r-1
    // dp_ge2: >= 2 systematic flips in buckets 0..r-1
    int64_t dp0 = 0;
    int64_t dp1 = BOBCAT_LOG_ZERO;
    int64_t dp_ge2 = BOBCAT_LOG_ZERO;

    for (uint32_t r = 0u; r < parent.m; ++r) {
        const uint32_t pcol = parent.k + r;
        const bool p_diff = (get_bit_le64(cstar_parent_words, pcol) != get_bit_le64(eff_hard_words, pcol));
        const int64_t p_neg_mag = -static_cast<int64_t>(eff_abs_q8[pcol]) * int64_t{256};
        const int64_t p_same_q = p_diff ? p_neg_mag : int64_t{0};
        const int64_t p_flip_q = p_diff ? int64_t{0} : p_neg_mag;

        int64_t s_e0 = 0;
        int64_t s_o1 = BOBCAT_LOG_ZERO;
        int64_t s_ege2 = BOBCAT_LOG_ZERO;
        int64_t s_oge2 = BOBCAT_LOG_ZERO;
        for (int32_t u = bucket_head[r]; u >= 0; u = next_in_bucket[u]) {
            const uint32_t col = static_cast<uint32_t>(u);
            const bool diff = (get_bit_le64(cstar_parent_words, col) != get_bit_le64(eff_hard_words, col));
            const int64_t neg_mag = -static_cast<int64_t>(eff_abs_q8[col]) * int64_t{256};
            const int64_t keep_q = diff ? neg_mag : int64_t{0};
            const int64_t flip_q = diff ? int64_t{0} : neg_mag;

            int64_t n_ege2 = verify::logadd_hi_q16(add_q16(s_ege2, keep_q), add_q16(s_oge2, flip_q));
            n_ege2 = verify::logadd_hi_q16(n_ege2, add_q16(s_o1, flip_q));
            const int64_t n_oge2 = verify::logadd_hi_q16(add_q16(s_oge2, keep_q), add_q16(s_ege2, flip_q));
            const int64_t n_o1 = verify::logadd_hi_q16(add_q16(s_o1, keep_q), add_q16(s_e0, flip_q));
            s_e0 = add_q16(s_e0, keep_q);
            s_o1 = n_o1;
            s_ege2 = n_ege2;
            s_oge2 = n_oge2;
        }

        const int64_t s_wge2_nopar = verify::logadd_hi_q16(s_ege2, s_oge2);
        const int64_t s_all_nopar  = verify::logadd_hi_q16(verify::logadd_hi_q16(s_e0, s_o1), s_wge2_nopar);
        const int64_t s_wge2_first = verify::logadd_hi_q16(add_q16(s_ege2, p_same_q), add_q16(s_oge2, p_flip_q));

        // Transitions from already-active (dp1, dp_ge2) charge >= 0 on pcol; transitions from dp0 charge exact p_same_q / p_flip_q!
        int64_t next_ge2 = add_q16(dp_ge2, s_all_nopar);
        next_ge2 = verify::logadd_hi_q16(next_ge2, add_q16(dp1, verify::logadd_hi_q16(s_o1, s_wge2_nopar)));
        next_ge2 = verify::logadd_hi_q16(next_ge2, add_q16(dp0, s_wge2_first));

        const int64_t next_dp1 = verify::logadd_hi_q16(add_q16(dp1, s_e0), add_q16(dp0, add_q16(s_o1, p_flip_q)));
        dp0 = add_q16(dp0, add_q16(s_e0, p_same_q));
        dp1 = next_dp1;
        dp_ge2 = next_ge2;
    }

    // Any systematic column that never appeared in any check row
    for (uint32_t u = 0u; u < s_sent; ++u) {
        if (first_row_of[u] >= 0) {
            continue;
        }
        const bool diff = (get_bit_le64(cstar_parent_words, u) != get_bit_le64(eff_hard_words, u));
        const int64_t neg_mag = -static_cast<int64_t>(eff_abs_q8[u]) * int64_t{256};
        const int64_t keep_q = diff ? neg_mag : int64_t{0};
        const int64_t flip_q = diff ? int64_t{0} : neg_mag;
        const int64_t both_q = verify::logadd_hi_q16(int64_t{0}, neg_mag);

        const int64_t next_ge2 = verify::logadd_hi_q16(add_q16(dp_ge2, both_q), add_q16(dp1, flip_q));
        const int64_t next_dp1 = verify::logadd_hi_q16(add_q16(dp1, keep_q), add_q16(dp0, flip_q));
        dp0 = add_q16(dp0, keep_q);
        dp1 = next_dp1;
        dp_ge2 = next_ge2;
    }

    if (dp_ge2 == BOBCAT_LOG_ZERO) {
        return BOBCAT_LOG_ZERO;
    }
    return base_hi_q16 + dp_ge2;
}

static int64_t exact_parent_disagree_q8(
    const ParentGraphInfo &parent,
    uint32_t s_sent,
    const uint64_t *cw_parent_words,
    const uint64_t *chan_hard_words,
    const uint16_t *chan_abs_q8) noexcept {
    int64_t dis = 0;
    for (uint32_t v = 0u; v < parent.n; ++v) {
        if (v >= s_sent && v < parent.k) {
            continue;
        }
        if (get_bit_le64(cw_parent_words, v) != get_bit_le64(chan_hard_words, v)) {
            dis += static_cast<int64_t>(chan_abs_q8[v]);
        }
    }
    return dis;
}

// Outward-rounded Q16 subset-complement DP over an invertible information set info_cols[0..k_info-1]
// giving an exact upper bound on log2( sum_{c in C \ {c*}} 2^A_hi(c) ).
static int64_t compute_infoset_rival_bound_q16(
    const uint16_t *info_cols,
    uint32_t k_info,
    const uint64_t *cstar_parent_words,
    const uint64_t *chan_hard_words,
    const uint16_t *chan_abs_q8,
    int64_t common_minus_prior_hi_q16) noexcept {
    int64_t dp_same = 0;
    int64_t dp_diff = BOBCAT_LOG_ZERO;

    for (uint32_t idx = 0u; idx < k_info; ++idx) {
        const uint32_t col = info_cols[idx];
        const uint32_t c_bit = get_bit_le64(cstar_parent_words, col);
        const uint32_t y_bit = get_bit_le64(chan_hard_words, col);
        const int64_t neg_mag_q16 = -static_cast<int64_t>(chan_abs_q8[col]) * int64_t{256};

        const int64_t cost_match = (c_bit != y_bit) ? neg_mag_q16 : int64_t{0};
        const int64_t cost_flip  = (c_bit == y_bit) ? neg_mag_q16 : int64_t{0};
        const int64_t both_q16   = verify::logadd_hi_q16(int64_t{0}, neg_mag_q16);

        const int64_t term_existing = (dp_diff == BOBCAT_LOG_ZERO)
            ? BOBCAT_LOG_ZERO
            : (dp_diff + both_q16);
        const int64_t term_new_flip = dp_same + cost_flip;

        dp_diff = verify::logadd_hi_q16(term_existing, term_new_flip);
        dp_same += cost_match;
    }
    if (dp_diff == BOBCAT_LOG_ZERO) {
        return BOBCAT_LOG_ZERO;
    }
    return common_minus_prior_hi_q16 + dp_diff;
}

// Outward-rounded Q16 subset-complement DP for unvisited OSD pivot patterns outside shells 0..order
// around BP-OSD center c0 (accounting for 32-pivot pruning on order 3 when full_order3 == 0,
// and exact channel disagreement whether c0[piv_i] matches or differs from chan_hard[piv_i]).
template <typename AbsT>
static int64_t compute_osd_unvisited_bound_q16(
    const uint16_t *piv_cols,
    const uint64_t *c0_4w,
    const uint64_t *chan_hard_words,
    const AbsT *piv_abs,
    uint32_t k_eff,
    uint32_t order,
    bool full_order3,
    int64_t common_minus_prior_hi_q16) noexcept {
    if (order >= k_eff && (order < 3u || full_order3 || k_eff <= 32u)) {
        return BOBCAT_LOG_ZERO;
    }

    auto add_q16 = [](int64_t base, int64_t delta) noexcept -> int64_t {
        return (base == BOBCAT_LOG_ZERO || delta == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (base + delta);
    };

    if (order > 3u) {
        int64_t full_q16 = 0;
        for (uint32_t i = 0u; i < k_eff; ++i) {
            const int64_t neg_m = -static_cast<int64_t>(piv_abs[i]) * int64_t{256};
            full_q16 = add_q16(full_q16, verify::logadd_hi_q16(int64_t{0}, neg_m));
        }
        return common_minus_prior_hi_q16 + full_q16;
    }

    int64_t b0 = 0;
    int64_t b1 = BOBCAT_LOG_ZERO;
    int64_t b2 = BOBCAT_LOG_ZERO;
    int64_t b3 = BOBCAT_LOG_ZERO;
    int64_t unseen = BOBCAT_LOG_ZERO;

    for (uint32_t i = 0u; i < k_eff; ++i) {
        const uint16_t pcol = piv_cols[i];
        const bool c0_diff_chan = (get_bit_le64(c0_4w, pcol) != get_bit_le64(chan_hard_words, pcol));
        const int64_t neg_m = -static_cast<int64_t>(piv_abs[i]) * int64_t{256};
        const int64_t keep_q16 = c0_diff_chan ? neg_m : int64_t{0};
        const int64_t flip_q16 = c0_diff_chan ? int64_t{0} : neg_m;
        const int64_t both_q16 = verify::logadd_hi_q16(int64_t{0}, neg_m);

        int64_t next_unseen = add_q16(unseen, both_q16);

        if (order == 0u) {
            next_unseen = verify::logadd_hi_q16(next_unseen, add_q16(b0, flip_q16));
            b0 = add_q16(b0, keep_q16);
        } else if (order == 1u) {
            next_unseen = verify::logadd_hi_q16(next_unseen, add_q16(b1, flip_q16));
            b1 = verify::logadd_hi_q16(add_q16(b1, keep_q16), add_q16(b0, flip_q16));
            b0 = add_q16(b0, keep_q16);
        } else if (order == 2u) {
            next_unseen = verify::logadd_hi_q16(next_unseen, add_q16(b2, flip_q16));
            b2 = verify::logadd_hi_q16(add_q16(b2, keep_q16), add_q16(b1, flip_q16));
            b1 = verify::logadd_hi_q16(add_q16(b1, keep_q16), add_q16(b0, flip_q16));
            b0 = add_q16(b0, keep_q16);
        } else {
            next_unseen = verify::logadd_hi_q16(next_unseen, add_q16(b3, flip_q16));
            if (full_order3 || i < 32u) {
                b3 = verify::logadd_hi_q16(add_q16(b3, keep_q16), add_q16(b2, flip_q16));
            } else {
                b3 = add_q16(b3, keep_q16);
                next_unseen = verify::logadd_hi_q16(next_unseen, add_q16(b2, flip_q16));
            }
            b2 = verify::logadd_hi_q16(add_q16(b2, keep_q16), add_q16(b1, flip_q16));
            b1 = verify::logadd_hi_q16(add_q16(b1, keep_q16), add_q16(b0, flip_q16));
            b0 = add_q16(b0, keep_q16);
        }
        unseen = next_unseen;
    }

    if (unseen == BOBCAT_LOG_ZERO) {
        return BOBCAT_LOG_ZERO;
    }
    return common_minus_prior_hi_q16 + unseen;
}

static void sort_columns_by_posterior_abs(
    const int16_t *var_tot,
    const uint64_t *chan_hard_words,
    const uint16_t *chan_abs_q8,
    uint32_t n_cols,
    uint16_t *abs_out,
    uint16_t *col_order) noexcept {
    uint64_t keys[256];
    for (uint32_t c = 0u; c < n_cols; ++c) {
        uint32_t a = chan_abs_q8[c];
        if (var_tot != nullptr) {
            const int32_t ch_s = (get_bit_le64(chan_hard_words, c) != 0u)
                ? -static_cast<int32_t>(chan_abs_q8[c])
                :  static_cast<int32_t>(chan_abs_q8[c]);
            const int32_t comb = ch_s + 8 * static_cast<int32_t>(var_tot[c]);
            a = static_cast<uint32_t>(comb < 0 ? -comb : comb);
            if (a > 65535u) a = 65535u;
        }
        abs_out[c] = static_cast<uint16_t>(a);
        keys[c] = (static_cast<uint64_t>(0xFFFFu - a) << 32u) |
                  (static_cast<uint64_t>(0xFFFFu - chan_abs_q8[c]) << 16u) |
                  static_cast<uint64_t>(c);
    }
    static constexpr uint32_t kGaps[5] = { 57u, 23u, 10u, 4u, 1u };
    for (uint32_t gi = 0u; gi < 5u; ++gi) {
        const uint32_t gap = kGaps[gi];
        for (uint32_t i = gap; i < n_cols; ++i) {
            const uint64_t kv = keys[i];
            uint32_t j = i;
            while (j >= gap && keys[j - gap] > kv) {
                keys[j] = keys[j - gap];
                j -= gap;
            }
            keys[j] = kv;
        }
    }
    for (uint32_t i = 0u; i < n_cols; ++i) {
        col_order[i] = static_cast<uint16_t>(keys[i] & 0xFFFFu);
    }
}

struct OsdShortEntry {
    uint64_t cw_4w[4];
    uint8_t  user_msb[16]; // max OSD u_bits == 128 -> 16 bytes
    uint8_t  wire_msb[32]; // max OSD n_wire == 256 -> 32 bytes
    int64_t  dis_q8;
    int64_t  log_lo;
    int64_t  log_hi;
    uint32_t checked;
    uint32_t failed;
    uint32_t residual_rank;
};

static inline bool cw4_equal(const uint64_t *a, const uint64_t *b) noexcept {
    return ((a[0] ^ b[0]) | (a[1] ^ b[1]) | (a[2] ^ b[2]) | (a[3] ^ b[3])) == 0ULL;
}

static inline bool wire_lex_less(
    const LdpcKernelTable &ltbl,
    uint32_t n_wire,
    uint32_t n_bytes,
    const uint64_t *cw_a,
    const uint64_t *cw_b) noexcept {
    (void)ltbl;
    (void)n_bytes;
    const uint32_t full_words = n_wire >> 6u;
    for (uint32_t w = 0u; w < full_words; ++w) {
        const uint64_t diff = cw_a[w] ^ cw_b[w];
        if (diff != 0ULL) {
            const uint64_t lowest_bit = diff & (0ULL - diff);
            return (cw_b[w] & lowest_bit) != 0ULL;
        }
    }
    const uint32_t tail_bits = n_wire & 63u;
    if (tail_bits != 0u) {
        const uint64_t mask = (uint64_t{1} << tail_bits) - 1ULL;
        const uint64_t diff = (cw_a[full_words] ^ cw_b[full_words]) & mask;
        if (diff != 0ULL) {
            const uint64_t lowest_bit = diff & (0ULL - diff);
            return (cw_b[full_words] & lowest_bit) != 0ULL;
        }
    }
    return false;
}

struct OsdHeapState {
    OsdShortEntry *entries; // capacity 64 (max-heap: entries[0] is worst retained)
    uint32_t len;
    int64_t  evicted_hi;
    int64_t  common_minus_prior_hi;
    bool     tail_analytic;
    uint32_t n_wire;
    uint32_t n_bytes;
};

static inline bool entry_is_worse(
    const LdpcKernelTable &ltbl,
    const OsdHeapState &hs,
    int64_t dis_a,
    const uint64_t *cw_a,
    int64_t dis_b,
    const uint64_t *cw_b) noexcept {
    if (dis_a != dis_b) {
        return dis_a > dis_b;
    }
    return wire_lex_less(ltbl, hs.n_wire, hs.n_bytes, cw_b, cw_a);
}

static void osd_shortlist_try_insert(
    const LdpcKernelTable &ltbl,
    const LdpcProfileSpec &spec,
    bool fold_crc,
    const uint64_t *cw_4w,
    int64_t dis_q8,
    OsdHeapState *hs) noexcept {
    // When full and strictly worse in cost than worst root:
    if (hs->len == BOBCAT_MAX_CANDIDATES && dis_q8 > hs->entries[0].dis_q8) {
        if (hs->tail_analytic) {
            uint8_t tmp_user[16];
            if (extract_and_verify_outer(spec, fold_crc, cw_4w, tmp_user)) {
                const int64_t hi = hs->common_minus_prior_hi - dis_q8 * int64_t{256};
                hs->evicted_hi = verify::logadd_hi_q16(hs->evicted_hi, hi);
            }
        }
        return;
    }

    // Fast three-iteration tie rejection before outer check & 64-entry dedup when !tail_analytic and heap is full!
    if (!hs->tail_analytic && hs->len == BOBCAT_MAX_CANDIDATES &&
        dis_q8 == hs->entries[0].dis_q8 &&
        !wire_lex_less(ltbl, hs->n_wire, hs->n_bytes, cw_4w, hs->entries[0].cw_4w)) {
        return;
    }

    // Fast 4-limb dedup check against current shortlist (<= 64 entries) BEFORE outer CRC/syntax unpack!
    for (uint32_t i = 0u; i < hs->len; ++i) {
        if (cw4_equal(hs->entries[i].cw_4w, cw_4w)) {
            return;
        }
    }

    // Verify outer check (CRC / MSK80 hash / FT8 Type-1 syntax) BEFORE admitting into shortlist
    // so invalid words never evict valid codewords!
    uint8_t user_buf[16] = { 0u };
    if (fold_crc || spec.outer_kind != kOuterNone) {
        if (!extract_and_verify_outer(spec, fold_crc, cw_4w, user_buf)) {
            return;
        }
    }

    if (hs->len < BOBCAT_MAX_CANDIDATES) {
        uint32_t idx = hs->len++;
        OsdShortEntry &dst = hs->entries[idx];
        dst.cw_4w[0] = cw_4w[0];
        dst.cw_4w[1] = cw_4w[1];
        dst.cw_4w[2] = cw_4w[2];
        dst.cw_4w[3] = cw_4w[3];
        memcpy(dst.user_msb, user_buf, 16u);
        dst.dis_q8 = dis_q8;

        while (idx > 0u) {
            const uint32_t par = (idx - 1u) >> 1u;
            if (entry_is_worse(ltbl, *hs,
                               hs->entries[idx].dis_q8, hs->entries[idx].cw_4w,
                               hs->entries[par].dis_q8, hs->entries[par].cw_4w)) {
                const OsdShortEntry tmp = hs->entries[par];
                hs->entries[par] = hs->entries[idx];
                hs->entries[idx] = tmp;
                idx = par;
            } else {
                break;
            }
        }
        return;
    }

    // Heap is full (64 items) and dis_q8 <= entries[0].dis_q8
    if (dis_q8 == hs->entries[0].dis_q8 &&
        !wire_lex_less(ltbl, hs->n_wire, hs->n_bytes, cw_4w, hs->entries[0].cw_4w)) {
        if (hs->tail_analytic) {
            const int64_t hi = hs->common_minus_prior_hi - dis_q8 * int64_t{256};
            hs->evicted_hi = verify::logadd_hi_q16(hs->evicted_hi, hi);
        }
        return;
    }

    if (hs->tail_analytic) {
        const int64_t evicted_cost = hs->entries[0].dis_q8;
        const int64_t hi = hs->common_minus_prior_hi - evicted_cost * int64_t{256};
        hs->evicted_hi = verify::logadd_hi_q16(hs->evicted_hi, hi);
    }

    OsdShortEntry &root = hs->entries[0];
    root.cw_4w[0] = cw_4w[0];
    root.cw_4w[1] = cw_4w[1];
    root.cw_4w[2] = cw_4w[2];
    root.cw_4w[3] = cw_4w[3];
    memcpy(root.user_msb, user_buf, 16u);
    root.dis_q8 = dis_q8;

    uint32_t idx = 0u;
    for (;;) {
        const uint32_t left = (idx << 1u) + 1u;
        if (left >= BOBCAT_MAX_CANDIDATES) {
            break;
        }
        const uint32_t right = left + 1u;
        uint32_t worst_c = left;
        if (right < BOBCAT_MAX_CANDIDATES &&
            entry_is_worse(ltbl, *hs,
                           hs->entries[right].dis_q8, hs->entries[right].cw_4w,
                           hs->entries[left].dis_q8, hs->entries[left].cw_4w)) {
            worst_c = right;
        }
        if (entry_is_worse(ltbl, *hs,
                           hs->entries[worst_c].dis_q8, hs->entries[worst_c].cw_4w,
                           hs->entries[idx].dis_q8, hs->entries[idx].cw_4w)) {
            const OsdShortEntry tmp = hs->entries[idx];
            hs->entries[idx] = hs->entries[worst_c];
            hs->entries[worst_c] = tmp;
            idx = worst_c;
        } else {
            break;
        }
    }
}

struct OsdBatchBuffer {
    uint64_t *batch_words;   // 3 * 16 uint64_t
    uint32_t *batch_piv_dis; // 16 uint32_t
    uint32_t *batch_out_dis; // 16 uint32_t
    uint32_t *batch_meta;    // 16 uint32_t
    uint8_t  *xpose_scratch; // 128 uint8_t
    uint32_t  count;
    uint32_t  num_np_words;
    const uint8_t  *lut_lo;
    const uint8_t  *lut_mid;
    const uint8_t  *lut_top;
    const uint64_t *c0_4w;
    const uint64_t *rows_4w;
};

static void flush_osd_batch(
    const LdpcKernelTable &ltbl,
    const LdpcProfileSpec &spec,
    bool fold_crc,
    OsdBatchBuffer *bb,
    OsdHeapState *hs) noexcept {
    if (bb->count == 0u) {
        return;
    }
    const uint32_t valid_cnt = bb->count;
    if (BOBCAT_UNLIKELY(valid_cnt < 16u))
    for (uint32_t c = valid_cnt; c < 16u; ++c) {
        for (uint32_t w = 0u; w < bb->num_np_words; ++w) {
            bb->batch_words[w * 16u + c] = 0ULL;
        }
        bb->batch_piv_dis[c] = 0u;
    }

    ltbl.tep_score_batch16(
        bb->batch_words,
        bb->num_np_words,
        bb->lut_lo,
        bb->lut_mid,
        bb->lut_top,
        bb->batch_piv_dis,
        bb->xpose_scratch,
        bb->batch_out_dis);

    if (BOBCAT_LIKELY(!hs->tail_analytic && hs->len == BOBCAT_MAX_CANDIDATES)) {
        const uint32_t * __restrict__ od = bb->batch_out_dis;
        const uint32_t worst_u32 = static_cast<uint32_t>(hs->entries[0].dis_q8);
        uint32_t min_d = 0xFFFFFFFFu;
        if (BOBCAT_LIKELY(valid_cnt == 16u)) {
            const uint32_t m0 = (od[0] < od[1]) ? od[0] : od[1];
            const uint32_t m1 = (od[2] < od[3]) ? od[2] : od[3];
            const uint32_t m2 = (od[4] < od[5]) ? od[4] : od[5];
            const uint32_t m3 = (od[6] < od[7]) ? od[6] : od[7];
            const uint32_t m4 = (od[8] < od[9]) ? od[8] : od[9];
            const uint32_t m5 = (od[10] < od[11]) ? od[10] : od[11];
            const uint32_t m6 = (od[12] < od[13]) ? od[12] : od[13];
            const uint32_t m7 = (od[14] < od[15]) ? od[14] : od[15];
            const uint32_t q0 = (m0 < m1) ? m0 : m1;
            const uint32_t q1 = (m2 < m3) ? m2 : m3;
            const uint32_t q2 = (m4 < m5) ? m4 : m5;
            const uint32_t q3 = (m6 < m7) ? m6 : m7;
            const uint32_t h0 = (q0 < q1) ? q0 : q1;
            const uint32_t h1 = (q2 < q3) ? q2 : q3;
            min_d = (h0 < h1) ? h0 : h1;
        } else {
            for (uint32_t c = 0u; c < valid_cnt; ++c) {
                if (od[c] < min_d) min_d = od[c];
            }
        }
        if (BOBCAT_UNLIKELY(min_d <= worst_u32)) {
          for (uint32_t c = 0u; c < valid_cnt; ++c) {
            const int64_t dis_q8 = static_cast<int64_t>(od[c]);
            const int64_t cur_worst = hs->entries[0].dis_q8;
            if (dis_q8 > cur_worst) {
                continue;
            }
            const uint32_t meta = bb->batch_meta[c];
            const uint32_t wt = meta & 0xFFu;
            if (dis_q8 == cur_worst && hs->n_wire >= 64u) {
                uint64_t cw0 = bb->c0_4w[0];
                for (uint32_t f = 0u; f < wt; ++f) {
                    cw0 ^= bb->rows_4w[4u * ((meta >> (8u * (f + 1u))) & 0xFFu)];
                }
                const uint64_t root0 = hs->entries[0].cw_4w[0];
                const uint64_t diff0 = cw0 ^ root0;
                if (diff0 != 0ULL && (root0 & (diff0 & (0ULL - diff0))) == 0ULL) {
                    continue;
                }
            }
            uint64_t cw[4] = { bb->c0_4w[0], bb->c0_4w[1], bb->c0_4w[2], bb->c0_4w[3] };
            for (uint32_t f = 0u; f < wt; ++f) {
                const uint32_t r_idx = (meta >> (8u * (f + 1u))) & 0xFFu;
                const uint64_t *gr = bb->rows_4w + 4u * r_idx;
                cw[0] ^= gr[0];
                cw[1] ^= gr[1];
                cw[2] ^= gr[2];
                cw[3] ^= gr[3];
            }
            osd_shortlist_try_insert(ltbl, spec, fold_crc, cw, dis_q8, hs);
          }
        }
    } else {
        for (uint32_t c = 0u; c < valid_cnt; ++c) {
            const int64_t dis_q8 = static_cast<int64_t>(bb->batch_out_dis[c]);
            const uint32_t meta = bb->batch_meta[c];
            const uint32_t wt = meta & 0xFFu;
            uint64_t cw[4] = { bb->c0_4w[0], bb->c0_4w[1], bb->c0_4w[2], bb->c0_4w[3] };
            for (uint32_t f = 0u; f < wt; ++f) {
                const uint32_t r_idx = (meta >> (8u * (f + 1u))) & 0xFFu;
                const uint64_t *gr = bb->rows_4w + 4u * r_idx;
                cw[0] ^= gr[0];
                cw[1] ^= gr[1];
                cw[2] ^= gr[2];
                cw[3] ^= gr[3];
            }
            osd_shortlist_try_insert(ltbl, spec, fold_crc, cw, dis_q8, hs);
        }
    }
    bb->count = 0u;
}

static void harvest_osd_batch16(
    const LdpcKernelTable &ltbl,
    const LdpcProfileSpec &spec,
    bool fold_crc,
    OsdBatchBuffer * __restrict__ bb,
    OsdHeapState * __restrict__ hs) noexcept {
    const uint32_t * __restrict__ od = bb->batch_out_dis;
    const uint32_t * __restrict__ bm = bb->batch_meta;
    for (uint32_t c = 0u; c < 16u; ++c) {
        const int64_t dis_q8 = static_cast<int64_t>(od[c]);
        if (!hs->tail_analytic && hs->len == BOBCAT_MAX_CANDIDATES && dis_q8 > hs->entries[0].dis_q8) {
            continue;
        }
        const uint32_t meta = bm[c];
        const uint32_t wt = meta & 0xFFu;
        if (!hs->tail_analytic && hs->len == BOBCAT_MAX_CANDIDATES &&
            dis_q8 == hs->entries[0].dis_q8 && hs->n_wire >= 64u) {
            uint64_t cw0 = bb->c0_4w[0];
            for (uint32_t f = 0u; f < wt; ++f) {
                cw0 ^= bb->rows_4w[4u * ((meta >> (8u * (f + 1u))) & 0xFFu)];
            }
            const uint64_t root0 = hs->entries[0].cw_4w[0];
            const uint64_t diff0 = cw0 ^ root0;
            if (diff0 != 0ULL && (root0 & (diff0 & (0ULL - diff0))) == 0ULL) {
                continue;
            }
        }
        uint64_t cw[4] = { bb->c0_4w[0], bb->c0_4w[1], bb->c0_4w[2], bb->c0_4w[3] };
        for (uint32_t f = 0u; f < wt; ++f) {
            const uint32_t r_idx = (meta >> (8u * (f + 1u))) & 0xFFu;
            const uint64_t *gr = bb->rows_4w + 4u * r_idx;
            cw[0] ^= gr[0];
            cw[1] ^= gr[1];
            cw[2] ^= gr[2];
            cw[3] ^= gr[3];
        }
        osd_shortlist_try_insert(ltbl, spec, fold_crc, cw, dis_q8, hs);
    }
    bb->count = 0u;
}

static BOBCAT_FORCEINLINE void push_osd_tep(
    const LdpcKernelTable &ltbl,
    const LdpcProfileSpec &spec,
    bool fold_crc,
    uint64_t np0,
    uint64_t np1,
    uint64_t np2,
    uint32_t piv_cost,
    uint32_t meta,
    OsdBatchBuffer * __restrict__ bb,
    OsdHeapState * __restrict__ hs) noexcept {
    const uint32_t slot  = bb->count;
    const uint32_t nwords = bb->num_np_words;
    uint64_t * __restrict__ bw = bb->batch_words;
    uint32_t * __restrict__ bp = bb->batch_piv_dis;
    uint32_t * __restrict__ bm = bb->batch_meta;
    bw[slot] = np0;
    if (nwords >= 2u) {
        bw[16u + slot] = np1;
        if (nwords >= 3u) {
            bw[32u + slot] = np2;
        }
    }
    bp[slot] = piv_cost;
    bm[slot] = meta;
    const uint32_t next_slot = slot + 1u;
    bb->count = next_slot;
    if (BOBCAT_UNLIKELY(next_slot == 16u)) {
        flush_osd_batch(ltbl, spec, fold_crc, bb, hs);
    }
}

static uint32_t count_wire_differences(
    const uint64_t *wire_cw_words,
    const int16_t *llrs_q8,
    uint32_t n_wire) noexcept {
    uint32_t diff = 0u;
    for (uint32_t w = 0u; w < n_wire; ++w) {
        const uint32_t c_bit = get_bit_le64(wire_cw_words, w);
        const uint32_t y_bit = (llrs_q8[w] < 0) ? 1u : 0u;
        diff += (c_bit ^ y_bit);
    }
    return diff;
}

static void transpose_64x64_bits(uint64_t a[64]) noexcept {
    static constexpr uint64_t kMasks[6] = {
        0x5555555555555555ULL,
        0x3333333333333333ULL,
        0x0F0F0F0F0F0F0F0FULL,
        0x00FF00FF00FF00FFULL,
        0x0000FFFF0000FFFFULL,
        0x00000000FFFFFFFFULL,
    };
    for (uint32_t stage = 0u; stage < 6u; ++stage) {
        const uint32_t step = (1u << stage);
        const uint64_t mask = kMasks[stage];
        for (uint32_t base = 0u; base < 64u; base += (step << 1u)) {
            for (uint32_t i = base; i < base + step; ++i) {
                const uint64_t t = ((a[i] >> step) ^ a[i + step]) & mask;
                a[i]        ^= (t << step);
                a[i + step] ^= t;
            }
        }
    }
}

static inline void pack_sys10_for_filter(
    const LdpcProfileSpec &spec,
    const uint64_t *cw_words,
    uint64_t *out_lo,
    uint16_t *out_hi) noexcept {
    uint8_t tmp10[10] = { 0u };
    if (spec.graph_id == BOBCAT_LDPC_MSK80) {
        const uint8_t *colorder = get_msk80_colorder();
        for (uint32_t j = 0u; j < 80u; ++j) {
            set_bit_msb(tmp10, j, get_bit_le64(cw_words, colorder[48u + j]));
        }
    } else {
        for (uint32_t j = 0u; j < 77u; ++j) {
            set_bit_msb(tmp10, j, get_bit_le64(cw_words, j));
        }
    }
    memcpy(out_lo, tmp10, 8u);
    memcpy(out_hi, tmp10 + 8u, 2u);
}

static BOBCAT_FORCEINLINE bool pass_sys10_filter(
    bool is_msk80,
    uint64_t s_lo,
    uint16_t s_hi) noexcept {
    uint8_t cand10[10];
    memcpy(cand10, &s_lo, 8u);
    memcpy(cand10 + 8u, &s_hi, 2u);
    if (is_msk80) {
        return cand10[9] == compute_hash8_msk80_bytes(cand10);
    }
    return check_ft8_type1_syntax_msb(cand10);
}

static bobcat_status_t fail_ldpc_soft_diag(
    bobcat_rw_t workspace,
    bobcat_status_t err,
    const bobcat_verify_result_t *opt_vr,
    int64_t best_m,
    int64_t second_m,
    uint32_t iters,
    uint32_t trials) noexcept {
    bobcat_soft_result_t diag{};
    if (opt_vr != nullptr) {
        diag.verify = *opt_vr;
    } else {
        diag.verify.log_post_ratio = BOBCAT_LOG_ZERO;
        diag.verify.pfa_bound_log2 = 0;
        diag.verify.winner = BOBCAT_NO_INDEX;
    }
    diag.best_metric = best_m;
    diag.second_metric = second_m;
    diag.kind = 0u;
    diag.corrected = 0u;
    diag.iterations = iters;
    diag.trials = trials;
    stage_workspace_soft_diag(workspace, diag);
    return err;
}

} // namespace

bobcat_status_t validate_ldpc_params_geom(
    const bobcat_ldpc_hf_params_t *p,
    const LdpcProfileSpec **out_spec,
    ParentGraphInfo *out_parent) noexcept {
    return validate_ldpc_params(p, out_spec, out_parent);
}

bobcat_status_t ldpc_hf_workspace_bytes_entry(
    const bobcat_ldpc_hf_params_t *p, size_t *bytes) noexcept {
    if (bytes == nullptr || !is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const LdpcProfileSpec *spec = nullptr;
    ParentGraphInfo parent{};
    bobcat_status_t st = validate_ldpc_params(p, &spec, &parent);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[2] = {
        { p, sizeof(*p), false },
        { bytes, sizeof(*bytes), true },
    };
    st = check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    *bytes = kLdpcWorkspaceBytes;
    return BOBCAT_OK;
}

bobcat_status_t ldpc_hf_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_ldpc_hf_params_t *p,
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t codeword) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    (void)core_tbl;
    const LdpcKernelTable *ltbl = resolve_ldpc_kernel_table(ctx->active_isa);
    if (ltbl == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }

    const LdpcProfileSpec *spec = nullptr;
    ParentGraphInfo parent{};
    st = validate_ldpc_params(p, &spec, &parent);
    if (st != BOBCAT_OK) {
        return st;
    }

    const size_t u_bytes = packed_bit_bytes(spec->u_bits);
    const size_t n_bytes = packed_bit_bytes(spec->n_wire);

    if (data.data == nullptr || data.bytes != u_bytes || codeword.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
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
    if (codeword.bytes < n_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = validate_workspace_span(workspace, kLdpcWorkspaceBytes);
    if (st != BOBCAT_OK) {
        return st;
    }

    const uint8_t *in_bytes = static_cast<const uint8_t *>(data.data);
    if (has_dirty_low_pad(in_bytes, spec->u_bits)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->fold_crc != 0u && !check_ft8_type1_syntax_msb(in_bytes)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (spec->outer_kind == kOuterCrc14Ft8 ||
        spec->outer_kind == kOuterCrc13Msk90 ||
        spec->outer_kind == kOuterCrc24Fst) {
        bool any_nz = false;
        for (size_t b = 0u; b < u_bytes; ++b) {
            if (in_bytes[b] != 0u) {
                any_nz = true;
                break;
            }
        }
        if (!any_nz) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }

    LdpcArena arena{};
    if (!LdpcArena::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    const uint32_t parent_words = (parent.n + 63u) >> 6u;
    const uint32_t wire_words   = (spec->n_wire + 63u) >> 6u;
    uint8_t  *sys_msb     = arena.alloc_array<uint8_t>(packed_bit_bytes(spec->s_sent));
    uint8_t  *sys_bits    = arena.alloc_array<uint8_t>(parent.k);
    uint64_t *parent_cw   = arena.alloc_array<uint64_t>(parent_words);
    uint64_t *wire_cw     = arena.alloc_array<uint64_t>(wire_words);
    uint8_t  *staged_code = arena.alloc_array<uint8_t>(n_bytes);
    if (sys_msb == nullptr || sys_bits == nullptr || parent_cw == nullptr ||
        wire_cw == nullptr || staged_code == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    encode_user_to_le64(*spec, parent, in_bytes, sys_msb, sys_bits, parent_cw, wire_cw);
    ltbl->pack_le64_to_msb(wire_cw, spec->n_wire, staged_code);
    commit_bytes_exact(codeword, staged_code, n_bytes);
    return BOBCAT_OK;
}

bobcat_status_t ldpc_hf_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_ldpc_hf_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    const LdpcKernelTable *ltbl = resolve_ldpc_kernel_table(ctx->active_isa);
    if (ltbl == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }

    const LdpcProfileSpec *spec = nullptr;
    ParentGraphInfo parent{};
    st = validate_ldpc_params(p, &spec, &parent);
    if (st != BOBCAT_OK) {
        return st;
    }

    if (rx == nullptr || !is_aligned_ptr(rx, alignof(bobcat_rx_t)) ||
        data.data == nullptr || report == nullptr ||
        !is_aligned_ptr(report, alignof(bobcat_soft_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = validate_policy(rx->policy);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bobcat_verify_policy_t &pol = *rx->policy;
    if (p->order >= 1u && pol.looks < 2u) {
        return BOBCAT_ERR_CALIBRATION;
    }

    if (rx->data.data == nullptr || rx->data.count != spec->n_wire ||
        (rx->data.width != 8u && rx->data.width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    size_t rx_data_bytes = 0u;
    if (!checked_mul_size(rx->data.count, (rx->data.width == 8u) ? 1u : 2u, &rx_data_bytes) ||
        !span_address_valid(rx->data.data, rx_data_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }

    size_t rx_ref_bytes = 0u;
    if (rx->reference.count == 0u) {
        if (rx->reference.data != nullptr || rx->reference.width != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        if (rx->reference.data == nullptr || rx->reference.count > BOBCAT_MAX_OBSERVATIONS ||
            (rx->reference.width != 8u && rx->reference.width != 16u)) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (!checked_mul_size(rx->reference.count, (rx->reference.width == 8u) ? 1u : 2u, &rx_ref_bytes) ||
            !span_address_valid(rx->reference.data, rx_ref_bytes)) {
            return BOBCAT_ERR_OVERFLOW;
        }
    }

    const size_t u_bytes = packed_bit_bytes(spec->u_bits);
    const size_t n_bytes = packed_bit_bytes(spec->n_wire);

    const SpanRef spans[9] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { rx, sizeof(*rx), false },
        { rx->policy, sizeof(*rx->policy), false },
        { rx->data.data, rx_data_bytes, false },
        { rx->reference.data, rx_ref_bytes, false },
        { workspace.data, workspace.bytes, true },
        { data.data, data.bytes, true },
        { report, sizeof(*report), true },
    };
    st = check_no_writable_overlaps(spans, 9u);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat_ldpc_hf_params_t norm_p = *p;
    if (norm_p.iterations == 0u) {
        norm_p.iterations = 25u;
    }
    p = &norm_p;
    st = check_rx_data_ref_disjoint(*rx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.bytes < u_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = validate_workspace_span(workspace, kLdpcWorkspaceBytes);
    if (st != BOBCAT_OK) {
        return st;
    }
    clear_workspace_diag(workspace);

    LdpcArena arena{};
    if (!LdpcArena::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }

    const uint32_t parent_words = (parent.n + 63u) >> 6u;
    const uint32_t wire_words   = (spec->n_wire + 63u) >> 6u;

    int16_t  *llrs_q8         = arena.alloc_array<int16_t>(spec->n_wire);
    int16_t  *var_tot         = arena.alloc_array<int16_t>(parent.n);
    uint16_t *chan_abs_q8     = arena.alloc_array<uint16_t>(parent.n);
    uint64_t *chan_hard_words = arena.alloc_array<uint64_t>(parent_words);
    uint64_t *bp_cw_words     = arena.alloc_array<uint64_t>(parent_words);
    uint64_t *bp_wire_words   = arena.alloc_array<uint64_t>(wire_words);
    uint64_t *reenc_parent_cw = arena.alloc_array<uint64_t>(parent_words);
    uint64_t *reenc_wire_cw   = arena.alloc_array<uint64_t>(wire_words);
    uint8_t  *hard_bits       = arena.alloc_array<uint8_t>(parent.n);
    int8_t   *edge_msg        = arena.alloc_array<int8_t>(parent.num_edges + 16u);
    int16_t  *row_scratch     = arena.alloc_array<int16_t>(64u);
    uint8_t  *bp_user_msb     = arena.alloc_array<uint8_t>(u_bytes);
    uint8_t  *bp_wire_msb     = arena.alloc_array<uint8_t>(n_bytes);
    uint8_t  *sys_msb_scr     = arena.alloc_array<uint8_t>(packed_bit_bytes(spec->s_sent));
    uint8_t  *sys_bits_scr    = arena.alloc_array<uint8_t>(parent.k);

    size_t max_vws = 0u;
    if (bobcat_verify_workspace_bytes(BOBCAT_MAX_CANDIDATES, &max_vws) != BOBCAT_OK) {
        return BOBCAT_ERR_INTERNAL;
    }
    uint8_t *verify_ws = arena.alloc_array<uint8_t>(max_vws);

    if (llrs_q8 == nullptr || var_tot == nullptr || chan_abs_q8 == nullptr ||
        chan_hard_words == nullptr || bp_cw_words == nullptr || bp_wire_words == nullptr ||
        reenc_parent_cw == nullptr || reenc_wire_cw == nullptr || hard_bits == nullptr ||
        edge_msg == nullptr || row_scratch == nullptr || bp_user_msb == nullptr ||
        bp_wire_msb == nullptr || sys_msb_scr == nullptr || sys_bits_scr == nullptr ||
        verify_ws == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    uint32_t clamped = 0u;
    st = verify::ingest_llr_span_q8(*core_tbl, rx->data, pol.llr_scale_q16, llrs_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }

    int64_t ref_lo = 0;
    bool has_nonzero_ref = false;
    st = verify::stream_score_reference_q8(
        *core_tbl, rx->reference, pol.llr_scale_q16, &clamped, &ref_lo, &has_nonzero_ref);
    if (st != BOBCAT_OK) {
        return st;
    }

    const bool fold_crc = (p->fold_crc != 0u);
    uint32_t outer_check_bit = 0u;
    if (fold_crc || spec->outer_kind == kOuterHash8Msk80) {
        outer_check_bit = BOBCAT_CHECK_SYNTAX;
    } else if (spec->outer_kind != kOuterNone) {
        outer_check_bit = BOBCAT_CHECK_CRC;
    }
    const uint32_t eff_residual_rank = fold_crc ? 0u : static_cast<uint32_t>(spec->residual_rank);

    bobcat_verify_policy_t eff_pol = pol;
    eff_pol.required_checks |= (BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE | outer_check_bit);
    if (spec->require_sync != 0u) {
        eff_pol.required_checks |= BOBCAT_CHECK_SYNC;
    }

    const bool need_sync = (eff_pol.required_checks & BOBCAT_CHECK_SYNC) != 0u;
    const bool sync_pass = !need_sync || (has_nonzero_ref && ref_lo >= 0);
    const int64_t eff_ref_lo = (need_sync && !has_nonzero_ref && ref_lo >= 0) ? int64_t{-1} : ref_lo;
    const uint32_t sync_checked_bit = (need_sync || rx->reference.count > 0u) ? static_cast<uint32_t>(BOBCAT_CHECK_SYNC) : 0u;
    const uint32_t sync_failed_bit  = (!sync_pass) ? static_cast<uint32_t>(BOBCAT_CHECK_SYNC) : 0u;

    const uint32_t base_ev_flags =
        (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
        (fold_crc      ? static_cast<uint32_t>(BOBCAT_V_FOLDED)  : 0u);

    // -------------------------------------------------------------------------
    // Step 1: Layered Normalized Min-Sum BP (1 .. p->iterations)
    // -------------------------------------------------------------------------
    memset(edge_msg, 0, parent.num_edges + 16u);
    ltbl->init_var_totals_q8(
        llrs_q8, spec->n_wire, spec->s_sent, parent.k, parent.n,
        var_tot, chan_hard_words, chan_abs_q8);

    uint32_t bp_iters_run = 0u;
    bool bp_found = false;

    for (uint32_t it = 1u; it <= p->iterations; ++it) {
        bp_iters_run = it;
        ltbl->bp_layered_sweep(
            parent.m, parent.row_offsets, parent.check_cols,
            parent.scale_num, var_tot, edge_msg, row_scratch);

        if (ltbl->slice_and_check_syndrome(
                parent.n, spec->s_sent, parent.k, parent.m,
                parent.row_offsets, parent.check_cols,
                var_tot, hard_bits, bp_cw_words) != 0u) {
            if (extract_and_verify_outer(*spec, fold_crc, bp_cw_words, bp_user_msb)) {
                extract_wire_words_from_parent(*spec, parent, bp_cw_words, bp_wire_words);
                encode_user_to_le64(
                    *spec, parent, bp_user_msb, sys_msb_scr, sys_bits_scr,
                    reenc_parent_cw, reenc_wire_cw);
                bool reenc_ok = true;
                for (uint32_t w = 0u; w < wire_words; ++w) {
                    if (bp_wire_words[w] != reenc_wire_cw[w]) {
                        reenc_ok = false;
                        break;
                    }
                }
                if (reenc_ok) {
                    bp_found = true;
                    break;
                }
            }
        }
    }

    int64_t orig_common_lo = 0;
    int64_t orig_common_hi = 0;
    int64_t unused_zero_dis = 0;
    verify::score_template_q8(
        *core_tbl, llrs_q8, nullptr, spec->n_wire, 0u,
        &orig_common_lo, &orig_common_hi, &unused_zero_dis);
    const int64_t prior_q16 = static_cast<int64_t>(spec->u_bits) * int64_t{65536};
    const int64_t true_c_minus_p_lo = (orig_common_lo + unused_zero_dis * int64_t{256}) - prior_q16;
    const int64_t true_c_minus_p_hi = (orig_common_hi + unused_zero_dis * int64_t{256}) - prior_q16;
    const int64_t common_minus_prior_hi = true_c_minus_p_hi;

    // -------------------------------------------------------------------------
    // Step 2 (Look 1): Immediate VTC Verification of BP-Valid Proposal
    // -------------------------------------------------------------------------
    int64_t bp_lo = BOBCAT_LOG_ZERO;
    int64_t bp_hi = BOBCAT_LOG_ZERO;
    int64_t bp_dis_q8 = 0;
    bobcat_verify_result_t vr1{};

    if (bp_found) {
        ltbl->pack_le64_to_msb(bp_wire_words, spec->n_wire, bp_wire_msb);
        verify::score_disagreement_q8(*core_tbl, llrs_q8, bp_wire_msb, spec->n_wire, &bp_dis_q8);
        bp_lo = true_c_minus_p_lo - bp_dis_q8 * int64_t{256};
        bp_hi = true_c_minus_p_hi - bp_dis_q8 * int64_t{256};

        int64_t bp_omitted_hi = BOBCAT_LOG_ZERO;
        if (eff_pol.tail_mode == BOBCAT_TAIL_ANALYTIC) {
            const size_t info_mark = arena.mark();
            uint16_t *sys_cols    = arena.alloc_array<uint16_t>(spec->s_sent);
            int32_t  *d_err_rem   = arena.alloc_array<int32_t>(parent.n);
            int32_t  *d_clean_rem = arena.alloc_array<int32_t>(parent.n);
            uint64_t *d_eff_hard  = arena.alloc_array<uint64_t>(parent_words);
            uint16_t *d_eff_abs   = arena.alloc_array<uint16_t>(parent.n);
            uint8_t  *d_col_flags = arena.alloc_array<uint8_t>(parent.n);
            uint16_t *d_rem_par   = arena.alloc_array<uint16_t>(parent.n);
            if (sys_cols == nullptr || d_err_rem == nullptr || d_clean_rem == nullptr ||
                d_eff_hard == nullptr || d_eff_abs == nullptr || d_col_flags == nullptr ||
                d_rem_par == nullptr) {
                return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
            }
            const bool has_lin_crc =
                (spec->outer_kind == kOuterCrc14Ft8) ||
                (spec->outer_kind == kOuterCrc13Msk90) ||
                (spec->outer_kind == kOuterCrc24Fst) ||
                (spec->outer_kind == kOuterCrc16Datac);
            if (spec->graph_id == BOBCAT_LDPC_MSK80) {
                const uint8_t *co = get_msk80_colorder();
                for (uint32_t j = 0u; j < 80u; ++j) {
                    sys_cols[j] = co[48u + j];
                }
            } else {
                for (uint32_t j = 0u; j < spec->s_sent; ++j) {
                    sys_cols[j] = static_cast<uint16_t>(j);
                }
            }
            const int64_t bp_dual_floor_q8 = compute_ldpc_dual_reweight_q8(
                parent, spec->s_sent, bp_cw_words, chan_hard_words, chan_abs_q8,
                d_err_rem, d_clean_rem, d_eff_hard, d_eff_abs, nullptr, 2, spec);
            const int64_t bp_dual_base_hi = common_minus_prior_hi - bp_dual_floor_q8 * int64_t{256};

            bp_omitted_hi = compute_infoset_rival_bound_q16(
                sys_cols, spec->s_sent, bp_cw_words, d_eff_hard, d_eff_abs, bp_dual_base_hi);

            // Exact W == 1 single-systematic-flip scoring + W >= 2 disjoint-check DP across ALL 22 profiles:
            // - For linear-CRC profiles, 0 valid codewords exist at W == 1 on sys_cols[0..s_sent-1] (g_CRC(0) == 1).
            // - For dense_gen_rows profiles (IDs 2, 6, 7, 8 incl. TC512), row u of dense_gen_rows is the exact W == 1 difference.
            // - For Repeat-Accumulate profiles (IDs 9..22 up to n = 8192), 1 linear CSR pass computes all W == 1 disagreements!
            int64_t sys_w1_plus_ge2_hi = compute_disjoint_check_rival_bound_q16(
                parent, spec->s_sent, sys_cols, spec->s_sent, bp_cw_words,
                d_eff_hard, d_eff_abs, bp_dual_base_hi, /*min_flips=*/2u, d_col_flags, d_rem_par);
            bool w1_exact_ok = false;
            if (has_lin_crc && spec->graph_id != BOBCAT_LDPC_MSK80) {
                w1_exact_ok = true; // Zero valid outer-CRC codewords at systematic distance W == 1!
                if (parent.dense_gen_rows == nullptr) {
                    const size_t ra_m2 = arena.mark();
                    int32_t *fr_of = arena.alloc_array<int32_t>(spec->s_sent);
                    int32_t *nx_bk = arena.alloc_array<int32_t>(spec->s_sent);
                    int32_t *bk_hd = arena.alloc_array<int32_t>(parent.m);
                    if (fr_of != nullptr && nx_bk != nullptr && bk_hd != nullptr) {
                        const int64_t ra_ge2_hi = compute_ra_firstrow_wge2_bound_q16(
                            parent, spec->s_sent, bp_cw_words, d_eff_hard, d_eff_abs, bp_dual_base_hi,
                            fr_of, nx_bk, bk_hd);
                        if (ra_ge2_hi < sys_w1_plus_ge2_hi) {
                            sys_w1_plus_ge2_hi = ra_ge2_hi;
                        }
                    }
                    arena.rewind(ra_m2);
                }
            } else if (parent.dense_gen_rows != nullptr && spec->fixed_ones == 0u && spec->s_sent == parent.k) {
                // Note: for MSK80 (ID 2), dense_gen_rows row r flips systematic column sys_cols[r]
                uint8_t tmp_u8[16];
                uint64_t cw_try[16];
                if (parent_words <= 16u) {
                    w1_exact_ok = true;
                    for (uint32_t r = 0u; r < parent.k; ++r) {
                        const uint64_t *grow = parent.dense_gen_rows + static_cast<size_t>(r) * parent_words;
                        for (uint32_t w = 0u; w < parent_words; ++w) {
                            cw_try[w] = bp_cw_words[w] ^ grow[w];
                        }
                        if (spec->outer_kind != kOuterNone && !extract_and_verify_outer(*spec, fold_crc, cw_try, tmp_u8)) {
                            continue;
                        }
                        const int64_t dis_r = exact_parent_disagree_q8(
                            parent, spec->s_sent, cw_try, chan_hard_words, chan_abs_q8);
                        sys_w1_plus_ge2_hi = verify::logadd_hi_q16(
                            sys_w1_plus_ge2_hi, common_minus_prior_hi - dis_r * int64_t{256});
                    }
                }
            } else if (parent.dense_gen_rows == nullptr) {
                // Repeat-Accumulate exact first-row bucket W >= 2 DP + O(num_edges) prefix-sum W == 1 scorer!
                const size_t ra_mark = arena.mark();
                int32_t *fr_of = arena.alloc_array<int32_t>(spec->s_sent);
                int32_t *nx_bk = arena.alloc_array<int32_t>(spec->s_sent);
                int32_t *bk_hd = arena.alloc_array<int32_t>(parent.m);
                if (fr_of != nullptr && nx_bk != nullptr && bk_hd != nullptr) {
                    const int64_t ra_ge2_hi = compute_ra_firstrow_wge2_bound_q16(
                        parent, spec->s_sent, bp_cw_words, d_eff_hard, d_eff_abs, bp_dual_base_hi,
                        fr_of, nx_bk, bk_hd);
                    if (ra_ge2_hi < sys_w1_plus_ge2_hi) {
                        sys_w1_plus_ge2_hi = ra_ge2_hi;
                    }
                }
                arena.rewind(ra_mark);
                int64_t  *pref_p   = arena.alloc_array<int64_t>(parent.m + 1u);
                int64_t  *acc_p    = arena.alloc_array<int64_t>(spec->s_sent);
                uint32_t *tog_row  = arena.alloc_array<uint32_t>(spec->s_sent);
                uint8_t  *odd_st   = arena.alloc_array<uint8_t>(spec->s_sent);
                if (pref_p != nullptr && acc_p != nullptr && tog_row != nullptr && odd_st != nullptr) {
                    w1_exact_ok = true;
                    pref_p[0] = 0;
                    for (uint32_t r = 0u; r < parent.m; ++r) {
                        const uint32_t pcol = parent.k + r;
                        const bool match_ch = (get_bit_le64(bp_cw_words, pcol) == get_bit_le64(chan_hard_words, pcol));
                        const int64_t m_q8 = static_cast<int64_t>(chan_abs_q8[pcol]);
                        pref_p[r + 1u] = pref_p[r] + (match_ch ? m_q8 : -m_q8);
                    }
                    memset(acc_p, 0, static_cast<size_t>(spec->s_sent) * sizeof(int64_t));
                    memset(odd_st, 0, spec->s_sent);
                    for (uint32_t r = 0u; r < parent.m; ++r) {
                        const uint32_t e0 = parent.row_offsets[r];
                        const uint32_t e1 = parent.row_offsets[r + 1u];
                        for (uint32_t e = e0; e < e1; ++e) {
                            const uint32_t col = parent.check_cols[e];
                            if (col < spec->s_sent) {
                                if (odd_st[col] == 0u) {
                                    odd_st[col] = 1u;
                                    tog_row[col] = r;
                                } else {
                                    odd_st[col] = 0u;
                                    acc_p[col] += (pref_p[r] - pref_p[tog_row[col]]);
                                }
                            }
                        }
                    }
                    for (uint32_t u = 0u; u < spec->s_sent; ++u) {
                        if (odd_st[u] != 0u) {
                            acc_p[u] += (pref_p[parent.m] - pref_p[tog_row[u]]);
                        }
                        const bool match_u = (get_bit_le64(bp_cw_words, u) == get_bit_le64(chan_hard_words, u));
                        const int64_t du = match_u ? static_cast<int64_t>(chan_abs_q8[u]) : -static_cast<int64_t>(chan_abs_q8[u]);
                        const int64_t dis_u = bp_dis_q8 + du + acc_p[u];
                        sys_w1_plus_ge2_hi = verify::logadd_hi_q16(
                            sys_w1_plus_ge2_hi, common_minus_prior_hi - dis_u * int64_t{256});
                    }
                }
                arena.rewind(ra_mark);
            }
            if (w1_exact_ok && sys_w1_plus_ge2_hi < bp_omitted_hi) {
                bp_omitted_hi = sys_w1_plus_ge2_hi;
            }

            // For short codes (n <= 256, fixed_ones == 0), tighten Look 1 via folded outer+inner MRIP basis + exact W == 1
            const int64_t null_term = static_cast<int64_t>(eff_pol.log_h0_h1_q16) - eff_ref_lo;
            const int64_t denom_sys = verify::logadd_hi_q16(null_term, bp_omitted_hi);
            const int64_t odds_req  = static_cast<int64_t>(eff_pol.odds_bits) * int64_t{65536};
            if ((bp_lo - denom_sys) < odds_req && parent.n <= 256u && spec->fixed_ones == 0u) {
                uint64_t *r4 = arena.alloc_array<uint64_t>(static_cast<size_t>(parent.k) * 4u);
                uint16_t *co = arena.alloc_array<uint16_t>(parent.n);
                uint16_t *at = arena.alloc_array<uint16_t>(parent.n);
                uint16_t *pc = arena.alloc_array<uint16_t>(parent.k);
                uint16_t *nc = arena.alloc_array<uint16_t>(parent.n);
                if (r4 != nullptr && co != nullptr && at != nullptr && pc != nullptr && nc != nullptr) {
                    const uint32_t k_g = build_analytic_code_rows_256(*spec, parent, fold_crc, r4);
                    sort_columns_by_posterior_abs(var_tot, chan_hard_words, chan_abs_q8, parent.n, at, co);
                    const uint32_t k_eff = ltbl->gauss_jordan_rref_256(k_g, parent.n, co, r4, pc, nc);
                    if (k_eff == k_g) {
                        int64_t mrip_hi = compute_disjoint_check_rival_bound_q16(
                            parent, spec->s_sent, pc, k_eff, bp_cw_words,
                            d_eff_hard, d_eff_abs, bp_dual_base_hi, /*min_flips=*/2u, d_col_flags, d_rem_par);
                        uint8_t tmp_u[16];
                        for (uint32_t r = 0u; r < k_eff; ++r) {
                            uint64_t cw_r[4] = {
                                ((parent_words > 0u) ? bp_cw_words[0] : 0ULL) ^ r4[4u * r + 0u],
                                ((parent_words > 1u) ? bp_cw_words[1] : 0ULL) ^ r4[4u * r + 1u],
                                ((parent_words > 2u) ? bp_cw_words[2] : 0ULL) ^ r4[4u * r + 2u],
                                ((parent_words > 3u) ? bp_cw_words[3] : 0ULL) ^ r4[4u * r + 3u],
                            };
                            if (!(fold_crc || spec->outer_kind != kOuterNone) ||
                                extract_and_verify_outer(*spec, fold_crc, cw_r, tmp_u)) {
                                const int64_t dis_r = exact_parent_disagree_q8(
                                    parent, spec->s_sent, cw_r, chan_hard_words, chan_abs_q8);
                                mrip_hi = verify::logadd_hi_q16(mrip_hi, common_minus_prior_hi - dis_r * int64_t{256});
                            }
                        }
                        if (mrip_hi < bp_omitted_hi) {
                            bp_omitted_hi = mrip_hi;
                        }
                        if (p->order == 0u &&
                            (bp_lo - verify::logadd_hi_q16(null_term, bp_omitted_hi)) < odds_req &&
                            (parent.n - k_eff) <= 192u && k_eff <= 256u) {
                            // Reverse (r4, pc) so pc[0] is weakest pivot (matching compute_disjoint_check_osd3_unvisited_q16)
                            for (uint32_t ia = 0u, ib = k_eff - 1u; ia < ib; ++ia, --ib) {
                                const uint16_t tc = pc[ia];
                                pc[ia] = pc[ib];
                                pc[ib] = tc;
                                for (uint32_t l = 0u; l < 4u; ++l) {
                                    const uint64_t tw = r4[4u * ia + l];
                                    r4[4u * ia + l] = r4[4u * ib + l];
                                    r4[4u * ib + l] = tw;
                                }
                            }
                            uint64_t *b_gnp  = arena.alloc_array<uint64_t>(3u * 256u);
                            uint8_t  *b_llo  = arena.alloc_array<uint8_t>(48u * 16u);
                            uint8_t  *b_lmid = arena.alloc_array<uint8_t>(48u * 16u);
                            uint8_t  *b_ltop = arena.alloc_array<uint8_t>(48u * 16u);
                            uint64_t *b_bw   = arena.alloc_array<uint64_t>(3u * 16u);
                            uint32_t *b_pdis = arena.alloc_array<uint32_t>(16u);
                            uint32_t *b_odis = arena.alloc_array<uint32_t>(16u);
                            uint8_t  *b_xp   = arena.alloc_array<uint8_t>(128u);
                            int32_t  *b_pdlt = arena.alloc_array<int32_t>(k_eff);
                            uint8_t  *b_prot = arena.alloc_array<uint8_t>(512u);
                            if (b_gnp != nullptr && b_llo != nullptr && b_lmid != nullptr && b_ltop != nullptr &&
                                b_bw != nullptr && b_pdis != nullptr && b_odis != nullptr && b_xp != nullptr &&
                                b_pdlt != nullptr && b_prot != nullptr) {
                                memset(b_prot, 0, 512u);
                                for (uint32_t i = 0u; i < k_eff; ++i) b_prot[pc[i]] = 1u;
                                const uint32_t m3_cap = (k_eff < 32u) ? k_eff : 32u;
                                static constexpr int32_t kKeepQ[3] = { 3, 2, 4 };
                                int64_t best_u3_hi = int64_t{1} << 60;
                                for (uint32_t qi = 0u; qi < 3u; ++qi) {
                                    const int64_t df_q8 = compute_ldpc_dual_reweight_q8(
                                        parent, spec->s_sent, bp_cw_words, chan_hard_words, chan_abs_q8,
                                        d_err_rem, d_clean_rem, d_eff_hard, d_eff_abs, b_prot, kKeepQ[qi], spec);
                                    const int64_t db_hi = common_minus_prior_hi - df_q8 * int64_t{256};
                                    const int64_t u_hi = compute_disjoint_check_osd3_unvisited_q16(
                                        parent, spec->s_sent, pc, k_eff, bp_cw_words,
                                        d_eff_hard, d_eff_abs, db_hi, d_col_flags, d_rem_par, m3_cap);
                                    if (u_hi < best_u3_hi) best_u3_hi = u_hi;
                                }
                                const uint32_t m_np = parent.n - k_eff;
                                const uint32_t np_w = (m_np == 0u) ? 1u : ((m_np + 63u) >> 6u);
                                ltbl->osd_prep_gnp_luts(r4, k_eff, nc, m_np, chan_abs_q8, b_gnp, b_llo, b_lmid, b_ltop);
                                int32_t base_p = 0;
                                for (uint32_t i = 0u; i < k_eff; ++i) {
                                    const uint16_t pcol = pc[i];
                                    const int32_t cm = static_cast<int32_t>(chan_abs_q8[pcol]);
                                    if (get_bit_le64(bp_cw_words, pcol) == get_bit_le64(chan_hard_words, pcol)) {
                                        b_pdlt[i] = cm;
                                    } else {
                                        base_p += cm;
                                        b_pdlt[i] = -cm;
                                    }
                                }
                                const uint64_t wd4[4] = {
                                    bp_cw_words[0] ^ chan_hard_words[0],
                                    (parent_words > 1u) ? (bp_cw_words[1] ^ chan_hard_words[1]) : 0ULL,
                                    (parent_words > 2u) ? (bp_cw_words[2] ^ chan_hard_words[2]) : 0ULL,
                                    (parent_words > 3u) ? (bp_cw_words[3] ^ chan_hard_words[3]) : 0ULL,
                                };
                                uint64_t wd_np[3] = { 0ULL, 0ULL, 0ULL };
                                for (uint32_t b = 0u; b < m_np; ++b) {
                                    if (get_bit_le64(wd4, nc[b]) != 0u) {
                                        wd_np[b >> 6u] |= (uint64_t{1} << (b & 63u));
                                    }
                                }
                                const bool check_hash_outer = (spec->outer_kind == kOuterHash8Msk80);
                                uint32_t b_meta[16];
                                LogAddHiTree b_tree;
                                uint32_t bc = 0u;
                                auto flush_b = [&]() noexcept {
                                    if (bc == 0u) return;
                                    for (uint32_t c = bc; c < 16u; ++c) {
                                        for (uint32_t w = 0u; w < np_w; ++w) b_bw[w * 16u + c] = 0ULL;
                                        b_pdis[c] = 0u;
                                    }
                                    ltbl->tep_score_batch16(b_bw, np_w, b_llo, b_lmid, b_ltop, b_pdis, b_xp, b_odis);
                                    uint8_t tu8[16];
                                    for (uint32_t c = 0u; c < bc; ++c) {
                                        if (check_hash_outer) {
                                            uint64_t cwc[4] = {
                                                bp_cw_words[0],
                                                (parent_words > 1u) ? bp_cw_words[1] : 0ULL,
                                                (parent_words > 2u) ? bp_cw_words[2] : 0ULL,
                                                (parent_words > 3u) ? bp_cw_words[3] : 0ULL,
                                            };
                                            const uint32_t mt = b_meta[c];
                                            const uint32_t wt = mt & 0xFu;
                                            for (uint32_t f = 0u; f < wt; ++f) {
                                                const uint32_t ri = (wt == 4u) ? ((mt >> (4u + 7u * f)) & 0x7Fu) : ((mt >> (8u * (f + 1u))) & 0xFFu);
                                                for (uint32_t l = 0u; l < 4u; ++l) cwc[l] ^= r4[4u * ri + l];
                                            }
                                            if (!extract_and_verify_outer(*spec, fold_crc, cwc, tu8)) continue;
                                        }
                                        b_tree.push(common_minus_prior_hi - static_cast<int64_t>(b_odis[c]) * int64_t{256});
                                    }
                                    bc = 0u;
                                };
                                auto push_b = [&](uint64_t n0, uint64_t n1, uint64_t n2, int32_t pcost, uint32_t mt) noexcept {
                                    b_bw[0u * 16u + bc] = n0;
                                    if (np_w > 1u) b_bw[1u * 16u + bc] = n1;
                                    if (np_w > 2u) b_bw[2u * 16u + bc] = n2;
                                    b_pdis[bc] = static_cast<uint32_t>(pcost > 0 ? pcost : 0);
                                    b_meta[bc] = mt;
                                    if (++bc == 16u) flush_b();
                                };
                                for (uint32_t i = 0u; i < k_eff; ++i) {
                                    push_b(wd_np[0] ^ b_gnp[0u * 256u + i],
                                           wd_np[1] ^ b_gnp[1u * 256u + i],
                                           wd_np[2] ^ b_gnp[2u * 256u + i],
                                           base_p + b_pdlt[i],
                                           1u | (i << 8u));
                                }
                                for (uint32_t j = 1u; j < k_eff; ++j) {
                                    const uint64_t j0 = wd_np[0] ^ b_gnp[0u * 256u + j];
                                    const uint64_t j1 = wd_np[1] ^ b_gnp[1u * 256u + j];
                                    const uint64_t j2 = wd_np[2] ^ b_gnp[2u * 256u + j];
                                    const int32_t cj = base_p + b_pdlt[j];
                                    for (uint32_t i = 0u; i < j; ++i) {
                                        push_b(j0 ^ b_gnp[0u * 256u + i],
                                               j1 ^ b_gnp[1u * 256u + i],
                                               j2 ^ b_gnp[2u * 256u + i],
                                               cj + b_pdlt[i],
                                               2u | (i << 8u) | (j << 16u));
                                    }
                                }
                                for (uint32_t k = 2u; k < m3_cap; ++k) {
                                    const uint64_t k0 = wd_np[0] ^ b_gnp[0u * 256u + k];
                                    const uint64_t k1 = wd_np[1] ^ b_gnp[1u * 256u + k];
                                    const uint64_t k2 = wd_np[2] ^ b_gnp[2u * 256u + k];
                                    const int32_t ck = base_p + b_pdlt[k];
                                    for (uint32_t j = 1u; j < k; ++j) {
                                        const uint64_t kj0 = k0 ^ b_gnp[0u * 256u + j];
                                        const uint64_t kj1 = k1 ^ b_gnp[1u * 256u + j];
                                        const uint64_t kj2 = k2 ^ b_gnp[2u * 256u + j];
                                        const int32_t ckj = ck + b_pdlt[j];
                                        for (uint32_t i = 0u; i < j; ++i) {
                                            push_b(kj0 ^ b_gnp[0u * 256u + i],
                                                   kj1 ^ b_gnp[1u * 256u + i],
                                                   kj2 ^ b_gnp[2u * 256u + i],
                                                   ckj + b_pdlt[i],
                                                   3u | (i << 8u) | (j << 16u) | (k << 24u));
                                        }
                                    }
                                }
                                flush_b();
                                const int64_t w3_tot_hi = verify::logadd_hi_q16(b_tree.value(), best_u3_hi);
                                if (w3_tot_hi < bp_omitted_hi) {
                                    bp_omitted_hi = w3_tot_hi;
                                }
                                const int64_t b_tree_hi_3a = b_tree.value();
                                if ((bp_lo - verify::logadd_hi_q16(null_term, bp_omitted_hi)) < odds_req &&
                                    (b_tree_hi_3a == BOBCAT_LOG_ZERO || (bp_lo - b_tree_hi_3a) >= odds_req)) {
                                    for (uint32_t k = m3_cap; k < k_eff; ++k) {
                                        const uint64_t k0 = wd_np[0] ^ b_gnp[0u * 256u + k];
                                        const uint64_t k1 = wd_np[1] ^ b_gnp[1u * 256u + k];
                                        const uint64_t k2 = wd_np[2] ^ b_gnp[2u * 256u + k];
                                        const int32_t ck = base_p + b_pdlt[k];
                                        for (uint32_t j = 1u; j < k; ++j) {
                                            const uint64_t kj0 = k0 ^ b_gnp[0u * 256u + j];
                                            const uint64_t kj1 = k1 ^ b_gnp[1u * 256u + j];
                                            const uint64_t kj2 = k2 ^ b_gnp[2u * 256u + j];
                                            const int32_t ckj = ck + b_pdlt[j];
                                            for (uint32_t i = 0u; i < j; ++i) {
                                                push_b(kj0 ^ b_gnp[0u * 256u + i],
                                                       kj1 ^ b_gnp[1u * 256u + i],
                                                       kj2 ^ b_gnp[2u * 256u + i],
                                                       ckj + b_pdlt[i],
                                                       3u | (i << 8u) | (j << 16u) | (k << 24u));
                                            }
                                        }
                                    }
                                    flush_b();
                                    uint32_t *b_abs32 = arena.alloc_array<uint32_t>(512u);
                                    uint32_t *b_rem32 = arena.alloc_array<uint32_t>(512u);
                                    int64_t  *b_dpk9  = arena.alloc_array<int64_t>(13u * 512u);
                                    const int64_t b_tree_hi_3b = b_tree.value();
                                    if ((b_tree_hi_3b == BOBCAT_LOG_ZERO || (bp_lo - b_tree_hi_3b) >= odds_req) &&
                                        b_abs32 != nullptr && b_rem32 != nullptr && b_dpk9 != nullptr) {
                                        for (uint32_t i = 1u; i < k_eff; ++i) {
                                            const uint16_t pc_k = pc[i];
                                            const uint16_t cm_k = chan_abs_q8[pc_k];
                                            const uint64_t rw0 = r4[4u * i + 0u];
                                            const uint64_t rw1 = r4[4u * i + 1u];
                                            const uint64_t rw2 = r4[4u * i + 2u];
                                            const uint64_t rw3 = r4[4u * i + 3u];
                                            uint32_t pos = i;
                                            while (pos > 0u && chan_abs_q8[pc[pos - 1u]] > cm_k) {
                                                pc[pos] = pc[pos - 1u];
                                                r4[4u * pos + 0u] = r4[4u * (pos - 1u) + 0u];
                                                r4[4u * pos + 1u] = r4[4u * (pos - 1u) + 1u];
                                                r4[4u * pos + 2u] = r4[4u * (pos - 1u) + 2u];
                                                r4[4u * pos + 3u] = r4[4u * (pos - 1u) + 3u];
                                                --pos;
                                            }
                                            pc[pos] = pc_k;
                                            r4[4u * pos + 0u] = rw0;
                                            r4[4u * pos + 1u] = rw1;
                                            r4[4u * pos + 2u] = rw2;
                                            r4[4u * pos + 3u] = rw3;
                                        }
                                        ltbl->osd_prep_gnp_luts(r4, k_eff, nc, m_np, chan_abs_q8, b_gnp, b_llo, b_lmid, b_ltop);
                                        base_p = 0;
                                        for (uint32_t i = 0u; i < k_eff; ++i) {
                                            const uint16_t pcol = pc[i];
                                            const int32_t cm = static_cast<int32_t>(chan_abs_q8[pcol]);
                                            if (get_bit_le64(bp_cw_words, pcol) == get_bit_le64(chan_hard_words, pcol)) {
                                                b_pdlt[i] = cm;
                                            } else {
                                                base_p += cm;
                                                b_pdlt[i] = -cm;
                                            }
                                        }
                                        const uint32_t m4_b = (k_eff < 36u) ? k_eff : 36u;
                                        for (uint32_t q = 3u; q < m4_b; ++q) {
                                            const uint64_t q0 = wd_np[0] ^ b_gnp[0u * 256u + q];
                                            const uint64_t q1 = wd_np[1] ^ b_gnp[1u * 256u + q];
                                            const uint64_t q2 = wd_np[2] ^ b_gnp[2u * 256u + q];
                                            const int32_t cq = base_p + b_pdlt[q];
                                            for (uint32_t k = 2u; k < q; ++k) {
                                                const uint64_t qk0 = q0 ^ b_gnp[0u * 256u + k];
                                                const uint64_t qk1 = q1 ^ b_gnp[1u * 256u + k];
                                                const uint64_t qk2 = q2 ^ b_gnp[2u * 256u + k];
                                                const int32_t cqk = cq + b_pdlt[k];
                                                for (uint32_t j = 1u; j < k; ++j) {
                                                    const uint64_t qkj0 = qk0 ^ b_gnp[0u * 256u + j];
                                                    const uint64_t qkj1 = qk1 ^ b_gnp[1u * 256u + j];
                                                    const uint64_t qkj2 = qk2 ^ b_gnp[2u * 256u + j];
                                                    const int32_t cqkj = cqk + b_pdlt[j];
                                                    for (uint32_t i = 0u; i < j; ++i) {
                                                        push_b(qkj0 ^ b_gnp[0u * 256u + i],
                                                               qkj1 ^ b_gnp[1u * 256u + i],
                                                               qkj2 ^ b_gnp[2u * 256u + i],
                                                               cqkj + b_pdlt[i],
                                                               4u | (i << 4u) | (j << 11u) | (k << 18u) | (q << 25u));
                                                    }
                                                }
                                            }
                                        }
                                        flush_b();
                                        const int64_t b_tree_hi_4 = b_tree.value();
                                        if (b_tree_hi_4 == BOBCAT_LOG_ZERO || (bp_lo - b_tree_hi_4) >= odds_req) {
                                            int64_t best_u4_hi = int64_t{1} << 60;
                                            static constexpr int32_t kExtQ[4] = { 0, 2, 3, 4 };
                                            for (uint32_t qi = 0u; qi < 4u; ++qi) {
                                                const int64_t df_q8 = compute_ldpc_dual_reweight_q8(
                                                    parent, spec->s_sent, bp_cw_words, chan_hard_words, chan_abs_q8,
                                                    d_err_rem, d_clean_rem, d_eff_hard, d_eff_abs,
                                                    (kExtQ[qi] == 0) ? nullptr : b_prot, kExtQ[qi], spec);
                                                const int64_t db_hi = common_minus_prior_hi - df_q8 * int64_t{256};
                                                for (uint32_t c = 0u; c < parent.n; ++c) b_abs32[c] = d_eff_abs[c];
                                                const int64_t u4_hi = compute_disjoint_check_osd4_unvisited_q16(
                                                    parent, spec->s_sent, pc, k_eff, bp_cw_words,
                                                    d_eff_hard, b_abs32, db_hi, d_col_flags, b_rem32, m4_b, spec, r4, 0u, 0u, b_dpk9, 7u);
                                                if (u4_hi < best_u4_hi) best_u4_hi = u4_hi;
                                            }
                                            const int64_t w4_tot_hi = verify::logadd_hi_q16(b_tree.value(), best_u4_hi);
                                            if (w4_tot_hi < bp_omitted_hi) {
                                                bp_omitted_hi = w4_tot_hi;
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            arena.rewind(info_mark);
        }

        bobcat_candidate_t bp_cand{};
        bp_cand.log_mass_lo   = bp_lo;
        bp_cand.log_mass_hi   = bp_hi;
        bp_cand.index         = 0u;
        bp_cand.checked       = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE | outer_check_bit | sync_checked_bit;
        bp_cand.failed        = sync_failed_bit;
        bp_cand.residual_rank = eff_residual_rank;

        bobcat_evidence_t bp_ev{};
        bp_ev.flags        = base_ev_flags;
        bp_ev.omitted_hi   = bp_omitted_hi;
        bp_ev.reference_lo = eff_ref_lo;

        size_t req_vws1 = 0u;
        st = bobcat_verify_workspace_bytes(1u, &req_vws1);
        if (st != BOBCAT_OK) {
            return st;
        }
        st = verify::evaluate_candidates(
            *core_tbl, eff_pol, bp_ev, &bp_cand, 1u, { verify_ws, req_vws1 }, &vr1,
            verify::with_rx_widths(verify::make_ldpc_hf_cell_tag(*p), *rx),
            static_cast<uint32_t>(rx->reference.count));
        if (st != BOBCAT_OK) {
            return st;
        }

        if (vr1.accepted == 1u && vr1.winner == 0u) {
            const uint32_t corr = count_wire_differences(bp_wire_words, llrs_q8, spec->n_wire);
            bobcat_soft_result_t staged_rep{};
            staged_rep.verify        = vr1;
            staged_rep.best_metric   = bp_dis_q8;
            staged_rep.second_metric = INT64_MAX;
            staged_rep.kind          = (corr == 0u) ? BOBCAT_ORIGINAL_VALID : BOBCAT_SOFT_LIST_CONFIRMED;
            staged_rep.corrected     = corr;
            staged_rep.iterations    = bp_iters_run;
            staged_rep.trials        = 1u;

            const uint32_t ptag = kProfileTagLdpcBase | static_cast<uint32_t>(spec->graph_id);
            const uint32_t gen  = (bp_iters_run << 8u) | 1u;
            VerifiedTicket ticket{};
            if (!VerifiedTicket::issue(&ticket, bp_user_msb, u_bytes, ptag, gen, vr1)) {
                return fail_ldpc_soft_diag(
                    workspace, BOBCAT_ERR_REJECTED_UNVERIFIED, &vr1, bp_dis_q8, INT64_MAX, bp_iters_run, 1u);
            }
            st = ticket.commit_soft(data, bp_user_msb, u_bytes, ptag, gen, staged_rep, report);
            if (st == BOBCAT_OK) {
                clear_workspace_diag(workspace);
            }
            return st;
        }
    }

    // If BP-only (order == 0), route failure cleanly through evaluate_candidates (if !bp_found) and reject
    if (p->order == 0u) {
        if (!bp_found) {
            bobcat_candidate_t fail_cand{};
            fail_cand.log_mass_lo   = true_c_minus_p_lo;
            fail_cand.log_mass_hi   = true_c_minus_p_hi;
            fail_cand.index         = 0u;
            fail_cand.checked       = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE | outer_check_bit | sync_checked_bit;
            fail_cand.failed        = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
            fail_cand.residual_rank = 0u;

            bobcat_evidence_t fail_ev{};
            fail_ev.flags        = base_ev_flags;
            fail_ev.omitted_hi   = (eff_pol.tail_mode == BOBCAT_TAIL_ANALYTIC)
                ? (orig_common_hi + unused_zero_dis * int64_t{256})
                : BOBCAT_LOG_ZERO;
            fail_ev.reference_lo = eff_ref_lo;

            size_t req_vws1 = 0u;
            st = bobcat_verify_workspace_bytes(1u, &req_vws1);
            if (st != BOBCAT_OK) {
                return st;
            }
            bobcat_verify_result_t vr_fail{};
            st = verify::evaluate_candidates(
                *core_tbl, eff_pol, fail_ev, &fail_cand, 1u, { verify_ws, req_vws1 }, &vr_fail,
                verify::with_rx_widths(verify::make_ldpc_hf_cell_tag(*p), *rx),
                static_cast<uint32_t>(rx->reference.count));
            if (st != BOBCAT_OK) {
                return st;
            }
            return fail_ldpc_soft_diag(
                workspace, BOBCAT_ERR_UNCORRECTABLE, &vr_fail, INT64_MAX, INT64_MAX, bp_iters_run, 0u);
        }
        return fail_ldpc_soft_diag(
            workspace, BOBCAT_ERR_REJECTED_UNVERIFIED, &vr1, bp_dis_q8, INT64_MAX, bp_iters_run, 1u);
    }

    // -------------------------------------------------------------------------
    // Step 3 (Look 2): MRIP Ordered Statistics Rescue (OSD-1..3, n <= 256)
    // -------------------------------------------------------------------------
    const uint32_t k_rows = fold_crc ? 77u : parent.k;
    const uint32_t n_cols = parent.n; // For all OSD profiles (max_order >= 1), fixed_ones == 0 && n_cols == n_wire <= 256

    uint64_t *rows_4w        = arena.alloc_array<uint64_t>(static_cast<size_t>(k_rows) * 4u);
    uint64_t *g_np           = arena.alloc_array<uint64_t>(3u * 256u);
    uint32_t *row_crc        = arena.alloc_array<uint32_t>(k_rows);
    uint64_t *row_sys_lo     = arena.alloc_array<uint64_t>(k_rows);
    uint16_t *row_sys_hi     = arena.alloc_array<uint16_t>(k_rows);
    uint16_t *col_order      = arena.alloc_array<uint16_t>(n_cols);
    uint16_t *abs_tot        = arena.alloc_array<uint16_t>(n_cols);
    uint16_t *piv_cols       = arena.alloc_array<uint16_t>(k_rows);
    uint16_t *nonpiv_cols    = arena.alloc_array<uint16_t>(n_cols);
    uint16_t *piv_abs        = arena.alloc_array<uint16_t>(k_rows);
    int32_t  *piv_delta      = arena.alloc_array<int32_t>(k_rows);
    uint8_t  *lut_lo         = arena.alloc_array<uint8_t>(48u * 16u);
    uint8_t  *lut_mid        = arena.alloc_array<uint8_t>(48u * 16u);
    uint8_t  *lut_top        = arena.alloc_array<uint8_t>(48u * 16u);
    uint64_t *batch_words    = arena.alloc_array<uint64_t>(3u * 16u);
    uint32_t *batch_piv_dis  = arena.alloc_array<uint32_t>(16u);
    uint32_t *batch_out_dis  = arena.alloc_array<uint32_t>(16u);
    uint32_t *batch_meta      = arena.alloc_array<uint32_t>(16u);
    uint64_t *deep_batch_meta = arena.alloc_array<uint64_t>(16u);
    uint8_t  *xpose_scratch  = arena.alloc_array<uint8_t>(128u);
    OsdShortEntry *shortlist = arena.alloc_array<OsdShortEntry>(BOBCAT_MAX_CANDIDATES);
    bobcat_candidate_t *cand_list = arena.alloc_array<bobcat_candidate_t>(BOBCAT_MAX_CANDIDATES);

    if (rows_4w == nullptr || g_np == nullptr || row_crc == nullptr || row_sys_lo == nullptr || row_sys_hi == nullptr ||
        col_order == nullptr || abs_tot == nullptr || piv_cols == nullptr ||
        nonpiv_cols == nullptr || piv_abs == nullptr || piv_delta == nullptr || lut_lo == nullptr ||
        lut_mid == nullptr || lut_top == nullptr || batch_words == nullptr ||
        batch_piv_dis == nullptr || batch_out_dis == nullptr || batch_meta == nullptr ||
        deep_batch_meta == nullptr ||
        xpose_scratch == nullptr || shortlist == nullptr || cand_list == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    memset(rows_4w, 0, static_cast<size_t>(k_rows) * 32u);
    if (fold_crc) {
        const uint64_t *fg = get_ft8_folded_gen_rows();
        for (uint32_t r = 0u; r < 77u; ++r) {
            rows_4w[4u * r + 0u] = fg[3u * r + 0u];
            rows_4w[4u * r + 1u] = fg[3u * r + 1u];
            rows_4w[4u * r + 2u] = fg[3u * r + 2u];
        }
    } else if (parent.dense_gen_rows != nullptr) {
        for (uint32_t r = 0u; r < k_rows; ++r) {
            for (uint32_t l = 0u; l < parent_words; ++l) {
                rows_4w[4u * r + l] = parent.dense_gen_rows[r * parent_words + l];
            }
        }
    } else if (const uint64_t *ra4 = get_ra_osd_gen_rows_4w(spec->parent_id); ra4 != nullptr) {
        memcpy(rows_4w, ra4, static_cast<size_t>(k_rows) * 32u);
    } else {
        // IDs 9, 10, 11, 17: Build systematic RA generator via 64x64 bit-matrix transpose
        uint64_t col_m0[256] = { 0ULL };
        uint64_t col_m1[256] = { 0ULL };
        for (uint32_t u = 0u; u < k_rows; ++u) {
            if (u < 64u) col_m0[u] = (uint64_t{1} << u);
            else         col_m1[u] = (uint64_t{1} << (u - 64u));
        }
        uint64_t acc0 = 0ULL;
        uint64_t acc1 = 0ULL;
        for (uint32_t t = 0u; t < parent.m; ++t) {
            for (uint32_t e = parent.row_offsets[t]; e < parent.row_offsets[t + 1u]; ++e) {
                const uint32_t col = parent.check_cols[e];
                if (col < k_rows) {
                    if (col < 64u) acc0 ^= (uint64_t{1} << col);
                    else           acc1 ^= (uint64_t{1} << (col - 64u));
                }
            }
            col_m0[k_rows + t] = acc0;
            col_m1[k_rows + t] = acc1;
        }
        const uint32_t n_words_ra = (n_cols + 63u) >> 6u;
        const uint32_t u0_cnt = (k_rows < 64u) ? k_rows : 64u;
        for (uint32_t pw = 0u; pw < n_words_ra; ++pw) {
            transpose_64x64_bits(col_m0 + 64u * pw);
            for (uint32_t u = 0u; u < u0_cnt; ++u) {
                rows_4w[4u * u + pw] = col_m0[64u * pw + u];
            }
            if (k_rows > 64u) {
                transpose_64x64_bits(col_m1 + 64u * pw);
                for (uint32_t u = 64u; u < k_rows; ++u) {
                    rows_4w[4u * u + pw] = col_m1[64u * pw + (u - 64u)];
                }
            }
        }
    }

    const bool use_pure_chan_mrip = (spec->full_order3 != 0u && p->order >= 3u);
    sort_columns_by_posterior_abs(
        use_pure_chan_mrip ? nullptr : var_tot, chan_hard_words, chan_abs_q8, n_cols, abs_tot, col_order);
    const uint32_t k_eff = ltbl->gauss_jordan_rref_256(
        k_rows, n_cols, col_order, rows_4w, piv_cols, nonpiv_cols);
    if (k_eff != k_rows) {
        return BOBCAT_ERR_INTERNAL;
    }

    // Reverse pivot order so index 0 is WEAKEST pivot and k_eff - 1 is STRONGEST pivot
    for (uint32_t i = 0u, j = k_eff - 1u; i < j; ++i, --j) {
        const uint16_t tc = piv_cols[i];
        piv_cols[i] = piv_cols[j];
        piv_cols[j] = tc;
        for (uint32_t l = 0u; l < 4u; ++l) {
            const uint64_t tw = rows_4w[4u * i + l];
            rows_4w[4u * i + l] = rows_4w[4u * j + l];
            rows_4w[4u * j + l] = tw;
        }
    }

    // BP-OSD center codeword c_0 from final BP posterior hard decisions on piv_cols,
    // while scoring 100% strictly against original channel LLRs (chan_hard_words & chan_abs_q8)!
    uint64_t c0_4w[4] = { 0ULL, 0ULL, 0ULL, 0ULL };
    int32_t base_piv_cost = 0;
    bool c0_piv_matches_chan = true;
    for (uint32_t i = 0u; i < k_eff; ++i) {
        const uint16_t pcol = piv_cols[i];
        const uint16_t ch_m = chan_abs_q8[pcol];
        piv_abs[i] = ch_m;
        const uint32_t ch_bit = get_bit_le64(chan_hard_words, pcol);
        const int32_t  ch_s   = (ch_bit != 0u) ? -static_cast<int32_t>(ch_m) : static_cast<int32_t>(ch_m);
        const uint32_t bp_bit = use_pure_chan_mrip ? ch_bit : (((ch_s + 8 * static_cast<int32_t>(var_tot[pcol])) < 0) ? 1u : 0u);
        if (bp_bit != 0u) {
            c0_4w[0] ^= rows_4w[4u * i + 0u];
            c0_4w[1] ^= rows_4w[4u * i + 1u];
            c0_4w[2] ^= rows_4w[4u * i + 2u];
            c0_4w[3] ^= rows_4w[4u * i + 3u];
        }
        if (bp_bit == ch_bit) {
            piv_delta[i] = static_cast<int32_t>(ch_m);
        } else {
            base_piv_cost += static_cast<int32_t>(ch_m);
            piv_delta[i] = -static_cast<int32_t>(ch_m);
            c0_piv_matches_chan = false;
        }
    }

    const uint32_t m_np = n_cols - k_eff;
    const uint32_t num_np_words = (m_np == 0u) ? 1u : ((m_np + 63u) >> 6u);

    uint64_t d0_4w[4] = {
        c0_4w[0] ^ chan_hard_words[0],
        (parent_words > 1u) ? (c0_4w[1] ^ chan_hard_words[1]) : 0ULL,
        (parent_words > 2u) ? (c0_4w[2] ^ chan_hard_words[2]) : 0ULL,
        (parent_words > 3u) ? (c0_4w[3] ^ chan_hard_words[3]) : 0ULL,
    };

    uint64_t d0_np[3] = { 0ULL, 0ULL, 0ULL };
    for (uint32_t b = 0u; b < m_np; ++b) {
        const uint16_t np_col = nonpiv_cols[b];
        if (get_bit_le64(d0_4w, np_col) != 0u) {
            d0_np[b >> 6u] |= (uint64_t{1} << (b & 63u));
        }
    }

    ltbl->osd_prep_gnp_luts(
        rows_4w, k_eff, nonpiv_cols, m_np, chan_abs_q8, g_np, lut_lo, lut_mid, lut_top);

    // Linear / affine outer-CRC fast pre-filter for IDs 1 (unfolded), 3, 4, 5, 17
    const bool use_linear_crc_filter =
        !fold_crc &&
        (spec->outer_kind == kOuterCrc14Ft8 ||
         spec->outer_kind == kOuterCrc13Msk90 ||
         spec->outer_kind == kOuterCrc24Fst ||
         spec->outer_kind == kOuterCrc16Datac);

    uint32_t c0_crc = 0u;
    if (use_linear_crc_filter) {
        c0_crc = compute_linear_crc_syndrome_le64(*spec, c0_4w, /*is_homogeneous_row=*/false);
        for (uint32_t i = 0u; i < k_eff; ++i) {
            row_crc[i] = compute_linear_crc_syndrome_le64(
                *spec, rows_4w + 4u * i, /*is_homogeneous_row=*/true);
        }
    }

    const bool is_msk80_filter  = (!fold_crc && spec->outer_kind == kOuterHash8Msk80);
    const bool use_sys10_filter = is_msk80_filter || fold_crc;
    uint64_t c0_sys_lo = 0ULL;
    uint16_t c0_sys_hi = 0u;
    if (use_sys10_filter) {
        pack_sys10_for_filter(*spec, c0_4w, &c0_sys_lo, &c0_sys_hi);
        for (uint32_t i = 0u; i < k_eff; ++i) {
            pack_sys10_for_filter(*spec, rows_4w + 4u * i, &row_sys_lo[i], &row_sys_hi[i]);
        }
    }

    OsdHeapState hs{};
    hs.entries               = shortlist;
    hs.len                   = 0u;
    hs.evicted_hi            = BOBCAT_LOG_ZERO;
    hs.common_minus_prior_hi = common_minus_prior_hi;
    hs.tail_analytic         = (eff_pol.tail_mode == BOBCAT_TAIL_ANALYTIC);
    hs.n_wire                = spec->n_wire;
    hs.n_bytes               = static_cast<uint32_t>(n_bytes);

    OsdBatchBuffer bb{};
    bb.batch_words   = batch_words;
    bb.batch_piv_dis = batch_piv_dis;
    bb.batch_out_dis = batch_out_dis;
    bb.batch_meta    = batch_meta;
    bb.xpose_scratch = xpose_scratch;
    bb.count         = 0u;
    bb.num_np_words  = num_np_words;
    bb.lut_lo        = lut_lo;
    bb.lut_mid       = lut_mid;
    bb.lut_top       = lut_top;
    bb.c0_4w         = c0_4w;
    bb.rows_4w       = rows_4w;

    int32_t min_pref_delta[257];
    min_pref_delta[0] = 0;
    if (k_eff > 0u) {
        int32_t cur_min = piv_delta[0];
        min_pref_delta[1] = cur_min;
        for (uint32_t j = 1u; j < k_eff; ++j) {
            if (piv_delta[j] < cur_min) {
                cur_min = piv_delta[j];
            }
            min_pref_delta[j + 1u] = cur_min;
        }
    }

    uint32_t osd_trials = 0u;

    // Shell 0 (OSD-0)
    ++osd_trials;
    if ((!use_linear_crc_filter || c0_crc == 0u) &&
        (!use_sys10_filter || pass_sys10_filter(is_msk80_filter, c0_sys_lo, c0_sys_hi))) {
        push_osd_tep(*ltbl, *spec, fold_crc, d0_np[0], d0_np[1], d0_np[2],
                     static_cast<uint32_t>(base_piv_cost), 0u, &bb, &hs);
    }

    // Shell 1 (OSD-1)
    if (p->order >= 1u) {
        for (uint32_t i = 0u; i < k_eff; ++i) {
            ++osd_trials;
            if (use_linear_crc_filter && (c0_crc ^ row_crc[i]) != 0u) {
                continue;
            }
            if (use_sys10_filter &&
                !pass_sys10_filter(is_msk80_filter, c0_sys_lo ^ row_sys_lo[i], static_cast<uint16_t>(c0_sys_hi ^ row_sys_hi[i]))) {
                continue;
            }
            push_osd_tep(
                *ltbl, *spec, fold_crc,
                d0_np[0] ^ g_np[0u * 256u + i],
                d0_np[1] ^ g_np[1u * 256u + i],
                d0_np[2] ^ g_np[2u * 256u + i],
                static_cast<uint32_t>(base_piv_cost + piv_delta[i]), 1u | (i << 8u), &bb, &hs);
        }
    }

    OsdFeedArgs fa{};
    fa.g_np_wm       = g_np;
    fa.piv_delta     = piv_delta;
    fa.lut_lo        = lut_lo;
    fa.lut_mid       = lut_mid;
    fa.lut_top       = lut_top;
    fa.batch_words   = bb.batch_words;
    fa.batch_piv_dis = bb.batch_piv_dis;
    fa.batch_meta    = bb.batch_meta;
    fa.batch_out_dis = bb.batch_out_dis;
    fa.xpose_scratch = bb.xpose_scratch;
    fa.num_np_words  = bb.num_np_words;

    // Shell 2 (OSD-2)
    if (p->order >= 2u) {
        for (uint32_t j = 1u; j < k_eff; ++j) {
            const uint64_t np_j[3] = {
                d0_np[0] ^ g_np[0u * 256u + j],
                d0_np[1] ^ g_np[1u * 256u + j],
                d0_np[2] ^ g_np[2u * 256u + j]
            };
            const int32_t cost_j  = base_piv_cost + piv_delta[j];
            const uint32_t crc_j  = use_linear_crc_filter ? (c0_crc ^ row_crc[j]) : 0u;
            const uint32_t meta_j = 2u | (j << 16u);

            osd_trials += j;
            if (use_linear_crc_filter) {
                for (uint32_t i = 0u; i < j; ++i) {
                    if (row_crc[i] != crc_j) {
                        continue;
                    }
                    push_osd_tep(
                        *ltbl, *spec, fold_crc,
                        np_j[0] ^ g_np[0u * 256u + i],
                        np_j[1] ^ g_np[1u * 256u + i],
                        np_j[2] ^ g_np[2u * 256u + i],
                        static_cast<uint32_t>(cost_j + piv_delta[i]), meta_j | (i << 8u), &bb, &hs);
                }
            } else if (use_sys10_filter) {
                const uint64_t slo_j = c0_sys_lo ^ row_sys_lo[j];
                const uint16_t shi_j = static_cast<uint16_t>(c0_sys_hi ^ row_sys_hi[j]);
                for (uint32_t i = 0u; i < j; ++i) {
                    if (!pass_sys10_filter(is_msk80_filter, slo_j ^ row_sys_lo[i], static_cast<uint16_t>(shi_j ^ row_sys_hi[i]))) {
                        continue;
                    }
                    push_osd_tep(
                        *ltbl, *spec, fold_crc,
                        np_j[0] ^ g_np[0u * 256u + i],
                        np_j[1] ^ g_np[1u * 256u + i],
                        np_j[2] ^ g_np[2u * 256u + i],
                        static_cast<uint32_t>(cost_j + piv_delta[i]), meta_j | (i << 8u), &bb, &hs);
                }
            } else {
                if (!hs.tail_analytic && hs.len == BOBCAT_MAX_CANDIDATES &&
                    static_cast<int64_t>(cost_j + min_pref_delta[j]) > hs.entries[0].dis_q8) {
                    continue;
                }
                fa.np_base   = np_j;
                fa.cost_base = cost_j;
                fa.meta_base = meta_j;
                fa.j_len     = j;
                uint32_t i_cur = 0u;
                while (i_cur < j) {
                    fa.worst_u32 = (!hs.tail_analytic && hs.len == BOBCAT_MAX_CANDIDATES)
                        ? static_cast<uint32_t>(hs.entries[0].dis_q8)
                        : 0xFFFFFFFFu;
                    if (ltbl->osd_feed_prefix(&fa, &i_cur, &bb.count) != 0u) {
                        harvest_osd_batch16(*ltbl, *spec, fold_crc, &bb, &hs);
                    }
                }
            }
        }
    }

    // Shell 3 (OSD-3: full C(k_eff, 3) on TC128, pruned C(32, 3) = 4960 triples on IDs 1..5)
    if (p->order >= 3u) {
        const uint32_t m3 = (spec->full_order3 != 0u || k_eff < 32u) ? k_eff : 32u;
        for (uint32_t l = 2u; l < m3; ++l) {
            const uint64_t np_l0  = d0_np[0] ^ g_np[0u * 256u + l];
            const uint64_t np_l1  = d0_np[1] ^ g_np[1u * 256u + l];
            const uint64_t np_l2  = d0_np[2] ^ g_np[2u * 256u + l];
            const int32_t  cost_l = base_piv_cost + piv_delta[l];
            const uint32_t crc_l  = use_linear_crc_filter ? (c0_crc ^ row_crc[l]) : 0u;
            const uint32_t meta_l = 3u | (l << 24u);

            for (uint32_t j = 1u; j < l; ++j) {
                const uint64_t np_lj[3] = {
                    np_l0 ^ g_np[0u * 256u + j],
                    np_l1 ^ g_np[1u * 256u + j],
                    np_l2 ^ g_np[2u * 256u + j]
                };
                const int32_t  cost_lj = cost_l + piv_delta[j];
                const uint32_t crc_lj  = use_linear_crc_filter ? (crc_l ^ row_crc[j]) : 0u;
                const uint32_t meta_lj = meta_l | (j << 16u);

                osd_trials += j;
                if (use_linear_crc_filter) {
                    for (uint32_t i = 0u; i < j; ++i) {
                        if (row_crc[i] != crc_lj) {
                            continue;
                        }
                        push_osd_tep(
                            *ltbl, *spec, fold_crc,
                            np_lj[0] ^ g_np[0u * 256u + i],
                            np_lj[1] ^ g_np[1u * 256u + i],
                            np_lj[2] ^ g_np[2u * 256u + i],
                            static_cast<uint32_t>(cost_lj + piv_delta[i]), meta_lj | (i << 8u), &bb, &hs);
                    }
                } else if (use_sys10_filter) {
                    const uint64_t slo_lj = c0_sys_lo ^ row_sys_lo[l] ^ row_sys_lo[j];
                    const uint16_t shi_lj = static_cast<uint16_t>(c0_sys_hi ^ row_sys_hi[l] ^ row_sys_hi[j]);
                    for (uint32_t i = 0u; i < j; ++i) {
                        if (!pass_sys10_filter(is_msk80_filter, slo_lj ^ row_sys_lo[i], static_cast<uint16_t>(shi_lj ^ row_sys_hi[i]))) {
                            continue;
                        }
                        push_osd_tep(
                            *ltbl, *spec, fold_crc,
                            np_lj[0] ^ g_np[0u * 256u + i],
                            np_lj[1] ^ g_np[1u * 256u + i],
                            np_lj[2] ^ g_np[2u * 256u + i],
                            static_cast<uint32_t>(cost_lj + piv_delta[i]), meta_lj | (i << 8u), &bb, &hs);
                    }
                } else {
                    if (!hs.tail_analytic && hs.len == BOBCAT_MAX_CANDIDATES &&
                        static_cast<int64_t>(cost_lj + min_pref_delta[j]) > hs.entries[0].dis_q8) {
                        continue;
                    }
                    fa.np_base   = np_lj;
                    fa.cost_base = cost_lj;
                    fa.meta_base = meta_lj;
                    fa.j_len     = j;
                    uint32_t i_cur = 0u;
                    while (i_cur < j) {
                        fa.worst_u32 = (!hs.tail_analytic && hs.len == BOBCAT_MAX_CANDIDATES)
                            ? static_cast<uint32_t>(hs.entries[0].dis_q8)
                            : 0xFFFFFFFFu;
                        if (ltbl->osd_feed_prefix(&fa, &i_cur, &bb.count) != 0u) {
                            harvest_osd_batch16(*ltbl, *spec, fold_crc, &bb, &hs);
                        }
                    }
                }
            }
        }
    }

    flush_osd_batch(*ltbl, *spec, fold_crc, &bb, &hs);

    // Merge BP-valid candidate into union (retaining BP candidate at most once)
    if (bp_found) {
        uint64_t bp_4w[4] = {
            bp_cw_words[0],
            (parent_words > 1u) ? bp_cw_words[1] : 0ULL,
            (parent_words > 2u) ? bp_cw_words[2] : 0ULL,
            (parent_words > 3u) ? bp_cw_words[3] : 0ULL,
        };
        osd_shortlist_try_insert(*ltbl, *spec, fold_crc, bp_4w, bp_dis_q8, &hs);
    }

    int64_t unvisited_hi = BOBCAT_LOG_ZERO;
    if (eff_pol.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        const size_t dual_mark = arena.mark();
        int32_t  *d_err_rem   = arena.alloc_array<int32_t>(parent.n);
        int32_t  *d_clean_rem = arena.alloc_array<int32_t>(parent.n);
        uint64_t *d_eff_hard  = arena.alloc_array<uint64_t>(parent_words);
        uint16_t *d_eff_abs   = arena.alloc_array<uint16_t>(parent.n);
        uint16_t *d_piv_abs   = arena.alloc_array<uint16_t>(k_eff);
        if (d_err_rem != nullptr && d_clean_rem != nullptr &&
            d_eff_hard != nullptr && d_eff_abs != nullptr && d_piv_abs != nullptr) {
            const int64_t c0_dual_floor_q8 = compute_ldpc_dual_reweight_q8(
                parent, spec->s_sent, c0_4w, chan_hard_words, chan_abs_q8,
                d_err_rem, d_clean_rem, d_eff_hard, d_eff_abs, nullptr, 2, spec);
            for (uint32_t i = 0u; i < k_eff; ++i) {
                d_piv_abs[i] = d_eff_abs[piv_cols[i]];
            }
            unvisited_hi = compute_osd_unvisited_bound_q16(
                piv_cols, c0_4w, d_eff_hard, d_piv_abs, k_eff, p->order,
                spec->full_order3 != 0u, common_minus_prior_hi - c0_dual_floor_q8 * int64_t{256});
        } else {
            unvisited_hi = compute_osd_unvisited_bound_q16(
                piv_cols, c0_4w, chan_hard_words, piv_abs, k_eff, p->order,
                spec->full_order3 != 0u, common_minus_prior_hi);
        }
        arena.rewind(dual_mark);
    }
    const int64_t osd_omitted_hi = (eff_pol.tail_mode == BOBCAT_TAIL_ANALYTIC)
        ? verify::logadd_hi_q16(hs.evicted_hi, unvisited_hi)
        : BOBCAT_LOG_ZERO;
    const bool is_complete =
        (eff_pol.tail_mode == BOBCAT_TAIL_ANALYTIC) &&
        (p->order >= k_eff) &&
        (p->order < 3u || spec->full_order3 != 0u || k_eff <= 32u);

    // If 0 visited candidates satisfied outer CRC / hash / syntax, pass failed sentinel through verifier
    if (hs.len == 0u) {
        bobcat_candidate_t fail_cand{};
        fail_cand.log_mass_lo   = true_c_minus_p_lo;
        fail_cand.log_mass_hi   = true_c_minus_p_hi;
        fail_cand.index         = 0u;
        fail_cand.checked       = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE | outer_check_bit | sync_checked_bit;
        fail_cand.failed        = outer_check_bit != 0u ? outer_check_bit : static_cast<uint32_t>(BOBCAT_CHECK_SYNDROME);
        fail_cand.residual_rank = 0u;

        bobcat_evidence_t fail_ev{};
        fail_ev.flags        = base_ev_flags | (is_complete ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u);
        fail_ev.omitted_hi   = (eff_pol.tail_mode == BOBCAT_TAIL_ANALYTIC) ? osd_omitted_hi : BOBCAT_LOG_ZERO;
        fail_ev.reference_lo = eff_ref_lo;

        size_t req_vws1 = 0u;
        st = bobcat_verify_workspace_bytes(1u, &req_vws1);
        if (st != BOBCAT_OK) {
            return st;
        }
        bobcat_verify_result_t vr_fail{};
        st = verify::evaluate_candidates(
            *core_tbl, eff_pol, fail_ev, &fail_cand, 1u, { verify_ws, req_vws1 }, &vr_fail,
            verify::with_rx_widths(verify::make_ldpc_hf_cell_tag(*p), *rx),
            static_cast<uint32_t>(rx->reference.count));
        if (st != BOBCAT_OK) {
            return st;
        }
        return fail_ldpc_soft_diag(
            workspace, BOBCAT_ERR_UNCORRECTABLE, &vr_fail, INT64_MAX, INT64_MAX,
            bp_iters_run, (bp_found ? 1u : 0u) + osd_trials);
    }

    // Exact score_template_q8 + independent untouched re-encode verification for each shortlist entry
    uint64_t reenc_ok_mask = (hs.len == 64u) ? ~0ULL : ((uint64_t{1} << hs.len) - 1ULL);
    const bool use_bitpar_ra = (!fold_crc && spec->outer_kind == kOuterNone &&
                                parent.dense_gen_rows == nullptr && spec->fixed_ones == 0u &&
                                parent.k <= 128u);

    for (uint32_t i = 0u; i < hs.len; ++i) {
        OsdShortEntry &e = shortlist[i];
        if (!fold_crc && spec->outer_kind == kOuterNone) {
            ltbl->pack_le64_to_msb(e.cw_4w, spec->u_bits, e.user_msb);
            if ((spec->u_bits & 7u) != 0u) {
                e.user_msb[u_bytes - 1u] &= static_cast<uint8_t>(0xFFu << (8u - (spec->u_bits & 7u)));
            }
        }
        const int64_t dist_q16 = e.dis_q8 * int64_t{256};
        e.log_lo = true_c_minus_p_lo - dist_q16;
        e.log_hi = true_c_minus_p_hi - dist_q16;

        if (!use_bitpar_ra && !(!fold_crc && spec->outer_kind == kOuterNone && parent.dense_gen_rows != nullptr && spec->fixed_ones == 0u && parent.k <= 128u)) {
            encode_user_to_le64(
                *spec, parent, e.user_msb, sys_msb_scr, sys_bits_scr,
                reenc_parent_cw, reenc_wire_cw);
            for (uint32_t w = 0u; w < wire_words; ++w) {
                if (e.cw_4w[w] != reenc_wire_cw[w]) {
                    reenc_ok_mask &= ~(uint64_t{1} << i);
                    break;
                }
            }
        }
    }

    if (use_bitpar_ra) {
        // 64-candidate bit-parallel independent running-XOR RA re-encode over untouched parent H
        uint64_t sys_vec[128] = { 0ULL };
        uint64_t cw_t[4][64] = {};
        const uint64_t sys_m0 = (parent.k >= 64u) ? ~0ULL : ((uint64_t{1} << parent.k) - 1ULL);
        const uint64_t sys_m1 = (parent.k <= 64u) ? 0ULL : ((parent.k >= 128u) ? ~0ULL : ((uint64_t{1} << (parent.k - 64u)) - 1ULL));
        for (uint32_t i = 0u; i < hs.len; ++i) {
            uint64_t u_le[2] = { 0ULL, 0ULL };
            uint64_t u_src[2] = { 0ULL, 0ULL };
            memcpy(u_src, shortlist[i].user_msb, u_bytes);
            ltbl->pack_le64_to_msb(u_src, parent.k, reinterpret_cast<uint8_t *>(u_le));
            if (((u_le[0] ^ shortlist[i].cw_4w[0]) & sys_m0) != 0ULL ||
                ((u_le[1] ^ shortlist[i].cw_4w[1]) & sys_m1) != 0ULL) {
                reenc_ok_mask &= ~(uint64_t{1} << i);
            }
            sys_vec[i]       = u_le[0] & sys_m0;
            sys_vec[64u + i] = u_le[1] & sys_m1;
            for (uint32_t pw = 0u; pw < wire_words; ++pw) {
                cw_t[pw][i] = shortlist[i].cw_4w[pw];
            }
        }
        transpose_64x64_bits(sys_vec);
        if (parent.k > 64u) {
            transpose_64x64_bits(sys_vec + 64u);
        }
        for (uint32_t pw = 0u; pw < wire_words; ++pw) {
            transpose_64x64_bits(cw_t[pw]);
        }
        uint64_t p_acc64 = 0ULL;
        for (uint32_t r = 0u; r < parent.m; ++r) {
            const uint32_t e0 = parent.row_offsets[r];
            const uint32_t e1 = parent.row_offsets[r + 1u];
            for (uint32_t e = e0; e < e1; ++e) {
                const uint32_t col = parent.check_cols[e];
                if (col < parent.k) {
                    p_acc64 ^= sys_vec[col];
                }
            }
            const uint32_t pcol = static_cast<uint32_t>(parent.k) + r;
            const uint64_t cw_par64 = cw_t[pcol >> 6u][pcol & 63u];
            reenc_ok_mask &= ~(p_acc64 ^ cw_par64);
        }
    }

    if (!fold_crc && spec->outer_kind == kOuterNone && parent.dense_gen_rows != nullptr &&
        spec->fixed_ones == 0u && parent.k <= 128u) {
        // 4-bit Four-Russians word-parallel re-encode over untouched parent.dense_gen_rows (TC128 & TC256)
        const uint32_t num_nibs = (parent.k + 3u) >> 2u;
        uint64_t *fr_lut = arena.alloc_array<uint64_t>(static_cast<size_t>(num_nibs) * 16u * 4u);
        if (fr_lut == nullptr) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }
        memset(fr_lut, 0, static_cast<size_t>(num_nibs) * 16u * 32u);
        for (uint32_t g = 0u; g < num_nibs; ++g) {
            uint64_t *lt = fr_lut + static_cast<size_t>(g) * 64u;
            for (uint32_t bit = 0u; bit < 4u; ++bit) {
                const uint32_t r = g * 4u + bit;
                if (r >= parent.k) break;
                const uint64_t *gr = parent.dense_gen_rows + static_cast<size_t>(r) * parent_words;
                const uint32_t step = (1u << bit);
                for (uint32_t m = 0u; m < step; ++m) {
                    const uint64_t *src = lt + m * 4u;
                    uint64_t *dst       = lt + (m | step) * 4u;
                    for (uint32_t w = 0u; w < parent_words; ++w) {
                        dst[w] = src[w] ^ gr[w];
                    }
                }
            }
        }
        for (uint32_t i = 0u; i < hs.len; ++i) {
            const uint64_t *cw = shortlist[i].cw_4w;
            uint64_t rcw[4] = { 0ULL, 0ULL, 0ULL, 0ULL };
            const uint64_t sys0 = cw[0];
            const uint64_t sys1 = (parent.k > 64u) ? cw[1] : 0ULL;
            const uint32_t nib0_cnt = (num_nibs < 16u) ? num_nibs : 16u;
            for (uint32_t g = 0u; g < nib0_cnt; ++g) {
                const uint32_t nib = static_cast<uint32_t>((sys0 >> (g * 4u)) & 0xFu);
                const uint64_t * row4 = fr_lut + static_cast<size_t>(g) * 64u + nib * 4u;
                rcw[0] ^= row4[0]; rcw[1] ^= row4[1]; rcw[2] ^= row4[2]; rcw[3] ^= row4[3];
            }
            for (uint32_t g = 16u; g < num_nibs; ++g) {
                const uint32_t nib = static_cast<uint32_t>((sys1 >> ((g - 16u) * 4u)) & 0xFu);
                const uint64_t * row4 = fr_lut + static_cast<size_t>(g) * 64u + nib * 4u;
                rcw[0] ^= row4[0]; rcw[1] ^= row4[1]; rcw[2] ^= row4[2]; rcw[3] ^= row4[3];
            }
            for (uint32_t w = 0u; w < wire_words; ++w) {
                if (cw[w] != rcw[w]) {
                    reenc_ok_mask &= ~(uint64_t{1} << i);
                    break;
                }
            }
        }
    }

    for (uint32_t i = 0u; i < hs.len; ++i) {
        OsdShortEntry &e = shortlist[i];
        const bool reenc_ok = ((reenc_ok_mask >> i) & 1ULL) != 0ULL;
        e.checked       = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE | outer_check_bit | sync_checked_bit;
        e.failed        = sync_failed_bit | (reenc_ok ? 0u : (BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE));
        e.residual_rank = eff_residual_rank;
    }

    // Canonical descending sort by (log_hi, log_lo), ties ascending wire_msb via 1-byte index array!
    uint8_t ord_idx[BOBCAT_MAX_CANDIDATES];
    for (uint32_t i = 0u; i < hs.len; ++i) {
        ord_idx[i] = static_cast<uint8_t>(i);
    }
    for (uint32_t i = 1u; i < hs.len; ++i) {
        const uint8_t ki = ord_idx[i];
        const OsdShortEntry &key = shortlist[ki];
        uint32_t j = i;
        while (j > 0u) {
            const OsdShortEntry &prev = shortlist[ord_idx[j - 1u]];
            const bool key_better = (key.dis_q8 != prev.dis_q8)
                ? (key.dis_q8 < prev.dis_q8)
                : wire_lex_less(*ltbl, spec->n_wire, static_cast<uint32_t>(n_bytes), key.cw_4w, prev.cw_4w);
            if (!key_better) {
                break;
            }
            ord_idx[j] = ord_idx[j - 1u];
            --j;
        }
        ord_idx[j] = ki;
    }

    for (uint32_t i = 0u; i < hs.len; ++i) {
        const OsdShortEntry &se    = shortlist[ord_idx[i]];
        cand_list[i].log_mass_lo   = se.log_lo;
        cand_list[i].log_mass_hi   = se.log_hi;
        cand_list[i].index         = i;
        cand_list[i].checked       = se.checked;
        cand_list[i].failed        = se.failed;
        cand_list[i].residual_rank = se.residual_rank;
    }

    int64_t final_osd_omitted_hi = osd_omitted_hi;
    if (eff_pol.tail_mode == BOBCAT_TAIL_ANALYTIC && !is_complete && k_eff == k_rows) {
        // Tighten C \ shortlist bound around top candidate shortlist[ord_idx[0]] (eliminating c0 center gap):
        // every c' in C \ shortlist has MRB flip distance W >= 1 from c*; W == 1 neighbors are scored
        // across all parent.n bits (skipping retained shortlist entries and outer-invalid words), while W >= 2
        // rivals are bounded via dual check reweighting + vertex-disjoint parity-check super-coordinates.
        const OsdShortEntry &top_e = shortlist[ord_idx[0]];
        if ((top_e.failed & ~(BOBCAT_CHECK_SYNC)) == 0u) {
            const size_t w_mark = arena.mark();
            int32_t  *w_err_rem   = arena.alloc_array<int32_t>(parent.n);
            int32_t  *w_clean_rem = arena.alloc_array<int32_t>(parent.n);
            uint64_t *w_eff_hard  = arena.alloc_array<uint64_t>(parent_words);
            uint16_t *w_eff_abs   = arena.alloc_array<uint16_t>(parent.n);
            uint8_t  *w_col_flags = arena.alloc_array<uint8_t>(parent.n);
            uint16_t *w_rem_par   = arena.alloc_array<uint16_t>(parent.n);
            uint64_t *w_r4        = arena.alloc_array<uint64_t>(static_cast<size_t>(parent.k) * 4u);
            uint16_t *w_piv       = arena.alloc_array<uint16_t>(parent.k);
            uint16_t *w_npiv      = arena.alloc_array<uint16_t>(parent.n);
            if (w_err_rem != nullptr && w_clean_rem != nullptr &&
                w_eff_hard != nullptr && w_eff_abs != nullptr && w_col_flags != nullptr &&
                w_rem_par != nullptr && w_r4 != nullptr && w_piv != nullptr && w_npiv != nullptr) {
                (void)w_rem_par;
                const uint64_t *use_r4 = rows_4w;
                const uint16_t *use_piv = piv_cols;
                const uint16_t *use_npiv = nonpiv_cols;
                uint32_t use_k = k_eff;

                const bool need_fold_basis =
                    !fold_crc &&
                    ((spec->outer_kind == kOuterCrc14Ft8) ||
                     (spec->outer_kind == kOuterCrc13Msk90) ||
                     (spec->outer_kind == kOuterCrc24Fst) ||
                     (spec->outer_kind == kOuterCrc16Datac));
                if (need_fold_basis) {
                    const uint32_t kf = build_analytic_code_rows_256(*spec, parent, false, w_r4);
                    const uint32_t kf_eff = ltbl->gauss_jordan_rref_256(kf, parent.n, col_order, w_r4, w_piv, w_npiv);
                    if (kf_eff == kf) {
                        for (uint32_t ia = 0u, ib = kf_eff - 1u; ia < ib; ++ia, --ib) {
                            const uint16_t tc = w_piv[ia];
                            w_piv[ia] = w_piv[ib];
                            w_piv[ib] = tc;
                            for (uint32_t l = 0u; l < 4u; ++l) {
                                const uint64_t tw = w_r4[4u * ia + l];
                                w_r4[4u * ia + l] = w_r4[4u * ib + l];
                                w_r4[4u * ib + l] = tw;
                            }
                        }
                        use_r4 = w_r4;
                        use_piv = w_piv;
                        use_npiv = w_npiv;
                        use_k = kf_eff;
                    }
                }

                const uint32_t w_m_np = n_cols - use_k;
                if (w_m_np <= 192u && use_k <= 256u) {
                    // Evaluate parity-coupled 7-state unvisited bound across dual pivot-protection points {3/4, 2/4, 4/4}
                    // and take the tightest rigorous upper bound on {W == 3 with >= 1 pivot >= 32} U {W >= 4}!
                    static constexpr int32_t kKeepQuarters[3] = { 3, 2, 4 };
                    int64_t w_centered_hi = int64_t{1} << 60;
                    uint8_t piv_prot_mask[512] = { 0u };
                    for (uint32_t i = 0u; i < use_k; ++i) {
                        piv_prot_mask[use_piv[i]] = 1u;
                    }
                    int64_t best_unvis_1_hi = int64_t{1} << 60;
                    for (uint32_t kq_i = 0u; kq_i < 3u; ++kq_i) {
                        const int64_t p_dual_floor_q8 = compute_ldpc_dual_reweight_q8(
                            parent, spec->s_sent, top_e.cw_4w, chan_hard_words, chan_abs_q8,
                            w_err_rem, w_clean_rem, w_eff_hard, w_eff_abs, piv_prot_mask, kKeepQuarters[kq_i], spec);
                        const int64_t p_dual_base_hi = common_minus_prior_hi - p_dual_floor_q8 * int64_t{256};
                        const int64_t cand_unvis_hi = compute_disjoint_check_osd3_unvisited_q16(
                            parent, spec->s_sent, use_piv, use_k, top_e.cw_4w,
                            w_eff_hard, w_eff_abs, p_dual_base_hi, w_col_flags, w_rem_par);
                        if (cand_unvis_hi < best_unvis_1_hi) {
                            best_unvis_1_hi = cand_unvis_hi;
                        }
                    }
                    w_centered_hi = BOBCAT_LOG_ZERO;
                    LogAddHiTree w_tree;

                    const uint32_t w_np_words = (w_m_np == 0u) ? 1u : ((w_m_np + 63u) >> 6u);
                    ltbl->osd_prep_gnp_luts(
                        use_r4, use_k, use_npiv, w_m_np, chan_abs_q8, g_np, lut_lo, lut_mid, lut_top);

                    int32_t w_base_piv = 0;
                    int32_t w_pdelta[256];
                    for (uint32_t i = 0u; i < use_k; ++i) {
                        const uint16_t pcol = use_piv[i];
                        const int32_t cm = static_cast<int32_t>(chan_abs_q8[pcol]);
                        if (get_bit_le64(top_e.cw_4w, pcol) == get_bit_le64(chan_hard_words, pcol)) {
                            w_pdelta[i] = cm;
                        } else {
                            w_base_piv += cm;
                            w_pdelta[i] = -cm;
                        }
                    }
                    const uint64_t wd_4w[4] = {
                        top_e.cw_4w[0] ^ chan_hard_words[0],
                        (parent_words > 1u) ? (top_e.cw_4w[1] ^ chan_hard_words[1]) : 0ULL,
                        (parent_words > 2u) ? (top_e.cw_4w[2] ^ chan_hard_words[2]) : 0ULL,
                        (parent_words > 3u) ? (top_e.cw_4w[3] ^ chan_hard_words[3]) : 0ULL,
                    };
                    uint64_t wd_np[3] = { 0ULL, 0ULL, 0ULL };
                    for (uint32_t b = 0u; b < w_m_np; ++b) {
                        const uint16_t npc = use_npiv[b];
                        if (get_bit_le64(wd_4w, npc) != 0u) {
                            wd_np[b >> 6u] |= (uint64_t{1} << (b & 63u));
                        }
                    }

                    int64_t max_sl_dis = -1;
                    if (hs.len > 1u) {
                        for (uint32_t s = 0u; s < hs.len; ++s) {
                            if (s != ord_idx[0] && shortlist[s].dis_q8 > max_sl_dis) {
                                max_sl_dis = shortlist[s].dis_q8;
                            }
                        }
                    }

                    uint32_t b_cnt = 0u;
                    auto flush_w_batch = [&]() noexcept {
                        if (b_cnt == 0u) {
                            return;
                        }
                        for (uint32_t c = b_cnt; c < 16u; ++c) {
                            for (uint32_t w = 0u; w < w_np_words; ++w) {
                                batch_words[w * 16u + c] = 0ULL;
                            }
                            batch_piv_dis[c] = 0u;
                        }
                        ltbl->tep_score_batch16(
                            batch_words, w_np_words, lut_lo, lut_mid, lut_top,
                            batch_piv_dis, xpose_scratch, batch_out_dis);
                        uint8_t tmp_u8[16];
                        w_centered_hi = w_tree.value();
                        for (uint32_t c = 0u; c < b_cnt; ++c) {
                            const int64_t dis_c = static_cast<int64_t>(batch_out_dis[c]);
                            const uint64_t meta = batch_meta[c];
                            const uint32_t wt = meta & 0xFu;
                            const int64_t w_item_hi = common_minus_prior_hi - dis_c * int64_t{256};
                            const int64_t w_ref_hi = (w_centered_hi > (top_e.log_lo - static_cast<int64_t>(eff_pol.odds_bits) * int64_t{65536}))
                                ? w_centered_hi
                                : (top_e.log_lo - static_cast<int64_t>(eff_pol.odds_bits) * int64_t{65536});
                            if (w_item_hi >= (w_ref_hi - int64_t{23} * int64_t{65536}) &&
                                ((hs.len > 1u && dis_c <= max_sl_dis) || (spec->outer_kind == kOuterHash8Msk80 || fold_crc))) {
                                uint64_t cw_c[4] = { top_e.cw_4w[0], top_e.cw_4w[1], top_e.cw_4w[2], top_e.cw_4w[3] };
                                if ((meta & (uint64_t{1} << 63u)) != 0ULL) {
                                    for (uint32_t f = 0u; f < 6u; ++f) {
                                        const uint32_t ri = static_cast<uint32_t>((meta >> (6u * f)) & 0x3FULL);
                                        cw_c[0] ^= use_r4[4u * ri + 0u];
                                        cw_c[1] ^= use_r4[4u * ri + 1u];
                                        cw_c[2] ^= use_r4[4u * ri + 2u];
                                        cw_c[3] ^= use_r4[4u * ri + 3u];
                                    }
                                } else if ((meta & 0x80000000ULL) != 0ULL) {
                                    for (uint32_t f = 0u; f < 5u; ++f) {
                                        const uint32_t ri = (meta >> (6u * f)) & 0x3Fu;
                                        cw_c[0] ^= use_r4[4u * ri + 0u];
                                        cw_c[1] ^= use_r4[4u * ri + 1u];
                                        cw_c[2] ^= use_r4[4u * ri + 2u];
                                        cw_c[3] ^= use_r4[4u * ri + 3u];
                                    }
                                } else if (wt <= 3u) {
                                    for (uint32_t f = 0u; f < wt; ++f) {
                                        const uint32_t ri = (meta >> (8u * (f + 1u))) & 0xFFu;
                                        cw_c[0] ^= use_r4[4u * ri + 0u];
                                        cw_c[1] ^= use_r4[4u * ri + 1u];
                                        cw_c[2] ^= use_r4[4u * ri + 2u];
                                        cw_c[3] ^= use_r4[4u * ri + 3u];
                                    }
                                } else {
                                    for (uint32_t f = 0u; f < 4u; ++f) {
                                        const uint32_t ri = (meta >> (4u + 7u * f)) & 0x7Fu;
                                        cw_c[0] ^= use_r4[4u * ri + 0u];
                                        cw_c[1] ^= use_r4[4u * ri + 1u];
                                        cw_c[2] ^= use_r4[4u * ri + 2u];
                                        cw_c[3] ^= use_r4[4u * ri + 3u];
                                    }
                                }
                                if (hs.len > 1u && dis_c <= max_sl_dis) {
                                    bool in_sl = false;
                                    for (uint32_t s = 0u; s < hs.len; ++s) {
                                        if (cw4_equal(shortlist[s].cw_4w, cw_c)) {
                                            in_sl = true;
                                            break;
                                        }
                                    }
                                    if (in_sl) {
                                        continue;
                                    }
                                }
                                if ((spec->outer_kind == kOuterHash8Msk80 || fold_crc) &&
                                    !extract_and_verify_outer(*spec, fold_crc, cw_c, tmp_u8)) {
                                    continue;
                                }
                            }
                            w_tree.push(common_minus_prior_hi - dis_c * int64_t{256});
                        }
                        w_centered_hi = w_tree.value();
                        b_cnt = 0u;
                    };
                    auto push_w_item = [&](uint64_t np0, uint64_t np1, uint64_t np2, int32_t pcost, uint64_t meta) noexcept {
                        batch_words[b_cnt] = np0;
                        if (w_np_words >= 2u) {
                            batch_words[16u + b_cnt] = np1;
                            if (w_np_words >= 3u) {
                                batch_words[32u + b_cnt] = np2;
                            }
                        }
                        batch_piv_dis[b_cnt] = static_cast<uint32_t>(pcost);
                        batch_meta[b_cnt] = meta;
                        if (++b_cnt == 16u) {
                            flush_w_batch();
                        }
                    };

                    // Shell W == 1
                    for (uint32_t i = 0u; i < use_k; ++i) {
                        push_w_item(
                            wd_np[0] ^ g_np[0u * 256u + i],
                            wd_np[1] ^ g_np[1u * 256u + i],
                            wd_np[2] ^ g_np[2u * 256u + i],
                            w_base_piv + w_pdelta[i], 1u | (i << 8u));
                    }
                    // Shell W == 2
                    for (uint32_t j = 1u; j < use_k; ++j) {
                        const uint64_t np_j0 = wd_np[0] ^ g_np[0u * 256u + j];
                        const uint64_t np_j1 = wd_np[1] ^ g_np[1u * 256u + j];
                        const uint64_t np_j2 = wd_np[2] ^ g_np[2u * 256u + j];
                        const int32_t cj = w_base_piv + w_pdelta[j];
                        const uint32_t mj = 2u | (j << 16u);
                        for (uint32_t i = 0u; i < j; ++i) {
                            push_w_item(
                                np_j0 ^ g_np[0u * 256u + i],
                                np_j1 ^ g_np[1u * 256u + i],
                                np_j2 ^ g_np[2u * 256u + i],
                                cj + w_pdelta[i], mj | (i << 8u));
                        }
                    }
                    // Shell W == 3 on weakest 32 MRB pivots
                    const uint32_t m3_w = (use_k < 32u) ? use_k : 32u;
                    for (uint32_t l = 2u; l < m3_w; ++l) {
                        const uint64_t np_l0 = wd_np[0] ^ g_np[0u * 256u + l];
                        const uint64_t np_l1 = wd_np[1] ^ g_np[1u * 256u + l];
                        const uint64_t np_l2 = wd_np[2] ^ g_np[2u * 256u + l];
                        const int32_t cl = w_base_piv + w_pdelta[l];
                        const uint32_t ml = 3u | (l << 24u);
                        for (uint32_t j = 1u; j < l; ++j) {
                            const uint64_t np_lj0 = np_l0 ^ g_np[0u * 256u + j];
                            const uint64_t np_lj1 = np_l1 ^ g_np[1u * 256u + j];
                            const uint64_t np_lj2 = np_l2 ^ g_np[2u * 256u + j];
                            const int32_t clj = cl + w_pdelta[j];
                            const uint32_t mlj = ml | (j << 16u);
                            for (uint32_t i = 0u; i < j; ++i) {
                                push_w_item(
                                    np_lj0 ^ g_np[0u * 256u + i],
                                    np_lj1 ^ g_np[1u * 256u + i],
                                    np_lj2 ^ g_np[2u * 256u + i],
                                    clj + w_pdelta[i], mlj | (i << 8u));
                            }
                        }
                    }
                    flush_w_batch();
                    const int64_t base_shells_hi = w_centered_hi;
                    const int64_t single_basis_hi = verify::logadd_hi_q16(best_unvis_1_hi, base_shells_hi);
                    if (single_basis_hi < final_osd_omitted_hi) {
                        final_osd_omitted_hi = single_basis_hi;
                    }

                    // Multi-Basis (B = 1..5) Full-Order-3 + Weak-Order-4 + Parity-Spillover Holder Tightening:
                    const int64_t top_win_lo = top_e.log_lo;
                    const int64_t strict_odds_q16 = static_cast<int64_t>(eff_pol.odds_bits) * int64_t{65536};
                    const int64_t need_odds_q16 = strict_odds_q16 + int64_t{16384};

                    // Pre-check whether top_e can possibly pass NP_PASS and FORNEY_PASS against H0 + shortlist rivals:
                    // avoids spending multi-basis analytic cycles on low-SNR frames that are already rejected!
                    uint32_t j_looks_p3 = 0u;
                    while ((uint32_t{1} << j_looks_p3) < eff_pol.looks) { ++j_looks_p3; }
                    const int64_t np_req_p3 = static_cast<int64_t>(eff_pol.fa_bits + j_looks_p3) * int64_t{65536};
                    const int64_t e_np_p3 = (eff_pol.model == BOBCAT_MODEL_SIGN) ? (eff_ref_lo + top_win_lo) : eff_ref_lo;
                    int64_t fixed_denom_p3 = static_cast<int64_t>(eff_pol.log_h0_h1_q16) - eff_ref_lo;
                    for (uint32_t s = 1u; s < hs.len; ++s) {
                        const OsdShortEntry &re = shortlist[ord_idx[s]];
                        if ((re.failed & ~BOBCAT_CHECK_SYNC) == 0u) {
                            fixed_denom_p3 = verify::logadd_hi_q16(fixed_denom_p3, re.log_hi);
                        }
                    }
                    const bool can_possibly_accept =
                        (e_np_p3 >= np_req_p3) &&
                        ((top_win_lo - fixed_denom_p3) >= strict_odds_q16) &&
                        ((top_win_lo - base_shells_hi) >= strict_odds_q16);

                    const bool is_datac0_o2 = (p->order >= 2u && spec->graph_id == BOBCAT_LDPC_DATAC0 && use_k <= 112u);
                    const int64_t p3_entry_Slack = (p->order >= 3u || is_datac0_o2)
                        ? ((spec->outer_kind == kOuterNone || is_datac0_o2) ? (int64_t{48} * int64_t{65536}) : (int64_t{18} * int64_t{65536}))
                        : (int64_t{16} * int64_t{65536});
                    if (can_possibly_accept &&
                        (top_win_lo - final_osd_omitted_hi) < need_odds_q16 &&
                        (top_win_lo - final_osd_omitted_hi) >= (strict_odds_q16 - p3_entry_Slack) &&
                        parent.n <= 512u) {
                        const bool do_w4 = (p->order >= 3u && use_k <= 96u) || is_datac0_o2;
                        const uint32_t m3_cap = do_w4 ? use_k : ((use_k < 48u) ? use_k : 48u);
                        const uint32_t w4_target = is_datac0_o2 ? 32u : ((use_k <= 64u) ? 64u : 42u);
                        const uint32_t m4_cap = do_w4 ? ((use_k < w4_target) ? use_k : w4_target) : 0u;
                        const uint32_t m5_cap = (do_w4 && spec->graph_id == BOBCAT_LDPC_TC128 && m4_cap == use_k)
                            ? ((use_k < 38u) ? use_k : 38u)
                            : 0u;
                        uint32_t i1_m5_used = 0u;

                        // Note: for I_1, re-order rows 0..use_k-1 ascending by raw chan_abs_q8 (if not already)
                        // before W == 4 so indices 0..m4_cap-1 are the true weakest channel columns of I_1!
                        uint64_t *r4_i1_sorted  = arena.alloc_array<uint64_t>(static_cast<size_t>(use_k) * 4u);
                        int64_t  *dp_buf_k9     = arena.alloc_array<int64_t>(13u * 512u);
                        uint16_t *piv_i1_sorted = arena.alloc_array<uint16_t>(use_k);
                        int64_t extended_shells_hi = base_shells_hi;

                        if (r4_i1_sorted != nullptr && piv_i1_sorted != nullptr) {
                            // First complete W == 3 on original use_piv[m3_w .. m3_cap-1]
                            if (m3_cap > m3_w) {
                                for (uint32_t l = m3_w; l < m3_cap; ++l) {
                                    const uint64_t np_l0 = wd_np[0] ^ g_np[0u * 256u + l];
                                    const uint64_t np_l1 = wd_np[1] ^ g_np[1u * 256u + l];
                                    const uint64_t np_l2 = wd_np[2] ^ g_np[2u * 256u + l];
                                    const int32_t cl = w_base_piv + w_pdelta[l];
                                    const uint32_t ml = 3u | (l << 24u);
                                    for (uint32_t j = 1u; j < l; ++j) {
                                        const uint64_t np_lj0 = np_l0 ^ g_np[0u * 256u + j];
                                        const uint64_t np_lj1 = np_l1 ^ g_np[1u * 256u + j];
                                        const uint64_t np_lj2 = np_l2 ^ g_np[2u * 256u + j];
                                        const int32_t clj = cl + w_pdelta[j];
                                        const uint32_t mlj = ml | (j << 16u);
                                        for (uint32_t i = 0u; i < j; ++i) {
                                            push_w_item(
                                                np_lj0 ^ g_np[0u * 256u + i],
                                                np_lj1 ^ g_np[1u * 256u + i],
                                                np_lj2 ^ g_np[2u * 256u + i],
                                                clj + w_pdelta[i], mlj | (i << 8u));
                                        }
                                    }
                                }
                                flush_w_batch();
                                extended_shells_hi = w_centered_hi;
                            }

                            // Sort I_1 rows ascending by raw chan_abs_q8 so 0..m4_cap-1 are the 36 weakest channel pivots of I_1!
                            memcpy(r4_i1_sorted, use_r4, static_cast<size_t>(use_k) * 32u);
                            memcpy(piv_i1_sorted, use_piv, static_cast<size_t>(use_k) * sizeof(uint16_t));
                            for (uint32_t i = 1u; i < use_k; ++i) {
                                const uint16_t pc_k = piv_i1_sorted[i];
                                const uint16_t cm_k = chan_abs_q8[pc_k];
                                const uint64_t rw0 = r4_i1_sorted[4u * i + 0u];
                                const uint64_t rw1 = r4_i1_sorted[4u * i + 1u];
                                const uint64_t rw2 = r4_i1_sorted[4u * i + 2u];
                                const uint64_t rw3 = r4_i1_sorted[4u * i + 3u];
                                uint32_t pos = i;
                                while (pos > 0u && chan_abs_q8[piv_i1_sorted[pos - 1u]] > cm_k) {
                                    piv_i1_sorted[pos] = piv_i1_sorted[pos - 1u];
                                    r4_i1_sorted[4u * pos + 0u] = r4_i1_sorted[4u * (pos - 1u) + 0u];
                                    r4_i1_sorted[4u * pos + 1u] = r4_i1_sorted[4u * (pos - 1u) + 1u];
                                    r4_i1_sorted[4u * pos + 2u] = r4_i1_sorted[4u * (pos - 1u) + 2u];
                                    r4_i1_sorted[4u * pos + 3u] = r4_i1_sorted[4u * (pos - 1u) + 3u];
                                    --pos;
                                }
                                piv_i1_sorted[pos] = pc_k;
                                r4_i1_sorted[4u * pos + 0u] = rw0;
                                r4_i1_sorted[4u * pos + 1u] = rw1;
                                r4_i1_sorted[4u * pos + 2u] = rw2;
                                r4_i1_sorted[4u * pos + 3u] = rw3;
                            }

                            if (do_w4 && (top_win_lo - extended_shells_hi) >= strict_odds_q16) {
                                // Switch use_r4 / g_np / w_pdelta to chan_abs-sorted I_1 and score W == 4 on 0..m4_cap-1!
                                use_r4 = r4_i1_sorted;
                                use_piv = piv_i1_sorted;
                                ltbl->osd_prep_gnp_luts(
                                    use_r4, use_k, use_npiv, w_m_np, chan_abs_q8, g_np, lut_lo, lut_mid, lut_top);
                                w_base_piv = 0;
                                for (uint32_t i = 0u; i < use_k; ++i) {
                                    const uint16_t pcol = use_piv[i];
                                    const int32_t cm = static_cast<int32_t>(chan_abs_q8[pcol]);
                                    if (get_bit_le64(top_e.cw_4w, pcol) == get_bit_le64(chan_hard_words, pcol)) {
                                        w_pdelta[i] = cm;
                                    } else {
                                        w_base_piv += cm;
                                        w_pdelta[i] = -cm;
                                    }
                                }
                                for (uint32_t q = 3u; q < m4_cap; ++q) {
                                    const uint64_t nq0 = wd_np[0] ^ g_np[0u * 256u + q];
                                    const uint64_t nq1 = wd_np[1] ^ g_np[1u * 256u + q];
                                    const uint64_t nq2 = wd_np[2] ^ g_np[2u * 256u + q];
                                    const int32_t cq = w_base_piv + w_pdelta[q];
                                    const uint32_t mq = 4u | (q << 25u);
                                    for (uint32_t l = 2u; l < q; ++l) {
                                        const uint64_t nql0 = nq0 ^ g_np[0u * 256u + l];
                                        const uint64_t nql1 = nq1 ^ g_np[1u * 256u + l];
                                        const uint64_t nql2 = nq2 ^ g_np[2u * 256u + l];
                                        const int32_t cql = cq + w_pdelta[l];
                                        const uint32_t mql = mq | (l << 18u);
                                        for (uint32_t j = 1u; j < l; ++j) {
                                            const uint64_t nqlj0 = nql0 ^ g_np[0u * 256u + j];
                                            const uint64_t nqlj1 = nql1 ^ g_np[1u * 256u + j];
                                            const uint64_t nqlj2 = nql2 ^ g_np[2u * 256u + j];
                                            const int32_t cqlj = cql + w_pdelta[j];
                                            const uint32_t mqlj = mql | (j << 11u);
                                            for (uint32_t i = 0u; i < j; ++i) {
                                                push_w_item(
                                                    nqlj0 ^ g_np[0u * 256u + i],
                                                    nqlj1 ^ g_np[1u * 256u + i],
                                                    nqlj2 ^ g_np[2u * 256u + i],
                                                    cqlj + w_pdelta[i], mqlj | (i << 4u));
                                            }
                                        }
                                    }
                                }
                                flush_w_batch();
                                extended_shells_hi = w_centered_hi;
                            }

                            auto eval_i1_unvisited = [&](uint32_t cur_m5_cap) noexcept {
                                int64_t best_u1_ext_hi = int64_t{1} << 60;
                                static constexpr int32_t kExtQuarters[4] = { 0, 2, 3, 4 };
                                for (uint32_t kq_i = 0u; kq_i < 4u; ++kq_i) {
                                    const int64_t p_dual_q8 = compute_ldpc_dual_reweight_q8(
                                        parent, spec->s_sent, top_e.cw_4w, chan_hard_words, chan_abs_q8,
                                        w_err_rem, w_clean_rem, w_eff_hard, w_eff_abs,
                                        (kExtQuarters[kq_i] == 0) ? nullptr : piv_prot_mask, kExtQuarters[kq_i], spec);
                                    const int64_t p_base_hi = common_minus_prior_hi - p_dual_q8 * int64_t{256};
                                    uint32_t w_eff_abs32[512];
                                    uint32_t w_rem_par32[512];
                                    for (uint32_t c = 0u; c < parent.n; ++c) w_eff_abs32[c] = w_eff_abs[c];
                                    const int64_t cu_hi = do_w4
                                        ? compute_disjoint_check_osd4_unvisited_q16(
                                            parent, spec->s_sent, use_piv, use_k, top_e.cw_4w,
                                            w_eff_hard, w_eff_abs32, p_base_hi, w_col_flags, w_rem_par32, m4_cap, spec, use_r4, cur_m5_cap, 0u, dp_buf_k9, 7u)
                                        : compute_disjoint_check_osd3_unvisited_q16(
                                            parent, spec->s_sent, use_piv, use_k, top_e.cw_4w,
                                            w_eff_hard, w_eff_abs, p_base_hi, w_col_flags, w_rem_par, m3_cap);
                                    if (cu_hi < best_u1_ext_hi) {
                                        best_u1_ext_hi = cu_hi;
                                    }
                                }
                                const int64_t sb_ext_hi = verify::logadd_hi_q16(extended_shells_hi, best_u1_ext_hi);
                                if (sb_ext_hi < final_osd_omitted_hi) {
                                    final_osd_omitted_hi = sb_ext_hi;
                                }
                            };

                            if ((top_win_lo - extended_shells_hi) >= strict_odds_q16) {
                                eval_i1_unvisited(0u);
                            }

                            if (do_w4 && m5_cap >= 5u &&
                                (top_win_lo - extended_shells_hi) >= strict_odds_q16 &&
                                (top_win_lo - final_osd_omitted_hi) < need_odds_q16 &&
                                (top_win_lo - final_osd_omitted_hi) >= (strict_odds_q16 - int64_t{28} * int64_t{65536})) {
                                i1_m5_used = m5_cap;
                                for (uint32_t r5 = 4u; r5 < m5_cap; ++r5) {
                                    const uint64_t nr0 = wd_np[0] ^ g_np[0u * 256u + r5];
                                    const uint64_t nr1 = wd_np[1] ^ g_np[1u * 256u + r5];
                                    const uint64_t nr2 = wd_np[2] ^ g_np[2u * 256u + r5];
                                    const int32_t cr = w_base_piv + w_pdelta[r5];
                                    const uint32_t mr = 0x80000000u | (r5 << 24u);
                                    for (uint32_t q = 3u; q < r5; ++q) {
                                        const uint64_t nq0 = nr0 ^ g_np[0u * 256u + q];
                                        const uint64_t nq1 = nr1 ^ g_np[1u * 256u + q];
                                        const uint64_t nq2 = nr2 ^ g_np[2u * 256u + q];
                                        const int32_t cq = cr + w_pdelta[q];
                                        const uint32_t mq = mr | (q << 18u);
                                        for (uint32_t l = 2u; l < q; ++l) {
                                            const uint64_t nql0 = nq0 ^ g_np[0u * 256u + l];
                                            const uint64_t nql1 = nq1 ^ g_np[1u * 256u + l];
                                            const uint64_t nql2 = nq2 ^ g_np[2u * 256u + l];
                                            const int32_t cql = cq + w_pdelta[l];
                                            const uint32_t mql = mq | (l << 12u);
                                            for (uint32_t j = 1u; j < l; ++j) {
                                                const uint64_t nqlj0 = nql0 ^ g_np[0u * 256u + j];
                                                const uint64_t nqlj1 = nql1 ^ g_np[1u * 256u + j];
                                                const uint64_t nqlj2 = nql2 ^ g_np[2u * 256u + j];
                                                const int32_t cqlj = cql + w_pdelta[j];
                                                const uint32_t mqlj = mql | (j << 6u);
                                                for (uint32_t i = 0u; i < j; ++i) {
                                                    push_w_item(
                                                        nqlj0 ^ g_np[0u * 256u + i],
                                                        nqlj1 ^ g_np[1u * 256u + i],
                                                        nqlj2 ^ g_np[2u * 256u + i],
                                                        cqlj + w_pdelta[i], mqlj | i);
                                                }
                                            }
                                        }
                                    }
                                }
                                flush_w_batch();
                                extended_shells_hi = w_centered_hi;
                                if ((top_win_lo - extended_shells_hi) >= strict_odds_q16) {
                                    eval_i1_unvisited(m5_cap);
                                }
                            }
                        }
                        if ((top_win_lo - extended_shells_hi) >= strict_odds_q16 &&
                            (top_win_lo - final_osd_omitted_hi) < need_odds_q16 &&
                            (top_win_lo - final_osd_omitted_hi) >= (strict_odds_q16 - ((spec->outer_kind == kOuterNone || is_datac0_o2) ? int64_t{36} : int64_t{16}) * int64_t{65536})) {
                            static constexpr uint32_t kMaxBases = 24u;
                            uint64_t *r4_bm      = arena.alloc_array<uint64_t>(static_cast<size_t>(use_k) * 4u);
                            uint16_t *ord_bm     = arena.alloc_array<uint16_t>(n_cols);
                            int32_t  *key_bm     = arena.alloc_array<int32_t>(n_cols);
                            uint16_t *npiv_bm    = arena.alloc_array<uint16_t>(n_cols);
                            uint16_t *piv_all       = arena.alloc_array<uint16_t>(kMaxBases * 256u);
                            uint64_t *r4_all        = arena.alloc_array<uint64_t>(kMaxBases * 128u * 4u);
                            uint8_t  *in_bm_all     = arena.alloc_array<uint8_t>(kMaxBases * 512u);
                            uint64_t *piv_mask_all  = arena.alloc_array<uint64_t>(kMaxBases * 4u);
                            uint64_t *str3_mask_all = arena.alloc_array<uint64_t>(kMaxBases * 4u);
                            uint64_t *str4_mask_all = arena.alloc_array<uint64_t>(kMaxBases * 4u);
                            uint64_t *str5_mask_all = arena.alloc_array<uint64_t>(kMaxBases * 4u);
                            uint64_t *str6_mask_all = arena.alloc_array<uint64_t>(kMaxBases * 4u);
                            uint8_t  *prot_union = arena.alloc_array<uint8_t>(512u);
                            uint32_t *eff_bm_abs = arena.alloc_array<uint32_t>(512u);
                            uint32_t *rem_bm_par = arena.alloc_array<uint32_t>(512u);
                            uint32_t *m4_cap_bm  = arena.alloc_array<uint32_t>(kMaxBases);
                            uint32_t *m5_cap_bm  = arena.alloc_array<uint32_t>(kMaxBases);
                            uint32_t *m6_cap_bm  = arena.alloc_array<uint32_t>(kMaxBases);
                            int32_t  *bm_pdelta  = arena.alloc_array<int32_t>(256u);
                            uint64_t *guide_hard = arena.alloc_array<uint64_t>(parent_words);
                            uint16_t *guide_abs  = arena.alloc_array<uint16_t>(parent.n);

                            if (r4_bm != nullptr && ord_bm != nullptr && key_bm != nullptr &&
                                npiv_bm != nullptr && piv_all != nullptr && r4_all != nullptr && in_bm_all != nullptr &&
                                piv_mask_all != nullptr && str3_mask_all != nullptr && str4_mask_all != nullptr && str5_mask_all != nullptr && str6_mask_all != nullptr && m6_cap_bm != nullptr &&
                                prot_union != nullptr && eff_bm_abs != nullptr && rem_bm_par != nullptr && m4_cap_bm != nullptr && m5_cap_bm != nullptr && bm_pdelta != nullptr &&
                                guide_hard != nullptr && guide_abs != nullptr) {
                                memset(in_bm_all, 0, kMaxBases * 512u);
                                memset(piv_mask_all, 0, kMaxBases * 4u * sizeof(uint64_t));
                                memset(str3_mask_all, 0, kMaxBases * 4u * sizeof(uint64_t));
                                memset(str4_mask_all, 0, kMaxBases * 4u * sizeof(uint64_t));
                                memset(str5_mask_all, 0, kMaxBases * 4u * sizeof(uint64_t));
                                memset(str6_mask_all, 0, kMaxBases * 4u * sizeof(uint64_t));
                                m4_cap_bm[0] = m4_cap;
                                m5_cap_bm[0] = i1_m5_used;
                                m6_cap_bm[0] = 0u;
                                if (use_k <= 128u) memcpy(r4_all, use_r4, static_cast<size_t>(use_k) * 32u);
                                for (uint32_t i = 0u; i < use_k; ++i) {
                                    const uint16_t pc = use_piv[i];
                                    piv_all[i] = pc;
                                    in_bm_all[pc] = 1u;
                                    piv_mask_all[pc >> 6u] |= (uint64_t{1} << (pc & 63u));
                                    if (i >= m3_cap) str3_mask_all[pc >> 6u] |= (uint64_t{1} << (pc & 63u));
                                    if (i >= m4_cap) str4_mask_all[pc >> 6u] |= (uint64_t{1} << (pc & 63u));
                                    if (i1_m5_used > 0u && i >= i1_m5_used) str5_mask_all[pc >> 6u] |= (uint64_t{1} << (pc & 63u));
                                }

                                (void)compute_ldpc_dual_reweight_q8(
                                    parent, spec->s_sent, top_e.cw_4w, chan_hard_words, chan_abs_q8,
                                    w_err_rem, w_clean_rem, guide_hard, guide_abs, nullptr, 0, spec);

                                int64_t v_union_hi = extended_shells_hi;

                                const uint32_t eff_max_bases = (do_w4 && spec->graph_id == BOBCAT_LDPC_FT8)
                                    ? 12u
                                    : ((do_w4 && spec->graph_id == BOBCAT_LDPC_TC128)
                                        ? 8u
                                        : (is_datac0_o2 ? 6u : 3u));
                                const int64_t pre_mb_omitted_hi = final_osd_omitted_hi;
                                for (uint32_t nb = 2u;
                                     nb <= eff_max_bases &&
                                     (top_win_lo - v_union_hi) >= strict_odds_q16 &&
                                     (top_win_lo - final_osd_omitted_hi) < need_odds_q16 &&
                                     (nb <= 2u ||
                                      ((top_win_lo - final_osd_omitted_hi) >= (strict_odds_q16 - ((spec->outer_kind == kOuterNone || is_datac0_o2) ? int64_t{30} : int64_t{11}) * int64_t{65536}) &&
                                       (pre_mb_omitted_hi - final_osd_omitted_hi) >= ((spec->outer_kind == kOuterNone || is_datac0_o2) ? int64_t{0} : int64_t{20000}))) &&
                                     (nb <= 12u ||
                                      (top_win_lo - final_osd_omitted_hi) >= (strict_odds_q16 - int64_t{5} * int64_t{65536}));
                                     ++nb) {
                                    const uint32_t m_new = nb - 1u;
                                    uint16_t *piv_cur = piv_all + m_new * 256u;
                                    uint8_t  *in_cur  = in_bm_all + m_new * 512u;

                                    for (uint32_t c = 0u; c < n_cols; ++c) {
                                        ord_bm[c] = static_cast<uint16_t>(c);
                                        uint32_t cnt = 0u;
                                        for (uint32_t pm = 0u; pm < m_new; ++pm) {
                                            cnt += in_bm_all[pm * 512u + c];
                                        }
                                        const bool is_clean =
                                            (get_bit_le64(top_e.cw_4w, c) == get_bit_le64(guide_hard, c)) &&
                                            (guide_abs[c] > 0u);
                                        if (is_clean) {
                                            key_bm[c] = static_cast<int32_t>(
                                                (nb * static_cast<uint32_t>(guide_abs[c])) / (cnt + 1u));
                                        } else {
                                            const bool raw_clean = (get_bit_le64(top_e.cw_4w, c) == get_bit_le64(chan_hard_words, c));
                                            key_bm[c] = raw_clean ? 0 : -1;
                                        }
                                    }
                                    for (uint32_t idx = 1u; idx < n_cols; ++idx) {
                                        const uint16_t c_val = ord_bm[idx];
                                        const int32_t  k_val = key_bm[c_val];
                                        const uint16_t r_val = chan_abs_q8[c_val];
                                        uint32_t pos = idx;
                                        while (pos > 0u) {
                                            const uint16_t prev_c = ord_bm[pos - 1u];
                                            const bool better = (key_bm[prev_c] != k_val)
                                                ? (k_val > key_bm[prev_c])
                                                : (r_val > chan_abs_q8[prev_c]);
                                            if (!better) break;
                                            ord_bm[pos] = prev_c;
                                            --pos;
                                        }
                                        ord_bm[pos] = c_val;
                                    }

                                    memcpy(r4_bm, use_r4, static_cast<size_t>(use_k) * 32u);
                                    const uint32_t km_eff = ltbl->gauss_jordan_rref_256(
                                        use_k, n_cols, ord_bm, r4_bm, piv_cur, npiv_bm);
                                    if (km_eff != use_k) break;

                                    // Sort piv_cur (and r4_bm) ascending by guide_abs (tie-broken by chan_abs_q8)
                                    // so 0..m4_cap-1 are the true weakest post-dual pivots of basis m_new!
                                    for (uint32_t i = 1u; i < use_k; ++i) {
                                        const uint16_t pc_k = piv_cur[i];
                                        const uint16_t ga_k = guide_abs[pc_k];
                                        const uint16_t ca_k = chan_abs_q8[pc_k];
                                        const uint64_t rw0 = r4_bm[4u * i + 0u];
                                        const uint64_t rw1 = r4_bm[4u * i + 1u];
                                        const uint64_t rw2 = r4_bm[4u * i + 2u];
                                        const uint64_t rw3 = r4_bm[4u * i + 3u];
                                        uint32_t pos = i;
                                        while (pos > 0u) {
                                            const uint16_t prev_p = piv_cur[pos - 1u];
                                            const bool gt = (guide_abs[prev_p] != ga_k)
                                                ? (guide_abs[prev_p] > ga_k)
                                                : (chan_abs_q8[prev_p] > ca_k);
                                            if (!gt) break;
                                            piv_cur[pos] = prev_p;
                                            r4_bm[4u * pos + 0u] = r4_bm[4u * (pos - 1u) + 0u];
                                            r4_bm[4u * pos + 1u] = r4_bm[4u * (pos - 1u) + 1u];
                                            r4_bm[4u * pos + 2u] = r4_bm[4u * (pos - 1u) + 2u];
                                            r4_bm[4u * pos + 3u] = r4_bm[4u * (pos - 1u) + 3u];
                                            --pos;
                                        }
                                        piv_cur[pos] = pc_k;
                                        r4_bm[4u * pos + 0u] = rw0;
                                        r4_bm[4u * pos + 1u] = rw1;
                                        r4_bm[4u * pos + 2u] = rw2;
                                        r4_bm[4u * pos + 3u] = rw3;
                                    }
                                    const uint32_t cur_m4_cap = do_w4 ? m4_cap : 0u;
                                    const uint32_t cur_m5_cap = (nb <= 8u) ? m5_cap : 0u;
                                    m4_cap_bm[m_new] = cur_m4_cap;
                                    m5_cap_bm[m_new] = cur_m5_cap;
                                    m6_cap_bm[m_new] = 0u;
                                    if (use_k <= 128u) memcpy(r4_all + m_new * 128u * 4u, r4_bm, static_cast<size_t>(use_k) * 32u);
                                    uint64_t *cur_pm  = piv_mask_all  + m_new * 4u;
                                    uint64_t *cur_s3m = str3_mask_all + m_new * 4u;
                                    uint64_t *cur_s4m = str4_mask_all + m_new * 4u;
                                    uint64_t *cur_s5m = str5_mask_all + m_new * 4u;
                                    for (uint32_t i = 0u; i < use_k; ++i) {
                                        const uint16_t pc = piv_cur[i];
                                        in_cur[pc] = 1u;
                                        cur_pm[pc >> 6u] |= (uint64_t{1} << (pc & 63u));
                                        if (i >= m3_cap) cur_s3m[pc >> 6u] |= (uint64_t{1} << (pc & 63u));
                                        if (i >= cur_m4_cap) cur_s4m[pc >> 6u] |= (uint64_t{1} << (pc & 63u));
                                        if (cur_m5_cap > 0u && i >= cur_m5_cap) cur_s5m[pc >> 6u] |= (uint64_t{1} << (pc & 63u));
                                    }

                                    ltbl->osd_prep_gnp_luts(
                                        r4_bm, use_k, npiv_bm, w_m_np, chan_abs_q8, g_np, lut_lo, lut_mid, lut_top);

                                    int32_t bm_base_piv = 0;
                                    for (uint32_t i = 0u; i < use_k; ++i) {
                                        const uint16_t pcol = piv_cur[i];
                                        const int32_t cm = static_cast<int32_t>(chan_abs_q8[pcol]);
                                        if (get_bit_le64(top_e.cw_4w, pcol) == get_bit_le64(chan_hard_words, pcol)) {
                                            bm_pdelta[i] = cm;
                                        } else {
                                            bm_base_piv += cm;
                                            bm_pdelta[i] = -cm;
                                        }
                                    }
                                    uint64_t bm_d_np[3] = { 0ULL, 0ULL, 0ULL };
                                    for (uint32_t b = 0u; b < w_m_np; ++b) {
                                        const uint16_t npc = npiv_bm[b];
                                        if (get_bit_le64(wd_4w, npc) != 0u) {
                                            bm_d_np[b >> 6u] |= (uint64_t{1} << (b & 63u));
                                        }
                                    }

                                    int64_t vm_shells_hi = BOBCAT_LOG_ZERO;
                                    LogAddHiTree vm_tree;
                                    uint64_t vm_skipped = 0ULL;
                                    const int64_t vm_cutoff_hi = (top_win_lo - strict_odds_q16) - int64_t{42} * int64_t{65536};
                                    uint32_t bm_cnt = 0u;
                                    auto flush_bm = [&]() noexcept {
                                        if (bm_cnt == 0u) return;
                                        for (uint32_t c = bm_cnt; c < 16u; ++c) {
                                            for (uint32_t w = 0u; w < w_np_words; ++w) batch_words[w * 16u + c] = 0ULL;
                                            batch_piv_dis[c] = 0u;
                                        }
                                        ltbl->tep_score_batch16(
                                            batch_words, w_np_words, lut_lo, lut_mid, lut_top,
                                            batch_piv_dis, xpose_scratch, batch_out_dis);
                                        uint8_t tmp_u8[16];
                                        bool ref_ready = false;
                                        int64_t cached_vm_hi = BOBCAT_LOG_ZERO;
                                        for (uint32_t c = 0u; c < bm_cnt; ++c) {
                                            const int64_t dis_c = static_cast<int64_t>(batch_out_dis[c]);
                                            const int64_t item_hi = common_minus_prior_hi - dis_c * int64_t{256};
                                            if (item_hi < vm_cutoff_hi) { ++vm_skipped; continue; }
                                            if (!ref_ready) { cached_vm_hi = vm_tree.value(); ref_ready = true; }
                                            vm_shells_hi = cached_vm_hi;
                                            const uint64_t meta = batch_meta[c];
                                            const uint32_t wt = static_cast<uint32_t>(meta & 0xFULL);
                                            const int64_t ref_shell_hi = (vm_shells_hi > (top_win_lo - strict_odds_q16))
                                                ? vm_shells_hi
                                                : (top_win_lo - strict_odds_q16);
                                            if (item_hi >= (ref_shell_hi - int64_t{23} * int64_t{65536})) {
                                                uint64_t diff_c[4] = { 0ULL, 0ULL, 0ULL, 0ULL };
                                                if ((meta & (uint64_t{1} << 63u)) != 0ULL) {
                                                    for (uint32_t f = 0u; f < 6u; ++f) {
                                                        const uint32_t ri = static_cast<uint32_t>((meta >> (6u * f)) & 0x3FULL);
                                                        diff_c[0] ^= r4_bm[4u * ri + 0u];
                                                        diff_c[1] ^= r4_bm[4u * ri + 1u];
                                                        diff_c[2] ^= r4_bm[4u * ri + 2u];
                                                        diff_c[3] ^= r4_bm[4u * ri + 3u];
                                                    }
                                                } else if ((meta & 0x80000000ULL) != 0ULL) {
                                                    for (uint32_t f = 0u; f < 5u; ++f) {
                                                        const uint32_t ri = (meta >> (6u * f)) & 0x3Fu;
                                                        diff_c[0] ^= r4_bm[4u * ri + 0u];
                                                        diff_c[1] ^= r4_bm[4u * ri + 1u];
                                                        diff_c[2] ^= r4_bm[4u * ri + 2u];
                                                        diff_c[3] ^= r4_bm[4u * ri + 3u];
                                                    }
                                                } else if (wt <= 3u) {
                                                    for (uint32_t f = 0u; f < wt; ++f) {
                                                        const uint32_t ri = (meta >> (8u * (f + 1u))) & 0xFFu;
                                                        diff_c[0] ^= r4_bm[4u * ri + 0u];
                                                        diff_c[1] ^= r4_bm[4u * ri + 1u];
                                                        diff_c[2] ^= r4_bm[4u * ri + 2u];
                                                        diff_c[3] ^= r4_bm[4u * ri + 3u];
                                                    }
                                                } else {
                                                    for (uint32_t f = 0u; f < 4u; ++f) {
                                                        const uint32_t ri = (meta >> (4u + 7u * f)) & 0x7Fu;
                                                        diff_c[0] ^= r4_bm[4u * ri + 0u];
                                                        diff_c[1] ^= r4_bm[4u * ri + 1u];
                                                        diff_c[2] ^= r4_bm[4u * ri + 2u];
                                                        diff_c[3] ^= r4_bm[4u * ri + 3u];
                                                    }
                                                }
                                                bool already_visited = false;
                                                for (uint32_t pm = 0u; pm < m_new; ++pm) {
                                                    const uint64_t *pm_piv  = piv_mask_all  + pm * 4u;
                                                    const uint64_t *pm_str3 = str3_mask_all + pm * 4u;
                                                    const uint64_t *pm_str4 = str4_mask_all + pm * 4u;
                                                    const uint64_t *pm_str5 = str5_mask_all + pm * 4u;
                                                    const uint64_t *pm_str6 = str6_mask_all + pm * 4u;
                                                    const uint32_t wt_p = static_cast<uint32_t>(
                                                        popcount64(diff_c[0] & pm_piv[0]) +
                                                        popcount64(diff_c[1] & pm_piv[1]) +
                                                        popcount64(diff_c[2] & pm_piv[2]) +
                                                        popcount64(diff_c[3] & pm_piv[3]));
                                                    if (wt_p <= 2u ||
                                                        (wt_p == 3u && ((diff_c[0] & pm_str3[0]) | (diff_c[1] & pm_str3[1]) |
                                                                        (diff_c[2] & pm_str3[2]) | (diff_c[3] & pm_str3[3])) == 0ULL) ||
                                                        (do_w4 && wt_p == 4u && ((diff_c[0] & pm_str4[0]) | (diff_c[1] & pm_str4[1]) |
                                                                                 (diff_c[2] & pm_str4[2]) | (diff_c[3] & pm_str4[3])) == 0ULL) ||
                                                        (m5_cap_bm[pm] > 0u && wt_p == 5u && ((diff_c[0] & pm_str5[0]) | (diff_c[1] & pm_str5[1]) |
                                                                                       (diff_c[2] & pm_str5[2]) | (diff_c[3] & pm_str5[3])) == 0ULL) ||
                                                        (m6_cap_bm[pm] > 0u && wt_p == 6u && ((diff_c[0] & pm_str6[0]) | (diff_c[1] & pm_str6[1]) |
                                                                                       (diff_c[2] & pm_str6[2]) | (diff_c[3] & pm_str6[3])) == 0ULL)) {
                                                        already_visited = true;
                                                        break;
                                                    }
                                                }
                                                if (already_visited) continue;
                                                const uint64_t cw_c[4] = {
                                                    top_e.cw_4w[0] ^ diff_c[0],
                                                    top_e.cw_4w[1] ^ diff_c[1],
                                                    top_e.cw_4w[2] ^ diff_c[2],
                                                    top_e.cw_4w[3] ^ diff_c[3]
                                                };
                                                if (hs.len > 1u && dis_c <= max_sl_dis) {
                                                    bool in_sl = false;
                                                    for (uint32_t s = 0u; s < hs.len; ++s) {
                                                        if (cw4_equal(shortlist[s].cw_4w, cw_c)) { in_sl = true; break; }
                                                    }
                                                    if (in_sl) continue;
                                                }
                                                if ((spec->outer_kind == kOuterHash8Msk80 || fold_crc) &&
                                                    !extract_and_verify_outer(*spec, fold_crc, cw_c, tmp_u8)) {
                                                    continue;
                                                }
                                            }
                                            vm_tree.push(item_hi);
                                            ref_ready = false;
                                        }
                                        bm_cnt = 0u;
                                    };
                                    auto push_bm = [&](uint64_t np0, uint64_t np1, uint64_t np2, int32_t pcost, uint32_t meta) noexcept {
                                        batch_words[bm_cnt] = np0;
                                        if (w_np_words >= 2u) {
                                            batch_words[16u + bm_cnt] = np1;
                                            if (w_np_words >= 3u) batch_words[32u + bm_cnt] = np2;
                                        }
                                        batch_piv_dis[bm_cnt] = static_cast<uint32_t>(pcost);
                                        batch_meta[bm_cnt] = meta;
                                        if (++bm_cnt == 16u) flush_bm();
                                    };

                                    for (uint32_t i = 0u; i < use_k; ++i) {
                                        push_bm(bm_d_np[0] ^ g_np[0u * 256u + i], bm_d_np[1] ^ g_np[1u * 256u + i],
                                                bm_d_np[2] ^ g_np[2u * 256u + i], bm_base_piv + bm_pdelta[i], 1u | (i << 8u));
                                    }
                                    for (uint32_t j = 1u; j < use_k; ++j) {
                                        const uint64_t nj0 = bm_d_np[0] ^ g_np[0u * 256u + j];
                                        const uint64_t nj1 = bm_d_np[1] ^ g_np[1u * 256u + j];
                                        const uint64_t nj2 = bm_d_np[2] ^ g_np[2u * 256u + j];
                                        const int32_t cj = bm_base_piv + bm_pdelta[j];
                                        const uint32_t mj = 2u | (j << 16u);
                                        for (uint32_t i = 0u; i < j; ++i) {
                                            push_bm(nj0 ^ g_np[0u * 256u + i], nj1 ^ g_np[1u * 256u + i],
                                                    nj2 ^ g_np[2u * 256u + i], cj + bm_pdelta[i], mj | (i << 8u));
                                        }
                                    }
                                    for (uint32_t l = 2u; l < m3_cap; ++l) {
                                        const uint64_t nl0 = bm_d_np[0] ^ g_np[0u * 256u + l];
                                        const uint64_t nl1 = bm_d_np[1] ^ g_np[1u * 256u + l];
                                        const uint64_t nl2 = bm_d_np[2] ^ g_np[2u * 256u + l];
                                        const int32_t cl = bm_base_piv + bm_pdelta[l];
                                        const uint32_t ml = 3u | (l << 24u);
                                        for (uint32_t j = 1u; j < l; ++j) {
                                            const uint64_t nlj0 = nl0 ^ g_np[0u * 256u + j];
                                            const uint64_t nlj1 = nl1 ^ g_np[1u * 256u + j];
                                            const uint64_t nlj2 = nl2 ^ g_np[2u * 256u + j];
                                            const int32_t clj = cl + bm_pdelta[j];
                                            const uint32_t mlj = ml | (j << 16u);
                                            for (uint32_t i = 0u; i < j; ++i) {
                                                push_bm(nlj0 ^ g_np[0u * 256u + i], nlj1 ^ g_np[1u * 256u + i],
                                                        nlj2 ^ g_np[2u * 256u + i], clj + bm_pdelta[i], mlj | (i << 8u));
                                            }
                                        }
                                    }
                                    if (do_w4) {
                                        for (uint32_t q = 3u; q < cur_m4_cap; ++q) {
                                            const uint64_t nq0 = bm_d_np[0] ^ g_np[0u * 256u + q];
                                            const uint64_t nq1 = bm_d_np[1] ^ g_np[1u * 256u + q];
                                            const uint64_t nq2 = bm_d_np[2] ^ g_np[2u * 256u + q];
                                            const int32_t cq = bm_base_piv + bm_pdelta[q];
                                            const uint32_t mq = 4u | (q << 25u);
                                            for (uint32_t l = 2u; l < q; ++l) {
                                                const uint64_t nql0 = nq0 ^ g_np[0u * 256u + l];
                                                const uint64_t nql1 = nq1 ^ g_np[1u * 256u + l];
                                                const uint64_t nql2 = nq2 ^ g_np[2u * 256u + l];
                                                const int32_t cql = cq + bm_pdelta[l];
                                                const uint32_t mql = mq | (l << 18u);
                                                for (uint32_t j = 1u; j < l; ++j) {
                                                    const uint64_t nqlj0 = nql0 ^ g_np[0u * 256u + j];
                                                    const uint64_t nqlj1 = nql1 ^ g_np[1u * 256u + j];
                                                    const uint64_t nqlj2 = nql2 ^ g_np[2u * 256u + j];
                                                    const int32_t cqlj = cql + bm_pdelta[j];
                                                    const uint32_t mqlj = mql | (j << 11u);
                                                    for (uint32_t i = 0u; i < j; ++i) {
                                                        push_bm(nqlj0 ^ g_np[0u * 256u + i], nqlj1 ^ g_np[1u * 256u + i],
                                                                nqlj2 ^ g_np[2u * 256u + i], cqlj + bm_pdelta[i], mqlj | (i << 4u));
                                                    }
                                                }
                                            }
                                        }
                                    }
                                    if (cur_m5_cap >= 5u) {
                                        for (uint32_t r5 = 4u; r5 < cur_m5_cap; ++r5) {
                                            const uint64_t nr0 = bm_d_np[0] ^ g_np[0u * 256u + r5];
                                            const uint64_t nr1 = bm_d_np[1] ^ g_np[1u * 256u + r5];
                                            const uint64_t nr2 = bm_d_np[2] ^ g_np[2u * 256u + r5];
                                            const int32_t cr = bm_base_piv + bm_pdelta[r5];
                                            const uint32_t mr = 0x80000000u | (r5 << 24u);
                                            for (uint32_t q = 3u; q < r5; ++q) {
                                                const uint64_t nq0 = nr0 ^ g_np[0u * 256u + q];
                                                const uint64_t nq1 = nr1 ^ g_np[1u * 256u + q];
                                                const uint64_t nq2 = nr2 ^ g_np[2u * 256u + q];
                                                const int32_t cq = cr + bm_pdelta[q];
                                                const uint32_t mq = mr | (q << 18u);
                                                for (uint32_t l = 2u; l < q; ++l) {
                                                    const uint64_t nql0 = nq0 ^ g_np[0u * 256u + l];
                                                    const uint64_t nql1 = nq1 ^ g_np[1u * 256u + l];
                                                    const uint64_t nql2 = nq2 ^ g_np[2u * 256u + l];
                                                    const int32_t cql = cq + bm_pdelta[l];
                                                    const uint32_t mql = mq | (l << 12u);
                                                    for (uint32_t j = 1u; j < l; ++j) {
                                                        const uint64_t nqlj0 = nql0 ^ g_np[0u * 256u + j];
                                                        const uint64_t nqlj1 = nql1 ^ g_np[1u * 256u + j];
                                                        const uint64_t nqlj2 = nql2 ^ g_np[2u * 256u + j];
                                                        const int32_t cqlj = cql + bm_pdelta[j];
                                                        const uint32_t mqlj = mql | (j << 6u);
                                                        for (uint32_t i = 0u; i < j; ++i) {
                                                            push_bm(nqlj0 ^ g_np[0u * 256u + i], nqlj1 ^ g_np[1u * 256u + i],
                                                                    nqlj2 ^ g_np[2u * 256u + i], cqlj + bm_pdelta[i], mqlj | i);
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                    flush_bm();
                                    vm_tree.push_skipped_upper_bound(vm_cutoff_hi, vm_skipped);
                                    vm_shells_hi = vm_tree.value();
                                    v_union_hi = verify::logadd_hi_q16(v_union_hi, vm_shells_hi);
                                    if ((top_win_lo - v_union_hi) < strict_odds_q16) {
                                        break;
                                    }

                                    memset(prot_union, 0, 512u);
                                    for (uint32_t c = 0u; c < parent.n; ++c) {
                                        uint32_t cnt = 0u;
                                        for (uint32_t pm = 0u; pm < nb; ++pm) {
                                            cnt += in_bm_all[pm * 512u + c];
                                        }
                                        prot_union[c] = static_cast<uint8_t>(cnt);
                                    }

                                    if (nb > 4u && nb != 6u && nb != 8u && nb != 10u && nb != 12u && nb != 16u && nb != 20u && nb != 24u && nb != eff_max_bases) {
                                        continue;
                                    }
                                    static constexpr int32_t kMbQuarters[4] = { 0, 2, 3, 4 };
                                    const uint32_t n_mb_q = (spec->outer_kind == kOuterNone) ? 4u : 1u;
                                    const uint32_t n_mb_s = (spec->outer_kind == kOuterNone || is_datac0_o2) ? 2u : 1u;
                                    int64_t best_unvis_nb_hi = int64_t{1} << 60;
                                    for (uint32_t qi = 0u; qi < n_mb_q; ++qi) {
                                        const int64_t mb_dual_q8 = compute_ldpc_dual_reweight_q8(
                                            parent, spec->s_sent, top_e.cw_4w, chan_hard_words, chan_abs_q8,
                                            w_err_rem, w_clean_rem, w_eff_hard, w_eff_abs,
                                            (kMbQuarters[qi] == 0) ? nullptr : prot_union, kMbQuarters[qi], spec);
                                        const int64_t mb_base = common_minus_prior_hi - mb_dual_q8 * int64_t{256};

                                        // Evaluate both uncapped pivot share (mode 0) and 2x-capped pivot share with
                                        // surplus weight spilled into non-pivot parity checks of the other bases (mode 1)!
                                        for (uint32_t sm = 0u; sm < n_mb_s; ++sm) {
                                            int64_t sum_um_rel = 0;
                                            bool any_zero = false;
                                            for (uint32_t pm = 0u; pm < nb; ++pm) {
                                                const uint16_t *piv_pm = piv_all + pm * 256u;
                                                const uint8_t  *in_pm  = in_bm_all + pm * 512u;
                                                for (uint32_t c = 0u; c < parent.n; ++c) {
                                                    const uint32_t cnt = prot_union[c];
                                                    const uint32_t tot_w = nb * static_cast<uint32_t>(w_eff_abs[c]);
                                                    uint32_t val = 0u;
                                                    if (cnt == 0u) {
                                                        val = static_cast<uint32_t>(w_eff_abs[c]);
                                                    } else if (sm == 0u || cnt == nb) {
                                                        if (in_pm[c] != 0u) val = tot_w / cnt;
                                                    } else if (sm == 1u) {
                                                        const uint32_t piv_share = (2u * tot_w) / (3u * cnt);
                                                        if (in_pm[c] != 0u) val = piv_share;
                                                        else val = (tot_w - cnt * piv_share) / (nb - cnt);
                                                    } else {
                                                        const uint32_t piv_share = tot_w / (2u * cnt);
                                                        if (in_pm[c] != 0u) val = piv_share;
                                                        else val = (tot_w - cnt * piv_share) / (nb - cnt);
                                                    }
                                                    eff_bm_abs[c] = val;
                                                }
                                                const int64_t um_rel = do_w4
                                                    ? compute_disjoint_check_osd4_unvisited_q16(
                                                        parent, spec->s_sent, piv_pm, use_k, top_e.cw_4w,
                                                        w_eff_hard, eff_bm_abs, /*base_hi_q16=*/0, w_col_flags, rem_bm_par, m4_cap_bm[pm], spec, (use_k <= 128u ? (r4_all + pm * 128u * 4u) : nullptr), m5_cap_bm[pm], m6_cap_bm[pm], dp_buf_k9, 7u)
                                                    : [&]() noexcept -> int64_t {
                                                        uint16_t e16[512];
                                                        for (uint32_t c = 0u; c < parent.n; ++c) {
                                                            e16[c] = (eff_bm_abs[c] > 65535u) ? uint16_t{65535} : static_cast<uint16_t>(eff_bm_abs[c]);
                                                        }
                                                        return compute_disjoint_check_osd3_unvisited_q16(
                                                            parent, spec->s_sent, piv_pm, use_k, top_e.cw_4w,
                                                            w_eff_hard, e16, /*base_hi_q16=*/0, w_col_flags, w_rem_par, m3_cap);
                                                    }();
                                                if (um_rel == BOBCAT_LOG_ZERO) { any_zero = true; break; }
                                                sum_um_rel += um_rel;
                                            }
                                            if (any_zero) {
                                                best_unvis_nb_hi = BOBCAT_LOG_ZERO;
                                                break;
                                            }
                                            const int64_t cand_nb_hi = mb_base + ceil_div_pos_s64(sum_um_rel, static_cast<int64_t>(nb));
                                            if (cand_nb_hi < best_unvis_nb_hi) {
                                                best_unvis_nb_hi = cand_nb_hi;
                                            }
                                        }
                                        if (best_unvis_nb_hi == BOBCAT_LOG_ZERO) break;
                                    }
                                    const int64_t total_nb_hi = verify::logadd_hi_q16(v_union_hi, best_unvis_nb_hi);
                                    if (total_nb_hi < final_osd_omitted_hi) {
                                        final_osd_omitted_hi = total_nb_hi;
                                    }
                                }
                                uint32_t nb_built = 1u;
                                for (uint32_t bchk = 1u; bchk < 8u; ++bchk) {
                                    if ((piv_mask_all[bchk * 4u + 0u] | piv_mask_all[bchk * 4u + 1u]) != 0ULL) ++nb_built;
                                    else break;
                                }
                                auto run_deep_mb_stage = [&](uint32_t target_m6, int64_t min_slack_bits, uint32_t max_nb_use) noexcept {
                                    const uint32_t nb_use = (nb_built < max_nb_use) ? nb_built : max_nb_use;
                                    if (!(do_w4 && spec->graph_id == BOBCAT_LDPC_TC128 && nb_use >= 4u && use_k <= 64u &&
                                          (top_win_lo - v_union_hi) >= (strict_odds_q16 + int64_t{6} * int64_t{65536}) &&
                                          (top_win_lo - final_osd_omitted_hi) < need_odds_q16 &&
                                          (top_win_lo - final_osd_omitted_hi) >= (strict_odds_q16 - min_slack_bits * int64_t{65536}))) {
                                        return;
                                    }
                                    const uint32_t m6_deep = (use_k < target_m6) ? use_k : target_m6;
                                    for (uint32_t bm_i = 0u; bm_i < nb_use && (top_win_lo - v_union_hi) >= strict_odds_q16; ++bm_i) {
                                        const uint16_t *piv_bi = piv_all + bm_i * 256u;
                                        const uint64_t *r4_bi  = r4_all  + bm_i * 128u * 4u;
                                        const uint32_t prev_m5 = m5_cap_bm[bm_i];
                                        const uint32_t prev_m6 = m6_cap_bm[bm_i];
                                        uint32_t np_cnt_b = 0u;
                                        for (uint32_t c = 0u; c < n_cols; ++c) {
                                            if (in_bm_all[bm_i * 512u + c] == 0u) npiv_bm[np_cnt_b++] = static_cast<uint16_t>(c);
                                        }
                                        memcpy(r4_bm, r4_bi, static_cast<size_t>(use_k) * 32u);
                                        ltbl->osd_prep_gnp_luts(
                                            r4_bm, use_k, npiv_bm, w_m_np, chan_abs_q8, g_np, lut_lo, lut_mid, lut_top);
                                        int32_t bm_base_piv = 0;
                                        for (uint32_t i = 0u; i < use_k; ++i) {
                                            const uint16_t pcol = piv_bi[i];
                                            const int32_t cm = static_cast<int32_t>(chan_abs_q8[pcol]);
                                            if (get_bit_le64(top_e.cw_4w, pcol) == get_bit_le64(chan_hard_words, pcol)) bm_pdelta[i] = cm;
                                            else { bm_base_piv += cm; bm_pdelta[i] = -cm; }
                                        }
                                        uint64_t bm_d_np[3] = { 0ULL, 0ULL, 0ULL };
                                        for (uint32_t b = 0u; b < w_m_np; ++b) {
                                            if (get_bit_le64(wd_4w, npiv_bm[b]) != 0u) bm_d_np[b >> 6u] |= (uint64_t{1} << (b & 63u));
                                        }
                                        const uint32_t m_new = bm_i;
                                        int64_t vm_shells_hi = BOBCAT_LOG_ZERO;
                                        LogAddHiTree vm_tree;
                                        uint64_t deep_skipped = 0ULL;
                                        const int64_t deep_cutoff_hi = (top_win_lo - strict_odds_q16) - int64_t{42} * int64_t{65536};
                                        uint32_t bm_cnt = 0u;
                                        auto flush_deep = [&]() noexcept {
                                            if (bm_cnt == 0u) return;
                                            for (uint32_t c = bm_cnt; c < 16u; ++c) {
                                                for (uint32_t w = 0u; w < w_np_words; ++w) batch_words[w * 16u + c] = 0ULL;
                                                batch_piv_dis[c] = 0u;
                                            }
                                            ltbl->tep_score_batch16(
                                                batch_words, w_np_words, lut_lo, lut_mid, lut_top,
                                                batch_piv_dis, xpose_scratch, batch_out_dis);
                                            bool ref_ready = false;
                                            int64_t cached_sh = BOBCAT_LOG_ZERO;
                                            for (uint32_t c = 0u; c < bm_cnt; ++c) {
                                                const int64_t dis_c = static_cast<int64_t>(batch_out_dis[c]);
                                                const int64_t item_hi = common_minus_prior_hi - dis_c * int64_t{256};
                                                if (item_hi < deep_cutoff_hi) { ++deep_skipped; continue; }
                                                if (!ref_ready) { cached_sh = vm_tree.value(); ref_ready = true; }
                                                vm_shells_hi = cached_sh;
                                                const uint64_t meta = deep_batch_meta[c];
                                                const int64_t ref_sh = (vm_shells_hi > (top_win_lo - strict_odds_q16))
                                                    ? vm_shells_hi : (top_win_lo - strict_odds_q16);
                                                if (item_hi >= (ref_sh - int64_t{23} * int64_t{65536})) {
                                                    uint64_t diff_c[4] = { 0ULL, 0ULL, 0ULL, 0ULL };
                                                    if (unpack_and_dedup_deep_batch_meta(
                                                            meta, r4_bm, m_new, nb_built,
                                                            piv_mask_all, str5_mask_all, str6_mask_all,
                                                            m5_cap_bm, m6_cap_bm, diff_c)) {
                                                        continue;
                                                    }
                                                    const uint64_t cw_c[4] = {
                                                        top_e.cw_4w[0] ^ diff_c[0], top_e.cw_4w[1] ^ diff_c[1],
                                                        top_e.cw_4w[2] ^ diff_c[2], top_e.cw_4w[3] ^ diff_c[3]
                                                    };
                                                    if (hs.len > 1u && dis_c <= max_sl_dis) {
                                                        bool in_sl = false;
                                                        for (uint32_t s = 0u; s < hs.len; ++s) if (cw4_equal(shortlist[s].cw_4w, cw_c)) { in_sl = true; break; }
                                                        if (in_sl) continue;
                                                    }
                                                }
                                                vm_tree.push(item_hi);
                                                ref_ready = false;
                                            }
                                            bm_cnt = 0u;
                                        };
                                        auto push_deep = [&](uint64_t np0, uint64_t np1, int32_t pcost, uint64_t meta) noexcept {
                                            batch_words[bm_cnt] = np0;
                                            if (w_np_words >= 2u) batch_words[16u + bm_cnt] = np1;
                                            batch_piv_dis[bm_cnt] = static_cast<uint32_t>(pcost);
                                            deep_batch_meta[bm_cnt] = meta;
                                            if (++bm_cnt == 16u) flush_deep();
                                        };
                                        bool all_pdelta_nonneg = true;
                                        for (uint32_t i = 0u; i < use_k; ++i) {
                                            if (bm_pdelta[i] < 0) { all_pdelta_nonneg = false; break; }
                                        }
                                        for (uint32_t r5 = (prev_m5 < 4u ? 4u : prev_m5); r5 < use_k; ++r5) {
                                            const int32_t cr = bm_base_piv + bm_pdelta[r5];
                                            if (all_pdelta_nonneg && (common_minus_prior_hi - static_cast<int64_t>(cr) * int64_t{256}) < deep_cutoff_hi) {
                                                deep_skipped += (static_cast<uint64_t>(r5) * (r5 - 1u) * (r5 - 2u) * (r5 - 3u)) / 24ULL;
                                                continue;
                                            }
                                            const uint64_t nr0 = bm_d_np[0] ^ g_np[0u * 256u + r5];
                                            const uint64_t nr1 = bm_d_np[1] ^ g_np[1u * 256u + r5];
                                            const uint64_t mr = 0x80000000ULL | (static_cast<uint64_t>(r5) << 24u);
                                            for (uint32_t q = 3u; q < r5; ++q) {
                                                const int32_t cq = cr + bm_pdelta[q];
                                                if (all_pdelta_nonneg && (common_minus_prior_hi - static_cast<int64_t>(cq) * int64_t{256}) < deep_cutoff_hi) {
                                                    deep_skipped += (static_cast<uint64_t>(q) * (q - 1u) * (q - 2u)) / 6ULL;
                                                    continue;
                                                }
                                                const uint64_t nq0 = nr0 ^ g_np[0u * 256u + q];
                                                const uint64_t nq1 = nr1 ^ g_np[1u * 256u + q];
                                                const uint64_t mq = mr | (static_cast<uint64_t>(q) << 18u);
                                                for (uint32_t l = 2u; l < q; ++l) {
                                                    const int32_t cql = cq + bm_pdelta[l];
                                                    if (all_pdelta_nonneg && (common_minus_prior_hi - static_cast<int64_t>(cql) * int64_t{256}) < deep_cutoff_hi) {
                                                        deep_skipped += (static_cast<uint64_t>(l) * (l - 1u)) >> 1u;
                                                        continue;
                                                    }
                                                    const uint64_t nql0 = nq0 ^ g_np[0u * 256u + l];
                                                    const uint64_t nql1 = nq1 ^ g_np[1u * 256u + l];
                                                    const uint64_t mql = mq | (static_cast<uint64_t>(l) << 12u);
                                                    for (uint32_t j = 1u; j < l; ++j) {
                                                        const uint64_t nqlj0 = nql0 ^ g_np[0u * 256u + j];
                                                        const uint64_t nqlj1 = nql1 ^ g_np[1u * 256u + j];
                                                        const int32_t cqlj = cql + bm_pdelta[j];
                                                        const uint64_t mqlj = mql | (static_cast<uint64_t>(j) << 6u);
                                                        for (uint32_t i = 0u; i < j; ++i) {
                                                            push_deep(nqlj0 ^ g_np[0u * 256u + i], nqlj1 ^ g_np[1u * 256u + i], cqlj + bm_pdelta[i], mqlj | i);
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                        const uint32_t s6_start = (prev_m6 < 5u) ? 5u : prev_m6;
                                        for (uint32_t s6 = s6_start; s6 < m6_deep; ++s6) {
                                            const int32_t cs = bm_base_piv + bm_pdelta[s6];
                                            if (all_pdelta_nonneg && (common_minus_prior_hi - static_cast<int64_t>(cs) * int64_t{256}) < deep_cutoff_hi) {
                                                deep_skipped += (static_cast<uint64_t>(s6) * (s6 - 1u) * (s6 - 2u) * (s6 - 3u) * (s6 - 4u)) / 120ULL;
                                                continue;
                                            }
                                            const uint64_t ns0 = bm_d_np[0] ^ g_np[0u * 256u + s6];
                                            const uint64_t ns1 = bm_d_np[1] ^ g_np[1u * 256u + s6];
                                            const uint64_t ms = (uint64_t{1} << 63u) | (static_cast<uint64_t>(s6) << 30u);
                                            for (uint32_t r5 = 4u; r5 < s6; ++r5) {
                                                const int32_t cr = cs + bm_pdelta[r5];
                                                if (all_pdelta_nonneg && (common_minus_prior_hi - static_cast<int64_t>(cr) * int64_t{256}) < deep_cutoff_hi) {
                                                    deep_skipped += (static_cast<uint64_t>(r5) * (r5 - 1u) * (r5 - 2u) * (r5 - 3u)) / 24ULL;
                                                    continue;
                                                }
                                                const uint64_t nr0 = ns0 ^ g_np[0u * 256u + r5];
                                                const uint64_t nr1 = ns1 ^ g_np[1u * 256u + r5];
                                                const uint64_t mr = ms | (static_cast<uint64_t>(r5) << 24u);
                                                for (uint32_t q = 3u; q < r5; ++q) {
                                                    const int32_t cq = cr + bm_pdelta[q];
                                                    if (all_pdelta_nonneg && (common_minus_prior_hi - static_cast<int64_t>(cq) * int64_t{256}) < deep_cutoff_hi) {
                                                        deep_skipped += (static_cast<uint64_t>(q) * (q - 1u) * (q - 2u)) / 6ULL;
                                                        continue;
                                                    }
                                                    const uint64_t nq0 = nr0 ^ g_np[0u * 256u + q];
                                                    const uint64_t nq1 = nr1 ^ g_np[1u * 256u + q];
                                                    const uint64_t mq = mr | (static_cast<uint64_t>(q) << 18u);
                                                    for (uint32_t l = 2u; l < q; ++l) {
                                                        const int32_t cql = cq + bm_pdelta[l];
                                                        if (all_pdelta_nonneg && (common_minus_prior_hi - static_cast<int64_t>(cql) * int64_t{256}) < deep_cutoff_hi) {
                                                            deep_skipped += (static_cast<uint64_t>(l) * (l - 1u)) >> 1u;
                                                            continue;
                                                        }
                                                        const uint64_t nql0 = nq0 ^ g_np[0u * 256u + l];
                                                        const uint64_t nql1 = nq1 ^ g_np[1u * 256u + l];
                                                        const uint64_t mql = mq | (static_cast<uint64_t>(l) << 12u);
                                                        for (uint32_t j = 1u; j < l; ++j) {
                                                            const uint64_t nqlj0 = nql0 ^ g_np[0u * 256u + j];
                                                            const uint64_t nqlj1 = nql1 ^ g_np[1u * 256u + j];
                                                            const int32_t cqlj = cql + bm_pdelta[j];
                                                            const uint64_t mqlj = mql | (static_cast<uint64_t>(j) << 6u);
                                                            for (uint32_t i = 0u; i < j; ++i) {
                                                                push_deep(nqlj0 ^ g_np[0u * 256u + i], nqlj1 ^ g_np[1u * 256u + i], cqlj + bm_pdelta[i], mqlj | i);
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                        flush_deep();
                                        vm_tree.push_skipped_upper_bound(deep_cutoff_hi, deep_skipped);
                                        vm_shells_hi = vm_tree.value();
                                        v_union_hi = verify::logadd_hi_q16(v_union_hi, vm_shells_hi);
                                        m5_cap_bm[bm_i] = use_k;
                                        str5_mask_all[bm_i * 4u + 0u] = 0ULL;
                                        str5_mask_all[bm_i * 4u + 1u] = 0ULL;
                                        m6_cap_bm[bm_i] = m6_deep;
                                        str6_mask_all[bm_i * 4u + 0u] = 0ULL;
                                        str6_mask_all[bm_i * 4u + 1u] = 0ULL;
                                        for (uint32_t i = m6_deep; i < use_k; ++i) {
                                            const uint16_t pc = piv_bi[i];
                                            str6_mask_all[bm_i * 4u + (pc >> 6u)] |= (uint64_t{1} << (pc & 63u));
                                        }
                                    }
                                    if ((top_win_lo - v_union_hi) >= strict_odds_q16) {
                                        memset(prot_union, 0, 512u);
                                        for (uint32_t c = 0u; c < parent.n; ++c) {
                                            uint32_t cnt = 0u;
                                            for (uint32_t pm = 0u; pm < nb_use; ++pm) cnt += in_bm_all[pm * 512u + c];
                                            prot_union[c] = static_cast<uint8_t>(cnt);
                                        }
                                        static constexpr int32_t kDeepQ[4] = { 0, 2, 3, 4 };
                                        int64_t best_deep_u = int64_t{1} << 60;
                                        bool deep_done = false;
                                        for (uint32_t qi = 0u; qi < 4u && !deep_done; ++qi) {
                                            const int64_t mb_d = compute_ldpc_dual_reweight_q8(
                                                parent, spec->s_sent, top_e.cw_4w, chan_hard_words, chan_abs_q8,
                                                w_err_rem, w_clean_rem, w_eff_hard, w_eff_abs,
                                                (kDeepQ[qi] == 0) ? nullptr : prot_union, kDeepQ[qi], spec);
                                            const int64_t mb_b = common_minus_prior_hi - mb_d * int64_t{256};
                                            for (uint32_t sm = 0u; sm < 3u && !deep_done; ++sm) {
                                                int64_t sum_u = 0;
                                                bool any_z = false;
                                                for (uint32_t pm = 0u; pm < nb_use; ++pm) {
                                                    const uint16_t *piv_pm = piv_all + pm * 256u;
                                                    const uint8_t  *in_pm  = in_bm_all + pm * 512u;
                                                    for (uint32_t c = 0u; c < parent.n; ++c) {
                                                        const uint32_t cnt = prot_union[c];
                                                        const uint32_t tot_w = nb_use * static_cast<uint32_t>(w_eff_abs[c]);
                                                        uint32_t val = 0u;
                                                        if (cnt == 0u) val = w_eff_abs[c];
                                                        else if (sm == 0u || cnt == nb_use) { if (in_pm[c] != 0u) val = tot_w / cnt; }
                                                        else if (sm == 1u) {
                                                            const uint32_t ps = (2u * tot_w) / (3u * cnt);
                                                            val = (in_pm[c] != 0u) ? ps : ((tot_w - cnt * ps) / (nb_use - cnt));
                                                        } else {
                                                            const uint32_t ps = tot_w / (2u * cnt);
                                                            val = (in_pm[c] != 0u) ? ps : ((tot_w - cnt * ps) / (nb_use - cnt));
                                                        }
                                                        eff_bm_abs[c] = val;
                                                    }
                                                    const int64_t um_r = compute_disjoint_check_osd4_unvisited_q16(
                                                        parent, spec->s_sent, piv_pm, use_k, top_e.cw_4w,
                                                        w_eff_hard, eff_bm_abs, /*base_hi_q16=*/0, w_col_flags, rem_bm_par,
                                                        m4_cap_bm[pm], spec, r4_all + pm * 128u * 4u, m5_cap_bm[pm], m6_cap_bm[pm], dp_buf_k9, 9u);
                                                    if (um_r == BOBCAT_LOG_ZERO) { any_z = true; break; }
                                                    sum_u += um_r;
                                                }
                                                if (any_z) { best_deep_u = BOBCAT_LOG_ZERO; deep_done = true; break; }
                                                const int64_t cand_h = mb_b + ceil_div_pos_s64(sum_u, static_cast<int64_t>(nb_use));
                                                if (cand_h < best_deep_u) {
                                                    best_deep_u = cand_h;
                                                    if ((top_win_lo - verify::logadd_hi_q16(v_union_hi, best_deep_u)) >= need_odds_q16) {
                                                        deep_done = true;
                                                    }
                                                }
                                            }
                                        }
                                        const int64_t tot_deep = verify::logadd_hi_q16(v_union_hi, best_deep_u);
                                        if (tot_deep < final_osd_omitted_hi) final_osd_omitted_hi = tot_deep;
                                    }
                                };
                                run_deep_mb_stage(36u, 14, 8u);
                                run_deep_mb_stage(52u, 5, 6u);

                            }
                        }
                    }
                }
            }
            arena.rewind(w_mark);
        }
    }

    bobcat_evidence_t osd_ev{};
    osd_ev.flags        = base_ev_flags | (is_complete ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u);
    osd_ev.omitted_hi   = final_osd_omitted_hi;
    osd_ev.reference_lo = eff_ref_lo;

    size_t req_vws = 0u;
    st = bobcat_verify_workspace_bytes(hs.len, &req_vws);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat_verify_result_t vr{};
    st = verify::evaluate_candidates(
        *core_tbl, eff_pol, osd_ev, cand_list, hs.len, { verify_ws, req_vws }, &vr,
        verify::with_rx_widths(verify::make_ldpc_hf_cell_tag(*p), *rx),
        static_cast<uint32_t>(rx->reference.count));
    if (st != BOBCAT_OK) {
        return st;
    }
    if (vr.accepted != 1u || vr.winner >= hs.len) {
        int64_t d_best = INT64_MAX;
        int64_t d_sec  = INT64_MAX;
        for (uint32_t i = 0u; i < hs.len; ++i) {
            const uint32_t slot = ord_idx[i];
            if ((shortlist[slot].failed & ~BOBCAT_CHECK_SYNC) == 0u) {
                if (d_best == INT64_MAX) {
                    d_best = shortlist[slot].dis_q8;
                } else if (shortlist[slot].dis_q8 < d_sec) {
                    d_sec = shortlist[slot].dis_q8;
                    break;
                }
            }
        }
        if (d_best == INT64_MAX && hs.len > 0u) {
            d_best = shortlist[ord_idx[0]].dis_q8;
        }
        return fail_ldpc_soft_diag(
            workspace, BOBCAT_ERR_REJECTED_UNVERIFIED, &vr, d_best, d_sec,
            bp_iters_run, (bp_found ? 1u : 0u) + osd_trials);
    }

    const uint32_t win_slot = ord_idx[vr.winner];
    const OsdShortEntry &win = shortlist[win_slot];
    const uint32_t corr = count_wire_differences(win.cw_4w, llrs_q8, spec->n_wire);

    int64_t second_dis = INT64_MAX;
    for (uint32_t i = 0u; i < hs.len; ++i) {
        if (i == win_slot) {
            continue;
        }
        if ((shortlist[i].failed & ~BOBCAT_CHECK_SYNC) == 0u && shortlist[i].dis_q8 < second_dis) {
            second_dis = shortlist[i].dis_q8;
        }
    }

    // Theorem 46 strict Fossorier-Lin ML stop check: full shell 0..q and win.dis_q8 < sum_{t=0..q} piv_abs[t]
    bool ml_confirmed = is_complete && (second_dis > win.dis_q8);
    if (!ml_confirmed && c0_piv_matches_chan && (p->order < 3u || spec->full_order3 != 0u || k_eff <= 32u)) {
        if (p->order < k_eff) {
            // Rank 7: columns are ordered by BP posterior abs_tot, not raw channel piv_abs;
            // sum the (p->order + 1) smallest values across ALL piv_abs[0..k_eff-1].
            uint16_t min_pivs[4] = { 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu };
            const uint32_t need_min = p->order + 1u;
            for (uint32_t i = 0u; i < k_eff; ++i) {
                uint16_t v = piv_abs[i];
                for (uint32_t s = 0u; s < need_min; ++s) {
                    if (v < min_pivs[s]) {
                        const uint16_t tmp = min_pivs[s];
                        min_pivs[s] = v;
                        v = tmp;
                    }
                }
            }
            int64_t fl_bound_q8 = 0;
            for (uint32_t s = 0u; s < need_min; ++s) {
                fl_bound_q8 += static_cast<int64_t>(min_pivs[s]);
            }
            const bool no_better_evicted =
                (hs.len < BOBCAT_MAX_CANDIDATES) ||
                (win.dis_q8 < shortlist[0].dis_q8);
            if (no_better_evicted && second_dis > win.dis_q8 && win.dis_q8 < fl_bound_q8) {
                ml_confirmed = true;
            }
        }
    }

    bobcat_soft_result_t staged_rep{};
    staged_rep.verify        = vr;
    staged_rep.best_metric   = win.dis_q8;
    staged_rep.second_metric = second_dis;
    staged_rep.kind          = (corr == 0u)
        ? BOBCAT_ORIGINAL_VALID
        : (ml_confirmed ? BOBCAT_SOFT_ML_CONFIRMED : BOBCAT_SOFT_LIST_CONFIRMED);
    staged_rep.corrected     = corr;
    staged_rep.iterations    = bp_iters_run;
    staged_rep.trials        = (bp_found ? 1u : 0u) + osd_trials;

    const uint32_t ptag = kProfileTagLdpcBase | static_cast<uint32_t>(spec->graph_id);
    const uint32_t gen  = (bp_iters_run << 16u) | (osd_trials & 0xFFFFu);
    VerifiedTicket ticket{};
    if (!VerifiedTicket::issue(&ticket, win.user_msb, u_bytes, ptag, gen, vr)) {
        return fail_ldpc_soft_diag(
            workspace, BOBCAT_ERR_REJECTED_UNVERIFIED, &vr, win.dis_q8, second_dis,
            bp_iters_run, (bp_found ? 1u : 0u) + osd_trials);
    }
    st = ticket.commit_soft(data, win.user_msb, u_bytes, ptag, gen, staged_rep, report);
    if (st == BOBCAT_OK) {
        clear_workspace_diag(workspace);
    }
    return st;
}

} // namespace bobcat::ldpc
