/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Multi-hypothesis short-code batch, coset/polarity, LLR stacker & encoder symmetry tests
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/dispatch.hpp"
#include "golay/internal.hpp"
#include "verify/internal.hpp"
#include "../verify/prng_sha256.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>
#if defined(__linux__) || defined(__APPLE__)
#include <sys/mman.h>
#include <unistd.h>
#endif

#if defined(__unix__) || defined(__APPLE__)
#include <sys/mman.h>
#include <unistd.h>
#define BOBCAT_HAS_MPROTECT 1
#else
#define BOBCAT_HAS_MPROTECT 0
#endif

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            return 1;                                                             \
        }                                                                         \
    } while (0)

namespace {

static uint32_t popcount24(const uint8_t cw[3]) noexcept {
    const uint32_t v = (static_cast<uint32_t>(cw[0]) << 16u) |
                       (static_cast<uint32_t>(cw[1]) << 8u) |
                       static_cast<uint32_t>(cw[2]);
    return static_cast<uint32_t>(__builtin_popcount(v));
}

static uint32_t max_run24(const uint8_t cw[3]) noexcept {
    uint32_t best = 1u;
    uint32_t cur = 1u;
    uint32_t prev = (cw[0] >> 7u) & 1u;
    for (uint32_t i = 1u; i < 24u; ++i) {
        const uint32_t b = (cw[i >> 3u] >> (7u - (i & 7u))) & 1u;
        if (b == prev) {
            ++cur;
            if (cur > best) {
                best = cur;
            }
        } else {
            prev = b;
            cur = 1u;
        }
    }
    return best;
}

static void bits_to_llr_i16(const uint8_t *packed, uint32_t n_bits, int16_t mag, int16_t *out) noexcept {
    for (uint32_t i = 0u; i < n_bits; ++i) {
        const uint32_t b = (packed[i >> 3u] >> (7u - (i & 7u))) & 1u;
        out[i] = (b != 0u) ? static_cast<int16_t>(-mag) : mag;
    }
}

static void bits_to_llr_i8(const uint8_t *packed, uint32_t n_bits, int8_t mag, int8_t *out) noexcept {
    for (uint32_t i = 0u; i < n_bits; ++i) {
        const uint32_t b = (packed[i >> 3u] >> (7u - (i & 7u))) & 1u;
        out[i] = (b != 0u) ? static_cast<int8_t>(-mag) : mag;
    }
}

struct GaussQ3Lut {
    int8_t q3[65536];

