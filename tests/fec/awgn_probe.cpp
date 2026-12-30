// Bobcat 1.0 deterministic BPSK channel sample. This is a host test only.
// SPDX-License-Identifier: BSD-3-Clause
#ifdef NDEBUG
#error "Channel measurement requires assertions"
#endif
#include <bobcat/bobcat.h>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

namespace {
alignas(64) unsigned char arena[524288], message[8192], encoded[8192], decoded[8192];
int8_t channel[65536];
bool exact(const uint8_t *word, uint32_t bits, void *) {
    return std::memcmp(word, message, (bits + 7) / 8) == 0;
}
}
int main(int argc, char **argv) {
    const bool emit = argc == 7 && std::strcmp(argv[6], "emit") == 0;
    if (argc != 6 && !emit) return 2;
    const int n = std::atoi(argv[1]), k = std::atoi(argv[2]), low = std::atoi(argv[3]);
    const int cdb = std::atoi(argv[4]), trials = std::atoi(argv[5]);
    assert(bobcat_params_valid(n, k) && trials > 0);
    auto opts = bobcat_decode_opts_default();
    opts.isa = BOBCAT_ISA_AVX512;
    opts.verify_cb = exact;
    if (low) opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
    const size_t bytes = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
    const double variance = 0.5 * std::pow(10.0, -cdb / 1000.0);
    std::mt19937_64 rng(0x864cd029ULL + 65537ULL * n + k);
    std::normal_distribution<double> gaussian(0.0, std::sqrt(variance));
    unsigned misses = 0, calls = 0;
    for (int trial = 0; trial < trials; ++trial) {
        for (int i = 0; i < (k + 7) / 8; ++i) message[i] = uint8_t(rng());
        if (k % 8) message[k / 8] &= (1 << (k % 8)) - 1;
        assert(bobcat_encode(n, k, message, encoded) == BOBCAT_OK);
        for (int j = 0; j < n; ++j) {
            double bpsk = ((encoded[j / 8] >> (j % 8)) & 1) ? -1 : 1;
            long q = std::lround(16 * (bpsk + gaussian(rng)) / variance);
            channel[j] = int8_t(std::clamp(q, -127L, 127L));
        }
        if (emit) {
            const size_t bytes = (k + 7) / 8;
            if (std::fwrite(message, 1, bytes, stdout) != bytes ||
                std::fwrite(channel, 1, n, stdout) != size_t(n)) return 1;
            continue;
        }
        bobcat_diag_t diag{};
        const auto status = bobcat_decode_soft(n, k, channel, &opts, arena, bytes, decoded, &diag);
        assert(diag.isa_used == opts.isa && diag.verify_calls <= 64);
        calls += diag.verify_calls;
        if (status == BOBCAT_OK) assert(exact(decoded, k, nullptr));
        else {
            assert(status == BOBCAT_ERR_BUDGET_EXHAUSTED || status == BOBCAT_ERR_REJECTED_UNVERIFIED);
            ++misses;
        }
    }
    if (emit) return std::fflush(stdout) != 0;
    std::printf("%d,%d,%d,%.2f,%d,%u,%.6f,%u\n", n, k, low, cdb / 100., trials, misses,
                double(misses) / trials, calls);
}
