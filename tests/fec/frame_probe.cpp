// Bobcat 1.0 public ABI conformance and clean decode measurements.
// SPDX-License-Identifier: BSD-3-Clause
#include "bobcat/bobcat.h"
#ifndef __wasm__
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#ifdef __linux__
#include <sys/resource.h>
#endif
#else
#include "../../src/fec/detail/fec_freestanding.hpp"
#endif

namespace {
struct Shape {
    int n, k;
};
constexpr Shape shapes[] = {{1, 1},         {31, 16},       {32, 19},       {65, 32},      {96, 48},
                            {97, 48},       {128, 64},      {256, 192},     {512, 172},    {512, 256},
                            {513, 256},     {640, 320},     {641, 320},     {1000, 503},   {1024, 512},
                            {1025, 513},    {2048, 3},      {2048, 1024},   {2049, 1024},  {2052, 1026},
                            {3072, 1536},   {4096, 2048},   {4096, 3072},   {8192, 4096},  {16384, 8192},
                            {32768, 16384}, {3072, 2304},   {3072, 768},    {4096, 512},   {8192, 1024},
                            {4096, 3840},   {8192, 7680},   {8192, 6144},   {12345, 6172}, {65536, 32767},
                            {65536, 2},     {65536, 32768}, {65536, 65535}, {65536, 1},    {65536, 65536}};
alignas(64) uint8_t workspace[524288];
uint8_t message[8192], wire[8192], out[8192];
int8_t llr[65536];
struct Log {
    uint32_t n, k, mode, flags, calls;
    uint8_t data[8192 * 65];
} logbuf;
bool exact(const uint8_t *m, uint32_t k, void *) {
    return !memcmp(message, m, (k + 7) / 8);
}
bool reject(const uint8_t *m, uint32_t k, void *) {
    unsigned bytes = (k + 7) / 8;
    if (k != logbuf.k || logbuf.calls >= 64 || (k % 8 && m[bytes - 1] >> (k % 8)))
        __builtin_trap();
    for (unsigned i = 0; i < logbuf.calls; i++)
        if (!memcmp(m, logbuf.data + (logbuf.n + 7) / 8 + i * bytes, bytes))
            __builtin_trap();
    memcpy(logbuf.data + (logbuf.n + 7) / 8 + logbuf.calls++ * bytes, m, bytes);
    return false;
}
bobcat_decode_opts_t opts;
size_t need;
} // namespace
extern "C" unsigned shape_count() {
    return sizeof(shapes) / sizeof(Shape);
}
extern "C" uint8_t *probe_log() {
    return reinterpret_cast<uint8_t *>(&logbuf);
}
extern "C" void prepare(unsigned index, unsigned isa, unsigned mode) {
    const auto [n, k] = shapes[index];
    uint32_t seed = 137u * n + k;
    auto next = [&]() {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return seed;
    };
    for (int j = 0; j < (k + 7) / 8; ++j)
        message[j] = next();
    message[0] |= 1;
    if (k % 8)
        message[k / 8] &= (1 << (k % 8)) - 1;
    if (bobcat_encode(n, k, message, wire) != BOBCAT_OK)
        __builtin_trap();
    logbuf.n = n;
    logbuf.k = k;
    logbuf.mode = mode;
    logbuf.calls = 0;
    memcpy(logbuf.data, wire, (n + 7) / 8);
    for (int j = 0; j < n; ++j)
        llr[j] = wire[j / 8] >> (j % 8) & 1 ? -64 : 64;
    opts = bobcat_decode_opts_default();
    opts.isa = static_cast<bobcat_isa_t>(isa);
    opts.effort = static_cast<bobcat_effort_t>(mode < 4 ? mode : 3);
    opts.flags = mode == 4 ? BOBCAT_FLAG_LOW_RAM_32K : mode == 5 ? BOBCAT_FLAG_GREEDY_ONLY : 0;
    opts.verify_cb = exact;
    need = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
    if (!need || need > (mode == 5 ? 8192u : mode == 4 ? 32768u : 524288u))
        __builtin_trap();
}
extern "C" void measure(int count) {
    const unsigned n = logbuf.n, k = logbuf.k;
    for (int i = 0; i < count; ++i) {
        bobcat_diag_t d{};
        if (bobcat_decode_soft(n, k, llr, &opts, workspace, need, out, &d) != BOBCAT_OK ||
            d.isa_used != opts.isa || d.verify_calls != 1 || memcmp(out, message, (k + 7) / 8))
            __builtin_trap();
    }
}
extern "C" unsigned transcript(unsigned index, unsigned isa, unsigned mode) {
    prepare(index, isa, mode);
    measure(1);
    const unsigned n = logbuf.n, k = logbuf.k;
    bobcat_diag_t d{};
    if (bobcat_decode_hard(n, k, wire, &opts, workspace, need, out, &d) != BOBCAT_OK || d.verify_calls != 1 ||
        memcmp(out, message, (k + 7) / 8))
        __builtin_trap();
    uint32_t seed = 0x41be87a1u + n * 137u + k;
    for (unsigned j = 0; j < n; j++) {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        llr[j] = j % 103 == 0 ? -128 : int(seed % 47) - 23;
    }
    memset(out, 0x55, sizeof out);
    opts.verify_cb = reject;
    auto st = bobcat_decode_soft(n, k, llr, &opts, workspace, need, out, &d);
    if (st == BOBCAT_OK || d.verify_calls != logbuf.calls || d.verify_calls > 64)
        __builtin_trap();
    for (auto x : out)
        if (x != 0x55)
            __builtin_trap();
    logbuf.flags = d.flags_out;
    return 20 + (n + 7) / 8 + logbuf.calls * ((k + 7) / 8);
}
#ifndef __wasm__
int main(int argc, char **argv) {
    if (argc < 2)
        return 2;
    unsigned isa = std::atoi(argv[1]);
    if (argc == 2 || !strcmp(argv[2], "check")) {
        static uint8_t previous[8192 * 64];
        for (unsigned i = 0; i < shape_count(); i++)
            for (int mode = 0; mode < 6; mode++) {
                fprintf(stderr, "%d/%d mode %d\n", shapes[i].n, shapes[i].k, mode);
                auto len = transcript(i, isa, mode);
                static unsigned prior_bytes;
                unsigned nb = (logbuf.n + 7) / 8, current = logbuf.calls * ((logbuf.k + 7) / 8);
                if (mode > 0 && mode < 4 &&
                    (current < prior_bytes || memcmp(previous, logbuf.data + nb, prior_bytes)))
                    return 3;
                if (mode < 3) {
                    memcpy(previous, logbuf.data + nb, current);
                    prior_bytes = current;
                }
                if (argc == 2 && fwrite(probe_log(), 1, len, stdout) != len)
                    return 1;
            }
        return 0;
    }
    for (unsigned i = 0; i < shape_count(); i++) {
        prepare(i, isa, 3);
        measure(4);
        const int count = std::max(1, std::min(256, 4096 / shapes[i].n));
        long long samples[21];
#ifdef __linux__
        rusage start{}, end{};
        getrusage(RUSAGE_SELF, &start);
#endif
        for (auto &t : samples) {
            timespec a, b;
            clock_gettime(CLOCK_MONOTONIC, &a);
            measure(count);
            clock_gettime(CLOCK_MONOTONIC, &b);
            t = ((b.tv_sec - a.tv_sec) * 1000000000LL + b.tv_nsec - a.tv_nsec) / count;
        }
#ifdef __linux__
        getrusage(RUSAGE_SELF, &end);
        if (end.ru_nivcsw != start.ru_nivcsw || end.ru_nvcsw != start.ru_nvcsw) return 75;
#endif
        std::sort(samples, samples + 21);
        printf("%u,%u,%lld,%lld\n", logbuf.n, logbuf.k, samples[10], samples[20]);
    }
}
#endif
