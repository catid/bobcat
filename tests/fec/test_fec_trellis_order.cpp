// SPDX-License-Identifier: BSD-3-Clause
// Cross-ISA candidate verification order & scratch-poison invariance test.
// Verifies that every rejected proposal, budget cutoff, escalation, tie, erasure,
// clipped observation, and pinned-bit decision matches bit-for-bit across all 6 ISAs
// (`Scalar == SSSE3 == AVX2 == AVX512 == NEON == WASM_SIMD128`), including both
// general trellis shapes and the rate-matched (1024, 512) case.
#include "bobcat/bobcat.h"

#include <stddef.h>
#include <stdint.h>
#if !defined(BOBCAT_WASM_REACTOR_TEST)
#include <cstdio>
#include <initializer_list>
#include <cstring>
#endif

namespace {

static inline void fill_bytes(void *dst, uint8_t val, size_t n) noexcept {
    auto *p = static_cast<uint8_t *>(dst);
    for (size_t i = 0; i < n; ++i) p[i] = val;
}

alignas(64) uint8_t scratch[32768];
alignas(64) uint8_t large[524288];

struct Trace {
    uint64_t h = 14695981039346656037ULL;
    unsigned calls = 0;
    void add(uint8_t x) noexcept { h = (h ^ x) * 1099511628211ULL; }
};

bool reject(const uint8_t *p, uint32_t bits, void *ptr) {
    auto &trace = *static_cast<Trace *>(ptr);
    for (size_t i = 0; i < bobcat_packed_bytes(bits); ++i) trace.add(p[i]);
    ++trace.calls;
    return false;
}

uint64_t run_l1_suite(bobcat_isa_t isa, bool include_1024_512) {
    Trace trace;
    struct Shape { unsigned n, k; };
    constexpr Shape cases[] = {
        {97, 48}, {128, 64}, {256, 192}, {384, 192}, {512, 256}, {512, 384},
        {768, 384}, {1000, 507}, {1024, 64}, {1024, 512}, {1024, 896}
    };
    constexpr unsigned budgets[] = {1, 4, 8, 16, 64, 256};
    uint32_t seed = 109;
    auto random = [&]() noexcept {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return seed;
    };
    for (auto [n, k] : cases) {
        uint8_t msg[128], wire[128], mask[128];
        for (auto &x : msg) x = uint8_t(random());
        for (auto &x : mask) x = uint8_t(random());
        if (!include_1024_512 && n == 1024u && k == 512u) {
            for (unsigned i = 0; i < 7; ++i) {
                if (i == 4 || i == 5) {
                    for (unsigned t = 0; t < n; ++t) (void)random();
                }
                for (unsigned effort = 0; effort < 4; ++effort) (void)random();
            }
            continue;
        }
        if (bobcat_encode(n, k, msg, wire) != BOBCAT_OK) return 0;
        for (unsigned i = 0; i < 7; ++i) {
            int8_t rx[1024];
            for (unsigned t = 0; t < n; ++t) {
                int sign = (wire[t / 8] >> (t % 8)) & 1 ? -1 : 1;
                int x = sign * 23;
                if (i == 0) x = sign > 0 ? 127 : -128;
                if (i == 1) x = sign * (t % 11 ? 64 : 0);
                if (i == 2) x = sign * (t % 29 ? 64 : -64);
                if (i == 4 || i == 5) x += int(random() % 73) - 36;
                rx[t] = int8_t(x);
            }
            for (unsigned effort = 0; effort < 4; ++effort) {
                auto opts = bobcat_decode_opts_default();
                opts.effort = bobcat_effort_t(effort);
                opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
                opts.max_verify_calls = budgets[(i + effort) % 6];
                if (i == 6) {
                    constexpr unsigned boundary[] = {1, 2, 8, 64};
                    opts.max_verify_calls = boundary[effort];
                }
                opts.isa = isa;
                opts.verify_ctx = &trace;
                opts.verify_cb = reject;
                if (i == 5) {
                    opts.known_mask = mask;
                    opts.known_bits = msg;
                }
                uint8_t out[128];
                fill_bytes(out, 0x5a, sizeof(out));
                fill_bytes(scratch, uint8_t(random() & 255), sizeof(scratch));
                bobcat_diag_t diag{};
                trace.calls = 0;
                auto status = bobcat_decode_soft(n, k, rx, &opts, scratch, sizeof(scratch), out, &diag);
                if (status == BOBCAT_ERR_UNSUPPORTED_ISA) return 1;
                if (status != BOBCAT_ERR_UNCORRECTABLE && status != BOBCAT_ERR_BUDGET_EXHAUSTED &&
                    status != BOBCAT_ERR_REJECTED_UNVERIFIED) return 0;
                if (trace.calls > opts.max_verify_calls || diag.verify_calls != trace.calls) return 0;
                for (auto v : out) if (v != 0x5a) return 0;
                trace.add(uint8_t(status));
                trace.add(uint8_t(trace.calls));
                trace.add(uint8_t(trace.calls >> 8));
            }
        }
    }
    return trace.h;
}

uint64_t l2_trace_all_efforts(bobcat_isa_t isa, uint8_t fill) {
    Trace trace;
    uint32_t seed = 518;
    constexpr unsigned lengths[] = {512u, 768u};
    for (unsigned k : lengths) {
        int8_t rx[1024];
        for (auto &x : rx) {
            seed = seed * 1664525u + 1013904223u;
            x = int8_t(int(seed >> 26) - 32);
        }
        for (unsigned effort = 0; effort < 4; ++effort) {
            auto opts = bobcat_decode_opts_default();
            opts.isa = isa;
            opts.effort = bobcat_effort_t(effort);
            opts.max_verify_calls = 64;
            opts.verify_cb = reject;
            opts.verify_ctx = &trace;
            uint8_t out[96];
            fill_bytes(out, 0x5a, sizeof(out));
            fill_bytes(large, fill, sizeof(large));
            bobcat_diag_t diag{};
            trace.calls = 0;
            auto status = bobcat_decode_soft(1024, k, rx, &opts, large, sizeof(large), out, &diag);
            if (status == BOBCAT_ERR_UNSUPPORTED_ISA) return 1;
            if (status != BOBCAT_ERR_UNCORRECTABLE && status != BOBCAT_ERR_BUDGET_EXHAUSTED &&
                status != BOBCAT_ERR_REJECTED_UNVERIFIED) return 0;
            if (trace.calls > opts.max_verify_calls || diag.verify_calls != trace.calls) return 0;
            for (auto v : out) if (v != 0x5a) return 0;
            trace.add(uint8_t(status));
            trace.add(uint8_t(trace.calls));
        }
    }
    return trace.h;
}

} // namespace

