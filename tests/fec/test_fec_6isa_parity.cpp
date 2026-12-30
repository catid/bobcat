/*
 * Bobcat 1.0.0 — 6-ISA Bit-Exact FNV-1a Parity & Universal 5-Regime Verification
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Compiles freestanding or hosted (`-fno-exceptions -fno-rtti -fno-lto`) across
 * x86-64 (`SCALAR`, `SSSE3`, `AVX2`, `AVX512`), ARM64 (`SCALAR`, `NEON`), and
 * WebAssembly (`SCALAR`, `WASM_SIMD128`).
 */

#include "bobcat/bobcat.h"

#include <stddef.h>
#include <stdint.h>
#if __has_include(<string.h>)
#include <string.h>
#else
extern "C" void *memcpy(void *dst, const void *src, size_t n);
extern "C" void *memmove(void *dst, const void *src, size_t n);
extern "C" void *memset(void *dst, int c, size_t n);
extern "C" int memcmp(const void *a, const void *b, size_t n);
extern "C" int strcmp(const char *a, const char *b);
#endif

#if !defined(BOBCAT_WASM_REACTOR_TEST)
#include <stdio.h>
#include <stdlib.h>
#if defined(__unix__) || defined(__APPLE__)
#include <time.h>
#define BOBCAT_HAVE_POSIX_CLOCK 1
#endif
#endif

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(__SANITIZE_UNDEFINED__)
#define BOBCAT_FEC_UNDER_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(undefined_behavior_sanitizer) || __has_feature(memory_sanitizer)
#define BOBCAT_FEC_UNDER_SANITIZER 1
#endif
#endif

namespace {

static inline void fnv_u8(uint64_t &h, uint8_t b) noexcept {
    h ^= static_cast<uint64_t>(b);
    h *= 1099511628211ULL;
}

static inline void fnv_u32(uint64_t &h, uint32_t v) noexcept {
    fnv_u8(h, static_cast<uint8_t>(v & 0xFFu));
    fnv_u8(h, static_cast<uint8_t>((v >> 8u) & 0xFFu));
    fnv_u8(h, static_cast<uint8_t>((v >> 16u) & 0xFFu));
    fnv_u8(h, static_cast<uint8_t>((v >> 24u) & 0xFFu));
}

static inline void fnv_bytes(uint64_t &h, const uint8_t *p, size_t n) noexcept {
    for (size_t i = 0u; i < n; ++i) fnv_u8(h, p[i]);
}

static inline uint32_t xorshift32(uint32_t &s) noexcept {
    s ^= s << 13u;
    s ^= s >> 17u;
    s ^= s << 5u;
    return s;
}

struct ExactMatchCtx {
    const uint8_t *expected;
    size_t         bytes;
};

static bool verify_exact_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    const auto *ctx = static_cast<const ExactMatchCtx *>(opaque);
    const size_t kb = bobcat_packed_bytes(k_bits);
    if (kb != ctx->bytes) return false;
    return memcmp(cand, ctx->expected, kb) == 0;
}

struct SipVerifyCtx {
    uint32_t n_bits;
    uint32_t frame_id;
    uint8_t  mac_key[16];
    uint8_t  wht_key[16];
};

static bool verify_sip40_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    const auto *ctx = static_cast<const SipVerifyCtx *>(opaque);
    return bobcat_sip40_open(
               ctx->n_bits, k_bits, ctx->frame_id, ctx->mac_key, ctx->wht_key, cand, nullptr) ==
           BOBCAT_OK;
}

static bool verify_always_false_cb(const uint8_t *, uint32_t, void *) {
    return false;
}

alignas(64) static uint8_t g_scratch_l2[524288];
alignas(64) static uint8_t g_scratch_unaligned[32768 + 64];
static uint8_t g_msg[8192];
static uint8_t g_cw[8192];
static uint8_t g_out[8192];
static uint8_t g_kmask[8192];
static uint8_t g_kbits[8192];
static int8_t  g_llr[65536];
static int8_t  g_box_a[65536];
static int8_t  g_box_b[65536];
static int8_t  g_box_out[65536];
static int16_t g_glare_in[65536];
static int8_t  g_glare_out[65536];

static void fill_msg_bits(uint32_t &rng, uint32_t k_bits, uint8_t *dst) noexcept {
    const size_t kb = bobcat_packed_bytes(k_bits);
    for (size_t i = 0u; i < kb; ++i) {
        dst[i] = static_cast<uint8_t>(xorshift32(rng) & 0xFFu);
    }
    if ((k_bits & 7u) != 0u) {
        dst[kb - 1u] &= static_cast<uint8_t>((1u << (k_bits & 7u)) - 1u);
    }
}

static void modulate_noisy_llr(
    uint32_t &rng,
    const uint8_t *cw,
    uint32_t n_bits,
    int signal_amp,
    int noise_span,
    int8_t *llr_out) noexcept {
    for (uint32_t i = 0u; i < n_bits; ++i) {
        const unsigned bit = (cw[i >> 3u] >> (i & 7u)) & 1u;
        const uint32_t r = xorshift32(rng);
        if ((r & 31u) == 0u) {
            llr_out[i] = 0; // erasure
            continue;
        }
        const int noise = static_cast<int>(r % static_cast<uint32_t>(2 * noise_span + 1)) - noise_span;
        int v = (bit ? -signal_amp : signal_amp) + noise;
        if ((r & 127u) == 1u && v < -10) {
            llr_out[i] = static_cast<int8_t>(-128); // exercise -128 clamp path!
            continue;
        }
        if (v > 127) v = 127;
        else if (v < -127) v = -127;
        llr_out[i] = static_cast<int8_t>(v);
    }
}

