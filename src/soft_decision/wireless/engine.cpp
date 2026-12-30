/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Gated Wireless Adapters (ADS-B, BLE Coded PHY, RFID Gen2)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <string.h>
#include "wireless/internal.hpp"
#include "wireless/kernels_common.hpp"

#include "core/arena.hpp"
#include "core/bitspan.hpp"
#include "core/checked.hpp"
#include "core/commit.hpp"
#include "core/deferred/common_deferred.hpp"
#include "core/metrics.hpp"
#include "core/private.hpp"
#include "verify/internal.hpp"

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

namespace bobcat::wireless {

namespace {

static constexpr uint32_t kAdsbProfileTag = 0x41445342u;
static constexpr uint32_t kBleProfileTag  = 0x424C4530u;
static constexpr uint32_t kRfidProfileTag = 0x52464944u;

// Directed Q16 enclosure of log2(2^83 + 2^80) = 80 + log2(9)
static constexpr int64_t kAdsbLog2MFloorQ16 = 5450624;
static constexpr int64_t kAdsbLog2MCeilQ16  = 5450625;

static inline void bit_set_msb(uint8_t *buf, size_t bit_idx, uint32_t bit_val) noexcept {
    const size_t byte_i = bit_idx >> 3u;
    const uint8_t mask = static_cast<uint8_t>(1u << (7u - static_cast<uint32_t>(bit_idx & 7u)));
    if (bit_val != 0u) {
        buf[byte_i] |= mask;
    } else {
        buf[byte_i] &= static_cast<uint8_t>(~mask);
    }
}

static bobcat_status_t ingest_and_score_reference(
    const KernelTable &core_tbl,
    const bobcat_rx_t &rx,
    uint32_t *inout_clamped,
    int64_t *out_ref_lo,
    bool *out_has_nonzero_ref) noexcept {
    return verify::stream_score_reference_q8(
        core_tbl, rx.reference, rx.policy->llr_scale_q16, inout_clamped, out_ref_lo, out_has_nonzero_ref);
}

static bobcat_status_t fail_wl_soft_diag(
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

static BOBCAT_FORCEINLINE int64_t logadd_hi_fast(const uint32_t *ceil_tbl, int64_t a, int64_t b) noexcept {
    if (a == BOBCAT_LOG_ZERO) {
        return b;
    }
    if (b == BOBCAT_LOG_ZERO) {
        return a;
    }
    const int64_t hi = (a >= b) ? a : b;
    const int64_t lo = (a >= b) ? b : a;
    const uint64_t j_floor = static_cast<uint64_t>(hi - lo) >> 8u;
    const int64_t corr = (j_floor <= 8192u)
        ? static_cast<int64_t>(ceil_tbl[j_floor])
        : int64_t{1};
    return hi + corr;
}

static BOBCAT_FORCEINLINE int64_t logadd_hi_finite(const uint32_t *ceil_tbl, int64_t a, int64_t b) noexcept {
    const int64_t hi = (a >= b) ? a : b;
    const int64_t lo = (a >= b) ? b : a;
    const uint64_t j_floor = static_cast<uint64_t>(hi - lo) >> 8u;
    return hi + ((j_floor <= 8192u) ? static_cast<int64_t>(ceil_tbl[j_floor]) : int64_t{1});
}

struct WirelessStaticTables {
    uint32_t modes_h_col[112];
    uint64_t modes_sys_lo[88];
    uint64_t modes_sys_hi[88];
    uint8_t df17_base[14];
    uint8_t df18_base[14];
    uint32_t modes_crc24_byte[256];
    uint32_t ble_crc24_byte[256];
    uint16_t rfid_crc16_byte[256];
    uint8_t ble_whiten[40][264];
    uint8_t k4_ns[16];
    uint8_t k4_br[16];
};

consteval WirelessStaticTables make_wireless_static_tables() noexcept {
    WirelessStaticTables t{};

    uint32_t cur = 1u;
    for (uint32_t e = 0u; e < 112u; ++e) {
        t.modes_h_col[111u - e] = cur;
        cur <<= 1u;
        if ((cur & (1u << 24u)) != 0u) {
            cur ^= 0x1FFF409u;
        }
    }

    for (uint32_t j = 0u; j < 88u; ++j) {
        uint64_t l0 = 0ULL, l1 = 0ULL;
        if (j < 64u) l0 |= (uint64_t{1} << j);
        else l1 |= (uint64_t{1} << (j - 64u));
        const uint32_t p24 = t.modes_h_col[j];
        for (uint32_t k = 0u; k < 24u; ++k) {
            if (((p24 >> (23u - k)) & 1u) != 0u) {
                l1 |= (uint64_t{1} << (24u + k));
            }
        }
        t.modes_sys_lo[j] = l0;
        t.modes_sys_hi[j] = l1;
    }

    for (uint32_t b = 0u; b < 256u; ++b) {
        uint32_t reg = b << 16u;
        for (uint32_t i = 0u; i < 8u; ++i) {
            const uint32_t fb = (reg >> 23u) & 1u;
            reg = ((reg << 1u) & 0xFFFFFFu) ^ (fb != 0u ? 0xFFF409u : 0u);
        }
        t.modes_crc24_byte[b] = reg;
    }
    auto fill_base = [&](uint8_t b0, uint8_t out14[14]) {
        for (uint32_t i = 0u; i < 14u; ++i) out14[i] = 0u;
        out14[0] = b0;
        uint32_t reg = 0u;
        for (uint32_t bi = 0u; bi < 11u; ++bi) {
            reg = ((reg << 8u) & 0xFFFFFFu) ^ t.modes_crc24_byte[((reg >> 16u) ^ out14[bi]) & 0xFFu];
        }
        out14[11] = static_cast<uint8_t>((reg >> 16u) & 0xFFu);
        out14[12] = static_cast<uint8_t>((reg >> 8u) & 0xFFu);
        out14[13] = static_cast<uint8_t>(reg & 0xFFu);
    };
    fill_base(0x88u, t.df17_base);
    fill_base(0x90u, t.df18_base);

    for (uint32_t b = 0u; b < 256u; ++b) {
        uint32_t reg = b << 16u;
        for (uint32_t i = 0u; i < 8u; ++i) {
            const uint32_t fb = (reg >> 23u) & 1u;
            reg = ((reg << 1u) & 0xFFFFFFu) ^ (fb != 0u ? 0x00065Bu : 0u);
        }
        t.ble_crc24_byte[b] = reg;
    }
    for (uint32_t ch = 0u; ch < 40u; ++ch) {
        uint32_t w = 0x40u + ch;
        for (uint32_t bi = 0u; bi < 264u; ++bi) {
            uint8_t mask = 0u;
            for (uint32_t bit = 0u; bit < 8u; ++bit) {
                const uint32_t wb = w & 1u;
                if (wb != 0u) {
                    mask |= static_cast<uint8_t>(1u << (7u - bit));
                }
                w = (w >> 1u) ^ (wb * 0x44u);
            }
            t.ble_whiten[ch][bi] = mask;
        }
    }

    for (uint32_t b = 0u; b < 256u; ++b) {
        uint16_t reg = static_cast<uint16_t>(b << 8u);
        for (uint32_t i = 0u; i < 8u; ++i) {
            const uint32_t fb = (static_cast<uint32_t>(reg) >> 15u) & 1u;
            reg = static_cast<uint16_t>((static_cast<uint32_t>(reg) << 1u) & 0xFFFFu);
            if (fb != 0u) reg ^= 0x1021u;
        }
        t.rfid_crc16_byte[b] = reg;
    }

    for (uint32_t v = 0u; v < 16u; ++v) {
        t.k4_ns[v] = static_cast<uint8_t>(v & 0x07u);
        uint32_t p0 = 0u, p1 = 0u;
        for (uint32_t k = 0u; k < 4u; ++k) {
            p0 ^= ((v & 0x0Fu) >> k) & 1u;
            p1 ^= ((v & 0x0Du) >> k) & 1u;
        }
        t.k4_br[v] = static_cast<uint8_t>((p0 << 1u) | p1);
    }

    return t;
}

static constexpr WirelessStaticTables kWlTbl = make_wireless_static_tables();

// ============================================================================
// 1. ADS-B Mode-S DF17 / DF18 (CF=0) Restricted Repair (Exports 48–50)
// ============================================================================

static constexpr size_t kAdsbWorkspaceBytes = 262144u;

static inline uint32_t modes_crc24_msb(const uint8_t *frame14, size_t bit_count) noexcept {
    const size_t full_bytes = bit_count >> 3u;
    uint32_t reg = 0u;
    for (size_t bi = 0u; bi < full_bytes; ++bi) {
        reg = ((reg << 8u) & 0xFFFFFFu) ^ kWlTbl.modes_crc24_byte[((reg >> 16u) ^ frame14[bi]) & 0xFFu];
    }
    for (size_t i = (full_bytes << 3u); i < bit_count; ++i) {
        const uint32_t b = bit_get_msb(frame14, i);
        const uint32_t fb = ((reg >> 23u) & 1u) ^ b;
        reg = ((reg << 1u) & 0xFFFFFFu) ^ (fb != 0u ? 0xFFF409u : 0u);
    }
    return reg;
}

[[maybe_unused]] static inline void compute_modes_h_cols(uint32_t h_col[112]) noexcept {
    static constexpr uint32_t kFullPoly = 0x1FFF409u;
    uint32_t cur = 1u;
    for (uint32_t e = 0u; e < 112u; ++e) {
        h_col[111u - e] = cur;
        cur <<= 1u;
        if ((cur & (1u << 24u)) != 0u) {
            cur ^= kFullPoly;
        }
    }
}

struct AdsbCand {
    uint8_t frame[14];
    int64_t disagree_q8;
    int64_t log_mass_lo;
    int64_t log_mass_hi;
    uint32_t total_changes;
    uint32_t nonburst_changes;
    uint32_t checked;
    uint32_t failed;
};

struct AdsbPrefixGroup {
    uint64_t mask;
    int64_t dis_q8;
    uint32_t wt;
};

struct AdsbWorkspace {
    alignas(64) int16_t orig_q8[112];
    alignas(64) int16_t work_q8[112];
    uint32_t nib_dis[28][16];
    uint8_t col_order[112];
    uint8_t w_cols[16];

    // Subspace MRIP for analytic omitted_hi (DF17: 83 rows, DF18 CF=0: 80 rows)
    uint64_t sub_rows[88][2];
    uint8_t sub_piv_cols[88];
    uint8_t sub_col_ord[112];
    int64_t suf_exact_q16[89][6];
    int64_t suf_ge6_q16[89];
    AdsbPrefixGroup pfx_groups[64];
    AdsbPrefixGroup pfx_nxt[64];

    AdsbCand cands[64];
    uint32_t num_cands;
    bobcat_candidate_t verify_list[64];
    alignas(64) uint8_t verify_ws[8192];
};

static bobcat_status_t validate_adsb_params_domain(
    const bobcat_adsb_params_t *p, bool is_query) noexcept {
    if ((p->flags & ~BOBCAT_EXPERIMENTAL_ADSB) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (is_query && p->flags == 0u && p->burst_bits == 0u && p->burst_start == 0u) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    if (p->track_confirmed > 1u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->known_address != BOBCAT_NO_INDEX && p->known_address > 0xFFFFFFu) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->track_confirmed == 1u && p->known_address == BOBCAT_NO_INDEX) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->burst_bits == 0u) {
        if (p->burst_start != BOBCAT_NO_INDEX) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else if (p->burst_bits <= 16u) {
        if (p->burst_start > 112u || (p->burst_start + p->burst_bits) > 112u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        return BOBCAT_ERR_INVALID_ARG;
    }
    return BOBCAT_OK;
}

static int64_t eval_adsb_coset_omitted_hi(
    AdsbWorkspace *ws,
    int64_t common_hi_q16,
    uint32_t fixed_prefix_bits, // 5 for DF17 (10001), 8 for DF18 CF=0 (10010000)
    uint8_t fixed_prefix_byte) noexcept {
    const uint32_t *ceil_tbl = verify::logadd_ceil_table();
    const uint32_t dim = 88u - fixed_prefix_bits; // 83 or 80

    const uint8_t *base_frame = (fixed_prefix_byte == 0x88u) ? kWlTbl.df17_base : kWlTbl.df18_base;

    int64_t fixed_dis_q8 = 0;
    int64_t zero_prefix_dis_q8 = 0;
    for (uint32_t j = 0u; j < fixed_prefix_bits; ++j) {
        const uint32_t b = bit_get_msb(base_frame, j);
        const int32_t l = static_cast<int32_t>(ws->work_q8[j]);
        fixed_dis_q8 += (b == 0u) ? ((l < 0) ? -l : 0) : ((l > 0) ? l : 0);
        zero_prefix_dis_q8 += (l < 0) ? -l : 0;
    }

    uint8_t unit_row_at[88];
    uint8_t row_orig_col[88];
    for (uint32_t r = 0u; r < dim; ++r) {
        const uint32_t col = fixed_prefix_bits + r;
        ws->sub_rows[r][0] = kWlTbl.modes_sys_lo[col];
        ws->sub_rows[r][1] = kWlTbl.modes_sys_hi[col];
        unit_row_at[col] = static_cast<uint8_t>(r);
        row_orig_col[r] = static_cast<uint8_t>(col);
    }

    const uint32_t n_cand_cols = 112u - fixed_prefix_bits;
    if (fixed_prefix_bits == 5u) {
        for (uint32_t i = 0u; i < n_cand_cols; ++i) {
            ws->sub_col_ord[i] = static_cast<uint8_t>(5u + i);
        }
        for (uint32_t i = 1u; i < n_cand_cols; ++i) {
            const uint8_t key = ws->sub_col_ord[i];
            const int32_t lk = ws->work_q8[key];
            const uint32_t mk = static_cast<uint32_t>(lk < 0 ? -lk : lk);
            uint32_t pos = i;
            while (pos > 0u) {
                const uint8_t prev = ws->sub_col_ord[pos - 1u];
                const int32_t lp = ws->work_q8[prev];
                const uint32_t mp = static_cast<uint32_t>(lp < 0 ? -lp : lp);
                if (mp > mk || (mp == mk && prev < key)) {
                    break;
                }
                ws->sub_col_ord[pos] = prev;
                --pos;
            }
            ws->sub_col_ord[pos] = key;
        }
    } else {
        // Filter already-sorted DF17 sub_col_ord (107 cols: 5..111) to DF18 (104 cols: 8..111) in O(n)!
        uint32_t dst = 0u;
        for (uint32_t i = 0u; i < 107u; ++i) {
            const uint8_t c = ws->sub_col_ord[i];
            if (c >= 8u) {
                ws->sub_col_ord[dst++] = c;
            }
        }
    }

    uint32_t rank = 0u;
    bool seen_parity_piv = false;
    for (uint32_t idx = 0u; idx < n_cand_cols && rank < dim; ++idx) {
        const uint8_t col = ws->sub_col_ord[idx];
        if (!seen_parity_piv && col < 88u) {
            const uint32_t piv = unit_row_at[col];
            if (piv != rank) {
                uint64_t t0 = ws->sub_rows[rank][0]; ws->sub_rows[rank][0] = ws->sub_rows[piv][0]; ws->sub_rows[piv][0] = t0;
                uint64_t t1 = ws->sub_rows[rank][1]; ws->sub_rows[rank][1] = ws->sub_rows[piv][1]; ws->sub_rows[piv][1] = t1;
                const uint8_t c_rank = row_orig_col[rank];
                row_orig_col[rank] = col;
                row_orig_col[piv] = c_rank;
                unit_row_at[col] = static_cast<uint8_t>(rank);
                unit_row_at[c_rank] = static_cast<uint8_t>(piv);
            }
            ws->sub_piv_cols[rank++] = col;
            continue;
        }
        seen_parity_piv = true;
        const uint32_t limb = col >> 6u;
        const uint64_t bit = uint64_t{1} << (col & 63u);
        uint32_t piv = dim;
        for (uint32_t r = rank; r < dim; ++r) {
            if ((ws->sub_rows[r][limb] & bit) != 0ULL) {
                piv = r;
                break;
            }
        }
        if (piv == dim) continue;
        if (piv != rank) {
            uint64_t t0 = ws->sub_rows[rank][0]; ws->sub_rows[rank][0] = ws->sub_rows[piv][0]; ws->sub_rows[piv][0] = t0;
            uint64_t t1 = ws->sub_rows[rank][1]; ws->sub_rows[rank][1] = ws->sub_rows[piv][1]; ws->sub_rows[piv][1] = t1;
        }
        for (uint32_t r = 0u; r < dim; ++r) {
            if (r != rank && (ws->sub_rows[r][limb] & bit) != 0ULL) {
                ws->sub_rows[r][0] ^= ws->sub_rows[rank][0];
                ws->sub_rows[r][1] ^= ws->sub_rows[rank][1];
            }
        }
        ws->sub_piv_cols[rank++] = col;
    }

    bool is_piv[112] = {};
    for (uint32_t r = 0u; r < dim; ++r) {
        is_piv[ws->sub_piv_cols[r]] = true;
    }
    uint8_t non_piv_cols[24];
    uint32_t n_np = 0u;
    for (uint32_t j = fixed_prefix_bits; j < 112u; ++j) {
        if (!is_piv[j]) {
            non_piv_cols[n_np++] = static_cast<uint8_t>(j);
        }
    }

    // Filter retained candidates belonging to this coset
    uint64_t active_mask = 0ULL;
    uint32_t first_cand = 64u;
    for (uint32_t c = 0u; c < ws->num_cands; ++c) {
        bool match_pfx = true;
        for (uint32_t j = 0u; j < fixed_prefix_bits; ++j) {
            if (bit_get_msb(ws->cands[c].frame, j) != bit_get_msb(base_frame, j)) {
                match_pfx = false;
                break;
            }
        }
        if (match_pfx) {
            if (first_cand == 64u) first_cand = c;
            active_mask |= (uint64_t{1} << c);
        }
    }

    // Select reference codeword in this coset (best retained candidate, or MRB-hard coset word)
    uint8_t ref_frame[14];
    if (first_cand < 64u) {
        memcpy(ref_frame, ws->cands[first_cand].frame, 14u);
    } else {
        memcpy(ref_frame, base_frame, 14u);
        uint64_t diff0 = 0ULL, diff1 = 0ULL;
        for (uint32_t r = 0u; r < dim; ++r) {
            const uint8_t col = ws->sub_piv_cols[r];
            const uint32_t want = (ws->work_q8[col] < 0) ? 1u : 0u;
            if (bit_get_msb(base_frame, col) != want) {
                diff0 ^= ws->sub_rows[r][0];
                diff1 ^= ws->sub_rows[r][1];
            }
        }
        for (uint32_t j = fixed_prefix_bits; j < 112u; ++j) {
            const uint32_t db = (j < 64u)
                ? static_cast<uint32_t>((diff0 >> j) & 1ULL)
                : static_cast<uint32_t>((diff1 >> (j - 64u)) & 1ULL);
            if (db != 0u) {
                bit_set_msb(ref_frame, j, bit_get_msb(ref_frame, j) ^ 1u);
            }
        }
    }

    // Exact disjoint set-partition bound K = E_K U G_K using Mode-S [112,88,6] d_min = 6 (Theorem 29)
    int32_t mu_err[24], mu_good[24];
    uint32_t e_K = 0u, n_good = 0u;
    int64_t ref_dis_K_q8 = 0;
    for (uint32_t t = 0u; t < n_np; ++t) {
        const uint8_t q = non_piv_cols[t];
        const int32_t lq = ws->work_q8[q];
        const int32_t mq = (lq < 0) ? -lq : lq;
        const uint32_t hq = (lq < 0) ? 1u : 0u;
        if (bit_get_msb(ref_frame, q) != hq) {
            mu_err[e_K++] = mq;
            ref_dis_K_q8 += mq;
        } else {
            mu_good[n_good++] = mq;
        }
    }
    auto sort_i32 = [](int32_t *arr, uint32_t len) noexcept {
        for (uint32_t i = 1u; i < len; ++i) {
            const int32_t key = arr[i];
            uint32_t pos = i;
            while (pos > 0u && arr[pos - 1u] > key) {
                arr[pos] = arr[pos - 1u];
                --pos;
            }
            arr[pos] = key;
        }
    };
    sort_i32(mu_err, e_K);
    sort_i32(mu_good, n_good);
    int64_t psum_err[25] = {}, psum_good[25] = {};
    for (uint32_t i = 0u; i < e_K; ++i) psum_err[i + 1u] = psum_err[i] + mu_err[i];
    for (uint32_t i = 0u; i < n_good; ++i) psum_good[i + 1u] = psum_good[i] + mu_good[i];

    int64_t phi_K_q8[7] = {};
    phi_K_q8[0] = ref_dis_K_q8;
    for (uint32_t w = 1u; w <= 5u; ++w) {
        const uint32_t min_delta = 6u - w;
        int64_t best_phi = INT64_MAX;
        for (uint32_t a = 0u; a <= e_K; ++a) {
            const uint32_t req_good = (min_delta > a) ? (min_delta - a) : 0u;
            if (req_good > n_good) continue;
            const int64_t cand_phi = psum_err[e_K - a] + psum_good[req_good];
            if (cand_phi < best_phi) best_phi = cand_phi;
        }
        phi_K_q8[w] = (best_phi == INT64_MAX) ? 0 : best_phi;
    }

    auto add_log_q16 = [](int64_t f, int64_t s_val) noexcept -> int64_t {
        return (s_val == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (f + s_val);
    };

    ws->suf_exact_q16[dim][0] = 0;
    for (uint32_t k = 1u; k < 6u; ++k) ws->suf_exact_q16[dim][k] = BOBCAT_LOG_ZERO;
    ws->suf_ge6_q16[dim] = BOBCAT_LOG_ZERO;

    for (uint32_t r = dim; r > 0u; ) {
        --r;
        const uint8_t col = ws->sub_piv_cols[r];
        const int32_t lv = ws->work_q8[col];
        const int64_t d0 = (lv < 0) ? -lv : 0;
        const int64_t d1 = (lv > 0) ?  lv : 0;
        const uint32_t rb = bit_get_msb(ref_frame, col);
        const int64_t f_same = -((rb == 0u) ? d0 : d1) * int64_t{256};
        const int64_t f_diff = -((rb == 0u) ? d1 : d0) * int64_t{256};

        ws->suf_exact_q16[r][0] = add_log_q16(f_same, ws->suf_exact_q16[r + 1u][0]);
        for (uint32_t k = 1u; k < 6u; ++k) {
            ws->suf_exact_q16[r][k] = logadd_hi_fast(ceil_tbl, 
                add_log_q16(f_same, ws->suf_exact_q16[r + 1u][k]),
                add_log_q16(f_diff, ws->suf_exact_q16[r + 1u][k - 1u]));
        }
        const int64_t prev_ge5 = logadd_hi_fast(ceil_tbl, ws->suf_exact_q16[r + 1u][5], ws->suf_ge6_q16[r + 1u]);
        ws->suf_ge6_q16[r] = logadd_hi_fast(ceil_tbl, 
            add_log_q16(f_same, ws->suf_ge6_q16[r + 1u]),
            add_log_q16(f_diff, prev_ge5));
    }

    const int64_t base_hi = common_hi_q16 - fixed_dis_q8 * int64_t{256} - kAdsbLog2MFloorQ16;
    int64_t omitted_hi = BOBCAT_LOG_ZERO;

    const bool exact_w1 = (active_mask != 0ULL);
    auto emit_subtree = [&](int64_t pfx_dis_q8, uint32_t pfx_wt, uint32_t next_r) noexcept {
        const uint32_t cap_wt = (pfx_wt > 6u) ? 6u : pfx_wt;
        for (uint32_t dw = 0u; cap_wt + dw < 6u; ++dw) {
            const uint32_t W = cap_wt + dw;
            if (exact_w1 && W <= 1u) {
                continue;
            }
            const int64_t sv = ws->suf_exact_q16[next_r][dw];
            if (sv != BOBCAT_LOG_ZERO) {
                omitted_hi = logadd_hi_fast(ceil_tbl, 
                    omitted_hi, base_hi - (pfx_dis_q8 + phi_K_q8[W]) * int64_t{256} + sv);
            }
        }
        int64_t ge_tail = ws->suf_ge6_q16[next_r];
        for (uint32_t dw = 6u - cap_wt; dw < 6u; ++dw) {
            ge_tail = logadd_hi_fast(ceil_tbl, ge_tail, ws->suf_exact_q16[next_r][dw]);
        }
        if (ge_tail != BOBCAT_LOG_ZERO) {
            omitted_hi = logadd_hi_fast(ceil_tbl, omitted_hi, base_hi - pfx_dis_q8 * int64_t{256} + ge_tail);
        }
    };

    if (active_mask == 0ULL) {
        emit_subtree(0, 0u, 0u);
        return omitted_hi;
    }

    // Evaluate all dim (83 or 80) W == 1 single-row RREF neighbors c_ref ^ g_r across all 112 bits!
    uint64_t ref_l0 = 0ULL, ref_l1 = 0ULL;
    for (uint32_t j = fixed_prefix_bits; j < 112u; ++j) {
        if (bit_get_msb(ref_frame, j) != 0u) {
            if (j < 64u) ref_l0 |= (uint64_t{1} << j);
            else ref_l1 |= (uint64_t{1} << (j - 64u));
        }
    }
    uint64_t ret_l0[64], ret_l1[64];
    for (uint32_t c = 0u; c < ws->num_cands; ++c) {
        uint64_t a0 = 0ULL, a1 = 0ULL;
        if (((active_mask >> c) & 1ULL) != 0ULL) {
            for (uint32_t j = fixed_prefix_bits; j < 112u; ++j) {
                if (bit_get_msb(ws->cands[c].frame, j) != 0u) {
                    if (j < 64u) a0 |= (uint64_t{1} << j);
                    else a1 |= (uint64_t{1} << (j - 64u));
                }
            }
        }
        ret_l0[c] = a0;
        ret_l1[c] = a1;
    }
    for (uint32_t r = 0u; r < dim; ++r) {
        const uint64_t c0 = ref_l0 ^ ws->sub_rows[r][0];
        const uint64_t c1 = ref_l1 ^ ws->sub_rows[r][1];
        bool is_ret = false;
        for (uint32_t c = 0u; c < ws->num_cands; ++c) {
            if (((active_mask >> c) & 1ULL) != 0ULL && ret_l0[c] == c0 && ret_l1[c] == c1) {
                is_ret = true;
                break;
            }
        }
        if (!is_ret) {
            const uint32_t full_dis =
                ws->nib_dis[ 0][ c0         & 0xFu] + ws->nib_dis[ 1][(c0 >>  4u) & 0xFu] +
                ws->nib_dis[ 2][(c0 >>  8u) & 0xFu] + ws->nib_dis[ 3][(c0 >> 12u) & 0xFu] +
                ws->nib_dis[ 4][(c0 >> 16u) & 0xFu] + ws->nib_dis[ 5][(c0 >> 20u) & 0xFu] +
                ws->nib_dis[ 6][(c0 >> 24u) & 0xFu] + ws->nib_dis[ 7][(c0 >> 28u) & 0xFu] +
                ws->nib_dis[ 8][(c0 >> 32u) & 0xFu] + ws->nib_dis[ 9][(c0 >> 36u) & 0xFu] +
                ws->nib_dis[10][(c0 >> 40u) & 0xFu] + ws->nib_dis[11][(c0 >> 44u) & 0xFu] +
                ws->nib_dis[12][(c0 >> 48u) & 0xFu] + ws->nib_dis[13][(c0 >> 52u) & 0xFu] +
                ws->nib_dis[14][(c0 >> 56u) & 0xFu] + ws->nib_dis[15][(c0 >> 60u) & 0xFu] +
                ws->nib_dis[16][ c1         & 0xFu] + ws->nib_dis[17][(c1 >>  4u) & 0xFu] +
                ws->nib_dis[18][(c1 >>  8u) & 0xFu] + ws->nib_dis[19][(c1 >> 12u) & 0xFu] +
                ws->nib_dis[20][(c1 >> 16u) & 0xFu] + ws->nib_dis[21][(c1 >> 20u) & 0xFu] +
                ws->nib_dis[22][(c1 >> 24u) & 0xFu] + ws->nib_dis[23][(c1 >> 28u) & 0xFu] +
                ws->nib_dis[24][(c1 >> 32u) & 0xFu] + ws->nib_dis[25][(c1 >> 36u) & 0xFu] +
                ws->nib_dis[26][(c1 >> 40u) & 0xFu] + ws->nib_dis[27][(c1 >> 44u) & 0xFu];
            const int64_t dis_r = static_cast<int64_t>(full_dis) - zero_prefix_dis_q8;
            omitted_hi = logadd_hi_fast(ceil_tbl, omitted_hi, base_hi - dis_r * int64_t{256});
        }
    }

    ws->pfx_groups[0] = { active_mask, 0, 0u };
    uint32_t ng = 1u;

    for (uint32_t r = 0u; r < dim; ++r) {
        const uint8_t col = ws->sub_piv_cols[r];
        const int32_t lv = static_cast<int32_t>(ws->work_q8[col]);
        const int64_t d0 = (lv < 0) ? -lv : 0;
        const int64_t d1 = (lv > 0) ?  lv : 0;
        const uint32_t rb = bit_get_msb(ref_frame, col);
        uint64_t b1_mask = 0ULL;
        for (uint32_t c = 0u; c < ws->num_cands; ++c) {
            if (((active_mask >> c) & 1ULL) != 0ULL && bit_get_msb(ws->cands[c].frame, col) != 0u) {
                b1_mask |= (uint64_t{1} << c);
            }
        }
        uint32_t nxt_ng = 0u;
        for (uint32_t g = 0u; g < ng; ++g) {
            const uint64_t m = ws->pfx_groups[g].mask;
            const uint64_t m0 = m & ~b1_mask;
            const uint64_t m1 = m & b1_mask;
            const uint32_t w0 = (ws->pfx_groups[g].wt + (rb != 0u ? 1u : 0u) > 6u)
                ? 6u : (ws->pfx_groups[g].wt + (rb != 0u ? 1u : 0u));
            const uint32_t w1 = (ws->pfx_groups[g].wt + (rb != 1u ? 1u : 0u) > 6u)
                ? 6u : (ws->pfx_groups[g].wt + (rb != 1u ? 1u : 0u));
            if (m0 == 0ULL) {
                emit_subtree(ws->pfx_groups[g].dis_q8 + d0, w0, r + 1u);
            } else {
                ws->pfx_nxt[nxt_ng++] = { m0, ws->pfx_groups[g].dis_q8 + d0, w0 };
            }
            if (m1 == 0ULL) {
                emit_subtree(ws->pfx_groups[g].dis_q8 + d1, w1, r + 1u);
            } else {
                ws->pfx_nxt[nxt_ng++] = { m1, ws->pfx_groups[g].dis_q8 + d1, w1 };
            }
        }
        for (uint32_t g = 0u; g < nxt_ng; ++g) {
            ws->pfx_groups[g] = ws->pfx_nxt[g];
        }
        ng = nxt_ng;
    }
    return omitted_hi;
}

// ============================================================================
// 2. Shared Serial List Viterbi & Acyclic Sum-Product Omitted-Mass Helper
// ============================================================================

struct ListEntry {
    int64_t cost;
    uint32_t split_t;
    uint32_t alt_pred;
    uint32_t parent_ord;
    uint8_t traj[2100]; // max BLE T = 2056 + 27 = 2083 -> 2084 states
};


// ============================================================================
// 3. BLE Coded PHY (S=2 & S=8, Block 1 + Block 2, Exports 51–53)
// ============================================================================

static inline bool compute_ble_ws_bytes(uint32_t pdu_bits, size_t *out_bytes) noexcept {
    const size_t T = static_cast<size_t>(pdu_bits) + 27u;
    size_t term = 0u, v_raw = 0u, v_al = 0u, tot_raw = 0u;
    if (!checked_mul_size(T, 256u, &term) ||
        !checked_add_size(262144u, term, &v_raw) ||
        !round_up_64(v_raw, &v_al) ||
        !checked_add_size(131072u, v_al, &tot_raw) ||
        !round_up_64(tot_raw, out_bytes)) {
        return false;
    }
    return true;
}

static inline bool ble_pdu_syntax_valid(
    const bobcat_ble_params_t &p,
    const uint8_t *pdu_octets,
    size_t pdu_bytes) noexcept {
    if (pdu_bytes < 2u || pdu_octets[1] != static_cast<uint8_t>(pdu_bytes - 2u)) {
        return false;
    }
    // Bluetooth Core Spec v5.x Advertising Physical Channel PDU types 0x00..0x08 (0x09..0x0F RFU);
    // on Data Physical Channels (channel <= 36 && access_address != 0x8E89BED6u), LLID (bits 0..1) != 00.
    if (p.access_address == 0x8E89BED6u || p.channel >= 37u) {
        return (pdu_octets[0] & 0x0Fu) <= 0x08u;
    }
    return (pdu_octets[0] & 0x03u) != 0u;
}

static bobcat_status_t validate_ble_params(const bobcat_ble_params_t *p) noexcept {
    if (p->spreading == 0u) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    if (p->spreading != 2u && p->spreading != 8u) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    if (p->pdu_bits < 16u || p->pdu_bits > 2056u || (p->pdu_bits & 7u) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->channel > 39u || p->crc_init >= (uint32_t{1} << 24u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const uint32_t eff_list = (p->list == 0u) ? 1u : p->list;
    if (eff_list != 1u && eff_list != 8u && eff_list != 16u && eff_list != 32u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    return BOBCAT_OK;
}

// BLE CRC-24 (poly 0x00065B, chronological bit stream, seed crc_init)
static inline uint32_t ble_crc24_msb(const uint8_t *chron_bytes, size_t bit_count, uint32_t crc_init) noexcept {
    const size_t full_bytes = bit_count >> 3u;
    uint32_t reg = crc_init & 0xFFFFFFu;
    for (size_t bi = 0u; bi < full_bytes; ++bi) {
        reg = ((reg << 8u) & 0xFFFFFFu) ^ kWlTbl.ble_crc24_byte[((reg >> 16u) ^ chron_bytes[bi]) & 0xFFu];
    }
    for (size_t i = (full_bytes << 3u); i < bit_count; ++i) {
        const uint32_t b = bit_get_msb(chron_bytes, i);
        const uint32_t fb = ((reg >> 23u) & 1u) ^ b;
        reg = ((reg << 1u) & 0xFFFFFFu) ^ (fb != 0u ? 0x00065Bu : 0u);
    }
    return reg;
}

static inline void ble_whiten_bits_msb(uint8_t *chron_bytes, size_t bit_count, uint32_t channel) noexcept {
    const size_t full_bytes = bit_count >> 3u;
    const uint8_t *wmask = kWlTbl.ble_whiten[channel];
    for (size_t bi = 0u; bi < full_bytes; ++bi) {
        chron_bytes[bi] ^= wmask[bi];
    }
    if ((bit_count & 7u) != 0u) {
        const uint8_t rem_mask = static_cast<uint8_t>(0xFFu << (8u - static_cast<uint32_t>(bit_count & 7u)));
        chron_bytes[full_bytes] ^= static_cast<uint8_t>(wmask[full_bytes] & rem_mask);
    }
}

static void ble_encode_full_chips(
    const WirelessKernelTable &wk,
    const bobcat_ble_params_t &p,
    const uint8_t *pdu_octets,
    uint8_t *chron_body, // scratch >= 264 bytes
    uint8_t *out_chips_msb) noexcept {
    const size_t pdu_bytes = p.pdu_bits >> 3u;
    const size_t total_chips = 296u + static_cast<size_t>(p.spreading) * (p.pdu_bits + 27u);
    memset(out_chips_msb, 0, packed_bit_bytes(total_chips));

    // Block 1: 32-bit AA (LSB first) + 2-bit CI (10 for S=2, 00 for S=8) + 3-bit TERM1 (000)
    size_t chip_pos = 0u;
    uint32_t st = 0u;
    for (uint32_t step = 0u; step < 37u; ++step) {
        uint32_t b = 0u;
        if (step < 32u) {
            b = (p.access_address >> step) & 1u;
        } else if (step == 32u) {
            b = (p.spreading == 2u) ? 1u : 0u;
        } else {
            b = 0u;
        }
        const uint32_t v = ((st << 1u) | b) & 0x0Fu;
        const uint32_t y0 = static_cast<uint32_t>(popcount32(v & 0x0Fu) & 1);
        const uint32_t y1 = static_cast<uint32_t>(popcount32(v & 0x0Du) & 1);
        st = v & 0x07u;
        const uint32_t ys[2] = { y0, y1 };
        for (uint32_t j = 0u; j < 2u; ++j) {
            // 0 -> 0011, 1 -> 1100
            const uint32_t pat = (ys[j] != 0u) ? 0x0Cu : 0x03u;
            for (uint32_t c = 0u; c < 4u; ++c) {
                bit_set_msb(out_chips_msb, chip_pos++, (pat >> (3u - c)) & 1u);
            }
        }
    }

    // Block 2: serialize PDU octets LSB-first -> chron_body[0..pdu_bytes-1]
    wk.reverse_bytes_lsb_msb(pdu_octets, chron_body, pdu_bytes);
    const uint32_t crc24 = ble_crc24_msb(chron_body, p.pdu_bits, p.crc_init);
    chron_body[pdu_bytes + 0u] = static_cast<uint8_t>((crc24 >> 16u) & 0xFFu);
    chron_body[pdu_bytes + 1u] = static_cast<uint8_t>((crc24 >> 8u) & 0xFFu);
    chron_body[pdu_bytes + 2u] = static_cast<uint8_t>(crc24 & 0xFFu);
    ble_whiten_bits_msb(chron_body, p.pdu_bits + 24u, p.channel);

    st = 0u;
    const uint32_t T2 = p.pdu_bits + 27u;
    for (uint32_t step = 0u; step < T2; ++step) {
        const uint32_t b = (step < p.pdu_bits + 24u) ? bit_get_msb(chron_body, step) : 0u;
        const uint32_t v = ((st << 1u) | b) & 0x0Fu;
        const uint32_t y0 = static_cast<uint32_t>(popcount32(v & 0x0Fu) & 1);
        const uint32_t y1 = static_cast<uint32_t>(popcount32(v & 0x0Du) & 1);
        st = v & 0x07u;
        if (p.spreading == 2u) {
            bit_set_msb(out_chips_msb, chip_pos++, y0);
            bit_set_msb(out_chips_msb, chip_pos++, y1);
        } else {
            const uint32_t ys[2] = { y0, y1 };
            for (uint32_t j = 0u; j < 2u; ++j) {
                const uint32_t pat = (ys[j] != 0u) ? 0x0Cu : 0x03u;
                for (uint32_t c = 0u; c < 4u; ++c) {
                    bit_set_msb(out_chips_msb, chip_pos++, (pat >> (3u - c)) & 1u);
                }
            }
        }
    }
}

// ============================================================================
// 4. RFID EPC Gen2 (Query CRC-5 & 128-bit EPC FM0 / Miller MLSE, Exports 54–56)
// ============================================================================

static inline bobcat_status_t validate_rfid_params(
    const bobcat_rfid_params_t *p, size_t *out_ws_bytes) noexcept {
    if (p->profile == 0u) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    if (p->profile == BOBCAT_RFID_QUERY) {
        const bobcat_mlse_params_t &ln = p->line;
        if (ln.line_code != 0u || ln.data_bits != 0u || ln.m != 0u ||
            ln.list != 0u || ln.last_level != 0u || ln.last_bit != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        *out_ws_bytes = 16384u;
        return BOBCAT_OK;
    }
    if (p->profile == BOBCAT_RFID_EPC) {
        const bobcat_mlse_params_t &ln = p->line;
        if (ln.data_bits != 128u || ln.last_level > 1u || ln.last_bit > 1u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        const uint32_t eff_list = (ln.list == 0u) ? 1u : ln.list;
        if (eff_list != 1u && eff_list != 2u && eff_list != 4u && eff_list != 8u && eff_list != 16u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        size_t S = 0u;
        if (ln.line_code == BOBCAT_FM0) {
            if (ln.m != 1u || ln.last_bit != 0u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            S = 2u;
        } else if (ln.line_code == BOBCAT_MILLER) {
            if (ln.m != 2u && ln.m != 4u && ln.m != 8u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            S = 4u;
        } else {
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
        }
        // V(128, S) + 65536 = R(262144 + 16*128*S + 128*128) + 65536
        size_t v_al = 0u;
        if (!round_up_64(262144u + 2048u * S + 16384u, &v_al)) {
            return BOBCAT_ERR_OVERFLOW;
        }
        *out_ws_bytes = v_al + 65536u;
        return BOBCAT_OK;
    }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

static inline uint32_t rfid_crc5_msb(const uint8_t *buf, size_t bit_count) noexcept {
    uint32_t reg = 0x09u;
    for (size_t i = 0u; i < bit_count; ++i) {
        const uint32_t b = bit_get_msb(buf, i);
        const uint32_t fb = ((reg >> 4u) & 1u) ^ b;
        reg = ((reg << 1u) & 0x1Fu) ^ (fb != 0u ? 0x09u : 0u);
    }
    return reg;
}

static inline uint16_t rfid_crc16_raw_msb(const uint8_t *buf, size_t bit_count) noexcept {
    const size_t full_bytes = bit_count >> 3u;
    uint16_t reg = 0xFFFFu;
    for (size_t bi = 0u; bi < full_bytes; ++bi) {
        reg = static_cast<uint16_t>((static_cast<uint32_t>(reg) << 8u) & 0xFFFFu) ^
              kWlTbl.rfid_crc16_byte[((static_cast<uint32_t>(reg) >> 8u) ^ buf[bi]) & 0xFFu];
    }
    for (size_t i = (full_bytes << 3u); i < bit_count; ++i) {
        const uint32_t b = bit_get_msb(buf, i);
        const uint32_t fb = ((static_cast<uint32_t>(reg) >> 15u) & 1u) ^ b;
        reg = static_cast<uint16_t>((static_cast<uint32_t>(reg) << 1u) & 0xFFFFu);
        if (fb != 0u) {
            reg ^= 0x1021u;
        }
    }
    return reg;
}

[[maybe_unused]] static inline void rfid_encode_line_half_levels(
    uint32_t line_code,
    uint32_t last_level,
    uint32_t last_bit,
    const uint8_t bits128[16],
    uint8_t out_half32[32]) noexcept {
    memset(out_half32, 0, 32u);
    uint32_t l = last_level & 1u;
    uint32_t p = last_bit & 1u;
    for (uint32_t i = 0u; i < 128u; ++i) {
        const uint32_t b = bit_get_msb(bits128, i);
        uint32_t a = 0u, d = 0u;
        if (line_code == BOBCAT_FM0) {
            a = l ^ 1u;
            d = a ^ (1u - b);
            l = d;
        } else {
            a = l ^ ((1u - p) & (1u - b));
            d = a ^ b;
            l = d;
            p = b;
        }
        bit_set_msb(out_half32, 2u * i, a);
        bit_set_msb(out_half32, 2u * i + 1u, d);
    }
}

} // namespace

// ============================================================================
// Public Entry Implementations (Exports 48–56)
// ============================================================================

bobcat_status_t adsb_workspace_bytes_entry(const bobcat_adsb_params_t *p, size_t *bytes) noexcept {
    if (bytes == nullptr || !is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_status_t st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = validate_adsb_params_domain(p, /*is_query=*/true);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[2] = { { p, sizeof(*p), false }, { bytes, sizeof(*bytes), true } };
    st = check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    *bytes = kAdsbWorkspaceBytes;
    return BOBCAT_OK;
}

bobcat_status_t adsb_encode_entry(
    const bobcat_context_t *ctx, const bobcat_adsb_params_t *p,
    bobcat_ro_t payload, bobcat_rw_t workspace, bobcat_rw_t frame) noexcept {
    bobcat_status_t st = validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    if ((p->flags & ~BOBCAT_EXPERIMENTAL_ADSB) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (((ctx->flags & BOBCAT_EXPERIMENTAL_ADSB) == 0u) ||
        ((p->flags & BOBCAT_EXPERIMENTAL_ADSB) == 0u)) {
        return BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED;
    }
    if (payload.data == nullptr || workspace.data == nullptr || frame.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { payload.data, payload.bytes, false },
        { workspace.data, workspace.bytes, true },
        { frame.data, frame.bytes, true },
    };
    st = check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = validate_adsb_params_domain(p, /*is_query=*/false);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.bytes < kAdsbWorkspaceBytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    if (payload.bytes != 11u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    static constexpr size_t out_bytes = 14u;
    if (frame.bytes < out_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }

    const uint8_t *in = static_cast<const uint8_t *>(payload.data);
    const uint32_t df = (static_cast<uint32_t>(in[0]) >> 3u) & 0x1Fu;
    const uint32_t cf = static_cast<uint32_t>(in[0]) & 0x07u;
    if (!((df == 17u) || (df == 18u && cf == 0u))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const uint32_t addr24 =
        (static_cast<uint32_t>(in[1]) << 16u) |
        (static_cast<uint32_t>(in[2]) << 8u) |
        static_cast<uint32_t>(in[3]);
    if (p->known_address != BOBCAT_NO_INDEX && addr24 != p->known_address) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    uint8_t *staged = arena.alloc_array<uint8_t>(16u);
    if (staged == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    memset(staged, 0, 16u);
    memcpy(staged, in, payload.bytes);

    const uint32_t crc24 = modes_crc24_msb(staged, payload.bytes * 8u);
    staged[payload.bytes + 0u] = static_cast<uint8_t>((crc24 >> 16u) & 0xFFu);
    staged[payload.bytes + 1u] = static_cast<uint8_t>((crc24 >> 8u) & 0xFFu);
    staged[payload.bytes + 2u] = static_cast<uint8_t>(crc24 & 0xFFu);

    commit_bytes_exact(frame, staged, out_bytes);
    return BOBCAT_OK;
}

bobcat_status_t adsb_decode_entry(
    const bobcat_context_t *ctx, const bobcat_adsb_params_t *p,
    const bobcat_rx_t *rx, bobcat_ro_t sums_q12, bobcat_rw_t workspace,
    bobcat_rw_t frame, bobcat_soft_result_t *report) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    if ((p->flags & ~BOBCAT_EXPERIMENTAL_ADSB) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (((ctx->flags & BOBCAT_EXPERIMENTAL_ADSB) == 0u) ||
        ((p->flags & BOBCAT_EXPERIMENTAL_ADSB) == 0u)) {
        return BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED;
    }
    st = deferred::check_rx_ptr(rx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (sums_q12.data == nullptr || frame.data == nullptr ||
        report == nullptr || !is_aligned_ptr(report, alignof(bobcat_soft_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    size_t rx_data_bytes = 0u;
    size_t rx_ref_bytes = 0u;
    if (!checked_llr_span_bytes(rx->data, &rx_data_bytes) ||
        !checked_llr_span_bytes(rx->reference, &rx_ref_bytes) ||
        !span_address_valid(sums_q12.data, sums_q12.bytes) ||
        !span_address_valid(frame.data, frame.bytes) ||
        !span_address_valid(report, sizeof(*report))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    const SpanRef spans[10] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { rx, sizeof(*rx), false },
        { rx->policy, sizeof(*rx->policy), false },
        { rx->data.data, rx_data_bytes, false },
        { rx->reference.data, rx_ref_bytes, false },
        { sums_q12.data, sums_q12.bytes, false },
        { workspace.data, workspace.bytes, true },
        { frame.data, frame.bytes, true },
        { report, sizeof(*report), true }
    };
    st = check_no_writable_overlaps(spans, 10u);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = check_rx_data_ref_disjoint(*rx);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = validate_adsb_params_domain(p, /*is_query=*/false);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.bytes < kAdsbWorkspaceBytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    if (rx->data.count != 112u ||
        !is_aligned_ptr(sums_q12.data, alignof(int16_t)) ||
        sums_q12.bytes != 112u * sizeof(int16_t)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (frame.bytes < 14u) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    if (rx->policy->fa_bits < 24u || rx->policy->odds_bits < 10u || rx->policy->looks < 1u) {
        return BOBCAT_ERR_CALIBRATION;
    }
    clear_workspace_diag(workspace);

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    AdsbWorkspace *ws = arena.alloc_array<AdsbWorkspace>(1u);
    if (ws == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    uint32_t clamped = 0u;
    st = verify::ingest_llr_span_q8(*core_tbl, rx->data, rx->policy->llr_scale_q16, ws->orig_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }
    int64_t ref_lo = 0;
    bool has_nz_ref = false;
    st = ingest_and_score_reference(*core_tbl, *rx, &clamped, &ref_lo, &has_nz_ref);
    if (st != BOBCAT_OK) {
        return st;
    }

    const WirelessKernelTable *wk = resolve_wireless_kernels(ctx->active_isa);
    const uint32_t valid_sums = wk->adsb_count_valid_sums(
        static_cast<const int16_t *>(sums_q12.data),
        (p->burst_bits > 0u) ? p->burst_start : 0u,
        p->burst_bits);
    const bool sync_and_sums_ok =
        (rx->reference.count >= 16u) && has_nz_ref && (ref_lo >= 0) && (valid_sums >= 96u);

    memcpy(ws->work_q8, ws->orig_q8, sizeof(ws->orig_q8));
    uint32_t m_cols = 0u;
    bool in_w[112] = {};
    if (p->burst_bits == 0u) {
        uint32_t sort_keys[112];
        for (uint32_t i = 0u; i < 112u; ++i) {
            const int32_t lv = ws->orig_q8[i];
            const uint32_t mv = static_cast<uint32_t>(lv < 0 ? -lv : lv);
            sort_keys[i] = (mv << 8u) | i;
        }
        for (uint32_t i = 1u; i < 112u; ++i) {
            const uint32_t kv = sort_keys[i];
            uint32_t pos = i;
            while (pos > 0u && sort_keys[pos - 1u] > kv) {
                sort_keys[pos] = sort_keys[pos - 1u];
                --pos;
            }
            sort_keys[pos] = kv;
        }
        for (uint32_t i = 0u; i < 112u; ++i) {
            ws->col_order[i] = static_cast<uint8_t>(sort_keys[i] & 0xFFu);
        }
        m_cols = 14u;
        for (uint32_t c = 0u; c < 14u; ++c) {
            ws->w_cols[c] = ws->col_order[c];
            in_w[ws->w_cols[c]] = true;
        }
    } else {
        m_cols = p->burst_bits;
        for (uint32_t c = 0u; c < m_cols; ++c) {
            const uint8_t idx = static_cast<uint8_t>(p->burst_start + c);
            ws->w_cols[c] = idx;
            in_w[idx] = true;
            ws->work_q8[idx] = 0; // Erase declared burst LLRs!
        }
    }

    uint8_t orig_hard[112];
    uint8_t work_hard[112];
    uint32_t rhs = 0u;
    for (uint32_t i = 0u; i < 112u; ++i) {
        orig_hard[i] = (ws->orig_q8[i] < 0) ? 1u : 0u;
        work_hard[i] = (ws->work_q8[i] < 0) ? 1u : 0u;
        if (!in_w[i] && work_hard[i] != 0u) {
            rhs ^= kWlTbl.modes_h_col[i];
        }
    }

    // Build 24 x (m_cols + 1) augmented matrix in uint32_t rows (bit c for w_cols[c], bit m_cols for rhs)
    uint32_t aug_row[24];
    for (uint32_t r = 0u; r < 24u; ++r) {
        uint32_t row_mask = ((rhs >> r) & 1u) << m_cols;
        for (uint32_t c = 0u; c < m_cols; ++c) {
            row_mask |= (((kWlTbl.modes_h_col[ws->w_cols[c]] >> r) & 1u) << c);
        }
        aug_row[r] = row_mask;
    }

    uint32_t piv_row_for_col[16];
    for (uint32_t c = 0u; c < m_cols; ++c) {
        piv_row_for_col[c] = 24u;
    }
    uint32_t rank_w = 0u;
    for (uint32_t c = 0u; c < m_cols && rank_w < 24u; ++c) {
        uint32_t piv = 24u;
        for (uint32_t r = rank_w; r < 24u; ++r) {
            if (((aug_row[r] >> c) & 1u) != 0u) {
                piv = r;
                break;
            }
        }
        if (piv == 24u) {
            continue;
        }
        if (piv != rank_w) {
            const uint32_t tmp = aug_row[rank_w];
            aug_row[rank_w] = aug_row[piv];
            aug_row[piv] = tmp;
        }
        for (uint32_t r = 0u; r < 24u; ++r) {
            if (r != rank_w && ((aug_row[r] >> c) & 1u) != 0u) {
                aug_row[r] ^= aug_row[rank_w];
            }
        }
        piv_row_for_col[c] = rank_w;
        ++rank_w;
    }

    // Check consistency on zero rows rank_w .. 23
    for (uint32_t r = rank_w; r < 24u; ++r) {
        if (((aug_row[r] >> m_cols) & 1u) != 0u) {
            return fail_wl_soft_diag(
                workspace, BOBCAT_ERR_UNCORRECTABLE, nullptr, INT64_MAX, INT64_MAX, 0u, 0u);
        }
    }
    const uint32_t nullity = m_cols - rank_w;
    if (nullity > 6u || (24u - rank_w) < 8u) {
        return fail_wl_soft_diag(
            workspace, BOBCAT_ERR_REJECTED_UNVERIFIED, nullptr, INT64_MAX, INT64_MAX, 0u, 0u);
    }

    uint32_t x_part = 0u;
    uint32_t null_basis[6] = {};
    uint32_t nb_cnt = 0u;
    for (uint32_t c = 0u; c < m_cols; ++c) {
        if (piv_row_for_col[c] < 24u) {
            if (((aug_row[piv_row_for_col[c]] >> m_cols) & 1u) != 0u) {
                x_part |= (1u << c);
            }
        } else {
            uint32_t vec = (1u << c);
            for (uint32_t pc = 0u; pc < m_cols; ++pc) {
                const uint32_t pr = piv_row_for_col[pc];
                if (pr < 24u && ((aug_row[pr] >> c) & 1u) != 0u) {
                    vec |= (1u << pc);
                }
            }
            null_basis[nb_cnt++] = vec;
        }
    }

    uint8_t zero_tmpl[16]{};
    int64_t z_lo = 0, z_hi = 0, z_dis = 0;
    verify::score_template_q8(*core_tbl, ws->work_q8, zero_tmpl, 112u, 0u, &z_lo, &z_hi, &z_dis);
    const int64_t common_lo_q16 = z_lo + z_dis * int64_t{256};
    const int64_t common_hi_q16 = z_hi + z_dis * int64_t{256};
    for (uint32_t ni = 0u; ni < 28u; ++ni) {
        const int16_t *lp = ws->work_q8 + (ni << 2u);
        const int32_t l0 = lp[0], l1 = lp[1], l2 = lp[2], l3 = lp[3];
        const uint32_t a0 = static_cast<uint32_t>(l0 < 0 ? -l0 : 0), b0 = static_cast<uint32_t>(l0 > 0 ? l0 : 0);
        const uint32_t a1 = static_cast<uint32_t>(l1 < 0 ? -l1 : 0), b1 = static_cast<uint32_t>(l1 > 0 ? l1 : 0);
        const uint32_t a2 = static_cast<uint32_t>(l2 < 0 ? -l2 : 0), b2 = static_cast<uint32_t>(l2 > 0 ? l2 : 0);
        const uint32_t a3 = static_cast<uint32_t>(l3 < 0 ? -l3 : 0), b3 = static_cast<uint32_t>(l3 > 0 ? l3 : 0);
        uint32_t *lut = ws->nib_dis[ni];
        const uint32_t s00 = a0 + a1, s10 = b0 + a1, s01 = a0 + b1, s11 = b0 + b1;
        const uint32_t t00 = a2 + a3, t10 = b2 + a3, t01 = a2 + b3, t11 = b2 + b3;
        lut[ 0] = s00 + t00; lut[ 1] = s10 + t00; lut[ 2] = s01 + t00; lut[ 3] = s11 + t00;
        lut[ 4] = s00 + t10; lut[ 5] = s10 + t10; lut[ 6] = s01 + t10; lut[ 7] = s11 + t10;
        lut[ 8] = s00 + t01; lut[ 9] = s10 + t01; lut[10] = s01 + t01; lut[11] = s11 + t01;
        lut[12] = s00 + t11; lut[13] = s10 + t11; lut[14] = s01 + t11; lut[15] = s11 + t11;
    }

    const uint32_t num_sols = (1u << nullity);
    ws->num_cands = 0u;
    for (uint32_t mask = 0u; mask < num_sols; ++mask) {
        uint32_t x_sol = x_part;
        for (uint32_t b = 0u; b < nullity; ++b) {
            if (((mask >> b) & 1u) != 0u) {
                x_sol ^= null_basis[b];
            }
        }
        AdsbCand &cand = ws->cands[ws->num_cands];
        memset(cand.frame, 0, 14u);
        for (uint32_t i = 0u; i < 112u; ++i) {
            if (!in_w[i] && work_hard[i] != 0u) {
                bit_set_msb(cand.frame, i, 1u);
            }
        }
        for (uint32_t c = 0u; c < m_cols; ++c) {
            if (((x_sol >> c) & 1u) != 0u) {
                bit_set_msb(cand.frame, ws->w_cols[c], 1u);
            }
        }

        const bool crc_ok = (modes_crc24_msb(cand.frame, 112u) == 0u);
        const uint32_t df = (static_cast<uint32_t>(cand.frame[0]) >> 3u) & 0x1Fu;
        const uint32_t cf = static_cast<uint32_t>(cand.frame[0]) & 0x07u;
        const bool df_ok = (df == 17u) || (df == 18u && cf == 0u);
        const uint32_t addr24 =
            (static_cast<uint32_t>(cand.frame[1]) << 16u) |
            (static_cast<uint32_t>(cand.frame[2]) << 8u) |
            static_cast<uint32_t>(cand.frame[3]);
        const bool addr_ok = (p->known_address == BOBCAT_NO_INDEX) || (addr24 == p->known_address);

        uint32_t tot_chg = 0u;
        uint32_t nb_chg = 0u;
        for (uint32_t i = 0u; i < 112u; ++i) {
            if (bit_get_msb(cand.frame, i) != orig_hard[i]) {
                ++tot_chg;
                const bool in_decl_burst =
                    (p->burst_bits > 0u) && (i >= p->burst_start) && (i < p->burst_start + p->burst_bits);
                if (!in_decl_burst) {
                    ++nb_chg;
                }
            }
        }

        const bool syntax_ok = df_ok && addr_ok;
        const bool track_ok =
            (p->track_confirmed == 1u) &&
            (p->known_address != BOBCAT_NO_INDEX) &&
            (addr24 == p->known_address);

        int64_t dis_q8 = 0;
        for (uint32_t i = 0u; i < 112u; ++i) {
            const uint32_t cb = bit_get_msb(cand.frame, i);
            const int32_t lv = ws->work_q8[i];
            dis_q8 += (cb == 0u) ? ((lv < 0) ? -lv : 0) : ((lv > 0) ? lv : 0);
        }
        cand.disagree_q8 = dis_q8;
        cand.log_mass_lo = common_lo_q16 - dis_q8 * int64_t{256} - kAdsbLog2MCeilQ16;
        cand.log_mass_hi = common_hi_q16 - dis_q8 * int64_t{256} - kAdsbLog2MFloorQ16;
        cand.total_changes = tot_chg;
        cand.nonburst_changes = nb_chg;

        uint32_t chk = BOBCAT_CHECK_CRC | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SYNC |
                       BOBCAT_CHECK_TRACK | BOBCAT_CHECK_REENCODE;
        uint32_t fld = 0u;
        if (!crc_ok) fld |= (BOBCAT_CHECK_CRC | BOBCAT_CHECK_REENCODE);
        if (!syntax_ok) fld |= BOBCAT_CHECK_SYNTAX;
        if (!sync_and_sums_ok) fld |= BOBCAT_CHECK_SYNC;
        if ((tot_chg >= 2u || (rx->policy->required_checks & BOBCAT_CHECK_TRACK) != 0u) && !track_ok) {
            fld |= BOBCAT_CHECK_TRACK;
        }
        cand.checked = chk;
        cand.failed = fld;
        ++ws->num_cands;
    }

    // Sort ascending by disagree_q8, then lexicographic packed wire bytes
    for (uint32_t i = 1u; i < ws->num_cands; ++i) {
        AdsbCand key = ws->cands[i];
        uint32_t pos = i;
        while (pos > 0u) {
            if (ws->cands[pos - 1u].disagree_q8 < key.disagree_q8 ||
                (ws->cands[pos - 1u].disagree_q8 == key.disagree_q8 &&
                 memcmp(ws->cands[pos - 1u].frame, key.frame, 14u) <= 0)) {
                break;
            }
            ws->cands[pos] = ws->cands[pos - 1u];
            --pos;
        }
        ws->cands[pos] = key;
    }

    const uint32_t res_rank = 24u - rank_w;
    for (uint32_t i = 0u; i < ws->num_cands; ++i) {
        bobcat_candidate_t &vc = ws->verify_list[i];
        vc.log_mass_lo = ws->cands[i].log_mass_lo;
        vc.log_mass_hi = ws->cands[i].log_mass_hi;
        vc.index = i;
        vc.checked = ws->cands[i].checked;
        vc.failed = ws->cands[i].failed;
        vc.residual_rank = res_rank;
    }

    const bool tied = (ws->num_cands >= 2u && ws->cands[0].disagree_q8 == ws->cands[1].disagree_q8);
    bobcat_verify_policy_t pol_eff = *rx->policy;
    pol_eff.required_checks |= (BOBCAT_CHECK_CRC | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SYNC | BOBCAT_CHECK_REENCODE);

    bobcat_evidence_t ev{};
    ev.flags = BOBCAT_V_EXPERIMENTAL |
               (p->burst_bits > 0u ? static_cast<uint32_t>(BOBCAT_V_ERASURE) : 0u) |
               (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
               (tied ? static_cast<uint32_t>(BOBCAT_V_TIE) : 0u);
    ev.reference_lo = ref_lo;
    if (pol_eff.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        // DF17: first 5 bits = 10001 -> byte 0 = 0x88; DF18 CF=0: first 8 bits = 10010000 -> byte 0 = 0x90
        const int64_t u17 = eval_adsb_coset_omitted_hi(ws, common_hi_q16, 5u, 0x88u);
        const int64_t u18 = eval_adsb_coset_omitted_hi(ws, common_hi_q16, 8u, 0x90u);
        ev.omitted_hi = logadd_hi_fast(verify::logadd_ceil_table(), u17, u18);
    } else {
        ev.omitted_hi = BOBCAT_LOG_ZERO;
    }

    bobcat_verify_result_t vr{};
    st = verify::evaluate_candidates(
        *core_tbl, pol_eff, ev, ws->verify_list, ws->num_cands,
        { ws->verify_ws, sizeof(ws->verify_ws) }, &vr,
        verify::with_rx_widths(
            verify::make_adsb_cell_tag(
                p->track_confirmed, p->known_address != BOBCAT_NO_INDEX,
                p->known_address, p->burst_bits, p->burst_start),
            *rx),
        static_cast<uint32_t>(rx->reference.count));
    if (st != BOBCAT_OK) {
        return st;
    }
    if (vr.accepted != 1u || vr.winner >= ws->num_cands ||
        ws->cands[vr.winner].nonburst_changes > 4u) {
        if (vr.winner < ws->num_cands && ws->cands[vr.winner].nonburst_changes > 4u) {
            vr.accepted = 0u;
            vr.flags &= ~static_cast<uint32_t>(BOBCAT_V_CHECKS_PASS);
        }
        const int64_t d_best = (ws->num_cands >= 1u) ? ws->cands[0].disagree_q8 : INT64_MAX;
        const int64_t d_sec  = (ws->num_cands >= 2u) ? ws->cands[1].disagree_q8 : INT64_MAX;
        return fail_wl_soft_diag(
            workspace, BOBCAT_ERR_REJECTED_UNVERIFIED, &vr, d_best, d_sec, 0u, num_sols);
    }

    const AdsbCand &win = ws->cands[vr.winner];
    const int64_t second_m = (ws->num_cands >= 2u)
        ? ws->cands[(vr.winner == 0u) ? 1u : 0u].disagree_q8
        : INT64_MAX;
    bobcat_soft_result_t staged_rep{};
    staged_rep.verify = vr;
    staged_rep.best_metric = win.disagree_q8;
    staged_rep.second_metric = second_m;
    staged_rep.kind = (p->burst_bits > 0u)
        ? static_cast<uint32_t>(BOBCAT_ERASURE_RECOVERED)
        : ((win.total_changes == 0u)
            ? static_cast<uint32_t>(BOBCAT_ORIGINAL_VALID)
            : static_cast<uint32_t>(BOBCAT_SOFT_LIST_CONFIRMED));
    staged_rep.corrected = win.total_changes;
    staged_rep.iterations = 0u;
    staged_rep.trials = num_sols;

    VerifiedTicket ticket{};
    if (!VerifiedTicket::issue(&ticket, win.frame, 14u, kAdsbProfileTag, 1u, vr)) {
        return fail_wl_soft_diag(
            workspace, BOBCAT_ERR_REJECTED_UNVERIFIED, &vr, win.disagree_q8, second_m, 0u, num_sols);
    }
    st = ticket.commit_soft(frame, win.frame, 14u, kAdsbProfileTag, 1u, staged_rep, report);
    if (st == BOBCAT_OK) {
        clear_workspace_diag(workspace);
    }
    return st;
}

// ============================================================================
// BLE Coded PHY Entries (Exports 51–53)
// ============================================================================

bobcat_status_t ble_workspace_bytes_entry(const bobcat_ble_params_t *p, size_t *bytes) noexcept {
    if (bytes == nullptr || !is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_status_t st = deferred::check_hdr_no_res(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[2] = { { p, sizeof(*p), false }, { bytes, sizeof(*bytes), true } };
    st = check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = validate_ble_params(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    size_t ws_sz = 0u;
    if (!compute_ble_ws_bytes(p->pdu_bits, &ws_sz)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    *bytes = ws_sz;
    return BOBCAT_OK;
}

bobcat_status_t ble_encode_entry(
    const bobcat_context_t *ctx, const bobcat_ble_params_t *p,
    bobcat_ro_t pdu, bobcat_rw_t workspace, bobcat_rw_t chips) noexcept {
    bobcat_status_t st = validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_hdr_no_res(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (pdu.data == nullptr || pdu.bytes == 0u || chips.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { pdu.data, pdu.bytes, false },
        { workspace.data, workspace.bytes, true },
        { chips.data, chips.bytes, true }
    };
    st = check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = validate_ble_params(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat_ble_params_t norm_p = *p;
    if (norm_p.list == 0u) {
        norm_p.list = 1u;
    }
    p = &norm_p;
    size_t req_ws = 0u;
    if (!compute_ble_ws_bytes(p->pdu_bits, &req_ws)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (workspace.bytes < req_ws) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    if (pdu.bytes != (p->pdu_bits >> 3u) ||
        !ble_pdu_syntax_valid(*p, static_cast<const uint8_t *>(pdu.data), pdu.bytes)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const size_t total_chips = 296u + static_cast<size_t>(p->spreading) * (p->pdu_bits + 27u);
    const size_t req_chip_bytes = packed_bit_bytes(total_chips);
    if (chips.bytes < req_chip_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    uint8_t *chron_body = arena.alloc_array<uint8_t>(320u);
    uint8_t *staged_chips = arena.alloc_array<uint8_t>(req_chip_bytes);
    if (staged_chips == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const WirelessKernelTable *wk = resolve_wireless_kernels(ctx->active_isa);
    ble_encode_full_chips(*wk, *p, static_cast<const uint8_t *>(pdu.data), chron_body, staged_chips);
    commit_bytes_exact(chips, staged_chips, req_chip_bytes);
    return BOBCAT_OK;
}

struct BleCand {
    uint8_t pdu[264];
    uint32_t list_slot;
    int64_t disagree_q8;
    int64_t log_mass_lo;
    int64_t log_mass_hi;
    uint32_t changed_chips;
    uint32_t checked;
    uint32_t failed;
};

struct BleAcyclicGroup {
    uint64_t mask;
    int64_t alpha_q16;
    uint32_t state;
};

bobcat_status_t ble_decode_entry(
    const bobcat_context_t *ctx, const bobcat_ble_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t pdu,
    bobcat_soft_result_t *report) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_hdr_no_res(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_rx_ptr(rx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (pdu.data == nullptr || report == nullptr || !is_aligned_ptr(report, alignof(bobcat_soft_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    size_t rx_data_bytes = 0u;
    size_t rx_ref_bytes = 0u;
    if (!checked_llr_span_bytes(rx->data, &rx_data_bytes) ||
        !checked_llr_span_bytes(rx->reference, &rx_ref_bytes) ||
        !span_address_valid(pdu.data, pdu.bytes) ||
        !span_address_valid(report, sizeof(*report))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    const SpanRef spans[8] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { rx, sizeof(*rx), false },
        { rx->policy, sizeof(*rx->policy), false },
        { rx->data.data, rx_data_bytes, false },
        { rx->reference.data, rx_ref_bytes, false },
        { workspace.data, workspace.bytes, true },
        { pdu.data, pdu.bytes, true }
    };
    st = check_no_writable_overlaps(spans, 8u);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef rep_spans[5] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { rx->data.data, rx_data_bytes, false },
        { rx->reference.data, rx_ref_bytes, false },
        { report, sizeof(*report), true }
    };
    st = check_no_writable_overlaps(rep_spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (ranges_overlap(workspace.data, workspace.bytes, report, sizeof(*report)) ||
        ranges_overlap(pdu.data, pdu.bytes, report, sizeof(*report)) ||
        ranges_overlap(rx, sizeof(*rx), report, sizeof(*report)) ||
        ranges_overlap(rx->policy, sizeof(*rx->policy), report, sizeof(*report))) {
        return BOBCAT_ERR_OVERLAP;
    }
    st = check_rx_data_ref_disjoint(*rx);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = validate_ble_params(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat_ble_params_t norm_p = *p;
    if (norm_p.list == 0u) {
        norm_p.list = 1u;
    }
    p = &norm_p;
    size_t req_ws = 0u;
    if (!compute_ble_ws_bytes(p->pdu_bits, &req_ws)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (workspace.bytes < req_ws) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const size_t T2 = static_cast<size_t>(p->pdu_bits) + 27u;
    const size_t total_chips = 296u + static_cast<size_t>(p->spreading) * T2;
    const size_t pdu_bytes = p->pdu_bits >> 3u;
    if (rx->data.count != total_chips) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (pdu.bytes < pdu_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    clear_workspace_diag(workspace);

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    int16_t *chip_q8 = arena.alloc_array<int16_t>(total_chips);
    int32_t *coded_llrs = arena.alloc_array<int32_t>(2u * T2 + 80u);
    uint8_t *pred_b2 = arena.alloc_array<uint8_t>(8u * T2);
    int32_t *delta_b2 = arena.alloc_array<int32_t>(8u * T2);
    int32_t *end_m = arena.alloc_array<int32_t>(8u);
    ListEntry *popped = arena.alloc_array<ListEntry>(32u);
    BleCand *cands = arena.alloc_array<BleCand>(32u);
    uint8_t *zero_chips_msb = arena.alloc_array<uint8_t>(2200u);
    int32_t *step_dis_q8 = arena.alloc_array<int32_t>(4u * T2);
    int64_t *beta_buf = arena.alloc_array<int64_t>(8u * (T2 + 1u));
    BleAcyclicGroup *ag0 = arena.alloc_array<BleAcyclicGroup>(32u);
    BleAcyclicGroup *ag1 = arena.alloc_array<BleAcyclicGroup>(32u);
    uint8_t *chron_tmp = arena.alloc_array<uint8_t>(320u);
    uint8_t *cand_pdu = arena.alloc_array<uint8_t>(264u);
    bobcat_candidate_t *verify_list = arena.alloc_array<bobcat_candidate_t>(32u);
    uint8_t *verify_ws = arena.alloc_array<uint8_t>(8192u);
    if (verify_ws == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    uint32_t clamped = 0u;
    st = verify::ingest_llr_span_q8(*core_tbl, rx->data, rx->policy->llr_scale_q16, chip_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }
    int64_t ref_lo = 0;
    bool has_nz_ref = false;
    st = ingest_and_score_reference(*core_tbl, *rx, &clamped, &ref_lo, &has_nz_ref);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bool sync_ok = (rx->reference.count > 0u && has_nz_ref && ref_lo >= 0);

    const WirelessKernelTable *wk = resolve_wireless_kernels(ctx->active_isa);

    // 1. Unrestricted FEC Block 1 (296 chips -> 74 coded metrics -> 37 trellis steps, zero-tail)
    int32_t b1_cllrs[74];
    wk->ble_demap_p4_q8(chip_q8, 74u, b1_cllrs);
    wk->ble_k4_forward_acs_8(b1_cllrs, 34u, 37u, end_m, pred_b2, delta_b2);
    uint32_t b1_st = 0u;
    uint8_t b1_bits[37];
    for (uint32_t rev = 0u; rev < 37u; ++rev) {
        const uint32_t t = 36u - rev;
        b1_bits[t] = static_cast<uint8_t>(b1_st & 1u);
        b1_st = pred_b2[t * 8u + b1_st];
    }
    uint32_t rec_aa = 0u;
    for (uint32_t i = 0u; i < 32u; ++i) {
        rec_aa |= (static_cast<uint32_t>(b1_bits[i]) << i);
    }
    const uint32_t exp_ci0 = (p->spreading == 2u) ? 1u : 0u;
    const bool block1_ok =
        (b1_st == 0u) && (end_m[0] < kK4InfMetric) &&
        (rec_aa == p->access_address) &&
        (b1_bits[32] == exp_ci0) && (b1_bits[33] == 0u);

    // 2. FEC Block 2 forward ACS (T2 = pdu_bits + 27 steps, zero-tail)
    const int16_t *b2_chips = chip_q8 + 296u;
    if (p->spreading == 2u) {
        for (size_t i = 0u; i < 2u * T2; ++i) {
            coded_llrs[i] = static_cast<int32_t>(b2_chips[i]);
        }
    } else {
        wk->ble_demap_p4_q8(b2_chips, 2u * T2, coded_llrs);
    }
    wk->ble_k4_forward_acs_8(
        coded_llrs, p->pdu_bits + 24u, static_cast<uint32_t>(T2), end_m, pred_b2, delta_b2);
    if (end_m[0] >= kK4InfMetric) {
        return fail_wl_soft_diag(
            workspace, BOBCAT_ERR_UNCORRECTABLE, nullptr, INT64_MAX, INT64_MAX, 2u, 0u);
    }

    const uint32_t *ceil_tbl = verify::logadd_ceil_table();
    const size_t chip_bytes = packed_bit_bytes(total_chips);
    // All-y=0 coded template: Block 1 (37 bytes = 296 chips) is P=4 00110011 (0x33);
    // Block 2 is 0x33 for S=8 (P=4) or 0x00 for S=2. SIMD score_template_q8 computes
    // both the exact log-channel normalizer and the exact all-y=0 chip disagreement z_dis!
    if (zero_chips_msb == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    memset(zero_chips_msb, 0x33, 37u);
    memset(zero_chips_msb + 37u, (p->spreading == 8u) ? 0x33 : 0x00, chip_bytes - 37u);
    int64_t z_lo = 0, z_hi = 0, z_dis = 0;
    verify::score_template_q8(*core_tbl, chip_q8, zero_chips_msb, total_chips, 0u, &z_lo, &z_hi, &z_dis);
    const int64_t common_lo_q16 = z_lo + z_dis * int64_t{256};
    const int64_t common_hi_q16 = z_hi + z_dis * int64_t{256};
    const int64_t prior_q16 = static_cast<int64_t>(p->pdu_bits) * int64_t{65536};

    int64_t b1_cfg_dis = z_dis, b1_use_dis = z_dis;
    {
        uint32_t st_cfg = 0u, st_rec = 0u;
        for (uint32_t step = 0u; step < 37u; ++step) {
            const uint32_t b_cfg = (step < 32u)
                ? ((p->access_address >> step) & 1u)
                : ((step == 32u && p->spreading == 2u) ? 1u : 0u);
            const uint32_t v_cfg = ((st_cfg << 1u) | b_cfg) & 0x0Fu;
            const uint32_t br_cfg = kWlTbl.k4_br[v_cfg];
            st_cfg = kWlTbl.k4_ns[v_cfg];

            const int32_t c0 = b1_cllrs[step * 2u];
            const int32_t c1 = b1_cllrs[step * 2u + 1u];
            if ((br_cfg & 2u) != 0u) b1_cfg_dis += c0;
            if ((br_cfg & 1u) != 0u) b1_cfg_dis += c1;
            if (!block1_ok) {
                const uint32_t v_rec = ((st_rec << 1u) | b1_bits[step]) & 0x0Fu;
                const uint32_t br_rec = kWlTbl.k4_br[v_rec];
                st_rec = kWlTbl.k4_ns[v_rec];
                if ((br_rec & 2u) != 0u) b1_use_dis += c0;
                if ((br_rec & 1u) != 0u) b1_use_dis += c1;
            }
        }
        if (block1_ok) {
            b1_use_dis = b1_cfg_dis;
        }
    }

    // Relative branch disagreement (d_y1 - d_y0 == coded_llr identically for both S=2 and S=8!)
    for (size_t t = 0u; t < T2; ++t) {
        const int32_t ca = coded_llrs[2u * t];
        const int32_t cb = coded_llrs[2u * t + 1u];
        const size_t base = 4u * t;
        step_dis_q8[base + 0u] = 0;
        step_dis_q8[base + 1u] = cb;
        step_dis_q8[base + 2u] = ca;
        step_dis_q8[base + 3u] = ca + cb;
    }

    struct LazyNode {
        int64_t cost;
        uint32_t split_t;
        uint16_t alt_pred;
        uint16_t parent_ord;
    };
    auto lazy_better = [](const LazyNode &a, const LazyNode &b) noexcept -> bool {
        if (a.cost != b.cost) return a.cost < b.cost;
        if (a.split_t != b.split_t) return a.split_t > b.split_t;
        if (a.alt_pred != b.alt_pred) return a.alt_pred < b.alt_pred;
        return a.parent_ord < b.parent_ord;
    };

    LazyNode f_nodes[33];
    uint32_t f_cnt = 1u;
    f_nodes[0] = { end_m[0], static_cast<uint32_t>(T2), 0u, 0u };

    static constexpr uint32_t kStages[4] = { 1u, 8u, 16u, 32u };
    uint32_t num_popped = 0u;
    uint32_t num_cands = 0u;
    bool have_crc_syntax_pass = false;
    const size_t chron_bytes = pdu_bytes + 3u;

    for (uint32_t si = 0u; si < 4u; ++si) {
        const uint32_t stage_cap = (kStages[si] < p->list) ? kStages[si] : p->list;
        while (num_popped < stage_cap && f_cnt > 0u) {
            const LazyNode fn = f_nodes[0];
            for (uint32_t k = 1u; k < f_cnt; ++k) {
                f_nodes[k - 1u] = f_nodes[k];
            }
            --f_cnt;

            const uint32_t cur_ord = num_popped++;
            ListEntry &cur = popped[cur_ord];
            cur.cost = fn.cost;
            cur.split_t = fn.split_t;
            cur.alt_pred = fn.alt_pred;
            cur.parent_ord = fn.parent_ord;
            if (cur_ord == 0u) {
                cur.traj[T2] = 0u;
                for (size_t rev = 0u; rev < T2; ++rev) {
                    const size_t t = T2 - 1u - rev;
                    cur.traj[t] = pred_b2[t * 8u + cur.traj[t + 1u]];
                }
            } else {
                memcpy(cur.traj + fn.split_t + 1u, popped[fn.parent_ord].traj + fn.split_t + 1u, T2 - fn.split_t);
                cur.traj[fn.split_t] = static_cast<uint8_t>(fn.alt_pred);
                for (uint32_t tau = fn.split_t; tau > 0u; ) {
                    --tau;
                    cur.traj[tau] = pred_b2[static_cast<size_t>(tau) * 8u + cur.traj[tau + 1u]];
                }
            }

            const uint32_t max_keep = p->list - num_popped;
            if (max_keep > 0u) {
                if (f_cnt > max_keep) {
                    f_cnt = max_keep;
                }
                for (uint32_t t = cur.split_t; t > 0u; ) {
                    --t;
                    const uint32_t ns = cur.traj[t + 1u];
                    const int32_t del = delta_b2[static_cast<size_t>(t) * 8u + ns];
                    if (del == INT32_MAX) {
                        continue;
                    }
                    const int64_t child_cost = cur.cost + static_cast<int64_t>(del);
                    const uint16_t alt = static_cast<uint16_t>(static_cast<uint32_t>(pred_b2[static_cast<size_t>(t) * 8u + ns]) ^ 4u);
                    const LazyNode cand_fn = { child_cost, t, alt, static_cast<uint16_t>(cur_ord) };
                    if (f_cnt >= max_keep && !lazy_better(cand_fn, f_nodes[max_keep - 1u])) {
                        continue;
                    }
                    uint32_t ins = (f_cnt < max_keep) ? f_cnt++ : (max_keep - 1u);
                    while (ins > 0u && lazy_better(cand_fn, f_nodes[ins - 1u])) {
                        f_nodes[ins] = f_nodes[ins - 1u];
                        --ins;
                    }
                    f_nodes[ins] = cand_fn;
                }
            }

            const uint8_t *tr1 = cur.traj + 1u;
            const uint8_t *wmask = kWlTbl.ble_whiten[p->channel];
            for (size_t bi = 0u; bi < chron_bytes; ++bi) {
                const uint8_t *tp = tr1 + (bi << 3u);
                const uint8_t packed = static_cast<uint8_t>(
                    ((tp[0] & 1u) << 7u) | ((tp[1] & 1u) << 6u) |
                    ((tp[2] & 1u) << 5u) | ((tp[3] & 1u) << 4u) |
                    ((tp[4] & 1u) << 3u) | ((tp[5] & 1u) << 2u) |
                    ((tp[6] & 1u) << 1u) |  (tp[7] & 1u));
                chron_tmp[bi] = static_cast<uint8_t>(packed ^ wmask[bi]);
            }
            const uint32_t exp_crc = ble_crc24_msb(chron_tmp, p->pdu_bits, p->crc_init);
            const uint32_t got_crc =
                (static_cast<uint32_t>(chron_tmp[pdu_bytes]) << 16u) |
                (static_cast<uint32_t>(chron_tmp[pdu_bytes + 1u]) << 8u) |
                static_cast<uint32_t>(chron_tmp[pdu_bytes + 2u]);
            const bool crc_ok = (exp_crc == got_crc);

            wk->reverse_bytes_lsb_msb(chron_tmp, cand_pdu, pdu_bytes);
            const bool len_syntax_ok = ble_pdu_syntax_valid(*p, cand_pdu, pdu_bytes);

            bool dup = false;
            for (uint32_t k = 0u; k < num_cands; ++k) {
                if (memcmp(popped[cands[k].list_slot].traj, cur.traj, T2 + 1u) == 0) {
                    dup = true;
                    break;
                }
            }
            if (dup) {
                continue;
            }

            BleCand &bc = cands[num_cands];
            memcpy(bc.pdu, cand_pdu, pdu_bytes);
            bc.list_slot = cur_ord;

            int64_t b2_dis = 0;
            for (size_t t = 0u; t < T2; ++t) {
                const uint32_t v = ((static_cast<uint32_t>(cur.traj[t]) << 1u) | (cur.traj[t + 1u] & 1u)) & 0x0Fu;
                b2_dis += step_dis_q8[4u * t + kWlTbl.k4_br[v]];
            }
            const int64_t tot_dis = ((crc_ok && block1_ok) ? b1_cfg_dis : b1_use_dis) + b2_dis;
            bc.disagree_q8 = tot_dis;
            bc.log_mass_lo = common_lo_q16 - tot_dis * int64_t{256} - prior_q16;
            bc.log_mass_hi = common_hi_q16 - tot_dis * int64_t{256} - prior_q16;
            bc.changed_chips = 0u;

            const uint32_t chk = BOBCAT_CHECK_CRC | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SYNC |
                                 BOBCAT_CHECK_REENCODE;
            uint32_t fld = 0u;
            if (!crc_ok) fld |= BOBCAT_CHECK_CRC;
            if (!block1_ok || !len_syntax_ok) fld |= BOBCAT_CHECK_SYNTAX;
            if (!sync_ok) fld |= BOBCAT_CHECK_SYNC;
            bc.checked = chk;
            bc.failed = fld;
            if (crc_ok && block1_ok && len_syntax_ok) {
                have_crc_syntax_pass = true;
            }
            ++num_cands;
        }
        if (stage_cap >= p->list) {
            break;
        }
        if (have_crc_syntax_pass) {
            int64_t best_valid_trellis_cost = INT64_MAX;
            for (uint32_t k = 0u; k < num_cands; ++k) {
                if (cands[k].failed == 0u) {
                    const int64_t tc = popped[cands[k].list_slot].cost;
                    if (tc < best_valid_trellis_cost) best_valid_trellis_cost = tc;
                }
            }
            const int64_t need_gap_q8 = static_cast<int64_t>(rx->policy->odds_bits + 6u) * int64_t{256};
            if (f_cnt == 0u ||
                (best_valid_trellis_cost < INT64_MAX &&
                 (f_nodes[0].cost - best_valid_trellis_cost) >= need_gap_q8)) {
                break;
            }
        }
    }

    if (num_cands == 0u) {
        return fail_wl_soft_diag(
            workspace, BOBCAT_ERR_UNCORRECTABLE, nullptr, INT64_MAX, INT64_MAX, 2u, num_popped);
    }

    auto cand_chips_le = [&](uint32_t ia, uint32_t ib) noexcept -> bool {
        const uint8_t *ta = popped[cands[ia].list_slot].traj;
        const uint8_t *tb = popped[cands[ib].list_slot].traj;
        for (size_t t = 0u; t < T2; ++t) {
            if (ta[t + 1u] != tb[t + 1u]) {
                const uint32_t va = ((static_cast<uint32_t>(ta[t]) << 1u) | (ta[t + 1u] & 1u)) & 0x0Fu;
                const uint32_t vb = ((static_cast<uint32_t>(tb[t]) << 1u) | (tb[t + 1u] & 1u)) & 0x0Fu;
                return kWlTbl.k4_br[va] <= kWlTbl.k4_br[vb];
            }
        }
        return true;
    };

    uint32_t cand_ord[32];
    for (uint32_t i = 0u; i < num_cands; ++i) cand_ord[i] = i;
    for (uint32_t i = 1u; i < num_cands; ++i) {
        const uint32_t key = cand_ord[i];
        uint32_t pos = i;
        while (pos > 0u) {
            const uint32_t prev = cand_ord[pos - 1u];
            if (cands[prev].disagree_q8 < cands[key].disagree_q8 ||
                (cands[prev].disagree_q8 == cands[key].disagree_q8 && cand_chips_le(prev, key))) {
                break;
            }
            cand_ord[pos] = prev;
            --pos;
        }
        cand_ord[pos] = key;
    }

    for (uint32_t i = 0u; i < num_cands; ++i) {
        const BleCand &sc = cands[cand_ord[i]];
        bobcat_candidate_t &vc = verify_list[i];
        vc.log_mass_lo = sc.log_mass_lo;
        vc.log_mass_hi = sc.log_mass_hi;
        vc.index = i;
        vc.checked = sc.checked;
        vc.failed = sc.failed;
        vc.residual_rank = 24u;
    }

    int64_t omitted_hi = BOBCAT_LOG_ZERO;
    if (rx->policy->tail_mode == BOBCAT_TAIL_ANALYTIC) {
        const size_t data_end = static_cast<size_t>(p->pdu_bits) + 24u;
        const int64_t root_const_q16 = common_hi_q16 - b1_cfg_dis * int64_t{256} - prior_q16;
        for (uint32_t s = 0u; s < 8u; ++s) {
            beta_buf[T2 * 8u + s] = (s == 0u) ? root_const_q16 : BOBCAT_LOG_ZERO;
        }
        // 3 zero-tail steps (T2 - 1 down to data_end): only b=0 allowed; after these 3 steps all 8 states are finite!
        for (size_t t = T2; t > data_end; ) {
            --t;
            const int32_t *sd = step_dis_q8 + 4u * t;
            const int64_t *nb_row = beta_buf + (t + 1u) * 8u;
            int64_t *cb_row = beta_buf + t * 8u;
            for (uint32_t s = 0u; s < 8u; ++s) {
                const uint32_t v0 = (s << 1u) & 0x0Fu;
                const int64_t nb0 = nb_row[kWlTbl.k4_ns[v0]];
                cb_row[s] = (nb0 != BOBCAT_LOG_ZERO)
                    ? (nb0 - static_cast<int64_t>(sd[kWlTbl.k4_br[v0]]) * int64_t{256})
                    : BOBCAT_LOG_ZERO;
            }
        }
        // Unrolled 8-state K=4 (0x0f, 0x0d) butterfly for t = data_end - 1 down to 0 (all 8 nb[0..7] finite!)
        for (size_t t = data_end; t > 0u; ) {
            --t;
            const int32_t *sd = step_dis_q8 + 4u * t;
            const int64_t d1 = -static_cast<int64_t>(sd[1]) * int64_t{256};
            const int64_t d2 = -static_cast<int64_t>(sd[2]) * int64_t{256};
            const int64_t d3 = -static_cast<int64_t>(sd[3]) * int64_t{256};
            const int64_t *nb = beta_buf + (t + 1u) * 8u;
            int64_t *cb = beta_buf + t * 8u;
            const int64_t n0 = nb[0], n1 = nb[1], n2 = nb[2], n3 = nb[3];
            const int64_t n4 = nb[4], n5 = nb[5], n6 = nb[6], n7 = nb[7];
            cb[0] = logadd_hi_finite(ceil_tbl, n0, n1 + d3);
            cb[4] = logadd_hi_finite(ceil_tbl, n0 + d3, n1);
            cb[1] = logadd_hi_finite(ceil_tbl, n2 + d2, n3 + d1);
            cb[5] = logadd_hi_finite(ceil_tbl, n2 + d1, n3 + d2);
            cb[2] = logadd_hi_finite(ceil_tbl, n4 + d3, n5);
            cb[6] = logadd_hi_finite(ceil_tbl, n4, n5 + d3);
            cb[3] = logadd_hi_finite(ceil_tbl, n6 + d1, n7 + d2);
            cb[7] = logadd_hi_finite(ceil_tbl, n6 + d2, n7 + d1);
        }

        if (num_cands == 1u) {
            // Fast single-path omitted-mass accumulation for L=1 (0 group copies, 1 sibling per step t < data_end)
            const uint8_t *tr = popped[cands[cand_ord[0]].list_slot].traj;
            int64_t alpha_q16 = 0;
            for (size_t t = 0u; t < data_end; ++t) {
                const uint32_t s = tr[t];
                const uint32_t cb = tr[t + 1u] & 1u;
                const uint32_t v_alt = ((s << 1u) | (cb ^ 1u)) & 0x0Fu;
                const uint32_t v_cnd = ((s << 1u) | cb) & 0x0Fu;
                const int32_t *sd = step_dis_q8 + 4u * t;
                const int64_t alt_alpha = alpha_q16 - static_cast<int64_t>(sd[kWlTbl.k4_br[v_alt]]) * int64_t{256};
                omitted_hi = logadd_hi_fast(ceil_tbl, omitted_hi, alt_alpha + beta_buf[(t + 1u) * 8u + kWlTbl.k4_ns[v_alt]]);
                alpha_q16 -= static_cast<int64_t>(sd[kWlTbl.k4_br[v_cnd]]) * int64_t{256};
            }
        } else {
            const uint8_t *cand_trajs[32];
            for (uint32_t c = 0u; c < num_cands; ++c) {
                cand_trajs[c] = popped[cands[cand_ord[c]].list_slot].traj;
            }
            ag0[0].mask = (uint64_t{1} << num_cands) - 1ULL;
            ag0[0].alpha_q16 = 0;
            ag0[0].state = 0u;
            uint32_t ng = 1u;
            for (size_t t = 0u; t < data_end; ++t) {
                const int32_t *sd = step_dis_q8 + 4u * t;
                const int64_t *nb_row = beta_buf + (t + 1u) * 8u;
                uint64_t b1_mask = 0ULL;
                for (uint32_t c = 0u; c < num_cands; ++c) {
                    if ((cand_trajs[c][t + 1u] & 1u) != 0u) {
                        b1_mask |= (uint64_t{1} << c);
                    }
                }
                uint32_t nxt_ng = 0u;
                for (uint32_t g = 0u; g < ng; ++g) {
                    const uint32_t s = ag0[g].state;
                    const uint64_t gm = ag0[g].mask;
                    for (uint32_t b = 0u; b < 2u; ++b) {
                        const uint32_t v = ((s << 1u) | b) & 0x0Fu;
                        const uint32_t ns = kWlTbl.k4_ns[v];
                        const uint64_t cm = (b != 0u) ? (gm & b1_mask) : (gm & ~b1_mask);
                        const int64_t new_alpha = ag0[g].alpha_q16 - static_cast<int64_t>(sd[kWlTbl.k4_br[v]]) * int64_t{256};
                        if (cm == 0ULL) {
                            omitted_hi = logadd_hi_fast(ceil_tbl, omitted_hi, new_alpha + nb_row[ns]);
                        } else {
                            ag1[nxt_ng++] = { cm, new_alpha, ns };
                        }
                    }
                }
                for (uint32_t g = 0u; g < nxt_ng; ++g) {
                    ag0[g] = ag1[g];
                }
                ng = nxt_ng;
            }
        }
    }

    const bool tied = (num_cands >= 2u && cands[cand_ord[0]].disagree_q8 == cands[cand_ord[1]].disagree_q8);
    bobcat_verify_policy_t pol_eff = *rx->policy;
    pol_eff.required_checks |= (BOBCAT_CHECK_CRC | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SYNC | BOBCAT_CHECK_REENCODE);

    bobcat_evidence_t ev{};
    ev.flags = (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
               (tied ? static_cast<uint32_t>(BOBCAT_V_TIE) : 0u);
    ev.omitted_hi = omitted_hi;
    ev.reference_lo = ref_lo;

    bobcat_verify_result_t vr{};
    st = verify::evaluate_candidates(
        *core_tbl, pol_eff, ev, verify_list, num_cands, { verify_ws, 8192u }, &vr,
        verify::with_rx_widths(
            verify::make_ble_cell_tag(
                p->spreading, p->pdu_bits, p->list, p->channel, p->access_address, p->crc_init),
            *rx),
        static_cast<uint32_t>(rx->reference.count));
    if (st != BOBCAT_OK) {
        return st;
    }
    if (vr.accepted != 1u || vr.winner >= num_cands) {
        const int64_t d_best = cands[cand_ord[0]].disagree_q8;
        const int64_t d_sec  = (num_cands >= 2u) ? cands[cand_ord[1]].disagree_q8 : INT64_MAX;
        return fail_wl_soft_diag(
            workspace, BOBCAT_ERR_REJECTED_UNVERIFIED, &vr, d_best, d_sec, 2u, num_popped);
    }

    const BleCand &win = cands[cand_ord[vr.winner]];
    bobcat_soft_result_t staged_rep{};
    staged_rep.verify = vr;
    staged_rep.best_metric = win.disagree_q8;
    staged_rep.second_metric = (num_cands >= 2u)
        ? cands[cand_ord[(vr.winner == 0u) ? 1u : 0u]].disagree_q8
        : INT64_MAX;
    staged_rep.kind = (p->list == 1u)
        ? static_cast<uint32_t>(BOBCAT_SOFT_ML_CONFIRMED)
        : static_cast<uint32_t>(BOBCAT_SOFT_LIST_CONFIRMED);
    uint32_t win_chg = 0u;
    {
        auto p4_mis = [](const int16_t *q, uint32_t y) noexcept -> uint32_t {
            // Mismatches of hard decisions (q[k] < 0) against 0011 (y=0) or 1100 (y=1 -> 4 - m0)!
            const uint32_t m0 = static_cast<uint32_t>(q[0] < 0) + static_cast<uint32_t>(q[1] < 0) +
                                static_cast<uint32_t>(q[2] >= 0) + static_cast<uint32_t>(q[3] >= 0);
            return (y != 0u) ? (4u - m0) : m0;
        };
        uint32_t st1 = 0u;
        for (uint32_t step = 0u; step < 37u; ++step) {
            const uint32_t b = (step < 32u)
                ? ((p->access_address >> step) & 1u)
                : ((step == 32u && p->spreading == 2u) ? 1u : 0u);
            const uint32_t v = ((st1 << 1u) | b) & 0x0Fu;
            const uint32_t br = kWlTbl.k4_br[v];
            st1 = kWlTbl.k4_ns[v];
            win_chg += p4_mis(chip_q8 + step * 8u, (br >> 1u) & 1u) +
                       p4_mis(chip_q8 + step * 8u + 4u, br & 1u);
        }
        const uint8_t *wtr = popped[win.list_slot].traj;
        if (p->spreading == 2u) {
            for (size_t t = 0u; t < T2; ++t) {
                const uint32_t v = ((static_cast<uint32_t>(wtr[t]) << 1u) | (wtr[t + 1u] & 1u)) & 0x0Fu;
                const uint32_t br = kWlTbl.k4_br[v];
                win_chg += static_cast<uint32_t>(static_cast<uint32_t>(b2_chips[2u * t] < 0) != ((br >> 1u) & 1u)) +
                           static_cast<uint32_t>(static_cast<uint32_t>(b2_chips[2u * t + 1u] < 0) != (br & 1u));
            }
        } else {
            for (size_t t = 0u; t < T2; ++t) {
                const uint32_t v = ((static_cast<uint32_t>(wtr[t]) << 1u) | (wtr[t + 1u] & 1u)) & 0x0Fu;
                const uint32_t br = kWlTbl.k4_br[v];
                win_chg += p4_mis(b2_chips + 8u * t, (br >> 1u) & 1u) +
                           p4_mis(b2_chips + 8u * t + 4u, br & 1u);
            }
        }
    }
    staged_rep.corrected = win_chg;
    staged_rep.iterations = 2u;
    staged_rep.trials = num_popped;

    const uint32_t ptag = kBleProfileTag ^ p->spreading;
    VerifiedTicket ticket{};
    if (!VerifiedTicket::issue(&ticket, win.pdu, pdu_bytes, ptag, 1u, vr)) {
        return fail_wl_soft_diag(
            workspace, BOBCAT_ERR_REJECTED_UNVERIFIED, &vr,
            staged_rep.best_metric, staged_rep.second_metric, 2u, num_popped);
    }
    st = ticket.commit_soft(pdu, win.pdu, pdu_bytes, ptag, 1u, staged_rep, report);
    if (st == BOBCAT_OK) {
        clear_workspace_diag(workspace);
    }
    return st;
}

// ============================================================================
// RFID Gen2 Entries (Exports 54–56)
// ============================================================================

bobcat_status_t rfid_workspace_bytes_entry(const bobcat_rfid_params_t *p, size_t *bytes) noexcept {
    if (bytes == nullptr || !is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_status_t st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[2] = { { p, sizeof(*p), false }, { bytes, sizeof(*bytes), true } };
    st = check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    size_t ws_sz = 0u;
    st = validate_rfid_params(p, &ws_sz);
    if (st != BOBCAT_OK) {
        return st;
    }
    *bytes = ws_sz;
    return BOBCAT_OK;
}

struct RfidListEntry {
    int64_t cost;
    uint32_t split_t;
    uint32_t alt_pred;
    uint32_t parent_ord;
    uint8_t traj[129];
};

[[maybe_unused]] static inline bool rfid_entry_better(const RfidListEntry &a, const RfidListEntry &b) noexcept {
    if (a.cost != b.cost) return a.cost < b.cost;
    if (a.split_t != b.split_t) return a.split_t > b.split_t;
    if (a.alt_pred != b.alt_pred) return a.alt_pred < b.alt_pred;
    return a.parent_ord < b.parent_ord;
}

struct RfidEpcCand {
    uint8_t bits128[16];
    uint8_t pc_epc14[14];
    uint8_t half_msb[32];
    uint32_t list_slot;
    int64_t disagree_q8;
    int64_t log_mass_lo;
    int64_t log_mass_hi;
    uint32_t changed_half;
    uint32_t checked;
    uint32_t failed;
};

struct RfidEpcWorkspace {
    alignas(64) int16_t half_q8[256];
    uint8_t pred[128][4];
    uint8_t alt_pred[128][4];
    int32_t delta[128][4];
    int64_t step_log_hi[128][4];
    int32_t step_dis[128][4];
    uint8_t step_chg[128][4];
    int64_t beta_buf[129][20];
    BleAcyclicGroup ag0[16];
    BleAcyclicGroup ag1[16];
    RfidListEntry frontier[20];
    RfidListEntry popped[16];
    RfidEpcCand cands[16];
    bobcat_candidate_t verify_list[16];
    alignas(64) uint8_t verify_ws[4096];
};

bobcat_status_t rfid_encode_entry(
    const bobcat_context_t *ctx, const bobcat_rfid_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t encoded) noexcept {
    bobcat_status_t st = validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.data == nullptr || workspace.data == nullptr || encoded.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { data.data, data.bytes, false },
        { workspace.data, workspace.bytes, true },
        { encoded.data, encoded.bytes, true },
    };
    st = check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    size_t req_ws = 0u;
    st = validate_rfid_params(p, &req_ws);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.bytes < req_ws) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }

    const uint8_t *in = static_cast<const uint8_t *>(data.data);
    if (p->profile == BOBCAT_RFID_QUERY) {
        if (data.bytes != 3u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (encoded.bytes < 3u) {
            return BOBCAT_ERR_BUFFER_TOO_SMALL;
        }
        if (has_dirty_low_pad(in, 17u) || ((in[0] >> 4u) != 0x08u)) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        uint8_t *staged = arena.alloc_array<uint8_t>(8u);
        if (staged == nullptr) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }
        memset(staged, 0, 8u);
        memcpy(staged, in, 3u);
        const uint32_t crc5 = rfid_crc5_msb(staged, 17u);
        for (uint32_t k = 0u; k < 5u; ++k) {
            bit_set_msb(staged, 17u + k, (crc5 >> (4u - k)) & 1u);
        }
        commit_bytes_exact(encoded, staged, 3u);
        return BOBCAT_OK;
    }

    if (data.bytes != 14u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (encoded.bytes < 32u) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    const uint16_t pc = static_cast<uint16_t>((static_cast<uint16_t>(in[0]) << 8u) | in[1]);
    if ((((pc >> 11u) & 0x1Fu) != 0x06u) || (((pc >> 9u) & 1u) != 0u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    uint8_t *pkt16 = arena.alloc_array<uint8_t>(16u);
    uint8_t *half32 = arena.alloc_array<uint8_t>(32u);
    if (pkt16 == nullptr || half32 == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    memcpy(pkt16, in, 14u);
    const uint16_t crc16 = static_cast<uint16_t>(~rfid_crc16_raw_msb(pkt16, 112u));
    pkt16[14] = static_cast<uint8_t>((crc16 >> 8u) & 0xFFu);
    pkt16[15] = static_cast<uint8_t>(crc16 & 0xFFu);
    rfid_encode_line_half_levels(
        p->line.line_code, p->line.last_level, p->line.last_bit, pkt16, half32);

    commit_bytes_exact(encoded, half32, 32u);
    return BOBCAT_OK;
}

bobcat_status_t rfid_decode_entry(
    const bobcat_context_t *ctx, const bobcat_rfid_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_rx_ptr(rx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.data == nullptr || report == nullptr || !is_aligned_ptr(report, alignof(bobcat_soft_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    size_t rx_data_bytes = 0u;
    size_t rx_ref_bytes = 0u;
    if (!checked_llr_span_bytes(rx->data, &rx_data_bytes) ||
        !checked_llr_span_bytes(rx->reference, &rx_ref_bytes) ||
        !span_address_valid(data.data, data.bytes) ||
        !span_address_valid(report, sizeof(*report))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    const SpanRef spans[9] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { rx, sizeof(*rx), false },
        { rx->policy, sizeof(*rx->policy), false },
        { rx->data.data, rx_data_bytes, false },
        { rx->reference.data, rx_ref_bytes, false },
        { workspace.data, workspace.bytes, true },
        { data.data, data.bytes, true },
        { report, sizeof(*report), true }
    };
    st = check_no_writable_overlaps(spans, 9u);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = check_rx_data_ref_disjoint(*rx);
    if (st != BOBCAT_OK) {
        return st;
    }

    size_t req_ws = 0u;
    st = validate_rfid_params(p, &req_ws);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat_rfid_params_t norm_p = *p;
    if (norm_p.profile == BOBCAT_RFID_EPC && norm_p.line.list == 0u) {
        norm_p.line.list = 1u;
    }
    p = &norm_p;
    if (workspace.bytes < req_ws) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    if (p->profile == BOBCAT_RFID_QUERY) {
        if (rx->data.count != 22u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (data.bytes < 3u) {
            return BOBCAT_ERR_BUFFER_TOO_SMALL;
        }
    } else {
        if (rx->data.count != 256u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (data.bytes < 14u) {
            return BOBCAT_ERR_BUFFER_TOO_SMALL;
        }
    }
    clear_workspace_diag(workspace);

    // ------------------------------------------------------------------------
    // Mode A: Reader Query (22 PIE-demodulated LLRs, detect-only CRC-5, 17 bits out)
    // ------------------------------------------------------------------------
    if (p->profile == BOBCAT_RFID_QUERY) {
        ArenaCursor arena{};
        if (!ArenaCursor::init(&arena, workspace)) {
            return BOBCAT_ERR_INTERNAL;
        }
        int16_t *llrs_q8 = arena.alloc_array<int16_t>(32u);
        uint8_t *verify_ws = arena.alloc_array<uint8_t>(1024u);
        if (verify_ws == nullptr) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }

        uint32_t clamped = 0u;
        st = verify::ingest_llr_span_q8(*core_tbl, rx->data, rx->policy->llr_scale_q16, llrs_q8, &clamped);
        if (st != BOBCAT_OK) {
            return st;
        }
        int64_t ref_lo = 0;
        bool has_nz_ref = false;
        st = ingest_and_score_reference(*core_tbl, *rx, &clamped, &ref_lo, &has_nz_ref);
        if (st != BOBCAT_OK) {
            return st;
        }
        const bool sync_ok = (rx->reference.count > 0u && has_nz_ref && ref_lo >= 0);

        uint8_t q22_msb[3] = {};
        uint8_t q17_msb[3] = {};
        for (uint32_t i = 0u; i < 22u; ++i) {
            if (llrs_q8[i] < 0) {
                bit_set_msb(q22_msb, i, 1u);
                if (i < 17u) {
                    bit_set_msb(q17_msb, i, 1u);
                }
            }
        }

        const bool cmd_ok = ((q22_msb[0] >> 4u) == 0x08u); // first 4 command bits == 1000
        const bool crc_ok = (rfid_crc5_msb(q22_msb, 22u) == 0u);

        int64_t lo = 0, hi = 0, dis_q8 = 0;
        verify::score_template_q8(*core_tbl, llrs_q8, q22_msb, 22u, 13u, &lo, &hi, &dis_q8);

        const uint32_t chk = BOBCAT_CHECK_CRC | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SYNC |
                             BOBCAT_CHECK_REENCODE;
        uint32_t fld = 0u;
        if (!crc_ok) fld |= (BOBCAT_CHECK_CRC | BOBCAT_CHECK_REENCODE);
        if (!cmd_ok) fld |= BOBCAT_CHECK_SYNTAX;
        if (!sync_ok) fld |= BOBCAT_CHECK_SYNC;

        bobcat_candidate_t cand{};
        cand.log_mass_lo = lo;
        cand.log_mass_hi = hi;
        cand.index = 0u;
        cand.checked = chk;
        cand.failed = fld;
        cand.residual_rank = 9u;

        // Exact outward-rounded 32-state CRC-5 trellis DP over all omitted legal 13-bit Query codewords
        int64_t omitted_hi = BOBCAT_LOG_ZERO;
        if (rx->policy->tail_mode == BOBCAT_TAIL_ANALYTIC) {
            const uint32_t *ceil_tbl = verify::logadd_ceil_table();
            const int64_t q_const_hi = hi + dis_q8 * int64_t{256};
            auto bit_neg_dis_q16 = [&](uint32_t idx, uint32_t b) noexcept -> int64_t {
                const int32_t lv = llrs_q8[idx];
                const int64_t d = (b == 0u) ? ((lv < 0) ? -lv : 0) : ((lv > 0) ? lv : 0);
                return -d * int64_t{256};
            };
            const int64_t fixed_cmd_hi = q_const_hi +
                bit_neg_dis_q16(0u, 1u) + bit_neg_dis_q16(1u, 0u) +
                bit_neg_dis_q16(2u, 0u) + bit_neg_dis_q16(3u, 0u);
            static constexpr uint32_t kQueryInitReg = 0x07u;

            int64_t dp0[32], dp1[32];
            for (uint32_t s = 0u; s < 32u; ++s) {
                dp0[s] = BOBCAT_LOG_ZERO;
            }
            uint32_t same_s = kQueryInitReg;
            int64_t same_val = BOBCAT_LOG_ZERO;
            if (cmd_ok) {
                same_val = fixed_cmd_hi;
            } else {
                dp0[kQueryInitReg] = fixed_cmd_hi;
            }

            int64_t *cur_dp = dp0;
            int64_t *nxt_dp = dp1;
            for (uint32_t i = 4u; i < 17u; ++i) {
                const int64_t bs0 = bit_neg_dis_q16(i, 0u);
                const int64_t bs1 = bit_neg_dis_q16(i, 1u);
                for (uint32_t u = 0u; u < 16u; ++u) {
                    const int64_t v0 = cur_dp[u];
                    const int64_t lane_word_1 = cur_dp[u | 16u];
                    nxt_dp[2u * u] = logadd_hi_fast(
                        ceil_tbl,
                        (v0 != BOBCAT_LOG_ZERO) ? (v0 + bs0) : BOBCAT_LOG_ZERO,
                        (lane_word_1 != BOBCAT_LOG_ZERO) ? (lane_word_1 + bs1) : BOBCAT_LOG_ZERO);
                    nxt_dp[(2u * u) ^ 0x09u] = logadd_hi_fast(
                        ceil_tbl,
                        (v0 != BOBCAT_LOG_ZERO) ? (v0 + bs1) : BOBCAT_LOG_ZERO,
                        (lane_word_1 != BOBCAT_LOG_ZERO) ? (lane_word_1 + bs0) : BOBCAT_LOG_ZERO);
                }
                if (same_val != BOBCAT_LOG_ZERO) {
                    const uint32_t qb = bit_get_msb(q22_msb, i);
                    const uint32_t ob = qb ^ 1u;
                    const uint32_t fb_o = ((same_s >> 4u) & 1u) ^ ob;
                    const uint32_t ns_o = ((same_s << 1u) & 0x1Fu) ^ (fb_o != 0u ? 0x09u : 0u);
                    nxt_dp[ns_o] = logadd_hi_fast(ceil_tbl, nxt_dp[ns_o], same_val + (ob != 0u ? bs1 : bs0));

                    const uint32_t fb_q = ((same_s >> 4u) & 1u) ^ qb;
                    same_s = ((same_s << 1u) & 0x1Fu) ^ (fb_q != 0u ? 0x09u : 0u);
                    same_val += (qb != 0u ? bs1 : bs0);
                }
                int64_t *tmp = cur_dp; cur_dp = nxt_dp; nxt_dp = tmp;
            }

            if (!crc_ok && same_val != BOBCAT_LOG_ZERO) {
                cur_dp[same_s] = logadd_hi_fast(ceil_tbl, cur_dp[same_s], same_val);
            }
            const int64_t c0_0 = bit_neg_dis_q16(17u, 0u), c0_1 = bit_neg_dis_q16(17u, 1u);
            const int64_t c1_0 = bit_neg_dis_q16(18u, 0u), c1_1 = bit_neg_dis_q16(18u, 1u);
            const int64_t c2_0 = bit_neg_dis_q16(19u, 0u), c2_1 = bit_neg_dis_q16(19u, 1u);
            const int64_t c3_0 = bit_neg_dis_q16(20u, 0u), c3_1 = bit_neg_dis_q16(20u, 1u);
            const int64_t c4_0 = bit_neg_dis_q16(21u, 0u), c4_1 = bit_neg_dis_q16(21u, 1u);
            for (uint32_t s = 0u; s < 32u; ++s) {
                if (cur_dp[s] == BOBCAT_LOG_ZERO) continue;
                const int64_t crc_s =
                    (((s >> 4u) & 1u) ? c0_1 : c0_0) +
                    (((s >> 3u) & 1u) ? c1_1 : c1_0) +
                    (((s >> 2u) & 1u) ? c2_1 : c2_0) +
                    (((s >> 1u) & 1u) ? c3_1 : c3_0) +
                    (( s        & 1u) ? c4_1 : c4_0);
                omitted_hi = logadd_hi_fast(ceil_tbl, omitted_hi, cur_dp[s] + crc_s);
            }
        }

        bobcat_verify_policy_t pol_eff = *rx->policy;
        pol_eff.required_checks |= (BOBCAT_CHECK_CRC | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SYNC | BOBCAT_CHECK_REENCODE);

        bobcat_evidence_t ev{};
        ev.flags = (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u);
        ev.omitted_hi = omitted_hi;
        ev.reference_lo = ref_lo;

        bobcat_verify_result_t vr{};
        st = verify::evaluate_candidates(
            *core_tbl, pol_eff, ev, &cand, 1u, { verify_ws, 1024u }, &vr,
            verify::with_rx_widths(
                verify::make_rfid_cell_tag(
                    p->profile, p->line.line_code, p->line.data_bits, p->line.m, p->line.list,
                    p->line.last_level, p->line.last_bit),
                *rx),
            static_cast<uint32_t>(rx->reference.count));
        if (st != BOBCAT_OK) {
            return st;
        }
        if (vr.accepted != 1u || vr.winner != 0u) {
            return fail_wl_soft_diag(
                workspace, BOBCAT_ERR_REJECTED_UNVERIFIED, &vr,
                (cand.failed == 0u) ? dis_q8 : INT64_MAX, INT64_MAX, 0u, 1u);
        }

        bobcat_soft_result_t staged_rep{};
        staged_rep.verify = vr;
        staged_rep.best_metric = dis_q8;
        staged_rep.second_metric = INT64_MAX;
        staged_rep.kind = BOBCAT_ORIGINAL_VALID;
        staged_rep.corrected = 0u;
        staged_rep.iterations = 0u;
        staged_rep.trials = 1u;

        VerifiedTicket ticket{};
        if (!VerifiedTicket::issue(&ticket, q17_msb, 3u, kRfidProfileTag ^ 2u, 1u, vr)) {
            return fail_wl_soft_diag(
                workspace, BOBCAT_ERR_REJECTED_UNVERIFIED, &vr, dis_q8, INT64_MAX, 0u, 1u);
        }
        st = ticket.commit_soft(data, q17_msb, 3u, kRfidProfileTag ^ 2u, 1u, staged_rep, report);
        if (st == BOBCAT_OK) {
            clear_workspace_diag(workspace);
        }
        return st;
    }

    // ------------------------------------------------------------------------
    // Mode B: 128-bit Tag EPC (256 half-symbol LLRs, FM0 / Miller MLSE list<=16, 14B out)
    // ------------------------------------------------------------------------
    if (rx->data.count != 256u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (data.bytes < 14u) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    RfidEpcWorkspace *ws = arena.alloc_array<RfidEpcWorkspace>(1u);
    if (ws == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    uint32_t clamped = 0u;
    st = verify::ingest_llr_span_q8(*core_tbl, rx->data, rx->policy->llr_scale_q16, ws->half_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }
    int64_t ref_lo = 0;
    bool has_nz_ref = false;
    st = ingest_and_score_reference(*core_tbl, *rx, &clamped, &ref_lo, &has_nz_ref);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bool sync_ok = (rx->reference.count > 0u && has_nz_ref && ref_lo >= 0);

    const uint32_t line_code = p->line.line_code;
    const uint32_t S = (line_code == BOBCAT_FM0) ? 2u : 4u;
    const uint32_t start_state = (line_code == BOBCAT_FM0)
        ? (p->line.last_level & 1u)
        : (((p->line.last_level & 1u) << 1u) | (p->line.last_bit & 1u));

    auto line_edge = [&](uint32_t s, uint32_t b, uint32_t *out_ns, uint32_t *out_br) noexcept {
        if (line_code == BOBCAT_FM0) {
            const uint32_t a = (s & 1u) ^ 1u;
            const uint32_t d = a ^ (1u - b);
            *out_ns = d;
            *out_br = (a << 1u) | d;
        } else {
            const uint32_t l = (s >> 1u) & 1u;
            const uint32_t pv = s & 1u;
            const uint32_t a = l ^ ((1u - pv) & (1u - b));
            const uint32_t d = a ^ b;
            *out_ns = (d << 1u) | b;
            *out_br = (a << 1u) | d;
        }
    };

    auto line_step_input_bit = [&](uint32_t ps, uint32_t ns) noexcept -> uint32_t {
        if (line_code == BOBCAT_FM0) {
            // d = (l ^ 1) ^ (1 - b) = l ^ b -> b = ps ^ ns
            return (ps ^ ns) & 1u;
        }
        return ns & 1u;
    };

    int32_t cur_m[4] = { kK4InfMetric, kK4InfMetric, kK4InfMetric, kK4InfMetric };
    cur_m[start_state] = 0;

    auto half_log_hi = [&](int16_t l, uint32_t bit) noexcept -> int64_t {
        int64_t dis = 0;
        if (bit == 0u && l < 0) dis = -static_cast<int64_t>(l);
        else if (bit != 0u && l > 0) dis = static_cast<int64_t>(l);
        return -dis * int64_t{256};
    };

    for (uint32_t t = 0u; t < 128u; ++t) {
        const int16_t l0 = ws->half_q8[2u * t];
        const int16_t l1 = ws->half_q8[2u * t + 1u];
        const int32_t d00 = (l0 < 0) ? -static_cast<int32_t>(l0) : 0;
        const int32_t d01 = (l0 > 0) ?  static_cast<int32_t>(l0) : 0;
        const int32_t d10 = (l1 < 0) ? -static_cast<int32_t>(l1) : 0;
        const int32_t d11 = (l1 > 0) ?  static_cast<int32_t>(l1) : 0;
        const int32_t bm[4] = { d00 + d10, d00 + d11, d01 + d10, d01 + d11 };

        ws->step_log_hi[t][0] = half_log_hi(l0, 0u) + half_log_hi(l1, 0u);
        ws->step_log_hi[t][1] = half_log_hi(l0, 0u) + half_log_hi(l1, 1u);
        ws->step_log_hi[t][2] = half_log_hi(l0, 1u) + half_log_hi(l1, 0u);
        ws->step_log_hi[t][3] = half_log_hi(l0, 1u) + half_log_hi(l1, 1u);
        ws->step_dis[t][0] = bm[0];
        ws->step_dis[t][1] = bm[1];
        ws->step_dis[t][2] = bm[2];
        ws->step_dis[t][3] = bm[3];
        const uint8_t h0 = (l0 < 0) ? 1u : 0u;
        const uint8_t h1 = (l1 < 0) ? 1u : 0u;
        ws->step_chg[t][0] = static_cast<uint8_t>((h0 != 0u) + (h1 != 0u));
        ws->step_chg[t][1] = static_cast<uint8_t>((h0 != 0u) + (h1 != 1u));
        ws->step_chg[t][2] = static_cast<uint8_t>((h0 != 1u) + (h1 != 0u));
        ws->step_chg[t][3] = static_cast<uint8_t>((h0 != 1u) + (h1 != 1u));

        int32_t best_ns[4] = { kK4InfMetric, kK4InfMetric, kK4InfMetric, kK4InfMetric };
        int32_t second_ns[4] = { kK4InfMetric, kK4InfMetric, kK4InfMetric, kK4InfMetric };
        uint8_t best_p[4] = { 0u, 0u, 0u, 0u };
        uint8_t second_p[4] = { 0u, 0u, 0u, 0u };

        for (uint32_t ps = 0u; ps < S; ++ps) {
            if (cur_m[ps] >= kK4InfMetric) continue;
            for (uint32_t b = 0u; b < 2u; ++b) {
                uint32_t ns = 0u, br = 0u;
                line_edge(ps, b, &ns, &br);
                const int32_t c = cur_m[ps] + bm[br];
                if (c < best_ns[ns]) {
                    second_ns[ns] = best_ns[ns];
                    second_p[ns] = best_p[ns];
                    best_ns[ns] = c;
                    best_p[ns] = static_cast<uint8_t>(ps);
                } else if (c < second_ns[ns]) {
                    second_ns[ns] = c;
                    second_p[ns] = static_cast<uint8_t>(ps);
                }
            }
        }

        int32_t min_m = kK4InfMetric;
        for (uint32_t ns = 0u; ns < S; ++ns) {
            if (best_ns[ns] < min_m) min_m = best_ns[ns];
            ws->pred[t][ns] = best_p[ns];
            ws->alt_pred[t][ns] = second_p[ns];
            ws->delta[t][ns] = (second_ns[ns] >= kK4InfMetric) ? INT32_MAX : (second_ns[ns] - best_ns[ns]);
        }
        for (uint32_t ns = 0u; ns < S; ++ns) {
            cur_m[ns] = (best_ns[ns] >= kK4InfMetric) ? kK4InfMetric : (best_ns[ns] - min_m);
        }
    }

    struct LazyRfidNode {
        int64_t cost;
        uint32_t split_t;
        uint16_t alt_pred;
        uint16_t parent_ord;
    };
    auto rfid_lazy_better = [](const LazyRfidNode &a, const LazyRfidNode &b) noexcept -> bool {
        if (a.cost != b.cost) return a.cost < b.cost;
        if (a.split_t != b.split_t) return a.split_t > b.split_t;
        if (a.alt_pred != b.alt_pred) return a.alt_pred < b.alt_pred;
        return a.parent_ord < b.parent_ord;
    };

    LazyRfidNode rf_nodes[20];
    uint32_t f_cnt = 0u;
    for (uint32_t end_s = 0u; end_s < S; ++end_s) {
        if (cur_m[end_s] >= kK4InfMetric) continue;
        const LazyRfidNode seed = { cur_m[end_s], 128u, static_cast<uint16_t>(end_s), static_cast<uint16_t>(end_s) };
        uint32_t ins = f_cnt++;
        while (ins > 0u && rfid_lazy_better(seed, rf_nodes[ins - 1u])) {
            rf_nodes[ins] = rf_nodes[ins - 1u];
            --ins;
        }
        rf_nodes[ins] = seed;
    }

    if (f_cnt == 0u) {
        return fail_wl_soft_diag(
            workspace, BOBCAT_ERR_UNCORRECTABLE, nullptr, INT64_MAX, INT64_MAX, 1u, 0u);
    }

    int64_t ez_lo = 0, ez_hi = 0, ez_dis = 0;
    verify::score_template_q8(*core_tbl, ws->half_q8, nullptr, 256u, 0u, &ez_lo, &ez_hi, &ez_dis);
    const int64_t epc_common_lo_q16 = ez_lo + ez_dis * int64_t{256};
    const int64_t epc_common_hi_q16 = ez_hi + ez_dis * int64_t{256};

    uint32_t num_popped = 0u;
    uint32_t num_cands = 0u;
    while (num_popped < p->line.list && f_cnt > 0u) {
        const LazyRfidNode fn = rf_nodes[0];
        for (uint32_t k = 1u; k < f_cnt; ++k) {
            rf_nodes[k - 1u] = rf_nodes[k];
        }
        --f_cnt;

        const uint32_t cur_ord = num_popped++;
        RfidListEntry &cur = ws->popped[cur_ord];
        cur.cost = fn.cost;
        cur.split_t = fn.split_t;
        cur.alt_pred = fn.alt_pred;
        cur.parent_ord = fn.parent_ord;
        if (fn.split_t == 128u) {
            cur.traj[128] = static_cast<uint8_t>(fn.alt_pred);
            for (uint32_t rev = 0u; rev < 128u; ++rev) {
                const uint32_t t = 127u - rev;
                cur.traj[t] = ws->pred[t][cur.traj[t + 1u]];
            }
        } else {
            memcpy(cur.traj + fn.split_t + 1u, ws->popped[fn.parent_ord].traj + fn.split_t + 1u, 128u - fn.split_t);
            cur.traj[fn.split_t] = static_cast<uint8_t>(fn.alt_pred);
            for (uint32_t tau = fn.split_t; tau > 0u; ) {
                --tau;
                cur.traj[tau] = ws->pred[tau][cur.traj[tau + 1u]];
            }
        }

        const uint32_t max_keep = p->line.list - num_popped;
        if (max_keep > 0u) {
            if (f_cnt > max_keep) f_cnt = max_keep;
            for (uint32_t t = cur.split_t; t > 0u; ) {
                --t;
                const uint32_t ns = cur.traj[t + 1u];
                const int32_t del = ws->delta[t][ns];
                if (del == INT32_MAX) continue;
                const int64_t child_cost = cur.cost + static_cast<int64_t>(del);
                const uint16_t alt = static_cast<uint16_t>(ws->alt_pred[t][ns]);
                const LazyRfidNode cand_fn = { child_cost, t, alt, static_cast<uint16_t>(cur_ord) };
                if (f_cnt >= max_keep && !rfid_lazy_better(cand_fn, rf_nodes[max_keep - 1u])) {
                    continue;
                }
                uint32_t ins = (f_cnt < max_keep) ? f_cnt++ : (max_keep - 1u);
                while (ins > 0u && rfid_lazy_better(cand_fn, rf_nodes[ins - 1u])) {
                    rf_nodes[ins] = rf_nodes[ins - 1u];
                    --ins;
                }
                rf_nodes[ins] = cand_fn;
            }
        }

        uint8_t bits128[16];
        for (uint32_t bi = 0u; bi < 16u; ++bi) {
            uint8_t acc_b = 0u;
            const uint32_t base_t = bi << 3u;
            for (uint32_t k = 0u; k < 8u; ++k) {
                const uint32_t t = base_t + k;
                acc_b = static_cast<uint8_t>((acc_b << 1u) | line_step_input_bit(cur.traj[t], cur.traj[t + 1u]));
            }
            bits128[bi] = acc_b;
        }

        bool dup = false;
        for (uint32_t k = 0u; k < num_cands; ++k) {
            if (memcmp(ws->cands[k].bits128, bits128, 16u) == 0) {
                dup = true;
                break;
            }
        }
        if (dup) continue;

        RfidEpcCand &rc = ws->cands[num_cands];
        memcpy(rc.bits128, bits128, 16u);
        memcpy(rc.pc_epc14, bits128, 14u);

        int64_t dis_acc = 0;
        uint32_t chg_acc = 0u;
        uint32_t enc_s = start_state;
        for (uint32_t hbi = 0u; hbi < 32u; ++hbi) {
            uint8_t hb_byte = 0u;
            const uint32_t base_t = hbi << 2u;
            for (uint32_t k = 0u; k < 4u; ++k) {
                const uint32_t t = base_t + k;
                const uint32_t b = (static_cast<uint32_t>(bits128[t >> 3u]) >> (7u - (t & 7u))) & 1u;
                uint32_t ns = 0u, br = 0u;
                line_edge(enc_s, b, &ns, &br);
                enc_s = ns;
                hb_byte = static_cast<uint8_t>((hb_byte << 2u) | br);
                dis_acc += ws->step_dis[t][br];
                chg_acc += ws->step_chg[t][br];
            }
            rc.half_msb[hbi] = hb_byte;
        }

        const uint16_t pc = static_cast<uint16_t>((static_cast<uint16_t>(bits128[0]) << 8u) | bits128[1]);
        const bool pc_ok = (((pc >> 11u) & 0x1Fu) == 0x06u) && (((pc >> 9u) & 1u) == 0u);
        const bool crc_ok = (rfid_crc16_raw_msb(bits128, 128u) == 0x1D0Fu);

        rc.list_slot = cur_ord;
        rc.disagree_q8 = dis_acc;
        rc.log_mass_lo = epc_common_lo_q16 - dis_acc * int64_t{256} - int64_t{106} * int64_t{65536};
        rc.log_mass_hi = epc_common_hi_q16 - dis_acc * int64_t{256} - int64_t{106} * int64_t{65536};
        rc.changed_half = chg_acc;

        const uint32_t chk = BOBCAT_CHECK_CRC | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SYNC |
                             BOBCAT_CHECK_REENCODE;
        uint32_t fld = 0u;
        if (!crc_ok) fld |= BOBCAT_CHECK_CRC;
        if (!pc_ok) fld |= BOBCAT_CHECK_SYNTAX;
        if (!sync_ok) fld |= BOBCAT_CHECK_SYNC;
        rc.checked = chk;
        rc.failed = fld;
        ++num_cands;
    }

    if (num_cands == 0u) {
        return fail_wl_soft_diag(
            workspace, BOBCAT_ERR_UNCORRECTABLE, nullptr, INT64_MAX, INT64_MAX, 1u, num_popped);
    }

    for (uint32_t i = 1u; i < num_cands; ++i) {
        RfidEpcCand key = ws->cands[i];
        uint32_t pos = i;
        while (pos > 0u) {
            if (ws->cands[pos - 1u].disagree_q8 < key.disagree_q8 ||
                (ws->cands[pos - 1u].disagree_q8 == key.disagree_q8 &&
                 memcmp(ws->cands[pos - 1u].half_msb, key.half_msb, 32u) <= 0)) {
                break;
            }
            ws->cands[pos] = ws->cands[pos - 1u];
            --pos;
        }
        ws->cands[pos] = key;
    }

    for (uint32_t i = 0u; i < num_cands; ++i) {
        bobcat_candidate_t &vc = ws->verify_list[i];
        vc.log_mass_lo = ws->cands[i].log_mass_lo;
        vc.log_mass_hi = ws->cands[i].log_mass_hi;
        vc.index = i;
        vc.checked = ws->cands[i].checked;
        vc.failed = ws->cands[i].failed;
        vc.residual_rank = 22u;
    }

    int64_t omitted_hi = BOBCAT_LOG_ZERO;
    if (rx->policy->tail_mode == BOBCAT_TAIL_ANALYTIC) {
        // Sound 5*S-state product trellis enforcing:
        //  1) Fixed PC syntax bits (bits 0..4 == 00110, bit 6 == 0), and
        //  2) Complemented CRC-16-CCITT (0x1021, period 32767 > 128) minimum bit-Hamming distance d_min = 4
        // around a bona fide valid reference EPC codeword c_ref (w_H(c ^ c_ref) in {0} U [4, 128]).
        // This eliminates unphysical 1-bit Miller half-symbol detours (w_H in {1,2,3}) while remaining
        // strictly outward-rounded over all 2^106 valid EPC codewords outside ws->cands.
        uint8_t c_ref[16] = {};
        bool have_ref = false;
        for (uint32_t c = 0u; c < num_cands; ++c) {
            if ((ws->cands[c].failed & (BOBCAT_CHECK_CRC | BOBCAT_CHECK_SYNTAX)) == 0u) {
                memcpy(c_ref, ws->cands[c].bits128, 16u);
                have_ref = true;
                break;
            }
        }
        if (!have_ref) {
            memcpy(c_ref, ws->cands[0].pc_epc14, 14u);
            c_ref[0] = static_cast<uint8_t>((c_ref[0] & 0x05u) | 0x30u);
            const uint16_t raw112 = rfid_crc16_raw_msb(c_ref, 112u);
            const uint16_t comp16 = static_cast<uint16_t>(~raw112 & 0xFFFFu);
            c_ref[14] = static_cast<uint8_t>((comp16 >> 8u) & 0xFFu);
            c_ref[15] = static_cast<uint8_t>(comp16 & 0xFFu);
        }

        const uint32_t *ceil_tbl = verify::logadd_ceil_table();
        const int64_t prior_q16 = int64_t{106} * int64_t{65536};
        for (uint32_t s = 0u; s < S; ++s) {
            ws->beta_buf[128][s * 5u + 0u] = epc_common_hi_q16 - prior_q16;
            ws->beta_buf[128][s * 5u + 1u] = BOBCAT_LOG_ZERO;
            ws->beta_buf[128][s * 5u + 2u] = BOBCAT_LOG_ZERO;
            ws->beta_buf[128][s * 5u + 3u] = BOBCAT_LOG_ZERO;
            ws->beta_buf[128][s * 5u + 4u] = epc_common_hi_q16 - prior_q16;
        }
        auto bit_allowed_at_t = [](uint32_t t, uint32_t b) noexcept -> bool {
            if (t == 0u || t == 1u || t == 4u || t == 6u) return (b == 0u);
            if (t == 2u || t == 3u) return (b == 1u);
            return true;
        };
        for (uint32_t t = 128u; t > 0u; ) {
            --t;
            const uint32_t ref_b = bit_get_msb(c_ref, t);
            const bool allow0 = bit_allowed_at_t(t, 0u);
            const bool allow1 = bit_allowed_at_t(t, 1u);
            const int64_t *nxt_beta = ws->beta_buf[t + 1u];
            int64_t *cur_beta = ws->beta_buf[t];
            for (uint32_t s = 0u; s < S; ++s) {
                uint32_t ns0 = 0u, br0 = 0u, ns1 = 0u, br1 = 0u;
                line_edge(s, 0u, &ns0, &br0);
                line_edge(s, 1u, &ns1, &br1);
                const int64_t v0 = ws->step_log_hi[t][br0];
                const int64_t lane_word_1 = ws->step_log_hi[t][br1];
                const int64_t *nb0 = nxt_beta + ns0 * 5u;
                const int64_t *nb1 = nxt_beta + ns1 * 5u;
                const uint32_t inc0 = (ref_b != 0u) ? 1u : 0u;
                const uint32_t inc1 = (ref_b != 1u) ? 1u : 0u;
                int64_t *dst = cur_beta + s * 5u;
                for (uint32_t d = 0u; d < 5u; ++d) {
                    const uint32_t nd0 = (d + inc0 >= 4u) ? 4u : (d + inc0);
                    const uint32_t nd1 = (d + inc1 >= 4u) ? 4u : (d + inc1);
                    const int64_t a0 = (allow0 && nb0[nd0] != BOBCAT_LOG_ZERO) ? (nb0[nd0] + v0) : BOBCAT_LOG_ZERO;
                    const int64_t a1 = (allow1 && nb1[nd1] != BOBCAT_LOG_ZERO) ? (nb1[nd1] + lane_word_1) : BOBCAT_LOG_ZERO;
                    dst[d] = logadd_hi_fast(ceil_tbl, a0, a1);
                }
            }
        }

        uint64_t active_cands = 0ULL;
        for (uint32_t c = 0u; c < num_cands; ++c) {
            const uint16_t pc = static_cast<uint16_t>(
                (static_cast<uint16_t>(ws->cands[c].pc_epc14[0]) << 8u) | ws->cands[c].pc_epc14[1]);
            if ((((pc >> 11u) & 0x1Fu) == 0x06u) && (((pc >> 9u) & 1u) == 0u)) {
                uint32_t w_diff = 0u;
                for (uint32_t bi = 0u; bi < 16u; ++bi) {
                    w_diff += static_cast<uint32_t>(popcount32(
                        static_cast<unsigned>(ws->cands[c].bits128[bi] ^ c_ref[bi])));
                }
                if (w_diff == 0u || w_diff >= 4u) {
                    active_cands |= (uint64_t{1} << c);
                }
            }
        }
        if (active_cands == 0ULL) {
            omitted_hi = ws->beta_buf[0][start_state * 5u + 0u];
        } else {
            ws->ag0[0] = { active_cands, 0, start_state * 5u + 0u };
            uint32_t ng = 1u;
            for (uint32_t t = 0u; t < 128u; ++t) {
                const uint32_t ref_b = bit_get_msb(c_ref, t);
                uint64_t b1_mask = 0ULL;
                const uint32_t bi = t >> 3u;
                const uint32_t bsh = 7u - (t & 7u);
                for (uint32_t c = 0u; c < num_cands; ++c) {
                    if (((ws->cands[c].bits128[bi] >> bsh) & 1u) != 0u) {
                        b1_mask |= (uint64_t{1} << c);
                    }
                }
                uint32_t nxt_ng = 0u;
                for (uint32_t g = 0u; g < ng; ++g) {
                    const uint32_t ps = ws->ag0[g].state;
                    const uint32_t s = ps / 5u;
                    const uint32_t d = ps % 5u;
                    const uint64_t gm = ws->ag0[g].mask;
                    for (uint32_t b = 0u; b < 2u; ++b) {
                        if (!bit_allowed_at_t(t, b)) continue;
                        uint32_t ns = 0u, br = 0u;
                        line_edge(s, b, &ns, &br);
                        const uint32_t nd_raw = d + (b != ref_b ? 1u : 0u);
                        const uint32_t nd = (nd_raw >= 4u) ? 4u : nd_raw;
                        const uint32_t nps = ns * 5u + nd;
                        const int64_t nb = ws->beta_buf[t + 1u][nps];
                        if (nb == BOBCAT_LOG_ZERO) continue;
                        const uint64_t cm = (b != 0u) ? (gm & b1_mask) : (gm & ~b1_mask);
                        const int64_t new_alpha = ws->ag0[g].alpha_q16 + ws->step_log_hi[t][br];
                        if (cm == 0ULL) {
                            omitted_hi = logadd_hi_fast(ceil_tbl, omitted_hi, new_alpha + nb);
                        } else {
                            ws->ag1[nxt_ng++] = { cm, new_alpha, nps };
                        }
                    }
                }
                for (uint32_t g = 0u; g < nxt_ng; ++g) {
                    ws->ag0[g] = ws->ag1[g];
                }
                ng = nxt_ng;
            }
        }
    }

    const bool tied = (num_cands >= 2u && ws->cands[0].disagree_q8 == ws->cands[1].disagree_q8);
    bobcat_verify_policy_t pol_eff = *rx->policy;
    pol_eff.required_checks |= (BOBCAT_CHECK_CRC | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SYNC | BOBCAT_CHECK_REENCODE);

    bobcat_evidence_t ev{};
    ev.flags = (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
               (tied ? static_cast<uint32_t>(BOBCAT_V_TIE) : 0u);
    ev.omitted_hi = omitted_hi;
    ev.reference_lo = ref_lo;

    bobcat_verify_result_t vr{};
    st = verify::evaluate_candidates(
        *core_tbl, pol_eff, ev, ws->verify_list, num_cands,
        { ws->verify_ws, sizeof(ws->verify_ws) }, &vr,
        verify::with_rx_widths(
            verify::make_rfid_cell_tag(
                p->profile, p->line.line_code, p->line.data_bits, p->line.m, p->line.list,
                p->line.last_level, p->line.last_bit),
            *rx),
        static_cast<uint32_t>(rx->reference.count));
    if (st != BOBCAT_OK) {
        return st;
    }
    if (vr.accepted != 1u || vr.winner >= num_cands) {
        const int64_t d_best = ws->cands[0].disagree_q8;
        const int64_t d_sec  = (num_cands >= 2u) ? ws->cands[1].disagree_q8 : INT64_MAX;
        return fail_wl_soft_diag(
            workspace, BOBCAT_ERR_REJECTED_UNVERIFIED, &vr, d_best, d_sec, 1u, num_popped);
    }

    const RfidEpcCand &win = ws->cands[vr.winner];
    const int64_t second_m = (num_cands >= 2u)
        ? ws->cands[(vr.winner == 0u) ? 1u : 0u].disagree_q8
        : INT64_MAX;
    bobcat_soft_result_t staged_rep{};
    staged_rep.verify = vr;
    staged_rep.best_metric = win.disagree_q8;
    staged_rep.second_metric = second_m;
    staged_rep.kind = (p->line.list == 1u)
        ? static_cast<uint32_t>(BOBCAT_SOFT_ML_CONFIRMED)
        : static_cast<uint32_t>(BOBCAT_SOFT_LIST_CONFIRMED);
    staged_rep.corrected = win.changed_half;
    staged_rep.iterations = 1u;
    staged_rep.trials = num_popped;

    const uint32_t ptag = kRfidProfileTag ^ (line_code << 4u) ^ p->line.m;
    VerifiedTicket ticket{};
    if (!VerifiedTicket::issue(&ticket, win.pc_epc14, 14u, ptag, 1u, vr)) {
        return fail_wl_soft_diag(
            workspace, BOBCAT_ERR_REJECTED_UNVERIFIED, &vr, win.disagree_q8, second_m, 1u, num_popped);
    }
    st = ticket.commit_soft(data, win.pc_epc14, 14u, ptag, 1u, staged_rep, report);
    if (st == BOBCAT_OK) {
        clear_workspace_diag(workspace);
    }
    return st;
}

} // namespace bobcat::wireless
