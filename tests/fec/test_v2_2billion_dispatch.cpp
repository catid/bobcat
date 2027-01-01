// SPDX-License-Identifier: BSD-3-Clause
#include "../../src/fec/detail/fec_wire_v2.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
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
        for (unsigned k = 1; k <= n; ++k)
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
    return errors != 0 || pairs != 2147516416ULL;
}