#if defined(BOBCAT_WASM_REACTOR_TEST)
extern "C" __attribute__((visibility("default"))) uint64_t wasm_trellis_l1_gen(uint32_t isa_id) {
    return run_l1_suite(static_cast<bobcat_isa_t>(isa_id), false);
}
extern "C" __attribute__((visibility("default"))) uint64_t wasm_trellis_l1_full(uint32_t isa_id) {
    return run_l1_suite(static_cast<bobcat_isa_t>(isa_id), true);
}
extern "C" __attribute__((visibility("default"))) uint64_t wasm_trellis_l2(uint32_t isa_id, uint32_t fill) {
    return l2_trace_all_efforts(static_cast<bobcat_isa_t>(isa_id), static_cast<uint8_t>(fill));
}
#else
// The two-cut fallback can enter compact traceback with 75-byte payloads.
// Seven free coordinates force the search path. Six enumerate the entire
// tied list in Gray order, exercising all 64 slots with a partial last byte.
static bool wide_candidates() {
    alignas(64) uint8_t storage[32768 + 128];
    uint8_t pins[75], out[75];
    int8_t llr[640];
    int16_t wide[640];
    fill_bytes(pins, 255, sizeof(pins));
    auto opts = bobcat_decode_opts_default();
    opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
    opts.effort = BOBCAT_EFFORT_ULTRA_FAST;
    opts.known_bits = opts.known_mask = pins;
    opts.max_verify_calls = 64;
    struct Audit { unsigned calls; bool valid; };
    opts.verify_cb = [](const uint8_t *p, uint32_t k, void *ctx) {
        auto &audit = *static_cast<Audit *>(ctx);
        unsigned i = audit.calls++;
        audit.valid &= k == 599 && i < 64;
        for (int j = 0; j < 74; ++j) audit.valid &= p[j] == 255;
        audit.valid &= p[74] == (1u | ((i ^ (i >> 1)) << 1));
        return false;
    };
    for (unsigned free : {6u, 7u}) {
        pins[74] = free == 6 ? 1 : 0;
        for (int i = 0; i < 640; ++i) {
            llr[i] = free == 6 ? 0 : 127;
            wide[i] = free == 6 ? 0 : 32767;
        }
        for (int q8 = 0; q8 < 2; ++q8) {
            fill_bytes(storage, 0x5d, sizeof(storage));
            fill_bytes(out, 0xab, sizeof(out));
            Audit audit{0, true};
            opts.verify_ctx = &audit;
            bobcat_diag_t diag{};
            auto rc = q8 ? bobcat_decode_soft_q8(640, 599, wide, &opts, storage + 64, 32768, out, &diag)
                         : bobcat_decode_soft(640, 599, llr, &opts, storage + 64, 32768, out, &diag);
            if (!audit.valid || diag.verify_calls != audit.calls) return false;
            if (free == 6 && (rc != BOBCAT_ERR_BUDGET_EXHAUSTED || audit.calls != 64)) return false;
            if (free == 7 && (rc != BOBCAT_ERR_REJECTED_UNVERIFIED || audit.calls)) return false;
            for (auto x : out) if (x != 0xab) return false;
            for (unsigned i = 0; i < 64; ++i)
                if (storage[i] != 0x5d || storage[i + 32832] != 0x5d) return false;
        }
    }
    return true;
}

