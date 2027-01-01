// SPDX-License-Identifier: BSD-3-Clause
#include "../../src/fec/detail/fec_wire_v2.hpp"
#include <bobcat/bobcat.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

using bobcat::fec_detail::v2::classify;
using bobcat::fec_detail::v2::Engine;

static_assert(classify(0, 0) == Engine::Invalid && classify(1, 0) == Engine::Invalid);
static_assert(classify(1, 2) == Engine::Invalid && classify(65537, 1) == Engine::Invalid);
static_assert(classify(UINT32_MAX, UINT32_MAX) == Engine::Invalid);
static_assert(classify(1, 1) == Engine::Identity && classify(2, 1) == Engine::Repetition);
static_assert(classify(3, 2) == Engine::Spc && classify(18, 16) == Engine::Fwht);

static_assert(classify(641, 513) == Engine::High && classify(641, 511) == Engine::Rates);
static_assert(classify(768, 614) == Engine::High && classify(768, 613) == Engine::Rates);
static_assert(classify(1024, 819) == Engine::High && classify(1025, 820) == Engine::Rates);

// Independent interval oracle. Paint from the broadest family to the most
// specific one. Array offset k-1 describes the k-bit payload. These are
// inclusive REDUNDANCY bounds, independent of the production predicates.
static void reference(Engine *row, unsigned n) {
    if (n > 640) {
        const unsigned last_high = n <= 1024 ? 1 + (n - 1) / 5 :
                                   n < 2049 ? (n - 8) / 8 : (n + 7) / 16;
        const unsigned last_alg = n > 32768 ? 111 : n > 8192 ? 95 : n > 3072 ? 79 : 64;
        std::fill_n(row, std::min(n / 3, 256u), Engine::Trellis);
        std::fill(row + std::min(n / 3, 256u), row + n - last_high - 1, Engine::Rates);
        std::fill(row + n - last_high - 1, row + n - last_alg - 1, Engine::High);
        std::fill(row + n - last_alg - 1, row + n, Engine::Algebraic);
    } else if (n >= 97) {
        std::fill_n(row, n - 41, Engine::Trellis);
        std::fill_n(row + n - 41, 41, Engine::Algebraic);
    } else {
        std::fill_n(row, n, Engine::Algebraic);
    }
    std::fill_n(row, std::min(n, 16u), Engine::Fwht);
    if (n >= 2)
        row[n - 2] = Engine::Spc;
    row[0] = Engine::Repetition;
    row[n - 1] = Engine::Identity;
}

struct Counts { uint64_t pairs, errors; };

static Counts scan(unsigned first) {
    alignas(64) Engine expected[65536], actual[65536];
    uint64_t pairs = 0, errors = 0;
    for (unsigned n = first; n <= 65536; n += 2) {
        reference(expected, n);
        // Split at the last possible folded-trellis dimension so vector
        // optimizers can hoist its bound. Both loops call the real classifier.
        for (unsigned k = 1; k <= n && k <= 256; ++k)
            actual[k - 1] = classify(n, k);
        for (unsigned k = 257; k <= n; ++k)
            actual[k - 1] = classify(n, k);
        if (std::memcmp(actual, expected, n)) {
            for (unsigned i = 0; i < n; ++i) {
                if (actual[i] != expected[i] && errors++ < 10)
                    std::fprintf(stderr, "n=%u k=%u expected=%u actual=%u\n",
                                 n, i + 1, unsigned(expected[i]), unsigned(actual[i]));
            }
        }
        pairs += n;
    }
    return {pairs, errors};
}