    bool init(const bobcat_context_t *ctx, const bobcat_verify_policy_t &pol, double sigma) noexcept {
        const double scale = sigma * std::sqrt(2.0);
        std::vector<int16_t> q12_table(65536, 0);
        for (uint32_t u = 0u; u < 32768u; ++u) {
            const long double target = (static_cast<long double>(u) + 0.5L) / 32768.0L;
            long double lo = 0.0L;
            long double hi = 12.0L * static_cast<long double>(sigma);
            for (int iter = 0; iter < 64; ++iter) {
                const long double mid = 0.5L * (lo + hi);
                if (std::erfl(mid / static_cast<long double>(scale)) < target) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            const double val = static_cast<double>(0.5L * (lo + hi));
            int16_t q12 = bobcat::test_util::round_q12_clamped(val);
            if (q12 < 0) {
                q12 = 0;
            }
            q12_table[u] = q12;
            q12_table[u | 0x8000u] = static_cast<int16_t>(-q12);
        }
        const bobcat_channel_model_t ch_lut{ (pol.tail_mode == BOBCAT_TAIL_CELL) ? bobcat::verify::matched_sigma2_q20(pol.es_n0_q20) : 524288u };
        return bobcat_quantize(ctx, &ch_lut, { q12_table.data(), 32768u * sizeof(int16_t) }, 8u, { q3, 32768u }) == BOBCAT_OK &&
               bobcat_quantize(ctx, &ch_lut, { q12_table.data() + 32768u, 32768u * sizeof(int16_t) }, 8u, { q3 + 32768u, 32768u }) == BOBCAT_OK;
    }
};

static inline void draw_pure_noise_q3(
    bobcat::test_util::SplitMix64 &rng,
    const GaussQ3Lut &lut,
    int8_t *dst_q3,
    size_t count) noexcept {
    size_t i = 0u;
    while (i + 4u <= count) {
        const uint64_t r = rng.next();
        dst_q3[i + 0u] = lut.q3[r & 0xFFFFULL];
        dst_q3[i + 1u] = lut.q3[(r >> 16u) & 0xFFFFULL];
        dst_q3[i + 2u] = lut.q3[(r >> 32u) & 0xFFFFULL];
        dst_q3[i + 3u] = lut.q3[(r >> 48u) & 0xFFFFULL];
        i += 4u;
    }
    if (i < count) {
        uint64_t r = rng.next();
        for (; i < count; ++i) {
            dst_q3[i] = lut.q3[r & 0xFFFFULL];
            r >>= 16u;
        }
    }
}

} // namespace

static volatile uint64_t g_optical_bench_sink = 0ULL;

int main(int argc, char **argv) {
    bool cli_smoke = false;
    bool cli_cert = false;
    bool cli_bench = false;
    uint64_t cli_trials = 0ULL;
    for (int ai = 1; ai < argc; ++ai) {
        if (argv[ai] == nullptr) continue;
        if (std::strcmp(argv[ai], "--smoke") == 0) {
            cli_smoke = true;
        } else if (std::strcmp(argv[ai], "--cert") == 0) {
            cli_cert = true;
        } else if (std::strcmp(argv[ai], "--bench") == 0) {
            cli_bench = true;
        } else if (argv[ai][0] >= '0' && argv[ai][0] <= '9') {
            cli_trials = static_cast<uint64_t>(std::strtoull(argv[ai], nullptr, 10));
        } else {
            std::fprintf(stderr, "Unknown argument: %s\n", argv[ai]);
            return 2;
        }
    }
    if (cli_smoke && cli_cert) {
        std::fprintf(stderr, "Cannot specify both --smoke and --cert\n");
        return 2;
    }
    static const bobcat_isa_t kAllIsas[8] = {
        BOBCAT_ISA_AUTO,
        BOBCAT_ISA_SCALAR,
        BOBCAT_ISA_SSSE3,
        BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX2_GFNI,
        BOBCAT_ISA_AVX512,
        BOBCAT_ISA_AVX512_GFNI,
        BOBCAT_ISA_NEON,
    };

    std::vector<bobcat_context_t> active_ctxs;
    bobcat_context_t scalar_ctx{};
    CHECK(bobcat_context_init(&scalar_ctx, BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);

    for (bobcat_isa_t isa : kAllIsas) {
        bobcat_context_t c{};
        const bobcat_status_t st = bobcat_context_init(&c, isa, 0u);
        if (isa == BOBCAT_ISA_AUTO || bobcat::is_isa_supported(isa)) {
            CHECK(st == BOBCAT_OK);
            active_ctxs.push_back(c);
        } else {
            CHECK(st == BOBCAT_ERR_UNSUPPORTED_ISA);
        }
    }
    CHECK(active_ctxs.size() >= 2u);
    const bobcat_context_t &auto_ctx = active_ctxs[0];

    std::vector<uint8_t> ws_a(bobcat::golay::kGolayShortWorkspaceBytes + 64u, 0u);
    std::vector<uint8_t> ws_b(bobcat::golay::kGolayShortWorkspaceBytes + 64u, 0u);
    uint8_t *ws64_a = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(ws_a.data()) + 63u) & ~uintptr_t{63u});
    uint8_t *ws64_b = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(ws_b.data()) + 63u) & ~uintptr_t{63u});
    const bobcat_rw_t ws_span_a = { ws64_a, bobcat::golay::kGolayShortWorkspaceBytes };
    const bobcat_rw_t ws_span_b = { ws64_b, bobcat::golay::kGolayShortWorkspaceBytes };

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.fa_bits = 20u;
    pol.odds_bits = 6u;
    pol.looks = 1u;

    int16_t ref16[32];
    int8_t ref8[32];
    for (size_t i = 0u; i < 32u; ++i) {
        ref16[i] = 2048;
        ref8[i] = 96;
    }

    // -----------------------------------------------------------------------
    // Suite 1: Exhaustive 4,096/4,096 Golay(24,12) balanced coset proof
    //          + 2,048/2,048 canonical half-space +-LLR polarity recovery
    // -----------------------------------------------------------------------
    {
        bobcat_golay_short_params_t gp_full{};
        gp_full.profile = BOBCAT_SHORT_M17;
        gp_full.algorithm = BOBCAT_SHORT_ML;
        gp_full.coset_mask = BOBCAT_GOLAY24_COSET_BALANCED;

        uint32_t min_wt = 24u, max_wt = 0u, worst_run = 0u;
        for (uint32_t m = 0u; m < 4096u; ++m) {
            const uint8_t msg[2] = {
                static_cast<uint8_t>((m >> 4u) & 0xFFu),
                static_cast<uint8_t>((m & 0xFu) << 4u)
            };
            uint8_t cw[3] = { 0u, 0u, 0u };
            CHECK(bobcat_golay_short_encode(&auto_ctx, &gp_full, { msg, 2u }, ws_span_a, { cw, 3u }) == BOBCAT_OK);
            const uint32_t wt = popcount24(cw);
            const uint32_t rl = max_run24(cw);
            if (wt < min_wt) min_wt = wt;
            if (wt > max_wt) max_wt = wt;
            if (rl > worst_run) worst_run = rl;

            uint8_t dec_hard[2] = { 0u, 0u };
            bobcat_hard_result_t hrep{};
            CHECK(bobcat_golay_short_decode(&auto_ctx, &gp_full, { cw, 3u }, ws_span_a, { dec_hard, 2u }, &hrep) == BOBCAT_OK);
            CHECK(std::memcmp(dec_hard, msg, 2u) == 0);
        }
        CHECK(min_wt == 4u && max_wt == 20u && worst_run <= 14u);

        bobcat_golay_short_params_t gp_half = gp_full;
        gp_half.flags = BOBCAT_SHORT_FLAG_POLARITY_INVARIANT | BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE;

        for (uint32_t m = 0u; m < 4096u; ++m) {
            const uint8_t msg[2] = {
                static_cast<uint8_t>((m >> 4u) & 0xFFu),
                static_cast<uint8_t>((m & 0xFu) << 4u)
            };
            uint8_t cw[3] = { 0u, 0u, 0u };
            const bobcat_status_t est = bobcat_golay_short_encode(
                &auto_ctx, &gp_half, { msg, 2u }, ws_span_a, { cw, 3u });
            if (m >= 2048u) {
                CHECK(est == BOBCAT_ERR_INVALID_ARG);
                continue;
            }
            CHECK(est == BOBCAT_OK);

            // Both +LLR (sign=0) and -LLR (sign=1) with 2 bit errors MUST recover exact msg!
            for (uint32_t inv = 0u; inv <= 1u; ++inv) {
                int16_t llr[24];
                bits_to_llr_i16(cw, 24u, 2048, llr);
                if (inv != 0u) {
                    for (uint32_t i = 0u; i < 24u; ++i) {
                        llr[i] = static_cast<int16_t>(-llr[i]);
                    }
                }
                llr[(m + 3u) % 24u] = static_cast<int16_t>(-llr[(m + 3u) % 24u] / 8);
                llr[(m + 14u) % 24u] = static_cast<int16_t>(-llr[(m + 14u) % 24u] / 8);

                const bobcat_rx_t rx = { &pol, { llr, 24u, 16u }, { ref16, 32u, 16u } };
                uint8_t out_s[2] = { 0u, 0u };
                bobcat_soft_result_t srep{};
                CHECK(bobcat_golay_short_decode_soft(
                    &auto_ctx, &gp_half, &rx, ws_span_a, { out_s, 2u }, &srep) == BOBCAT_OK);
                CHECK(srep.verify.accepted == 1u && std::memcmp(out_s, msg, 2u) == 0);
                CHECK(((srep.verify.flags & BOBCAT_V_POLARITY_FLIPPED) != 0u) == (inv != 0u));

                uint8_t out_b[2] = { 0u, 0u };
                bobcat_short_batch_result_t brep{};
                CHECK(bobcat_short_decode_batch(
                    &auto_ctx, &gp_half, &rx, 1u, ws_span_a, { out_b, 2u }, &brep, nullptr, 0u) == BOBCAT_OK);
                CHECK(brep.verify.accepted == 1u && std::memcmp(out_b, msg, 2u) == 0);
                CHECK(brep.polarity_flipped == inv);
                CHECK(brep.hypothesis_index == 0u);
                CHECK(brep.effective_looks == 2u);
            }
        }
    }

    // -----------------------------------------------------------------------
    // Suite 2: Exhaustive all-0, all-1, and glare-erased DC rejection with
    //          mprotect(PROT_READ) VTC output/report/look_reports non-mutation!
    // -----------------------------------------------------------------------
    {
        bobcat_golay_short_params_t gp{};
        gp.profile = BOBCAT_SHORT_M17;
        gp.algorithm = BOBCAT_SHORT_ML;
        gp.flags = BOBCAT_SHORT_FLAG_POLARITY_INVARIANT | BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE;
        gp.coset_mask = BOBCAT_GOLAY24_COSET_BALANCED;

        // Hard all-0 and all-1 DC bytes have minimum distance >= 4 from balanced Golay coset -> UNCORRECTABLE!
        const uint8_t dc0[3] = { 0x00u, 0x00u, 0x00u };
        const uint8_t dc1[3] = { 0xFFu, 0xFFu, 0xFFu };
        uint8_t sentinel2[2] = { 0xEEu, 0xEEu };
        bobcat_hard_result_t hrep{};
        std::memset(&hrep, 0xEE, sizeof(hrep));
        CHECK(bobcat_golay_short_decode(&auto_ctx, &gp, { dc0, 3u }, ws_span_a, { sentinel2, 2u }, &hrep) == BOBCAT_ERR_UNCORRECTABLE);
        CHECK(bobcat_golay_short_decode(&auto_ctx, &gp, { dc1, 3u }, ws_span_a, { sentinel2, 2u }, &hrep) == BOBCAT_ERR_UNCORRECTABLE);
        CHECK(sentinel2[0] == 0xEEu && sentinel2[1] == 0xEEu);

        // Soft all-0, all-+max, all--max across 129 looks on mprotect(PROT_READ) output pages!
        constexpr size_t kLooks = 129u;
        std::vector<int8_t> dc_sweeps[3] = {
            std::vector<int8_t>(kLooks * 24u, 0),
            std::vector<int8_t>(kLooks * 24u, 127),
            std::vector<int8_t>(kLooks * 24u, -127),
        };

#if BOBCAT_HAS_MPROTECT
        const long ps = sysconf(_SC_PAGESIZE);
        CHECK(ps > 0);
        const size_t page_sz = static_cast<size_t>(ps);
        constexpr size_t kLooksOffset = 256u;
        const size_t bytes = kLooksOffset + kLooks * sizeof(bobcat_short_look_t);
        const size_t map_bytes = ((bytes + page_sz - 1u) / page_sz) * page_sz;
        void *ro_mem = mmap(nullptr, map_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(ro_mem != MAP_FAILED);
        std::memset(ro_mem, 0xDD, map_bytes);
        CHECK(mprotect(ro_mem, map_bytes, PROT_READ) == 0);

        uint8_t *ro_data = static_cast<uint8_t *>(ro_mem);
        auto *ro_brep = reinterpret_cast<bobcat_short_batch_result_t *>(ro_data + 64u);
        auto *ro_looks = reinterpret_cast<bobcat_short_look_t *>(ro_data + kLooksOffset);

        for (const auto &sw : dc_sweeps) {
            const bobcat_rx_t rx = { &pol, { sw.data(), sw.size(), 8u }, { ref8, 32u, 8u } };
            const bobcat_status_t st = bobcat_short_decode_batch(
                &auto_ctx, &gp, &rx, kLooks, ws_span_a, { ro_data, 2u }, ro_brep, ro_looks, kLooks);
            CHECK(st == BOBCAT_ERR_REJECTED_UNVERIFIED);
        }
        CHECK(munmap(ro_mem, map_bytes) == 0);
#endif
    }

    // -----------------------------------------------------------------------
    // Suite 3: All 10 short profiles (Class A & Class B) coset + +-LLR
    //          129-look & 512-look batch sweeps + cross-ISA bit-exact parity
    // -----------------------------------------------------------------------
    {
        static const uint8_t kLegalDuids[7] = { 0u, 3u, 5u, 7u, 10u, 12u, 15u };
        for (uint32_t prof = 1u; prof <= 10u; ++prof) {
            bobcat::golay::ProfileGeometry geom{};
            CHECK(bobcat::golay::get_profile_geometry(prof, &geom));

            const uint64_t mask_bits = (geom.obs_bits == 64u)
                ? ~uint64_t{0}
                : ((uint64_t{1} << geom.obs_bits) - 1u);

            for (uint32_t tc = 0u; tc < 8u; ++tc) {
                bobcat::test_util::SplitMix64 rng(0x9E3779B97F4A7C15ULL ^ (static_cast<uint64_t>(prof) << 16u) ^ tc);
                bobcat_golay_short_params_t gp{};
                gp.profile = prof;
                gp.algorithm = ((prof == BOBCAT_SHORT_POCSAG31 || prof == BOBCAT_SHORT_POCSAG32) && (tc & 1u) != 0u)
                    ? BOBCAT_SHORT_CHASE
                    : BOBCAT_SHORT_ML;
                gp.uap = (prof == BOBCAT_SHORT_BT_HEC) ? 0x47u : 0u;
                gp.flags = BOBCAT_SHORT_FLAG_POLARITY_INVARIANT |
                           ((prof == BOBCAT_SHORT_TC63 && (tc & 1u) != 0u) ? static_cast<uint32_t>(BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER) : 0u);
                const uint64_t eff_mask_bits = (prof == BOBCAT_SHORT_TC63 && (gp.flags & BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER) != 0u)
                    ? ((uint64_t{1} << 63u) - 1u)
                    : mask_bits;
                gp.coset_mask = (prof == BOBCAT_SHORT_M17 && tc == 0u)
                        ? BOBCAT_GOLAY24_COSET_BALANCED
                        : (rng.next() & eff_mask_bits);

                uint8_t msg[8]{};
                if (prof == BOBCAT_SHORT_P25_NID) {
                    const uint16_t nac = static_cast<uint16_t>(rng.next() & 0x0FFFu);
                    const uint16_t nid = static_cast<uint16_t>((nac << 4u) | kLegalDuids[tc % 7u]);
                    msg[0] = static_cast<uint8_t>(nid >> 8u);
                    msg[1] = static_cast<uint8_t>(nid & 0xFFu);
                } else if (prof == BOBCAT_SHORT_QR_VERSION) {
                    const uint8_t ver = static_cast<uint8_t>(7u + (tc * 4u) % 34u);
                    msg[0] = static_cast<uint8_t>(ver << 2u);
                } else {
                    for (uint32_t b = 0u; b < geom.data_bytes; ++b) {
                        msg[b] = static_cast<uint8_t>(rng.next() & 0xFFULL);
                    }
                    const uint32_t rem = geom.data_bits & 7u;
                    if (rem != 0u) {
                        msg[geom.data_bytes - 1u] = static_cast<uint8_t>(
                            msg[geom.data_bytes - 1u] & (0xFFu << (8u - rem)));
                    }
                    // Class A canonical half-space requires MSB == 0
                    if (prof == BOBCAT_SHORT_M17 || prof == BOBCAT_SHORT_POCSAG31 ||
                        prof == BOBCAT_SHORT_POCSAG32 || prof == BOBCAT_SHORT_QR_FORMAT) {
                        msg[0] = static_cast<uint8_t>(msg[0] & 0x7Fu);
                    }
                }

                uint8_t cw_ref[8]{};
                CHECK(bobcat_golay_short_encode(
                    &scalar_ctx, &gp, { msg, geom.data_bytes }, ws_span_a, { cw_ref, geom.obs_bytes }) == BOBCAT_OK);

                const bool low_red =
                    (prof == BOBCAT_SHORT_BT15 || prof == BOBCAT_SHORT_TC63 || prof == BOBCAT_SHORT_DMR_QR16);
                const size_t n_looks = (prof == BOBCAT_SHORT_M17 && tc == 0u) ? 512u
                                     : ((prof == BOBCAT_SHORT_M17 && tc == 1u) ? 129u
                                     : 17u);
                const size_t win_idx = (tc * 37u + 5u) % n_looks;
                const bool flip_pol = ((tc & 2u) != 0u);

                // Deterministic distance-2 perturbation from cw_ref for non-winning background looks
                std::vector<int16_t> sweep(n_looks * geom.obs_bits, 0);
                for (size_t s = 0u; s < n_looks; ++s) {
                    int16_t *dst = sweep.data() + s * geom.obs_bits;
                    if (s == win_idx) {
                        bits_to_llr_i16(cw_ref, geom.obs_bits, low_red ? 3600 : 2600, dst);
                        if (flip_pol) {
                            for (uint32_t j = 0u; j < geom.obs_bits; ++j) {
                                dst[j] = static_cast<int16_t>(-dst[j]);
                            }
                        }
                        dst[tc % geom.obs_bits] = static_cast<int16_t>(-dst[tc % geom.obs_bits] / (low_red ? 16 : 8));
                    } else if (n_looks == 512u) {
                        // 511 near-erased windows: exact Bayes posterior log-odds for M17 is ~2.8 bits
                        for (uint32_t j = 0u; j < geom.obs_bits; ++j) {
                            dst[j] = static_cast<int16_t>((static_cast<int>((s * 13u + j * 7u) % 9u) - 4) * 32);
                        }
                    } else {
                        // Syndrome-failing background vector (flip 2 distinct bits of cw_ref)
                        uint8_t bg_wire[8]{};
                        std::memcpy(bg_wire, cw_ref, geom.obs_bytes);
                        const uint32_t eff_b = (prof == BOBCAT_SHORT_TC63 && gp.uap != 0u) ? 63u : geom.obs_bits;
                        const uint32_t f0 = static_cast<uint32_t>((s * 5u + 1u) % eff_b);
                        const uint32_t f1 = static_cast<uint32_t>((f0 + 1u + (s % (eff_b - 2u))) % eff_b);
                        bg_wire[f0 >> 3u] ^= static_cast<uint8_t>(1u << (7u - (f0 & 7u)));
                        bg_wire[f1 >> 3u] ^= static_cast<uint8_t>(1u << (7u - (f1 & 7u)));
                        bits_to_llr_i16(bg_wire, geom.obs_bits, low_red ? 2800 : 2400, dst);
                    }
                }

                bobcat_verify_policy_t bpol = pol;
                bpol.odds_bits = (n_looks > 64u) ? 1u : 4u;
                const bobcat_rx_t rx = {
                    &bpol,
                    { sweep.data(), sweep.size(), 16u },
                    { ref16, 32u, 16u }
                };

                uint8_t out_sc[8]{};
                bobcat_short_batch_result_t rep_sc{};
                std::vector<bobcat_short_look_t> looks_sc(n_looks);
                const bobcat_status_t st_sc = bobcat_short_decode_batch(
                    &scalar_ctx, &gp, &rx, n_looks, ws_span_a,
                    { out_sc, geom.data_bytes }, &rep_sc, looks_sc.data(), n_looks);
                CHECK(st_sc == BOBCAT_OK);
                CHECK(rep_sc.verify.accepted == 1u);
                CHECK(std::memcmp(out_sc, msg, geom.data_bytes) == 0);
                CHECK(rep_sc.hypothesis_index == win_idx);
                CHECK(rep_sc.polarity_flipped == (flip_pol ? 1u : 0u));

                for (const bobcat_context_t &c : active_ctxs) {
                    uint8_t cw_c[8]{};
                    CHECK(bobcat_golay_short_encode(
                        &c, &gp, { msg, geom.data_bytes }, ws_span_b, { cw_c, geom.obs_bytes }) == BOBCAT_OK);
                    CHECK(std::memcmp(cw_c, cw_ref, geom.obs_bytes) == 0);

                    uint8_t out_c[8]{};
                    bobcat_short_batch_result_t rep_c{};
                    std::vector<bobcat_short_look_t> looks_c(n_looks);
                    const bobcat_status_t st_c = bobcat_short_decode_batch(
                        &c, &gp, &rx, n_looks, ws_span_b,
                        { out_c, geom.data_bytes }, &rep_c, looks_c.data(), n_looks);
                    CHECK(st_c == st_sc);
                    CHECK(std::memcmp(out_c, out_sc, geom.data_bytes) == 0);
                    CHECK(std::memcmp(&rep_c, &rep_sc, sizeof(rep_sc)) == 0);
                    CHECK(std::memcmp(looks_c.data(), looks_sc.data(), n_looks * sizeof(bobcat_short_look_t)) == 0);
                }
            }
        }
    }

    // -----------------------------------------------------------------------
    // Suite 4: Exhaustive cross-ISA bit-exact bobcat_llr_accumulate &
    //          bobcat_llr_finalize_i8 across edge values & lengths 1..1024
    // -----------------------------------------------------------------------
    {
        static const uint16_t kWeights[6] = { 0u, 1u, 7u, 255u, 1024u, 65535u };
        for (size_t len = 1u; len <= 1024u; len += (len < 130u ? 1u : 19u)) {
            bobcat::test_util::SplitMix64 rng(0xD1B54A32D192ED03ULL ^ len);
            std::vector<int16_t> init_acc(len);
            std::vector<int8_t> frm(len);
            std::vector<uint8_t> mask(len);
            for (size_t i = 0u; i < len; ++i) {
                const uint64_t r = rng.next();
                if (i == 0u) {
                    init_acc[i] = 32760; frm[i] = 127; mask[i] = 0u;
                } else if (i == 1u) {
                    init_acc[i] = -32760; frm[i] = -128; mask[i] = 0u;
                } else if (i == 2u) {
                    init_acc[i] = 0; frm[i] = -128; mask[i] = 0u;
                } else if (i == 3u) {
                    init_acc[i] = 1234; frm[i] = 127; mask[i] = 255u;
                } else {
                    init_acc[i] = static_cast<int16_t>(static_cast<int32_t>(r & 0xFFFFULL) - 32768);
                    if (init_acc[i] == -32768) init_acc[i] = -32767;
                    frm[i] = static_cast<int8_t>((r >> 16u) & 0xFFULL);
                    mask[i] = (((r >> 24u) & 7ULL) == 0ULL) ? static_cast<uint8_t>(1u + ((r >> 27u) & 0xFEULL)) : 0u;
                }
            }

            for (uint16_t w : kWeights) {
                for (int use_mask = 0; use_mask <= 1; ++use_mask) {
                    std::vector<int16_t> ref_acc = init_acc;
                    std::vector<int8_t> ref_fin(len, 0);
                    CHECK(bobcat_llr_accumulate(
                        &scalar_ctx, ref_acc.data(), frm.data(),
                        use_mask ? mask.data() : nullptr, len, w) == BOBCAT_OK);
                    CHECK(bobcat_llr_finalize_i8(&scalar_ctx, ref_acc.data(), ref_fin.data(), len) == BOBCAT_OK);

                    for (size_t i = 0u; i < len; ++i) {
                        CHECK(ref_acc[i] != -32768);
                        CHECK(ref_fin[i] != -128);
                    }

                    for (const bobcat_context_t &c : active_ctxs) {
                        std::vector<int16_t> got_acc = init_acc;
                        std::vector<int8_t> got_fin(len, 0);
                        CHECK(bobcat_llr_accumulate(
                            &c, got_acc.data(), frm.data(),
                            use_mask ? mask.data() : nullptr, len, w) == BOBCAT_OK);
                        CHECK(got_acc == ref_acc);
                        CHECK(bobcat_llr_finalize_i8(&c, got_acc.data(), got_fin.data(), len) == BOBCAT_OK);
                        CHECK(got_fin == ref_fin);
                    }
                }
            }
        }
    }

    // -----------------------------------------------------------------------
    // Suite 5: Exhaustive QrHeader, Adsb, and Rfid symmetry encoder tests
    // -----------------------------------------------------------------------
    {
        for (uint32_t copies = 1u; copies <= 2u; ++copies) {
            bobcat_golay_short_params_t qf{};
            qf.profile = BOBCAT_SHORT_QR_FORMAT;
            qf.algorithm = BOBCAT_SHORT_ML;
            qf.copies = copies;
            const uint32_t fbits = copies * 15u;
            const size_t fbytes = (fbits + 7u) / 8u;

            for (uint32_t v = 0u; v < 32u; ++v) {
                const uint8_t in_b = static_cast<uint8_t>(v << 3u);
                uint8_t cw[5]{};
                CHECK(bobcat_golay_short_encode(&auto_ctx, &qf, { &in_b, 1u }, ws_span_a, { cw, fbytes }) == BOBCAT_OK);
                int16_t llr[36]{};
                bits_to_llr_i16(cw, fbits, 2200, llr);
                const bobcat_rx_t rx = { &pol, { llr, fbits, 16u }, { ref16, 32u, 16u } };
                uint8_t dec = 0xFFu;
                bobcat_soft_result_t rep{};
                CHECK(bobcat_golay_short_decode_soft(&auto_ctx, &qf, &rx, ws_span_a, { &dec, 1u }, &rep) == BOBCAT_OK);
                CHECK(dec == in_b && rep.verify.accepted == 1u);
            }
            uint8_t bad_cw[5]{};
            const uint8_t bad_fmt_pad = 0x01u;
            CHECK(bobcat_golay_short_encode(&auto_ctx, &qf, { &bad_fmt_pad, 1u }, ws_span_a, { bad_cw, fbytes }) == BOBCAT_ERR_INVALID_ARG);

            bobcat_golay_short_params_t qv = qf;
            qv.profile = BOBCAT_SHORT_QR_VERSION;
            const uint32_t vbits = copies * 18u;
            const size_t vbytes = (vbits + 7u) / 8u;
            for (uint32_t v = 7u; v <= 40u; ++v) {
                const uint8_t in_b = static_cast<uint8_t>(v << 2u);
                uint8_t cw[5]{};
                CHECK(bobcat_golay_short_encode(&auto_ctx, &qv, { &in_b, 1u }, ws_span_a, { cw, vbytes }) == BOBCAT_OK);
                int16_t llr[36]{};
                bits_to_llr_i16(cw, vbits, 2200, llr);
                const bobcat_rx_t rx = { &pol, { llr, vbits, 16u }, { ref16, 32u, 16u } };
                uint8_t dec = 0xFFu;
                bobcat_soft_result_t rep{};
                CHECK(bobcat_golay_short_decode_soft(&auto_ctx, &qv, &rx, ws_span_a, { &dec, 1u }, &rep) == BOBCAT_OK);
                CHECK(dec == in_b && rep.verify.accepted == 1u);
            }
            const uint8_t bad_v6 = static_cast<uint8_t>(6u << 2u);
            const uint8_t bad_v41 = static_cast<uint8_t>(41u << 2u);
            CHECK(bobcat_golay_short_encode(&auto_ctx, &qv, { &bad_v6, 1u }, ws_span_a, { bad_cw, vbytes }) == BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_golay_short_encode(&auto_ctx, &qv, { &bad_v41, 1u }, ws_span_a, { bad_cw, vbytes }) == BOBCAT_ERR_INVALID_ARG);
        }

        bobcat_context_t exp_ctx{};
        CHECK(bobcat_context_init(&exp_ctx, BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);
        bobcat_adsb_params_t ap{};
        ap.flags = BOBCAT_EXPERIMENTAL_ADSB;
        ap.known_address = BOBCAT_NO_INDEX;
        ap.burst_start = BOBCAT_NO_INDEX;

        const uint8_t df17_in[11] = { 0x8Du, 0xABu, 0xCDu, 0xEFu, 0x58u, 0xC3u, 0x82u, 0xD6u, 0x90u, 0xC8u, 0xACu };
        uint8_t df17_out[14]{};
        CHECK(bobcat_adsb_encode(&auto_ctx, &ap, { df17_in, 11u }, ws_span_a, { df17_out, 14u }) == BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED);
        CHECK(bobcat_adsb_encode(&exp_ctx, &ap, { df17_in, 11u }, ws_span_a, { df17_out, 14u }) == BOBCAT_OK);

        int16_t adsb_llr[112]{};
        int16_t adsb_sums[112]{};
        bits_to_llr_i16(df17_out, 112u, 3200, adsb_llr);
        for (size_t i = 0u; i < 112u; ++i) adsb_sums[i] = 4096;
        bobcat_verify_policy_t apol = pol;
        apol.fa_bits = 24u;
        apol.odds_bits = 10u;
        const bobcat_rx_t arx = { &apol, { adsb_llr, 112u, 16u }, { ref16, 16u, 16u } };
        uint8_t df17_rec[14]{};
        bobcat_soft_result_t arep{};
        CHECK(bobcat_adsb_decode(&exp_ctx, &ap, &arx, { adsb_sums, sizeof(adsb_sums) }, ws_span_a, { df17_rec, 14u }, &arep) == BOBCAT_OK);
        CHECK(std::memcmp(df17_rec, df17_out, 14u) == 0 && arep.verify.accepted == 1u);

        const uint8_t df11_in[4] = { 0x59u, 0xABu, 0xCDu, 0xEFu };
        uint8_t df11_out[7]{};
        CHECK(bobcat_adsb_encode(&exp_ctx, &ap, { df11_in, 4u }, ws_span_a, { df11_out, 7u }) == BOBCAT_ERR_INVALID_ARG);

        bobcat_rfid_params_t rq{};
        rq.profile = BOBCAT_RFID_QUERY;
        const uint8_t q_in[3] = { 0x80u, 0x00u, 0x00u };
        uint8_t q_out[3]{};
        CHECK(bobcat_rfid_encode(&auto_ctx, &rq, { q_in, 3u }, ws_span_a, { q_out, 3u }) == BOBCAT_OK);
        CHECK(q_out[0] == 0x80u && q_out[1] == 0x00u && q_out[2] == 0x40u);

        const uint8_t epc_in[14] = { 0x30u, 0x00u, 0x00u, 0x01u, 0x02u, 0x03u, 0x04u, 0x05u, 0x06u, 0x07u, 0x08u, 0x09u, 0x0Au, 0x0Bu };
        for (uint32_t lc : { uint32_t{BOBCAT_FM0}, uint32_t{BOBCAT_MILLER} }) {
            bobcat_rfid_params_t re{};
            re.profile = BOBCAT_RFID_EPC;
            re.line.line_code = lc;
            re.line.data_bits = 128u;
            re.line.m = (lc == BOBCAT_FM0) ? 1u : 4u;
            re.line.list = 16u;

            static const uint8_t kWantEpcFm0[32] = {
                0xACu, 0xAAu, 0xAAu, 0xAAu, 0xAAu, 0xAAu, 0xAAu, 0xABu,
                0x55u, 0x52u, 0xAAu, 0xACu, 0xAAu, 0xB5u, 0x55u, 0x4Bu,
                0x55u, 0x4Du, 0x55u, 0x4Cu, 0xAAu, 0xD5u, 0x55u, 0x2Bu,
                0x55u, 0x2Du, 0x55u, 0x2Cu, 0xCCu, 0xCCu, 0xADu, 0x4Cu
            };
            static const uint8_t kWantEpcMiller[32] = {
                0xC6u, 0x33u, 0x33u, 0x33u, 0x33u, 0x33u, 0x33u, 0x31u,
                0xCCu, 0xC7u, 0x33u, 0x39u, 0xCCu, 0xE3u, 0x33u, 0x1Eu,
                0x33u, 0x18u, 0xCCu, 0xE6u, 0x33u, 0x8Cu, 0xCCu, 0x71u,
                0xCCu, 0x78u, 0xCCu, 0x79u, 0x99u, 0x99u, 0xC7u, 0x19u
            };
            uint8_t coded32[32]{};
            CHECK(bobcat_rfid_encode(&auto_ctx, &re, { epc_in, 14u }, ws_span_a, { coded32, 32u }) == BOBCAT_OK);
            CHECK(std::memcmp(coded32, (lc == BOBCAT_FM0) ? kWantEpcFm0 : kWantEpcMiller, 32u) == 0);
            int16_t rllr[256]{};
            bits_to_llr_i16(coded32, 256u, 3200, rllr);
            bobcat_verify_policy_t rpol = pol;
            rpol.odds_bits = 10u;
            const bobcat_rx_t rrx = { &rpol, { rllr, 256u, 16u }, { ref16, 16u, 16u } };
            uint8_t epc_rec[14]{};
            bobcat_soft_result_t rrep{};
            CHECK(bobcat_rfid_decode(&auto_ctx, &re, &rrx, ws_span_a, { epc_rec, 14u }, &rrep) == BOBCAT_OK);
            CHECK(std::memcmp(epc_rec, epc_in, 14u) == 0 && rrep.verify.accepted == 1u);
        }
    }

    // -----------------------------------------------------------------------
    CHECK(bobcat::verify::ceil_log2_u64_q16(UINT64_MAX) == int64_t{64} * int64_t{65536});
    // Suite 7: R2 Adversarial & Boundary Regressions (P0-1..5, P1-1..4, P1-7, A2 P2-1, B P2-3..7)
    // -----------------------------------------------------------------------
    {
        bobcat_context_t exp_ctx{};
        CHECK(bobcat_context_init(&exp_ctx, BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);
        // 1. P1-1: Null, unaligned, and nonzero-reserved params on adsb_encode & rfid_encode
        const uint8_t dummy11[11] = { 0x8Du, 0xABu, 0xCDu, 0xEFu, 0x58u, 0xC3u, 0x82u, 0xD6u, 0x90u, 0xC8u, 0xACu };
        uint8_t dummy14[14]{};
        CHECK(bobcat_adsb_encode(&exp_ctx, nullptr, { dummy11, 11u }, ws_span_a, { dummy14, 14u }) == BOBCAT_ERR_INVALID_ARG);
        CHECK(bobcat_rfid_encode(&auto_ctx, nullptr, { dummy11, 3u }, ws_span_a, { dummy14, 3u }) == BOBCAT_ERR_INVALID_ARG);

        alignas(8) uint8_t unaligned_buf[sizeof(bobcat_rfid_params_t) + 4u]{};
        const auto *unaligned_adsb = reinterpret_cast<const bobcat_adsb_params_t *>(unaligned_buf + 1u);
        const auto *unaligned_rfid = reinterpret_cast<const bobcat_rfid_params_t *>(unaligned_buf + 1u);
        CHECK(bobcat_adsb_encode(&exp_ctx, unaligned_adsb, { dummy11, 11u }, ws_span_a, { dummy14, 14u }) == BOBCAT_ERR_INVALID_ARG);
        CHECK(bobcat_rfid_encode(&auto_ctx, unaligned_rfid, { dummy11, 3u }, ws_span_a, { dummy14, 3u }) == BOBCAT_ERR_INVALID_ARG);

        bobcat_adsb_params_t ap_res{};
        ap_res.flags = BOBCAT_EXPERIMENTAL_ADSB | 0x8000u;
        ap_res.known_address = BOBCAT_NO_INDEX;
        ap_res.burst_start = BOBCAT_NO_INDEX;
        CHECK(bobcat_adsb_encode(&exp_ctx, &ap_res, { dummy11, 11u }, ws_span_a, { dummy14, 14u }) == BOBCAT_ERR_INVALID_ARG);
        ap_res.flags = BOBCAT_EXPERIMENTAL_ADSB;

        bobcat_rfid_params_t rp_res{};
        rp_res.profile = 99u;
        CHECK(bobcat_rfid_encode(&auto_ctx, &rp_res, { dummy11, 3u }, ws_span_a, { dummy14, 3u }) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        // 2. P1-2 & B P2-7: Full 14B DF17 & DF18 CF=0 wire KATs, DF18 CF=1 rejection, and QR wire KATs
        static const uint8_t kWantDf17[14] = {
            0x8Du, 0xABu, 0xCDu, 0xEFu, 0x58u, 0xC3u, 0x82u, 0xD6u, 0x90u, 0xC8u, 0xACu, 0x44u, 0x8Fu, 0xA7u
        };
        static const uint8_t kDf18Cf0In[11] = {
            0x90u, 0xABu, 0xCDu, 0xEFu, 0x58u, 0xC3u, 0x82u, 0xD6u, 0x90u, 0xC8u, 0xACu
        };
        static const uint8_t kWantDf18Cf0[14] = {
            0x90u, 0xABu, 0xCDu, 0xEFu, 0x58u, 0xC3u, 0x82u, 0xD6u, 0x90u, 0xC8u, 0xACu, 0x39u, 0x83u, 0x52u
        };
        uint8_t enc14[14]{};
        CHECK(bobcat_adsb_encode(&exp_ctx, &ap_res, { dummy11, 11u }, ws_span_a, { enc14, 14u }) == BOBCAT_OK);
        CHECK(std::memcmp(enc14, kWantDf17, 14u) == 0);
        CHECK(bobcat_adsb_encode(&exp_ctx, &ap_res, { kDf18Cf0In, 11u }, ws_span_a, { enc14, 14u }) == BOBCAT_OK);
        CHECK(std::memcmp(enc14, kWantDf18Cf0, 14u) == 0);

        uint8_t df18_cf1[11];
        std::memcpy(df18_cf1, kDf18Cf0In, 11u);
        df18_cf1[0] = 0x91u; // DF=18, CF=1 -> must reject without mutating output
        std::memset(enc14, 0xEE, sizeof(enc14));
        CHECK(bobcat_adsb_encode(&exp_ctx, &ap_res, { df18_cf1, 11u }, ws_span_a, { enc14, 14u }) == BOBCAT_ERR_INVALID_ARG);
        for (uint8_t b : enc14) CHECK(b == 0xEEu);

        bobcat_golay_short_params_t qpf{ BOBCAT_SHORT_QR_FORMAT, BOBCAT_SHORT_ML, 0u, 0u, 2u, 0ULL };
        const uint8_t qf_in0 = 0x00u;
        uint8_t qf2[4]{};
        CHECK(bobcat_golay_short_encode(&auto_ctx, &qpf, { &qf_in0, 1u }, ws_span_a, { qf2, 4u }) == BOBCAT_OK);
        CHECK(qf2[0] == 0xA8u && qf2[1] == 0x25u && qf2[2] == 0x50u && qf2[3] == 0x48u);

        bobcat_golay_short_params_t qpv{ BOBCAT_SHORT_QR_VERSION, BOBCAT_SHORT_ML, 0u, 0u, 2u, 0ULL };
        const uint8_t qv_in7 = static_cast<uint8_t>(7u << 2u);
        const uint8_t qv_in6 = static_cast<uint8_t>(6u << 2u);
        uint8_t qv2[5]{};
        CHECK(bobcat_golay_short_encode(&auto_ctx, &qpv, { &qv_in7, 1u }, ws_span_a, { qv2, 5u }) == BOBCAT_OK);
        CHECK(qv2[0] == 0x1Fu && qv2[1] == 0x25u && qv2[2] == 0x07u && qv2[3] == 0xC9u && qv2[4] == 0x40u);
        std::memset(qv2, 0xDD, sizeof(qv2));
        CHECK(bobcat_golay_short_encode(&auto_ctx, &qpv, { &qv_in6, 1u }, ws_span_a, { qv2, 5u }) == BOBCAT_ERR_INVALID_ARG);
        for (uint8_t b : qv2) CHECK(b == 0xDDu);

        // 3. B P2-4: Asymmetric coset_mask = 1 independent KAT on M17 message 1 (00 18 EB -> 80 18 EB)
        bobcat_golay_short_params_t gm_kat{};
        gm_kat.profile = BOBCAT_SHORT_M17;
        gm_kat.algorithm = BOBCAT_SHORT_ML;
        const uint8_t m17_msg1[2] = { 0x00u, 0x10u }; // 12-bit value 1 MSB-first
        uint8_t cw_unmasked[3]{}, cw_masked1[3]{};
        CHECK(bobcat_golay_short_encode(&auto_ctx, &gm_kat, { m17_msg1, 2u }, ws_span_a, { cw_unmasked, 3u }) == BOBCAT_OK);
        CHECK(cw_unmasked[0] == 0x00u && cw_unmasked[1] == 0x18u && cw_unmasked[2] == 0xEBu);
        gm_kat.coset_mask = 1ULL;
        CHECK(bobcat_golay_short_encode(&auto_ctx, &gm_kat, { m17_msg1, 2u }, ws_span_a, { cw_masked1, 3u }) == BOBCAT_OK);
        CHECK(cw_masked1[0] == 0x80u && cw_masked1[1] == 0x18u && cw_masked1[2] == 0xEBu);

        // 4. P0-3, P0-5, P1-3: QR Version 7 exact prior (333412), Class B joint prior & runner-up margin 24576
        bobcat_golay_short_params_t g_qrv{};
        g_qrv.profile = BOBCAT_SHORT_QR_VERSION;
        g_qrv.algorithm = BOBCAT_SHORT_ML;
        const uint8_t v7_msg = static_cast<uint8_t>(7u << 2u);
        uint8_t v7_cw[3]{};
        CHECK(bobcat_golay_short_encode(&auto_ctx, &g_qrv, { &v7_msg, 1u }, ws_span_a, { v7_cw, 3u }) == BOBCAT_OK);
        CHECK(v7_cw[0] == 0x1Fu && v7_cw[1] == 0x25u && v7_cw[2] == 0x00u);

        // Exact P0-3 2-Q16-unit NP boundary counterexample:
        // 18 Q8 magnitudes of 3381 + 8 reference magnitudes [3381 x 6, 777, 146] at fa_bits=20, looks=1:
        // Under wrong prior 333410: (24*65526 + 54653 + 16853 - 333410) = 1,310,720 == 20*65536 (false NP pass).
        // Under exact outward prior 333412: 1,310,718 < 1,310,720 (exact statistic 19.9999714831 < 20 -> REJECT).
        {
            int16_t v7_3381[18]{};
            bits_to_llr_i16(v7_cw, 18u, 3381, v7_3381);
            const int16_t ref_p03_rej[8] = { 3381, 3381, 3381, 3381, 3381, 3381, 777, 146 };
            const int16_t ref_p03_acc[8] = { 3381, 3381, 3381, 3381, 3381, 3381, 777, 147 };
            bobcat_verify_policy_t pol_p03 = pol;
            pol_p03.fa_bits = 20u;
            pol_p03.odds_bits = 1u;
            pol_p03.looks = 1u;
            uint8_t p03_out = 0xEEu;
            bobcat_soft_result_t p03_rep{};
            const bobcat_rx_t rx_p03_rej = { &pol_p03, { v7_3381, 18u, 16u }, { ref_p03_rej, 8u, 16u } };
            CHECK(bobcat_golay_short_decode_soft(&auto_ctx, &g_qrv, &rx_p03_rej, ws_span_a, { &p03_out, 1u }, &p03_rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            CHECK(p03_out == 0xEEu);
            const bobcat_rx_t rx_p03_acc = { &pol_p03, { v7_3381, 18u, 16u }, { ref_p03_acc, 8u, 16u } };
            CHECK(bobcat_golay_short_decode_soft(&auto_ctx, &g_qrv, &rx_p03_acc, ws_span_a, { &p03_out, 1u }, &p03_rep) == BOBCAT_OK);
            CHECK(p03_out == v7_msg && p03_rep.verify.accepted == 1u);
        }

        int16_t v7_llr[18]{};
        bits_to_llr_i16(v7_cw, 18u, 4096, v7_llr);
        g_qrv.flags = BOBCAT_SHORT_FLAG_POLARITY_INVARIANT;
        int16_t ref10_4096[10];
        for (int i = 0; i < 10; ++i) ref10_4096[i] = 4096;
        bobcat_verify_policy_t pol_b_hi = pol;
        pol_b_hi.fa_bits = 20u;
        pol_b_hi.odds_bits = 22u;
        pol_b_hi.looks = 1u;
        const bobcat_rx_t rx_b_hi = { &pol_b_hi, { v7_llr, 18u, 16u }, { ref10_4096, 10u, 16u } };
        uint8_t v7_out = 0xEEu;
        bobcat_soft_result_t v7_srep{};
        CHECK(bobcat_golay_short_decode_soft(&auto_ctx, &g_qrv, &rx_b_hi, ws_span_a, { &v7_out, 1u }, &v7_srep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
        CHECK(v7_out == 0xEEu);

        bobcat_verify_policy_t pol_b_ok = pol_b_hi;
        pol_b_ok.odds_bits = 21u;
        const bobcat_rx_t rx_b_ok = { &pol_b_ok, { v7_llr, 18u, 16u }, { ref10_4096, 10u, 16u } };
        CHECK(bobcat_golay_short_decode_soft(&auto_ctx, &g_qrv, &rx_b_ok, ws_span_a, { &v7_out, 1u }, &v7_srep) == BOBCAT_OK);
        CHECK(v7_out == v7_msg && v7_srep.verify.accepted == 1u);
        CHECK(v7_srep.best_metric == 0 && v7_srep.second_metric == 24576);

        bobcat_short_batch_result_t v7_brep{};
        bobcat_short_look_t v7_lk{};
        v7_out = 0xEEu;
        CHECK(bobcat_short_decode_batch(&auto_ctx, &g_qrv, &rx_b_ok, 1u, ws_span_a, { &v7_out, 1u }, &v7_brep, &v7_lk, 1u) == BOBCAT_OK);
        CHECK(v7_out == v7_msg && v7_brep.second_metric == 24576 && v7_brep.llr_margin == 24576 && v7_lk.second_metric == 24576);

        // 5. P0-4: 2-look tied QR Format 0 vs QR Format 1 MUST reject (log_post_ratio <= 0),
        //    and looks > 1 with BOBCAT_TAIL_CELL MUST fail closed with BOBCAT_ERR_CALIBRATION
        bobcat_golay_short_params_t g_qrf{};
        g_qrf.profile = BOBCAT_SHORT_QR_FORMAT;
        g_qrf.algorithm = BOBCAT_SHORT_ML;
        const uint8_t f0_msg = 0x00u, f1_msg = static_cast<uint8_t>(1u << 3u);
        uint8_t f0_cw[2]{}, f1_cw[2]{};
        CHECK(bobcat_golay_short_encode(&auto_ctx, &g_qrf, { &f0_msg, 1u }, ws_span_a, { f0_cw, 2u }) == BOBCAT_OK);
        CHECK(bobcat_golay_short_encode(&auto_ctx, &g_qrf, { &f1_msg, 1u }, ws_span_a, { f1_cw, 2u }) == BOBCAT_OK);
        CHECK(f0_cw[0] == 0xA8u && f0_cw[1] == 0x24u);

        int16_t tied_qrf[30]{};
        bits_to_llr_i16(f0_cw, 15u, 4096, tied_qrf);
        bits_to_llr_i16(f1_cw, 15u, 4096, tied_qrf + 15u);
        bobcat_verify_policy_t pol_tie = pol;
        pol_tie.fa_bits = 20u;
        pol_tie.odds_bits = 0u;
        const bobcat_rx_t rx_tie = { &pol_tie, { tied_qrf, 30u, 16u }, { ref16, 32u, 16u } };
        uint8_t tie_out = 0xCCu;
        bobcat_short_batch_result_t tie_rep{};
        CHECK(bobcat_short_decode_batch(&auto_ctx, &g_qrf, &rx_tie, 2u, ws_span_a, { &tie_out, 1u }, &tie_rep, nullptr, 0u) == BOBCAT_ERR_REJECTED_UNVERIFIED);
        CHECK(tie_out == 0xCCu);

        bobcat_verify_policy_t pol_cell_multi = pol_tie;
        pol_cell_multi.tail_mode = BOBCAT_TAIL_CELL;
        pol_cell_multi.calibration_id = 0x177de961u;
        pol_cell_multi.es_n0_q20 = 3166648u;
        const bobcat_rx_t rx_cell_multi = { &pol_cell_multi, { tied_qrf, 30u, 16u }, { ref16, 32u, 16u } };
        CHECK(bobcat_short_decode_batch(&auto_ctx, &g_qrf, &rx_cell_multi, 2u, ws_span_a, { &tie_out, 1u }, &tie_rep, nullptr, 0u) == BOBCAT_ERR_CALIBRATION);

        // 6. A2 P2-1: Constrained ANTIPODAL_HALF_SPACE ML recovery under 7 erasures (QR Format m5=8, M17, POCSAG32 ML & CHASE)
        g_qrf.flags = BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE;
        const uint8_t f8_msg = static_cast<uint8_t>(8u << 3u); // payload MSB == 0
        uint8_t f8_cw[2]{};
        CHECK(bobcat_golay_short_encode(&auto_ctx, &g_qrf, { &f8_msg, 1u }, ws_span_a, { f8_cw, 2u }) == BOBCAT_OK);
        int16_t f8_llr[15]{};
        bits_to_llr_i16(f8_cw, 15u, 4096, f8_llr);
        for (uint32_t e_idx : { 0u, 2u, 3u, 5u, 7u, 13u, 14u }) {
            f8_llr[e_idx] = 0; // 7 erasures including bit 0!
        }
        bobcat_verify_policy_t pol_hs = pol;
        pol_hs.fa_bits = 20u;
        pol_hs.odds_bits = 2u;
        const bobcat_rx_t rx_hs = { &pol_hs, { f8_llr, 15u, 16u }, { ref16, 32u, 16u } };
        uint8_t hs_out = 0xEEu;
        bobcat_soft_result_t hs_rep{};
        CHECK(bobcat_golay_short_decode_soft(&auto_ctx, &g_qrf, &rx_hs, ws_span_a, { &hs_out, 1u }, &hs_rep) == BOBCAT_OK);
        CHECK(hs_out == f8_msg && hs_rep.verify.accepted == 1u);

        for (uint32_t alg : { uint32_t{BOBCAT_SHORT_ML}, uint32_t{BOBCAT_SHORT_CHASE} }) {
            bobcat_golay_short_params_t g_p32{};
            g_p32.profile = BOBCAT_SHORT_POCSAG32;
            g_p32.algorithm = alg;
            g_p32.flags = BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE;
            const uint8_t p32_msg[3] = { 0x12u, 0x34u, 0x50u }; // MSB == 0
            uint8_t p32_cw[4]{};
            CHECK(bobcat_golay_short_encode(&auto_ctx, &g_p32, { p32_msg, 3u }, ws_span_a, { p32_cw, 4u }) == BOBCAT_OK);
            int16_t p32_llr[32]{};
            bits_to_llr_i16(p32_cw, 32u, 4096, p32_llr);
            p32_llr[0] = -400; // wrong sign on bit 0 (MSB), pushing unconstrained tie/flip toward MSB==1
            const bobcat_rx_t rx_p32 = { &pol_hs, { p32_llr, 32u, 16u }, { ref16, 32u, 16u } };
            uint8_t p32_out[3]{};
            bobcat_soft_result_t p32_rep{};
            CHECK(bobcat_golay_short_decode_soft(&auto_ctx, &g_p32, &rx_p32, ws_span_a, { p32_out, 3u }, &p32_rep) == BOBCAT_OK);
            CHECK(std::memcmp(p32_out, p32_msg, 3u) == 0 && p32_rep.verify.accepted == 1u);
        }

        // 7. P1-4: O(1)-workspace look_reports at looks = 32,768 (32768*24 = 786,432 B > 524,288 B workspace!)
        //    plus PROT_READ write-trap on rejected batch!
        {
            static constexpr size_t kBigLooks = 32768u;
            bobcat_golay_short_params_t gp_big{};
            gp_big.profile = BOBCAT_SHORT_M17;
            gp_big.algorithm = BOBCAT_SHORT_ML;
            const uint8_t big_msg[2] = { 0x03u, 0x70u };
            uint8_t big_cw[3]{};
            CHECK(bobcat_golay_short_encode(&auto_ctx, &gp_big, { big_msg, 2u }, ws_span_a, { big_cw, 3u }) == BOBCAT_OK);

            std::vector<int8_t> big_sweep(kBigLooks * 24u, 0);
            uint8_t bg_cw[3] = { static_cast<uint8_t>(big_cw[0] ^ 0xE0u), static_cast<uint8_t>(big_cw[1] ^ 0x10u), big_cw[2] };
            for (size_t s = 0u; s < kBigLooks; ++s) {
                bits_to_llr_i8((s == 29123u) ? big_cw : bg_cw, 24u, 96, big_sweep.data() + s * 24u);
            }
            bobcat_verify_policy_t pol_big = pol;
            pol_big.fa_bits = 20u;
            pol_big.odds_bits = 4u;
            int8_t ref64_big[64];
            std::memset(ref64_big, 96, sizeof(ref64_big));
            const bobcat_rx_t rx_big = { &pol_big, { big_sweep.data(), big_sweep.size(), 8u }, { ref64_big, 64u, 8u } };
            // (a) look_reports == nullptr runs O(1) strictly single-pass inside default 512 KiB workspace!
            uint8_t big_out[2]{};
            bobcat_short_batch_result_t big_rep{};
            CHECK(bobcat_short_decode_batch(
                &auto_ctx, &gp_big, &rx_big, kBigLooks, ws_span_a,
                { big_out, 2u }, &big_rep, nullptr, 0u) == BOBCAT_OK);
            CHECK(std::memcmp(big_out, big_msg, 2u) == 0 && big_rep.hypothesis_index == 29123u);

            // (b) look_reports != nullptr in undersized 512 KiB workspace returns WORKSPACE_TOO_SMALL atomically (0 caller mutation!)
            std::vector<bobcat_short_look_t> big_looks(kBigLooks);
            std::vector<bobcat_short_look_t> big_looks_snap(kBigLooks);
            std::memset(big_looks.data(), 0x5A, big_looks.size() * sizeof(bobcat_short_look_t));
            std::memcpy(big_looks_snap.data(), big_looks.data(), big_looks.size() * sizeof(bobcat_short_look_t));
            bobcat_short_batch_result_t big_rep_err_snap{};
            std::memcpy(&big_rep_err_snap, &big_rep, sizeof(big_rep));
            big_out[0] = 0xAAu; big_out[1] = 0xBBu;
            CHECK(bobcat_short_decode_batch(
                &auto_ctx, &gp_big, &rx_big, kBigLooks, ws_span_a,
                { big_out, 2u }, &big_rep, big_looks.data(), kBigLooks) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);
            CHECK(big_out[0] == 0xAAu && big_out[1] == 0xBBu);
            CHECK(std::memcmp(&big_rep, &big_rep_err_snap, sizeof(big_rep)) == 0);
            CHECK(std::memcmp(big_looks.data(), big_looks_snap.data(), big_looks.size() * sizeof(bobcat_short_look_t)) == 0);

            // (c) Adequately sized private staging workspace (512 KiB + 32768*24B) succeeds single-pass & matches look_reports == nullptr BIT-EXACTLY!
            const size_t staged_ws_sz = 524288u + kBigLooks * sizeof(bobcat_short_look_t);
            std::vector<uint8_t> big_ws_buf(staged_ws_sz + 64u, 0u);
            uint8_t *big_ws_ptr = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(big_ws_buf.data()) + 63u) & ~uintptr_t{63u});
            bobcat_short_batch_result_t big_rep_staged{};
            CHECK(bobcat_short_decode_batch(
                &auto_ctx, &gp_big, &rx_big, kBigLooks, { big_ws_ptr, staged_ws_sz },
                { big_out, 2u }, &big_rep_staged, big_looks.data(), kBigLooks) == BOBCAT_OK);
            CHECK(std::memcmp(big_out, big_msg, 2u) == 0 && big_rep_staged.hypothesis_index == 29123u);
            CHECK(std::memcmp(&big_rep, &big_rep_staged, sizeof(big_rep)) == 0);
            CHECK(big_looks[29123u].best_metric == 0 && big_looks[0].best_metric > 0);

            #if defined(__linux__) || defined(__APPLE__)
            const long pg = sysconf(_SC_PAGESIZE);
            if (pg > 0) {
                const size_t page = static_cast<size_t>(pg);
                const size_t map_len = ((10u * sizeof(bobcat_short_look_t) + page - 1u) / page) * page;
                void *ro_mem = mmap(nullptr, map_len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
                if (ro_mem != MAP_FAILED) {
                    std::memset(ro_mem, 0xA5, map_len);
                    CHECK(mprotect(ro_mem, map_len, PROT_READ) == 0);
                    bobcat_verify_policy_t pol_imp = pol_big;
                    pol_imp.fa_bits = 60u; // impossible NP threshold -> guaranteed rejection
                    const bobcat_rx_t rx_imp = { &pol_imp, { big_sweep.data(), 10u * 24u, 8u }, { ref64_big, 64u, 8u } };
                    uint8_t ro_sink[2] = { 0xEEu, 0xEEu };
                    bobcat_short_batch_result_t ro_rep{};
                    CHECK(bobcat_short_decode_batch(
                        &auto_ctx, &gp_big, &rx_imp, 10u, ws_span_a,
                        { ro_sink, 2u }, &ro_rep,
                        static_cast<bobcat_short_look_t *>(ro_mem), 10u) == BOBCAT_ERR_REJECTED_UNVERIFIED);
                    CHECK(ro_sink[0] == 0xEEu && ro_sink[1] == 0xEEu);
                    munmap(ro_mem, map_len);
                }
            }
            #endif
        }

        // 7b. R1-P1-05: Asymmetric M17 coset_mask = 0x000001u per-look corrected == 0 (staged & chunked + polarity flip + zero LLRs)
        {
            bobcat_golay_short_params_t g_m17_c{};
            g_m17_c.profile = BOBCAT_SHORT_M17;
            g_m17_c.algorithm = BOBCAT_SHORT_ML;
            g_m17_c.coset_mask = 0x000001ULL;
            const uint8_t m17_msg[2] = { 0x25u, 0x30u };
            uint8_t m17_cw[3]{};
            CHECK(bobcat_golay_short_encode(&auto_ctx, &g_m17_c, { m17_msg, 2u }, ws_span_a, { m17_cw, 3u }) == BOBCAT_OK);
            g_m17_c.flags = BOBCAT_SHORT_FLAG_POLARITY_INVARIANT;

            std::vector<int8_t> sweep2(2u * 24u, 0);
            uint8_t m17_bg[3] = { static_cast<uint8_t>(m17_cw[0] ^ 0xE0u), static_cast<uint8_t>(m17_cw[1] ^ 0x10u), m17_cw[2] };
            bits_to_llr_i8(m17_cw, 24u, 96, sweep2.data());
            bits_to_llr_i8(m17_bg, 24u, 96, sweep2.data() + 24u);
            bobcat_verify_policy_t pol_m17 = pol;
            pol_m17.fa_bits = 20u;
            pol_m17.odds_bits = 4u;
            int8_t ref64_m17[64];
            std::memset(ref64_m17, 96, sizeof(ref64_m17));
            bobcat_rx_t rx_m17{ &pol_m17, { sweep2.data(), sweep2.size(), 8u }, { ref64_m17, 64u, 8u } };
            uint8_t out_m17[2]{};
            bobcat_short_batch_result_t rep_m17{};
            bobcat_short_look_t lks_m17[2]{};
            CHECK(bobcat_short_decode_batch(&auto_ctx, &g_m17_c, &rx_m17, 2u, ws_span_a, { out_m17, 2u }, &rep_m17, lks_m17, 2u) == BOBCAT_OK);
            CHECK(std::memcmp(out_m17, m17_msg, 2u) == 0 && rep_m17.hypothesis_index == 0u && rep_m17.corrected == 0u && lks_m17[0].corrected == 0u && lks_m17[0].polarity_flipped == 0u);
            // Now test polarity-flipped codeword at Look 1 with explicit zero-LLR tie-break (R2-P2-08 / R3-P2-08):
            // (i) bit 0: m17_msg[0]=0x25 bit 0 is 0, coset_mask=0x1 flips wire bit 0 to 1, polarity flip sets wire bit 0 to 0 == hard(0) -> corrected==0 & ERASURE!
            for (size_t i = 0u; i < 24u; ++i) sweep2[i] = static_cast<int8_t>(sweep2[24u + i]);
            bits_to_llr_i8(m17_cw, 24u, -96, sweep2.data() + 24u);
            sweep2[24u + 0u] = 0;
            CHECK(bobcat_short_decode_batch(&auto_ctx, &g_m17_c, &rx_m17, 2u, ws_span_a, { out_m17, 2u }, &rep_m17, lks_m17, 2u) == BOBCAT_OK);
            CHECK(std::memcmp(out_m17, m17_msg, 2u) == 0 && rep_m17.hypothesis_index == 1u &&
                  rep_m17.corrected == 0u && lks_m17[1].corrected == 0u && lks_m17[1].polarity_flipped == 1u &&
                  (rep_m17.verify.flags & BOBCAT_V_ERASURE) != 0u);
            // (ii) bit 1: m17_msg[0]=0x25 bit 1 is 0, coset bit 1 is 0, polarity flip sets wire bit 1 to 1 != hard(0) -> corrected==1 & ERASURE!
            bits_to_llr_i8(m17_cw, 24u, -96, sweep2.data() + 24u);
            sweep2[24u + 1u] = 0;
            CHECK(bobcat_short_decode_batch(&auto_ctx, &g_m17_c, &rx_m17, 2u, ws_span_a, { out_m17, 2u }, &rep_m17, lks_m17, 2u) == BOBCAT_OK);
            CHECK(std::memcmp(out_m17, m17_msg, 2u) == 0 && rep_m17.hypothesis_index == 1u &&
                  rep_m17.corrected == 1u && lks_m17[1].corrected == 1u && lks_m17[1].polarity_flipped == 1u &&
                  (rep_m17.verify.flags & BOBCAT_V_ERASURE) != 0u);

            // R2-P0-05 + R2-P2-08: Force chunked streaming M17 batch (> 7,500 looks exceeds 512 KiB staged_all_q8 threshold)
            // with provisional winner displaced late (look 0 weak winner -> displaced at look 500 -> displaced at look 8100),
            // and verify BIT-EXACT parity between 512 KiB streaming mode and 2 MiB staged_all_q8 mode!
            static constexpr size_t kDispLooks = 8192u;
                        std::vector<int16_t> disp_sweep16(kDispLooks * 24u, 0);
            int16_t ref64_disp[64];
            for (int r = 0; r < 64; ++r) ref64_disp[r] = 2400;
            for (size_t s = 0u; s < kDispLooks; ++s) {
                const int16_t amp = (s == 8100u) ? static_cast<int16_t>(-2400)
                                  : (s == 500u)  ? static_cast<int16_t>(2400)
                                  : (s == 0u)    ? static_cast<int16_t>(2400)
                                                 : static_cast<int16_t>(2200 + static_cast<int>(s & 15u));
                uint8_t cw_s[3] = { m17_cw[0], m17_cw[1], m17_cw[2] };
                if (s == 0u) {
                    cw_s[0] ^= 0xE0u; // 3 bit errors -> weaker provisional winner at look 0
                } else if (s == 500u) {
                    cw_s[0] ^= 0xC0u; // 2 bit errors -> displaces look 0 at look 500
                } else if (s != 8100u) {
                    cw_s[0] = m17_bg[0]; cw_s[1] = m17_bg[1]; cw_s[2] = m17_bg[2]; // 4-bit background
                }
                for (uint32_t b = 0u; b < 24u; ++b) {
                    const uint32_t bit = (cw_s[b >> 3u] >> (7u - (b & 7u))) & 1u;
                    disp_sweep16[s * 24u + b] = bit ? static_cast<int16_t>(-amp) : amp;
                }
            }
            const bobcat_rx_t rx_disp{ &pol_m17, { disp_sweep16.data(), disp_sweep16.size(), 16u }, { ref64_disp, 64u, 16u } };
            uint8_t out_stream[2]{}, out_staged[2]{};
            bobcat_short_batch_result_t rep_stream{}, rep_staged{};
            std::vector<uint8_t> ws_big_buf(2097152u + 64u, 0u);
            uint8_t *ws_big_ptr = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(ws_big_buf.data()) + 63u) & ~uintptr_t{63u});
            CHECK(bobcat_short_decode_batch(&auto_ctx, &g_m17_c, &rx_disp, kDispLooks, ws_span_a, { out_stream, 2u }, &rep_stream, nullptr, 0u) == BOBCAT_OK);
            CHECK(bobcat_short_decode_batch(&auto_ctx, &g_m17_c, &rx_disp, kDispLooks, { ws_big_ptr, 2097152u }, { out_staged, 2u }, &rep_staged, nullptr, 0u) == BOBCAT_OK);
            CHECK(std::memcmp(out_stream, m17_msg, 2u) == 0 && std::memcmp(out_stream, out_staged, 2u) == 0);
            CHECK(rep_stream.hypothesis_index == 8100u && rep_stream.polarity_flipped == 1u);
            CHECK(std::memcmp(&rep_stream, &rep_staged, sizeof(rep_stream)) == 0);

            // R3-P1-03: Rejected 8,192-look M17 batch (identical strong codewords + empty reference -> NP fail)
            // MUST yield BIT-EXACT workspace diagnostics between 512 KiB streaming and 2 MiB staged modes!
            {
                std::vector<int16_t> tie_sweep16(kDispLooks * 24u, 0);
                for (size_t s = 0u; s < kDispLooks; ++s) {
                    for (uint32_t b = 0u; b < 24u; ++b) {
                        const uint32_t bit = (m17_cw[b >> 3u] >> (7u - (b & 7u))) & 1u;
                        tie_sweep16[s * 24u + b] = bit ? static_cast<int16_t>(-2400) : static_cast<int16_t>(2400);
                    }
                }
                const bobcat_rx_t rx_rej{ &pol_m17, { tie_sweep16.data(), tie_sweep16.size(), 16u }, { nullptr, 0u, 0u } };
                uint8_t rej_out_stream[2] = { 0x5Au, 0xA5u };
                uint8_t rej_out_staged[2] = { 0x5Au, 0xA5u };
                bobcat_short_batch_result_t rej_rep_stream{}, rej_rep_staged{};
                std::memset(&rej_rep_stream, 0x5Au, sizeof(rej_rep_stream));
                std::memset(&rej_rep_staged, 0x5Au, sizeof(rej_rep_staged));
                const uint8_t rej_out_snap[2] = { 0x5Au, 0xA5u };
                const bobcat_short_batch_result_t rej_rep_snap = rej_rep_stream;
                bobcat_soft_result_t diag_stream{}, diag_staged{};
                CHECK(bobcat_short_decode_batch(&auto_ctx, &g_m17_c, &rx_rej, kDispLooks, ws_span_a, { rej_out_stream, 2u }, &rej_rep_stream, nullptr, 0u) == BOBCAT_ERR_REJECTED_UNVERIFIED);
                CHECK(std::memcmp(rej_out_stream, rej_out_snap, 2u) == 0);
                CHECK(std::memcmp(&rej_rep_stream, &rej_rep_snap, sizeof(rej_rep_snap)) == 0);
                CHECK(bobcat_workspace_soft_diag({ ws_span_a.data, ws_span_a.bytes }, &diag_stream) == BOBCAT_OK);
                CHECK(bobcat_short_decode_batch(&auto_ctx, &g_m17_c, &rx_rej, kDispLooks, { ws_big_ptr, 2097152u }, { rej_out_staged, 2u }, &rej_rep_staged, nullptr, 0u) == BOBCAT_ERR_REJECTED_UNVERIFIED);
                CHECK(std::memcmp(rej_out_staged, rej_out_snap, 2u) == 0);
                CHECK(std::memcmp(&rej_rep_staged, &rej_rep_snap, sizeof(rej_rep_snap)) == 0);
                CHECK(bobcat_workspace_soft_diag({ ws_big_ptr, 2097152u }, &diag_staged) == BOBCAT_OK);
                CHECK(std::memcmp(&diag_stream, &diag_staged, sizeof(diag_stream)) == 0);
                // R4-P1-01: All 8,191 rival looks must contribute to competing mass & tie detection even on NP failure!
                CHECK(diag_stream.verify.accepted == 0u);
                CHECK((diag_stream.verify.flags & BOBCAT_V_TIE) != 0u);
                CHECK((diag_stream.verify.flags & BOBCAT_V_FORNEY_PASS) == 0u);
                CHECK(diag_stream.verify.log_post_ratio <= -12 * 65536);
            }
        }

        // 7c. R1-P1-06: 4,096-look 2-copy QR Version batch with look_reports != nullptr in default 512 KiB workspace (winner == 4095)
        {
            static constexpr size_t kQrLooks = 4096u;
            bobcat_golay_short_params_t gp_qv2{};
            gp_qv2.profile = BOBCAT_SHORT_QR_VERSION;
            gp_qv2.algorithm = BOBCAT_SHORT_ML;
            gp_qv2.copies = 2u;
            const uint8_t qv_msg = static_cast<uint8_t>(12u << 2u);
            uint8_t qv_cw[5]{};
            CHECK(bobcat_golay_short_encode(&auto_ctx, &gp_qv2, { &qv_msg, 1u }, ws_span_a, { qv_cw, 5u }) == BOBCAT_OK);

            std::vector<int16_t> qv_sweep(kQrLooks * 36u, 0);
            for (size_t s = 0u; s + 1u < kQrLooks; ++s) {
                for (size_t b = 0u; b < 36u; ++b) {
                    qv_sweep[s * 36u + b] = static_cast<int16_t>(((s + b) & 1u) ? -120 : 120);
                }
            }
            bits_to_llr_i16(qv_cw, 36u, 3200, qv_sweep.data() + (kQrLooks - 1u) * 36u);
            bobcat_verify_policy_t pol_qv = pol;
            pol_qv.fa_bits = 20u;
            pol_qv.odds_bits = 4u;
            int16_t ref64_qv[64];
            for (int i = 0; i < 64; ++i) ref64_qv[i] = 3200;
            bobcat_rx_t rx_qv{ &pol_qv, { qv_sweep.data(), qv_sweep.size(), 16u }, { ref64_qv, 64u, 16u } };
            uint8_t qv_out = 0xEEu;
            bobcat_short_batch_result_t qv_rep{};
            std::vector<bobcat_short_look_t> qv_looks(kQrLooks);
            CHECK(bobcat_short_decode_batch(
                &auto_ctx, &gp_qv2, &rx_qv, kQrLooks, ws_span_a,
                { &qv_out, 1u }, &qv_rep, qv_looks.data(), kQrLooks) == BOBCAT_OK);
            CHECK(qv_out == qv_msg && qv_rep.hypothesis_index == (kQrLooks - 1u));
            CHECK(qv_looks[kQrLooks - 1u].best_metric == 0 && qv_looks[0].best_metric > 0);
        }

        // 8. R2 P1-2: 1-bit Bonferroni effective_looks NP acceptance/rejection boundaries
        //    (a) 64 looks * 2 polarity = 128 -> J=7 on ~27.9988-bit evidence: F=20 accepts, F=21 & F=22 reject!
        //    (b) Non-power-of-two looks=32 -> J=5 accepts vs looks=33 -> J=6 rejects at F=20 on ~25.9988-bit evidence!
        {
            bobcat_golay_short_params_t gp_bf{};
            gp_bf.profile = BOBCAT_SHORT_M17;
            gp_bf.algorithm = BOBCAT_SHORT_ML;
            gp_bf.flags = BOBCAT_SHORT_FLAG_POLARITY_INVARIANT;
            const uint8_t bf_msg[2] = { 0x02u, 0xA0u };
            uint8_t bf_cw[3]{};
            CHECK(bobcat_golay_short_encode(&auto_ctx, &gp_bf, { bf_msg, 2u }, ws_span_a, { bf_cw, 3u }) == BOBCAT_OK);
            std::vector<int16_t> bf_sweep(64u * 24u, 0);
            uint8_t bf_bg[3] = { static_cast<uint8_t>(bf_cw[0] ^ 0xE0u), static_cast<uint8_t>(bf_cw[1] ^ 0x10u), bf_cw[2] };
            for (size_t s = 0u; s < 64u; ++s) {
                bits_to_llr_i16((s == 19u) ? bf_cw : bf_bg, 24u, 4096, bf_sweep.data() + s * 24u);
            }
            int16_t bf_ref[16];
            for (int i = 0; i < 16; ++i) bf_ref[i] = 4096;
            bobcat_verify_policy_t pol_bf_ok = pol;
            pol_bf_ok.fa_bits = 20u; // 20 + ceil(log2(128)) = 27 <= 27.9988 bits -> ACCEPTED
            pol_bf_ok.odds_bits = 6u;
            const bobcat_rx_t rx_bf_ok = { &pol_bf_ok, { bf_sweep.data(), bf_sweep.size(), 16u }, { bf_ref, 16u, 16u } };
            uint8_t bf_out[2]{};
            bobcat_short_batch_result_t bf_rep{};
            CHECK(bobcat_short_decode_batch(&auto_ctx, &gp_bf, &rx_bf_ok, 64u, ws_span_a, { bf_out, 2u }, &bf_rep, nullptr, 0u) == BOBCAT_OK);
            CHECK(bf_rep.verify.accepted == 1u && bf_rep.effective_looks == 128u && bf_rep.hypothesis_index == 19u);

            for (uint32_t rej_fa : { 21u, 22u }) {
                bobcat_verify_policy_t pol_bf_rej = pol_bf_ok;
                pol_bf_rej.fa_bits = rej_fa; // 21 + 7 = 28 > 27.9988 bits -> REJECTED (catches 1-bit undercharge J=6!)
                const bobcat_rx_t rx_bf_rej = { &pol_bf_rej, { bf_sweep.data(), bf_sweep.size(), 16u }, { bf_ref, 16u, 16u } };
                std::memset(bf_out, 0xEE, sizeof(bf_out));
                CHECK(bobcat_short_decode_batch(&auto_ctx, &gp_bf, &rx_bf_rej, 64u, ws_span_a, { bf_out, 2u }, &bf_rep, nullptr, 0u) == BOBCAT_ERR_REJECTED_UNVERIFIED);
                CHECK(bf_out[0] == 0xEEu && bf_out[1] == 0xEEu);
            }

            // Non-power-of-two look boundary: 32 looks (J=5) vs 33 looks (J=6) at fa_bits=20 on 25.9988-bit evidence
            bobcat_golay_short_params_t gp_np2 = gp_bf;
            gp_np2.flags = 0u;
            std::vector<int16_t> np2_sweep(33u * 24u, 0);
            bits_to_llr_i16(bf_cw, 24u, 4096, np2_sweep.data() + 7u * 24u);
            bobcat_verify_policy_t pol_np2 = pol;
            pol_np2.fa_bits = 20u;
            pol_np2.odds_bits = 4u;
            pol_np2.looks = 1u;
            const bobcat_rx_t rx_np32 = { &pol_np2, { np2_sweep.data(), 32u * 24u, 16u }, { bf_ref, 14u, 16u } };
            CHECK(bobcat_short_decode_batch(&auto_ctx, &gp_np2, &rx_np32, 32u, ws_span_a, { bf_out, 2u }, &bf_rep, nullptr, 0u) == BOBCAT_OK);
            CHECK(bf_rep.verify.accepted == 1u && bf_rep.effective_looks == 32u && bf_rep.hypothesis_index == 7u);

            const bobcat_rx_t rx_np33 = { &pol_np2, { np2_sweep.data(), 33u * 24u, 16u }, { bf_ref, 14u, 16u } };
            std::memset(bf_out, 0xDD, sizeof(bf_out));
            CHECK(bobcat_short_decode_batch(&auto_ctx, &gp_np2, &rx_np33, 33u, ws_span_a, { bf_out, 2u }, &bf_rep, nullptr, 0u) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            CHECK(bf_out[0] == 0xDDu && bf_out[1] == 0xDDu);
        }

        // 8b. Part 2 P2-1: Balanced competing-look partition reduction order invariance at 32,768 looks
        //     [0x5412 @ 4096, 0x5411 @ 2560, 0x5415 @ 4096 x 32766] at fa_bits=20, odds_bits=20, 32 refs @ 4096
        //     MUST accept (~20.008 bits >= 20) whether the stronger rival 0x5411 appears first or last!
        {
            auto make_qr15 = [](uint16_t word15, int16_t mag, int16_t *dst15) {
                for (uint32_t b = 0u; b < 15u; ++b) {
                    const uint32_t bit = (word15 >> (14u - b)) & 1u;
                    dst15[b] = bit ? static_cast<int16_t>(-mag) : mag;
                }
            };
            bobcat_golay_short_params_t gp_ord{};
            gp_ord.profile = BOBCAT_SHORT_QR_FORMAT;
            gp_ord.algorithm = BOBCAT_SHORT_ML;
            int16_t ref32_4096[32];
            for (int i = 0; i < 32; ++i) ref32_4096[i] = 4096;
            bobcat_verify_policy_t pol_ord = pol;
            pol_ord.fa_bits = 20u;
            pol_ord.odds_bits = 20u;
            pol_ord.looks = 1u;

            int16_t w_win[15], w_strong[15], w_weak[15];
            make_qr15(0x5412u, 4096, w_win);
            make_qr15(0x5411u, 2560, w_strong);
            make_qr15(0x5415u, 4096, w_weak);

            std::vector<int16_t> ord_sweep(32768u * 15u);
            for (int order = 0; order < 2; ++order) {
                std::memcpy(ord_sweep.data(), w_win, sizeof(w_win));
                for (size_t s = 1u; s < 32768u; ++s) {
                    const bool is_strong = (order == 0) ? (s == 1u) : (s == 32767u);
                    std::memcpy(ord_sweep.data() + s * 15u, is_strong ? w_strong : w_weak, sizeof(w_win));
                }
                const bobcat_rx_t rx_ord = {
                    &pol_ord,
                    { ord_sweep.data(), ord_sweep.size(), 16u },
                    { ref32_4096, 32u, 16u }
                };
                uint8_t ord_out = 0xEEu;
                bobcat_short_batch_result_t ord_rep{};
                CHECK(bobcat_short_decode_batch(&auto_ctx, &gp_ord, &rx_ord, 32768u, ws_span_a, { &ord_out, 1u }, &ord_rep, nullptr, 0u) == BOBCAT_OK);
                CHECK(ord_out == 0u && ord_rep.verify.accepted == 1u && ord_rep.verify.log_post_ratio >= 20 * 65536);
            }
        }

        // 9. B P2-3 & Part 3 P2-1/P2-3/P2-4: Independent scalar oracle for bobcat_llr_accumulate & bobcat_llr_finalize_i8
        //    covering all 4 scaling regimes (zero, identity <=127, intermediate dynamic scaling [254,1,-1] & <= 2629,
        //    and full-scale saturation -32768/-128), w=0/1/255, glare mask, lengths up to 32768 & 32769 rejection
        {
            alignas(4) uint8_t raw_unaligned[8]{};
            int16_t *unaligned_a = reinterpret_cast<int16_t *>(raw_unaligned + 1u);
            int16_t bad_a = 0;
            int8_t bad_f = 0;
            CHECK(bobcat_llr_accumulate(&auto_ctx, &bad_a, &bad_f, nullptr, 0u, 1u) == BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_llr_accumulate(&auto_ctx, unaligned_a, &bad_f, nullptr, 1u, 1u) == BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_llr_accumulate(&auto_ctx, &bad_a, &bad_f, nullptr, BOBCAT_MAX_OBSERVATIONS + 1u, 1u) == BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_llr_accumulate(&auto_ctx, &bad_a, reinterpret_cast<const int8_t *>(&bad_a), nullptr, 1u, 1u) == BOBCAT_ERR_OVERLAP);
            CHECK(bobcat_llr_finalize_i8(&auto_ctx, &bad_a, &bad_f, 0u) == BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_llr_finalize_i8(&auto_ctx, unaligned_a, &bad_f, 1u) == BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_llr_finalize_i8(&auto_ctx, &bad_a, &bad_f, BOBCAT_MAX_OBSERVATIONS + 1u) == BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_llr_finalize_i8(&auto_ctx, &bad_a, reinterpret_cast<int8_t *>(&bad_a), 1u) == BOBCAT_ERR_OVERLAP);

            // Explicit [254, 1, -1] Q15 round-half-up boundary verification (mult_q15 = 16384 -> [127, 1, -1])
            // and unmasked int32-before-clamp order fixture (acc=-32768 + frame={0,+1,+2}*1 -> {-32767,-32767,-32766})
            {
                const int16_t half_in[3] = { 254, 1, -1 };
                const int8_t clamp_frm[3] = { 0, 1, 2 };
                for (const bobcat_context_t &c : active_ctxs) {
                    int8_t half_out[3] = { 0, 0, 0 };
                    CHECK(bobcat_llr_finalize_i8(&c, half_in, half_out, 3u) == BOBCAT_OK);
                    CHECK(half_out[0] == 127 && half_out[1] == 1 && half_out[2] == -1);

                    int16_t clamp_acc[3] = { -32768, -32768, -32768 };
                    CHECK(bobcat_llr_accumulate(&c, clamp_acc, clamp_frm, nullptr, 3u, 1u) == BOBCAT_OK);
                    CHECK(clamp_acc[0] == -32767 && clamp_acc[1] == -32767 && clamp_acc[2] == -32766);
                }
            }

            for (size_t len : { size_t{1}, size_t{7}, size_t{63}, size_t{64}, size_t{1024}, size_t{32768} }) {
                for (int regime = 0; regime < 4; ++regime) {
                    std::vector<int16_t> init_acc(len, 0);
                    std::vector<int8_t> frm(len, 0);
                    std::vector<uint8_t> msk(len, 0u);
                    for (size_t i = 0u; i < len; ++i) {
                        msk[i] = static_cast<uint8_t>((i % 7u == 3u) ? 255u : ((i % 11u == 5u) ? 1u : 0u));
                        if (regime == 0) {
                            // All-zero regime (max_abs == 0)
                            init_acc[i] = 0;
                            frm[i] = 0;
                        } else if (regime == 1) {
                            // Identity / no-rescale regime (max_abs <= 127)
                            init_acc[i] = static_cast<int16_t>(static_cast<int>((i * 31u) % 101u) - 50);
                            frm[i] = static_cast<int8_t>(static_cast<int>((i * 17u) % 51u) - 25);
                        } else if (regime == 2) {
                            // Intermediate dynamic scaling regime (128 <= max_abs < 32767)
                            init_acc[i] = (i == 0u) ? int16_t{254}
                                        : static_cast<int16_t>(static_cast<int>((i * 257u) % 4001u) - 2000);
                            frm[i] = static_cast<int8_t>(static_cast<int>((i * 43u) % 81u) - 40);
                        } else {
                            // Full-scale saturation & extreme two's-complement boundary (-32768 unmasked at i=0!)
                            init_acc[i] = (i == 0u) ? int16_t{-32768}
                                        : ((i == 1u) ? int16_t{32767}
                                        : static_cast<int16_t>(static_cast<int>((i * 19937u) % 60001u) - 30000));
                            frm[i] = (i % 5u == 0u) ? int8_t{-128}
                                   : ((i % 5u == 1u) ? int8_t{127}
                                   : static_cast<int8_t>(static_cast<int>((i * 73u) % 255u) - 127));
                        }
                    }

                    const uint16_t weights_r1[2] = { 0u, 1u };
                    const uint16_t weights_r2[3] = { 0u, 1u, 16u };
                    const uint16_t weights_r3[3] = { 0u, 1u, 255u };
                    const uint16_t *w_ptr = (regime <= 1) ? weights_r1 : ((regime == 2) ? weights_r2 : weights_r3);
                    const size_t w_cnt = (regime <= 1) ? 2u : 3u;

                    for (size_t wi = 0u; wi < w_cnt; ++wi) {
                        const uint16_t w = w_ptr[wi];
                        std::vector<int16_t> ref_acc(len);
                        int32_t max_abs = 0;
                        for (size_t i = 0u; i < len; ++i) {
                            const int32_t base = static_cast<int32_t>(init_acc[i]);
                            int32_t f = static_cast<int32_t>(frm[i]);
                            if (f < -127) f = -127;
                            const int32_t delta = (w == 0u || msk[i] != 0u) ? 0 : (f * static_cast<int32_t>(w));
                            int32_t sum = base + delta;
                            if (sum > 32767) sum = 32767;
                            if (sum < -32767) sum = -32767;
                            ref_acc[i] = static_cast<int16_t>(sum);
                            const int32_t a = (sum < 0) ? -sum : sum;
                            if (a > max_abs) max_abs = a;
                        }
                        std::vector<int8_t> ref_fin(len, 0);
                        if (max_abs <= 127) {
                            for (size_t i = 0u; i < len; ++i) {
                                ref_fin[i] = static_cast<int8_t>(ref_acc[i]);
                            }
                        } else {
                            const uint32_t scale_q15 = static_cast<uint32_t>(
                                ((127u << 15u) + static_cast<uint32_t>(max_abs >> 1)) / static_cast<uint32_t>(max_abs));
                            for (size_t i = 0u; i < len; ++i) {
                                const int32_t v = static_cast<int32_t>(ref_acc[i]);
                                const uint32_t mag = static_cast<uint32_t>(v < 0 ? -v : v);
                                uint32_t sc = (mag * scale_q15 + 16384u) >> 15u;
                                if (sc > 127u) sc = 127u;
                                ref_fin[i] = static_cast<int8_t>(v < 0 ? -static_cast<int32_t>(sc) : static_cast<int32_t>(sc));
                            }
                        }

                        for (const bobcat_context_t &c : active_ctxs) {
                            std::vector<int16_t> got_acc = init_acc;
                            std::vector<int8_t> got_fin(len, int8_t{-128});
                            CHECK(bobcat_llr_accumulate(&c, got_acc.data(), frm.data(), msk.data(), len, w) == BOBCAT_OK);
                            CHECK(got_acc == ref_acc);
                            CHECK(bobcat_llr_finalize_i8(&c, got_acc.data(), got_fin.data(), len) == BOBCAT_OK);
                            CHECK(got_fin == ref_fin);
                        }
                    }
                }
            }
        }
    }

    // -----------------------------------------------------------------------
    // Suite 6: Pure-noise H0 false-accept certification on bobcat_short_decode_batch
    //          (--smoke: 25,000/cell in CTest; --cert: fail-closed >= 3,000,000/cell;
    //           globally indexed per-trial SplitMix64 independent of thread count)
    // -----------------------------------------------------------------------
    {
        uint64_t trials_per_cell = cli_cert ? 3000000ULL : 25000ULL;
        if (cli_trials > 0ULL) {
            trials_per_cell = cli_trials;
        } else if (const char *env_tr = std::getenv("BOBCAT_OPTICAL_H0_TRIALS")) {
            const unsigned long long parsed = std::strtoull(env_tr, nullptr, 10);
            if (parsed > 0ULL) {
                trials_per_cell = static_cast<uint64_t>(parsed);
            }
        }
        if (cli_cert && trials_per_cell < 3000000ULL) {
            std::fprintf(stderr, "FAIL: --cert requires >= 3,000,000 trials/cell, got %llu\n",
                         static_cast<unsigned long long>(trials_per_cell));
            std::abort();
        }
        CHECK(trials_per_cell >= 1000ULL);

        bobcat_verify_policy_t h0_pol{};
        CHECK(bobcat_verify_policy_init(&h0_pol) == BOBCAT_OK);
        h0_pol.fa_bits = 24u;
        h0_pol.odds_bits = 6u;
        h0_pol.looks = 1u;

        GaussQ3Lut lut{};
        CHECK(lut.init(&auto_ctx, h0_pol, std::sqrt(0.5)));

        struct H0Cell {
            const char *name;
            size_t looks;
            uint32_t flags;
            uint64_t coset_mask;
        };
        static const H0Cell kCells[4] = {
            { "batch_L129_plain",   129u, 0u, 0ULL },
            { "batch_L129_pol_inv", 129u, BOBCAT_SHORT_FLAG_POLARITY_INVARIANT | BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE, BOBCAT_GOLAY24_COSET_BALANCED },
            { "batch_L256_plain",   256u, 0u, 0ULL },
            { "batch_L256_pol_inv", 256u, BOBCAT_SHORT_FLAG_POLARITY_INVARIANT | BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE, BOBCAT_GOLAY24_COSET_BALANCED },
        };

        auto hash_full_h0_trial = [](uint64_t tr, const int8_t *data_p, size_t data_n, const int8_t *ref_p, size_t ref_n, int32_t st_code) noexcept -> uint64_t {
            uint64_t h = 0xCBF29CE484222325ULL ^ (tr * 0x9E3779B97F4A7C15ULL);
            auto mix_bytes = [&](const int8_t *p, size_t n) noexcept {
                size_t idx = 0u;
                for (; idx + 8u <= n; idx += 8u) {
                    uint64_t w = 0ULL;
                    std::memcpy(&w, p + idx, 8u);
                    h ^= w;
                    h *= 0x100000001B3ULL;
                }
                for (; idx < n; ++idx) {
                    h ^= static_cast<uint8_t>(p[idx]);
                    h *= 0x100000001B3ULL;
                }
            };
            mix_bytes(data_p, data_n);
            mix_bytes(ref_p, ref_n);
            h ^= static_cast<uint64_t>(static_cast<uint32_t>(st_code));
            h ^= (h >> 30u);
            h *= 0xBF58476D1CE4E5B9ULL;
            h ^= (h >> 27u);
            h *= 0x94D049BB133111EBULL;
            return h ^ (h >> 31u);
        };

        // Self-check: thread-count-independent full-tensor noise digest (1 thread vs 4 threads on 256 trials)
        {
            const uint64_t base0 = bobcat::test_util::b1_trial_seed("m1_opt_batch_h0", kCells[0].name, 24, "release", 0ULL);
            auto run_digest = [&](unsigned nt) -> uint64_t {
                std::atomic<uint64_t> xor_acc{0ULL};
                std::vector<std::thread> ths;
                for (unsigned tid = 0u; tid < nt; ++tid) {
                    ths.emplace_back([&, tid]() {
                        const uint64_t a = (256ULL * tid) / nt;
                        const uint64_t b = (256ULL * (tid + 1u)) / nt;
                        uint64_t loc = 0ULL;
                        std::vector<int8_t> d_s(kCells[0].looks * 24u);
                        int8_t r_s[128]{};
                        for (uint64_t tr = a; tr < b; ++tr) {
                            bobcat::test_util::SplitMix64 tr_rng(base0 ^ (tr * 0x9E3779B97F4A7C15ULL));
                            (void)tr_rng.next();
                            draw_pure_noise_q3(tr_rng, lut, d_s.data(), d_s.size());
                            draw_pure_noise_q3(tr_rng, lut, r_s, 128u);
                            loc ^= hash_full_h0_trial(tr, d_s.data(), d_s.size(), r_s, 128u, BOBCAT_ERR_REJECTED_UNVERIFIED);
                        }
                        xor_acc.fetch_xor(loc, std::memory_order_relaxed);
                    });
                }
                for (auto &th : ths) th.join();
                return xor_acc.load();
            };
            CHECK(run_digest(1u) == run_digest(4u));
        }

        unsigned nthreads = 8u;
        #if defined(__linux__)
        cpu_set_t cpuset;
        CPU_ZERO(&cpuset);
        if (sched_getaffinity(0, sizeof(cpuset), &cpuset) == 0) {
            const int cnt = CPU_COUNT(&cpuset);
            if (cnt > 0) nthreads = static_cast<unsigned>(cnt);
        }
        #else
        const unsigned hw = std::thread::hardware_concurrency();
        if (hw > 0u) nthreads = (hw > 64u) ? 64u : hw;
        #endif

        for (const H0Cell &cell : kCells) {
            const uint64_t cell_base_seed =
                bobcat::test_util::b1_trial_seed("m1_opt_batch_h0", cell.name, 24, "release", 0ULL);

            bobcat_golay_short_params_t gp{};
            gp.profile = BOBCAT_SHORT_M17;
            gp.algorithm = BOBCAT_SHORT_ML;
            gp.flags = cell.flags;
            gp.coset_mask = cell.coset_mask;

            std::atomic<uint64_t> false_accepts{0ULL};
            std::atomic<uint64_t> bad_statuses{0ULL};
            std::atomic<uint64_t> mutations{0ULL};
            std::atomic<uint64_t> tensor_digest{0ULL};

            std::vector<std::thread> workers;
            for (unsigned tid = 0u; tid < nthreads; ++tid) {
                workers.emplace_back([&, tid]() {
                    std::vector<uint8_t> tws(bobcat::golay::kGolayShortWorkspaceBytes + 64u, 0u);
                    uint8_t *tws64 = reinterpret_cast<uint8_t *>(
                        (reinterpret_cast<uintptr_t>(tws.data()) + 63u) & ~uintptr_t{63u});
                    const bobcat_rw_t tws_span = { tws64, bobcat::golay::kGolayShortWorkspaceBytes };

                    std::vector<int8_t> data_q3(cell.looks * 24u, 0);
                    int8_t ref_q3[128]{};
                    uint8_t sink_data[2] = { 0xA5u, 0x5Au };
                    bobcat_short_batch_result_t sink_rep{};
                    std::memset(&sink_rep, 0x5A, sizeof(sink_rep));

                    const uint64_t t0 = (trials_per_cell * static_cast<uint64_t>(tid)) / static_cast<uint64_t>(nthreads);
                    const uint64_t t1 = (trials_per_cell * static_cast<uint64_t>(tid + 1u)) / static_cast<uint64_t>(nthreads);

                    uint64_t l_fa = 0ULL;
                    uint64_t l_err = 0ULL;
                    uint64_t l_mut = 0ULL;
                    uint64_t l_dig = 0ULL;

                    for (uint64_t tr = t0; tr < t1; ++tr) {
                        bobcat::test_util::SplitMix64 rng(cell_base_seed ^ (tr * 0x9E3779B97F4A7C15ULL));
                        (void)rng.next();
                        draw_pure_noise_q3(rng, lut, data_q3.data(), data_q3.size());
                        draw_pure_noise_q3(rng, lut, ref_q3, 128u);

                        const bobcat_rx_t rx = {
                            &h0_pol,
                            { data_q3.data(), data_q3.size(), 8u },
                            { ref_q3, 128u, 8u }
                        };
                        const bobcat_status_t st = bobcat_short_decode_batch(
                            &auto_ctx, &gp, &rx, cell.looks, tws_span,
                            { sink_data, sizeof(sink_data) }, &sink_rep, nullptr, 0u);
                        l_dig ^= hash_full_h0_trial(tr, data_q3.data(), data_q3.size(), ref_q3, 128u, static_cast<int32_t>(st));
                        if (st == BOBCAT_OK) {
                            ++l_fa;
                            sink_data[0] = 0xA5u;
                            sink_data[1] = 0x5Au;
                            std::memset(&sink_rep, 0x5A, sizeof(sink_rep));
                        } else if (st != BOBCAT_ERR_REJECTED_UNVERIFIED && st != BOBCAT_ERR_UNCORRECTABLE) {
                            ++l_err;
                        } else {
                            if (sink_data[0] != 0xA5u || sink_data[1] != 0x5Au) {
                                ++l_mut;
                            }
                            const auto *rp = reinterpret_cast<const uint8_t *>(&sink_rep);
                            for (size_t b = 0u; b < sizeof(sink_rep); ++b) {
                                if (rp[b] != 0x5Au) {
                                    ++l_mut;
                                    break;
                                }
                            }
                        }
                    }
                    false_accepts.fetch_add(l_fa, std::memory_order_relaxed);
                    bad_statuses.fetch_add(l_err, std::memory_order_relaxed);
                    mutations.fetch_add(l_mut, std::memory_order_relaxed);
                    tensor_digest.fetch_xor(l_dig, std::memory_order_relaxed);
                });
            }
            for (auto &th : workers) {
                th.join();
            }
            CHECK(bad_statuses.load() == 0ULL);
            CHECK(mutations.load() == 0ULL);
            CHECK(false_accepts.load() == 0ULL);
            std::printf("  H0 %-18s: %llu trials (%llu looks, digest=%016llx) -> 0 false accepts, 0 mutations\n",
                        cell.name,
                        static_cast<unsigned long long>(trials_per_cell),
                        static_cast<unsigned long long>(trials_per_cell * cell.looks),
                        static_cast<unsigned long long>(tensor_digest.load()));
        }
    }

    // Optional single-core p50 latency measurement (--bench or BOBCAT_OPTICAL_BENCH=1)
    const char *env_bench = std::getenv("BOBCAT_OPTICAL_BENCH");
    if (cli_bench || (env_bench != nullptr && env_bench[0] == '1')) {
        #if defined(__linux__)
        {
            cpu_set_t cur_set, pin_set;
            CPU_ZERO(&cur_set);
            CPU_ZERO(&pin_set);
            if (sched_getaffinity(0, sizeof(cur_set), &cur_set) == 0 && CPU_COUNT(&cur_set) > 1) {
                for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
                    if (CPU_ISSET(cpu, &cur_set)) {
                        CPU_SET(cpu, &pin_set);
                        (void)sched_setaffinity(0, sizeof(pin_set), &pin_set);
                        break;
                    }
                }
            }
        }
        #endif
        bobcat_golay_short_params_t gp{};
        gp.profile = BOBCAT_SHORT_M17;
        gp.algorithm = BOBCAT_SHORT_ML;
        gp.flags = BOBCAT_SHORT_FLAG_POLARITY_INVARIANT | BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE;
        gp.coset_mask = BOBCAT_GOLAY24_COSET_BALANCED;

        const uint8_t msg[2] = { 0x17u, 0xF0u };
        uint8_t cw[3]{};
        CHECK(bobcat_golay_short_encode(&auto_ctx, &gp, { msg, 2u }, ws_span_a, { cw, 3u }) == BOBCAT_OK);

        uint64_t chk = 0ULL;
        for (size_t looks : { size_t{129}, size_t{256} }) {
            std::vector<int8_t> sweep(looks * 24u, 0);
            for (size_t s = 0u; s < looks; ++s) {
                if (s == looks / 2u) {
                    bits_to_llr_i8(cw, 24u, -96, sweep.data() + s * 24u);
                } else {
                    uint8_t bg[3] = { static_cast<uint8_t>(cw[0] ^ 0xE0u), cw[1], cw[2] };
                    const size_t f3 = 3u + (s % 21u);
                    bg[f3 >> 3u] ^= static_cast<uint8_t>(1u << (7u - (f3 & 7u)));
                    bits_to_llr_i8(bg, 24u, 88, sweep.data() + s * 24u);
                }
            }
            bobcat_verify_policy_t bpol = pol;
            bpol.fa_bits = 24u;
            bpol.odds_bits = 8u;
            const bobcat_rx_t rx = { &bpol, { sweep.data(), sweep.size(), 8u }, { ref8, 32u, 8u } };
            uint8_t out[2]{};
            bobcat_short_batch_result_t brep{};
            for (int w = 0; w < 200; ++w) {
                CHECK(bobcat_short_decode_batch(&auto_ctx, &gp, &rx, looks, ws_span_a, { out, 2u }, &brep, nullptr, 0u) == BOBCAT_OK);
                CHECK(out[0] == msg[0] && out[1] == msg[1] && brep.verify.accepted == 1u);
                chk ^= static_cast<uint64_t>(out[0]) + brep.hypothesis_index;
            }
            std::vector<double> samples_ns(501);
            for (size_t it = 0u; it < samples_ns.size(); ++it) {
                const auto t0 = std::chrono::steady_clock::now();
                for (int rep_i = 0; rep_i < 8; ++rep_i) {
                    const bobcat_status_t st_b =
                        bobcat_short_decode_batch(&auto_ctx, &gp, &rx, looks, ws_span_a, { out, 2u }, &brep, nullptr, 0u);
                    CHECK(st_b == BOBCAT_OK && brep.verify.accepted == 1u);
                    chk += static_cast<uint64_t>(out[1]) + brep.hypothesis_index;
                }
                const auto t1 = std::chrono::steady_clock::now();
                samples_ns[it] = std::chrono::duration<double, std::nano>(t1 - t0).count() / 8.0;
            }
            std::sort(samples_ns.begin(), samples_ns.end());
            const double p50 = samples_ns[samples_ns.size() / 2u];
            std::printf("  BENCH [%s] short_decode_batch(Golay24, L=%zu, POLARITY_INVARIANT): p50 = %.1f ns (%.2f ns/look)\n",
                        bobcat_sd_isa_name(static_cast<bobcat_isa_t>(auto_ctx.active_isa)),
                        looks, p50, p50 / static_cast<double>(looks));
        }


        // 8-frame glare-masked LLR stacking (12.5% glare mask, unsaturated vs saturated) + finalize_i8,
        // verified element-for-element against the independent scalar reference oracle
        for (size_t len : { size_t{3096}, size_t{6144} }) {
            std::vector<int16_t> acc_init(len), acc_unsat(len), acc_sat(len);
            std::vector<int8_t> frames[8];
            for (int f = 0; f < 8; ++f) {
                frames[f].resize(len);
            }
            std::vector<uint8_t> msk(len);
            for (size_t i = 0u; i < len; ++i) {
                acc_init[i] = static_cast<int16_t>(static_cast<int>((i * 29u) % 201u) - 100);
                msk[i] = static_cast<uint8_t>(((i & 7u) == 3u) ? 1u : 0u); // 12.5% glare-masked pixels
                for (int f = 0; f < 8; ++f) {
                    const int v = static_cast<int>(((i * 17u + static_cast<size_t>(f) * 31u) % 61u)) - 30;
                    frames[f][i] = static_cast<int8_t>((v == 0) ? 15 : v);
                }
            }

            // Compute exact expected 8-frame unsaturated & saturated outputs via independent scalar oracle
            std::vector<int16_t> exp_unsat = acc_init;
            std::vector<int16_t> exp_sat(len, 32500);
            for (int f = 0; f < 8; ++f) {
                for (size_t i = 0u; i < len; ++i) {
                    const int32_t fv = std::max(-127, static_cast<int32_t>(frames[f][i]));
                    if (msk[i] == 0u) {
                        exp_unsat[i] = static_cast<int16_t>(std::clamp(static_cast<int32_t>(exp_unsat[i]) + fv * 4, -32767, 32767));
                        exp_sat[i] = static_cast<int16_t>(std::clamp(static_cast<int32_t>(exp_sat[i]) + std::abs(fv) * 64, -32767, 32767));
                    }
                }
            }
            int32_t exp_max_abs = 0;
            for (size_t i = 0u; i < len; ++i) {
                const int32_t a = std::abs(static_cast<int32_t>(exp_unsat[i]));
                if (a > exp_max_abs) exp_max_abs = a;
            }
            CHECK(exp_max_abs > 127 && exp_max_abs < 32767);
            std::vector<int8_t> exp_fin(len, 0);
            const uint32_t exp_mult_q15 = static_cast<uint32_t>(
                ((127u << 15u) + static_cast<uint32_t>(exp_max_abs >> 1)) / static_cast<uint32_t>(exp_max_abs));
            for (size_t i = 0u; i < len; ++i) {
                const int32_t v = static_cast<int32_t>(exp_unsat[i]);
                const uint32_t mag = static_cast<uint32_t>(v < 0 ? -v : v);
                const uint32_t sc = std::min(127u, (mag * exp_mult_q15 + 16384u) >> 15u);
                exp_fin[i] = static_cast<int8_t>(v < 0 ? -static_cast<int32_t>(sc) : static_cast<int32_t>(sc));
            }

            std::vector<int8_t> frames_pos[8];
            for (int f = 0; f < 8; ++f) {
                frames_pos[f].resize(len);
                for (size_t i = 0u; i < len; ++i) {
                    const int32_t fv = std::max(-127, static_cast<int32_t>(frames[f][i]));
                    frames_pos[f][i] = static_cast<int8_t>(std::abs(fv));
                }
            }

            std::vector<int8_t> fin(len, 0);
            std::vector<double> unsat_ns(1001), sat_ns(1001), fin_ns(1001);
            for (size_t it = 0u; it < unsat_ns.size(); ++it) {
                std::memcpy(acc_unsat.data(), acc_init.data(), len * sizeof(int16_t));
                const auto t0 = std::chrono::steady_clock::now();
                for (int f = 0; f < 8; ++f) {
                    CHECK(bobcat_llr_accumulate(&auto_ctx, acc_unsat.data(), frames[f].data(), msk.data(), len, 4u) == BOBCAT_OK);
                }
                const auto t1 = std::chrono::steady_clock::now();
                unsat_ns[it] = std::chrono::duration<double, std::nano>(t1 - t0).count() / 8.0;

                std::fill(acc_sat.begin(), acc_sat.end(), int16_t{32500});
                const auto t2 = std::chrono::steady_clock::now();
                for (int f = 0; f < 8; ++f) {
                    CHECK(bobcat_llr_accumulate(&auto_ctx, acc_sat.data(), frames_pos[f].data(), msk.data(), len, 64u) == BOBCAT_OK);
                }
                const auto t3 = std::chrono::steady_clock::now();
                sat_ns[it] = std::chrono::duration<double, std::nano>(t3 - t2).count() / 8.0;

                const auto t4 = std::chrono::steady_clock::now();
                for (int r = 0; r < 8; ++r) {
                    CHECK(bobcat_llr_finalize_i8(&auto_ctx, acc_unsat.data(), fin.data(), len) == BOBCAT_OK);
                }
                const auto t5 = std::chrono::steady_clock::now();
                fin_ns[it] = std::chrono::duration<double, std::nano>(t5 - t4).count() / 8.0;
            }
            CHECK(acc_unsat == exp_unsat);
            CHECK(acc_sat == exp_sat);
            CHECK(fin == exp_fin);
            chk ^= static_cast<uint64_t>(static_cast<uint16_t>(acc_unsat[0])) ^
                   static_cast<uint64_t>(static_cast<uint16_t>(acc_sat[0])) ^
                   static_cast<uint64_t>(static_cast<uint8_t>(fin[0]));
            std::sort(unsat_ns.begin(), unsat_ns.end());
            std::sort(sat_ns.begin(), sat_ns.end());
            std::sort(fin_ns.begin(), fin_ns.end());
            std::printf("  BENCH [%s] llr_accumulate_8frame_glare12p5(N=%zu): unsat p50 = %.1f ns, sat p50 = %.1f ns | finalize_i8(N=%zu): p50 = %.1f ns\n",
                        bobcat_sd_isa_name(static_cast<bobcat_isa_t>(auto_ctx.active_isa)),
                        len, unsat_ns[unsat_ns.size() / 2u], sat_ns[sat_ns.size() / 2u],
                        len, fin_ns[fin_ns.size() / 2u]);
        }
        g_optical_bench_sink = chk;
    }

    std::printf("PASS: test_golay_optical_batch (all 7 suites passed across %zu ISAs)\n", active_ctxs.size());
    return 0;
}
