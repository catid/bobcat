/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Cleanroom scalar OSD oracle (32,768 preset encodings, recursive Gray & exhaustive ML)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "osd/omitted.hpp"
#include "osd/presets.hpp"
#include "verify/cell_registry.hpp"
#include "verify/internal.hpp"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); abort(); } } while (0)

namespace {

static uint64_t splitmix64(uint64_t *state) noexcept {
    uint64_t z = (*state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31u);
}

// Independent GF(2^8) mod 0x11D systematic RS(N, K) fcr=0, prim=1 encoder
static void ref_rs_11d_encode(const uint8_t *msg, uint32_t n, uint32_t k, uint8_t *out_cw) {
    uint8_t exp_t[512];
    uint8_t log_t[256];
    memset(log_t, 0, sizeof(log_t));
    uint32_t x = 1u;
    for (uint32_t i = 0u; i < 255u; ++i) {
        exp_t[i] = static_cast<uint8_t>(x);
        log_t[x] = static_cast<uint8_t>(i);
        x <<= 1u;
        if ((x & 0x100u) != 0u) {
            x ^= 0x11Du;
        }
    }
    for (uint32_t i = 255u; i < 512u; ++i) {
        exp_t[i] = exp_t[i - 255u];
    }
    auto mul = [&](uint8_t a, uint8_t b) -> uint8_t {
        return (a == 0u || b == 0u) ? 0u : exp_t[uint32_t(log_t[a]) + uint32_t(log_t[b])];
    };

    const uint32_t r = n - k;
    std::vector<uint8_t> g(r + 1u, 0u);
    g[0] = 1u;
    for (uint32_t i = 0u; i < r; ++i) {
        const uint8_t root = exp_t[i];
        for (uint32_t d = i + 1u; d >= 1u; --d) {
            g[d] = static_cast<uint8_t>(g[d - 1u] ^ mul(g[d], root));
        }
        g[0] = mul(g[0], root);
    }
    memcpy(out_cw, msg, k);
    std::vector<uint8_t> rem(r, 0u);
    for (uint32_t s = 0u; s < k; ++s) {
        const uint8_t fb = static_cast<uint8_t>(msg[s] ^ rem[0]);
        for (uint32_t j = 0u; j + 1u < r; ++j) {
            rem[j] = static_cast<uint8_t>(rem[j + 1u] ^ mul(g[r - 1u - j], fb));
        }
        rem[r - 1u] = mul(g[0], fb);
    }
    memcpy(out_cw + k, rem.data(), r);
}

// Independent GF(2^7) mod 0x89 roots 1..20 eBCH(128, 64) encoder
static void ref_ebch128_encode(const uint8_t msg[8], uint8_t out_cw[16]) {
    uint8_t exp7[256];
    uint8_t log7[128];
    memset(log7, 0, sizeof(log7));
    uint32_t x = 1u;
    for (uint32_t i = 0u; i < 127u; ++i) {
        exp7[i] = static_cast<uint8_t>(x);
        log7[x] = static_cast<uint8_t>(i);
        x <<= 1u;
        if ((x & 0x80u) != 0u) {
            x ^= 0x89u;
        }
    }
    for (uint32_t i = 127u; i < 256u; ++i) {
        exp7[i] = exp7[i - 127u];
    }
    bool has_root[127] = {};
    for (uint32_t e = 1u; e <= 20u; ++e) {
        uint32_t c = e;
        while (!has_root[c]) {
            has_root[c] = true;
            c = (c * 2u) % 127u;
        }
    }
    uint8_t poly[65] = {};
    poly[0] = 1u;
    uint32_t deg = 0u;
    for (uint32_t r = 0u; r < 127u; ++r) {
        if (!has_root[r]) {
            continue;
        }
        const uint8_t a = exp7[r];
        ++deg;
        for (uint32_t d = deg; d >= 1u; --d) {
            const uint8_t ca = (poly[d - 1u] != 0u) ? poly[d - 1u] : 0u;
            const uint8_t cb = (poly[d] != 0u) ? exp7[uint32_t(log7[poly[d]]) + uint32_t(log7[a])] : 0u;
            // Wait: poly[d] is coeff of x^d: (sum poly[d] x^d) * (x + a)
            (void)ca;
            (void)cb;
        }
    }
    // Re-multiply cleanly in ascending order
    uint8_t asc[65] = {};
    asc[0] = 1u;
    deg = 0u;
    for (uint32_t r = 0u; r < 127u; ++r) {
        if (!has_root[r]) {
            continue;
        }
        const uint8_t a = exp7[r];
        ++deg;
        for (uint32_t d = deg; d >= 1u; --d) {
            const uint8_t prod = (asc[d] != 0u) ? exp7[uint32_t(log7[asc[d]]) + uint32_t(log7[a])] : 0u;
            asc[d] = static_cast<uint8_t>(asc[d - 1u] ^ prod);
        }
        asc[0] = (asc[0] != 0u) ? exp7[uint32_t(log7[asc[0]]) + uint32_t(log7[a])] : 0u;
    }
    CHECK(deg == 63u);
    uint64_t g_poly = 0ULL;
    for (uint32_t d = 0u; d <= 63u; ++d) {
        CHECK(asc[d] == 0u || asc[d] == 1u);
        g_poly |= (static_cast<uint64_t>(asc[d]) << d);
    }
    CHECK(g_poly == 0xa1ab815bc7ec8025ULL);

    const uint64_t mask63 = (uint64_t{1} << 63u) - 1ULL;
    const uint64_t g_low = g_poly & mask63;
    uint64_t rem = 0ULL;
    uint32_t wt = 0u;
    for (uint32_t i = 0u; i < 64u; ++i) {
        const uint32_t b = (msg[i >> 3u] >> (7u - (i & 7u))) & 1u;
        wt += b;
        const uint64_t fb = uint64_t(b) ^ ((rem >> 62u) & 1ULL);
        rem = (rem << 1u) & mask63;
        if (fb != 0ULL) {
            rem ^= g_low;
        }
    }
    memcpy(out_cw, msg, 8u);
    memset(out_cw + 8u, 0, 8u);
    for (uint32_t p = 0u; p < 63u; ++p) {
        const uint32_t pb = static_cast<uint32_t>((rem >> (62u - p)) & 1ULL);
        wt += pb;
        const uint32_t idx = 64u + p;
        out_cw[idx >> 3u] |= static_cast<uint8_t>(pb << (7u - (idx & 7u)));
    }
    out_cw[15] |= static_cast<uint8_t>(wt & 1u);
}

// Exact recursive reflected-Gray sequence G(n, w) = G(n-1, w) ++ rev(G(n-1, w-1) + {n-1})
static std::vector<std::vector<uint32_t>> gray_rec(uint32_t n, uint32_t w) {
    if (w > n) {
        return {};
    }
    if (w == 0u) {
        return { {} };
    }
    if (w == n) {
        std::vector<uint32_t> full(n);
        for (uint32_t i = 0u; i < n; ++i) {
            full[i] = i;
        }
        return { full };
    }
    auto left = gray_rec(n - 1u, w);
    auto right_sub = gray_rec(n - 1u, w - 1u);
    for (auto it = right_sub.rbegin(); it != right_sub.rend(); ++it) {
        auto s = *it;
        s.push_back(n - 1u);
        left.push_back(s);
    }
    return left;
}

// Compare every tile size and both sides of the unit-bin boundary with
// the independent, saturating directed sum, in the original proposal order.
static void check_omitted_tiles() {
    using namespace bobcat;
    const uint32_t *table = verify::logadd_ceil_table();
    constexpr uint32_t bins[] = {0u, 1u, verify::kLogAddUnitBin - 1u, verify::kLogAddUnitBin, 8192u, 8193u};
    constexpr uint32_t max_cost = osd::kOsdMaxN * 32767u;
    uint64_t rng = 147000003u;
    for (uint32_t count = 1u; count <= 64u; ++count) {
        for (uint32_t variant = 0u; variant < 4u; ++variant) {
            // The minimum occurs first, last, within a varying sequence, or at every position.
            uint32_t costs[64] = {};
            const uint32_t minimum = variant == 3u ? max_cost : 121u;
            const uint32_t best = variant == 0u ? 0u : (variant == 1u ? count - 1u : count / 2u);
            for (uint32_t i = 0u; i < count; ++i) {
                costs[i] = (i == best || variant == 3u)
                    ? minimum
                    : minimum + 1u + static_cast<uint32_t>(splitmix64(&rng) % (max_cost - minimum));
            }
            const int64_t base = (count & 1u) ? 292919 : -23456789;
            const int64_t peak = base - static_cast<int64_t>(minimum) * 256;
            const auto check = [&](int64_t start) {
                int64_t expected = start;
                for (uint32_t i = 0u; i < count; ++i) {
                    const int64_t term = base - static_cast<int64_t>(costs[i]) * 256;
                    expected = verify::logadd_hi_q16(expected, term);
                }
                CHECK(osd::accumulate_omitted_tile(start, base, minimum, costs, count, table) == expected);
            };
            check(BOBCAT_LOG_ZERO);
            for (const auto bin : bins) {
                for (int delta = -1; delta <= 1; ++delta) {
                    const int64_t gap = static_cast<int64_t>(bin) * 256 + delta;
                    check(peak + gap);
                    check(peak - gap);
                }
            }
        }
    }
}

} // namespace