namespace {
// Pin the construction, including the six explicit PEG layouts, on both
// sides of size, dimension and rate cutoffs. The expected fingerprints
// are identical in every profile that supports the specified shape.
using bobcat::fec_detail::v2::Mode;
using bobcat::fec_detail::v2::mode;
struct Fixture {
    uint32_t n, k;
    Mode construction;
    uint64_t fingerprint;
};
constexpr Fixture fixtures[] = {
    {1, 1, Mode::Identity, 0x208f1bc8de335a66ULL},
    {65536, 65536, Mode::Identity, 0x198bf8bbce908766ULL},
    {2, 1, Mode::Repetition, 0xb8db9c181b6d1de6ULL},
    {65536, 1, Mode::Repetition, 0x481dc6aafe084e2dULL},
    {3, 2, Mode::Spc, 0x4d5b0c944a884264ULL},
    {96, 95, Mode::Spc, 0x2fb81669e09aed40ULL},
    {65536, 65535, Mode::Spc, 0x663c438797e580caULL},
    {4, 2, Mode::Block422, 0x2112c5cbf63bc8a4ULL},
    {24, 12, Mode::Parent, 0x47965d0a4139ae2eULL},
    {32, 16, Mode::Parent, 0xba5e159a4b2ccad8ULL},
    {48, 16, Mode::Parent, 0x294f8cf17a92bba6ULL},
    {63, 6, Mode::Simplex, 0xcc0aca0390974613ULL},
    {1023, 10, Mode::Simplex, 0xba6e0e87c484adb2ULL},
    {65536, 10, Mode::Simplex, 0x8526a1aa94ded4c9ULL},
    {2047, 11, Mode::Hashed, 0x6005c774462d8904ULL},
    {2048, 11, Mode::Hashed, 0x7d1e8eb54f91ae65ULL},
    {2049, 11, Mode::Hashed, 0x83781c02565c8c12ULL},
    {65536, 12, Mode::Hashed, 0x7733867aa4aad222ULL},
    {49, 16, Mode::Prefix, 0xde0a84bd7097cc15ULL},
    {96, 16, Mode::Prefix, 0xa2610263a544f1fcULL},
    {2046, 11, Mode::Prefix, 0x4ad173cadbdc329aULL},
    {2048, 12, Mode::Prefix, 0x59cdae6bbe955906ULL},
    {32, 23, Mode::ShortAlgebraic, 0xa969fcdc6cdad95eULL},
    {96, 17, Mode::ShortAlgebraic, 0xa79918e41ba85b0cULL},
    {97, 57, Mode::ShortAlgebraic, 0xa6ba906e064e59c6ULL},
    {112, 110, Mode::ShortAlgebraic, 0x8abe4e9987d4b9d8ULL},
    {640, 600, Mode::ShortAlgebraic, 0x38be51bf27f8b5a9ULL},
    {641, 577, Mode::LongAlgebraic, 0x041fdd94ebf4e4a2ULL},
    {3072, 3008, Mode::LongAlgebraic, 0x55c8934927c03e61ULL},
    {3073, 2994, Mode::LongAlgebraic, 0x858f88d583b8f101ULL},
    {8192, 8113, Mode::LongAlgebraic, 0xe8ecab2c845bdabcULL},
    {8193, 8098, Mode::LongAlgebraic, 0xeffadd72fea1aa5dULL},
    {32768, 32673, Mode::LongAlgebraic, 0x15906243a7898faeULL},
    {32769, 32658, Mode::LongAlgebraic, 0x32368d03e69aa8d8ULL},
    {65536, 65425, Mode::LongAlgebraic, 0xa2bef9451abcafb9ULL},
    {97, 17, Mode::Circular10, 0xa487642d0c644ad0ULL},
    {256, 79, Mode::Circular10, 0xb189c16e8d518290ULL},
    {257, 79, Mode::Terminated10, 0x08702bd79ae042b0ULL},
    {640, 17, Mode::Terminated10, 0x1f7a363bf281fa48ULL},
    {2049, 17, Mode::Terminated10, 0x4bee251b157c26a2ULL},
    {65536, 79, Mode::Terminated10, 0xc1bd9e18ec19c5c9ULL},
    {128, 86, Mode::Circular12, 0xfcba1e39ec2be28bULL},
    {224, 80, Mode::Circular12, 0x9030db3877821217ULL},
    {256, 128, Mode::Circular12, 0x49c5cadc9a3f37b8ULL},
    {257, 80, Mode::Circular12, 0x07fbb54414a5ea02ULL},
    {512, 256, Mode::Circular12, 0xe45eae3580d49df3ULL},
    {639, 512, Mode::Circular12, 0x95c2bf7cc742cb4eULL},
    {640, 599, Mode::Circular12, 0xf14b0b29dec2437aULL},
    {641, 213, Mode::Circular12, 0xec97adbb55b4fc17ULL},
    {2048, 160, Mode::Circular12, 0xdc55431769227b57ULL},
    {2049, 160, Mode::Circular12, 0x3237fa29ad778eb0ULL},
    {65536, 256, Mode::Circular12, 0xa2e60cf471d8379cULL},
    {641, 214, Mode::SmallLift, 0x1bae729de7264c92ULL},
    {641, 511, Mode::SmallLift, 0x522881625e229e6aULL},
    {768, 257, Mode::SmallLift, 0x728462918f8d30b4ULL},
    {1024, 818, Mode::SmallLift, 0xf861fc7084b459c3ULL},
    {1025, 820, Mode::SmallLift, 0x7393856f337abb19ULL},
    {1792, 598, Mode::SmallLift, 0x7a021da8e254bbf3ULL},
    {2048, 1024, Mode::SmallLift, 0x1735e27836958990ULL},
    {2048, 1792, Mode::SmallLift, 0xef2da6fde59195b5ULL},
    {2049, 257, Mode::LongLift, 0x0a5e787287ff9a6bULL},
    {9216, 4608, Mode::LongLift, 0x5e1808b2e192fd63ULL},
    {9217, 4609, Mode::LongLift, 0xda3f8a7aecff2455ULL},
    {65536, 16384, Mode::LongLift, 0xf38f73b2221a2bf8ULL},
    {65536, 32768, Mode::LongLift, 0xe316be7afa9d88bfULL},
    {65536, 32769, Mode::LongLift, 0x7f4e4b9ecc21f2a4ULL},
    {65536, 36864, Mode::LongLift, 0x04d508dddc338958ULL},
    {65536, 61439, Mode::LongLift, 0x7dc25abed5c4362eULL},
    {641, 512, Mode::Generated, 0x95daa640853e0755ULL},
    {641, 576, Mode::Generated, 0x7424063bdda0ad59ULL},
    {768, 614, Mode::Generated, 0x54ccb80e99a45b9aULL},
    {1024, 819, Mode::Generated, 0x0997535458842275ULL},
    {1025, 899, Mode::Generated, 0xf2b5d21dee4b64adULL},
    {2048, 1793, Mode::Generated, 0xed20e335a3671776ULL},
    {3073, 2993, Mode::Generated, 0x361b4814e2041327ULL},
    {8193, 8097, Mode::Generated, 0xf9e26cbf07d78341ULL},
    {32769, 32657, Mode::Generated, 0x9ad9dc6bfdd0341fULL},
    {65536, 65424, Mode::Generated, 0x4afe16be5f834458ULL},
    {3584, 3472, Mode::Peg3584, 0x30d708a4b6dfa6b9ULL},
    {5120, 4928, Mode::Peg5120, 0x1d653fbadb5fbebdULL},
    {6144, 5952, Mode::Peg6144, 0x772bdcadef059d05ULL},
    {8192, 8000, Mode::Peg8192, 0xf991a1ddc9b7d7d5ULL},
    {16384, 16256, Mode::Peg16384, 0x99710b2217303c95ULL},
    {65535, 65343, Mode::Peg65535, 0xc6f99f1f4e2c246aULL},
};

static void check(bool ok, unsigned n, unsigned k, int line) {
    if (!ok) {
        std::fprintf(stderr, "dispatch plan %u/%u failed at line %d\n", n, k, line);
        std::abort();
    }
}

#define CHECK(expr) check((expr), n, k, __LINE__)

alignas(64) uint8_t plan[16384], scratch[BOBCAT_SCRATCH_MAX_GREEDY_BYTES];
uint8_t message[8192], wire[8192], cached[8192], decoded[8192];
int16_t samples[65536];

static bool verify(const uint8_t *candidate, uint32_t bits, void *) {
    return !std::memcmp(message, candidate, (bits + 7) / 8);
}

static void public_plan(unsigned n, unsigned k, Engine expected, uint64_t fingerprint = 0) {
    static constexpr uint32_t engines[] = {0, 0, 0, 0, 1, 2, 3, 4, 4};
    CHECK(classify(n, k) == expected);
    const auto size = bobcat_plan_bytes(n, k);
    if (n > BOBCAT_MAX_BLOCK) {
        CHECK(!size && !bobcat_params_valid(n, k) && !bobcat_wire_fingerprint(n, k));
        CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_ERR_INVALID_ARG);
        return;
    }
    CHECK(size && size <= sizeof plan && !(size % BOBCAT_WORKSPACE_ALIGN));
    CHECK(bobcat_fec_plan_init(n, k, plan, size) == BOBCAT_OK);
    bobcat_plan_info_t m{};
    CHECK(bobcat_plan_info(plan, &m) == BOBCAT_OK);
    CHECK(m.n_bits == n && m.k_bits == k && m.plan_bytes == size);
    CHECK(unsigned(m.wire_id) == unsigned(expected) && m.engine_id == engines[unsigned(expected)]);
    CHECK(m.wire_fingerprint_u64 && m.wire_fingerprint_u64 == bobcat_wire_fingerprint(n, k));
    CHECK(m.scratch_bytes == bobcat_scratch_bytes(n, k, BOBCAT_EFFORT_DEEP, 0));
    CHECK(m.scratch_bytes_low_ram == bobcat_scratch_bytes(n, k, BOBCAT_EFFORT_DEEP, BOBCAT_FLAG_LOW_RAM_32K));
    CHECK(m.scratch_bytes_greedy == sizeof scratch);
    if (!fingerprint)
        return;
    CHECK(m.wire_fingerprint_u64 == fingerprint);
    for (unsigned i = 0; i < (k + 7) / 8; ++i)
        message[i] = uint8_t(17u + k + i * 71u);
    if (k % 8)
        message[k / 8] &= uint8_t((1u << (k % 8)) - 1u);
    CHECK(bobcat_encode(n, k, message, wire) == BOBCAT_OK);
    CHECK(bobcat_encode_with_plan(plan, message, cached) == BOBCAT_OK);
    CHECK(!std::memcmp(wire, cached, (n + 7) / 8));
    for (unsigned i = 0; i < n; ++i)
        samples[i] = (wire[i / 8] >> (i % 8)) & 1 ? -1 : 32767;
    auto o = bobcat_decode_opts_default();
    o.flags = BOBCAT_FLAG_GREEDY_ONLY;
    o.verify_cb = verify;
    bobcat_diag_t diag{};
    CHECK(bobcat_decode_soft_q8_with_plan(plan, samples, &o, scratch, sizeof scratch, decoded, &diag) == BOBCAT_OK);
    CHECK(diag.verify_calls == 1 && verify(decoded, k, nullptr));
    CHECK(bobcat_decode_hard(n, k, wire, &o, scratch, sizeof scratch, decoded, &diag) == BOBCAT_OK);
    CHECK(diag.verify_calls == 1 && verify(decoded, k, nullptr));
    plan[0] ^= 1;
    CHECK(bobcat_plan_info(plan, &m) == BOBCAT_ERR_INVALID_ARG);
}

