// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
// Standalone AWGN measurement driver. Link against libbobcat_static.a.
#include <bobcat/bobcat.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using Byte = uint8_t;
struct Random {
    uint64_t state;
    uint64_t next() {
        uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31);
    }
    double uniform() { return ((next() >> 11) + 0.5) * 0x1p-53; }
};

constexpr int limit = 100000;
alignas(64) Byte scratch[BOBCAT_SCRATCH_MAX_DEFAULT_BYTES + 64];
Byte source[8192], message[8192], code[8192], output[8192], opened[8192];
Byte tag_key[16], pad_key[16];
int8_t samples[65536];
uint64_t latency[limit];
Byte loss[limit], verified[limit];
uint32_t n, frame;
int method, calls;

void require(bool ok) {
    if (!ok) {
        std::fprintf(stderr, "Measurement invariant failed on frame %u\n", frame);
        std::exit(2);
    }
}
bool verify(const Byte *candidate, uint32_t k, void *) {
    ++calls;
    if (k % 8)
        require(!(candidate[k / 8] >> (k % 8)));
    if (method == 2)
        return bobcat_sip40_open(n, k, frame, tag_key, pad_key, candidate, opened) == BOBCAT_OK;
    return !std::memcmp(candidate, message, bobcat_packed_bytes(k));
}

void channel(int k, double ratio) {
    Random random{uint64_t(frame) * 0xd1342543de82ef95ULL + n * 193ULL + k * 53ULL};
    int bits = method == 2 ? k - 40 : k;
    for (int j = 0; j < (bits + 7) / 8; ++j)
        source[j] = Byte(random.next() >> 56);
    if (bits % 8)
        source[bits / 8] &= (1 << (bits % 8)) - 1;
    if (method == 2)
        require(bobcat_sip40_seal(n, k, frame, tag_key, pad_key, source, message) == BOBCAT_OK);
    else
        std::memcpy(message, source, bobcat_packed_bytes(k));
    require(bobcat_encode(n, k, message, code) == BOBCAT_OK);
    auto sample = [&](uint32_t i, double noise) {
        double signal = (code[i / 8] >> (i % 8)) & 1 ? -ratio : ratio;
        samples[i] = int8_t(std::clamp(std::lround(16 * ratio * (signal + noise)), -127L, 127L));
    };
    for (uint32_t i = 0; i < n; i += 2) {
        double a = std::sqrt(-2.0 * std::log(random.uniform()));
        double b = 6.28318530717958647693 * random.uniform();
        sample(i, a * std::cos(b));
        if (i + 1 < n)
            sample(i + 1, a * std::sin(b));
    }
}
} // namespace

