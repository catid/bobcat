// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace {
alignas(64) uint8_t storage[524288 + 128], plan[16384];
uint8_t msg[8192], word[8192], out[8192];
int8_t q[65536];
unsigned frames;
bool exact(const uint8_t *, uint32_t, void *);
void single_call() {
    for (int i = 0; i < 120; ++i)
        msg[i] = uint8_t(i + 1);
    if (bobcat_encode(1024, 960, msg, word) != BOBCAT_OK)
        std::abort();
    for (int i = 0; i < 1024; ++i)
        q[i] = (word[i / 8] >> (i % 8) & 1) ? -22 : 22;
    for (int j : {11, 84})
        q[j] = -q[j] / 2;
    for (int e = 0; e < 4; ++e) {
        auto opts = bobcat_decode_opts_default();
        opts.verify_cb = exact;
        opts.max_verify_calls = 1;
        opts.effort = bobcat_effort_t(e);
        bobcat_diag_t diag{};
        if (bobcat_decode_soft(1024, 960, q, &opts, storage, sizeof storage, out, &diag) != BOBCAT_OK ||
            diag.verify_calls != 1 || !exact(out, 960, nullptr))
            std::abort();
    }
}
void pinned_trellis() {
    uint8_t mask[] = {0xfe, 0xff};
    msg[0] = msg[1] = 0xff;
    std::memset(q, 0, 641);
    for (unsigned flags : {0u, BOBCAT_FLAG_LOW_RAM_32K}) {
        auto opts = bobcat_decode_opts_default();
        opts.flags = flags;
        opts.verify_cb = exact;
        opts.max_verify_calls = 2;
        opts.known_mask = mask;
        opts.known_bits = msg;
        auto size = bobcat_scratch_bytes(641, 16, opts.effort, flags);
        bobcat_diag_t diag{};
        if (bobcat_decode_soft(641, 16, q, &opts, storage, size, out, &diag) != BOBCAT_OK ||
            diag.verify_calls != 2 || std::memcmp(msg, out, 2))
            std::abort();
    }
}

