/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Cross-ISA bit-exact differential parity test for TPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/dispatch.hpp"

#include <initializer_list>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            abort();                                                           \
        }                                                                      \
    } while (0)

static uint64_t splitmix64(uint64_t *state) noexcept {
    uint64_t z = (*state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31u);
}

static inline uint32_t get_bit_msb(const uint8_t *buf, size_t bit_idx) noexcept {
    return (static_cast<uint32_t>(buf[bit_idx >> 3u]) >> (7u - static_cast<uint32_t>(bit_idx & 7u))) & 1u;
}

static inline void flip_bit_msb(uint8_t *buf, size_t bit_idx) noexcept {
    buf[bit_idx >> 3u] ^= static_cast<uint8_t>(0x80u >> (bit_idx & 7u));
}

struct AlignedArena {
    void *ptr = nullptr;
    size_t cap = 0u;
    explicit AlignedArena(size_t bytes) {
        cap = ((bytes + 63u) / 64u) * 64u;
        if (cap < 64u) cap = 64u;
        CHECK(posix_memalign(&ptr, 64u, cap) == 0 && ptr != nullptr);
        memset(ptr, 0, cap);
    }
    ~AlignedArena() { free(ptr); }
    AlignedArena(const AlignedArena &) = delete;
    AlignedArena &operator=(const AlignedArena &) = delete;
    bobcat_rw_t rw(size_t n) const noexcept { CHECK(n <= cap); return { ptr, n }; }
    bobcat_ro_t ro(size_t n) const noexcept { CHECK(n <= cap); return { ptr, n }; }
};

static void verify_tpc_isa_against_scalar(
    const bobcat_context_t &scalar_ctx,
    const bobcat_context_t &ctx) {
    struct Prof {
        uint32_t id;
        uint32_t n_dim;
        size_t data_bits;
        size_t data_bytes;
        size_t wire_bytes;
    };
    const Prof kProfs[4] = {
        { BOBCAT_TPC_128X128,        128u, 12769u, 1597u, 2048u },
        { BOBCAT_TPC_128X128_CRC32C, 128u, 12737u, 1593u, 2048u },
        { BOBCAT_TPC_256X256,        256u, 57121u, 7141u, 8192u },
        { BOBCAT_TPC_256X256_CRC32C, 256u, 57089u, 7137u, 8192u },
    };

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.fa_bits = 24u;
    pol.odds_bits = 8u;

    uint64_t rng = 0x70C15AD1FF202601ULL;

    for (const Prof &pr : kProfs) {
        for (uint32_t chase_bits : { 3u, 4u }) {
            bobcat_tpc_params_t tp{ pr.id, 6u, chase_bits, 0u };
            size_t ws_bytes = 0u;
            CHECK(bobcat_tpc_workspace_bytes(&tp, &ws_bytes) == BOBCAT_OK);

            AlignedArena ws_r(ws_bytes), ws_g(ws_bytes);
            AlignedArena msg(pr.data_bytes);
            AlignedArena cw_r(pr.wire_bytes), cw_g(pr.wire_bytes), rx_cw(pr.wire_bytes);
            AlignedArena dec_r(pr.data_bytes), dec_g(pr.data_bytes);

            auto *mp = static_cast<uint8_t *>(msg.ptr);
            for (size_t i = 0u; i < pr.data_bytes; ++i) {
                mp[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);
            }
            mp[pr.data_bytes - 1u] &= 0x80u;

            CHECK(bobcat_tpc_encode(&scalar_ctx, &tp, msg.ro(pr.data_bytes), ws_r.rw(ws_bytes), cw_r.rw(pr.wire_bytes)) == BOBCAT_OK);
            CHECK(bobcat_tpc_encode(&ctx, &tp, msg.ro(pr.data_bytes), ws_g.rw(ws_bytes), cw_g.rw(pr.wire_bytes)) == BOBCAT_OK);
            CHECK(memcmp(cw_r.ptr, cw_g.ptr, pr.wire_bytes) == 0);

            // Hard decode parity
            memcpy(rx_cw.ptr, cw_r.ptr, pr.wire_bytes);
            flip_bit_msb(static_cast<uint8_t *>(rx_cw.ptr), 3u * pr.n_dim + 7u);
            flip_bit_msb(static_cast<uint8_t *>(rx_cw.ptr), 3u * pr.n_dim + 19u);
            flip_bit_msb(static_cast<uint8_t *>(rx_cw.ptr), 3u * pr.n_dim + 41u);
            flip_bit_msb(static_cast<uint8_t *>(rx_cw.ptr), 14u * pr.n_dim + 7u);

            bobcat_hard_result_t hr_r{}, hr_g{};
            const bobcat_status_t hst_r = bobcat_tpc_decode(&scalar_ctx, &tp, rx_cw.ro(pr.wire_bytes), ws_r.rw(ws_bytes), dec_r.rw(pr.data_bytes), &hr_r);
            const bobcat_status_t hst_g = bobcat_tpc_decode(&ctx, &tp, rx_cw.ro(pr.wire_bytes), ws_g.rw(ws_bytes), dec_g.rw(pr.data_bytes), &hr_g);
            CHECK(hst_r == BOBCAT_OK && hst_g == BOBCAT_OK);
            CHECK(memcmp(dec_r.ptr, dec_g.ptr, pr.data_bytes) == 0);
            CHECK(memcmp(&hr_r, &hr_g, sizeof(hr_r)) == 0);

            // Soft decode parity (noisy AWGN-like integer LLRs + 3x3 stopping-set + erasures)
            const size_t n_bits = pr.wire_bytes * 8u;
            AlignedArena llr_ar(n_bits * sizeof(int16_t));
            auto *llr = static_cast<int16_t *>(llr_ar.ptr);
            const auto *cwp = static_cast<const uint8_t *>(cw_r.ptr);
            for (size_t b = 0u; b < n_bits; ++b) {
                const int32_t base = get_bit_msb(cwp, b) ? -1850 : 1850;
                const int32_t jitter = static_cast<int32_t>(splitmix64(&rng) % 901ULL) - 450;
                llr[b] = static_cast<int16_t>(base + jitter);
            }
            for (uint32_t dr = 0u; dr < 3u; ++dr) {
                for (uint32_t dc = 0u; dc < 3u; ++dc) {
                    const size_t idx = static_cast<size_t>(9u + dr) * pr.n_dim + (15u + dc);
                    llr[idx] = static_cast<int16_t>(-llr[idx] / 5);
                }
            }
            llr[33u * pr.n_dim + 44u] = 0;

            bobcat_rx_t rx{ &pol, bobcat_llr_i16(llr, n_bits), bobcat_llr_empty() };
            bobcat_soft_result_t sr_r{}, sr_g{};
            const bobcat_status_t sst_r = bobcat_tpc_decode_soft(&scalar_ctx, &tp, &rx, ws_r.rw(ws_bytes), dec_r.rw(pr.data_bytes), &sr_r);
            const bobcat_status_t sst_g = bobcat_tpc_decode_soft(&ctx, &tp, &rx, ws_g.rw(ws_bytes), dec_g.rw(pr.data_bytes), &sr_g);
            CHECK(sst_r == BOBCAT_OK && sst_g == BOBCAT_OK);
            CHECK(memcmp(dec_r.ptr, dec_g.ptr, pr.data_bytes) == 0);
            CHECK(memcmp(&sr_r, &sr_g, sizeof(sr_r)) == 0);

            // Soft pure-noise rejection diagnostic parity
            if (pr.n_dim == 128u && chase_bits == 4u) {
                for (size_t b = 0u; b < n_bits; ++b) {
                    llr[b] = static_cast<int16_t>(static_cast<int32_t>(splitmix64(&rng) % 1201ULL) - 600);
                }
                bobcat_soft_result_t fr_r{}, fr_g{};
                const bobcat_status_t fst_r = bobcat_tpc_decode_soft(&scalar_ctx, &tp, &rx, ws_r.rw(ws_bytes), dec_r.rw(pr.data_bytes), &fr_r);
                const bobcat_status_t fst_g = bobcat_tpc_decode_soft(&ctx, &tp, &rx, ws_g.rw(ws_bytes), dec_g.rw(pr.data_bytes), &fr_g);
                CHECK(fst_r == fst_g && fst_r != BOBCAT_OK);
                bobcat_soft_result_t diag_r{}, diag_g{};
                const bobcat_status_t dst_r = bobcat_workspace_soft_diag(ws_r.ro(ws_bytes), &diag_r);
                const bobcat_status_t dst_g = bobcat_workspace_soft_diag(ws_g.ro(ws_bytes), &diag_g);
                CHECK(dst_r == BOBCAT_OK && dst_g == BOBCAT_OK);
                CHECK(memcmp(&diag_r, &diag_g, sizeof(diag_r)) == 0);
            }
        }
    }
}