int main() {
    if (!wide_candidates()) {
        std::fprintf(stderr, "Wide compact candidate regression failed\n");
        return 1;
    }
    constexpr bobcat_isa_t tiers[] = {
        BOBCAT_ISA_SCALAR,
        BOBCAT_ISA_SSSE3,
        BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX512,
        BOBCAT_ISA_NEON,
        BOBCAT_ISA_WASM_SIMD128
    };
    const uint64_t ref_l1_general = run_l1_suite(BOBCAT_ISA_SCALAR, false);
    const uint64_t ref_l1_full    = run_l1_suite(BOBCAT_ISA_SCALAR, true);
    if (!ref_l1_general || ref_l1_general == 1 || !ref_l1_full || ref_l1_full == 1) {
        return 1;
    }
    const uint64_t ref_l2 = l2_trace_all_efforts(BOBCAT_ISA_SCALAR, 0x00);
    if (!ref_l2 || ref_l2 == 1) return 1;
    for (auto isa : tiers) {
        const uint64_t d_gen  = run_l1_suite(isa, false);
        if (d_gen == 1 && isa != BOBCAT_ISA_SCALAR) continue;
        const uint64_t d_full = run_l1_suite(isa, true);
        std::printf("ISA %d: l1_general=%016llx l1_full=%016llx\n",
                    int(isa),
                    static_cast<unsigned long long>(d_gen),
                    static_cast<unsigned long long>(d_full));
        if (d_gen != ref_l1_general || d_full != ref_l1_full) return 1;
        const uint64_t d_l2_00 = l2_trace_all_efforts(isa, 0x00);
        const uint64_t d_l2_55 = l2_trace_all_efforts(isa, 0x55);
        const uint64_t d_l2_a6 = l2_trace_all_efforts(isa, 0xa6);
        std::printf("ISA %d: l2=%016llx\n", int(isa), static_cast<unsigned long long>(d_l2_00));
        if (d_l2_00 != ref_l2 || d_l2_55 != ref_l2 || d_l2_a6 != ref_l2) {
            return 1;
        }
    }
    return 0;
}
#endif
