// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::fprintf(stderr, "%d/%d at line %d failed %s\n", n, k, __LINE__, #x);                          \
            std::abort();                                                                                    \
        }                                                                                                    \
    } while (0)

alignas(64) uint8_t state[BOBCAT_SCRATCH_MAX_DEFAULT_BYTES + 64], plan[16384];
int8_t q[65536];
uint8_t message[8192], code[8192], result[8192];

uint32_t next(uint32_t &s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

// Entirely integer channel so the same close calls replay on every ISA.
void samples(int n, int k, uint32_t id, int level, int scale) {
    uint32_t s = 0x9671e264u ^ id;
    for (int j = 0; j < (k + 7) / 8; ++j)
        message[j] = uint8_t(next(s) >> 24);
    if (k % 8)
        message[k / 8] &= (1 << (k % 8)) - 1;
    CHECK(bobcat_encode(n, k, message, code) == BOBCAT_OK);
    for (int i = 0; i < n; ++i) {
        int noise = -1530;
        for (int j = 0; j < 12; ++j)
            noise += int(next(s) >> 24);
        int sign = 1 - 2 * ((code[i / 8] >> (i % 8)) & 1);
        q[i] = int8_t(std::clamp((sign * level * 16 + noise * scale) / 256, -127, 127));
    }
    CHECK(bobcat_plan_bytes(n, k) <= sizeof(plan));
    CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
}

bool accept(const uint8_t *p, uint32_t k, void *) {
    return !std::memcmp(message, p, bobcat_packed_bytes(k));
}

bool decode(int n, int k, int e, bool low, bool cached, bool verify, bool clean = false,
            bool converged = false) {
    auto o = bobcat_decode_opts_default();
    o.effort = bobcat_effort_t(e);
    o.flags = (verify ? 0u : BOBCAT_FLAG_ALLOW_UNVERIFIED) | (low ? BOBCAT_FLAG_LOW_RAM_32K : 0u);
    o.verify_cb = verify ? accept : nullptr;
    o.max_verify_calls = verify ? 64 : 1;
    auto size = bobcat_scratch_bytes(n, k, o.effort, o.flags);
    CHECK(size == (low ? 32768u : 524288u));
    std::memset(result, 0xa6, bobcat_packed_bytes(k));
    std::memset(state + size, 0x57, 64);
    bobcat_diag_t d{};
    auto status = cached ? bobcat_decode_soft_with_plan(plan, q, &o, state, size, result, &d)
                         : bobcat_decode_soft(n, k, q, &o, state, size, result, &d);
    CHECK(status == BOBCAT_OK);
    if (verify) {
        CHECK(d.verify_calls >= 1 && d.verify_calls <= 64 && d.subblocks_verified == 1);
        CHECK((d.flags_out & BOBCAT_DIAG_FLAG_VERIFIED) && !(d.flags_out & BOBCAT_DIAG_FLAG_UNVERIFIED_BEST));
        if (clean)
            CHECK(d.verify_calls == 1 && d.effort_used == BOBCAT_EFFORT_ULTRA_FAST);
    } else {
        CHECK(d.verify_calls == 0 && !d.subblocks_verified);
        CHECK(d.effort_used == o.effort ||
              ((low || converged) && d.effort_used < o.effort && accept(result, k, nullptr)));
        CHECK((d.flags_out & BOBCAT_DIAG_FLAG_UNVERIFIED_BEST) && !(d.flags_out & BOBCAT_DIAG_FLAG_VERIFIED));
    }
    for (int i = 0; i < 64; ++i)
        CHECK(state[size + i] == 0x57);
    return accept(result, k, nullptr);
}

// Each witness first recovers at the indicated effort. A decoder that
// labels the first proposal with the requested tier fails the payload check.
void effort() {
    struct Replay {
        int n, k, id, level, scale, tier;
        bool low;
    };
    // The shared single-pass High policy at 4096/3840 and 4096/3968
    // has the same BALANCED and DEEP unverified search in full memory.
    constexpr Replay frames[] = {
        {1024, 512, 32, 295, 17, 3, false},
        {1024, 512, 46, 295, 17, 2, false},
        {1024, 512, 79, 295, 17, 1, false},
        {2048, 1024, 22, 321, 18, 2, false},
        {2048, 1024, 11, 311, 18, 1, false},
        {2048, 1024, 128, 311, 18, 3, false},
        {4096, 2048, 4, 292, 17, 3, false},
        {4096, 2048, 13, 292, 17, 2, false},
        {4096, 2048, 41, 292, 17, 1, false},
        {8192, 4096, 2, 288, 17, 2, false},
        {8192, 4096, 17, 288, 17, 3, false},
        {8192, 4096, 30, 288, 17, 1, false},
        {1024, 512, 4, 295, 17, 1, true},
        {1024, 512, 62, 295, 17, 2, true},
        {1024, 512, 6, 286, 17, 3, true},
        {2048, 1024, 1, 295, 17, 1, true},
        {2048, 1024, 70, 295, 17, 2, true},
        {2048, 1024, 125, 286, 17, 3, true},
        {4096, 2048, 2, 295, 17, 1, true},
        {4096, 2048, 15, 295, 17, 2, true},
        {4096, 2048, 55, 286, 17, 3, true},
        {8192, 4096, 3, 295, 17, 1, true},
        {8192, 4096, 13, 295, 17, 2, true},
        {8192, 4096, 60, 286, 17, 3, true},
        {4096, 512, 2, 59, 8, 3, false},
        {4096, 512, 23, 59, 8, 2, false},
        {4096, 512, 122, 59, 8, 1, false},
        {4096, 1024, 4, 138, 12, 1, true},
        {4096, 1024, 78, 138, 12, 2, true},
        {4096, 1024, 13, 133, 12, 3, true},
        {4096, 3072, 3, 623, 25, 3, false},
        {4096, 3072, 17, 623, 25, 1, false},
        {4096, 3072, 61, 623, 25, 2, false},
        {8192, 7168, 46, 908, 30, 3, false},
        {8192, 7168, 61, 908, 30, 2, false},
        {8192, 7168, 151, 908, 30, 1, false},
        {16384, 14336, 2, 891, 30, 2, false},
        {16384, 14336, 26, 891, 30, 1, false},
        {16384, 14336, 28, 891, 30, 3, false},
        {4096, 3413, 9, 793, 28, 1, false},
        {4096, 3413, 17, 793, 28, 3, false},
        {4096, 3413, 23, 793, 28, 2, false},
        {4096, 2560, 8, 416, 20, 1, false},
        {4096, 2560, 21, 416, 20, 3, false},
        {4096, 2560, 50, 416, 20, 2, false},
        {4096, 3724, 5, 1080, 34, 3, false},
        {4096, 3724, 11, 1080, 34, 1, false},
        {4096, 3724, 69, 1080, 34, 2, false},
        {4096, 3840, 1, 1286, 36, 1, false},
        {4096, 3840, 3, 1286, 36, 2, false},
        {4096, 3968, 3, 1619, 40, 2, false},
        {4096, 3968, 13, 1619, 40, 1, false},
        {4096, 3968, 3, 1620, 40, 3, true},
        {4096, 3968, 13, 1620, 40, 1, true},
        {4096, 3968, 55, 1620, 40, 2, true},
        {4096, 4032, 4, 1992, 45, 1, false},
        {4096, 4032, 17, 1992, 45, 2, false},
        {4096, 4032, 141, 1932, 45, 3, false},
        {8192, 7680, 1, 1286, 36, 1, false},
        {8192, 7680, 26, 1286, 36, 2, false},
        {8192, 7680, 66, 1286, 36, 3, false},
        {8192, 7680, 1, 1258, 35, 1, true},
        {8192, 7680, 13, 1258, 35, 3, true},
        {8192, 7680, 128, 1258, 35, 2, true},
    };
    for (auto [n, k, id, level, scale, tier, low] : frames) {
        samples(n, k, id, level, scale);
        for (bool cached : {false, true}) {
            CHECK(!decode(n, k, tier - 1, low, cached, false));
            CHECK(decode(n, k, tier, low, cached, false));
        }
    }
}

void recovery() {
    // Both former compact witnesses now recover at the first tier.
    for (int id : {19, 12}) {
        constexpr int n = 4096, k = 3968;
        samples(n, k, id, 1735, 42);
        for (bool cached : {false, true})
            for (int e = 0; e <= 3; ++e)
                CHECK(decode(n, k, e, true, cached, false));
    }
    // Both forward searches exhaust their useful candidates. Reversing
    // the row order on alternate sweeps recovers the transmitted message.
    auto replay = [](int n, int k, unsigned id, int level, int scale) {
        samples(n, k, id, level, scale);
        for (bool cached : {false, true})
            CHECK(decode(n, k, 3, false, cached, true));
    };
    replay(4096, 3413, 5, 802, 29);
    replay(8192, 7168, 85, 906, 30);
    // Recovery on the adjacent solutions of an underdetermined system.
    replay(4096, 3413, 7023, 817, 29);
    replay(8192, 6827, 3731, 846, 29);

    constexpr int n = 4096, k = 512;
    samples(n, k, 178, 59, 8);
    for (bool cached : {false, true})
        CHECK(decode(n, k, 1, false, cached, false));
    for (int id : {7, 75}) {
        samples(n, k, id, 59, 8);
        for (bool cached : {false, true})
            CHECK(decode(n, k, 3, false, cached, false));
    }
}

uint8_t mask[8192];

bool valid_pins(const uint8_t *candidate, uint32_t k, void *) {
    for (uint32_t i = 0; i < (k + 7) / 8; ++i)
        if ((candidate[i] ^ message[i]) & mask[i])
            return false;
    return true;
}

void constraints(int n, int k, int z, int8_t level = 1) {
    // The hard slice is an exact codeword, but disagrees with the pins.
    // Include the end of each vector and a shortened final byte.
    std::memset(mask, 0, sizeof mask);
    std::memset(message, 0, sizeof message);
    for (int i : {0, 31, 32, 63, z - 1, k - 1}) {
        mask[i / 8] |= uint8_t(1 << (i % 8));
        if (i != 31)
            message[i / 8] |= uint8_t(1 << (i % 8));
    }
    std::fill_n(q, n, level);
    CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
    for (bool verify : {false, true})
        for (unsigned flag : {0u, BOBCAT_FLAG_LOW_RAM_32K, BOBCAT_FLAG_GREEDY_ONLY}) {
            auto o = bobcat_decode_opts_default();
            o.flags = flag | (verify ? 0u : BOBCAT_FLAG_ALLOW_UNVERIFIED);
            o.known_mask = mask;
            o.known_bits = message;
            o.verify_cb = verify ? valid_pins : nullptr;
            o.max_verify_calls = 1;
            o.effort = BOBCAT_EFFORT_FAST;
            auto size = bobcat_scratch_bytes(n, k, o.effort, o.flags);
            for (bool cached : {false, true}) {
                std::memset(result, 0x56, (k + 7) / 8);
                std::memset(state + size, 0x42, 64);
                bobcat_diag_t d{};
                auto rc = cached ? bobcat_decode_soft_with_plan(plan, q, &o, state, size, result, &d)
                                 : bobcat_decode_soft(n, k, q, &o, state, size, result, &d);
                if (flag == BOBCAT_FLAG_GREEDY_ONLY) {
                    CHECK(rc != BOBCAT_OK && !d.verify_calls);
                    for (int j = 0; j < (k + 7) / 8; ++j)
                        CHECK(result[j] == 0x56);
                } else {
                    CHECK(rc == BOBCAT_OK && d.verify_calls == unsigned(verify));
                    CHECK(valid_pins(result, k, nullptr));
                }
                for (int i = 0; i < 64; ++i)
                    CHECK(state[size + i] == 0x42);
            }
        }
}

bool reject(const uint8_t *, uint32_t, void *) { return false; }

// The initial hard word is valid. Only the verifier can tell the two
// completions apart. The long lifts here have no sign retries.
void alternative(int n, int k) {
    std::memset(message, 0, sizeof message);
    std::memset(result, 0, sizeof result);
    std::memset(mask, 0, sizeof mask);
    if (n == 25344) {
        // Leave one input unconstrained and erase its entire support.
        std::memset(mask, 0xff, bobcat_packed_bytes(k));
        mask[0] ^= 1;
        result[0] = message[0] = 1;
    } else {
        // One shared pin and a weak, nonzero sign on a nearby codeword.
        mask[0] = 1;
        for (int i : {1688, 1780, 2048, 2524, 2592, 3012, 3480, 3536})
            result[i / 8] |= uint8_t(1 << (i % 8));
    }
    CHECK(bobcat_encode(n, k, result, code) == BOBCAT_OK);
    CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
    for (int i = 0; i < n; ++i)
        q[i] = (code[i / 8] >> (i % 8)) & 1 ? (n == 25344 ? 0 : -1) : 127;
    for (bool cached : {false, true})
        for (int mode = 0; mode < 3; ++mode) {
            auto o = bobcat_decode_opts_default();
            o.effort = mode ? BOBCAT_EFFORT_DEEP : BOBCAT_EFFORT_BALANCED;
            o.max_verify_calls = 2;
            o.known_mask = mask;
            o.known_bits = message;
            o.verify_cb = mode == 2 ? reject : accept;
            bobcat_diag_t d{};
            std::memset(result, 0x56, sizeof result);
            size_t size = bobcat_scratch_bytes(n, k, o.effort, 0);
            std::memset(state + size, 0x42, 64);
            auto rc = cached ? bobcat_decode_soft_with_plan(plan, q, &o, state, size, result, &d)
                             : bobcat_decode_soft(n, k, q, &o, state, size, result, &d);
            CHECK(d.verify_calls == (mode ? 2u : 1u));
            if (mode == 1) {
                CHECK(rc == BOBCAT_OK && d.effort_used == BOBCAT_EFFORT_DEEP);
                CHECK(accept(result, k, nullptr));
            } else {
                CHECK(rc == (mode ? BOBCAT_ERR_BUDGET_EXHAUSTED : BOBCAT_ERR_REJECTED_UNVERIFIED));
                for (auto v : result)
                    CHECK(v == 0x56);
            }
            for (int i = 0; i < 64; ++i)
                CHECK(state[size + i] == 0x42);
        }
}

// A rejecting verifier forces all the workspace transitions, including
// saved byte searches. Check actual message bytes in admission order.
struct Proposals {
    int n, count;
    static bool visit(const uint8_t *m, uint32_t k, void *context) {
        auto &self = *static_cast<Proposals *>(context);
        int n = self.n;
        CHECK(self.count < 64);
        size_t bytes = bobcat_packed_bytes(k);
        if (k % 8)
            CHECK((m[bytes - 1] >> (k % 8)) == 0);
        for (int i = 0; i < self.count; ++i)
            CHECK(std::memcmp(m, self.word[i], bytes));
        std::memcpy(self.word[self.count++], m, bytes);
        return false;
    }
    uint8_t word[64][8192];
};

// A shorter multi-call budget must see a prefix of the same proposals.
// In particular, five entries use the small history and six use the full one.
void limited_calls(int n, int k, int id, int level, int scale, int delivery) {
    static Proposals reference, observed;
    samples(n, k, id, level, scale);
    const size_t length = bobcat_packed_bytes(k);
    for (bool low : {false, true}) {
        auto o = bobcat_decode_opts_default();
        o.flags = low ? BOBCAT_FLAG_LOW_RAM_32K : 0u;
        o.verify_cb = Proposals::visit;
        o.effort = BOBCAT_EFFORT_DEEP;
        auto size = bobcat_scratch_bytes(n, k, o.effort, o.flags);
        for (unsigned cap : {64u, 32u, 16u, 6u, 5u, 2u}) {
            auto &log = cap == 64 ? reference : observed;
            log.n = n;
            log.count = 0;
            o.max_verify_calls = cap;
            o.verify_ctx = &log;
            bobcat_diag_t diag{};
            std::memset(result, 0x5a, length);
            auto rc = bobcat_decode_soft(n, k, q, &o, state, size, result, &diag);
            CHECK(diag.verify_calls == unsigned(log.count));
            CHECK(log.count == std::min(reference.count, int(cap)));
            CHECK(rc == (diag.verify_calls == cap ? BOBCAT_ERR_BUDGET_EXHAUSTED :
                                                   BOBCAT_ERR_REJECTED_UNVERIFIED));
            CHECK(!diag.subblocks_verified);
            for (size_t i = 0; i < length; ++i)
                CHECK(result[i] == 0x5a);
            for (int i = 0; i < log.count; ++i)
                CHECK(!std::memcmp(log.word[i], reference.word[i], length));
        }
        CHECK(reference.count > 0);
        if (!low && delivery) {
            CHECK(reference.count >= delivery);
            CHECK(accept(reference.word[delivery - 1], k, nullptr));
        } else if (!low)
            CHECK(reference.count >= 32);
    }
}

// A private comparison must keep the public budget and leave a rejected
// output untouched. The single candidate must be stable across efforts.
void single_projection(int n, int k, int level, int scale) {
    static Proposals proposals;
    samples(n, k, 917, level, scale);
    uint8_t first[512];
    const auto bytes = bobcat_packed_bytes(k);
    CHECK(bytes <= sizeof first);
    auto o = bobcat_decode_opts_default();
    o.verify_cb = Proposals::visit;
    o.verify_ctx = &proposals;
    proposals.n = n;
    for (unsigned cap : {1u, 64u}) {
        o.max_verify_calls = cap;
        bool seen = false;
        for (int tier = 0; tier <= 3; ++tier) {
            o.effort = bobcat_effort_t(tier);
            proposals.count = 0;
            std::memset(result, 0xc3, bytes);
            bobcat_diag_t diag{};
            const auto size = bobcat_scratch_bytes(n, k, o.effort, 0);
            auto rc = bobcat_decode_soft(n, k, q, &o, state, size, result, &diag);
            CHECK(rc != BOBCAT_OK);
            CHECK(diag.verify_calls == unsigned(proposals.count) && diag.verify_calls <= cap);
            for (size_t j = 0; j < bytes; ++j)
                CHECK(result[j] == 0xc3);
            if (seen && cap == 1)
                CHECK(proposals.count == 1 && !std::memcmp(first, proposals.word[0], bytes));
            if (proposals.count && !seen) {
                std::memcpy(first, proposals.word[0], bytes);
                seen = true;
            }
        }
        CHECK(seen);
    }
}

// A rejecting callback must see the same pinned prefix at every higher
// effort, even when the compact search has to reuse all its workspace.
void compact_prefix(int n, int k) {
    static Proposals prior, current;
    const auto nb = bobcat_packed_bytes(k);
    samples(n, k, 453, 0, 2);
    std::memset(mask, 0, nb);
    auto o = bobcat_decode_opts_default();
    o.flags = BOBCAT_FLAG_LOW_RAM_32K;
    o.verify_cb = Proposals::visit;
    o.verify_ctx = &current;
    current.count = 0;
    current.n = n;
    o.max_verify_calls = 1;
    bobcat_diag_t initial{};
    CHECK(bobcat_decode_soft_with_plan(plan, q, &o, state, 32768, result, &initial) ==
          BOBCAT_ERR_BUDGET_EXHAUSTED);
    CHECK(current.count == 1);
    mask[0] = 1;
    message[0] = current.word[0][0] & 1;
    o.known_mask = mask;
    o.known_bits = message;
    for (unsigned cap : {1u, 64u}) {
        o.max_verify_calls = cap;
        prior.count = 0;
        for (int e = 0; e < 4; ++e) {
            current.count = 0;
            current.n = n;
            o.effort = bobcat_effort_t(e);
            std::memset(state + 32768, 0xe5, 64);
            std::memset(result, 0x5c, nb);
            bobcat_diag_t d{};
            auto rc = bobcat_decode_soft_with_plan(plan, q, &o, state, 32768, result, &d);
            CHECK(rc == (d.verify_calls == cap ? BOBCAT_ERR_BUDGET_EXHAUSTED :
                                                 BOBCAT_ERR_REJECTED_UNVERIFIED));
            CHECK(d.verify_calls == unsigned(current.count) && d.verify_calls <= cap);
            CHECK(current.count >= prior.count);
            for (int i = 0; i < current.count; ++i) {
                CHECK(valid_pins(current.word[i], k, nullptr));
                if (cap > 1 && i < prior.count)
                    CHECK(!std::memcmp(current.word[i], prior.word[i], nb));
                std::memcpy(prior.word[i], current.word[i], nb);
            }
            prior.count = current.count;
            if (cap == 1) {
                // A single proposal can change as the search deepens.
                // The plan and direct paths must make the same choice.
                current.count = 0;
                bobcat_diag_t direct{};
                CHECK(bobcat_decode_soft(n, k, q, &o, state, 32768, result, &direct) == rc);
                CHECK(current.count == prior.count && !std::memcmp(&d, &direct, sizeof(d)));
                for (int j = 0; j < current.count; ++j)
                    CHECK(!std::memcmp(current.word[j], prior.word[j], nb));
            }
            for (size_t i = 0; i < nb; ++i)
                CHECK(result[i] == 0x5c);
            for (int i = 0; i < 64; ++i)
                CHECK(state[32768 + i] == 0xe5);
        }
        CHECK(prior.count > 0);
    }
}

void channel_workspace() {
    static Proposals reference, observed;
    constexpr int shapes[][2] = {{2112, 1056}, {4096, 2048}, {4097, 2048}, {8191, 4095}, {8192, 4096},
                                  {8192, 651}, {32768, 2913}, {16384, 13653}};
    for (auto &shape : shapes) {
        int n = shape[0], k = shape[1];
        samples(n, k, 612, 700, 23);
        uint32_t seed = 718241;
        for (int i = 0; i < n; ++i) {
            if (next(seed) % 19 == 0)
                code[i / 8] ^= 1u << (i % 8);
            q[i] = (code[i / 8] >> (i % 8) & 1) ? -32 : 32;
        }
        const size_t nb = bobcat_packed_bytes(k);
        for (uint32_t flags : {0u, BOBCAT_FLAG_LOW_RAM_32K}) {
            for (int tier = 0; tier <= 3; ++tier) {
                auto o = bobcat_decode_opts_default();
                o.effort = bobcat_effort_t(tier);
                o.flags = flags;
                o.verify_cb = Proposals::visit;
                auto size = bobcat_scratch_bytes(n, k, o.effort, o.flags);
                CHECK(size == (flags ? 32768u : 524288u));
                auto run = [&](int channel, Proposals &log, bobcat_diag_t &diag) {
                    std::memset(result, 0x5a, nb);
                    std::memset(state, 0x39 + channel, size);
                    std::memset(state + size, 0x71, 64);
                    log.count = 0;
                    log.n = n;
                    o.verify_ctx = &log;
                    auto status = channel == 0 ? bobcat_decode_hard(n, k, code, &o, state, size, result, &diag)
                                : channel == 1 ? bobcat_decode_soft(n, k, q, &o, state, size, result, &diag)
                                               : bobcat_decode_soft_with_plan(plan, q, &o, state, size,
                                                                              result, &diag);
                    CHECK(status == BOBCAT_ERR_REJECTED_UNVERIFIED || status == BOBCAT_ERR_BUDGET_EXHAUSTED);
                    CHECK(diag.verify_calls == unsigned(log.count) && !diag.subblocks_verified);
                    for (size_t j = 0; j < nb; ++j)
                        CHECK(result[j] == 0x5a);
                    for (int j = 0; j < 64; ++j)
                        CHECK(state[size + j] == 0x71);
                    return status;
                };
                for (unsigned cap : {0u, 1u, 5u, 6u, 64u}) {
                    if (cap && (tier != 3 || !flags || n < 8191))
                        continue;
                    o.max_verify_calls = cap;
                    bobcat_diag_t baseline{};
                    auto expected = run(0, reference, baseline);
                    CHECK(reference.count > 0 && reference.count <= int(cap ? cap : 64u));
                    for (int channel : {1, 2}) {
                        bobcat_diag_t current{};
                        CHECK(run(channel, observed, current) == expected);
                        CHECK(!std::memcmp(&current, &baseline, sizeof current));
                        CHECK(reference.count == observed.count);
                        for (int j = 0; j < reference.count; ++j)
                            CHECK(!std::memcmp(reference.word[j], observed.word[j], nb));
                    }
                }
            }
        }
    }
}

void rates() {
    struct Rate {
        int numerator, denominator, level, scale;
    };
    constexpr Rate shapes[] = {
        {1, 8, 79, 9}, {1, 4, 170, 13}, {3, 4, 784, 28}, {5, 6, 1024, 32}, {7, 8, 1190, 34},
        {15, 16, 1650, 41}, {31, 32, 2048, 45},
    };
    for (int n : {4096, 8192, 16384}) {
        for (auto [a, b, level, scale] : shapes) {
            int k = (a * n + b / 2) / b;
            samples(n, k, 538, level, scale);
            CHECK(decode(n, k, 3, false, false, false, false, b >= 16));
            CHECK(decode(n, k, 3, false, true, true));
            CHECK(decode(n, k, 3, true, true, false, false, b >= 16));
            CHECK(decode(n, k, 3, true, false, true));
            samples(n, k, 538, 1536, 0);
            CHECK(decode(n, k, 3, false, true, true, true));
        }
    }
}
} // namespace