static void check_plans() {
    Engine expected[65536];
    uint32_t covered = 0, live = 0;
    size_t count = 0, omitted = 0, roundtrips = 0;
    for (const auto &[n, k, construction, fingerprint] : fixtures) {
        reference(expected, n);
        CHECK(mode(expected[k - 1], n, k) == construction);
        covered |= 1u << unsigned(construction);
        if (n <= BOBCAT_MAX_BLOCK) {
            live |= 1u << unsigned(construction);
            ++roundtrips;
        }
        public_plan(n, k, expected[k - 1], fingerprint);
        ++(n > BOBCAT_MAX_BLOCK ? omitted : count);
    }
    if (covered != (2u << unsigned(Mode::Peg65535)) - 2u)
        std::abort();
    // Look for every transition in the oracle rows, independent of any
    // formula for a specific width or rounding rule in the implementation.
    for (unsigned n : {3u, 4u, 16u, 17u, 18u, 19u, 31u, 32u, 33u, 47u, 48u, 49u,
                       95u, 96u, 97u, 255u, 256u, 257u, 511u, 512u, 513u, 639u, 640u,
                       641u, 642u, 767u, 768u, 769u, 1023u, 1024u, 1025u, 2047u, 2048u,
                       2049u, 2050u, 3071u, 3072u, 3073u, 4096u, 6144u, 8191u, 8192u,
                       8193u, 9216u, 9217u, 16384u, 32767u, 32768u, 32769u, 65535u, 65536u}) {
        reference(expected, n);
        for (unsigned k = 1; k <= n; ++k) {
            if (k > 1 && k < n && expected[k - 2] == expected[k - 1] && expected[k] == expected[k - 1])
                continue;
            public_plan(n, k, expected[k - 1]);
            ++(n > BOBCAT_MAX_BLOCK ? omitted : count);
        }
    }
    const int modes = __builtin_popcount(live);
    if (modes != (BOBCAT_MAX_BLOCK == 256 ? 10 : BOBCAT_MAX_BLOCK == 2048 ? 15 : 22))
        std::abort();
    std::printf("plan checks=%zu unsupported=%zu fixtures=%zu live constructions=%d mismatches=0\n",
                count, omitted, roundtrips, modes);
}
#undef CHECK
} // namespace

int main() {
    const auto start = std::chrono::steady_clock::now();
    Counts odd{};
    std::thread other([&] { odd = scan(1); });
    const Counts even = scan(2);
    other.join();
    const uint64_t pairs = even.pairs + odd.pairs, errors = even.errors + odd.errors;
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    std::printf("wire_v2 pairs=%llu mismatches=%llu elapsed=%.6f s\n",
                static_cast<unsigned long long>(pairs), static_cast<unsigned long long>(errors), elapsed.count());
    check_plans();
    return errors != 0 || pairs != 2147516416ULL;
}