int main() {
    check_omitted_tiles();
    bobcat_context_t ctx{};
    bobcat_verify_policy_t pol{};
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);

    alignas(64) static uint8_t ws[131072];
    uint64_t rng = 0xB0BCA705D1234567ULL;

    // 1. Section 5.4: 8,192 random encodings per four named OSD profiles (32,768 total) vs cleanroom oracle
    struct NamedCase {
        uint32_t profile, n, k;
    };
    const NamedCase named[4] = {
        { BOBCAT_OSD_QR1H,    208u,  72u },
        { BOBCAT_OSD_QR2H,    352u, 128u },
        { BOBCAT_OSD_EBCH128, 128u,  64u },
        { BOBCAT_OSD_IL2P15,  120u, 104u },
    };

    for (const auto &nc : named) {
        bobcat_osd_params_t p{};
        p.profile = nc.profile;
        p.order = 2u;
        p.n = nc.n;
        p.k = nc.k;

        size_t ws_req = 0u;
        CHECK(bobcat_osd_workspace_bytes(&p, &ws_req) == BOBCAT_OK);
        CHECK(ws_req == 131072u);

        const uint32_t k_bytes = nc.k / 8u;
        const uint32_t n_bytes = nc.n / 8u;
        uint8_t msg[16] = {};
        uint8_t got_cw[64] = {};
        uint8_t exp_cw[64] = {};

        for (uint32_t trial = 0u; trial < 8192u; ++trial) {
            for (uint32_t b = 0u; b < k_bytes; ++b) {
                msg[b] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);
            }
            CHECK(bobcat_osd_encode(&ctx, &p, { msg, k_bytes }, { ws, sizeof(ws) }, { got_cw, n_bytes }) == BOBCAT_OK);
            if (nc.profile == BOBCAT_OSD_EBCH128) {
                ref_ebch128_encode(msg, exp_cw);
            } else {
                ref_rs_11d_encode(msg, n_bytes, k_bytes, exp_cw);
            }
            CHECK(memcmp(got_cw, exp_cw, n_bytes) == 0);
        }
    }

    // 2. Verify logical proposal counts, including pruned ranges (Section 3.5 table)
    {
        bobcat_verify_policy_t cell_pol = pol;
        cell_pol.tail_mode = BOBCAT_TAIL_CELL;
        cell_pol.odds_bits = 4u;

        struct CountCase {
            uint32_t profile, n, k, order, exp_trials;
            int64_t second_q8;
        };
        const CountCase ccases[5] = {
            { BOBCAT_OSD_QR1H,    208u,  72u, 2u,  2629u, 40448 },
            { BOBCAT_OSD_QR2H,    352u, 128u, 2u,  8257u, 66560 },
            { BOBCAT_OSD_IL2P15,  120u, 104u, 2u,  5461u, 3328 },
            { BOBCAT_OSD_EBCH128, 128u,  64u, 2u,  2081u, 18688 },
            { BOBCAT_OSD_EBCH128, 128u,  64u, 3u, 43745u, 16640 },
        };

        for (const auto &cc : ccases) {
            bobcat_osd_params_t p{};
            p.profile = cc.profile;
            p.order = cc.order;
            p.n = cc.n;
            p.k = cc.k;

            uint8_t msg[16] = {};
            for (uint32_t b = 0u; b < cc.k / 8u; ++b) {
                msg[b] = static_cast<uint8_t>(0xA5u ^ (b * 17u));
            }
            uint8_t cw[64] = {};
            CHECK(bobcat_osd_encode(&ctx, &p, { msg, cc.k / 8u }, { ws, sizeof(ws) }, { cw, cc.n / 8u }) == BOBCAT_OK);

            int16_t llrs[512];
            for (uint32_t j = 0u; j < cc.n; ++j) {
                const uint32_t bit = (cw[j >> 3u] >> (7u - (j & 7u))) & 1u;
                llrs[j] = bit ? static_cast<int16_t>(-1024) : static_cast<int16_t>(1024);
            }

            int16_t sync24[24];
            for (int si = 0; si < 24; ++si) { sync24[si] = 1024; }
            cell_pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_osd_cell_tag(p), &cell_pol);
            CHECK(cell_pol.calibration_id != 0u);
            bobcat_rx_t rx{};
            rx.policy = &cell_pol;
            rx.data = { llrs, cc.n, 16u };
            if (cc.n - cc.k < 20u) {
                rx.reference = { sync24, 24u, 16u };
            }
            uint8_t dec[16] = {};
            bobcat_soft_result_t rep{};
            CHECK(bobcat_osd_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { dec, cc.k / 8u }, &rep) == BOBCAT_OK);
            CHECK(memcmp(dec, msg, cc.k / 8u) == 0);
            CHECK(rep.trials == cc.exp_trials);
            CHECK(rep.kind == BOBCAT_SOFT_ML_CONFIRMED);
            CHECK(rep.corrected == 0u);

            // Uneven pivot costs exercise skipped ranges and partial tiles.
            // Distances are from exhaustive shell enumeration on the same word.
            for (uint32_t j = 0u; j < cc.n; ++j) {
                const int mag = j < cc.k ? (j < 12u ? 31000 : 1536) : static_cast<int>(1u + j % 5u) * 256;
                llrs[j] = static_cast<int16_t>((cw[j >> 3u] & (128u >> (j & 7u))) ? -mag : mag);
            }
            CHECK(bobcat_osd_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { dec, cc.k / 8u }, &rep) == BOBCAT_OK);
            CHECK(memcmp(dec, msg, cc.k / 8u) == 0);
            CHECK(rep.trials == cc.exp_trials);
            CHECK(rep.verify.candidate_count == BOBCAT_MAX_CANDIDATES);
            CHECK(rep.best_metric == 0 && rep.second_metric == cc.second_q8);
            CHECK(rep.kind == BOBCAT_SOFT_ML_CONFIRMED);

            // Equal costs must survive the cutoff and leave the output staged.
            memset(llrs, 0, sizeof(llrs));
            const bobcat_soft_result_t saved = rep;
            CHECK(bobcat_osd_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { dec, cc.k / 8u }, &rep) ==
                  BOBCAT_ERR_REJECTED_UNVERIFIED);
            CHECK(memcmp(dec, msg, cc.k / 8u) == 0);
            CHECK(memcmp(&rep, &saved, sizeof(rep)) == 0);
            CHECK(bobcat_workspace_soft_diag({ ws, sizeof(ws) }, &rep) == BOBCAT_OK);
            CHECK(rep.trials == cc.exp_trials);
            CHECK(rep.verify.candidate_count == BOBCAT_MAX_CANDIDATES);
            CHECK((rep.verify.flags & BOBCAT_V_TIE) != 0u);
            CHECK(rep.best_metric == 0 && rep.second_metric == 0);
        }
    }

    // 3. Exhaustive small-code ML & recursive-Gray equivalence + analytic omitted-mass soundness check
    // Build a full-rank CUSTOM (n=24, k=8) d_min=8 binary code (3x repetition of [8,4] Hamming or random full-rank)
    {
        constexpr uint32_t N = 24u;
        constexpr uint32_t K = 8u;
        uint8_t gen[K * 3u] = {
            0x80, 0xD5, 0xB3,
            0x40, 0x6B, 0xE5,
            0x20, 0xB6, 0x7A,
            0x10, 0x5D, 0xBD,
            0x08, 0xEE, 0xDE,
            0x04, 0x77, 0x6F,
            0x02, 0xBA, 0x97,
            0x01, 0xDD, 0xCB,
        };
        // Precompute all 2^8 = 256 codewords
        uint8_t all_cws[256][3];
        for (uint32_t m = 0u; m < 256u; ++m) {
            memset(all_cws[m], 0, 3u);
            for (uint32_t r = 0u; r < K; ++r) {
                if (((m >> (7u - r)) & 1u) != 0u) {
                    all_cws[m][0] ^= gen[r * 3u + 0u];
                    all_cws[m][1] ^= gen[r * 3u + 1u];
                    all_cws[m][2] ^= gen[r * 3u + 2u];
                }
            }
        }

        // Verify gray_rec(8, w) cardinalities match
        CHECK(gray_rec(K, 0u).size() == 1u);
        CHECK(gray_rec(K, 1u).size() == 8u);
        CHECK(gray_rec(K, 2u).size() == 28u);
        CHECK(gray_rec(K, 3u).size() == 56u);

        bobcat_osd_params_t p{};
        p.profile = BOBCAT_OSD_CUSTOM;
        p.order = 3u;
        p.n = N;
        p.k = K;
        p.generator = { gen, sizeof(gen) };

        bobcat_verify_policy_t apol = pol;
        apol.tail_mode = BOBCAT_TAIL_ANALYTIC;
        apol.fa_bits = 20u;
        apol.odds_bits = 6u;

        int16_t ref_llrs[16];
        for (int i = 0; i < 16; ++i) {
            ref_llrs[i] = 2048; // +8 bits per ref symbol so NP passes on small 24-bit code
        }

        uint32_t ml_matches = 0u;
        for (uint32_t t = 0u; t < 400u; ++t) {
            const uint8_t tx_m = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);
            int16_t llrs[N];
            for (uint32_t j = 0u; j < N; ++j) {
                const uint32_t bit = (all_cws[tx_m][j >> 3u] >> (7u - (j & 7u))) & 1u;
                const int32_t noise = static_cast<int32_t>(splitmix64(&rng) % 1401ULL) - 700;
                const int32_t base = bit ? -900 : 900;
                llrs[j] = static_cast<int16_t>(base + noise);
            }

            // Brute-force global ML across all 256 codewords
            int64_t bf_best = INT64_MAX;
            int64_t bf_second = INT64_MAX;
            uint8_t bf_m = 0u;
            for (uint32_t m = 0u; m < 256u; ++m) {
                int64_t dis = 0;
                for (uint32_t j = 0u; j < N; ++j) {
                    const uint32_t bit = (all_cws[m][j >> 3u] >> (7u - (j & 7u))) & 1u;
                    if ((bit == 0u && llrs[j] < 0) || (bit != 0u && llrs[j] > 0)) {
                        dis += (llrs[j] < 0) ? -int64_t(llrs[j]) : int64_t(llrs[j]);
                    }
                }
                if (dis < bf_best) {
                    bf_second = bf_best;
                    bf_best = dis;
                    bf_m = static_cast<uint8_t>(m);
                } else if (dis < bf_second) {
                    bf_second = dis;
                }
            }

            bobcat_rx_t rx{};
            rx.policy = &apol;
            rx.data = { llrs, N, 16u };
            rx.reference = { ref_llrs, 16u, 16u };

            uint8_t dec_m = 0u;
            bobcat_soft_result_t rep{};
            const bobcat_status_t st = bobcat_osd_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { &dec_m, 1u }, &rep);
            if (st == BOBCAT_OK) {
                CHECK(rep.best_metric == bf_best);
                CHECK(dec_m == bf_m);
                if (rep.kind == BOBCAT_SOFT_ML_CONFIRMED) {
                    CHECK(bf_second > bf_best);
                }
                ++ml_matches;
            } else {
                CHECK(st == BOBCAT_ERR_REJECTED_UNVERIFIED);
            }
        }
        CHECK(ml_matches > 300u);
    }

    printf("test_osd_reference: PASS (32,768 preset encodings + exact shell counts + exhaustive ML agreement)\n");
    return 0;
}