int main(int argc, char **argv) {
    if (argc < 7 || argc > 11) {
        std::fprintf(stderr,
                     "n k centidB start frames cap [effort [isa [low [mode]]]]\n"
                     "mode 0 uses the exact callback for cap > 1, 1 always uses it, 2 checks Sip40\n");
        return 1;
    }
    auto arg = [&](int j, int value) { return argc > j ? std::atoi(argv[j]) : value; };
    n = arg(1, 0);
    int k = arg(2, 0), db = arg(3, 0), start = arg(4, 0), frames = arg(5, 0), cap = arg(6, 0);
    int effort = arg(7, 3), isa = arg(8, 0), low = arg(9, 0);
    method = arg(10, 0);
    require(start >= 90000000 && start <= 2000000000 && frames >= 1 && frames <= limit);
    require(bobcat_params_valid(n, k) && n > 2048 && k > 40 && uint32_t(k) < n && db >= 0 && db <= 2000);
    require(effort >= 0 && effort <= 3 && cap >= 1 && cap <= 64 && method >= 0 && method <= 2);
    auto opts = bobcat_decode_opts_default();
    opts.effort = bobcat_effort_t(effort);
    opts.isa = bobcat_isa_t(isa);
    opts.max_verify_calls = cap;
    if (low)
        opts.flags |= BOBCAT_FLAG_LOW_RAM_32K;
    if (cap == 1 && !method)
        opts.flags |= BOBCAT_FLAG_ALLOW_UNVERIFIED;
    else
        opts.verify_cb = verify;
    for (int i = 0; i < 16; ++i) {
        tag_key[i] = Byte(i * 13 + 1);
        pad_key[i] = Byte(i * 27 + 7);
    }
    auto size = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
    require(size && size + 64 <= sizeof scratch);
    std::memset(scratch + size, 0xd3, 64);
    int bad = 0, wrong = 0, denied = 0, checks = 0;
    double ratio = std::sqrt(2.0 * std::pow(10.0, db / 1000.0));
    uint64_t elapsed = 0, digest = 14695981039346656037ULL;
    bobcat_diag_t diag{};
    auto bytes = bobcat_packed_bytes(k);
    bool trace = std::getenv("BOBCAT_HR_TRACE") != nullptr;
    for (int j = 0; j < frames; ++j) {
        int before = bad;
        frame = start + j;
        channel(k, ratio);
        calls = 0;
        std::memset(output, 0xa9, bytes);
        auto begin = std::chrono::steady_clock::now();
        auto rc = bobcat_decode_soft(n, k, samples, &opts, scratch, size, output, &diag);
        auto end = std::chrono::steady_clock::now();
        elapsed += latency[j] = std::chrono::duration_cast<std::chrono::nanoseconds>(end - begin).count();
        require(calls <= cap && uint32_t(calls) == diag.verify_calls);
        checks += calls;
        for (size_t i = size; i < size + 64; ++i)
            require(scratch[i] == 0xd3);
        if (rc == BOBCAT_OK) {
            if (opts.verify_cb)
                require(calls && (diag.flags_out & BOBCAT_DIAG_FLAG_VERIFIED));
            else
                require(!calls && (diag.flags_out & BOBCAT_DIAG_FLAG_UNVERIFIED_BEST));
            bool mismatch = std::memcmp(output, message, bytes) != 0;
            if (method == 2)
                mismatch |= std::memcmp(opened, source, bobcat_packed_bytes(k - 40)) != 0;
            bad += mismatch;
            wrong += mismatch && opts.verify_cb;
        } else {
            require(rc == BOBCAT_ERR_BUDGET_EXHAUSTED || rc == BOBCAT_ERR_UNCORRECTABLE ||
                    rc == BOBCAT_ERR_REJECTED_UNVERIFIED);
            for (size_t i = 0; i < bytes; ++i)
                require(output[i] == 0xa9);
            ++bad;
            ++denied;
        }
        for (size_t i = 0; i < bytes; ++i)
            digest = (digest ^ output[i]) * 1099511628211ULL;
        digest = (digest ^ uint32_t(rc) ^ uint32_t(calls << 8)) * 1099511628211ULL;
        if (trace) {
            loss[j] = Byte(bad - before);
            verified[j] = Byte(calls);
        }
    }
    // Write the optional frame trace after all timed public calls.
    if (trace)
        for (int j = 0; j < frames; ++j)
            std::fprintf(stderr, "%d,%llu,%d,%d\n", start + j, static_cast<unsigned long long>(latency[j]),
                         int(loss[j]), int(verified[j]));
    std::sort(latency, latency + frames);
    std::printf("%u,%d,%.2f,%d,%d,%d,%d,%s,%d,%s,%d,%d,%d,%d,%zu,%.3f,%.3f,%.3f,%016llx\n", n, k, db / 100.,
                start, frames, cap, effort, bobcat_isa_name(diag.isa_used), low,
                method == 2      ? "sip40"
                : opts.verify_cb ? "exact"
                                 : "unverified",
                bad, denied, wrong, checks, size, elapsed / (frames * 1000.), latency[frames / 2] / 1000.,
                latency[frames * 99 / 100] / 1000., static_cast<unsigned long long>(digest));
    return wrong ? 3 : 0;
}
