// Bobcat 2.0 noisy frame replay. The host loads a message and signed observations.
// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat.h>
#ifdef __wasm__
#include "../../src/fec/detail/fec_freestanding.hpp"
#else
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sys/resource.h>
#endif

namespace {
alignas(64) uint8_t arena[524288], frame[8192 + 65536], output[8192];
bobcat_decode_opts_t options;
bobcat_diag_t diag;
unsigned n, k, bytes;
size_t required;

bool exact(const uint8_t *m, uint32_t bits, void *) {
    return bits == k && !memcmp(m, frame, bytes);
}
} // namespace

extern "C" uint8_t *configure(unsigned length, unsigned dimension, unsigned low, unsigned isa) {
    n = length;
    k = dimension;
    if (!bobcat_params_valid(n, k) || low > 1)
        __builtin_trap();
    bytes = (k + 7) / 8;
    options = bobcat_decode_opts_default();
    options.isa = static_cast<bobcat_isa_t>(isa);
    options.flags = low ? BOBCAT_FLAG_LOW_RAM_32K : 0;
    options.verify_cb = exact;
    required = bobcat_scratch_bytes(n, k, options.effort, options.flags);
    if (!required || required > (low ? 32768u : sizeof arena))
        __builtin_trap();
    return frame;
}

extern "C" void reset_output() {
    memset(output, 0x55, bytes);
    diag = {};
}

extern "C" int decode_one() {
    auto *llr = reinterpret_cast<const int8_t *>(frame + bytes);
    return bobcat_decode_soft(n, k, llr, &options, arena, required, output, &diag);
}

extern "C" unsigned validate(int status) {
    if (diag.isa_used != options.isa || diag.verify_calls > 64)
        __builtin_trap();
    if (status == BOBCAT_OK) {
        if (!diag.verify_calls || !exact(output, k, nullptr))
            __builtin_trap();
    } else {
        if (status != BOBCAT_ERR_BUDGET_EXHAUSTED && status != BOBCAT_ERR_REJECTED_UNVERIFIED)
            __builtin_trap();
        for (unsigned j = 0; j < bytes; ++j)
            if (output[j] != 0x55)
                __builtin_trap();
    }
    return diag.verify_calls;
}

#ifndef __wasm__
static long long nanoseconds() {
    timespec t{};
    if (clock_gettime(CLOCK_MONOTONIC, &t))
        __builtin_trap();
    return 1000000000LL * t.tv_sec + t.tv_nsec;
}
static long switches() {
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage))
        __builtin_trap();
    return usage.ru_nivcsw + usage.ru_nvcsw;
}
int main(int argc, char **argv) {
    if (argc != 7)
        return 2;
    configure(std::atoi(argv[1]), std::atoi(argv[2]), std::atoi(argv[3]), std::atoi(argv[4]));
    const int count = std::atoi(argv[5]);
    auto *input = std::fopen(argv[6], "rb");
    if (count < 1 || !input)
        return 2;
    for (int i = 0; i < count; ++i) {
        if (std::fread(frame, 1, n + bytes, input) != n + bytes)
            return 2;
        if (i == 0) {
            const auto until = nanoseconds() + 25000000;
            for (int j = 0; j < 8 || nanoseconds() < until; ++j) {
                reset_output();
                validate(decode_one());
            }
        }
        for (int retries = 0;; ++retries) {
            if (retries >= 64)
                return 75;
            reset_output();
            const auto before = switches();
            const auto start = nanoseconds();
            const int status = decode_one();
            const auto elapsed = nanoseconds() - start;
            const bool interrupted = switches() != before;
            const unsigned calls = validate(status);
            if (!interrupted) {
                std::printf("%d,%d,%u,%lld,%d\n", i, status, calls, elapsed, retries);
                break;
            }
        }
    }
    return std::fgetc(input) != EOF || std::ferror(input);
}
#endif