// Compute deterministic 64-bit FNV-1a across all 5 FEC dispatch regimes for `isa`!
// Returns 0 on any failure, or the non-zero FNV-1a digest on 100% PASS.
uint64_t run_isa_corpus_digest(bobcat_isa_t isa, int *fail_line_out) noexcept {
#define T_ASSERT(cond)                                  \
    do {                                                \
        if (!(cond)) {                                  \
            if (fail_line_out) *fail_line_out = __LINE__; \
            return 0ULL;                                \
        }                                               \
    } while (0)

    uint64_t fnv = 14695981039346656037ULL;
    uint32_t rng = 0xC0FFEE26u;

    struct CaseSpec {
        uint32_t n;
        uint32_t k;
        int      amp;
        int      noise;
    };

    static constexpr CaseSpec kCases[] = {
        // Regime 1: Identity (k == n)
        {1u, 1u, 24, 8},
        {17u, 17u, 22, 14},
        {512u, 512u, 24, 16},
        {2053u, 2053u, 24, 14},
        // Regime 2: Repetition (k == 1)
        {2u, 1u, 18, 12},
        {31u, 1u, 8, 16},
        {1025u, 1u, 4, 16},
        // Regime 3: Zero-table Short eBCH-BMA (2 <= k < n <= 96)
        {7u, 4u, 18, 14},
        {15u, 7u, 16, 15},
        {31u, 2u, 10, 18},
        {31u, 16u, 16, 16},
        {32u, 16u, 16, 18},
        {48u, 24u, 16, 18},
        {63u, 57u, 22, 14},
        {64u, 32u, 16, 19},
        {80u, 48u, 17, 18},
        {96u, 48u, 16, 19},
        {96u, 84u, 22, 14},
        // Regime 4a: SPC Wagner [n, n-1, 2]
        {97u, 96u, 22, 16},
        {256u, 255u, 24, 16},
        {1024u, 1023u, 24, 15},
        // Regime 4b: Cycled Low-Rate ZT (n > 8*t)
        {256u, 8u, 8, 18},
        {512u, 16u, 8, 18},
        {1024u, 32u, 8, 18},
        // Regime 4c: HighRate256 ZT (897 <= k <= 1022)
        {960u, 900u, 22, 14},
        {1024u, 960u, 22, 14},
        {1024u, 1020u, 24, 10},
        // Regime 4d: Core ZT trellis (incl. P7 = 512/256, N=256 high-rate, & 1024/512 6-bit gap)
        {97u, 48u, 16, 19},
        {128u, 64u, 16, 19},
        {192u, 96u, 16, 19},
        {256u, 128u, 15, 19},
        {256u, 160u, 16, 18},
        {256u, 192u, 18, 17},
        {512u, 256u, 15, 20},
        {512u, 384u, 18, 17},
        {768u, 512u, 17, 17},
        {1024u, 512u, 15, 19},
        {1024u, 768u, 18, 16},
        {1024u, 896u, 21, 14},
        // Regime 5: Multi-sub-block interleaved wire/rc2 + lowest-margin Chase (n > 1024)
        {1025u, 512u, 16, 18},
        {2048u, 1024u, 16, 18},
        {2048u, 1900u, 22, 13},
        {4096u, 2u, 12, 18},
        {4096u, 2048u, 16, 17},
    };

    static constexpr bobcat_effort_t kEfforts[4] = {
        BOBCAT_EFFORT_ULTRA_FAST,
        BOBCAT_EFFORT_FAST,
        BOBCAT_EFFORT_BALANCED,
        BOBCAT_EFFORT_DEEP,
    };

    for (size_t ci = 0u; ci < sizeof(kCases) / sizeof(kCases[0]); ++ci) {
        const CaseSpec cs = kCases[ci];
        const size_t kb = bobcat_packed_bytes(cs.k);
        fill_msg_bits(rng, cs.k, g_msg);
        T_ASSERT(bobcat_encode(cs.n, cs.k, g_msg, g_cw) == BOBCAT_OK);
        modulate_noisy_llr(rng, g_cw, cs.n, cs.amp, cs.noise, g_llr);

        // Hard-decision noiseless roundtrip check on every shape
        {
            bobcat_decode_opts_t hopts = bobcat_decode_opts_default();
            hopts.isa = isa;
            hopts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED | BOBCAT_FLAG_LOW_RAM_32K;
            bobcat_diag_t hdiag{};
            memset(g_out, 0xCC, kb);
            const size_t hreq = bobcat_scratch_bytes(cs.n, cs.k, hopts.effort, hopts.flags);
            T_ASSERT(hreq == 32768u);
            T_ASSERT(bobcat_decode_hard(cs.n, cs.k, g_cw, &hopts, g_scratch_l2, hreq, g_out, &hdiag) == BOBCAT_OK);
            T_ASSERT(hdiag.isa_used == isa);
            if (memcmp(g_out, g_msg, kb) != 0) {
#if !defined(BOBCAT_WASM_REACTOR_TEST)
                fprintf(stderr, "HARD_MISMATCH ci=%zu n=%u k=%u msg0=%02x out0=%02x\n",
                        ci, cs.n, cs.k, g_msg[0], g_out[0]);
#endif
                T_ASSERT(false);
            }
            fnv_bytes(fnv, g_out, kb);
        }

        // Soft-decision verified & unverified across all 4 efforts and L2 / L1(32K)
        for (int ram_mode = 0; ram_mode < 2; ++ram_mode) {
            const uint32_t base_flags = (ram_mode == 1) ? BOBCAT_FLAG_LOW_RAM_32K : 0u;
            for (int ei = 0; ei < 4; ++ei) {
                ExactMatchCtx vctx{g_msg, kb};
                bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                opts.effort = kEfforts[ei];
                opts.flags = base_flags;
                opts.isa = isa;
                opts.verify_cb = &verify_exact_cb;
                opts.verify_ctx = &vctx;
                opts.max_verify_calls = 64u;

                const size_t req = bobcat_scratch_bytes(cs.n, cs.k, opts.effort, opts.flags);
                T_ASSERT(req == 32768u || req == 524288u);
                if (ram_mode == 1 || cs.n <= 96u || cs.k == 1u || cs.k == cs.n) {
                    T_ASSERT(req == 32768u);
                }

                memset(g_out, 0x5A, kb);
                bobcat_diag_t diag{};
                const bobcat_status_t st =
                    bobcat_decode_soft(cs.n, cs.k, g_llr, &opts, g_scratch_l2, req, g_out, &diag);
                fnv_u32(fnv, static_cast<uint32_t>(st));
                fnv_u32(fnv, diag.verify_calls);
                fnv_u32(fnv, static_cast<uint32_t>(diag.effort_used));
                fnv_u32(fnv, diag.flags_out);
                if (st == BOBCAT_OK) {
                    if (memcmp(g_out, g_msg, kb) != 0) {
#if !defined(BOBCAT_WASM_REACTOR_TEST)
                fprintf(stderr, "HARD_MISMATCH ci=%zu n=%u k=%u msg0=%02x out0=%02x\n",
                        ci, cs.n, cs.k, g_msg[0], g_out[0]);
#endif
                T_ASSERT(false);
            }
                    fnv_bytes(fnv, g_out, kb);
                } else {
                    // On rejection, `msg_out` must remain 100% untouched (`0x5A`)!
                    for (size_t b = 0u; b < kb; ++b) {
                        T_ASSERT(g_out[b] == 0x5Au);
                    }
                }
            }
        }

        // Exercise `BOBCAT_FLAG_GREEDY_ONLY` across both noisy `g_llr` and clean `±48` Q4 frames
        {
            ExactMatchCtx vctx{g_msg, kb};
            bobcat_decode_opts_t gopts = bobcat_decode_opts_default();
            gopts.isa = isa;
            gopts.flags = BOBCAT_FLAG_GREEDY_ONLY;
            gopts.verify_cb = &verify_exact_cb;
            gopts.verify_ctx = &vctx;
            const size_t greq = bobcat_scratch_bytes(cs.n, cs.k, gopts.effort, gopts.flags);
            if (cs.k == cs.n || cs.k == 1u || (cs.n > 96u && cs.n <= 1024u)) {
                T_ASSERT(greq == 8192u);
            } else {
                T_ASSERT(greq == 32768u);
            }
            bobcat_diag_t gdiag{};
            memset(g_out, 0x66, kb);
            const bobcat_status_t gst_noisy =
                bobcat_decode_soft(cs.n, cs.k, g_llr, &gopts, g_scratch_l2, greq, g_out, &gdiag);
            fnv_u32(fnv, static_cast<uint32_t>(gst_noisy));
            fnv_u32(fnv, gdiag.verify_calls);
            if (gst_noisy == BOBCAT_OK) {
                T_ASSERT(memcmp(g_out, g_msg, kb) == 0);
                fnv_bytes(fnv, g_out, kb);
            } else {
                for (size_t b = 0u; b < kb; ++b) T_ASSERT(g_out[b] == 0x66u);
            }

            // Clean codeword must always pass GREEDY_ONLY in <= 1 verify call
            memset(g_out, 0x77, kb);
            bobcat_diag_t ghdiag{};
            T_ASSERT(bobcat_decode_hard(cs.n, cs.k, g_cw, &gopts, g_scratch_l2, greq, g_out, &ghdiag) == BOBCAT_OK);
            T_ASSERT(ghdiag.verify_calls <= 1u);
            T_ASSERT(memcmp(g_out, g_msg, kb) == 0);
            fnv_u32(fnv, ghdiag.verify_calls);
        }

        // Exercise `known_mask` / `known_bits` partial & full pinning
        if (cs.k >= 4u && cs.n <= 1024u) {
            memset(g_kmask, 0, kb);
            memset(g_kbits, 0, kb);
            // Pin half the bits to the true message bits
            for (uint32_t bi = 0u; bi < cs.k; bi += 2u) {
                g_kmask[bi >> 3u] |= static_cast<uint8_t>(1u << (bi & 7u));
                if ((g_msg[bi >> 3u] >> (bi & 7u)) & 1u) {
                    g_kbits[bi >> 3u] |= static_cast<uint8_t>(1u << (bi & 7u));
                }
            }
            ExactMatchCtx vctx{g_msg, kb};
            bobcat_decode_opts_t popts = bobcat_decode_opts_default();
            popts.isa = isa;
            popts.flags = BOBCAT_FLAG_LOW_RAM_32K;
            popts.verify_cb = &verify_exact_cb;
            popts.verify_ctx = &vctx;
            popts.known_mask = g_kmask;
            popts.known_bits = g_kbits;
            bobcat_diag_t pdiag{};
            memset(g_out, 0x33, kb);
            const bobcat_status_t pst =
                bobcat_decode_soft(cs.n, cs.k, g_llr, &popts, g_scratch_l2, 32768u, g_out, &pdiag);
            fnv_u32(fnv, static_cast<uint32_t>(pst));
            fnv_u32(fnv, pdiag.verify_calls);
            if (pst == BOBCAT_OK) {
                if (memcmp(g_out, g_msg, kb) != 0) {
#if !defined(BOBCAT_WASM_REACTOR_TEST)
                fprintf(stderr, "HARD_MISMATCH ci=%zu n=%u k=%u msg0=%02x out0=%02x\n",
                        ci, cs.n, cs.k, g_msg[0], g_out[0]);
#endif
                T_ASSERT(false);
            }
                fnv_bytes(fnv, g_out, kb);
            }
        }
    }

    // Exercise maximum cap `BOBCAT_MAX_N_BITS = 65536` (`S = 64` sub-blocks) inside 32 KiB L1!
    {
        const uint32_t n_max = BOBCAT_MAX_N_BITS;
        const uint32_t k_max = 32768u;
        const size_t p_bytes = bobcat_packed_bytes(k_max - BOBCAT_SIP40_TAG_BITS);
        const size_t k_bytes = bobcat_packed_bytes(k_max);

        SipVerifyCtx sctx{};
        sctx.n_bits = n_max;
        sctx.frame_id = 0x12345678u;
        for (int i = 0; i < 16; ++i) {
            sctx.mac_key[i] = static_cast<uint8_t>(0x31 + i);
            sctx.wht_key[i] = static_cast<uint8_t>(0xA1 + i);
        }
        fill_msg_bits(rng, k_max - BOBCAT_SIP40_TAG_BITS, g_kmask);
        T_ASSERT(bobcat_sip40_seal(n_max, k_max, sctx.frame_id, sctx.mac_key, sctx.wht_key, g_kmask, g_msg) == BOBCAT_OK);
        T_ASSERT(bobcat_encode(n_max, k_max, g_msg, g_cw) == BOBCAT_OK);

        // Corrupt 1 sub-block moderately and keep the rest clean so Chase / L1 decodes cleanly
        for (uint32_t i = 0u; i < n_max; ++i) {
            const unsigned bit = (g_cw[i >> 3u] >> (i & 7u)) & 1u;
            g_llr[i] = bit ? static_cast<int8_t>(-24) : static_cast<int8_t>(24);
        }
        // Flip 24 bits scattered across the 65,536-bit wire
        for (uint32_t f = 0u; f < 24u; ++f) {
            const uint32_t pos = (f * 2687u + 19u) % n_max;
            g_llr[pos] = static_cast<int8_t>(-g_llr[pos]);
        }

        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        opts.isa = isa;
        opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
        opts.verify_cb = &verify_sip40_cb;
        opts.verify_ctx = &sctx;
        bobcat_diag_t diag{};
        memset(g_out, 0, k_bytes);
        T_ASSERT(bobcat_decode_soft(n_max, k_max, g_llr, &opts, g_scratch_l2, 32768u, g_out, &diag) == BOBCAT_OK);
        T_ASSERT(diag.subblocks == 64u && diag.subblocks_verified == 64u);
        T_ASSERT(memcmp(g_out, g_msg, k_bytes) == 0);
        memset(g_kbits, 0, p_bytes);
        T_ASSERT(bobcat_sip40_open(n_max, k_max, sctx.frame_id, sctx.mac_key, sctx.wht_key, g_out, g_kbits) == BOBCAT_OK);
        T_ASSERT(memcmp(g_kbits, g_kmask, p_bytes) == 0);
        fnv_bytes(fnv, g_out, 128u);
    }

    // Targeted multi-frame waterfall & burst-erasure 6-ISA parity for 256/{128,160,192}
    // and 1024/512 (6-bit packed gap + tuned policies across ULTRA_FAST..DEEP + LOW_RAM_32K + unverified):
    {
        struct DeepFocusSpec {
            uint32_t n;
            uint32_t k;
            int      amp;
            int      noise;
            uint32_t burst_zeros;
        };
        static constexpr DeepFocusSpec kFocus[] = {
            {256u,  128u, 13, 21,  0u},
            {256u,  160u, 15, 20,  0u},
            {256u,  192u, 16, 19,  0u}, // waterfall (<12.5% erasures -> high-rate refinement active)
            {256u,  192u, 13, 22,  0u}, // deep waterfall detour stress
            {256u,  192u, 20, 14, 48u}, // >=12.5% burst erasures -> erasure guard active
            {1024u, 512u, 13, 21,  0u}, // waterfall detour stress (6-bit pack/unpack + IDA*)
            {1024u, 512u, 11, 22,  0u}, // deep waterfall escalation (UltraFast -> Balanced -> Deep)
            {1024u, 512u, 18, 15, 160u}, // burst-erasure 6-bit packed gap stress
        };
        for (size_t fi = 0u; fi < sizeof(kFocus) / sizeof(kFocus[0]); ++fi) {
            const DeepFocusSpec fs = kFocus[fi];
            const size_t kb = bobcat_packed_bytes(fs.k);
            for (int trial = 0; trial < 3; ++trial) {
                fill_msg_bits(rng, fs.k, g_msg);
                T_ASSERT(bobcat_encode(fs.n, fs.k, g_msg, g_cw) == BOBCAT_OK);
                for (uint32_t i = 0u; i < fs.n; ++i) {
                    const unsigned bit = (g_cw[i >> 3u] >> (i & 7u)) & 1u;
                    const uint32_t r = xorshift32(rng);
                    const int nz = static_cast<int>(r % static_cast<uint32_t>(2 * fs.noise + 1)) - fs.noise;
                    int v = (bit ? -fs.amp : fs.amp) + nz;
                    if (v > 127) v = 127;
                    else if (v < -127) v = -127;
                    g_llr[i] = static_cast<int8_t>(v);
                }
                if (fs.burst_zeros > 0u) {
                    const uint32_t start = xorshift32(rng) % (fs.n - fs.burst_zeros);
                    for (uint32_t z = 0u; z < fs.burst_zeros; ++z) {
                        g_llr[start + z] = 0;
                    }
                }
                for (int ram_mode = 0; ram_mode < 2; ++ram_mode) {
                    const uint32_t base_flags = (ram_mode == 1) ? BOBCAT_FLAG_LOW_RAM_32K : 0u;
                    for (int ei = 0; ei < 4; ++ei) {
                        // Verified progressive decode
                        {
                            ExactMatchCtx vctx{g_msg, kb};
                            bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                            opts.effort = kEfforts[ei];
                            opts.flags = base_flags;
                            opts.isa = isa;
                            opts.verify_cb = &verify_exact_cb;
                            opts.verify_ctx = &vctx;
                            opts.max_verify_calls = 64u;
                            const size_t req = bobcat_scratch_bytes(fs.n, fs.k, opts.effort, opts.flags);
                            memset(g_out, 0xA5, kb);
                            bobcat_diag_t diag{};
                            const bobcat_status_t st =
                                bobcat_decode_soft(fs.n, fs.k, g_llr, &opts, g_scratch_l2, req, g_out, &diag);
                            fnv_u32(fnv, static_cast<uint32_t>(st));
                            fnv_u32(fnv, diag.verify_calls);
                            fnv_u32(fnv, static_cast<uint32_t>(diag.effort_used));
                            fnv_u32(fnv, diag.flags_out);
                            if (st == BOBCAT_OK) {
                                T_ASSERT(memcmp(g_out, g_msg, kb) == 0);
                                fnv_bytes(fnv, g_out, kb);
                            } else {
                                for (size_t b = 0u; b < kb; ++b) T_ASSERT(g_out[b] == 0xA5u);
                            }
                        }
                        // Unverified direct-tier decode (`ALLOW_UNVERIFIED`)
                        if (trial == 0) {
                            bobcat_decode_opts_t uopts = bobcat_decode_opts_default();
                            uopts.effort = kEfforts[ei];
                            uopts.flags = base_flags | BOBCAT_FLAG_ALLOW_UNVERIFIED;
                            uopts.isa = isa;
                            const size_t req = bobcat_scratch_bytes(fs.n, fs.k, uopts.effort, uopts.flags);
                            memset(g_out, 0x3C, kb);
                            bobcat_diag_t udiag{};
                            const bobcat_status_t ust =
                                bobcat_decode_soft(fs.n, fs.k, g_llr, &uopts, g_scratch_l2, req, g_out, &udiag);
                            fnv_u32(fnv, static_cast<uint32_t>(ust));
                            fnv_u32(fnv, static_cast<uint32_t>(udiag.effort_used));
                            fnv_u32(fnv, udiag.flags_out);
                            if (ust == BOBCAT_OK) {
                                fnv_bytes(fnv, g_out, kb);
                            }
                        }
                    }
                }
            }
        }
    }

    return fnv;
#undef T_ASSERT
}

