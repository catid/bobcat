/*
 * Bobcat (BOBCAT_1.0) — Multi-hypothesis short-code batch, coset/polarity, LLR stacker & encoder symmetry tests
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "core/dispatch.hpp"
#include "golay/internal.hpp"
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
        return bobcat_quantize(ctx, &pol, { q12_table.data(), 32768u * sizeof(int16_t) }, 8u, { q3, 32768u }) == BOBCAT_OK &&
               bobcat_quantize(ctx, &pol, { q12_table.data() + 32768u, 32768u * sizeof(int16_t) }, 8u, { q3 + 32768u, 32768u }) == BOBCAT_OK;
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

int main() {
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
    CHECK(bobcat_context_init(&scalar_ctx, sizeof(scalar_ctx), BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);

    for (bobcat_isa_t isa : kAllIsas) {
        bobcat_context_t c{};
        const bobcat_status_t st = bobcat_context_init(&c, sizeof(c), isa, 0u);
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
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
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
        gp_full.struct_bytes = sizeof(gp_full);
        gp_full.abi_version = BOBCAT_ABI_VERSION;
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
            bobcat_result_t hrep{};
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

                const bobcat_rx_t rx = { &pol, { llr, 24u, 16u, 0u }, { ref16, 32u, 16u, 0u } };
                uint8_t out_s[2] = { 0u, 0u };
                bobcat_result_t srep{};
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
        gp.struct_bytes = sizeof(gp);
        gp.abi_version = BOBCAT_ABI_VERSION;
        gp.profile = BOBCAT_SHORT_M17;
        gp.algorithm = BOBCAT_SHORT_ML;
        gp.flags = BOBCAT_SHORT_FLAG_POLARITY_INVARIANT | BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE;
        gp.coset_mask = BOBCAT_GOLAY24_COSET_BALANCED;

        // Hard all-0 and all-1 DC bytes have minimum distance >= 4 from balanced Golay coset -> UNCORRECTABLE!
        const uint8_t dc0[3] = { 0x00u, 0x00u, 0x00u };
        const uint8_t dc1[3] = { 0xFFu, 0xFFu, 0xFFu };
        uint8_t sentinel2[2] = { 0xEEu, 0xEEu };
        bobcat_result_t hrep{};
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
        const size_t page_sz = static_cast<size_t>(sysconf(_SC_PAGESIZE));
        const size_t map_bytes = ((kLooks * sizeof(bobcat_short_look_t) + 4096u + page_sz - 1u) / page_sz) * page_sz;
        void *ro_mem = mmap(nullptr, map_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(ro_mem != MAP_FAILED);
        std::memset(ro_mem, 0xDD, map_bytes);
        CHECK(mprotect(ro_mem, map_bytes, PROT_READ) == 0);

        uint8_t *ro_data = static_cast<uint8_t *>(ro_mem);
        auto *ro_brep = reinterpret_cast<bobcat_short_batch_result_t *>(ro_data + 64u);
        auto *ro_looks = reinterpret_cast<bobcat_short_look_t *>(ro_data + 256u);

        for (const auto &sw : dc_sweeps) {
            const bobcat_rx_t rx = { &pol, { sw.data(), sw.size(), 8u, 0u }, { ref8, 32u, 8u, 0u } };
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
                gp.struct_bytes = sizeof(gp);
                gp.abi_version = BOBCAT_ABI_VERSION;
                gp.profile = prof;
                gp.algorithm = ((prof == BOBCAT_SHORT_POCSAG31 || prof == BOBCAT_SHORT_POCSAG32) && (tc & 1u) != 0u)
                    ? BOBCAT_SHORT_CHASE
                    : BOBCAT_SHORT_ML;
                gp.uap = (prof == BOBCAT_SHORT_BT_HEC) ? 0x47u
                       : ((prof == BOBCAT_SHORT_TC63 && (tc & 1u) != 0u) ? static_cast<uint32_t>(BOBCAT_TC63_IGNORE_FILLER) : 0u);
                gp.flags = BOBCAT_SHORT_FLAG_POLARITY_INVARIANT;
                const uint64_t eff_mask_bits = (prof == BOBCAT_SHORT_TC63 && gp.uap != 0u)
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

                const size_t n_looks = (prof == BOBCAT_SHORT_M17 && tc == 0u) ? 512u
                                     : ((prof == BOBCAT_SHORT_M17 && tc == 1u) ? 129u : 17u);
                const size_t win_idx = (tc * 37u + 5u) % n_looks;
                const bool flip_pol = ((tc & 2u) != 0u);

                std::vector<int16_t> sweep(n_looks * geom.obs_bits, 0);
                for (size_t s = 0u; s < n_looks; ++s) {
                    int16_t *dst = sweep.data() + s * geom.obs_bits;
                    if (s == win_idx) {
                        bits_to_llr_i16(cw_ref, geom.obs_bits, 2200, dst);
                        if (flip_pol) {
                            for (uint32_t j = 0u; j < geom.obs_bits; ++j) {
                                dst[j] = static_cast<int16_t>(-dst[j]);
                            }
                        }
                        dst[tc % geom.obs_bits] = static_cast<int16_t>(-dst[tc % geom.obs_bits] / 8);
                    } else {
                        for (uint32_t j = 0u; j < geom.obs_bits; ++j) {
                            dst[j] = static_cast<int16_t>((static_cast<int>((s * 13u + j * 7u) % 9u) - 4) * 32);
                        }
                    }
                }

                bobcat_verify_policy_t bpol = pol;
                bpol.odds_bits = 4u;
                const bobcat_rx_t rx = {
                    &bpol,
                    { sweep.data(), sweep.size(), 16u, 0u },
                    { ref16, 32u, 16u, 0u }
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
            bobcat_qr_header_params_t qf{};
            qf.struct_bytes = sizeof(qf);
            qf.abi_version = BOBCAT_ABI_VERSION;
            qf.profile = BOBCAT_QR_FORMAT;
            qf.copies = copies;
            const uint32_t fbits = copies * 15u;
            const size_t fbytes = (fbits + 7u) / 8u;

            for (uint32_t v = 0u; v < 32u; ++v) {
                uint8_t cw[5]{};
                CHECK(bobcat_qr_header_encode(&auto_ctx, &qf, static_cast<uint8_t>(v), ws_span_a, { cw, fbytes }) == BOBCAT_OK);
                int16_t llr[36]{};
                bits_to_llr_i16(cw, fbits, 2200, llr);
                const bobcat_rx_t rx = { &pol, { llr, fbits, 16u, 0u }, { ref16, 32u, 16u, 0u } };
                uint8_t dec = 0xFFu;
                bobcat_result_t rep{};
                CHECK(bobcat_qr_header_decode_soft(&auto_ctx, &qf, &rx, ws_span_a, &dec, &rep) == BOBCAT_OK);
                CHECK(dec == v && rep.verify.accepted == 1u);
            }
            uint8_t bad_cw[5]{};
            CHECK(bobcat_qr_header_encode(&auto_ctx, &qf, 32u, ws_span_a, { bad_cw, fbytes }) == BOBCAT_ERR_INVALID_ARG);

            bobcat_qr_header_params_t qv = qf;
            qv.profile = BOBCAT_QR_VERSION;
            const uint32_t vbits = copies * 18u;
            const size_t vbytes = (vbits + 7u) / 8u;
            for (uint32_t v = 7u; v <= 40u; ++v) {
                uint8_t cw[5]{};
                CHECK(bobcat_qr_header_encode(&auto_ctx, &qv, static_cast<uint8_t>(v), ws_span_a, { cw, vbytes }) == BOBCAT_OK);
                int16_t llr[36]{};
                bits_to_llr_i16(cw, vbits, 2200, llr);
                const bobcat_rx_t rx = { &pol, { llr, vbits, 16u, 0u }, { ref16, 32u, 16u, 0u } };
                uint8_t dec = 0xFFu;
                bobcat_result_t rep{};
                CHECK(bobcat_qr_header_decode_soft(&auto_ctx, &qv, &rx, ws_span_a, &dec, &rep) == BOBCAT_OK);
                CHECK(dec == v && rep.verify.accepted == 1u);
            }
            CHECK(bobcat_qr_header_encode(&auto_ctx, &qv, 6u, ws_span_a, { bad_cw, vbytes }) == BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_qr_header_encode(&auto_ctx, &qv, 41u, ws_span_a, { bad_cw, vbytes }) == BOBCAT_ERR_INVALID_ARG);
        }

        bobcat_context_t exp_ctx{};
        CHECK(bobcat_context_init(&exp_ctx, sizeof(exp_ctx), BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);
        bobcat_adsb_params_t ap{};
        ap.struct_bytes = sizeof(ap);
        ap.abi_version = BOBCAT_ABI_VERSION;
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
        const bobcat_rx_t arx = { &apol, { adsb_llr, 112u, 16u, 0u }, { ref16, 16u, 16u, 0u } };
        uint8_t df17_rec[14]{};
        bobcat_result_t arep{};
        CHECK(bobcat_adsb_decode(&exp_ctx, &ap, &arx, { adsb_sums, sizeof(adsb_sums) }, ws_span_a, { df17_rec, 14u }, &arep) == BOBCAT_OK);
        CHECK(std::memcmp(df17_rec, df17_out, 14u) == 0 && arep.verify.accepted == 1u);

        const uint8_t df11_in[4] = { 0x59u, 0xABu, 0xCDu, 0xEFu };
        uint8_t df11_out[7]{};
        CHECK(bobcat_adsb_encode(&exp_ctx, &ap, { df11_in, 4u }, ws_span_a, { df11_out, 7u }) == BOBCAT_OK);
        CHECK(std::memcmp(df11_out, df11_in, 4u) == 0);

        bobcat_rfid_params_t rq{};
        rq.struct_bytes = sizeof(rq);
        rq.abi_version = BOBCAT_ABI_VERSION;
        rq.profile = BOBCAT_RFID_QUERY;
        const uint8_t q_in[3] = { 0x80u, 0x00u, 0x00u };
        uint8_t q_out[3]{};
        CHECK(bobcat_rfid_encode(&auto_ctx, &rq, { q_in, 3u }, ws_span_a, { q_out, 3u }) == BOBCAT_OK);
        CHECK(q_out[0] == 0x80u && q_out[1] == 0x00u && q_out[2] == 0x40u);

        const uint8_t epc_in[14] = { 0x30u, 0x00u, 0x00u, 0x01u, 0x02u, 0x03u, 0x04u, 0x05u, 0x06u, 0x07u, 0x08u, 0x09u, 0x0Au, 0x0Bu };
        for (uint32_t lc : { uint32_t{BOBCAT_FM0}, uint32_t{BOBCAT_MILLER} }) {
            bobcat_rfid_params_t re{};
            re.struct_bytes = sizeof(re);
            re.abi_version = BOBCAT_ABI_VERSION;
            re.profile = BOBCAT_RFID_EPC;
            re.line.struct_bytes = sizeof(re.line);
            re.line.abi_version = BOBCAT_ABI_VERSION;
            re.line.line_code = lc;
            re.line.data_bits = 128u;
            re.line.m = (lc == BOBCAT_FM0) ? 1u : 4u;
            re.line.list = 16u;

            uint8_t coded32[32]{};
            CHECK(bobcat_rfid_encode(&auto_ctx, &re, { epc_in, 14u }, ws_span_a, { coded32, 32u }) == BOBCAT_OK);
            int16_t rllr[256]{};
            bits_to_llr_i16(coded32, 256u, 3200, rllr);
            bobcat_verify_policy_t rpol = pol;
            rpol.odds_bits = 10u;
            const bobcat_rx_t rrx = { &rpol, { rllr, 256u, 16u, 0u }, { ref16, 16u, 16u, 0u } };
            uint8_t epc_rec[14]{};
            bobcat_result_t rrep{};
            CHECK(bobcat_rfid_decode(&auto_ctx, &re, &rrx, ws_span_a, { epc_rec, 14u }, &rrep) == BOBCAT_OK);
            CHECK(std::memcmp(epc_rec, epc_in, 14u) == 0 && rrep.verify.accepted == 1u);
        }
    }

    // -----------------------------------------------------------------------
    // Suite 6: Pure-noise H0 false-accept certification on bobcat_short_decode_batch
    //          (L = 129 & L = 256, plain & POLARITY_INVARIANT + balanced coset)
    // -----------------------------------------------------------------------
    {
        uint64_t trials_per_cell = 25000ULL;
        if (const char *env_tr = std::getenv("BOBCAT_OPTICAL_H0_TRIALS")) {
            const unsigned long long parsed = std::strtoull(env_tr, nullptr, 10);
            if (parsed >= 1000ULL) {
                trials_per_cell = static_cast<uint64_t>(parsed);
            }
        }

        bobcat_verify_policy_t h0_pol{};
        CHECK(bobcat_verify_policy_init(&h0_pol, sizeof(h0_pol)) == BOBCAT_OK);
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

        const unsigned hw = std::thread::hardware_concurrency();
        const unsigned nthreads = (hw == 0u) ? 8u : (hw > 64u ? 64u : hw);

        for (const H0Cell &cell : kCells) {
            bobcat_golay_short_params_t gp{};
            gp.struct_bytes = sizeof(gp);
            gp.abi_version = BOBCAT_ABI_VERSION;
            gp.profile = BOBCAT_SHORT_M17;
            gp.algorithm = BOBCAT_SHORT_ML;
            gp.flags = cell.flags;
            gp.coset_mask = cell.coset_mask;

            std::atomic<uint64_t> false_accepts{0ULL};
            std::atomic<uint64_t> bad_statuses{0ULL};
            std::atomic<uint64_t> mutations{0ULL};

            std::vector<std::thread> workers;
            for (unsigned tid = 0u; tid < nthreads; ++tid) {
                workers.emplace_back([&, tid]() {
                    std::vector<uint8_t> tws(bobcat::golay::kGolayShortWorkspaceBytes + 64u, 0u);
                    uint8_t *tws64 = reinterpret_cast<uint8_t *>(
                        (reinterpret_cast<uintptr_t>(tws.data()) + 63u) & ~uintptr_t{63u});
                    const bobcat_rw_t tws_span = { tws64, bobcat::golay::kGolayShortWorkspaceBytes };

                    const uint64_t t0 = (trials_per_cell * tid) / nthreads;
                    const uint64_t t1 = (trials_per_cell * (tid + 1u)) / nthreads;
                    bobcat::test_util::SplitMix64 rng(
                        bobcat::test_util::b1_trial_seed("m1_opt_batch_h0", cell.name, 24, "release", t0));

                    std::vector<int8_t> data_q3(cell.looks * 24u);
                    alignas(64) int8_t ref_q3[128];
                    uint8_t sink_data[2] = { 0xA5u, 0x5Au };
                    bobcat_short_batch_result_t sink_rep{};
                    std::memset(&sink_rep, 0x5A, sizeof(sink_rep));

                    uint64_t l_fa = 0ULL, l_err = 0ULL, l_mut = 0ULL;
                    for (uint64_t tr = t0; tr < t1; ++tr) {
                        if ((tr - t0) % 4096ULL == 0ULL && tr != t0) {
                            rng = bobcat::test_util::SplitMix64(
                                bobcat::test_util::b1_trial_seed("m1_opt_batch_h0", cell.name, 24, "release", tr));
                        }
                        draw_pure_noise_q3(rng, lut, data_q3.data(), data_q3.size());
                        draw_pure_noise_q3(rng, lut, ref_q3, 128u);

                        const bobcat_rx_t rx = {
                            &h0_pol,
                            { data_q3.data(), data_q3.size(), 8u, 0u },
                            { ref_q3, 128u, 8u, 0u }
                        };
                        const bobcat_status_t st = bobcat_short_decode_batch(
                            &auto_ctx, &gp, &rx, cell.looks, tws_span,
                            { sink_data, sizeof(sink_data) }, &sink_rep, nullptr, 0u);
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
                });
            }
            for (auto &th : workers) {
                th.join();
            }
            CHECK(bad_statuses.load() == 0ULL);
            CHECK(mutations.load() == 0ULL);
            CHECK(false_accepts.load() == 0ULL);
            std::printf("  H0 %-18s: %llu trials (%llu looks) -> 0 false accepts, 0 mutations\n",
                        cell.name,
                        static_cast<unsigned long long>(trials_per_cell),
                        static_cast<unsigned long long>(trials_per_cell * cell.looks));
        }
    }

    // Optional single-core p50 latency measurement (BOBCAT_OPTICAL_BENCH=1)
    if (const char *env_bench = std::getenv("BOBCAT_OPTICAL_BENCH"); env_bench != nullptr && env_bench[0] == '1') {
        bobcat_golay_short_params_t gp{};
        gp.struct_bytes = sizeof(gp);
        gp.abi_version = BOBCAT_ABI_VERSION;
        gp.profile = BOBCAT_SHORT_M17;
        gp.algorithm = BOBCAT_SHORT_ML;
        gp.flags = BOBCAT_SHORT_FLAG_POLARITY_INVARIANT | BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE;
        gp.coset_mask = BOBCAT_GOLAY24_COSET_BALANCED;

        const uint8_t msg[2] = { 0x17u, 0xF0u };
        uint8_t cw[3]{};
        CHECK(bobcat_golay_short_encode(&auto_ctx, &gp, { msg, 2u }, ws_span_a, { cw, 3u }) == BOBCAT_OK);

        for (size_t looks : { size_t{129}, size_t{256} }) {
            std::vector<int8_t> sweep(looks * 24u, 0);
            for (size_t s = 0u; s < looks; ++s) {
                if (s == looks / 2u) {
                    bits_to_llr_i8(cw, 24u, -96, sweep.data() + s * 24u);
                } else {
                    for (uint32_t j = 0u; j < 24u; ++j) {
                        sweep[s * 24u + j] = static_cast<int8_t>(((s + j) % 5u) - 2);
                    }
                }
            }
            bobcat_verify_policy_t bpol = pol;
            bpol.fa_bits = 24u;
            const bobcat_rx_t rx = { &bpol, { sweep.data(), sweep.size(), 8u, 0u }, { ref8, 32u, 8u, 0u } };
            uint8_t out[2]{};
            bobcat_short_batch_result_t brep{};
            for (int w = 0; w < 500; ++w) {
                CHECK(bobcat_short_decode_batch(&auto_ctx, &gp, &rx, looks, ws_span_a, { out, 2u }, &brep, nullptr, 0u) == BOBCAT_OK);
            }
            std::vector<double> samples_ns(2001);
            for (size_t it = 0u; it < samples_ns.size(); ++it) {
                const auto t0 = std::chrono::steady_clock::now();
                for (int rep_i = 0; rep_i < 16; ++rep_i) {
                    (void)bobcat_short_decode_batch(&auto_ctx, &gp, &rx, looks, ws_span_a, { out, 2u }, &brep, nullptr, 0u);
                }
                const auto t1 = std::chrono::steady_clock::now();
                samples_ns[it] = std::chrono::duration<double, std::nano>(t1 - t0).count() / 16.0;
            }
            std::sort(samples_ns.begin(), samples_ns.end());
            const double p50 = samples_ns[samples_ns.size() / 2u];
            std::printf("  BENCH [%s] short_decode_batch(Golay24, L=%zu, POLARITY_INVARIANT): p50 = %.1f ns (%.2f ns/look)\n",
                        bobcat_isa_name(static_cast<bobcat_isa_t>(auto_ctx.active_isa)),
                        looks, p50, p50 / static_cast<double>(looks));
        }

        // LLR accumulate + finalize_i8 at len = 3096 (129 * 24) and len = 6144 (256 * 24)
        for (size_t len : { size_t{3096}, size_t{6144} }) {
            std::vector<int16_t> acc(len, 100);
            std::vector<int8_t> frm(len, 45);
            std::vector<uint8_t> msk(len, 0u);
            std::vector<int8_t> fin(len, 0);
            std::vector<double> acc_ns(2001), fin_ns(2001);
            for (size_t it = 0u; it < acc_ns.size(); ++it) {
                const auto t0 = std::chrono::steady_clock::now();
                for (int r = 0; r < 64; ++r) {
                    (void)bobcat_llr_accumulate(&auto_ctx, acc.data(), frm.data(), msk.data(), len, 4u);
                }
                const auto t1 = std::chrono::steady_clock::now();
                acc_ns[it] = std::chrono::duration<double, std::nano>(t1 - t0).count() / 64.0;

                const auto t2 = std::chrono::steady_clock::now();
                for (int r = 0; r < 64; ++r) {
                    (void)bobcat_llr_finalize_i8(&auto_ctx, acc.data(), fin.data(), len);
                }
                const auto t3 = std::chrono::steady_clock::now();
                fin_ns[it] = std::chrono::duration<double, std::nano>(t3 - t2).count() / 64.0;
            }
            std::sort(acc_ns.begin(), acc_ns.end());
            std::sort(fin_ns.begin(), fin_ns.end());
            std::printf("  BENCH [%s] llr_accumulate(len=%zu): p50 = %.1f ns | llr_finalize_i8(len=%zu): p50 = %.1f ns\n",
                        bobcat_isa_name(static_cast<bobcat_isa_t>(auto_ctx.active_isa)),
                        len, acc_ns[acc_ns.size() / 2u],
                        len, fin_ns[fin_ns.size() / 2u]);
        }
    }

    std::printf("PASS: test_golay_optical_batch (all 6 suites passed across %zu ISAs)\n", active_ctxs.size());
    return 0;
}
