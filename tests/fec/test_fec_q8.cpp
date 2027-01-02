// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifndef BOBCAT_MAX_BLOCK
#define BOBCAT_MAX_BLOCK 65536
#endif

#if defined(__x86_64__) && !defined(_MSC_VER) && BOBCAT_MAX_BLOCK > 256
#include <immintrin.h>
#endif

namespace {
constexpr uint32_t limit = BOBCAT_MAX_BLOCK;
alignas(64) uint8_t arena[BOBCAT_SCRATCH_MAX_DEFAULT_BYTES + 128];
alignas(64) uint8_t storage[524288], saved[sizeof(storage)];
alignas(64) int16_t samples[limit + 2], snapshot[limit + 2];
uint8_t msg[8192], cw[8192], out[8192], mask[8192];
int8_t bytes[limit];
uint32_t n, k, flags;
int level;

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%u/%u flags=%u level=%d line %d %s\n", n, k, flags, level, __LINE__, #expr); \
    std::abort(); \
} } while (0)

// Exercise the same converter as the translation units, including forced
// scales that the public automatic selector would avoid at the rails.
#define BOBCAT_FEC_TU_ISA 1
#include "../../src/fec/detail/fec_bf_rescale.inl"
#undef BOBCAT_FEC_TU_ISA

int reference_scale(int peak) {
    int s = 4;
    while (peak && s < 10 && peak * (2 << s) <= 120 * 256) ++s;
    return s;
}

int8_t reference_narrow(int x, int s) {
    const int mag = std::min(127, (std::abs(x) * (1 << s) + 128) / 256);
    return int8_t(x < 0 ? -mag : mag);
}

// The peak can be in either half of a 32-bit pair and on either signed
// rail. Compile the production reduction without changing the host baseline.
#if defined(__x86_64__) && !defined(_MSC_VER) && BOBCAT_MAX_BLOCK > 256
namespace peak512 {
#if defined(__clang__)
#pragma clang attribute push(__attribute__((target("avx512f,avx512bw,avx512vl"))), apply_to = function)
#else
#pragma GCC push_options
#pragma GCC target("avx512f,avx512bw,avx512vl")
#endif
#define BOBCAT_FEC_TU_ISA 3
#include "../../src/fec/detail/fec_bf_rescale.inl"
#undef BOBCAT_FEC_TU_ISA

__attribute__((noinline)) void run() {
    alignas(64) int16_t lanes[66]{};
    int8_t dst[65]{};
    for (const int length : {31, 32, 33, 63, 64, 65}) {
        for (int pos = 0; pos < length; ++pos) {
            for (const int x : {-32768, -32767, -961, -960, -959, -481, -480, -479,
                                -241, -240, -239, -121, -120, -119, -61, -60, -59,
                                -31, -30, -29, 0, 29, 30, 31, 59, 60, 61, 119, 120,
                                121, 239, 240, 241, 479, 480, 481, 959, 960, 961, 32767}) {
                lanes[pos + 1] = int16_t(x);
                auto s = bf::select_scale(lanes + 1, length);
                CHECK(s == reference_scale(std::abs(x)));
                bf::convert(lanes + 1, length, s, dst);
                CHECK(dst[pos] == reference_narrow(x, s));
            }
            lanes[pos + 1] = 0;
        }
    }
}
#if defined(__clang__)
#pragma clang attribute pop
#else
#pragma GCC pop_options
#endif
} // namespace peak512
#endif

void check_scales() {
#if defined(__x86_64__) && !defined(_MSC_VER) && BOBCAT_MAX_BLOCK > 256
    if (__builtin_cpu_supports("avx512f") && __builtin_cpu_supports("avx512bw") &&
        __builtin_cpu_supports("avx512vl")) peak512::run();
#endif
    alignas(64) static int16_t src[65538];
    alignas(64) static int8_t dst[65538];
    for (int i = 0; i < 65536; ++i) {
        const int x = i - 32768;
        src[i + 1] = int16_t(x);
        CHECK(bf::select_scale(src + i + 1, 1) == reference_scale(std::abs(x)));
        for (int shift = 0; shift <= 6; ++shift) {
            const int mag = (std::abs(x) + (1 << shift) / 2) >> shift;
            CHECK(bf::rescale(x, shift) == (x < 0 ? -mag : mag));
        }
    }
    for (int s = 4; s <= 10; ++s) {
        level = s;
        for (int tail = 0; tail < 8; ++tail) {
            const int cnt = 65536 - tail;
            dst[0] = dst[cnt + 1] = -128;
            bf::convert(src + 1, cnt, int8_t(s), dst + 1);
            CHECK(dst[0] == -128 && dst[cnt + 1] == -128);
            for (int i = 1; i <= cnt; ++i)
                CHECK(dst[i] == reference_narrow(src[i], s));
        }
    }
}

bool expected(std::span<const uint8_t> x, uint32_t bits) noexcept {
    return k == bits && x.size() == bobcat::packed_bytes(k) && !std::memcmp(x.data(), msg, x.size());
}

bool exact(const uint8_t *p, uint32_t bits, void *) {
    return expected({p, bobcat::packed_bytes(bits)}, bits);
}

bool reject(const uint8_t *, uint32_t, void *) { return false; }

void guards(size_t size, size_t used) {
    CHECK(!std::memcmp(storage, saved, size));
    CHECK(!std::memcmp(samples, snapshot, sizeof(samples)));
    for (size_t j = 0; j < 64; ++j)
        CHECK(arena[j] == 0x6c && arena[64 + used + j] == 0x6c);
    CHECK(out[bobcat::packed_bytes(k) - 1] == msg[bobcat::packed_bytes(k) - 1]);
    if (k < 65529)
        CHECK(out[bobcat::packed_bytes(k)] == 0xa9);
}

// Cross the 64-bit check boundary with fixed wire vectors. An unreliable
// inverted channel bit exercises the algebraic solver on narrow targets.
void check_wide_columns() {
    static constexpr struct {
        uint32_t bits;
        uint64_t fingerprint;
        uint8_t word[12];
    } cases[] = {
        {17, 0xa79918e41ba85b0cULL, {0xbb,0xc5,0x3a,0x96,0xba,0xbf,0x3b,0xf0,0x93,0x3c,0x2f,0xb1}},
        {31, 0x19ee824b25bd2bceULL, {0xc3,0xca,0x21,0x54,0x18,0xb5,0xff,0xe1,0x4b,0xa5,0x1b,0xff}},
        {32, 0x6edb20572fb1763bULL, {0xc3,0xca,0x21,0x54,0x18,0xb5,0xff,0xe1,0x4b,0xa5,0x1b,0xff}},
        {33, 0xf15e42a9ea9c6772ULL, {0xd3,0x49,0x29,0x57,0x1e,0x55,0x3e,0x21,0xcb,0xad,0x47,0xf7}},
    };
    n = 96;
    auto opts = bobcat_decode_opts_default();
    opts.verify_cb = exact;
    opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
    for (const auto &c : cases) {
        k = c.bits;
        const uint8_t input[] = {0x39, 0xb7, 0x5d, 0x67, 0x01};
        const size_t len = bobcat_packed_bytes(k);
        std::memcpy(msg, input, len);
        if (k % 8) msg[len - 1] &= (1u << (k % 8)) - 1u;
        CHECK(bobcat_wire_fingerprint(n, k) == c.fingerprint);
        CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
        CHECK(!std::memcmp(cw, c.word, sizeof(c.word)));
        // Equal reliabilities put the error in a late pivot for 96/17.
        for (bool weak : {true, false}) {
            if (!weak && k != 17) continue;
            for (unsigned i = 0; i < n; ++i) {
                const int sign = ((cw[i / 8] >> (i % 8)) & 1) ? -1 : 1;
                bytes[i] = int8_t(sign * (weak ? (i == 79 ? -1 : 64) : (i == 70 ? -64 : 64)));
                samples[i] = int16_t(16 * bytes[i]);
            }
            const auto size = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
            CHECK(bobcat_decode_soft(n, k, bytes, &opts, arena, size, out, nullptr) == BOBCAT_OK);
            CHECK(!std::memcmp(out, msg, len));
            std::memset(out, 0, len);
            CHECK(bobcat_decode_soft_q8(n, k, samples, &opts, arena, size, out, nullptr) == BOBCAT_OK);
            CHECK(!std::memcmp(out, msg, len));
        }
    }
}

void run(uint32_t nn, uint32_t kk) {
    n = nn;
    k = kk;
    flags = 0;
    level = 0;
    if (n > limit) {
        CHECK(!bobcat_params_valid(n, k));
        CHECK(!bobcat_plan_bytes(n, k));
        CHECK(!bobcat_wire_fingerprint(n, k));
        CHECK(!bobcat_scratch_bytes(n, k, BOBCAT_EFFORT_DEEP, 0));
        return;
    }
    const size_t m = bobcat::packed_bytes(k), size = bobcat::plan_bytes(n, k);
    CHECK(size && size <= sizeof(storage) && size % 64 == 0);
    bobcat::WorkspaceView plan_memory{std::span(storage, size)};
    CHECK(bobcat::plan_init(n, k, plan_memory) == BOBCAT_OK);
    bobcat::PlanView plan(plan_memory);
    bobcat::PlanInfo info{};
    CHECK(plan.info(info) == BOBCAT_OK);
    CHECK(info.plan_bytes == size && info.n_bits == n && info.k_bits == k);
    CHECK(info.wire_fingerprint_u64 && info.wire_fingerprint_u64 == bobcat::wire_fingerprint_u64(n, k));
    CHECK(info.scratch_bytes == bobcat::scratch_bytes(n, k));
    CHECK(info.scratch_bytes_low_ram == bobcat::scratch_bytes(n, k, bobcat::Effort::Deep, 1));
    CHECK(info.scratch_bytes_greedy == 8192);
    CHECK(bobcat::PlanView(std::span(storage, size - 1)).info(info) == BOBCAT_ERR_BUFFER_TOO_SMALL);
    CHECK(bobcat_plan_info(storage, reinterpret_cast<bobcat_plan_info_t *>(storage)) == BOBCAT_ERR_OVERLAP);
    std::memcpy(saved, storage, size);
    for (size_t i = 0; i < m; ++i)
        msg[i] = uint8_t(0x5d + 71 * i + 2 * k);
    if (k & 7)
        msg[m - 1] &= (1u << (k & 7)) - 1u;
    CHECK(bobcat::encode_with_plan(plan, msg, cw) == BOBCAT_OK);
    int16_t *src = samples + 1; // naturally aligned, deliberately not vector-aligned
    const auto channel = std::span<const int16_t>(src, n);
    auto verify = [](std::span<const uint8_t> x, uint32_t bits) { return expected(x, bits); };
    for (uint32_t policy : {0u, bobcat::kFlagLowRam32K, bobcat::kFlagGreedyOnly}) {
        flags = policy;
        const size_t used = bobcat::scratch_bytes(n, k, bobcat::Effort::Deep, flags);
        CHECK(used && used <= (flags == 4 ? 8192u : flags == 1 ? 32768u : 524288u));
        bobcat::WorkspaceView ws{std::span(arena + 64, used)};
        std::memset(arena, 0x6c, sizeof(arena));
        bobcat::Options options;
        options.flags = flags;
        for (int magnitude : {1, 7, 30, 31, 61, 121, 241, 481, 961, 32768}) {
            level = magnitude;
            for (uint32_t i = 0; i < n; ++i) {
                const bool bit = (cw[i / 8] >> (i % 8)) & 1;
                src[i] = int16_t(bit ? -level : std::min(32767, level));
                bytes[i] = bit ? -64 : 64;
            }
            std::memcpy(snapshot, samples, sizeof(samples));
            std::memset(out, 0xa9, sizeof(out));
            const auto result = bobcat::decode_soft_q8_with_plan(plan, channel, ws, out, verify, options);
            CHECK(result.verified() && expected({out, m}, k));
            CHECK(result.diag.verify_calls == 1);
            guards(size, used);
            std::memset(out, 0xa9, sizeof(out));
            const auto plain = bobcat::decode_soft_q8(n, k, channel, ws, out, expected, options);
            CHECK(plain.verified() && expected({out, m}, k));
            CHECK(!std::memcmp(&plain.diag, &result.diag, sizeof(plain.diag)));
            guards(size, used);
        }
        if (policy == bobcat::kFlagGreedyOnly) {
            // Preserve the sign of a unit input next to a saturated symbol.
            // A true erasure must still stop before the first callback.
            for (uint32_t i = 1; i < n; ++i)
                src[i] = src[i] < 0 ? -1 : 1;
            std::memcpy(snapshot, samples, sizeof(samples));
            auto r = bobcat::decode_soft_q8_with_plan(plan, channel, ws, out, verify, options);
            CHECK(r.verified() && r.diag.verify_calls == 1 && expected({out, m}, k));
            guards(size, used);
            if (n > 1) {
                const int16_t last = src[n - 1];
                src[n - 1] = 0;
                std::memset(out, 0xa9, sizeof(out));
                r = bobcat::decode_soft_q8(n, k, channel, ws, out, verify, options);
                CHECK(!r.ok() && r.diag.verify_calls == 0);
                CHECK(std::all_of(out, out + sizeof(out), [](uint8_t x) { return x == 0xa9; }));
                src[n - 1] = last;
            }
        }
        CHECK(bobcat::decode_soft_with_plan(plan, bytes, ws, out, verify, options).verified());
        CHECK(bobcat::decode_soft_q8(n, k, channel.first(n - 1), ws, out, options).status ==
              BOBCAT_ERR_BUFFER_TOO_SMALL);
        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        opts.flags = flags;
        opts.max_verify_calls = 1;
        opts.verify_cb = reject;
        bobcat_diag_t diag{};
        std::memset(out, 0xa9, sizeof(out));
        auto decode = [&](const int16_t *input, void *work, size_t cap, uint8_t *dest) {
            return bobcat_decode_soft_q8_with_plan(storage, input, &opts, work, cap, dest, &diag);
        };
        CHECK(decode(src, ws.data(), used, out) == BOBCAT_ERR_BUDGET_EXHAUSTED);
        CHECK(diag.verify_calls == 1 && (diag.flags_out & BOBCAT_DIAG_FLAG_BUDGET_HIT));
        CHECK(decode(src, ws.data(), used - 1, out) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);
        CHECK(decode(src, ws.data(), used, storage) == BOBCAT_ERR_OVERLAP);
        CHECK(decode(src, ws.data(), used, reinterpret_cast<uint8_t *>(src) + n) == BOBCAT_ERR_OVERLAP);
        CHECK(decode(src, storage, size, out) == BOBCAT_ERR_OVERLAP);
        CHECK(decode(nullptr, ws.data(), used, out) == BOBCAT_ERR_INVALID_ARG);
        CHECK(decode(reinterpret_cast<int16_t *>(reinterpret_cast<uint8_t *>(src) + 1),
                     ws.data(), used, out) == BOBCAT_ERR_INVALID_ARG);
        CHECK(std::all_of(out, out + sizeof(out), [](uint8_t x) { return x == 0xa9; }));
        opts.verify_cb = exact;
        if (flags != bobcat::kFlagGreedyOnly) {
            std::memset(mask, 255, m);
            opts.known_mask = mask;
            opts.known_bits = msg;
            CHECK(decode(src, ws.data(), used, out) == BOBCAT_OK);
            opts.known_mask = opts.known_bits = nullptr;
            guards(size, used);
        }
        CHECK(!std::memcmp(storage, saved, size));
    }
    storage[0] ^= 1;
    CHECK(plan.info(info) == BOBCAT_ERR_INVALID_ARG);
}

// A peak above 960 fixes the block exponent at four. Use independent
// integer division to check sign, clipping, half ties and erasures. Both
// representations must rank the same candidates on a nonuniform channel.
void mixed(uint32_t nn, uint32_t kk) {
    if (nn > limit)
        return;
    n = nn;
    k = kk;
    level = -1;
    int16_t *src = samples + 1;
    const size_t m = bobcat_packed_bytes(k);
    for (size_t i = 0; i < m; ++i)
        msg[i] = uint8_t(i * 29 + 79);
    if (k % 8)
        msg[m - 1] &= uint8_t((1 << (k % 8)) - 1);
    CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
    CHECK(bobcat_fec_plan_init(n, k, storage, sizeof(storage)) == BOBCAT_OK);
    constexpr int levels[] = {32768, 8, 7, 0, 23, 24, 25, 40, 511, 2031, 2032, 2033, 721, 984, 2016, 63, 88};
    for (uint32_t i = 0; i < n; ++i) {
        int x = levels[i % 17];
        if ((cw[i / 8] >> (i % 8)) & 1)
            x = -x;
        if (i % 109 == 1)
            x = -x;
        src[i] = int16_t(std::min(32767, x));
        const int mag = std::min(127, (std::abs(int(src[i])) + 8) / 16);
        bytes[i] = int8_t(src[i] < 0 ? -mag : mag);
    }
    std::memcpy(snapshot, samples, sizeof(samples));
    uint8_t reference[sizeof(out)];
    for (uint32_t policy : {0u, bobcat::kFlagLowRam32K}) {
        flags = policy;
        auto opts = bobcat_decode_opts_default();
        opts.effort = BOBCAT_EFFORT_FAST;
        opts.flags = flags | BOBCAT_FLAG_ALLOW_UNVERIFIED;
        opts.isa = BOBCAT_ISA_SCALAR;
        const size_t size = bobcat_scratch_bytes(n, k, opts.effort, flags);
        bobcat_diag_t base{};
        std::memset(reference, 0xa5, sizeof(reference));
        auto status = bobcat_decode_soft(n, k, bytes, &opts, arena, size, reference, &base);
        // A punctured trellis may exhaust FAST without a proposal.
        CHECK(status == BOBCAT_OK || status == BOBCAT_ERR_UNCORRECTABLE);
        if (status != BOBCAT_OK)
            CHECK(std::all_of(reference, reference + sizeof(reference),
                              [](uint8_t x) { return x == 0xa5; }));
        for (auto isa : {BOBCAT_ISA_SCALAR, BOBCAT_ISA_SSSE3, BOBCAT_ISA_AVX2,
                         BOBCAT_ISA_AVX512, BOBCAT_ISA_NEON, BOBCAT_ISA_AUTO}) {
            opts.isa = isa;
            std::memset(out, 0xa5, sizeof(out));
            bobcat_diag_t actual{};
            auto rc = bobcat_decode_soft_q8_with_plan(storage, src, &opts, arena, size, out, &actual);
            if (rc == BOBCAT_ERR_UNSUPPORTED_ISA && isa != BOBCAT_ISA_AUTO && isa != BOBCAT_ISA_SCALAR)
                continue;
            CHECK(rc == status);
            CHECK(!std::memcmp(reference, out, sizeof(out)));
            CHECK(actual.flags_out == base.flags_out && actual.effort_used == base.effort_used);
            CHECK(!std::memcmp(samples, snapshot, sizeof(samples)));
        }
    }
}

#if BOBCAT_MAX_BLOCK > 2048
struct Trace {
    unsigned count = 0;
    bool record = false;
};

bool compare_offer(const uint8_t *p, uint32_t bits, void *opaque) {
    auto &trace = *static_cast<Trace *>(opaque);
    CHECK(bits == k && trace.count < 64);
    auto *slot = storage + 8192 * trace.count++;
    if (trace.record)
        std::memcpy(slot, p, bobcat_packed_bytes(k));
    else
        CHECK(!std::memcmp(p, slot, bobcat_packed_bytes(k)));
    return false;
}

void streamed_spc(uint32_t length, int peak, unsigned budget, uint32_t policy) {
    n = length;
    k = n - 1;
    flags = policy;
    level = peak;
    const int s = reference_scale(peak);
    auto *src = samples + 1;
    for (uint32_t i = 0; i < n; ++i) {
        // Cover both signs of every rounding threshold, and equal minima
        // on opposite sides of a tile boundary with odd parity.
        int v = peak == 32768 ? int((i * 379u) & 65535u) - 32768 : peak;
        if (peak != 32768 && peak && (i == 2047 || i == 2048))
            v = i == 2047 ? -8 : 8;
        src[i] = int16_t(v);
        bytes[i] = reference_narrow(v, s);
    }
    std::memcpy(snapshot, samples, sizeof(samples));
    auto opts = bobcat_decode_opts_default();
    opts.flags = policy;
    opts.max_verify_calls = budget;
    opts.verify_cb = compare_offer;
    const auto size = bobcat_scratch_bytes(n, k, opts.effort, flags);
    CHECK(size == 8192);
    alignas(64) static uint8_t tiny[8192 + 128];
    for (auto isa : {BOBCAT_ISA_SCALAR, BOBCAT_ISA_SSSE3, BOBCAT_ISA_AVX2,
                     BOBCAT_ISA_AVX512, BOBCAT_ISA_NEON, BOBCAT_ISA_AUTO}) {
        opts.isa = isa;
        for (bool q8 : {false, true}) {
            std::memset(tiny, 0x65, sizeof(tiny));
            std::memset(out, 0xda, sizeof(out));
            Trace trace{0, isa == BOBCAT_ISA_SCALAR && !q8};
            opts.verify_ctx = &trace;
            bobcat_diag_t diag{};
            const auto rc = q8
                ? bobcat_decode_soft_q8(n, k, src, &opts, tiny + 64, size, out, &diag)
                : bobcat_decode_soft(n, k, bytes, &opts, tiny + 64, size, out, &diag);
            if (rc == BOBCAT_ERR_UNSUPPORTED_ISA && isa != BOBCAT_ISA_AUTO && isa != BOBCAT_ISA_SCALAR)
                continue;
            CHECK(rc == BOBCAT_ERR_BUDGET_EXHAUSTED);
            CHECK(diag.verify_calls == budget && trace.count == budget);
            CHECK(diag.flags_out & BOBCAT_DIAG_FLAG_BUDGET_HIT);
            CHECK(std::all_of(out, out + sizeof(out), [](uint8_t v) { return v == 0xda; }));
            CHECK(!std::memcmp(samples, snapshot, sizeof(samples)));
            for (unsigned i = 0; i < 64; ++i)
                CHECK(tiny[i] == 0x65 && tiny[64 + size + i] == 0x65);
        }
    }
}

// A zero mask disables the directly mapped column shortcut while imposing
// no constraints. Both paths must deliver the same two candidate payloads.
void packed_columns() {
    flags = BOBCAT_FLAG_LOW_RAM_32K;
    auto opts = bobcat_decode_opts_default();
    opts.flags = flags;
    opts.max_verify_calls = 2;
    opts.verify_cb = [](const uint8_t *p, uint32_t bits, void *ctx) {
        if (!static_cast<Trace *>(ctx)->count) {
            for (uint32_t i = 0; i < k / 8; ++i)
                CHECK(p[i] == (msg[i] ^ (i == 1 ? 0x20 : 0)));
        }
        compare_offer(p, bits, ctx);
        return exact(p, bits, nullptr);
    };
    std::memset(mask, 0, sizeof(mask));
    const uint32_t frames[][2] = {{16384, 8192}, {32768, 16384}, {65536, 16384}, {65536, 32768}};
    for (const auto &frame : frames) {
        n = frame[0];
        k = frame[1];
        for (unsigned i = 0; i < k / 8; ++i)
            msg[i] = uint8_t(i * 73 + 19);
        CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
        for (int peak : {32767, 960, 480, 240, 120, 60, 30}) {
            level = peak;
            auto *src = samples + 1;
            for (unsigned i = 0; i < n; ++i) {
                int v = peak - int(i % unsigned(std::min(57, peak / 2)));
                src[i] = int16_t(cw[i / 8] & (1 << (i % 8)) ? -v : v);
            }
            src[13] = src[13] < 0 ? 17 : -17;
            for (bool slow : {true, false}) {
                Trace trace{0, slow};
                opts.verify_ctx = &trace;
                opts.known_mask = slow ? mask : nullptr;
                opts.known_bits = slow ? msg : nullptr;
                bobcat_diag_t diag{};
                std::memset(out, 0, sizeof(out));
                CHECK(bobcat_decode_soft_q8(n, k, src, &opts, arena, 32768, out, &diag) == BOBCAT_OK);
                CHECK(diag.verify_calls == 2 && trace.count == 2 && !std::memcmp(out, msg, k / 8));
                if (peak <= 120) CHECK(diag.effort_used == BOBCAT_EFFORT_DEEP);
            }
        }
    }
}
#endif

// The uncoded wire has one constrained hard decision. A verifier can
// reject that decision but cannot supply any missing parity information.
void check_identity() {
    for (uint32_t size : {1u, 13u, limit}) {
        n = k = size;
        const auto width = bobcat_packed_bytes(k);
        const auto plan_size = bobcat_plan_bytes(n, k);
        CHECK(plan_size && plan_size <= sizeof(storage));
        CHECK(bobcat_fec_plan_init(n, k, storage, plan_size) == BOBCAT_OK);
        std::memset(cw, 0, width);
        std::memset(msg, 0, width);
        std::memset(mask, 0, width);
        // Rejecting the observation must never cause an inferred bit
        // change. Pin the final bit for frames longer than one bit.
        if (k > 1) {
            msg[(k - 1) >> 3] = uint8_t(1u << ((k - 1) & 7u));
            mask[(k - 1) >> 3] = msg[(k - 1) >> 3];
        }
        std::fill_n(bytes, n, int8_t(14));
        std::fill_n(samples, n, int16_t(224));
        for (flags = 0; flags <= BOBCAT_FLAG_LOW_RAM_32K; ++flags) {
            auto o = bobcat_decode_opts_default();
            o.flags = flags;
            o.known_mask = mask;
            o.known_bits = msg;
            const auto sz = bobcat_scratch_bytes(n, k, o.effort, flags);
            CHECK(sz == BOBCAT_SCRATCH_MAX_GREEDY_BYTES);
            bobcat_diag_t d{};
            auto run = [&](int form) {
                if (form == 0) return bobcat_decode_hard(n, k, cw, &o, arena, sz, out, &d);
                if (form == 1) return bobcat_decode_soft(n, k, bytes, &o, arena, sz, out, &d);
                if (form == 2) return bobcat_decode_soft_with_plan(storage, bytes, &o, arena, sz, out, &d);
                if (form == 3) return bobcat_decode_soft_q8(n, k, samples, &o, arena, sz, out, &d);
                return bobcat_decode_soft_q8_with_plan(storage, samples, &o, arena, sz, out, &d);
            };
            for (int form = 0; form < 5; ++form) {
                o.verify_cb = nullptr;
                o.verify_ctx = nullptr;
                CHECK(run(form) == BOBCAT_OK);
                CHECK(!std::memcmp(msg, out, width));
                CHECK(!d.verify_calls && (d.flags_out & BOBCAT_DIAG_FLAG_UNVERIFIED_BEST));
                CHECK(!(d.flags_out & BOBCAT_DIAG_FLAG_VERIFIED));
                struct Witness { unsigned calls; bool accept; } w{};
                o.verify_ctx = &w;
                o.verify_cb = [](const uint8_t *p, uint32_t bits, void *ctx) {
                    auto &state = *static_cast<Witness *>(ctx);
                    CHECK(++state.calls == 1 && bits == k);
                    CHECK(!std::memcmp(p, msg, bobcat_packed_bytes(bits)));
                    return state.accept;
                };
                for (uint32_t cap : {0u, 1u, 8u, 9u, 10u, 64u}) {
                    o.max_verify_calls = cap;
                    std::memset(out, 0xd7, width);
                    w = {0, false};
                    CHECK(run(form) == (cap == 1 ? BOBCAT_ERR_BUDGET_EXHAUSTED :
                                                   BOBCAT_ERR_REJECTED_UNVERIFIED));
                    CHECK(w.calls == 1 && d.verify_calls == 1 && d.subblocks_verified == 0);
                    CHECK(bool(d.flags_out & BOBCAT_DIAG_FLAG_BUDGET_HIT) == (cap == 1));
                    CHECK(std::all_of(out, out + width, [](uint8_t b) { return b == 0xd7; }));
                    w = {0, true};
                    CHECK(run(form) == BOBCAT_OK && !std::memcmp(msg, out, width));
                    CHECK(w.calls == 1 && d.verify_calls == 1 && d.subblocks_verified == 1);
                    CHECK(d.effort_used == (cap == 1 || cap == 8 ? BOBCAT_EFFORT_DEEP :
                                            cap == 9 ? BOBCAT_EFFORT_BALANCED :
                                                       BOBCAT_EFFORT_ULTRA_FAST));
                    CHECK((d.flags_out & BOBCAT_DIAG_FLAG_VERIFIED) != 0);
                }
                for (auto effort : {BOBCAT_EFFORT_FAST, BOBCAT_EFFORT_BALANCED}) {
                    const unsigned first = effort == BOBCAT_EFFORT_FAST ? 1u : 2u;
                    o.effort = effort;
                    for (unsigned cap : {first, first + 1}) {
                        o.max_verify_calls = cap;
                        w = {0, true};
                        CHECK(run(form) == BOBCAT_OK && w.calls == 1);
                        CHECK(d.effort_used == (cap == first ? effort : BOBCAT_EFFORT_ULTRA_FAST));
                    }
                }
                o.effort = BOBCAT_EFFORT_DEEP;
            }
            o.verify_cb = nullptr;
            o.verify_ctx = nullptr;
            o.flags |= BOBCAT_FLAG_GREEDY_ONLY;
            if (k > 1)
                CHECK(run(4) == BOBCAT_ERR_UNCORRECTABLE && !d.verify_calls);
            o.known_mask = o.known_bits = nullptr;
            CHECK(run(4) == BOBCAT_OK);
            samples[0] = 0;
            std::memset(out, 0xd7, width);
            CHECK(run(4) == BOBCAT_ERR_UNCORRECTABLE && !d.verify_calls);
            CHECK(std::all_of(out, out + width, [](uint8_t b) { return b == 0xd7; }));
            samples[0] = 224;
        }
    }
}

} // namespace