int verify_api_contracts_and_layer2() noexcept {
#define C_ASSERT(cond)             \
    do {                           \
        if (!(cond)) return __LINE__; \
    } while (0)

    // 1. Metadata & bounds
    C_ASSERT(bobcat_abi_version() == 0x00010000u);
    C_ASSERT(strcmp(bobcat_version_string(), "1.0.0") == 0);
    C_ASSERT(bobcat_workspace_alignment() == 64u);
    C_ASSERT(!bobcat_params_valid(0u, 0u));
    C_ASSERT(!bobcat_params_valid(128u, 0u));
    C_ASSERT(!bobcat_params_valid(128u, 129u));
    C_ASSERT(!bobcat_params_valid(BOBCAT_MAX_N_BITS + 1u, 64u));
    C_ASSERT(bobcat_params_valid(BOBCAT_MAX_N_BITS, BOBCAT_MAX_N_BITS));
    C_ASSERT(bobcat_scratch_bytes(0u, 0u, BOBCAT_EFFORT_FAST, 0u) == 0u);
    C_ASSERT(bobcat_scratch_bytes(128u, 64u, static_cast<bobcat_effort_t>(99), 0u) == 0u);
    C_ASSERT(bobcat_scratch_bytes(128u, 64u, BOBCAT_EFFORT_FAST, 0x100u) == 0u);

    // 2. Alignment, overlap, workspace-too-small, fail-closed unverified, budget-exhausted
    {
        uint8_t msg[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        uint8_t cw[16] = {};
        int8_t llr[128] = {};
        uint8_t out[8];
        memset(out, 0xEE, sizeof(out));

        C_ASSERT(bobcat_encode(128u, 64u, msg, msg) == BOBCAT_ERR_OVERLAP);
        C_ASSERT(bobcat_encode(128u, 64u, msg, cw) == BOBCAT_OK);
        for (int i = 0; i < 128; ++i) {
            llr[i] = ((cw[i >> 3] >> (i & 7)) & 1u) ? -20 : 20;
        }

        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
        // Fail-closed when verify_cb == NULL and ALLOW_UNVERIFIED is unset on k < n
        C_ASSERT(bobcat_decode_soft(128u, 64u, llr, &opts, g_scratch_l2, 32768u, out, nullptr) == BOBCAT_ERR_INVALID_ARG);
        C_ASSERT(out[0] == 0xEEu);

        // Unaligned workspace rejected before touching out
        opts.flags |= BOBCAT_FLAG_ALLOW_UNVERIFIED;
        C_ASSERT(bobcat_decode_soft(128u, 64u, llr, &opts, g_scratch_unaligned + 1u, 32768u, out, nullptr) ==
                 BOBCAT_ERR_UNALIGNED_WORKSPACE);
        C_ASSERT(out[0] == 0xEEu);

        // Workspace too small
        C_ASSERT(bobcat_decode_soft(128u, 64u, llr, &opts, g_scratch_l2, 32767u, out, nullptr) ==
                 BOBCAT_ERR_WORKSPACE_TOO_SMALL);
        C_ASSERT(out[0] == 0xEEu);

        // Overlap between scratch and out rejected
        C_ASSERT(bobcat_decode_soft(128u, 64u, llr, &opts, g_scratch_l2, 32768u, g_scratch_l2 + 64u, nullptr) ==
                 BOBCAT_ERR_OVERLAP);

        // Budget exhausted when verify_cb rejects up to max_verify_calls = 2 on noisy/erased frame
        for (int i = 0; i < 64; ++i) llr[i] = 0;
        opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
        opts.verify_cb = &verify_always_false_cb;
        opts.max_verify_calls = 2u;
        bobcat_diag_t bdiag{};
        C_ASSERT(bobcat_decode_soft(128u, 64u, llr, &opts, g_scratch_l2, 32768u, out, &bdiag) ==
                 BOBCAT_ERR_BUDGET_EXHAUSTED);
        C_ASSERT(bdiag.verify_calls == 2u);
        C_ASSERT((bdiag.flags_out & BOBCAT_DIAG_FLAG_BUDGET_HIT) != 0u);
        C_ASSERT(out[0] == 0xEEu);

        // Identity k == n allowed unverified even without BOBCAT_FLAG_ALLOW_UNVERIFIED
        bobcat_decode_opts_t id_opts = bobcat_decode_opts_default();
        C_ASSERT(bobcat_decode_hard(64u, 64u, msg, &id_opts, g_scratch_l2, 32768u, out, &bdiag) == BOBCAT_OK);
        C_ASSERT(memcmp(out, msg, 8u) == 0);
    }

    // 3. Exhaustive 65,536-pair `boxplus_q4` truth digest (`0x836152349828b74b`) + array SIMD parity
    {
        size_t idx = 0u;
        for (int a = -128; a < 128; ++a) {
            for (int b = -128; b < 128; ++b) {
                g_box_a[idx] = static_cast<int8_t>(a);
                g_box_b[idx] = static_cast<int8_t>(b);
                ++idx;
            }
        }
        C_ASSERT(bobcat_boxplus_q4_array(g_box_a, g_box_b, 65536u, g_box_out) == BOBCAT_OK);
        uint64_t fnv = 14695981039346656037ULL;
        for (size_t i = 0u; i < 65536u; ++i) {
            const int8_t ref = bobcat_boxplus_q4_i8(g_box_a[i], g_box_b[i]);
            C_ASSERT(g_box_out[i] == ref);
            fnv_u8(fnv, static_cast<uint8_t>(g_box_out[i]));
        }
        C_ASSERT(fnv == 0x836152349828b74bULL);
    }

    // 4. Exhaustive 65,536-value `glare_filter_q4` SIMD vs scalar formula across [-32768, 32767]
    {
        for (int v = -32768; v <= 32767; ++v) {
            g_glare_in[v + 32768] = static_cast<int16_t>(v);
        }
        C_ASSERT(bobcat_glare_filter_q4(g_glare_in, nullptr, 65536u, g_glare_out) == BOBCAT_OK);
        for (int v = -32768; v <= 32767; ++v) {
            const int32_t mg = (v < 0) ? -v : v;
            int32_t exp_v = v;
            if (mg > 192) exp_v = 0;
            else if (mg > 96) {
                const int32_t sh = 96 - ((mg - 96) >> 1);
                exp_v = (v < 0) ? -sh : sh;
            }
            C_ASSERT(g_glare_out[v + 32768] == static_cast<int8_t>(exp_v));
        }

        // Vectorized `glare_filter_q4` with `sat_mask_bytes != nullptr` across all 65,536 values
        for (size_t b = 0u; b < 8192u; ++b) {
            g_kmask[b] = static_cast<uint8_t>((b * 73u + 0x29u) & 0xFFu);
        }
        C_ASSERT(bobcat_glare_filter_q4(g_glare_in, g_kmask, 65536u, g_glare_out) == BOBCAT_OK);
        for (int v = -32768; v <= 32767; ++v) {
            const size_t idx = static_cast<size_t>(v + 32768);
            const bool sat = ((g_kmask[idx >> 3u] >> (idx & 7u)) & 1u) != 0u;
            int32_t exp_v = 0;
            if (!sat) {
                const int32_t mg = (v < 0) ? -v : v;
                exp_v = v;
                if (mg > 192) exp_v = 0;
                else if (mg > 96) {
                    const int32_t sh = 96 - ((mg - 96) >> 1);
                    exp_v = (v < 0) ? -sh : sh;
                }
            }
            C_ASSERT(g_glare_out[idx] == static_cast<int8_t>(exp_v));
        }

        // Spatial 2x2-quad `bobcat_glare_filter_quads224_q4` contracts & bit-exactness
        int16_t q_in[224];
        uint8_t q_sat_zero[28] = {};
        uint8_t q_sat[28] = {};
        int8_t q_out_a[224] = {};
        int8_t q_out_b[224] = {};
        uint32_t qrng = 0x9E3779B9u;
        for (uint32_t i = 0u; i < 224u; ++i) {
            q_in[i] = static_cast<int16_t>(static_cast<int>(xorshift32(qrng) % 1401u) - 700);
            if ((i % 19u) == 5u) {
                q_sat[i >> 3u] |= static_cast<uint8_t>(1u << (i & 7u));
            }
        }
        C_ASSERT(bobcat_glare_filter_quads224_q4(nullptr, nullptr, 224u, q_out_a) == BOBCAT_ERR_INVALID_ARG);
        C_ASSERT(bobcat_glare_filter_quads224_q4(q_in, nullptr, 224u, nullptr) == BOBCAT_ERR_INVALID_ARG);
        C_ASSERT(bobcat_glare_filter_quads224_q4(q_in, nullptr, 0u, q_out_a) == BOBCAT_ERR_INVALID_ARG);
        C_ASSERT(bobcat_glare_filter_quads224_q4(q_in, nullptr, 222u, q_out_a) == BOBCAT_ERR_INVALID_ARG);
        C_ASSERT(bobcat_glare_filter_quads224_q4(q_in, nullptr, 228u, q_out_a) == BOBCAT_ERR_INVALID_ARG);
        C_ASSERT(bobcat_glare_filter_quads224_q4(q_in, nullptr, 224u, reinterpret_cast<int8_t *>(q_in)) ==
                 BOBCAT_ERR_INVALID_ARG);
        C_ASSERT(bobcat_glare_filter_quads224_q4(q_in, q_sat, 224u, reinterpret_cast<int8_t *>(q_sat)) ==
                 BOBCAT_ERR_INVALID_ARG);
        C_ASSERT(bobcat_glare_filter_quads224_q4(q_in, nullptr, 224u, q_out_a) == BOBCAT_OK);
        C_ASSERT(bobcat_glare_filter_quads224_q4(q_in, q_sat_zero, 224u, q_out_b) == BOBCAT_OK);
        C_ASSERT(memcmp(q_out_a, q_out_b, 224u) == 0);
        C_ASSERT(bobcat_glare_filter_quads224_q4(q_in, q_sat, 224u, q_out_b) == BOBCAT_OK);
        for (uint32_t i = 0u; i < 224u; ++i) {
            if ((i % 19u) == 5u) C_ASSERT(q_out_b[i] == 0);
        }
        C_ASSERT(bobcat_glare_filter_quads224_q4(q_in, q_sat, 144u, q_out_a) == BOBCAT_OK);
    }

    return 0;
#undef C_ASSERT
}

#if !defined(BOBCAT_WASM_REACTOR_TEST) && defined(BOBCAT_HAVE_POSIX_CLOCK)
static inline uint64_t monotonic_ns() noexcept {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL + static_cast<uint64_t>(ts.tv_nsec);
}

static void sort_u64(uint64_t *a, size_t n) noexcept {
    for (size_t i = 1u; i < n; ++i) {
        const uint64_t v = a[i];
        size_t j = i;
        while (j > 0u && a[j - 1u] > v) {
            a[j] = a[j - 1u];
            --j;
        }
        a[j] = v;
    }
}

struct PerfCase {
    const char     *label;
    uint32_t        n;
    uint32_t        k;
    bobcat_effort_t effort;
    uint32_t        flags;
    bool            noisy_detours;
};

static uint64_t measure_decode_p50_ns(
    bobcat_isa_t isa,
    const PerfCase &pc,
    const int8_t *llr,
    const uint8_t *expected_msg) noexcept {
    const size_t kb = bobcat_packed_bytes(pc.k);
    ExactMatchCtx vctx{expected_msg, kb};
    bobcat_decode_opts_t opts = bobcat_decode_opts_default();
    opts.effort = pc.effort;
    opts.flags = pc.flags;
    opts.isa = isa;
    opts.verify_cb = &verify_exact_cb;
    opts.verify_ctx = &vctx;
    opts.max_verify_calls = 64u;
    const size_t req = bobcat_scratch_bytes(pc.n, pc.k, opts.effort, opts.flags);

    for (int w = 0; w < 6; ++w) {
        bobcat_diag_t diag{};
        if (bobcat_decode_soft(pc.n, pc.k, llr, &opts, g_scratch_l2, req, g_out, &diag) != BOBCAT_OK) {
            return 0ULL;
        }
    }
    static constexpr size_t kSamples = 41u;
    uint64_t samples[kSamples];
    for (size_t s = 0u; s < kSamples; ++s) {
        bobcat_diag_t diag{};
        const uint64_t t0 = monotonic_ns();
        const bobcat_status_t st =
            bobcat_decode_soft(pc.n, pc.k, llr, &opts, g_scratch_l2, req, g_out, &diag);
        const uint64_t t1 = monotonic_ns();
        if (st != BOBCAT_OK || memcmp(g_out, expected_msg, kb) != 0) {
            return 0ULL;
        }
        samples[s] = (t1 >= t0) ? (t1 - t0) : 1ULL;
    }
    sort_u64(samples, kSamples);
    return samples[kSamples / 2u];
}

// Guard against any future SIMD -> Scalar fallback regression.
static int verify_simd_non_fallback_perf() noexcept {
    static constexpr PerfCase kPerfCases[] = {
        {"512/256 clean ULTRA_FAST",    512u,  256u, BOBCAT_EFFORT_ULTRA_FAST,    0u,                       false},
        {"512/256 clean FAST",          512u,  256u, BOBCAT_EFFORT_FAST,          0u,                       false},
        {"512/256 clean BALANCED",      512u,  256u, BOBCAT_EFFORT_BALANCED,      0u,                       false},
        {"512/256 clean DEEP",          512u,  256u, BOBCAT_EFFORT_DEEP,          0u,                       false},
        {"512/256 clean LOW_RAM_32K",   512u,  256u, BOBCAT_EFFORT_BALANCED,      BOBCAT_FLAG_LOW_RAM_32K,  false},
        {"1024/512 clean FAST",        1024u,  512u, BOBCAT_EFFORT_FAST,          0u,                       false},
        {"1024/512 clean BALANCED",    1024u,  512u, BOBCAT_EFFORT_BALANCED,      0u,                       false},
        {"1024/512 clean DEEP",        1024u,  512u, BOBCAT_EFFORT_DEEP,          0u,                       false},
        {"1024/512 clean LOW_RAM_32K", 1024u,  512u, BOBCAT_EFFORT_BALANCED,      BOBCAT_FLAG_LOW_RAM_32K,  false},
        {"512/256 detour ULTRA_FAST",   512u,  256u, BOBCAT_EFFORT_ULTRA_FAST,    0u,                       true},
        {"512/256 detour FAST",         512u,  256u, BOBCAT_EFFORT_FAST,          0u,                       true},
        {"512/256 detour BALANCED",     512u,  256u, BOBCAT_EFFORT_BALANCED,      0u,                       true},
        {"512/256 detour LOW_RAM_32K",  512u,  256u, BOBCAT_EFFORT_BALANCED,      BOBCAT_FLAG_LOW_RAM_32K,  true},
        {"1024/512 detour ULTRA_FAST", 1024u,  512u, BOBCAT_EFFORT_ULTRA_FAST,    0u,                       true},
        {"1024/512 detour FAST",       1024u,  512u, BOBCAT_EFFORT_FAST,          0u,                       true},
        {"1024/512 detour BALANCED",   1024u,  512u, BOBCAT_EFFORT_BALANCED,      0u,                       true},
        {"256/192 detour FAST",         256u,  192u, BOBCAT_EFFORT_FAST,          0u,                       true},
    };

    static constexpr bobcat_isa_t kSimdIsas[] = {
        BOBCAT_ISA_SSSE3,
        BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX512,
        BOBCAT_ISA_NEON,
    };

    bool supported[4] = {false, false, false, false};
    bool any_simd = false;
    for (size_t si = 0u; si < 4u; ++si) {
        bobcat_decode_opts_t probe = bobcat_decode_opts_default();
        probe.isa = kSimdIsas[si];
        uint8_t dummy_in = 0u, dummy_out = 0u;
        if (bobcat_decode_hard(1u, 1u, &dummy_in, &probe, g_scratch_l2, 32768u, &dummy_out, nullptr) !=
            BOBCAT_ERR_UNSUPPORTED_ISA) {
            supported[si] = true;
            any_simd = true;
        }
    }
    if (!any_simd) return 0;

    static int8_t s_perf_llr[1024];
    static uint8_t s_perf_msg[128];
    static uint8_t s_perf_cw[128];

    for (size_t ci = 0u; ci < sizeof(kPerfCases) / sizeof(kPerfCases[0]); ++ci) {
        const PerfCase &pc = kPerfCases[ci];
        uint32_t rng = 0x515D0000u + static_cast<uint32_t>(ci * 977u);
        fill_msg_bits(rng, pc.k, s_perf_msg);
        if (bobcat_encode(pc.n, pc.k, s_perf_msg, s_perf_cw) != BOBCAT_OK) return __LINE__;
        for (uint32_t b = 0u; b < pc.n; ++b) {
            const unsigned bit = (s_perf_cw[b >> 3u] >> (b & 7u)) & 1u;
            s_perf_llr[b] = bit ? static_cast<int8_t>(-24) : static_cast<int8_t>(24);
        }
        if (pc.noisy_detours) {
            // Deterministic bit-flips forcing non-zero ML syndrome + trellis detour graph construction!
            const uint32_t flips = (pc.n == 512u) ? 14u : 24u;
            for (uint32_t f = 0u; f < flips; ++f) {
                const uint32_t pos = (f * 73u + 11u) % pc.n;
                s_perf_llr[pos] = static_cast<int8_t>(-s_perf_llr[pos] / 3);
            }
        }

        const uint64_t scalar_ns = measure_decode_p50_ns(BOBCAT_ISA_SCALAR, pc, s_perf_llr, s_perf_msg);
        if (scalar_ns == 0ULL) return __LINE__;
        printf("PERF %-27s | SCALAR %4llu.%03llu us",
               pc.label,
               static_cast<unsigned long long>(scalar_ns / 1000ULL),
               static_cast<unsigned long long>(scalar_ns % 1000ULL));

        for (size_t si = 0u; si < 4u; ++si) {
            if (!supported[si]) continue;
            const bobcat_isa_t simd_isa = kSimdIsas[si];
            const uint64_t simd_ns = measure_decode_p50_ns(simd_isa, pc, s_perf_llr, s_perf_msg);
            if (simd_ns == 0ULL) {
                printf("\n");
                return __LINE__;
            }
            const uint64_t speedup_x10 = (simd_ns > 0ULL) ? ((scalar_ns * 10ULL) / simd_ns) : 0ULL;
            printf(" | %-6s %3llu.%03llu us (%llu.%llux)",
                   bobcat_isa_name(simd_isa),
                   static_cast<unsigned long long>(simd_ns / 1000ULL),
                   static_cast<unsigned long long>(simd_ns % 1000ULL),
                   static_cast<unsigned long long>(speedup_x10 / 10ULL),
                   static_cast<unsigned long long>(speedup_x10 % 10ULL));
#if defined(__OPTIMIZE__) && !defined(BOBCAT_FEC_UNDER_SANITIZER)
            // Every native SIMD tier (`AVX512`, `AVX2`, `NEON`) must beat `-mno-sse` / `-mgeneral-regs-only`
            // `SCALAR` by at least 2.0x even under parallel `ctest -j` load (in clean runs it is 4x-30x+).
            if (simd_isa == BOBCAT_ISA_AVX512 || simd_isa == BOBCAT_ISA_AVX2 || simd_isa == BOBCAT_ISA_NEON) {
                if (simd_ns * 2ULL >= scalar_ns) {
                    printf("\n");
                    fprintf(stderr,
                            "FAIL: %s on %s regressed to scalar-like speed (%llu ns vs scalar %llu ns)\n",
                            pc.label,
                            bobcat_isa_name(simd_isa),
                            static_cast<unsigned long long>(simd_ns),
                            static_cast<unsigned long long>(scalar_ns));
                    return __LINE__;
                }
            }
#endif
        }
        printf("\n");
    }
    return 0;
}
#endif

} // namespace