bool exact(const uint8_t *m, uint32_t k, void *) {
    return !std::memcmp(m, msg, (k + 7) / 8);
}
bool reject(const uint8_t *, uint32_t, void *) {
    return false;
}
void sparse_recovery(unsigned n, unsigned k) {
    // Reuse the nonzero message and encoded word from check(). Force the
    // layered path with a weak discrepancy and no erasures.
    for (unsigned i = 0; i < n; ++i)
        q[i] = (word[i / 8] >> (i % 8) & 1) ? -80 : 80;
    q[0] = q[0] < 0 ? 1 : -1;
    uint8_t mask[86]{};
    mask[0] = 1;
    mask[(k - 1) / 8] |= uint8_t(1u << ((k - 1) % 8));
    for (auto isa : {BOBCAT_ISA_SCALAR, BOBCAT_ISA_SSSE3, BOBCAT_ISA_AVX2, BOBCAT_ISA_AVX512,
                     BOBCAT_ISA_NEON, BOBCAT_ISA_WASM_SIMD128}) {
        auto o = bobcat_decode_opts_default();
        o.isa = isa;
        o.verify_cb = exact;
        o.max_verify_calls = 1;
        o.effort = BOBCAT_EFFORT_ULTRA_FAST;
        o.flags = BOBCAT_FLAG_LOW_RAM_32K;
        bobcat_diag_t diag{};
        auto rc = bobcat_decode_soft(n, k, q, &o, storage, 32768, out, &diag);
        if (rc == BOBCAT_ERR_UNSUPPORTED_ISA && isa != BOBCAT_ISA_SCALAR)
            continue;
        if (rc != BOBCAT_OK || diag.verify_calls != 1 || !exact(out, k, nullptr))
            std::abort();
        o.known_mask = mask;
        o.known_bits = msg;
        std::memset(out, 0xa5, bobcat_packed_bytes(k));
        if (bobcat_decode_soft(n, k, q, &o, storage, 32768, out, &diag) != BOBCAT_OK ||
            diag.verify_calls != 1 || !exact(out, k, nullptr))
            std::abort();
    }
}
// Reject the entire list. Every callback must see a distinct, complete
// payload, even for a partial byte at either end of the rate transition.
struct Rejections {
    unsigned bits, calls, known;
    uint8_t seen[64][86];
    static bool reject(const uint8_t *m, uint32_t k, void *ctx) {
        auto &r = *static_cast<Rejections *>(ctx);
        if (k != r.bits || r.calls >= 64 || ((k & 7) && (m[k / 8] >> (k & 7))))
            std::abort();
        if (r.known && std::memcmp(m, msg, r.known))
            std::abort();
        auto bytes = bobcat_packed_bytes(k);
        for (unsigned i = 0; i < r.calls; ++i)
            if (!std::memcmp(r.seen[i], m, bytes))
                std::abort();
        std::memcpy(r.seen[r.calls++], m, bytes);
        return false;
    }
};
void sparse_list(unsigned n, unsigned k) {
    unsigned seed = n * 65537u + k;
    for (unsigned i = 0; i < n; ++i) {
        seed = 1664525u * seed + 1013904223u;
        q[i] = int(seed >> 27) - 16;
    }
    q[0] = -128;
    q[1] = 127;
    for (unsigned flags : {0u, BOBCAT_FLAG_LOW_RAM_32K}) {
        auto o = bobcat_decode_opts_default();
        o.flags = flags;
        o.verify_cb = Rejections::reject;
        auto size = bobcat_scratch_bytes(n, k, o.effort, flags);
        uint8_t mask[86]{};
        for (unsigned trial : {1u, 7u, 64u, 0u}) {
            // The last run substitutes 160 priors on a weak channel.
            unsigned cap = trial ? trial : 64u;
            Rejections r{k, 0, trial ? 0u : 20u, {}};
            if (r.known) {
                std::memset(mask, 0xff, r.known);
                o.known_mask = mask;
                o.known_bits = msg;
            }
            o.max_verify_calls = cap;
            o.verify_ctx = &r;
            std::memset(out, 0xa5, bobcat_packed_bytes(k));
            bobcat_diag_t diag{};
            auto rc = bobcat_decode_soft(n, k, q, &o, storage, size, out, &diag);
            if (rc != BOBCAT_ERR_BUDGET_EXHAUSTED || r.calls != cap || diag.verify_calls != cap ||
                !(diag.flags_out & BOBCAT_DIAG_FLAG_BUDGET_HIT)) {
                std::fprintf(stderr, "%u/%u cap %u rc %d calls %u flags %u\n", n, k, cap, rc, r.calls,
                             diag.flags_out);
                std::abort();
            }
            for (unsigned j = 0; j < bobcat_packed_bytes(k); ++j)
                if (out[j] != 0xa5)
                    std::abort();
        }
    }
}
void progression(int n, int k, bool pinned = false) {
    unsigned seed = 7;
    for (int i = 0; i < (k + 7) / 8; ++i)
        msg[i] = uint8_t(i * 157 + 13);
    if (k % 8)
        msg[k / 8] &= (1u << (k % 8)) - 1;
    if (bobcat_encode(n, k, msg, word) != BOBCAT_OK)
        std::abort();
    // Weak systematic bits, strong parity and a sparse set of contradictory
    // checks. The two pinned payload positions also have strong wrong signs.
    for (int i = 0; i < n; ++i) {
        seed = seed * 1664525u + 1013904223u;
        int sign = (word[i / 8] >> (i % 8) & 1) ? -1 : 1;
        q[i] = int8_t(sign * (i < k ? 1 : seed >> 26 ? 95 : -95));
        if (pinned && (i == 26 || i == 29))
            q[i] = int8_t(-60 * sign);
    }
    for (unsigned flags : {0u, BOBCAT_FLAG_LOW_RAM_32K})
        for (unsigned cap : {1u, 2u, 5u, 64u}) {
            auto opts = bobcat_decode_opts_default();
            opts.flags = flags;
            uint8_t mask[128]{};
            if (pinned) {
                mask[3] = 0x24;
                opts.known_mask = mask;
                opts.known_bits = msg;
            }
            opts.verify_ctx = mask;
            opts.verify_cb = [](const uint8_t *m, uint32_t bits, void *ctx) {
                auto pins = static_cast<const uint8_t *>(ctx);
                if ((m[3] ^ msg[3]) & pins[3])
                    std::abort();
                return exact(m, bits, nullptr);
            };
            opts.max_verify_calls = cap;
            bool accepted = false;
            for (int e = 0; e <= 3; ++e) {
                opts.effort = bobcat_effort_t(e);
                auto bytes = bobcat_scratch_bytes(n, k, opts.effort, flags);
                bobcat_diag_t diag{};
                bool ok = bobcat_decode_soft(n, k, q, &opts, storage, bytes, out, &diag) == BOBCAT_OK;
                if (diag.verify_calls > cap || (cap > 1 && accepted && !ok) ||
                    (ok && !exact(out, k, nullptr)))
                    std::abort();
                if (cap == 1) {
                    if (bobcat_fec_plan_init(n, k, plan, sizeof plan) != BOBCAT_OK)
                        std::abort();
                    bobcat_diag_t cached{};
                    const bool planned = bobcat_decode_soft_with_plan(
                        plan, q, &opts, storage, bytes, out, &cached) == BOBCAT_OK;
                    if (planned != ok || (ok && !exact(out, k, nullptr)) ||
                        std::memcmp(&cached, &diag, sizeof diag))
                        std::abort();
                }
                accepted = ok;
            }
            if (cap >= 5 && !accepted)
                std::abort();
        }
}
void primary_budget() {
    unsigned seed = 354;
    for (int i = 0; i < 1024; ++i) {
        seed = seed * 1664525u + 1013904223u;
        q[i] = int8_t(int(seed >> 26) - 32);
    }
    for (int k : {768, 896}) {
        for (unsigned cap : {1u, 2u, 64u}) {
            auto opts = bobcat_decode_opts_default();
            opts.verify_cb = reject;
            opts.max_verify_calls = cap;
            opts.effort = BOBCAT_EFFORT_ULTRA_FAST;
            bobcat_diag_t diag{};
            std::memset(out, 165, k / 8);
            if (bobcat_decode_soft(1024, k, q, &opts, storage, sizeof storage, out, &diag) == BOBCAT_OK ||
                diag.verify_calls != (k == 768 ? std::min(2u, cap) : 1u))
                std::abort();
            opts.effort = BOBCAT_EFFORT_DEEP;
            if (bobcat_decode_soft(1024, k, q, &opts, storage, sizeof storage, out, &diag) == BOBCAT_OK ||
                !diag.verify_calls || diag.verify_calls > cap)
                std::abort();
            for (int j = 0; j < k / 8; ++j)
                if (out[j] != 165)
                    std::abort();
        }
    }
}
void trellis_prefix() {
    struct Trace {
        uint8_t rows[64][32];
        unsigned size;
    } reference{}, trace{};
    auto collect = [](const uint8_t *m, uint32_t k, void *ctx) {
        auto &t = *static_cast<Trace *>(ctx);
        if (k != 256 || t.size == 64)
            std::abort();
        for (unsigned i = 0; i < t.size; ++i)
            if (!std::memcmp(m, t.rows[i], 32))
                std::abort();
        std::memcpy(t.rows[t.size++], m, 32);
        return false;
    };
    unsigned state = 61;
    for (int i = 0; i < 2048; ++i) {
        state = 1664525u * state + 1013904223u;
        q[i] = int8_t(int(state >> 26) - 32);
    }
    for (int e = 3; e >= 0; --e) {
        auto o = bobcat_decode_opts_default();
        o.flags = BOBCAT_FLAG_LOW_RAM_32K;
        o.effort = bobcat_effort_t(e);
        o.max_verify_calls = 64;
        o.verify_cb = collect;
        o.verify_ctx = &trace;
        trace.size = 0;
        std::memset(out, 0xa5, 32);
        bobcat_diag_t diag{};
        if (bobcat_decode_soft(2048, 256, q, &o, storage, 32768, out, &diag) == BOBCAT_OK ||
            trace.size != diag.verify_calls || !trace.size)
            std::abort();
        for (int j = 0; j < 32; ++j)
            if (out[j] != 0xa5)
                std::abort();
        if (e < 3 &&
            (trace.size > reference.size || std::memcmp(trace.rows, reference.rows, trace.size * 32)))
            std::abort();
        reference = trace;
    }
}
void check(int n, int k, bool exhaustive = false, bool erase = false, bool weak = false) {
    auto require = [&](bool ok, int line) {
        if (!ok) {
            std::fprintf(stderr, "line %d at %d/%d after %u frames\n", line, n, k, frames);
            std::abort();
        }
    };
#define CHECK(x) require((x), __LINE__)
    unsigned seed = unsigned(n) * 65537u + k;
    for (int i = 0; i < (k + 7) / 8; ++i) {
        seed = 1664525u * seed + 1013904223u;
        msg[i] = uint8_t(seed >> 24);
    }
    if (k % 8)
        msg[k / 8] &= (1u << (k % 8)) - 1;
    msg[0] |= 1;
    CHECK(bobcat_plan_bytes(n, k) <= sizeof plan);
    CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
    CHECK(bobcat_encode_with_plan(plan, msg, word) == BOBCAT_OK);
    CHECK(!(n % 8) || !(word[n / 8] >> (n % 8)));
    for (int i = 0; i < n; ++i) {
        q[i] = (word[i / 8] >> (i % 8) & 1) ? -80 : 80;
        if (erase && i % 11 == 0)
            q[i] = 0;
    }
    if (weak)
        q[11] = q[11] < 0 ? 11 : -11;
    auto o = bobcat_decode_opts_default();
    o.verify_cb = exact;
    for (unsigned flags : {BOBCAT_FLAG_GREEDY_ONLY, BOBCAT_FLAG_LOW_RAM_32K, 0u}) {
        if ((weak || erase) && flags == BOBCAT_FLAG_GREEDY_ONLY)
            continue;
        o.flags = flags;
        for (int e = 0; e <= 3; ++e)
            for (unsigned cap : {1u, 64u}) {
                if (weak && (e != 3 || cap != 64))
                    continue;
                o.effort = bobcat_effort_t(e);
                o.max_verify_calls = cap;
                auto size = bobcat_scratch_bytes(n, k, o.effort, flags);
                CHECK(size && size <= (flags ? 32768u : 524288u));
                std::memset(storage, 0xc9, 64);
                std::memset(storage + 64 + size, 0xc9, 64);
                std::memset(out, 0xa5, (k + 7) / 8);
                bobcat_diag_t diag{};
                auto rc = cap == 1 ? bobcat_decode_soft_with_plan(plan, q, &o, storage + 64, size, out, &diag)
                                   : bobcat_decode_soft(n, k, q, &o, storage + 64, size, out, &diag);
                CHECK(rc == BOBCAT_OK && diag.verify_calls >= 1 && diag.verify_calls <= (weak ? cap : 1u) &&
                      exact(out, k, nullptr));
                if (weak) {
                    auto refused = o;
                    refused.verify_cb = reject;
                    refused.max_verify_calls = 1;
                    std::memset(out, 0xa5, (k + 7) / 8);
                    CHECK(bobcat_decode_soft_with_plan(plan, q, &refused, storage + 64, size, out, &diag) !=
                          BOBCAT_OK);
                    CHECK(diag.verify_calls == 1);
                    for (int i = 0; i < (k + 7) / 8; ++i)
                        CHECK(out[i] == 0xa5);
                }
                for (int i = 0; i < 64; ++i)
                    CHECK(storage[i] == 0xc9 && storage[64 + size + i] == 0xc9);
                ++frames;
                if (exhaustive)
                    return;
            }
    }
#undef CHECK
}
} // namespace
int main(int argc, char **argv) {
    if (argc == 3) {
        for (int n = std::atoi(argv[1]); n <= std::atoi(argv[2]); ++n)
            for (int k = 1; k < n; ++k)
                check(n, k, true);
    } else {
        for (int n :
             {224,  336,  512,  592,  640,  641,  643,  767,  768,  1023, 1024, 1025, 1536,  1537, 1919,
              1920, 1921, 1999, 2047, 2048, 2049, 2053, 4095, 4096, 4097, 6144, 8191, 65521, 65536}) {
            for (int k : {2,
                          8,
                          9,
                          16,
                          17,
                          96,
                          128,
                          168,
                          192,
                          224,
                          255,
                          256,
                          257,
                          296,
                          384,
                          512,
                          552,
                          768,
                          960,
                          1024,
                          n / 8,
                          n / 4,
                          n / 3,
                          n / 3 + 1,
                          n / 2,
                          (n + 1) / 2,
                          2 * n / 3,
                          3 * n / 4,
                          (5 * n + 3) / 6,
                          (7 * n + 4) / 8,
                          15 * n / 16,
                          31 * n / 32,
                          63 * n / 64,
                          n - 65,
                          n - 64,
                          n - 2}) {
                if (k > 0 && k < n)
                    check(n, k);
            }
        }
        for (auto [n, k] : {std::pair{768, 257}, {769, 257}, {770, 257}, {771, 257},
                            {1280, 257}, {1536, 384}, {1539, 513},
                            {1792, 534}, {1792, 552}, {1920, 600}, {2048, 257}, {2048, 600}, {2048, 682}}) {
            check(n, k, false, true);
            sparse_recovery(n, k);
            sparse_list(n, k);
        }
        pinned_trellis();
        single_call();
        trellis_prefix();
        primary_budget();
        progression(2048, 257);
        progression(2048, 512);
        progression(1024, 820);
        progression(1024, 768, true);
        progression(1024, 896, true);
        for (int n : {641, 680, 700, 736, 767})
            for (int k = n / 3 + 1; k <= 256; ++k)
                check(n, k, false, false, true);
        for (int n : {641, 768, 1024, 1536, 2048, 3072, 4096})
            for (int p : {63, 64, 65, 68, 72, 80, 96, 112})
                check(n, n - p, false, false, true);
        for (int n : {768, 1024, 1536, 2048})
            for (int k : {255, 256, 257, 260, 320, 384})
                check(n, k, false, false, true);
    }
    std::printf("%u verified frames\n", frames);
}
