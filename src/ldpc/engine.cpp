/*
 * Bobcat (BOBCAT_1.0) — M3-A LDPC_HF Encoder, Layered Min-Sum BP & OSD-1..3 Rescue Engine
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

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

    __attribute__((always_inline)) static inline bool init(LdpcArena *out, bobcat_rw_t ws) noexcept {
        if (ws.data == nullptr || !is_aligned_ptr(ws.data, BOBCAT_WORKSPACE_ALIGN) ||
            !span_address_valid(ws.data, ws.bytes)) {
            return false;
        }
        out->base = static_cast<uint8_t *>(ws.data);
        out->capacity = ws.bytes;
        out->offset = 0u;
        return true;
    }

    __attribute__((always_inline)) inline size_t mark() const noexcept { return offset; }

    __attribute__((always_inline)) inline bool rewind(size_t saved) noexcept {
        if (saved > offset || (saved & 63u) != 0u) {
            return false;
        }
        offset = saved;
        return true;
    }

    template <typename T>
    __attribute__((always_inline)) inline T *alloc_array(size_t count) noexcept {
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
    if (p->struct_bytes != sizeof(bobcat_ldpc_hf_params_t)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->abi_version != BOBCAT_ABI_VERSION) {
        return BOBCAT_ERR_ABI_MISMATCH;
    }
    if (p->reserved[0] != 0u || p->reserved[1] != 0u) {
        return BOBCAT_ERR_RESERVED_NONZERO;
    }
    const LdpcProfileSpec *spec = get_profile_spec(p->graph);
    if (spec == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    if (p->iterations < 1u || p->iterations > 32u) {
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
static int64_t compute_osd_unvisited_bound_q16(
    const uint16_t *piv_cols,
    const uint64_t *c0_4w,
    const uint64_t *chan_hard_words,
    const uint16_t *piv_abs,
    uint32_t k_eff,
    uint32_t order,
    bool full_order3,
    int64_t common_minus_prior_hi_q16) noexcept {
    if (order >= k_eff && (order < 3u || full_order3 || k_eff <= 32u)) {
        return BOBCAT_LOG_ZERO;
    }

    auto add_q16 = [](int64_t base, int64_t delta) noexcept -> int64_t {
        return (base == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (base + delta);
    };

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

        if (order == 1u) {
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

    // Fast 3-cycle tie-reject before outer check & 64-entry dedup when !tail_analytic and heap is full!
    if (!hs->tail_analytic && hs->len == BOBCAT_MAX_CANDIDATES &&
        dis_q8 == hs->entries[0].dis_q8 &&
        !wire_lex_less(ltbl, hs->n_wire, hs->n_bytes, cw_4w, hs->entries[0].cw_4w)) {
        return;
    }

    // Verify outer check (CRC / MSK80 hash / FT8 Type-1 syntax) BEFORE admitting into shortlist
    // so invalid words never evict valid codewords!
    uint8_t user_buf[16] = { 0u };
    if (fold_crc || spec.outer_kind != kOuterNone) {
        if (!extract_and_verify_outer(spec, fold_crc, cw_4w, user_buf)) {
            return;
        }
    }

    // Dedup check against current shortlist (<= 64 entries)
    for (uint32_t i = 0u; i < hs->len; ++i) {
        if (cw4_equal(hs->entries[i].cw_4w, cw_4w)) {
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
        __builtin_memcpy(dst.user_msb, user_buf, 16u);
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
    __builtin_memcpy(root.user_msb, user_buf, 16u);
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
    if (__builtin_expect(valid_cnt < 16u, 0))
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

    if (__builtin_expect(!hs->tail_analytic && hs->len == BOBCAT_MAX_CANDIDATES, 1)) {
        const uint32_t * __restrict__ od = bb->batch_out_dis;
        const uint32_t worst_u32 = static_cast<uint32_t>(hs->entries[0].dis_q8);
        uint32_t min_d = 0xFFFFFFFFu;
        if (__builtin_expect(valid_cnt == 16u, 1)) {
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
        if (__builtin_expect(min_d <= worst_u32, 0)) {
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

__attribute__((always_inline)) static inline void push_osd_tep(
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
    if (__builtin_expect(next_slot == 16u, 0)) {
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
    __builtin_memcpy(out_lo, tmp10, 8u);
    __builtin_memcpy(out_hi, tmp10 + 8u, 2u);
}

__attribute__((always_inline)) static inline bool pass_sys10_filter(
    bool is_msk80,
    uint64_t s_lo,
    uint16_t s_hi) noexcept {
    uint8_t cand10[10];
    __builtin_memcpy(cand10, &s_lo, 8u);
    __builtin_memcpy(cand10 + 8u, &s_hi, 2u);
    if (is_msk80) {
        return cand10[9] == compute_hash8_msk80_bytes(cand10);
    }
    return check_ft8_type1_syntax_msb(cand10);
}

} // namespace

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
    bobcat_result_t *report) noexcept {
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
        !is_aligned_ptr(report, alignof(bobcat_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = validate_policy(rx->policy, /*require_positive_channel=*/false);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bobcat_verify_policy_t &pol = *rx->policy;
    if (p->order >= 1u && pol.looks < 2u) {
        return BOBCAT_ERR_CALIBRATION;
    }

    if (rx->data.reserved != 0u || rx->reference.reserved != 0u) {
        return BOBCAT_ERR_RESERVED_NONZERO;
    }
    if (rx->data.data == nullptr || rx->data.count != spec->n_wire ||
        (rx->data.width != 8u && rx->data.width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (rx->data.width == 16u && !is_aligned_ptr(rx->data.data, alignof(int16_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const size_t rx_data_bytes = static_cast<size_t>(rx->data.count) * (rx->data.width == 8u ? 1u : 2u);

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
        if (rx->reference.width == 16u && !is_aligned_ptr(rx->reference.data, alignof(int16_t))) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        rx_ref_bytes = static_cast<size_t>(rx->reference.count) * (rx->reference.width == 8u ? 1u : 2u);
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
    if (data.bytes < u_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = validate_workspace_span(workspace, kLdpcWorkspaceBytes);
    if (st != BOBCAT_OK) {
        return st;
    }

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
    if (rx->reference.count > 0u) {
        const size_t ref_mark = arena.mark();
        int16_t *ref_q8 = arena.alloc_array<int16_t>(rx->reference.count);
        if (ref_q8 == nullptr) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }
        st = verify::ingest_llr_span_q8(*core_tbl, rx->reference, pol.llr_scale_q16, ref_q8, &clamped);
        if (st != BOBCAT_OK) {
            return st;
        }
        for (size_t i = 0u; i < rx->reference.count; ++i) {
            if (ref_q8[i] != 0) {
                has_nonzero_ref = true;
                break;
            }
        }
        int64_t ref_hi = 0;
        int64_t ref_dis = 0;
        verify::score_template_q8(*core_tbl, ref_q8, nullptr, rx->reference.count, 0u, &ref_lo, &ref_hi, &ref_dis);
        arena.rewind(ref_mark);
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
    // Phase 1: Layered Normalized Min-Sum BP (1 .. p->iterations)
    // -------------------------------------------------------------------------
    __builtin_memset(edge_msg, 0, parent.num_edges + 16u);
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
    const int64_t common_minus_prior_hi = orig_common_hi - prior_q16;
    const int64_t true_c_minus_p_lo = (orig_common_lo + unused_zero_dis * int64_t{256}) - prior_q16;
    const int64_t true_c_minus_p_hi = (orig_common_hi + unused_zero_dis * int64_t{256}) - prior_q16;

    // -------------------------------------------------------------------------
    // Phase 2 (Look 1): Immediate VTC Verification of BP-Valid Proposal
    // -------------------------------------------------------------------------
    int64_t bp_lo = BOBCAT_LOG_ZERO;
    int64_t bp_hi = BOBCAT_LOG_ZERO;
    int64_t bp_dis_q8 = 0;

    if (bp_found) {
        ltbl->pack_le64_to_msb(bp_wire_words, spec->n_wire, bp_wire_msb);
        verify::score_template_q8(
            *core_tbl, llrs_q8, bp_wire_msb, spec->n_wire, spec->u_bits,
            &bp_lo, &bp_hi, &bp_dis_q8);

        int64_t bp_omitted_hi = BOBCAT_LOG_ZERO;
        if (eff_pol.tail_mode == BOBCAT_TAIL_ANALYTIC) {
            const size_t info_mark = arena.mark();
            uint16_t *sys_cols = arena.alloc_array<uint16_t>(spec->s_sent);
            if (sys_cols == nullptr) {
                return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
            }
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
            bp_omitted_hi = compute_infoset_rival_bound_q16(
                sys_cols, spec->s_sent, bp_cw_words, chan_hard_words, chan_abs_q8,
                common_minus_prior_hi);

            // For BP-only short codes (n <= 256, order == 0), tighten via MRIP basis if needed
            const int64_t null_term = static_cast<int64_t>(eff_pol.log_h0_h1_q16) - eff_ref_lo;
            const int64_t denom_sys = verify::logadd_hi_q16(null_term, bp_omitted_hi);
            const int64_t odds_req  = static_cast<int64_t>(eff_pol.odds_bits) * int64_t{65536};
            if ((bp_lo - denom_sys) < odds_req && p->order == 0u && parent.n <= 256u) {
                const uint32_t k_g = fold_crc ? 77u : parent.k;
                uint64_t *r4 = arena.alloc_array<uint64_t>(static_cast<size_t>(k_g) * 4u);
                uint16_t *co = arena.alloc_array<uint16_t>(parent.n);
                uint16_t *at = arena.alloc_array<uint16_t>(parent.n);
                uint16_t *pc = arena.alloc_array<uint16_t>(k_g);
                uint16_t *nc = arena.alloc_array<uint16_t>(parent.n);
                if (r4 != nullptr && co != nullptr && at != nullptr && pc != nullptr && nc != nullptr) {
                    __builtin_memset(r4, 0, static_cast<size_t>(k_g) * 32u);
                    if (fold_crc) {
                        const uint64_t *fg = get_ft8_folded_gen_rows();
                        for (uint32_t r = 0u; r < 77u; ++r) {
                            r4[4u * r + 0u] = fg[3u * r + 0u];
                            r4[4u * r + 1u] = fg[3u * r + 1u];
                            r4[4u * r + 2u] = fg[3u * r + 2u];
                        }
                    } else if (parent.dense_gen_rows != nullptr) {
                        for (uint32_t r = 0u; r < k_g; ++r) {
                            for (uint32_t l = 0u; l < parent_words; ++l) {
                                r4[4u * r + l] = parent.dense_gen_rows[r * parent_words + l];
                            }
                        }
                    } else {
                        for (uint32_t u = 0u; u < k_g; ++u) {
                            set_bit_le64(r4 + 4u * u, u, 1u);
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
                                r4[4u * u + (pcol >> 6u)] |= (b << (pcol & 63u));
                            }
                        }
                    }
                    sort_columns_by_posterior_abs(var_tot, chan_hard_words, chan_abs_q8, parent.n, at, co);
                    const uint32_t k_eff = ltbl->gauss_jordan_rref_256(k_g, parent.n, co, r4, pc, nc);
                    if (k_eff == k_g) {
                        const int64_t mrip_hi = compute_infoset_rival_bound_q16(
                            pc, k_eff, bp_cw_words, chan_hard_words, chan_abs_q8, common_minus_prior_hi);
                        if (mrip_hi < bp_omitted_hi) {
                            bp_omitted_hi = mrip_hi;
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
        bp_ev.struct_bytes = static_cast<uint32_t>(sizeof(bp_ev));
        bp_ev.abi_version  = BOBCAT_ABI_VERSION;
        bp_ev.flags        = base_ev_flags;
        bp_ev.reserved     = 0u;
        bp_ev.omitted_hi   = bp_omitted_hi;
        bp_ev.reference_lo = eff_ref_lo;

        size_t req_vws1 = 0u;
        st = bobcat_verify_workspace_bytes(1u, &req_vws1);
        if (st != BOBCAT_OK) {
            return st;
        }
        bobcat_verify_result_t vr1{};
        st = verify::evaluate_candidates(*core_tbl, eff_pol, bp_ev, &bp_cand, 1u, { verify_ws, req_vws1 }, &vr1);
        if (st != BOBCAT_OK) {
            return st;
        }

        if (vr1.accepted == 1u && vr1.winner == 0u) {
            const uint32_t corr = count_wire_differences(bp_wire_words, llrs_q8, spec->n_wire);
            bobcat_result_t staged_rep{};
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
                return BOBCAT_ERR_REJECTED_UNVERIFIED;
            }
            return ticket.commit_soft(data, bp_user_msb, u_bytes, ptag, gen, staged_rep, report);
        }
    }

    // If BP-only (order == 0), route failure cleanly through evaluate_candidates (if !bp_found) and reject
    if (p->order == 0u) {
        if (!bp_found) {
            bobcat_candidate_t fail_cand{};
            fail_cand.log_mass_lo   = orig_common_lo - prior_q16;
            fail_cand.log_mass_hi   = orig_common_hi - prior_q16;
            fail_cand.index         = 0u;
            fail_cand.checked       = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE | outer_check_bit | sync_checked_bit;
            fail_cand.failed        = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
            fail_cand.residual_rank = 0u;

            bobcat_evidence_t fail_ev{};
            fail_ev.struct_bytes = static_cast<uint32_t>(sizeof(fail_ev));
            fail_ev.abi_version  = BOBCAT_ABI_VERSION;
            fail_ev.flags        = base_ev_flags;
            fail_ev.reserved     = 0u;
            fail_ev.omitted_hi   = (eff_pol.tail_mode == BOBCAT_TAIL_ANALYTIC) ? (orig_common_hi - prior_q16) : BOBCAT_LOG_ZERO;
            fail_ev.reference_lo = eff_ref_lo;

            size_t req_vws1 = 0u;
            st = bobcat_verify_workspace_bytes(1u, &req_vws1);
            if (st != BOBCAT_OK) {
                return st;
            }
            bobcat_verify_result_t vr_fail{};
            st = verify::evaluate_candidates(*core_tbl, eff_pol, fail_ev, &fail_cand, 1u, { verify_ws, req_vws1 }, &vr_fail);
            if (st != BOBCAT_OK) {
                return st;
            }
            return BOBCAT_ERR_UNCORRECTABLE;
        }
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    // -------------------------------------------------------------------------
    // Phase 3 (Look 2): MRIP Ordered Statistics Rescue (OSD-1..3, n <= 256)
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
    uint32_t *batch_meta     = arena.alloc_array<uint32_t>(16u);
    uint8_t  *xpose_scratch  = arena.alloc_array<uint8_t>(128u);
    OsdShortEntry *shortlist = arena.alloc_array<OsdShortEntry>(BOBCAT_MAX_CANDIDATES);
    bobcat_candidate_t *cand_list = arena.alloc_array<bobcat_candidate_t>(BOBCAT_MAX_CANDIDATES);

    if (rows_4w == nullptr || g_np == nullptr || row_crc == nullptr || row_sys_lo == nullptr || row_sys_hi == nullptr ||
        col_order == nullptr || abs_tot == nullptr || piv_cols == nullptr ||
        nonpiv_cols == nullptr || piv_abs == nullptr || piv_delta == nullptr || lut_lo == nullptr ||
        lut_mid == nullptr || lut_top == nullptr || batch_words == nullptr ||
        batch_piv_dis == nullptr || batch_out_dis == nullptr || batch_meta == nullptr ||
        xpose_scratch == nullptr || shortlist == nullptr || cand_list == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    __builtin_memset(rows_4w, 0, static_cast<size_t>(k_rows) * 32u);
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

    const int64_t unvisited_hi = (eff_pol.tail_mode == BOBCAT_TAIL_ANALYTIC)
        ? compute_osd_unvisited_bound_q16(
              piv_cols, c0_4w, chan_hard_words, piv_abs, k_eff, p->order, spec->full_order3 != 0u, common_minus_prior_hi)
        : BOBCAT_LOG_ZERO;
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
        fail_cand.log_mass_lo   = orig_common_lo - prior_q16;
        fail_cand.log_mass_hi   = orig_common_hi - prior_q16;
        fail_cand.index         = 0u;
        fail_cand.checked       = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE | outer_check_bit | sync_checked_bit;
        fail_cand.failed        = outer_check_bit != 0u ? outer_check_bit : static_cast<uint32_t>(BOBCAT_CHECK_SYNDROME);
        fail_cand.residual_rank = 0u;

        bobcat_evidence_t fail_ev{};
        fail_ev.struct_bytes = static_cast<uint32_t>(sizeof(fail_ev));
        fail_ev.abi_version  = BOBCAT_ABI_VERSION;
        fail_ev.flags        = base_ev_flags | (is_complete ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u);
        fail_ev.reserved     = 0u;
        fail_ev.omitted_hi   = (eff_pol.tail_mode == BOBCAT_TAIL_ANALYTIC) ? osd_omitted_hi : BOBCAT_LOG_ZERO;
        fail_ev.reference_lo = eff_ref_lo;

        size_t req_vws1 = 0u;
        st = bobcat_verify_workspace_bytes(1u, &req_vws1);
        if (st != BOBCAT_OK) {
            return st;
        }
        bobcat_verify_result_t vr_fail{};
        st = verify::evaluate_candidates(*core_tbl, eff_pol, fail_ev, &fail_cand, 1u, { verify_ws, req_vws1 }, &vr_fail);
        if (st != BOBCAT_OK) {
            return st;
        }
        return BOBCAT_ERR_UNCORRECTABLE;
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
            __builtin_memcpy(u_src, shortlist[i].user_msb, u_bytes);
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
        __builtin_memset(fr_lut, 0, static_cast<size_t>(num_nibs) * 16u * 32u);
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

    bobcat_evidence_t osd_ev{};
    osd_ev.struct_bytes = static_cast<uint32_t>(sizeof(osd_ev));
    osd_ev.abi_version  = BOBCAT_ABI_VERSION;
    osd_ev.flags        = base_ev_flags | (is_complete ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u);
    osd_ev.reserved     = 0u;
    osd_ev.omitted_hi   = osd_omitted_hi;
    osd_ev.reference_lo = eff_ref_lo;

    size_t req_vws = 0u;
    st = bobcat_verify_workspace_bytes(hs.len, &req_vws);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat_verify_result_t vr{};
    st = verify::evaluate_candidates(*core_tbl, eff_pol, osd_ev, cand_list, hs.len, { verify_ws, req_vws }, &vr);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (vr.accepted != 1u || vr.winner >= hs.len) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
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
            int64_t fl_bound_q8 = 0;
            for (uint32_t t = 0u; t <= p->order; ++t) {
                fl_bound_q8 += static_cast<int64_t>(piv_abs[t]);
            }
            const bool no_better_evicted =
                (hs.len < BOBCAT_MAX_CANDIDATES) ||
                (win.dis_q8 < shortlist[hs.len - 1u].dis_q8);
            if (no_better_evicted && second_dis > win.dis_q8 && win.dis_q8 < fl_bound_q8) {
                ml_confirmed = true;
            }
        }
    }

    bobcat_result_t staged_rep{};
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
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
    return ticket.commit_soft(data, win.user_msb, u_bytes, ptag, gen, staged_rep, report);
}

} // namespace bobcat::ldpc