#if defined(BOBCAT_WASM_REACTOR_TEST)
extern "C" __attribute__((visibility("default"))) uint32_t wasm_test_contracts(void) {
    return static_cast<uint32_t>(verify_api_contracts_and_layer2());
}
extern "C" __attribute__((visibility("default"))) uint64_t wasm_test_digest(uint32_t isa_id) {
    int line = 0;
    return run_isa_corpus_digest(static_cast<bobcat_isa_t>(isa_id), &line);
}
#else
int main() {
    const int contract_err = verify_api_contracts_and_layer2();
    if (contract_err != 0) {
        fprintf(stderr, "FAIL: verify_api_contracts_and_layer2 at line %d\n", contract_err);
        return 1;
    }

    static constexpr bobcat_isa_t kTryIsas[] = {
        BOBCAT_ISA_SCALAR,
        BOBCAT_ISA_SSSE3,
        BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX512,
        BOBCAT_ISA_NEON,
        BOBCAT_ISA_WASM_SIMD128,
    };

    int fail_line = 0;
    const uint64_t ref_fnv = run_isa_corpus_digest(BOBCAT_ISA_SCALAR, &fail_line);
    if (ref_fnv == 0ULL) {
        fprintf(stderr, "FAIL: Scalar corpus digest failed at line %d\n", fail_line);
        return 1;
    }
    printf("ISA %-12s -> FNV-1a = 0x%016llx\n",
           bobcat_isa_name(BOBCAT_ISA_SCALAR),
           static_cast<unsigned long long>(ref_fnv));

    int tested = 0;
    for (size_t i = 0u; i < sizeof(kTryIsas) / sizeof(kTryIsas[0]); ++i) {
        const bobcat_isa_t isa = kTryIsas[i];
        if (isa == BOBCAT_ISA_SCALAR) {
            ++tested;
            continue;
        }
        // Probe support via 1-bit decode
        bobcat_decode_opts_t probe = bobcat_decode_opts_default();
        probe.isa = isa;
        uint8_t dummy_in = 0u, dummy_out = 0u;
        const bobcat_status_t pst =
            bobcat_decode_hard(1u, 1u, &dummy_in, &probe, g_scratch_l2, 32768u, &dummy_out, nullptr);
        if (pst == BOBCAT_ERR_UNSUPPORTED_ISA) {
            continue;
        }
        fail_line = 0;
        const uint64_t got_fnv = run_isa_corpus_digest(isa, &fail_line);
        printf("ISA %-12s -> FNV-1a = 0x%016llx\n",
               bobcat_isa_name(isa),
               static_cast<unsigned long long>(got_fnv));
        if (got_fnv == 0ULL || got_fnv != ref_fnv) {
            fprintf(stderr, "FAIL: ISA %s mismatch (got 0x%016llx vs scalar 0x%016llx, line %d)\n",
                    bobcat_isa_name(isa),
                    static_cast<unsigned long long>(got_fnv),
                    static_cast<unsigned long long>(ref_fnv),
                    fail_line);
            return 1;
        }
        ++tested;
    }

    printf("PASS: %d ISA(s) 100%% bit-exact (FNV-1a = 0x%016llx, detected = %s)\n",
           tested,
           static_cast<unsigned long long>(ref_fnv),
           bobcat_isa_name(bobcat_detected_isa()));

#if !defined(BOBCAT_WASM_REACTOR_TEST) && defined(BOBCAT_HAVE_POSIX_CLOCK)
    const int perf_err = verify_simd_non_fallback_perf();
    if (perf_err != 0) {
        fprintf(stderr, "FAIL: verify_simd_non_fallback_perf at line %d\n", perf_err);
        return 1;
    }
#endif
    return 0;
}
#endif