int main() {
    bobcat_context_t scalar_ctx{};
    CHECK(bobcat_context_init(&scalar_ctx, BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);

    size_t tested = 0u;
    for (int t = static_cast<int>(BOBCAT_ISA_AUTO); t <= static_cast<int>(BOBCAT_ISA_WASM_SIMD128); ++t) {
        const auto isa = static_cast<bobcat_isa_t>(t);
        if (isa != BOBCAT_ISA_AUTO && !bobcat::is_isa_supported(isa)) {
            continue;
        }
        bobcat_context_t ctx{};
        CHECK(bobcat_context_init(&ctx, isa, 0u) == BOBCAT_OK);
        verify_tpc_isa_against_scalar(scalar_ctx, ctx);
        ++tested;
    }

#if (defined(__aarch64__) || defined(_M_ARM64)) && (!defined(BOBCAT_HAS_TU_TARGET_FLAGS) || defined(BOBCAT_HAS_KERNEL_NEON_V80))
    {
        using namespace bobcat;
        const Arm64Subtier kAllSubs[4] = {
            Arm64Subtier::kNeonV80,
            Arm64Subtier::kNeonPmull,
            Arm64Subtier::kNeonDotprod,
            Arm64Subtier::kNeonSha3,
        };
        bobcat_context_t neon_ctx{};
        CHECK(bobcat_context_init(&neon_ctx, BOBCAT_ISA_NEON, 0u) == BOBCAT_OK);
        for (Arm64Subtier sub : kAllSubs) {
            if (!is_arm64_subtier_supported(sub)) {
                continue;
            }
            CHECK(set_arm64_subtier_override(sub));
            verify_tpc_isa_against_scalar(scalar_ctx, neon_ctx);
            ++tested;
        }
        clear_arm64_subtier_override();
    }
#endif

    printf("PASS: test_tpc_differential (%zu ISA selectors/subtiers verified bit-exact vs SCALAR)\n", tested);
    return 0;
}
