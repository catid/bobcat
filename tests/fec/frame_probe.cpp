// Bobcat 2.0 public ABI conformance and clean decode measurements.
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
constexpr Shape shapes[] = {
    {1, 1},         {31, 16},       {32, 19},       {65, 32},       {96, 48},       {97, 48},       {128, 64},
    {256, 192},     {512, 172},     {512, 256},     {513, 256},     {640, 320},     {641, 320},     {1000, 503},
    {1024, 512},    {1025, 513},    {2048, 3},      {2048, 1024},   {2049, 1024},   {2052, 1026},   {3072, 1536},
    {4096, 2048},   {4096, 3072},   {8192, 4096},   {16384, 8192},  {32768, 16384}, {3072, 2304},   {3072, 768},
    {4096, 512},    {8192, 1024},   {4096, 3840},   {8192, 7680},   {8192, 6144},   {12345, 6172},  {65536, 32767},
    {65536, 2},     {65536, 32768}, {65536, 65535}, {65536, 1},     {65536, 65536}, {64, 51},       {96, 81},
    {96, 11},       {16384, 4096},  {16384, 12288}, {2049, 1921},   {2049, 1985},   {2049, 2017},   {2057, 1928},
    {2193, 2056},   {4095, 3968},   {4096, 3968},   {4096, 4032},   {4096, 4048},   {4096, 4064},   {4096, 4080},
    {4096, 4095},   {8192, 7936},   {8192, 8064},   {16384, 15360}, {16384, 15872}, {16384, 16128}, {32768, 30720},
    {32768, 31744}, {32768, 32256}, {65536, 61440}, {65536, 63488}, {65536, 64512}, {65536, 65520}, {16385, 15362},
    {16395, 15370}, {6112, 6017},   {8321, 8193},   {7168, 6944},   {65536, 65408}, {8193, 8066},   {5121, 5041},
    {1024, 768},    {2048, 512},    {1021, 291},    {1024, 960},    {2047, 681},    {1921, 960}};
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
// Feed the same byte stream from test_fec_native --emit to every
// target. The module does no floating-point channel simulation.
extern "C" uint8_t *replay_message() {
    return message;
}
extern "C" int8_t *replay_input() {
    return llr;
}
extern "C" unsigned replay(unsigned n, unsigned isa, unsigned index) {
    if (index >= 23 || n != (index < 12 ? 8192u : index == 12 ? 32768u : 65536u))
        __builtin_trap();
    unsigned k = n / 2;
    logbuf.n = n;
    logbuf.k = k;
    logbuf.mode = 4;
    logbuf.calls = 0;
    if (bobcat_encode(n, k, message, logbuf.data) != BOBCAT_OK)
        __builtin_trap();
    opts = bobcat_decode_opts_default();
    opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
    opts.isa = static_cast<bobcat_isa_t>(isa);
    opts.verify_cb = [](const uint8_t *m, uint32_t bits, void *ctx) {
        reject(m, bits, ctx);
        return exact(m, bits, ctx);
    };
    bobcat_diag_t d{};
    memset(out, 0x55, sizeof out);
    if (bobcat_decode_soft(n, k, llr, &opts, workspace, 32768, out, &d) != BOBCAT_OK ||
        d.isa_used != opts.isa || !logbuf.calls || d.verify_calls != logbuf.calls ||
        memcmp(out, message, k / 8))
        __builtin_trap();
    constexpr unsigned stages[] = {3, 1, 2, 0, 1, 2, 3};
    if (!(d.flags_out & BOBCAT_DIAG_FLAG_VERIFIED) || (index >= 16 && d.effort_used != stages[index - 16]))
        __builtin_trap();
    logbuf.flags = d.flags_out;
    // Two noise levels can have the same message and identical offers.
    // Include the exact observation so a swapped record cannot pass.
    const auto bytes = n / 8 + logbuf.calls * (k / 8);
    static_assert(sizeof logbuf.data >= 8192 + 64 * 4096 + 65536);
    memcpy(logbuf.data + bytes, llr, n);
    return 20 + bytes + n;
}
static void prepare_shape(Shape shape, unsigned isa, unsigned mode) {
    const auto [n, k] = shape;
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
    opts.effort = static_cast<bobcat_effort_t>(mode < 8 ? mode % 4 : 3);
    opts.flags = mode == 8 ? BOBCAT_FLAG_GREEDY_ONLY : mode >= 4 ? BOBCAT_FLAG_LOW_RAM_32K : 0;
    opts.verify_cb = exact;
    need = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
    if (!need || need > (mode == 8 ? 8192u : mode >= 4 ? 32768u : 524288u))
        __builtin_trap();
}
extern "C" void prepare(unsigned index, unsigned isa, unsigned mode) {
    prepare_shape(shapes[index], isa, mode);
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
static unsigned capture(Shape shape, unsigned isa, unsigned mode, bool exhaustive = false) {
    prepare_shape(shape, isa, mode);
    memset(out, 0x55, sizeof out);
    measure(1);
    const unsigned n = logbuf.n, k = logbuf.k;
    bobcat_diag_t d{};
    memset(out, 0x55, sizeof out);
    if (bobcat_decode_hard(n, k, wire, &opts, workspace, need, out, &d) != BOBCAT_OK || d.verify_calls != 1 ||
        d.isa_used != opts.isa || memcmp(out, message, (k + 7) / 8))
        __builtin_trap();
    if (exhaustive && ((n == 64 && k == 51) || (n == 96 && k == 81))) {
        // Exercise the distance-six certificate on two weak discrepancies.
        llr[0] = llr[0] < 0 ? 4 : -4;
        llr[n - 1] = llr[n - 1] < 0 ? 4 : -4;
        opts.max_verify_calls = 1;
        memset(out, 0x55, sizeof out);
        measure(1);
        opts.max_verify_calls = 64;
    }
    uint32_t seed = 0x41be87a1u + n * 137u + k;
    for (unsigned j = 0; j < n; j++) {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        llr[j] = j % 103 == 0 ? -128 : int(seed % 47) - 23;
        if (n == 8193 && k == 8066)
            llr[j] = int8_t((seed & 1 ? 1 : -1) * (60 + int((seed >> 8) % 41)));
        // Conflicting, confident samples stress the streaming restarts.
        if (n >= 16384 && n <= 16395 && k >= 15360)
            llr[j] = seed >> 31 ? -63 : 63;
    }
    // Exercise higher-confidence retries and off-byte dimensions as well
    // as low-information inputs. Keep the stream identical on every ISA.
    if ((n == 4096 && k == 3968) || (n == 8192 && k == 7936) || (n == 2057 && k == 1928)) {
        for (unsigned j = 0; j < n; ++j) {
            int q = 92;
            for (int a = 0; a < 12; ++a) {
                seed = seed * 1664525u + 1013904223u;
                q += int((uint64_t(seed) * 41) >> 32) - 20;
            }
            if (wire[j / 8] >> (j % 8) & 1)
                q = -q;
            llr[j] = int8_t(std::clamp(q, -128, 127));
        }
    }
    const uint8_t pin[] = {1, 0};
    if (exhaustive && n == 96 && k == 11) {
        // The pinned fallback must respect the known bit even on ties.
        memset(llr, 0, n);
        opts.known_mask = pin;
        opts.known_bits = pin;
    }
    memset(out, 0x55, sizeof out);
    opts.verify_cb = reject;
    auto st = bobcat_decode_soft(n, k, llr, &opts, workspace, need, out, &d);
    if ((st != BOBCAT_ERR_BUDGET_EXHAUSTED && st != BOBCAT_ERR_REJECTED_UNVERIFIED &&
         st != BOBCAT_ERR_UNCORRECTABLE) ||
        d.isa_used != opts.isa || d.verify_calls != logbuf.calls || d.verify_calls > 64 ||
        (st == BOBCAT_ERR_BUDGET_EXHAUSTED) != bool(d.flags_out & BOBCAT_DIAG_FLAG_BUDGET_HIT))
        __builtin_trap();
    if (opts.known_mask) {
        if (!logbuf.calls)
            __builtin_trap();
        for (unsigned i = 0; i < logbuf.calls; ++i)
            if (!(logbuf.data[n / 8 + 2 * i] & 1))
                __builtin_trap();
        opts.known_mask = opts.known_bits = nullptr;
    }
    for (auto x : out)
        if (x != 0x55)
            __builtin_trap();
    logbuf.flags = d.flags_out;
    return 20 + (n + 7) / 8 + logbuf.calls * ((k + 7) / 8);
}
extern "C" unsigned transcript(unsigned index, unsigned isa, unsigned mode) {
    return capture(shapes[index], isa, mode);
}
extern "C" unsigned short_transcript(int n, int k, unsigned isa) {
    if (n < 1 || n > 96 || k < 1 || k > n)
        __builtin_trap();
    return capture({n, k}, isa, 3, true);
}
#ifndef __wasm__
int main(int argc, char **argv) {
    if (argc < 2)
        return 2;
    unsigned isa = std::atoi(argv[1]);
    if (argc == 3 && !strcmp(argv[2], "short")) {
        for (int n = 1; n <= 96; ++n)
            for (int k = 1; k <= n; ++k) {
                unsigned bytes = short_transcript(n, k, isa);
                if (fwrite(probe_log(), 1, bytes, stdout) != bytes)
                    return 1;
            }
        return 0;
    }
    if (argc == 3 && !strcmp(argv[2], "replay")) {
        uint32_t n;
        for (int i = 0; i < 23; ++i) {
            if (fread(&n, sizeof n, 1, stdin) != 1 || !n || n > 65536 ||
                fread(message, 1, n / 16, stdin) != n / 16 || fread(llr, 1, n, stdin) != n)
                return 1;
            unsigned bytes = replay(n, isa, i);
            if (fwrite(probe_log(), 1, bytes, stdout) != bytes)
                return 1;
        }
        return fgetc(stdin) != EOF || ferror(stdin);
    }
    if (argc == 2 || !strcmp(argv[2], "check")) {
        static uint8_t previous[8192 * 64];
        for (unsigned i = 0; i < shape_count(); i++)
            for (int mode = 0; mode < 9; mode++) {
                fprintf(stderr, "%d/%d mode %d\n", shapes[i].n, shapes[i].k, mode);
                auto len = transcript(i, isa, mode);
                static unsigned prior_bytes;
                unsigned nb = (logbuf.n + 7) / 8, current = logbuf.calls * ((logbuf.k + 7) / 8);
                if (mode < 8 && mode % 4 &&
                    (current < prior_bytes || memcmp(previous, logbuf.data + nb, prior_bytes)))
                    return 3;
                if (mode < 8 && mode % 4 < 3) {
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
        if (end.ru_nivcsw != start.ru_nivcsw || end.ru_nvcsw != start.ru_nvcsw)
            return 75;
#endif
        std::sort(samples, samples + 21);
        printf("%u,%u,%lld,%lld\n", logbuf.n, logbuf.k, samples[10], samples[20]);
    }
}
#endif