int main() {
    alternative(25344, 23040);
    alternative(65536, 57344);
    effort();
    recovery();
    constraints(2052, 1026, 32);
    constraints(4096, 2048, 64);
    constraints(8191, 4095, 128);
    constraints(8192, 651, 64);
    constraints(4096, 2048, 64, 127);
    constraints(65536, 3001, 64, 127);
    constraints(4096, 512, 64);
    constraints(4097, 513, 64);
    constraints(8192, 6827, 64);
    constraints(24576, 6144, 192);
    limited_calls(4096, 3968, 1, 1619, 40, 0);
    // The first two messages end mid-byte and first appear on calls
    // nine and thirteen. The final message is recovered on the sixth call.
    limited_calls(8192, 6827, 2, 780, 28, 9);
    limited_calls(8192, 6827, 222, 825, 29, 13);
    limited_calls(16384, 14336, 5311, 919, 30, 6);
    single_projection(1024, 768, 905, 30);
    single_projection(1024, 992, 1910, 44);
    single_projection(1024, 1008, 2000, 45);
    single_projection(2048, 2016, 2000, 45);
    single_projection(4096, 3968, 1619, 40);
    compact_prefix(1500, 100);
    compact_prefix(2048, 1984);
    compact_prefix(4096, 3840);
    compact_prefix(4096, 3968);
    channel_workspace();
    rates();
}