int main() {
    check_identity();
    static constexpr uint32_t shapes[][2] = {
        {1, 1}, {3, 2}, {17, 1}, {64, 63}, {64, 32}, {96, 95}, {97, 17}, {112, 110},
        {128, 64}, {224, 104}, {256, 128}, {257, 127}, {639, 512}, {640, 320},
        {641, 513}, {641, 576}, {768, 257}, {1024, 960}, {1792, 598}, {2048, 160},
        {2048, 1024}, {2049, 160}, {6144, 5952}, {65535, 65533}, {65536, 1},
        {65536, 12}, {65536, 16}, {65536, 256}, {65536, 16384}, {65536, 32768},
        {65536, 32769}, {65536, 63488}, {65536, 65535}, {65536, 65536}
    };
    n = k = 1;
    check_wide_columns();
    check_scales();
#if BOBCAT_MAX_BLOCK > 2048
    packed_columns();
    for (auto policy : {0u, bobcat::kFlagLowRam32K}) {
        for (int peak : {0, 30, 60, 120, 240, 480, 960, 961, 32768})
            streamed_spc(65536, peak, 64, policy);
        streamed_spc(65535, 960, 64, policy);
        streamed_spc(4096, 32768, 1, policy);
    }
    n = k = 1;
#endif
    const uint8_t pin[] = {1};
    bobcat::Options opts;
    opts.known_mask = opts.known_bits = pin;
    opts.flags = bobcat::kFlagGreedyOnly;
    bobcat::WorkspaceView ws{std::span(arena, 8192)};
    for (int16_t x : {0, 1, 32767}) {
        out[0] = 0xad;
        int calls = 0;
        auto result = bobcat::decode_soft_q8(1, 1, {&x, 1}, ws, out,
            [&](const uint8_t *, uint32_t) { ++calls; return true; }, opts);
        CHECK(result.status == BOBCAT_ERR_REJECTED_UNVERIFIED);
        CHECK(!calls && !result.diag.verify_calls && out[0] == 0xad);
    }
    CHECK(!bobcat_params_valid(limit + 1, 1));
    for (auto &shape : shapes)
        run(shape[0], shape[1]);
    for (auto &shape : shapes)
        if (shape[1] > 1 && shape[1] < shape[0])
            mixed(shape[0], shape[1]);
    std::printf("Q8 planned and direct profile %u passed\n", limit);
}
