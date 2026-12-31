// SPDX-License-Identifier: BSD-3-Clause
// Reuse each message and normal variate across matched builds and signal levels.
#include <bobcat/bobcat.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

namespace {
alignas(64) uint8_t work[524288];
uint8_t msg[8192], payload[8192], word[8192], out[8192];
int8_t q[65536];
struct Frame {
    unsigned n, id;
    uint8_t mac[16], pad[16];
    static bool verify(const uint8_t *m, uint32_t k, void *ctx) {
        auto &f = *static_cast<Frame *>(ctx);
        return bobcat_sip40_open(f.n, k, f.id, f.mac, f.pad, m, nullptr) == BOBCAT_OK;
    }
};
void check(bool ok) {
    if (!ok)
        std::abort();
}
void run(int n, int k, double db, int cap, int frames, unsigned bank, bool timed) {
    std::mt19937_64 rng((uint64_t(n) << 32) ^ k ^ bank);
    std::normal_distribution<double> noise;
    double sigma = std::sqrt(2 * std::pow(10., db / 10));
    std::vector<double> latency;
    Frame f{};
    f.n = n;
    auto opts = bobcat_decode_opts_default();
    opts.effort = BOBCAT_EFFORT_DEEP;
    opts.isa = BOBCAT_ISA_AVX512;
    opts.verify_cb = Frame::verify;
    opts.verify_ctx = &f;
    opts.max_verify_calls = cap;
    size_t bytes = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
    check(bytes && bytes <= sizeof work);
    int lost = 0, wrong = 0, total = 0;
    for (int t = 0; t < frames + 4; t++) {
        f.id = rng();
        for (auto &x : f.mac)
            x = rng();
        for (auto &x : f.pad)
            x = rng();
        for (int i = 0; i < (k - 40 + 7) / 8; i++)
            payload[i] = uint8_t(rng());
        if (k % 8)
            payload[(k - 40) / 8] &= (1u << (k % 8)) - 1;
        check(bobcat_sip40_seal(n, k, f.id, f.mac, f.pad, payload, msg) == BOBCAT_OK);
        check(bobcat_encode(n, k, msg, word) == BOBCAT_OK);
        for (int i = 0; i < n; ++i) {
            auto symbol = (word[i / 8] >> (i % 8) & 1) ? -sigma : sigma;
            q[i] = int8_t(std::clamp(std::lround(16 * sigma * (symbol + noise(rng))), -127L, 127L));
        }
        bobcat_diag_t d{};
        using Clock = std::chrono::steady_clock;
        auto start = timed ? Clock::now() : Clock::time_point{};
        auto rc = bobcat_decode_soft(n, k, q, &opts, work, bytes, out, &d);
        auto stop = timed ? Clock::now() : Clock::time_point{};
        check(rc == BOBCAT_OK || rc == BOBCAT_ERR_BUDGET_EXHAUSTED ||
              rc == BOBCAT_ERR_REJECTED_UNVERIFIED || rc == BOBCAT_ERR_UNCORRECTABLE);
        check(d.verify_calls <= unsigned(cap));
        if (t < 4)
            continue;
        if (rc != BOBCAT_OK)
            ++lost;
        else if (std::memcmp(msg, out, (k + 7) / 8)) {
            ++wrong;
            ++lost;
        }
        if (timed)
            latency.push_back(std::chrono::duration<double, std::micro>(stop - start).count());
        total += d.verify_calls;
    }
    if (!timed) {
        std::printf("%d,%d,%d,%.4f,%u,%d,%d,%d,%d\n", n, k, cap, db, bank, frames, lost, wrong, total);
        std::fflush(stdout);
        return;
    }
    std::sort(latency.begin(), latency.end());
    std::printf("%d,%d,%d,%.4f,%u,%d,%d,%d,%d,%.3f,%.3f\n", n, k, cap, db, bank, frames, lost, wrong, total,
                latency[(frames - 1) / 2], latency[(99 * frames - 1) / 100]);
    std::fflush(stdout);
}
} // namespace
int main(int argc, char **argv) {
    const bool timed = argc == 1;
    check(timed || (argc == 2 && !std::strcmp(argv[1], "--loss-only")));
    std::puts(timed ? "n,k,cap,es_n0_db,bank,frames,lost,wrong,verify_calls,p50_us,p99_us"
                    : "n,k,cap,es_n0_db,bank,frames,lost,wrong,verify_calls");
    int n, k, cap, frames;
    double db;
    unsigned seed;
    while (std::scanf("%d %d %d %lf %d %u", &n, &k, &cap, &db, &frames, &seed) == 6) {
        check(k > 40 && k < n && n <= 65536 && frames > 0);
        run(n, k, db, cap, frames, seed, timed);
    }
}
