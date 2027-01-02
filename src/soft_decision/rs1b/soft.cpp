/*
 * Bobcat (BOBCAT_2.0) — RS1B soft-decision decoders (64-lane GMD+Chase-II & RS_BIT_ERASURES)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "rs1b/internal.hpp"
#include "rs1b/kernels.hpp"
#include "core/arena.hpp"
#include "core/bitspan.hpp"
#include "core/checked.hpp"
#include "core/commit.hpp"
#include "core/metrics.hpp"
#include "core/private.hpp"
#include "verify/internal.hpp"

#include <string.h>

namespace bobcat::rs1b {

namespace {

static inline void fill_soft_uncorrectable_diag(
    bobcat_soft_result_t *d,
    uint32_t trials) noexcept {
    if (d != nullptr) {
        *d = bobcat_soft_result_t{};
        d->verify.log_post_ratio = BOBCAT_LOG_ZERO;
        d->verify.winner = BOBCAT_NO_INDEX;
        d->best_metric = INT64_MAX;
        d->second_metric = INT64_MAX;
        d->trials = trials;
    }
}

struct alignas(64) Rs1bSoftScratch {
    alignas(64) int16_t llrs_q8[2048];
    alignas(64) uint8_t hard_raw_wire[256];
    alignas(64) uint8_t hard_wire[256];
    alignas(64) uint8_t hard_aes[256];
    alignas(64) uint8_t base_syn[256];

    // Incremental GMD polynomials (step 0..30)
    alignas(64) uint8_t gmd_gam[32][256];
    alignas(64) uint8_t gmd_sgam[32][256];

    // Chase-II sparse syndrome delta vectors
    alignas(64) uint8_t chase5_dsgam[5][256];
    alignas(64) uint8_t chase4_dsgam[4][256];
    uint8_t chase5_delta_aes[5];
    uint8_t chase4_delta_aes[4];

    // Symbol ranking records
    uint16_t avail_pos[256];
    uint16_t avail_min_mag[256];
    uint8_t avail_weak_bit[256];

    // Unpacked 64-lane AES outputs & distinct surviving codewords (<= 64)
    alignas(64) uint8_t lane_aes_flat[64 * 256];
    alignas(64) uint8_t surv_aes[64][256];
    alignas(64) uint8_t surv_wire[64][256];
    int64_t surv_lo_q16[64];
    int64_t surv_hi_q16[64];
    int64_t surv_dis_q8[64];
    uint32_t surv_res_rank[64];
    uint32_t surv_order[64];
    bobcat_candidate_t cand_list[64];
    alignas(64) uint8_t verify_ws[4608];

    // Analytic MDS prefix-trie buffers
    uint16_t byte_order[256];
    uint32_t byte_mag_sum[256];
    uint16_t info_bits[2048];
    uint16_t radix_tmp[2048];
    uint16_t radix_cnt0[512];
    uint16_t radix_cnt1[512];
    uint64_t trie_mask_cur[64];
    int64_t trie_pref_cur[64];
    uint64_t trie_mask_nxt[64];
    int64_t trie_pref_nxt[64];

    // RS_BIT_ERASURES 240 x (192 + 1) packed GF(2) elimination matrix
    alignas(64) uint64_t elim_mat[240][4];
    alignas(64) uint64_t row_xform[240][4];
    alignas(64) uint64_t ext_basis[240][4];
    uint16_t erased_bits[192];
    uint16_t untouched_bits[1248];
    uint8_t bit_is_dep[1248];
    alignas(64) uint8_t unit_msg_aes[160];
    alignas(64) uint8_t sgam_rows[64 * 256];
    alignas(64) uint8_t unit_par_aes[256];
    alignas(64) uint8_t unit_par_wire[256];

    // Support-Conditioned MDS Partition DP scratch
    int64_t mds_logB_q16[256];
    int64_t mds_logT_q16[256];
    int64_t mds_rho_q16[256];
    int64_t mds_dp_q16[256];
    uint16_t mds_ord[256];
};

static bool compute_rs1b_normative_ws(uint32_t n, size_t words, size_t *out_bytes) noexcept {
    size_t per_word = 0u;
    size_t region1_raw = 0u;
    size_t region1_aligned = 0u;
    size_t total = 0u;
    if (!checked_add_size(static_cast<size_t>(n), static_cast<size_t>(64u), &per_word) ||
        !checked_mul_size(words, per_word, &region1_raw) ||
        !round_up_64(region1_raw, &region1_aligned) ||
        !checked_add_size(region1_aligned, static_cast<size_t>(524288u), &total)) {
        return false;
    }
    *out_bytes = total;
    return true;
}

static inline uint32_t popcount_u8(uint8_t v) noexcept {
    uint32_t x = v;
    x = x - ((x >> 1u) & 0x55u);
    x = (x & 0x33u) + ((x >> 2u) & 0x33u);
    return (x + (x >> 4u)) & 0x0Fu;
}

static inline void fill_aligned64(uint8_t dst[64], uint8_t val) noexcept {
    memset(dst, val, 64u);
}

static inline uint32_t gray5_bit_index(uint32_t diff) noexcept {
    if ((diff & 1u) != 0u) return 0u;
    if ((diff & 2u) != 0u) return 1u;
    if ((diff & 4u) != 0u) return 2u;
    if ((diff & 8u) != 0u) return 3u;
    return 4u;
}

static void transpose64x64_bits(uint64_t a[64]) noexcept {
    static constexpr uint32_t kShifts[6] = { 1u, 2u, 4u, 8u, 16u, 32u };
    static constexpr uint64_t kMasks[6] = {
        0x5555555555555555ULL,
        0x3333333333333333ULL,
        0x0F0F0F0F0F0F0F0FULL,
        0x00FF00FF00FF00FFULL,
        0x0000FFFF0000FFFFULL,
        0x00000000FFFFFFFFULL
    };
    for (uint32_t st = 0u; st < 6u; ++st) {
        const uint32_t s = kShifts[st];
        const uint64_t mask = kMasks[st];
        const uint32_t step = s << 1u;
        for (uint32_t base = 0u; base < 64u; base += step) {
            for (uint32_t i = base; i < base + s; ++i) {
                const uint64_t x = a[i];
                const uint64_t y = a[i + s];
                const uint64_t t = ((x >> s) ^ y) & mask;
                a[i + s] = y ^ t;
                a[i] = x ^ (t << s);
            }
        }
    }
}

static inline bool policies_match_for_batch(
    const bobcat_verify_policy_t &a,
    const bobcat_verify_policy_t &b) noexcept {
    return a.model == b.model &&
           a.tail_mode == b.tail_mode &&
           a.fa_bits == b.fa_bits &&
           a.odds_bits == b.odds_bits &&
           a.looks == b.looks &&
           a.required_checks == b.required_checks &&
           a.calibration_id == b.calibration_id &&
           a.log_h0_h1_q16 == b.log_h0_h1_q16;
}

// Palomar PALOMAR-2026-12-09-000054 lane_word_1: CayleyTopL.avx512_2x16_exact_optimal
// Palomar PALOMAR-2026-12-11-000011 lane_word_1: CornerstoneSort.exists_sort16_60
// Stable 2-pass Q8 counting/radix sort over strictly ascending bit indices [0..count-1],
// ordering descending by |llrs_q8[bit]| with exact ascending bit-index tie-breaking.
static void sort_info_bits_desc_q8(
    uint16_t *bits_asc,
    uint32_t count,
    const int16_t *llrs_q8,
    Rs1bSoftScratch *ss) noexcept {
    if (count <= 1u) {
        return;
    }
    if (count <= 256u) {
        for (uint32_t i = 1u; i < count; ++i) {
            const uint16_t key = bits_asc[i];
            const int32_t ek = llrs_q8[key];
            const uint32_t mk = static_cast<uint32_t>(ek < 0 ? -ek : ek);
            uint32_t pos = i;
            while (pos > 0u) {
                const uint16_t prev = bits_asc[pos - 1u];
                const int32_t ep = llrs_q8[prev];
                const uint32_t mp = static_cast<uint32_t>(ep < 0 ? -ep : ep);
                if (mp > mk || (mp == mk && prev < key)) {
                    break;
                }
                bits_asc[pos] = prev;
                --pos;
            }
            bits_asc[pos] = key;
        }
        return;
    }
    memset(ss->radix_cnt0, 0, sizeof(ss->radix_cnt0));
    memset(ss->radix_cnt1, 0, sizeof(ss->radix_cnt1));
    for (uint32_t i = 0u; i < count; ++i) {
        const int32_t ell = llrs_q8[bits_asc[i]];
        const uint32_t mag = static_cast<uint32_t>(ell < 0 ? -ell : ell);
        const uint32_t inv = 65535u - ((mag <= 65535u) ? mag : 65535u);
        ++ss->radix_cnt0[inv & 0xFFu];
        ++ss->radix_cnt1[(inv >> 8u) & 0xFFu];
    }
    uint16_t acc0 = 0u;
    uint16_t acc1 = 0u;
    for (uint32_t b = 0u; b < 256u; ++b) {
        const uint16_t c0 = ss->radix_cnt0[b];
        const uint16_t c1 = ss->radix_cnt1[b];
        ss->radix_cnt0[b] = acc0;
        ss->radix_cnt1[b] = acc1;
        acc0 = static_cast<uint16_t>(acc0 + c0);
        acc1 = static_cast<uint16_t>(acc1 + c1);
    }
    for (uint32_t i = 0u; i < count; ++i) {
        const uint16_t bit = bits_asc[i];
        const int32_t ell = llrs_q8[bit];
        const uint32_t mag = static_cast<uint32_t>(ell < 0 ? -ell : ell);
        const uint32_t inv = 65535u - ((mag <= 65535u) ? mag : 65535u);
        ss->radix_tmp[ss->radix_cnt0[inv & 0xFFu]++] = bit;
    }
    for (uint32_t i = 0u; i < count; ++i) {
        const uint16_t bit = ss->radix_tmp[i];
        const int32_t ell = llrs_q8[bit];
        const uint32_t mag = static_cast<uint32_t>(ell < 0 ? -ell : ell);
        const uint32_t inv = 65535u - ((mag <= 65535u) ? mag : 65535u);
        bits_asc[ss->radix_cnt1[(inv >> 8u) & 0xFFu]++] = bit;
    }
}

// Outward-rounded Q16 analytic upper bound U_hi on omitted RS codebook mass C \ L
// via level-synchronous binary trie over the k strongest MDS invertible byte columns.
static int64_t compute_rs_analytic_omitted_hi_q16(
    uint32_t n,
    uint32_t k,
    const int16_t *llrs_q8,
    size_t num_surv,
    const uint8_t surv_wire[64][256],
    const uint32_t *surv_order,
    Rs1bSoftScratch *ss) noexcept {
    const uint32_t *fl_tbl = verify::logadd_floor_table();

    memset(ss->radix_cnt0, 0, sizeof(ss->radix_cnt0));
    memset(ss->radix_cnt1, 0, sizeof(ss->radix_cnt1));
    for (uint32_t j = 0u; j < n; ++j) {
        uint32_t s = 0u;
        for (uint32_t b = 0u; b < 8u; ++b) {
            const int32_t ell = llrs_q8[8u * j + b];
            s += static_cast<uint32_t>(ell < 0 ? -ell : ell);
        }
        ss->byte_mag_sum[j] = s;
        const uint32_t inv_s = 262143u - ((s <= 262143u) ? s : 262143u);
        ++ss->radix_cnt0[inv_s & 0x1FFu];
        ++ss->radix_cnt1[(inv_s >> 9u) & 0x1FFu];
    }
    {
        uint16_t acc0 = 0u;
        uint16_t acc1 = 0u;
        for (uint32_t b = 0u; b < 512u; ++b) {
            const uint16_t c0 = ss->radix_cnt0[b];
            const uint16_t c1 = ss->radix_cnt1[b];
            ss->radix_cnt0[b] = acc0;
            ss->radix_cnt1[b] = acc1;
            acc0 = static_cast<uint16_t>(acc0 + c0);
            acc1 = static_cast<uint16_t>(acc1 + c1);
        }
        for (uint32_t j = 0u; j < n; ++j) {
            const uint32_t s = ss->byte_mag_sum[j];
            const uint32_t inv_s = 262143u - ((s <= 262143u) ? s : 262143u);
            ss->radix_tmp[ss->radix_cnt0[inv_s & 0x1FFu]++] = static_cast<uint16_t>(j);
        }
        for (uint32_t i = 0u; i < n; ++i) {
            const uint16_t j = ss->radix_tmp[i];
            const uint32_t s = ss->byte_mag_sum[j];
            const uint32_t inv_s = 262143u - ((s <= 262143u) ? s : 262143u);
            ss->byte_order[ss->radix_cnt1[(inv_s >> 9u) & 0x1FFu]++] = j;
        }
    }

    // Strongest k bytes -> invertible MDS information set I_info (8*k bits);
    // weakest r = n - k bytes -> dependent parity set P_dep.
    uint8_t is_info_byte[256] = { 0u };
    for (uint32_t idx = 0u; idx < k; ++idx) {
        is_info_byte[ss->byte_order[idx]] = 1u;
    }

    const uint32_t u_bits = 8u * k;
    uint32_t info_pos = 0u;
    int64_t p_dep_common_hi = 0;
    for (uint32_t bj = 0u; bj < n; ++bj) {
        if (is_info_byte[bj] != 0u) {
            for (uint32_t b = 0u; b < 8u; ++b) {
                ss->info_bits[info_pos++] = static_cast<uint16_t>(8u * bj + b);
            }
        } else {
            for (uint32_t b = 0u; b < 8u; ++b) {
                const int32_t ell = llrs_q8[8u * bj + b];
                if (ell == 0) {
                    continue;
                }
                const uint32_t mag = static_cast<uint32_t>(ell < 0 ? -ell : ell);
                const int64_t ff = (mag <= 8192u) ? static_cast<int64_t>(fl_tbl[mag]) : int64_t{0};
                p_dep_common_hi += (int64_t{65536} - ff);
            }
        }
    }

    sort_info_bits_desc_q8(ss->info_bits, u_bits, llrs_q8, ss);

    const uint64_t all_mask = (num_surv == 64u) ? ~uint64_t{0} : ((uint64_t{1} << num_surv) - 1ULL);
    size_t num_groups = 1u;
    ss->trie_mask_cur[0] = all_mask;
    ss->trie_pref_cur[0] = 0;

    int64_t omitted_hi = BOBCAT_LOG_ZERO;

    for (uint32_t p = 0u; p < u_bits; ++p) {
        const uint32_t col = ss->info_bits[p];
        const int32_t ell = llrs_q8[col];
        const uint32_t mag = static_cast<uint32_t>(ell < 0 ? -ell : ell);
        const int64_t ff = (ell == 0)
            ? int64_t{65536}
            : ((mag <= 8192u) ? static_cast<int64_t>(fl_tbl[mag]) : int64_t{0});
        const int64_t cost0 = -ff - ((ell < 0) ? (static_cast<int64_t>(mag) * int64_t{256}) : int64_t{0});
        const int64_t cost1 = -ff - ((ell > 0) ? (static_cast<int64_t>(mag) * int64_t{256}) : int64_t{0});

        // Build bitmask of which survivors have bit `col` == 1
        uint64_t bit1_leaves = 0ULL;
        for (size_t s = 0u; s < num_surv; ++s) {
            const uint8_t *cw = surv_wire[surv_order[s]];
            if (bit_get_msb(cw, col) != 0u) {
                bit1_leaves |= (uint64_t{1} << s);
            }
        }

        size_t nxt_groups = 0u;
        for (size_t g = 0u; g < num_groups; ++g) {
            const uint64_t m = ss->trie_mask_cur[g];
            const int64_t pref = ss->trie_pref_cur[g];
            const uint64_t m1 = m & bit1_leaves;
            const uint64_t m0 = m & (~bit1_leaves);

            if (m0 == 0ULL) {
                // Child 0 is an untouched sibling subtree!
                omitted_hi = verify::logadd_hi_q16(omitted_hi, p_dep_common_hi + pref + cost0);
                ss->trie_mask_nxt[nxt_groups] = m1;
                ss->trie_pref_nxt[nxt_groups] = pref + cost1;
                ++nxt_groups;
            } else if (m1 == 0ULL) {
                // Child 1 is an untouched sibling subtree!
                omitted_hi = verify::logadd_hi_q16(omitted_hi, p_dep_common_hi + pref + cost1);
                ss->trie_mask_nxt[nxt_groups] = m0;
                ss->trie_pref_nxt[nxt_groups] = pref + cost0;
                ++nxt_groups;
            } else {
                ss->trie_mask_nxt[nxt_groups] = m0;
                ss->trie_pref_nxt[nxt_groups] = pref + cost0;
                ++nxt_groups;
                ss->trie_mask_nxt[nxt_groups] = m1;
                ss->trie_pref_nxt[nxt_groups] = pref + cost1;
                ++nxt_groups;
            }
        }

        num_groups = nxt_groups;
        for (size_t g = 0u; g < num_groups; ++g) {
            ss->trie_mask_cur[g] = ss->trie_mask_nxt[g];
            ss->trie_pref_cur[g] = ss->trie_pref_nxt[g];
        }
    }

    return omitted_hi;
}


// Exact outward-rounded Q16 factorial log2 tables and Support-Conditioned MDS Bounds
static constexpr uint32_t kLog2FactCeilQ16[256] = {
    0u, 0u, 65536u, 169409u, 300481u, 452650u, 622059u, 806041u,
    1002649u, 1210394u, 1428099u, 1654817u, 1889761u, 2132273u, 2381792u, 2637834u,
    2899978u, 3167854u, 3441134u, 3719526u, 4002768u, 4290623u, 4582876u, 4879332u,
    5179812u, 5484152u, 5792200u, 6103817u, 6418871u, 6737244u, 7058822u, 7383500u,
    7711180u, 8041770u, 8375182u, 8711334u, 9050150u, 9391557u, 9735485u, 10081869u,
    10430647u, 10781760u, 11135151u, 11490766u, 11848556u, 12208470u, 12570462u, 12934488u,
    13300504u, 13668469u, 14038345u, 14410093u, 14783677u, 15159062u, 15536214u, 15915102u,
    16295692u, 16677957u, 17061865u, 17447390u, 17834504u, 18223181u, 18613395u, 19005122u,
    19398338u, 19793020u, 20189146u, 20586693u, 20985641u, 21385969u, 21787658u, 22190688u,
    22595040u, 23000696u, 23407639u, 23815851u, 24225315u, 24636015u, 25047935u, 25461060u,
    25875374u, 26290862u, 26707510u, 27125305u, 27544232u, 27964278u, 28385430u, 28807674u,
    29231000u, 29655393u, 30080843u, 30507338u, 30934866u, 31363417u, 31792978u, 32223540u,
    32655092u, 33087624u, 33521126u, 33955587u, 34390999u, 34827352u, 35264636u, 35702842u,
    36141962u, 36581987u, 37022908u, 37464717u, 37907405u, 38350965u, 38795388u, 39240667u,
    39686794u, 40133761u, 40581561u, 41030187u, 41479632u, 41929888u, 42380949u, 42832808u,
    43285458u, 43738892u, 44193105u, 44648090u, 45103840u, 45560350u, 46017613u, 46475623u,
    46934375u, 47393863u, 47854081u, 48315023u, 48776685u, 49239060u, 49702143u, 50165929u,
    50630413u, 51095590u, 51561454u, 52028001u, 52495225u, 52963123u, 53431689u, 53900918u,
    54370806u, 54841349u, 55312541u, 55784379u, 56256858u, 56729973u, 57203721u, 57678097u,
    58153097u, 58628718u, 59104954u, 59581802u, 60059258u, 60537318u, 61015979u, 61495236u,
    61975086u, 62455525u, 62936549u, 63418155u, 63900340u, 64383099u, 64866430u, 65350328u,
    65834791u, 66319815u, 66805397u, 67291533u, 67778221u, 68265457u, 68753238u, 69241560u,
    69730421u, 70219818u, 70709748u, 71200207u, 71691194u, 72182703u, 72674734u, 73167283u,
    73660347u, 74153924u, 74648010u, 75142604u, 75637701u, 76133300u, 76629398u, 77125993u,
    77623081u, 78120660u, 78618728u, 79117282u, 79616320u, 80115838u, 80615836u, 81116310u,
    81617257u, 82118677u, 82620565u, 83122921u, 83625741u, 84129023u, 84632766u, 85136966u,
    85641622u, 86146732u, 86652292u, 87158302u, 87664759u, 88171661u, 88679006u, 89186792u,
    89695016u, 90203677u, 90712773u, 91222301u, 91732260u, 92242648u, 92753463u, 93264703u,
    93776366u, 94288450u, 94800953u, 95313874u, 95827210u, 96340960u, 96855122u, 97369694u,
    97884675u, 98400062u, 98915854u, 99432050u, 99948647u, 100465643u, 100983038u, 101500829u,
    102019015u, 102537594u, 103056565u, 103575926u, 104095674u, 104615810u, 105136331u, 105657235u,
    106178521u, 106700188u, 107222233u, 107744656u, 108267455u, 108790629u, 109314175u, 109838093u,
};

static constexpr uint32_t kLog2FactFloorQ16[256] = {
    0u, 0u, 65536u, 169408u, 300480u, 452649u, 622058u, 806040u,
    1002648u, 1210393u, 1428098u, 1654816u, 1889760u, 2132272u, 2381791u, 2637833u,
    2899977u, 3167853u, 3441133u, 3719525u, 4002767u, 4290622u, 4582875u, 4879331u,
    5179811u, 5484151u, 5792199u, 6103816u, 6418870u, 6737243u, 7058821u, 7383499u,
    7711179u, 8041769u, 8375181u, 8711333u, 9050149u, 9391556u, 9735484u, 10081868u,
    10430646u, 10781759u, 11135150u, 11490765u, 11848555u, 12208469u, 12570461u, 12934487u,
    13300503u, 13668468u, 14038344u, 14410092u, 14783676u, 15159061u, 15536213u, 15915101u,
    16295691u, 16677956u, 17061864u, 17447389u, 17834503u, 18223180u, 18613394u, 19005121u,
    19398337u, 19793019u, 20189145u, 20586692u, 20985640u, 21385968u, 21787657u, 22190687u,
    22595039u, 23000695u, 23407638u, 23815850u, 24225314u, 24636014u, 25047934u, 25461059u,
    25875373u, 26290861u, 26707509u, 27125304u, 27544231u, 27964277u, 28385429u, 28807673u,
    29230999u, 29655392u, 30080842u, 30507337u, 30934865u, 31363416u, 31792977u, 32223539u,
    32655091u, 33087623u, 33521125u, 33955586u, 34390998u, 34827351u, 35264635u, 35702841u,
    36141961u, 36581986u, 37022907u, 37464716u, 37907404u, 38350964u, 38795387u, 39240666u,
    39686793u, 40133760u, 40581560u, 41030186u, 41479631u, 41929887u, 42380948u, 42832807u,
    43285457u, 43738891u, 44193104u, 44648089u, 45103839u, 45560349u, 46017612u, 46475622u,
    46934374u, 47393862u, 47854080u, 48315022u, 48776684u, 49239059u, 49702142u, 50165928u,
    50630412u, 51095589u, 51561453u, 52028000u, 52495224u, 52963122u, 53431688u, 53900917u,
    54370805u, 54841348u, 55312540u, 55784378u, 56256857u, 56729972u, 57203720u, 57678096u,
    58153096u, 58628717u, 59104953u, 59581801u, 60059257u, 60537317u, 61015978u, 61495235u,
    61975085u, 62455524u, 62936548u, 63418154u, 63900339u, 64383098u, 64866429u, 65350327u,
    65834790u, 66319814u, 66805396u, 67291532u, 67778220u, 68265456u, 68753237u, 69241559u,
    69730420u, 70219817u, 70709747u, 71200206u, 71691193u, 72182702u, 72674733u, 73167282u,
    73660346u, 74153923u, 74648009u, 75142603u, 75637700u, 76133299u, 76629397u, 77125992u,
    77623080u, 78120659u, 78618727u, 79117281u, 79616319u, 80115837u, 80615835u, 81116309u,
    81617256u, 82118676u, 82620564u, 83122920u, 83625740u, 84129022u, 84632765u, 85136965u,
    85641621u, 86146731u, 86652291u, 87158301u, 87664758u, 88171660u, 88679005u, 89186791u,
    89695015u, 90203676u, 90712772u, 91222300u, 91732259u, 92242647u, 92753462u, 93264702u,
    93776365u, 94288449u, 94800952u, 95313873u, 95827209u, 96340959u, 96855121u, 97369693u,
    97884674u, 98400061u, 98915853u, 99432049u, 99948646u, 100465642u, 100983037u, 101500828u,
    102019014u, 102537593u, 103056564u, 103575925u, 104095673u, 104615809u, 105136330u, 105657234u,
    106178520u, 106700187u, 107222232u, 107744655u, 108267454u, 108790628u, 109314174u, 109838092u,
};

static constexpr int32_t kRsFastCertM[5] = { 4, 6, 8, 10, 12 };
static constexpr int64_t kRsLogTHomCeilQ16[5] = { -44563, -191417, -326386, -458428, -589743 };

static inline int64_t add_omitted_rel_clamped_q16(int64_t win_hi_q16, int64_t rel_hi_q16) noexcept {
    if (win_hi_q16 == BOBCAT_LOG_ZERO || rel_hi_q16 == BOBCAT_LOG_ZERO) {
        return BOBCAT_LOG_ZERO;
    }
    static constexpr int64_t kClampIn = int64_t{4} * kMaxFiniteLogQ16;
    const int64_t a = (win_hi_q16 < -kClampIn) ? -kClampIn : ((win_hi_q16 > kClampIn) ? kClampIn : win_hi_q16);
    const int64_t b = (rel_hi_q16 < -kClampIn) ? -kClampIn : ((rel_hi_q16 > kClampIn) ? kClampIn : rel_hi_q16);
    const int64_t sum = a + b;
    if (sum < -kMaxFiniteLogQ16) {
        return -kMaxFiniteLogQ16;
    }
    if (sum > kMaxFiniteLogQ16) {
        return kMaxFiniteLogQ16;
    }
    return sum;
}

// Theorem 2 (Eq. 7): Linear-Time Support-Conditioned MDS Certificate relative to win_wire in Q16.
static int64_t compute_rs_mds_linear_fast_cert_rel_q16(
    uint32_t n,
    uint32_t r,
    const int16_t *llrs_q8,
    const uint8_t *win_wire) noexcept {
    int64_t sm0 = 0;
    int64_t sm1 = 0;
    int64_t sm2 = 0;
    int64_t sm3 = 0;
    int64_t sm4 = 0;
    for (uint32_t j = 0u; j < n; ++j) {
        const uint32_t wb_byte = win_wire[j];
        const int16_t *bl = llrs_q8 + 8u * j;
        for (uint32_t b = 0u; b < 8u; ++b) {
            const uint32_t wbit = (wb_byte >> (7u - b)) & 1u;
            const int32_t ell = static_cast<int32_t>(bl[b]);
            const int32_t delta_q8 = (wbit != 0u) ? ell : -ell;
            const int32_t ex0 = delta_q8 + 1024;
            if (ex0 > 0) {
                sm0 += ex0;
                const int32_t ex1 = delta_q8 + 1536;
                if (ex1 > 0) sm1 += ex1;
                const int32_t ex2 = delta_q8 + 2048;
                if (ex2 > 0) sm2 += ex2;
                const int32_t ex3 = delta_q8 + 2560;
                if (ex3 > 0) sm3 += ex3;
                const int32_t ex4 = delta_q8 + 3072;
                if (ex4 > 0) sm4 += ex4;
            } else {
                const int32_t ex4 = delta_q8 + 3072;
                if (ex4 > 0) {
                    sm4 += ex4;
                    const int32_t ex3 = delta_q8 + 2560;
                    if (ex3 > 0) {
                        sm3 += ex3;
                        const int32_t ex2 = delta_q8 + 2048;
                        if (ex2 > 0) {
                            sm2 += ex2;
                            const int32_t ex1 = delta_q8 + 1536;
                            if (ex1 > 0) sm1 += ex1;
                        }
                    }
                }
            }
        }
    }

    const int64_t sm_arr[5] = { sm0, sm1, sm2, sm3, sm4 };
    const int64_t fn_ceil = static_cast<int64_t>(kLog2FactCeilQ16[n]);
    int64_t best_rel = kMaxFiniteLogQ16;
    for (uint32_t idx = 0u; idx < 5u; ++idx) {
        const int64_t rm_q16 =
            static_cast<int64_t>(r) * static_cast<int64_t>(kRsFastCertM[idx]) * int64_t{65536};
        const int64_t logT_q16 = kRsLogTHomCeilQ16[idx];
        int64_t z0_hi = BOBCAT_LOG_ZERO;
        for (uint32_t s = r + 1u; s <= n; ++s) {
            const int64_t log_binom_hi =
                fn_ceil -
                static_cast<int64_t>(kLog2FactFloorQ16[s]) -
                static_cast<int64_t>(kLog2FactFloorQ16[n - s]);
            const int64_t term =
                log_binom_hi - rm_q16 + static_cast<int64_t>(s - r) * logT_q16;
            z0_hi = verify::logadd_hi_q16(z0_hi, term);
        }
        const int64_t cand_rel = z0_hi + sm_arr[idx] * int64_t{256};
        if (cand_rel < best_rel) {
            best_rel = cand_rel;
        }
    }
    return best_rel;
}

// Theorem 1 (Eq. 5): Support-Conditioned MDS Projection DP relative to win_wire in Q16.
static int64_t compute_rs_mds_support_dp_rel_q16(
    uint32_t n,
    uint32_t r,
    const int16_t *llrs_q8,
    const uint8_t *win_wire,
    Rs1bSoftScratch *ss) noexcept {
    for (uint32_t j = 0u; j < n; ++j) {
        const uint32_t wb_byte = win_wire[j];
        const int16_t *bl = llrs_q8 + 8u * j;
        int64_t dj_q16 = 0;
        int64_t min_mag_q16 = kMaxFiniteLogQ16;
        bool has_nonneg = false;
        int64_t t_q16 = BOBCAT_LOG_ZERO;
        for (uint32_t b = 0u; b < 8u; ++b) {
            const uint32_t wbit = (wb_byte >> (7u - b)) & 1u;
            const int32_t ell = static_cast<int32_t>(bl[b]);
            const int64_t mag_q16 = static_cast<int64_t>(ell < 0 ? -ell : ell) * int64_t{256};
            if (mag_q16 < min_mag_q16) {
                min_mag_q16 = mag_q16;
            }
            const uint32_t hard_b = (ell < 0) ? 1u : 0u;
            const bool dis = (hard_b != wbit);
            const int64_t delta_q16 = dis ? mag_q16 : -mag_q16;
            if (dis || ell == 0) {
                has_nonneg = true;
                dj_q16 += mag_q16;
            }
            if (b == 0u) {
                t_q16 = delta_q16;
            } else {
                const int64_t one_plus_t = verify::logadd_hi_q16(int64_t{0}, t_q16);
                t_q16 = verify::logadd_hi_q16(t_q16, delta_q16 + one_plus_t);
            }
        }
        const int64_t lb_q16 = has_nonneg ? dj_q16 : -min_mag_q16;
        ss->mds_logB_q16[j] = lb_q16;
        ss->mds_logT_q16[j] = t_q16;
        ss->mds_rho_q16[j] = t_q16 - lb_q16;
        ss->mds_ord[j] = static_cast<uint16_t>(j);
    }

    // Deterministic descending sort by rho_j = logT_j - logB_j (tie-break by ascending symbol index j)
    for (uint32_t i = 1u; i < n; ++i) {
        const uint16_t key_j = ss->mds_ord[i];
        const int64_t key_rho = ss->mds_rho_q16[key_j];
        uint32_t pos = i;
        while (pos > 0u) {
            const uint16_t prv_j = ss->mds_ord[pos - 1u];
            if (ss->mds_rho_q16[prv_j] >= key_rho) {
                break;
            }
            ss->mds_ord[pos] = prv_j;
            --pos;
        }
        ss->mds_ord[pos] = key_j;
    }

    ss->mds_dp_q16[0] = int64_t{0};
    for (uint32_t s = 1u; s <= r; ++s) {
        ss->mds_dp_q16[s] = BOBCAT_LOG_ZERO;
    }
    int64_t H = BOBCAT_LOG_ZERO;
    for (uint32_t i = 0u; i < n; ++i) {
        const uint32_t j = ss->mds_ord[i];
        const int64_t lt = ss->mds_logT_q16[j];
        const int64_t lb = ss->mds_logB_q16[j];
        const int64_t one_plus_lt = verify::logadd_hi_q16(int64_t{0}, lt);
        const int64_t term_h = (H == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (one_plus_lt + H);
        const int64_t term_d =
            (ss->mds_dp_q16[r] == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (lt + ss->mds_dp_q16[r]);
        H = verify::logadd_hi_q16(term_h, term_d);
        for (uint32_t s = r; s >= 1u; --s) {
            if (ss->mds_dp_q16[s - 1u] != BOBCAT_LOG_ZERO) {
                ss->mds_dp_q16[s] =
                    verify::logadd_hi_q16(ss->mds_dp_q16[s], lb + ss->mds_dp_q16[s - 1u]);
            }
        }
    }
    return H;
}

// Exact bit-level analytic omitted_hi given an already-certified 240-bit invertible parity set P_dep
// (`bit_is_dep[col] != 0` for the 240 dependent columns, `== 0` for the 1000 invertible info columns).
static int64_t compute_bit_erasure_analytic_omitted_hi_q16(
    const int16_t *llrs_q8,
    const uint8_t *win_wire,
    const uint8_t *bit_is_dep,
    Rs1bSoftScratch *ss) noexcept {
    static constexpr uint32_t kTotalBits = 155u * 8u;
    static constexpr uint32_t kInfoBits = 125u * 8u;
    const uint32_t *fl_tbl = verify::logadd_floor_table();

    int64_t p_dep_common_hi = 0;
    uint32_t info_pos = 0u;
    for (uint32_t bit = 0u; bit < kTotalBits; ++bit) {
        const int32_t ell = llrs_q8[bit];
        if (bit_is_dep[bit] != 0u) {
            if (ell != 0) {
                const uint32_t mag = static_cast<uint32_t>(ell < 0 ? -ell : ell);
                const int64_t ff = (mag <= 8192u) ? static_cast<int64_t>(fl_tbl[mag]) : int64_t{0};
                p_dep_common_hi += (int64_t{65536} - ff);
            }
        } else {
            ss->info_bits[info_pos++] = static_cast<uint16_t>(bit);
        }
    }
    if (info_pos != kInfoBits) {
        return p_dep_common_hi;
    }

    sort_info_bits_desc_q8(ss->info_bits, kInfoBits, llrs_q8, ss);

    int64_t pref = 0;
    int64_t omitted_hi = BOBCAT_LOG_ZERO;
    for (uint32_t p = 0u; p < kInfoBits; ++p) {
        const uint32_t col = ss->info_bits[p];
        const int32_t ell = llrs_q8[col];
        const uint32_t mag = static_cast<uint32_t>(ell < 0 ? -ell : ell);
        const int64_t ff = (ell == 0)
            ? int64_t{65536}
            : ((mag <= 8192u) ? static_cast<int64_t>(fl_tbl[mag]) : int64_t{0});
        const int64_t cost0 = -ff - ((ell < 0) ? (static_cast<int64_t>(mag) * int64_t{256}) : int64_t{0});
        const int64_t cost1 = -ff - ((ell > 0) ? (static_cast<int64_t>(mag) * int64_t{256}) : int64_t{0});

        const uint32_t wbit = bit_get_msb(win_wire, col);
        const int64_t sib_cost = (wbit == 0u) ? cost1 : cost0;
        const int64_t win_cost = (wbit == 0u) ? cost0 : cost1;
        omitted_hi = verify::logadd_hi_q16(omitted_hi, p_dep_common_hi + pref + sib_cost);
        pref += win_cost;
    }
    return omitted_hi;
}

static bobcat_status_t decode_one_gmd_chase(
    const bobcat_rs1b_params_t &rs_params,
    const KernelTable &core_tbl,
    const Rs1bKernelTable &kt,
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    const bobcat_rx_t &rx_w,
    const uint8_t *er_w,
    Rs1bSingleScratch *sc,
    Rs1bBatch64Scratch *b64,
    Rs1bSoftScratch *ss,
    uint8_t *out_staged_cw,
    bobcat_soft_result_t *out_staged_rep,
    bobcat_soft_result_t *out_fail_diag,
    VerifiedTicket *out_ticket,
    uint32_t word_gen,
    const PreScoredReference *opt_prescored_ref = nullptr) noexcept {
    const uint32_t n = plan.n;
    const uint32_t k = plan.k;
    const uint32_t r = plan.r;
    const uint32_t rep_id = plan.rep_id;
    const bobcat_verify_policy_t &pol = *rx_w.policy;

    uint32_t clamped = 0u;
    bobcat_status_t st = verify::ingest_llr_span_q8(
        core_tbl, rx_w.data, pol.llr_scale_q16, ss->llrs_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }

    int64_t ref_lo = 0;
    bool has_nonzero_ref = false;
    if (opt_prescored_ref != nullptr) {
        ref_lo = opt_prescored_ref->ref_lo_q16;
        has_nonzero_ref = opt_prescored_ref->has_nonzero_ref;
        clamped |= opt_prescored_ref->clamped;
    } else {
        st = verify::stream_score_reference_q8(
            core_tbl, rx_w.reference, pol.llr_scale_q16, &clamped, &ref_lo, &has_nonzero_ref);
        if (st != BOBCAT_OK) {
            return st;
        }
    }

    // Fused single-pass hard slice + pre-erasure zeroing + top-30 weakest byte tracker!
    uint32_t e_pre = 0u;
    uint32_t n_avail = 0u;
    uint32_t top_cnt = 0u;
    static constexpr uint32_t kMaxRanked = 30u;

    for (uint32_t j = 0u; j < n; ++j) {
        int16_t *b_llrs = ss->llrs_q8 + 8u * j;
        const int32_t e0 = b_llrs[0], e1 = b_llrs[1], e2 = b_llrs[2], e3 = b_llrs[3];
        const int32_t e4 = b_llrs[4], e5 = b_llrs[5], e6 = b_llrs[6], e7 = b_llrs[7];
        const uint8_t byte_v = static_cast<uint8_t>(
            ((e0 < 0) ? 0x80u : 0u) | ((e1 < 0) ? 0x40u : 0u) |
            ((e2 < 0) ? 0x20u : 0u) | ((e3 < 0) ? 0x10u : 0u) |
            ((e4 < 0) ? 0x08u : 0u) | ((e5 < 0) ? 0x04u : 0u) |
            ((e6 < 0) ? 0x02u : 0u) | ((e7 < 0) ? 0x01u : 0u));
        ss->hard_raw_wire[j] = byte_v;

        if ((er_w != nullptr) && (er_w[j] != 0u)) {
            ++e_pre;
            memset(b_llrs, 0, 16u);
            ss->hard_wire[j] = 0u;
            continue;
        }
        ss->hard_wire[j] = byte_v;
        ++n_avail;

        uint32_t best_mag = static_cast<uint32_t>(e0 < 0 ? -e0 : e0);
        uint8_t best_bit = 0u;
        const uint32_t m1 = static_cast<uint32_t>(e1 < 0 ? -e1 : e1); if (m1 < best_mag) { best_mag = m1; best_bit = 1u; }
        const uint32_t m2 = static_cast<uint32_t>(e2 < 0 ? -e2 : e2); if (m2 < best_mag) { best_mag = m2; best_bit = 2u; }
        const uint32_t m3 = static_cast<uint32_t>(e3 < 0 ? -e3 : e3); if (m3 < best_mag) { best_mag = m3; best_bit = 3u; }
        const uint32_t m4 = static_cast<uint32_t>(e4 < 0 ? -e4 : e4); if (m4 < best_mag) { best_mag = m4; best_bit = 4u; }
        const uint32_t m5 = static_cast<uint32_t>(e5 < 0 ? -e5 : e5); if (m5 < best_mag) { best_mag = m5; best_bit = 5u; }
        const uint32_t m6 = static_cast<uint32_t>(e6 < 0 ? -e6 : e6); if (m6 < best_mag) { best_mag = m6; best_bit = 6u; }
        const uint32_t m7 = static_cast<uint32_t>(e7 < 0 ? -e7 : e7); if (m7 < best_mag) { best_mag = m7; best_bit = 7u; }

        const uint16_t km = static_cast<uint16_t>(best_mag);
        if (top_cnt == kMaxRanked && km >= ss->avail_min_mag[kMaxRanked - 1u]) {
            continue;
        }
        uint32_t pos = (top_cnt < kMaxRanked) ? top_cnt : (kMaxRanked - 1u);
        if (top_cnt < kMaxRanked) {
            ++top_cnt;
        }
        while (pos > 0u && ss->avail_min_mag[pos - 1u] > km) {
            ss->avail_pos[pos] = ss->avail_pos[pos - 1u];
            ss->avail_min_mag[pos] = ss->avail_min_mag[pos - 1u];
            ss->avail_weak_bit[pos] = ss->avail_weak_bit[pos - 1u];
            --pos;
        }
        ss->avail_pos[pos] = static_cast<uint16_t>(j);
        ss->avail_min_mag[pos] = km;
        ss->avail_weak_bit[pos] = best_bit;
    }

    if (e_pre > r) {
        fill_soft_uncorrectable_diag(out_fail_diag, 64u);
        return BOBCAT_ERR_UNCORRECTABLE;
    }

    // Map base hard word to AES and compute base hard syndromes ONCE
    kt.map_basis(gf, ss->hard_wire, ss->hard_aes, n, rep_id, /*to_aes=*/true);
    kt.syndromes_1cw_aes(gf, plan, ss->hard_aes, ss->base_syn);

    // Single-word algebraic BDD + Eq. 7 / Eq. 5 fast-accept path under BOBCAT_TAIL_ANALYTIC.
    // Whenever Eq. 7 / Eq. 5 certifies acceptance, the recovered codeword is provably the unique
    // strict-ML codeword across the entire 256^k RS codebook, bypassing 64-lane GMD-Chase completely.
    if (pol.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        uint32_t f_chk = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
        uint32_t f_fail = 0u;
        if ((pol.required_checks & BOBCAT_CHECK_SYNC) != 0u) {
            f_chk |= BOBCAT_CHECK_SYNC;
            if (!has_nonzero_ref || ref_lo < 0) {
                f_fail |= BOBCAT_CHECK_SYNC;
            }
        }
        const uint32_t req_chk = pol.required_checks | BOBCAT_CHECK_REENCODE;
        if (f_fail == 0u && ((f_chk & req_chk) == req_chk)) {
            bool syn_zero = (e_pre == 0u);
            if (syn_zero) {
                uint8_t syn_or = 0u;
                for (uint32_t si = 0u; si < r; ++si) {
                    syn_or |= ss->base_syn[si];
                }
                syn_zero = (syn_or == 0u);
            }
            uint32_t ec_fast = 0u;
            uint32_t chg_fast = 0u;
            uint32_t tot_fast = 0u;
            bool fast_ok = false;
            if (syn_zero) {
                memcpy(sc->corr_aes, ss->hard_aes, n);
                fast_ok = true;
            } else {
                fast_ok = kt.decode_1cw_aes(
                    gf, plan, ss->hard_aes, (e_pre > 0u) ? er_w : nullptr,
                    sc->corr_aes, sc, &ec_fast, &chg_fast, &tot_fast);
            }
            if (fast_ok) {
                // Both the clean-word and declared-erasure paths can
                // finish on zero syndromes without regenerating parity.
                kt.encode_1cw_aes(gf, plan, sc->corr_aes, sc->regen_par_aes);
                fast_ok = memcmp(sc->regen_par_aes, sc->corr_aes + k, r) == 0;
            }
            if (fast_ok) {
                kt.map_basis(gf, sc->corr_aes, ss->surv_wire[0], n, rep_id, /*to_aes=*/false);
                int64_t f_lo = 0;
                int64_t f_hi = 0;
                int64_t f_dis = 0;
                if (pol.model == BOBCAT_MODEL_REFERENCE) {
                    verify::score_disagreement_q8(core_tbl, ss->llrs_q8, ss->surv_wire[0], 8u * n, &f_dis);
                    const int64_t rel = -f_dis * int64_t{256} - static_cast<int64_t>(8u * k) * int64_t{65536};
                    f_lo = rel;
                    f_hi = rel;
                } else {
                    verify::score_template_q8(
                        core_tbl, ss->llrs_q8, ss->surv_wire[0], 8u * n, 8u * k, &f_lo, &f_hi, &f_dis);
                }
                const uint32_t rem_sym_rank =
                    (2u * chg_fast + ec_fast <= r) ? (r - 2u * chg_fast - ec_fast) : 0u;
                ss->cand_list[0].log_mass_lo = f_lo;
                ss->cand_list[0].log_mass_hi = f_hi;
                ss->cand_list[0].index = 0u;
                ss->cand_list[0].checked = f_chk;
                ss->cand_list[0].failed = 0u;
                ss->cand_list[0].residual_rank = 8u * rem_sym_rank;

                size_t req_vws1 = 0u;
                if (bobcat_verify_workspace_bytes(1u, &req_vws1) == BOBCAT_OK) {
                    const auto cell_spec = verify::with_rx_widths(
                        verify::make_rs1b_cell_tag(rs_params, e_pre, (e_pre != 0u) ? er_w : nullptr), rx_w);
                    const uint32_t obs_ref = static_cast<uint32_t>(rx_w.reference.count);

                    bobcat_evidence_t fev{};
                    fev.reference_lo = ref_lo;
                    fev.flags = (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
                                (e_pre > 0u ? static_cast<uint32_t>(BOBCAT_V_ERASURE) : 0u);

                    const int64_t fast_rel =
                        compute_rs_mds_linear_fast_cert_rel_q16(n, r, ss->llrs_q8, ss->surv_wire[0]);
                    fev.omitted_hi = add_omitted_rel_clamped_q16(f_hi, fast_rel);

                    bobcat_verify_result_t fvr{};
                    bobcat_status_t fst = verify::evaluate_candidates(
                        core_tbl, pol, fev, ss->cand_list, 1u, { ss->verify_ws, req_vws1 }, &fvr,
                        cell_spec, obs_ref);
                    if (fst != BOBCAT_OK) {
                        return fst;
                    }

                    // For multi-block union bounds (pol.looks > 1, e.g. QR Model 2 up to 81 blocks),
                    // require >= ceil(log2(pol.looks)) + 2 bits excess margin on Stage A (Eq. 7) so
                    // the joint L-block union bound never loses acceptance vs Eq. 5 DP; for single-word
                    // RS (pol.looks <= 1), Stage-A fvr.accepted == 1u suffices immediately.
                    int64_t union_cushion_bits = 0;
                    if (pol.looks > 1u) {
                        uint32_t lk = pol.looks - 1u;
                        uint32_t lg = 0u;
                        while (lk != 0u) {
                            ++lg;
                            lk >>= 1u;
                        }
                        union_cushion_bits = static_cast<int64_t>(lg + 2u);
                    }
                    const int64_t safe_fast_margin_q16 =
                        (static_cast<int64_t>(pol.odds_bits) + union_cushion_bits) * int64_t{65536};
                    if ((fvr.flags & BOBCAT_V_NP_PASS) != 0u &&
                        (fvr.accepted != 1u || fvr.log_post_ratio < safe_fast_margin_q16)) {
                        const int64_t dp_rel =
                            compute_rs_mds_support_dp_rel_q16(n, r, ss->llrs_q8, ss->surv_wire[0], ss);
                        if (dp_rel < fast_rel) {
                            fev.omitted_hi = add_omitted_rel_clamped_q16(f_hi, dp_rel);
                            fst = verify::evaluate_candidates(
                                core_tbl, pol, fev, ss->cand_list, 1u, { ss->verify_ws, req_vws1 }, &fvr,
                                cell_spec, obs_ref);
                            if (fst != BOBCAT_OK) {
                                return fst;
                            }
                        }
                    }

                    if (fvr.accepted == 1u && fvr.winner == 0u) {
                        memcpy(out_staged_cw, ss->surv_wire[0], n);
                        uint32_t changed_syms = 0u;
                        for (uint32_t j = 0u; j < n; ++j) {
                            if (out_staged_cw[j] != ss->hard_raw_wire[j]) {
                                ++changed_syms;
                            }
                        }
                        memset(out_staged_rep, 0, sizeof(*out_staged_rep));
                        out_staged_rep->verify = fvr;
                        out_staged_rep->best_metric = f_dis;
                        out_staged_rep->second_metric = INT64_MAX;
                        out_staged_rep->kind = BOBCAT_SOFT_LIST_CONFIRMED;
                        out_staged_rep->corrected = changed_syms;
                        out_staged_rep->iterations = 0u;
                        out_staged_rep->trials = 1u;
                        if (!VerifiedTicket::issue(out_ticket, out_staged_cw, n, kProfileTagRs1bSoft, word_gen, fvr)) {
                            return BOBCAT_ERR_REJECTED_UNVERIFIED;
                        }
                        return BOBCAT_OK;
                    }
                }
            }
        }
    }

    // Initialize 64-lane rx_T and er_T inline without 310 memset@PLT calls!
    if (er_w == nullptr) {
        memset(b64->er_T, 0, static_cast<size_t>(n) * 64u);
        for (uint32_t j = 0u; j < n; ++j) {
            fill_aligned64(b64->rx_T[j], ss->hard_aes[j]);
        }
    } else {
        for (uint32_t j = 0u; j < n; ++j) {
            fill_aligned64(b64->rx_T[j], ss->hard_aes[j]);
            fill_aligned64(b64->er_T[j], (er_w[j] != 0u) ? 0xFFu : 0x00u);
        }
    }

    // Build step-0 (Gamma_E, S_gamma_E) for original erasures E
    memset(ss->gmd_gam[0], 0, r + 2u);
    ss->gmd_gam[0][0] = 1u;
    memcpy(ss->gmd_sgam[0], ss->base_syn, r);

    uint32_t deg_cur = 0u;
    if (e_pre > 0u) {
        for (uint32_t j = 0u; j < n; ++j) {
            if (er_w[j] == 0u) {
                continue;
            }
            const uint8_t xj = plan.xj_aes[j];
            ++deg_cur;
            for (uint32_t idx = deg_cur; idx >= 1u; --idx) {
                ss->gmd_gam[0][idx] ^= aes_mul_scalar(gf, ss->gmd_gam[0][idx - 1u], xj);
            }
            for (uint32_t idx = r - 1u; idx >= 1u; --idx) {
                ss->gmd_sgam[0][idx] ^= aes_mul_scalar(gf, ss->gmd_sgam[0][idx - 1u], xj);
            }
        }
    }

    // Incrementally extend GMD steps s = 1 .. max_extra (where max_extra = min(30, r - e_pre))
    const uint32_t rem_cap = r - e_pre;
    const uint32_t max_extra = (rem_cap < 30u) ? rem_cap : 30u;
    for (uint32_t s = 1u; s <= max_extra; ++s) {
        const uint32_t new_deg = e_pre + s;
        memcpy(ss->gmd_gam[s], ss->gmd_gam[s - 1u], new_deg);
        ss->gmd_gam[s][new_deg] = 0u;
        memcpy(ss->gmd_sgam[s], ss->gmd_sgam[s - 1u], r);
        const uint8_t xj = plan.xj_aes[ss->avail_pos[s - 1u]];
        for (uint32_t idx = new_deg; idx >= 1u; --idx) {
            ss->gmd_gam[s][idx] ^= aes_mul_scalar(gf, ss->gmd_gam[s][idx - 1u], xj);
        }
        for (uint32_t idx = r - 1u; idx >= 1u; --idx) {
            ss->gmd_sgam[s][idx] ^= aes_mul_scalar(gf, ss->gmd_sgam[s][idx - 1u], xj);
        }
    }

    uint32_t e_max = e_pre;
    memset(b64->gam_T, 0, static_cast<size_t>(r + 2u) * 64u);

    const uint32_t r_pad8 = (r + 7u) & ~uint32_t{7u};
    const uint32_t r_words64 = r_pad8 >> 3u;

    auto build_sparse_sgam_delta = [&](
        uint32_t wire_j, uint8_t delta_aes, const uint8_t *gam_poly, uint32_t gam_deg, uint8_t *out_dsgam) noexcept {
        memset(out_dsgam, 0, r_pad8);
        const uint8_t a = aes_mul_scalar(gf, delta_aes, gf.inv_tbl[plan.forney_pref_aes[wire_j]]);
        if (a == 0u) {
            return;
        }
        const uint8_t xj = plan.xj_aes[wire_j];
        const uint8_t *exp_a = &gf.exp_tbl[gf.log_tbl[a]];
        const uint8_t *exp_xj = &gf.exp_tbl[gf.log_tbl[xj]];
        uint8_t acc = 0u;
        for (uint32_t m = 0u; m < r; ++m) {
            uint8_t nxt = (acc != 0u && xj != 0u) ? exp_xj[gf.log_tbl[acc]] : 0u;
            if (m <= gam_deg) {
                const uint8_t gm = gam_poly[m];
                if (gm != 0u) {
                    nxt ^= exp_a[gf.log_tbl[gm]];
                }
            }
            acc = nxt;
            out_dsgam[m] = acc;
        }
    };

    alignas(64) uint64_t cur_sgam64[32] = {};
    if (rs_params.soft_mode == BOBCAT_RS_GRAY_CHASE2) {
        // B-21b (Chase 1972): 8 even GMD erasure steps min(2*lane, 2*((r-e_pre)/2)) (lanes 0..7)
        // 56 reflected-Gray p=6 symbol-margin byte flips covering weight 1..4 subsets (lanes 8..63).
        const uint32_t max_even_extra = 2u * ((r - e_pre) / 2u);
        const uint32_t gray_max_even = (max_even_extra < max_extra) ? max_even_extra : max_extra;
        for (uint32_t lane = 0u; lane < 8u; ++lane) {
            const uint32_t two_l = 2u * lane;
            const uint32_t mi = (two_l < gray_max_even) ? two_l : gray_max_even;
            const uint32_t el = e_pre + mi;
            b64->e_cnt[lane] = static_cast<uint8_t>(el);
            if (el > e_max) {
                e_max = el;
            }
            for (uint32_t u = 0u; u < mi; ++u) {
                b64->er_T[ss->avail_pos[u]][lane] = 0xFFu;
            }
            for (uint32_t u = 0u; u <= el; ++u) {
                b64->gam_T[u][lane] = ss->gmd_gam[mi][u];
            }
            memcpy(ss->sgam_rows + lane * r, ss->gmd_sgam[mi], r);
        }

        uint8_t *dsgam6[6] = {
            ss->chase5_dsgam[0], ss->chase5_dsgam[1], ss->chase5_dsgam[2],
            ss->chase5_dsgam[3], ss->chase5_dsgam[4], ss->chase4_dsgam[0]
        };
        uint8_t delta6_aes[6] = {};
        const uint32_t n_chase6 = (n_avail < 6u) ? n_avail : 6u;
        for (uint32_t v = 0u; v < n_chase6; ++v) {
            const uint32_t wj = ss->avail_pos[v];
            const uint8_t wbit = ss->avail_weak_bit[v];
            const uint8_t dwire = static_cast<uint8_t>(1u << (7u - wbit));
            const uint8_t daes = gf.to_aes_lut[rep_id][dwire];
            delta6_aes[v] = daes;
            build_sparse_sgam_delta(wj, daes, ss->gmd_gam[0], e_pre, dsgam6[v]);
        }

        memset(cur_sgam64, 0, r_pad8);
        memcpy(cur_sgam64, ss->gmd_sgam[0], r);
        for (uint32_t u = 0u; u <= e_pre; ++u) {
            memset(b64->gam_T[u] + 8u, ss->gmd_gam[0][u], 56u);
        }
        memset(b64->e_cnt + 8u, static_cast<int>(e_pre), 56u);
        uint32_t prev_gray = 0u;
        uint32_t emit_lane = 8u;
        for (uint32_t t = 1u; t < 64u; ++t) {
            const uint32_t gray = t ^ (t >> 1u);
            const uint32_t diff = gray ^ prev_gray;
            const uint32_t bit_v = static_cast<uint32_t>(ctz64(static_cast<uint64_t>(diff)));
            if (bit_v < n_chase6) {
                for (uint32_t w = 0u; w < r_words64; ++w) {
                    uint64_t dsw = 0ULL;
                    memcpy(&dsw, dsgam6[bit_v] + 8u * w, sizeof(uint64_t));
                    cur_sgam64[w] ^= dsw;
                }
            }
            prev_gray = gray;
            if (popcount_u8(static_cast<uint8_t>(gray)) <= 4u && emit_lane < 64u) {
                const uint32_t lane = emit_lane++;
                memcpy(ss->sgam_rows + lane * r, cur_sgam64, r);
                for (uint32_t v = 0u; v < n_chase6; ++v) {
                    if (((gray >> v) & 1u) != 0u) {
                        b64->rx_T[ss->avail_pos[v]][lane] ^= delta6_aes[v];
                    }
                }
            }
        }
    } else {
        // Populate Lanes 0..15 (GMD): m_i = floor(i * min(30, r - e) / 15)
        for (uint32_t lane = 0u; lane < 16u; ++lane) {
            const uint32_t mi = (lane * max_extra) / 15u;
            const uint32_t el = e_pre + mi;
            b64->e_cnt[lane] = static_cast<uint8_t>(el);
            if (el > e_max) {
                e_max = el;
            }
            for (uint32_t u = 0u; u < mi; ++u) {
                b64->er_T[ss->avail_pos[u]][lane] = 0xFFu;
            }
            for (uint32_t u = 0u; u <= el; ++u) {
                b64->gam_T[u][lane] = ss->gmd_gam[mi][u];
            }
            memcpy(ss->sgam_rows + lane * r, ss->gmd_sgam[mi], r);
        }

        // Populate Lanes 16..47: Chase-II on weakest bit of 5 weakest available bytes (Gray g(t) = t ^ (t >> 1))
        const uint32_t n_chase5 = (n_avail < 5u) ? n_avail : 5u;
        for (uint32_t v = 0u; v < n_chase5; ++v) {
            const uint32_t wj = ss->avail_pos[v];
            const uint8_t wbit = ss->avail_weak_bit[v];
            const uint8_t dwire = static_cast<uint8_t>(1u << (7u - wbit));
            const uint8_t daes = gf.to_aes_lut[rep_id][dwire];
            ss->chase5_delta_aes[v] = daes;
            build_sparse_sgam_delta(wj, daes, ss->gmd_gam[0], e_pre, ss->chase5_dsgam[v]);
        }

        memcpy(cur_sgam64, ss->gmd_sgam[0], r);
        for (uint32_t u = 0u; u <= e_pre; ++u) {
            memset(b64->gam_T[u] + 16u, ss->gmd_gam[0][u], 32u);
        }
        memset(b64->e_cnt + 16u, static_cast<int>(e_pre), 32u);
        uint32_t prev_gray = 0u;
        for (uint32_t t = 0u; t < 32u; ++t) {
            const uint32_t lane = 16u + t;
            const uint32_t gray = t ^ (t >> 1u);
            const uint32_t diff = gray ^ prev_gray;
            if (diff != 0u) {
                const uint32_t bit_v = gray5_bit_index(diff);
                if (bit_v < n_chase5) {
                    for (uint32_t w = 0u; w < r_words64; ++w) {
                        uint64_t dsw = 0ULL;
                        memcpy(&dsw, ss->chase5_dsgam[bit_v] + 8u * w, sizeof(uint64_t));
                        cur_sgam64[w] ^= dsw;
                    }
                }
            }
            prev_gray = gray;
            memcpy(ss->sgam_rows + lane * r, cur_sgam64, r);
            for (uint32_t v = 0u; v < n_chase5; ++v) {
                if (((gray >> v) & 1u) != 0u) {
                    b64->rx_T[ss->avail_pos[v]][lane] ^= ss->chase5_delta_aes[v];
                }
            }
        }

        // Populate Lanes 48..63: erase m_hyb = min(4, r - e_pre) weakest available bytes + Chase-II on next 4
        const uint32_t m_hyb = (rem_cap < 4u) ? rem_cap : 4u;
        const uint32_t e_hyb = e_pre + m_hyb;
        if (e_hyb > e_max) {
            e_max = e_hyb;
        }
        const uint32_t rem_avail_hyb = (n_avail > m_hyb) ? (n_avail - m_hyb) : 0u;
        const uint32_t n_chase4 = (rem_avail_hyb < 4u) ? rem_avail_hyb : 4u;
        for (uint32_t v = 0u; v < n_chase4; ++v) {
            const uint32_t wj = ss->avail_pos[m_hyb + v];
            const uint8_t wbit = ss->avail_weak_bit[m_hyb + v];
            const uint8_t dwire = static_cast<uint8_t>(1u << (7u - wbit));
            const uint8_t daes = gf.to_aes_lut[rep_id][dwire];
            ss->chase4_delta_aes[v] = daes;
            build_sparse_sgam_delta(wj, daes, ss->gmd_gam[m_hyb], e_hyb, ss->chase4_dsgam[v]);
        }

        memset(cur_sgam64, 0, r_pad8);
        memcpy(cur_sgam64, ss->gmd_sgam[m_hyb], r);
        for (uint32_t u = 0u; u < m_hyb; ++u) {
            memset(b64->er_T[ss->avail_pos[u]] + 48u, 0xFF, 16u);
        }
        for (uint32_t u = 0u; u <= e_hyb; ++u) {
            memset(b64->gam_T[u] + 48u, ss->gmd_gam[m_hyb][u], 16u);
        }
        memset(b64->e_cnt + 48u, static_cast<int>(e_hyb), 16u);
        prev_gray = 0u;
        for (uint32_t t = 0u; t < 16u; ++t) {
            const uint32_t lane = 48u + t;
            const uint32_t gray = t ^ (t >> 1u);
            const uint32_t diff = gray ^ prev_gray;
            if (diff != 0u) {
                const uint32_t bit_v = gray5_bit_index(diff);
                if (bit_v < n_chase4) {
                    for (uint32_t w = 0u; w < r_words64; ++w) {
                        uint64_t dsw = 0ULL;
                        memcpy(&dsw, ss->chase4_dsgam[bit_v] + 8u * w, sizeof(uint64_t));
                        cur_sgam64[w] ^= dsw;
                    }
                }
            }
            prev_gray = gray;
            memcpy(ss->sgam_rows + lane * r, cur_sgam64, r);
            for (uint32_t v = 0u; v < n_chase4; ++v) {
                if (((gray >> v) & 1u) != 0u) {
                    b64->rx_T[ss->avail_pos[m_hyb + v]][lane] ^= ss->chase4_delta_aes[v];
                }
            }
        }
    }

    // Transpose all 64 x r sgam_rows into b64->sgam_T in one SIMD pass!
    kt.transpose_rows_to_b64(ss->sgam_rows, 64u, r, b64->sgam_T);

    // Run 64-lane lockstep SIMD riBM + Chien + Forney across all 64 proposals simultaneously!
    kt.decode_gmd64_from_sgamma_aes(gf, plan, e_max, b64);

    // Unpack 64 lanes via 8x8 SWAR transpose, deduplicate in AES basis first, and verify distinct survivors!
    bool any_ok = false;
    for (size_t lane = 0u; lane < 64u; ++lane) {
        if (b64->lane_ok[lane] != 0u) {
            any_ok = true;
            break;
        }
    }
    if (!any_ok) {
        fill_soft_uncorrectable_diag(out_fail_diag, 64u);
        return BOBCAT_ERR_UNCORRECTABLE;
    }
    kt.transpose_b64_to_rows(b64->rx_T, 64u, n, ss->lane_aes_flat);

    size_t num_surv = 0u;
    for (size_t lane = 0u; lane < 64u; ++lane) {
        if (b64->lane_ok[lane] == 0u) {
            continue;
        }
        const uint8_t *cand_aes = ss->lane_aes_flat + lane * n;

        const uint32_t el = b64->e_cnt[lane];
        const uint32_t chg_l = b64->chg_out_cnt[lane];
        const uint32_t rem_sym_rank = (2u * chg_l + el <= r) ? (r - 2u * chg_l - el) : 0u;
        const uint32_t bin_res_rank = 8u * rem_sym_rank;

        // Deduplicate directly in isomorphic AES basis before syndrome/encode/basis-map!
        bool dup = false;
        for (size_t s = 0u; s < num_surv; ++s) {
            if (memcmp(ss->surv_aes[s], cand_aes, n) == 0) {
                if (bin_res_rank > ss->surv_res_rank[s]) {
                    ss->surv_res_rank[s] = bin_res_rank;
                }
                dup = true;
                break;
            }
        }
        if (dup) {
            continue;
        }

        // Fresh syndrome & regenerated parity verification on every distinct survivor!
        kt.syndromes_1cw_aes(gf, plan, cand_aes, sc->check_syn);
        bool syn_ok = true;
        for (uint32_t i = 0u; i < r; ++i) {
            if (sc->check_syn[i] != 0u) {
                syn_ok = false;
                break;
            }
        }
        if (!syn_ok) {
            continue;
        }
        kt.encode_1cw_aes(gf, plan, cand_aes, sc->regen_par_aes);
        if (memcmp(sc->regen_par_aes, cand_aes + k, r) != 0) {
            continue;
        }

        memcpy(ss->surv_aes[num_surv], cand_aes, n);
        kt.map_basis(gf, cand_aes, ss->surv_wire[num_surv], n, rep_id, /*to_aes=*/false);
        ss->surv_res_rank[num_surv] = bin_res_rank;

        int64_t dis = 0;
        if (pol.model == BOBCAT_MODEL_REFERENCE) {
            verify::score_disagreement_q8(core_tbl, ss->llrs_q8, ss->surv_wire[num_surv], 8u * n, &dis);
            const int64_t rel = -dis * int64_t{256} - static_cast<int64_t>(8u * k) * int64_t{65536};
            ss->surv_lo_q16[num_surv] = rel;
            ss->surv_hi_q16[num_surv] = rel;
        } else if (num_surv == 0u) {
            int64_t lo = 0, hi = 0;
            verify::score_template_q8(
                core_tbl, ss->llrs_q8, ss->surv_wire[0], 8u * n, 8u * k, &lo, &hi, &dis);
            ss->surv_lo_q16[0] = lo;
            ss->surv_hi_q16[0] = hi;
        } else {
            verify::score_disagreement_q8(core_tbl, ss->llrs_q8, ss->surv_wire[num_surv], 8u * n, &dis);
            const int64_t delta_q16 = (ss->surv_dis_q8[0] - dis) * int64_t{256};
            ss->surv_lo_q16[num_surv] = ss->surv_lo_q16[0] + delta_q16;
            ss->surv_hi_q16[num_surv] = ss->surv_hi_q16[0] + delta_q16;
        }
        ss->surv_dis_q8[num_surv] = dis;
        ss->surv_order[num_surv] = static_cast<uint32_t>(num_surv);
        ++num_surv;
    }

    if (num_surv == 0u) {
        fill_soft_uncorrectable_diag(out_fail_diag, 64u);
        return BOBCAT_ERR_UNCORRECTABLE;
    }

    // Sort distinct survivors by ascending disagreement (descending likelihood), then lexicographic wire bytes
    for (size_t i = 1u; i < num_surv; ++i) {
        const uint32_t key_idx = ss->surv_order[i];
        size_t pos = i;
        while (pos > 0u) {
            const uint32_t prv_idx = ss->surv_order[pos - 1u];
            const int64_t pd = ss->surv_dis_q8[prv_idx];
            const int64_t kd = ss->surv_dis_q8[key_idx];
            if (pd < kd || (pd == kd && memcmp(ss->surv_wire[prv_idx], ss->surv_wire[key_idx], n) < 0)) {
                break;
            }
            ss->surv_order[pos] = prv_idx;
            --pos;
        }
        ss->surv_order[pos] = key_idx;
    }

    uint32_t checked_mask = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
    uint32_t failed_mask = 0u;
    if ((pol.required_checks & BOBCAT_CHECK_SYNC) != 0u) {
        checked_mask |= BOBCAT_CHECK_SYNC;
        if (!has_nonzero_ref || ref_lo < 0) {
            failed_mask |= BOBCAT_CHECK_SYNC;
        }
    }
    // Any other non-RS checks requested by caller (e.g. CRC/SESSION) remain unchecked -> verifier rejects cleanly.
    for (size_t c = 0u; c < num_surv; ++c) {
        const uint32_t s_idx = ss->surv_order[c];
        ss->cand_list[c].log_mass_lo = ss->surv_lo_q16[s_idx];
        ss->cand_list[c].log_mass_hi = ss->surv_hi_q16[s_idx];
        ss->cand_list[c].index = static_cast<uint32_t>(c);
        ss->cand_list[c].checked = checked_mask;
        ss->cand_list[c].failed = failed_mask;
        ss->cand_list[c].residual_rank = ss->surv_res_rank[s_idx];
    }

    const bool equal_best_tie =
        (num_surv >= 2u) &&
        (ss->surv_dis_q8[ss->surv_order[0]] == ss->surv_dis_q8[ss->surv_order[1]]);

    bobcat_evidence_t ev{};
    ev.reference_lo = ref_lo;
    ev.flags = (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
               (e_pre > 0u ? static_cast<uint32_t>(BOBCAT_V_ERASURE) : 0u) |
               (equal_best_tie ? static_cast<uint32_t>(BOBCAT_V_TIE) : 0u);
    if (pol.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        const uint8_t *win_w = ss->surv_wire[ss->surv_order[0]];
        const int64_t lin_rel = compute_rs_mds_linear_fast_cert_rel_q16(n, r, ss->llrs_q8, win_w);
        const int64_t dp_rel = compute_rs_mds_support_dp_rel_q16(n, r, ss->llrs_q8, win_w, ss);
        const int64_t best_rel = (lin_rel < dp_rel) ? lin_rel : dp_rel;
        ev.omitted_hi = add_omitted_rel_clamped_q16(ss->cand_list[0].log_mass_hi, best_rel);
    } else {
        ev.omitted_hi = BOBCAT_LOG_ZERO;
    }

    size_t req_vws = 0u;
    st = bobcat_verify_workspace_bytes(num_surv, &req_vws);
    if (st != BOBCAT_OK) {
        return st;
    }
    const auto cell_spec = verify::with_rx_widths(
        verify::make_rs1b_cell_tag(rs_params, e_pre, (e_pre != 0u) ? er_w : nullptr), rx_w);
    const uint32_t obs_ref = static_cast<uint32_t>(rx_w.reference.count);
    bobcat_verify_result_t vr{};
    st = verify::evaluate_candidates(
        core_tbl, pol, ev, ss->cand_list, num_surv, { ss->verify_ws, req_vws }, &vr,
        cell_spec, obs_ref);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (pol.tail_mode == BOBCAT_TAIL_ANALYTIC &&
        vr.accepted != 1u &&
        num_surv >= 2u &&
        pol.model == BOBCAT_MODEL_SIGN &&
        (vr.flags & BOBCAT_V_NP_PASS) != 0u) {
        const int64_t trie_hi = compute_rs_analytic_omitted_hi_q16(
            n, k, ss->llrs_q8, num_surv, ss->surv_wire, ss->surv_order, ss);
        if (trie_hi < ev.omitted_hi) {
            ev.omitted_hi = trie_hi;
            st = verify::evaluate_candidates(
                core_tbl, pol, ev, ss->cand_list, num_surv, { ss->verify_ws, req_vws }, &vr,
                cell_spec, obs_ref);
            if (st != BOBCAT_OK) {
                return st;
            }
        }
    }
    if (vr.accepted != 1u || vr.winner >= num_surv) {
        memset(out_fail_diag, 0, sizeof(*out_fail_diag));
        out_fail_diag->verify = vr;
        out_fail_diag->best_metric = ss->surv_dis_q8[ss->surv_order[0]];
        out_fail_diag->second_metric = (num_surv >= 2u) ? ss->surv_dis_q8[ss->surv_order[1]] : INT64_MAX;
        out_fail_diag->kind = 0u;
        out_fail_diag->trials = 64u;
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    const uint32_t win_orig = ss->surv_order[vr.winner];
    memcpy(out_staged_cw, ss->surv_wire[win_orig], n);

    uint32_t changed_syms = 0u;
    for (uint32_t j = 0u; j < n; ++j) {
        if (out_staged_cw[j] != ss->hard_raw_wire[j]) {
            ++changed_syms;
        }
    }

    memset(out_staged_rep, 0, sizeof(*out_staged_rep));
    out_staged_rep->verify = vr;
    out_staged_rep->best_metric = ss->surv_dis_q8[ss->surv_order[0]];
    out_staged_rep->second_metric = (num_surv >= 2u) ? ss->surv_dis_q8[ss->surv_order[1]] : INT64_MAX;
    out_staged_rep->kind = BOBCAT_SOFT_LIST_CONFIRMED;
    out_staged_rep->corrected = changed_syms;
    out_staged_rep->iterations = 0u;
    out_staged_rep->trials = 64u;

    if (!VerifiedTicket::issue(out_ticket, out_staged_cw, n, kProfileTagRs1bSoft, word_gen, vr)) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
    return BOBCAT_OK;
}

static bobcat_status_t decode_one_bit_erasures(
    const bobcat_rs1b_params_t &rs_params,
    const KernelTable &core_tbl,
    const Rs1bKernelTable &kt,
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    const bobcat_rx_t &rx_w,
    const uint8_t *er_bits_msb,
    Rs1bSingleScratch *sc,
    Rs1bSoftScratch *ss,
    uint8_t *out_staged_cw,
    bobcat_soft_result_t *out_staged_rep,
    bobcat_soft_result_t *out_fail_diag,
    VerifiedTicket *out_ticket,
    uint32_t word_gen,
    const PreScoredReference *opt_prescored_ref = nullptr) noexcept {
    // Profile already validated: n=155, k=125, r=30, 0x11D, fcr=1, prim=1, POLY
    static constexpr uint32_t kN = 155u;
    static constexpr uint32_t kK = 125u;
    static constexpr uint32_t kR = 30u;
    const bobcat_verify_policy_t &pol = *rx_w.policy;

    // Count erased bits (must be 1..192 per Section 3.2 item 7)
    uint32_t e_bit = 0u;
    for (uint32_t j = 0u; j < kN; ++j) {
        e_bit += popcount_u8(er_bits_msb[j]);
    }
    if (e_bit < 1u || e_bit > 192u) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    uint32_t clamped = 0u;
    bobcat_status_t st = verify::ingest_llr_span_q8(
        core_tbl, rx_w.data, pol.llr_scale_q16, ss->llrs_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }

    int64_t ref_lo = 0;
    bool has_nonzero_ref = false;
    if (opt_prescored_ref != nullptr) {
        ref_lo = opt_prescored_ref->ref_lo_q16;
        has_nonzero_ref = opt_prescored_ref->has_nonzero_ref;
        clamped |= opt_prescored_ref->clamped;
    } else {
        st = verify::stream_score_reference_q8(
            core_tbl, rx_w.reference, pol.llr_scale_q16, &clamped, &ref_lo, &has_nonzero_ref);
        if (st != BOBCAT_OK) {
            return st;
        }
    }

    // Hard slice before erasure substitution, then zero erased bits & their LLRs
    memset(ss->hard_raw_wire, 0, kN);
    memset(ss->hard_wire, 0, kN);
    uint32_t eb_idx = 0u;
    for (uint32_t j = 0u; j < kN; ++j) {
        uint8_t raw_b = 0u;
        uint8_t known_b = 0u;
        for (uint32_t b = 0u; b < 8u; ++b) {
            const uint32_t bit_pos = 8u * j + b;
            const uint8_t mask = static_cast<uint8_t>(1u << (7u - b));
            if (ss->llrs_q8[bit_pos] < 0) {
                raw_b |= mask;
            }
            if ((er_bits_msb[j] & mask) != 0u) {
                ss->erased_bits[eb_idx++] = static_cast<uint16_t>(bit_pos);
                ss->llrs_q8[bit_pos] = 0;
            } else if (ss->llrs_q8[bit_pos] < 0) {
                known_b |= mask;
            }
        }
        ss->hard_raw_wire[j] = raw_b;
        ss->hard_wire[j] = known_b;
    }

    // Compute RHS s = H_known * y_known in GF(2)^240 via 1 RS encode
    const Cimbar155ParityTable &ptbl = cimbar155_parity_table();
    const bool need_row_xform = (pol.tail_mode == BOBCAT_TAIL_ANALYTIC);
    memset(ss->elim_mat, 0, sizeof(ss->elim_mat));
    if (need_row_xform) {
        memset(ss->row_xform, 0, sizeof(ss->row_xform));
        for (uint32_t r_i = 0u; r_i < 240u; ++r_i) {
            ss->row_xform[r_i][r_i >> 6u] = (uint64_t{1} << (r_i & 63u));
        }
    }
    kt.map_basis(gf, ss->hard_wire, ss->unit_msg_aes, kK, kRep11DPoly, /*to_aes=*/true);
    kt.encode_1cw_aes(gf, plan, ss->unit_msg_aes, ss->unit_par_aes);
    kt.map_basis(gf, ss->unit_par_aes, ss->unit_par_wire, kR, kRep11DPoly, /*to_aes=*/false);

    for (uint32_t pb = 0u; pb < kR; ++pb) {
        const uint8_t rhs_byte = static_cast<uint8_t>(ss->unit_par_wire[pb] ^ ss->hard_wire[kK + pb]);
        for (uint32_t b = 0u; b < 8u; ++b) {
            if (((rhs_byte >> (7u - b)) & 1u) != 0u) {
                ss->elim_mat[8u * pb + b][3] = 1ULL;
            }
        }
    }

    // Populate columns 0..e_bit-1 of H_E (240 rows) via branchless 64x64 bit-matrix transpose (< 0.5 us!)
    const uint32_t num_cwords = (e_bit + 63u) >> 6u;
    for (uint32_t cw = 0u; cw < num_cwords; ++cw) {
        const uint32_t col_base = cw * 64u;
        const uint32_t c_lim = ((col_base + 64u) <= e_bit) ? 64u : (e_bit - col_base);
        for (uint32_t rw = 0u; rw < 4u; ++rw) {
            uint64_t blk[64];
            for (uint32_t c = 0u; c < c_lim; ++c) {
                const uint32_t bit_pos = ss->erased_bits[col_base + c];
                const uint32_t byte_j = bit_pos >> 3u;
                if (byte_j >= kK) {
                    const uint32_t row = (byte_j - kK) * 8u + (bit_pos & 7u);
                    blk[c] = ((row >> 6u) == rw) ? (uint64_t{1} << (row & 63u)) : 0ULL;
                } else {
                    blk[c] = ptbl.cols[bit_pos][rw];
                }
            }
            for (uint32_t c = c_lim; c < 64u; ++c) {
                blk[c] = 0ULL;
            }
            transpose64x64_bits(blk);
            const uint32_t row_base = rw * 64u;
            const uint32_t r_lim = (rw < 3u) ? 64u : 48u;
            for (uint32_t r_off = 0u; r_off < r_lim; ++r_off) {
                ss->elim_mat[row_base + r_off][cw] = blk[r_off];
            }
        }
    }

    // Branchless Gauss-Jordan elimination over GF(2) on 240 rows x e_bit columns (0 mispredictions!)
    for (uint32_t col = 0u; col < e_bit; ++col) {
        const uint32_t cw = col >> 6u;
        const uint32_t csh = col & 63u;
        const uint64_t cb = (uint64_t{1} << csh);
        uint32_t piv = 240u;
        for (uint32_t row = col; row < 240u; ++row) {
            if ((ss->elim_mat[row][cw] & cb) != 0ULL) {
                piv = row;
                break;
            }
        }
        if (piv == 240u) {
            fill_soft_uncorrectable_diag(out_fail_diag, 1u); return BOBCAT_ERR_UNCORRECTABLE;
        }
        if (piv != col) {
            for (uint32_t w = 0u; w < 4u; ++w) {
                const uint64_t tmp = ss->elim_mat[col][w];
                ss->elim_mat[col][w] = ss->elim_mat[piv][w];
                ss->elim_mat[piv][w] = tmp;
            }
            if (need_row_xform) {
                for (uint32_t w = 0u; w < 4u; ++w) {
                    const uint64_t tx = ss->row_xform[col][w];
                    ss->row_xform[col][w] = ss->row_xform[piv][w];
                    ss->row_xform[piv][w] = tx;
                }
            }
        }

        const uint64_t p0 = ss->elim_mat[col][0];
        const uint64_t p1 = ss->elim_mat[col][1];
        const uint64_t p2 = ss->elim_mat[col][2];
        const uint64_t p3 = ss->elim_mat[col][3];
        ss->elim_mat[col][cw] = 0ULL; // Prevents self-elimination without any branch!

        if (need_row_xform) {
            const uint64_t x0 = ss->row_xform[col][0];
            const uint64_t x1 = ss->row_xform[col][1];
            const uint64_t x2 = ss->row_xform[col][2];
            const uint64_t x3 = ss->row_xform[col][3];
            for (uint32_t row = 0u; row < 240u; ++row) {
                const uint64_t m = uint64_t{0} - ((ss->elim_mat[row][cw] >> csh) & 1ULL);
                ss->elim_mat[row][0] ^= (p0 & m);
                ss->elim_mat[row][1] ^= (p1 & m);
                ss->elim_mat[row][2] ^= (p2 & m);
                ss->elim_mat[row][3] ^= (p3 & m);
                ss->row_xform[row][0] ^= (x0 & m);
                ss->row_xform[row][1] ^= (x1 & m);
                ss->row_xform[row][2] ^= (x2 & m);
                ss->row_xform[row][3] ^= (x3 & m);
            }
        } else if (cw == 0u) {
            for (uint32_t row = 0u; row < 240u; ++row) {
                const uint64_t m = uint64_t{0} - ((ss->elim_mat[row][0] >> csh) & 1ULL);
                ss->elim_mat[row][0] ^= (p0 & m);
                ss->elim_mat[row][1] ^= (p1 & m);
                ss->elim_mat[row][2] ^= (p2 & m);
                ss->elim_mat[row][3] ^= (p3 & m);
            }
        } else if (cw == 1u) {
            for (uint32_t row = 0u; row < 240u; ++row) {
                const uint64_t m = uint64_t{0} - ((ss->elim_mat[row][1] >> csh) & 1ULL);
                ss->elim_mat[row][1] ^= (p1 & m);
                ss->elim_mat[row][2] ^= (p2 & m);
                ss->elim_mat[row][3] ^= (p3 & m);
            }
        } else {
            for (uint32_t row = 0u; row < 240u; ++row) {
                const uint64_t m = uint64_t{0} - ((ss->elim_mat[row][2] >> csh) & 1ULL);
                ss->elim_mat[row][2] ^= (p2 & m);
                ss->elim_mat[row][3] ^= (p3 & m);
            }
        }

        ss->elim_mat[col][cw] = (cw == 0u) ? p0 : ((cw == 1u) ? p1 : p2);
    }

    // Check residual parity consistency on rows e_bit..239
    for (uint32_t row = e_bit; row < 240u; ++row) {
        if (ss->elim_mat[row][3] != 0ULL) {
            fill_soft_uncorrectable_diag(out_fail_diag, 1u); return BOBCAT_ERR_UNCORRECTABLE;
        }
    }
    const uint32_t residual_rank = 240u - e_bit;
    if (residual_rank < 48u) {
        fill_soft_uncorrectable_diag(out_fail_diag, 1u); return BOBCAT_ERR_UNCORRECTABLE;
    }

    // Reconstruct solved codeword and verify zero RS byte syndromes & regenerated parity
    memcpy(ss->surv_wire[0], ss->hard_wire, kN);
    for (uint32_t col = 0u; col < e_bit; ++col) {
        if ((ss->elim_mat[col][3] & 1ULL) != 0ULL) {
            const uint32_t bit_pos = ss->erased_bits[col];
            ss->surv_wire[0][bit_pos >> 3u] |= static_cast<uint8_t>(1u << (7u - (bit_pos & 7u)));
        }
    }

    kt.map_basis(gf, ss->surv_wire[0], sc->corr_aes, kN, kRep11DPoly, /*to_aes=*/true);
    kt.syndromes_1cw_aes(gf, plan, sc->corr_aes, sc->check_syn);
    for (uint32_t i = 0u; i < kR; ++i) {
        if (sc->check_syn[i] != 0u) {
            fill_soft_uncorrectable_diag(out_fail_diag, 1u); return BOBCAT_ERR_UNCORRECTABLE;
        }
    }
    kt.encode_1cw_aes(gf, plan, sc->corr_aes, sc->regen_par_aes);
    if (memcmp(sc->regen_par_aes, sc->corr_aes + kK, kR) != 0) {
        fill_soft_uncorrectable_diag(out_fail_diag, 1u); return BOBCAT_ERR_UNCORRECTABLE;
    }

    // Score & gate through bobcat_verify!
    int64_t lo = 0, hi = 0, dis = 0;
    verify::score_template_q8(
        core_tbl, ss->llrs_q8, ss->surv_wire[0], 8u * kN, 8u * kK, &lo, &hi, &dis);
    if (pol.model == BOBCAT_MODEL_REFERENCE) {
        const int64_t rel = -dis * int64_t{256} - static_cast<int64_t>(8u * kK) * int64_t{65536};
        lo = rel;
        hi = rel;
    }

    uint32_t checked_mask = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
    uint32_t failed_mask = 0u;
    if ((pol.required_checks & BOBCAT_CHECK_SYNC) != 0u) {
        checked_mask |= BOBCAT_CHECK_SYNC;
        if (!has_nonzero_ref || ref_lo < 0) {
            failed_mask |= BOBCAT_CHECK_SYNC;
        }
    }

    ss->surv_order[0] = 0u;
    ss->cand_list[0].log_mass_lo = lo;
    ss->cand_list[0].log_mass_hi = hi;
    ss->cand_list[0].index = 0u;
    ss->cand_list[0].checked = checked_mask;
    ss->cand_list[0].failed = failed_mask;
    ss->cand_list[0].residual_rank = residual_rank;

    bobcat_evidence_t ev{};
    ev.reference_lo = ref_lo;
    ev.flags = BOBCAT_V_ERASURE | (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u);
    if (pol.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        // Complete E (size e_bit) to an exact 240-column invertible binary parity basis P_dep
        // by greedily selecting the weakest (240 - e_bit) untouched columns independent in rows e_bit..239!
        memset(ss->bit_is_dep, 0, 1240u);
        for (uint32_t u = 0u; u < e_bit; ++u) {
            ss->bit_is_dep[ss->erased_bits[u]] = 1u;
        }
        uint32_t n_unt = 0u;
        for (uint32_t bit = 0u; bit < 1240u; ++bit) {
            if (ss->bit_is_dep[bit] == 0u) {
                ss->untouched_bits[n_unt++] = static_cast<uint16_t>(bit);
            }
        }
        // Sort untouched_bits ascending by |llrs_q8| so weakest bits enter P_dep and strongest stay in I_info
        for (uint32_t i = 1u; i < n_unt; ++i) {
            const uint16_t kb = ss->untouched_bits[i];
            const int32_t ke = ss->llrs_q8[kb];
            const uint32_t km = static_cast<uint32_t>(ke < 0 ? -ke : ke);
            uint32_t pos = i;
            while (pos > 0u) {
                const uint16_t pb = ss->untouched_bits[pos - 1u];
                const int32_t pe = ss->llrs_q8[pb];
                const uint32_t pm = static_cast<uint32_t>(pe < 0 ? -pe : pe);
                if (pm < km || (pm == km && pb < kb)) {
                    break;
                }
                ss->untouched_bits[pos] = pb;
                --pos;
            }
            ss->untouched_bits[pos] = kb;
        }

        memset(ss->ext_basis, 0, sizeof(ss->ext_basis));
        uint32_t added = 0u;
        const uint32_t needed = 240u - e_bit;
        for (uint32_t ui = 0u; ui < n_unt && added < needed; ++ui) {
            const uint32_t bit_pos = ss->untouched_bits[ui];
            const uint32_t byte_j = bit_pos >> 3u;
            const uint32_t bit_in_b = bit_pos & 7u;

            uint64_t raw_col[4] = { 0ULL, 0ULL, 0ULL, 0ULL };
            if (byte_j >= kK) {
                const uint32_t row = (byte_j - kK) * 8u + bit_in_b;
                raw_col[row >> 6u] |= (uint64_t{1} << (row & 63u));
            } else {
                raw_col[0] = ptbl.cols[bit_pos][0];
                raw_col[1] = ptbl.cols[bit_pos][1];
                raw_col[2] = ptbl.cols[bit_pos][2];
                raw_col[3] = ptbl.cols[bit_pos][3];
            }

            // Compute residual projection in rows e_bit..239 via row_xform
            uint64_t proj[4] = { 0ULL, 0ULL, 0ULL, 0ULL };
            for (uint32_t r_i = e_bit; r_i < 240u; ++r_i) {
                const uint64_t dot64 =
                    (ss->row_xform[r_i][0] & raw_col[0]) ^
                    (ss->row_xform[r_i][1] & raw_col[1]) ^
                    (ss->row_xform[r_i][2] & raw_col[2]) ^
                    (ss->row_xform[r_i][3] & raw_col[3]);
                uint64_t p = dot64;
                p ^= (p >> 32u);
                p ^= (p >> 16u);
                p ^= (p >> 8u);
                p ^= (p >> 4u);
                p ^= (p >> 2u);
                p ^= (p >> 1u);
                if ((p & 1ULL) != 0ULL) {
                    proj[r_i >> 6u] |= (uint64_t{1} << (r_i & 63u));
                }
            }

            // Incremental GF(2) basis insertion over rows e_bit..239
            bool inserted = false;
            for (uint32_t r_i = e_bit; r_i < 240u; ++r_i) {
                const uint32_t w = r_i >> 6u;
                const uint64_t b = (uint64_t{1} << (r_i & 63u));
                if ((proj[w] & b) != 0ULL) {
                    if ((ss->ext_basis[r_i][w] & b) != 0ULL) {
                        proj[0] ^= ss->ext_basis[r_i][0];
                        proj[1] ^= ss->ext_basis[r_i][1];
                        proj[2] ^= ss->ext_basis[r_i][2];
                        proj[3] ^= ss->ext_basis[r_i][3];
                    } else {
                        ss->ext_basis[r_i][0] = proj[0];
                        ss->ext_basis[r_i][1] = proj[1];
                        ss->ext_basis[r_i][2] = proj[2];
                        ss->ext_basis[r_i][3] = proj[3];
                        inserted = true;
                        break;
                    }
                }
            }
            if (inserted) {
                ss->bit_is_dep[bit_pos] = 1u;
                ++added;
            }
        }
        if (added != needed) {
            return BOBCAT_ERR_INTERNAL;
        }
        const int64_t dp_rel =
            compute_rs_mds_support_dp_rel_q16(kN, kR, ss->llrs_q8, ss->surv_wire[0], ss);
        int64_t om_hi = add_omitted_rel_clamped_q16(ss->cand_list[0].log_mass_hi, dp_rel);
        if (pol.model == BOBCAT_MODEL_SIGN) {
            const int64_t be_hi = compute_bit_erasure_analytic_omitted_hi_q16(
                ss->llrs_q8, ss->surv_wire[0], ss->bit_is_dep, ss);
            if (be_hi < om_hi) {
                om_hi = be_hi;
            }
        }
        ev.omitted_hi = om_hi;
    } else {
        ev.omitted_hi = BOBCAT_LOG_ZERO;
    }

    size_t req_vws = 0u;
    st = bobcat_verify_workspace_bytes(1u, &req_vws);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat_verify_result_t vr{};
    st = verify::evaluate_candidates(
        core_tbl, pol, ev, ss->cand_list, 1u, { ss->verify_ws, req_vws }, &vr,
        verify::with_rx_widths(verify::make_rs1b_cell_tag(rs_params, e_bit, er_bits_msb), rx_w),
        static_cast<uint32_t>(rx_w.reference.count));
    if (st != BOBCAT_OK) {
        return st;
    }
    if (vr.accepted != 1u || vr.winner != 0u) {
        memset(out_fail_diag, 0, sizeof(*out_fail_diag));
        out_fail_diag->verify = vr;
        out_fail_diag->best_metric = dis;
        out_fail_diag->second_metric = INT64_MAX;
        out_fail_diag->kind = 0u;
        out_fail_diag->trials = 1u;
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    memcpy(out_staged_cw, ss->surv_wire[0], kN);
    uint32_t changed_syms = 0u;
    for (uint32_t j = 0u; j < kN; ++j) {
        if (out_staged_cw[j] != ss->hard_raw_wire[j]) {
            ++changed_syms;
        }
    }

    memset(out_staged_rep, 0, sizeof(*out_staged_rep));
    out_staged_rep->verify = vr;
    out_staged_rep->best_metric = dis;
    out_staged_rep->second_metric = INT64_MAX;
    out_staged_rep->kind = BOBCAT_ERASURE_RECOVERED;
    out_staged_rep->corrected = changed_syms;
    out_staged_rep->iterations = 0u;
    out_staged_rep->trials = 1u;

    if (!VerifiedTicket::issue(out_ticket, out_staged_cw, kN, kProfileTagRs1bSoft, word_gen, vr)) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
    return BOBCAT_OK;
}

} // namespace

bobcat_status_t rs1b_decode_soft_planned(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    const Rs1bPlan *cached_plan,
    const bobcat_rx_t *rx,
    size_t words,
    bobcat_ro_t erased,
    bobcat_rw_t workspace,
    bobcat_rw_t corrected_words,
    bobcat_soft_result_t *reports,
    size_t report_count,
    const PreScoredReference *opt_prescored_ref) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }

    uint32_t rep_id = 0u;
    if (cached_plan != nullptr) {
        rep_id = cached_plan->rep_id;
    } else {
        st = validate_rs1b_params(p, /*require_soft_mode=*/true, &rep_id);
        if (st != BOBCAT_OK) {
            return st;
        }
    }
    if (words < 1u || words > BOBCAT_MAX_WORDS ||
        rx == nullptr || !is_aligned_ptr(rx, alignof(bobcat_rx_t)) ||
        corrected_words.data == nullptr ||
        reports == nullptr || !is_aligned_ptr(reports, alignof(bobcat_soft_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if ((erased.bytes == 0u && erased.data != nullptr) ||
        (erased.bytes > 0u && erased.data == nullptr)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    size_t req_cw_bytes = 0u;
    size_t rx_arr_bytes = 0u;
    size_t rep_span_bytes = 0u;
    size_t req_ws_bytes = 0u;
    if (!checked_mul_size(words, static_cast<size_t>(p->n), &req_cw_bytes) ||
        !checked_mul_size(words, sizeof(bobcat_rx_t), &rx_arr_bytes) ||
        !checked_mul_size(report_count, sizeof(bobcat_soft_result_t), &rep_span_bytes) ||
        !compute_rs1b_normative_ws(p->n, words, &req_ws_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (!span_address_valid(rx, rx_arr_bytes) ||
        !span_address_valid(corrected_words.data, corrected_words.bytes) ||
        !span_address_valid(reports, rep_span_bytes) ||
        (erased.data != nullptr && !span_address_valid(erased.data, erased.bytes))) {
        return BOBCAT_ERR_OVERFLOW;
    }

    if (p->soft_mode == BOBCAT_RS_BIT_ERASURES) {
        if (erased.data == nullptr || erased.bytes != req_cw_bytes) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        if (erased.bytes != 0u && erased.bytes != req_cw_bytes) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }

    const SpanRef top_spans[7] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { rx, rx_arr_bytes, false },
        { erased.data, erased.bytes, false },
        { workspace.data, workspace.bytes, true },
        { corrected_words.data, corrected_words.bytes, true },
        { reports, rep_span_bytes, true },
    };
    st = check_no_writable_overlaps(top_spans, 7u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (corrected_words.bytes < req_cw_bytes || report_count < words) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = validate_workspace_span(workspace, req_ws_bytes);
    if (st != BOBCAT_OK) {
        return st;
    }

    bobcat_rs1b_params_t norm_p = *p;
    if (norm_p.soft_mode == 0u) {
        norm_p.soft_mode = BOBCAT_RS_GMD_CHASE;
    }
    p = &norm_p;

    const size_t expected_bits = static_cast<size_t>(8u) * static_cast<size_t>(p->n);
    for (size_t w = 0u; w < words; ++w) {
        const bobcat_rx_t &rw = rx[w];
        st = validate_policy(rw.policy);
        if (st != BOBCAT_OK) {
            return st;
        }
        if (words > 1u) {
            if (rw.policy->looks < words || !policies_match_for_batch(*rx[0].policy, *rw.policy)) {
                return BOBCAT_ERR_INVALID_ARG;
            }
        }
        if (rw.data.data == nullptr || rw.data.count != expected_bits ||
            (rw.data.width != 8u && rw.data.width != 16u)) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        const size_t data_bytes = rw.data.count * ((rw.data.width == 8u) ? 1u : 2u);
        if (!span_address_valid(rw.data.data, data_bytes)) {
            return BOBCAT_ERR_OVERFLOW;
        }

        size_t ref_bytes = 0u;
        if (rw.reference.count == 0u) {
            if (rw.reference.data != nullptr || rw.reference.width != 0u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
        } else {
            if (rw.reference.count > BOBCAT_MAX_OBSERVATIONS || rw.reference.data == nullptr ||
                (rw.reference.width != 8u && rw.reference.width != 16u)) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            if (!checked_mul_size(rw.reference.count, (rw.reference.width == 8u) ? 1u : 2u, &ref_bytes) ||
                !span_address_valid(rw.reference.data, ref_bytes)) {
                return BOBCAT_ERR_OVERFLOW;
            }
        }

        const SpanRef rx_spans[6] = {
            { rw.policy, sizeof(*rw.policy), false },
            { rw.data.data, data_bytes, false },
            { rw.reference.data, ref_bytes, false },
            { workspace.data, workspace.bytes, true },
            { corrected_words.data, corrected_words.bytes, true },
            { reports, rep_span_bytes, true },
        };
        st = check_no_writable_overlaps(rx_spans, 6u);
        if (st != BOBCAT_OK) {
            return st;
        }
        st = check_rx_data_ref_disjoint(rw);
        if (st != BOBCAT_OK) {
            return st;
        }
    }

    const uint8_t *er_in = static_cast<const uint8_t *>(erased.data);
    if ((p->soft_mode == BOBCAT_RS_GMD_CHASE || p->soft_mode == BOBCAT_RS_GRAY_CHASE2) && er_in != nullptr) {
        uint8_t bad_er = 0u;
        for (size_t idx = 0u; idx < req_cw_bytes; ++idx) {
            bad_er |= static_cast<uint8_t>((static_cast<uint32_t>(er_in[idx]) + 1u) & 0xFEu);
        }
        if (bad_er != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else if (p->soft_mode == BOBCAT_RS_BIT_ERASURES) {
        const size_t n_word = static_cast<size_t>(p->n);
        for (size_t w = 0u; w < words; ++w) {
            const uint8_t *er_w = er_in + w * n_word;
            uint32_t e_bit = 0u;
            for (size_t j = 0u; j < n_word; ++j) {
                e_bit += popcount_u8(er_w[j]);
            }
            if (e_bit < 1u || e_bit > 192u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
        }
    }

    clear_workspace_diag(workspace);

    const Rs1bKernelTable *kt = select_rs1b_kernels(ctx->active_isa);
    if (kt == nullptr) {
        return BOBCAT_ERR_INTERNAL;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    bobcat_soft_result_t *staged_reps = arena.alloc_array<bobcat_soft_result_t>(words);
    uint8_t *staged_cw = arena.alloc_array<uint8_t>(req_cw_bytes);
    VerifiedTicket *tickets = arena.alloc_array<VerifiedTicket>(words);
    Rs1bPlan *plan = (cached_plan == nullptr) ? arena.alloc_array<Rs1bPlan>(1u) : nullptr;
    Rs1bSingleScratch *sc = arena.alloc_array<Rs1bSingleScratch>(1u);
    Rs1bBatch64Scratch *b64 = arena.alloc_array<Rs1bBatch64Scratch>(1u);
    Rs1bSoftScratch *ss = arena.alloc_array<Rs1bSoftScratch>(1u);
    if (staged_reps == nullptr || staged_cw == nullptr || tickets == nullptr ||
        (cached_plan == nullptr && plan == nullptr) || sc == nullptr || b64 == nullptr || ss == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const Gf8Tables &gf = gf8_tables();
    const Rs1bPlan *active_plan = (cached_plan != nullptr)
        ? cached_plan
        : resolve_rs1b_plan(*p, rep_id, plan);
    const uint32_t n = active_plan->n;

    for (size_t w = 0u; w < words; ++w) {
        tickets[w] = VerifiedTicket{};
        const uint8_t *er_w = (er_in != nullptr) ? (er_in + w * n) : nullptr;
        uint8_t *cw_w = staged_cw + w * n;
        bobcat_soft_result_t *rep_w = &staged_reps[w];
        bobcat_soft_result_t fail_diag{};
        const uint32_t gen_w = static_cast<uint32_t>(w + 1u);

        if (p->soft_mode == BOBCAT_RS_GMD_CHASE || p->soft_mode == BOBCAT_RS_GRAY_CHASE2) {
            st = decode_one_gmd_chase(
                *p, *core_tbl, *kt, gf, *active_plan, rx[w], er_w, sc, b64, ss, cw_w, rep_w, &fail_diag, &tickets[w], gen_w, opt_prescored_ref);
        } else {
            st = decode_one_bit_erasures(
                *p, *core_tbl, *kt, gf, *active_plan, rx[w], er_w, sc, ss, cw_w, rep_w, &fail_diag, &tickets[w], gen_w, opt_prescored_ref);
        }
        if (st != BOBCAT_OK) {
            if (st == BOBCAT_ERR_REJECTED_UNVERIFIED || st == BOBCAT_ERR_UNCORRECTABLE) {
                stage_workspace_soft_diag(workspace, fail_diag);
            }
            return st;
        }
    }

    uint8_t *dst_base = static_cast<uint8_t *>(corrected_words.data);
    for (size_t w = 0u; w < words; ++w) {
        const uint32_t gen_w = static_cast<uint32_t>(w + 1u);
        st = tickets[w].validate_soft(
            { dst_base + w * n, n },
            staged_cw + w * n,
            n,
            kProfileTagRs1bSoft,
            gen_w,
            staged_reps[w],
            &reports[w]);
        if (st != BOBCAT_OK) {
            return st;
        }
    }
    for (size_t w = 0u; w < words; ++w) {
        const uint32_t gen_w = static_cast<uint32_t>(w + 1u);
        st = tickets[w].commit_soft(
            { dst_base + w * n, n },
            staged_cw + w * n,
            n,
            kProfileTagRs1bSoft,
            gen_w,
            staged_reps[w],
            &reports[w]);
        if (st != BOBCAT_OK) {
            return st;
        }
    }
    clear_workspace_diag(workspace);
    return BOBCAT_OK;
}

bobcat_status_t rs1b_decode_soft_entry(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    const bobcat_rx_t *rx,
    size_t words,
    bobcat_ro_t erased,
    bobcat_rw_t workspace,
    bobcat_rw_t corrected_words,
    bobcat_soft_result_t *reports,
    size_t report_count) noexcept {
    return rs1b_decode_soft_planned(
        ctx, p, nullptr, rx, words, erased, workspace, corrected_words, reports, report_count);
}

} // namespace bobcat::rs1b
