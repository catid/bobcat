// Bobcat 2.0 deterministic BPSK sensitivity benchmark. Host code only.
// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numbers>
#include <vector>

namespace {
struct Rate {
    const char *name;
    int num, den;
    double reference;
    int cap, effort, focus;
    double fixed_db;
};
constexpr Rate rates[] = {
    {"1/8", 1, 8, -9.874, 1, 3, 128, -6.74},    {"1/4", 1, 4, -6.787, 0, 0, 0, 0},
    {"1/2", 1, 2, -2.823, 0, 0, 0, 0},          {"3/4", 3, 4, 0.377, 64, 3, 128, 1.15},
    {"5/6", 5, 6, 1.613, 64, 0, 576, 2.40},     {"7/8", 7, 8, 2.369, 64, 0, 512, 3.12},
    {"15/16", 15, 16, 3.694, 0, 0, 0, 0},       {"31/32", 31, 32, 4.922, 1, 3, 128, 6.45},
};
constexpr const char *names[] = {"UF", "FAST", "BAL", "DEEP", "32K"};
constexpr int fine = 6000, fixed = 100000;
constexpr uint64_t coarse_seed = 94000000, fine_seed = 95000000, fixed_seed = 99000000;

uint64_t draw(uint64_t &s) {
    uint64_t z = (s += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

bool exact(const uint8_t *candidate, uint32_t bits, void *message) {
    return std::memcmp(candidate, message, (bits + 7) / 8) == 0;
}

struct Panel {
    int n, k, bytes;
    std::vector<uint8_t> storage;
    void *plan;
    std::array<uint8_t, 80> msg{}, wire{}, out{};
    int8_t q[640];
    alignas(64) static inline uint8_t scratch[BOBCAT_SCRATCH_MAX_DEFAULT_BYTES];

    [[noreturn]] void fail(const char *reason) const {
        std::fprintf(stderr, "%d/%d %s\n", n, k, reason);
        std::exit(1);
    }

    Panel(int length, int bits)
        : n(length), k(bits), bytes((k + 7) / 8), storage(bobcat_plan_bytes(n, k) + 63) {
        plan = reinterpret_cast<void *>((uintptr_t(storage.data()) + 63u) & ~uintptr_t(63u));
        if (storage.size() == 63 || bobcat_fec_plan_init(n, k, plan, storage.size() - 63) != BOBCAT_OK)
            fail("plan unavailable");
    }

    void channel(uint64_t seed, double sigma) {
        for (int j = 0; j < bytes; ++j)
            msg[j] = uint8_t(draw(seed));
        if (k % 8)
            msg[bytes - 1] &= uint8_t((1u << (k % 8)) - 1u);
        if (bobcat_encode_with_plan(plan, msg.data(), wire.data()) != BOBCAT_OK)
            fail("encode failed");
        const double scale = 16.0 / (sigma * sigma);
        for (int i = 0; i < n; i += 2) {
            const double u = double((draw(seed) >> 11) + 1) * 0x1p-53;
            const double angle = 2.0 * std::numbers::pi * (double(draw(seed) >> 11) * 0x1p-53);
            const double radius = std::sqrt(-2.0 * std::log(u));
            const double z[] = {radius * std::cos(angle), radius * std::sin(angle)};
            for (int j = i; j < std::min(n, i + 2); ++j) {
                const double y = ((wire[j / 8] >> (j % 8)) & 1 ? -1.0 : 1.0) + sigma * z[j - i];
                q[j] = int8_t(std::clamp(std::lround(y * scale), -127L, 127L));
            }
        }
    }

    int losses(int cap, int mode, double db, int count, uint64_t bank) {
        auto opts = bobcat_decode_opts_default();
        opts.effort = bobcat_effort_t(std::min(mode, 3));
        opts.max_verify_calls = cap;
        if (mode == 4)
            opts.flags |= BOBCAT_FLAG_LOW_RAM_32K;
        if (cap == 1)
            opts.flags |= BOBCAT_FLAG_ALLOW_UNVERIFIED;
        else {
            opts.verify_cb = exact;
            opts.verify_ctx = msg.data();
        }
        const size_t size = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
        if (!size || size > sizeof scratch)
            fail("invalid workspace");
        const double sigma = std::sqrt(0.5 / std::pow(10.0, db / 10.0));
        int missed = 0;
        for (int i = 0; i < count; ++i) {
            const uint64_t offset = bank == fixed_seed ? i * 122949829ULL + n * 463 + k * 107
                                                       : i * 1315423911ULL + n * 193 + k * 53;
            channel(bank + offset, sigma);
            bobcat_diag_t diag{};
            out.fill(0xa5);
            const auto rc = bobcat_decode_soft_with_plan(plan, q, &opts, scratch, size, out.data(), &diag);
            if (diag.verify_calls > unsigned(cap == 1 ? 0 : cap))
                fail("callback budget exceeded");
            if (rc == BOBCAT_OK) {
                if (!exact(out.data(), k, msg.data())) {
                    if (cap > 1)
                        fail("incorrect verified delivery");
                    ++missed;
                }
            } else {
                if (cap == 1 ? rc != BOBCAT_ERR_UNCORRECTABLE
                             : rc != BOBCAT_ERR_BUDGET_EXHAUSTED && rc != BOBCAT_ERR_REJECTED_UNVERIFIED)
                    fail("unexpected status");
                for (auto b : out)
                    if (b != 0xa5)
                        fail("partial output on rejection");
                ++missed;
            }
        }
        return missed;
    }

    void measure(const char *label, const Rate &rate, int cap, int mode) {
        double lo = std::max(-12.5, rate.reference - 1.0);
        double hi = std::min(12.5, rate.reference + 9.5);
        for (int j = 0; j < 9; ++j) {
            const double mid = 0.5 * (lo + hi);
            (losses(cap, mode, mid, 600, coarse_seed) > 6 ? lo : hi) = mid;
        }
        lo -= 0.14;
        hi += 0.14;
        int a = losses(cap, mode, lo, fine, fine_seed);
        int b = losses(cap, mode, hi, fine, fine_seed);
        for (int j = 0; j < 6 && a <= fine / 100; ++j) {
            lo -= 0.30;
            a = losses(cap, mode, lo, fine, fine_seed);
        }
        for (int j = 0; j < 6 && b >= fine / 100; ++j) {
            hi += 0.30;
            b = losses(cap, mode, hi, fine, fine_seed);
        }
        if (a <= fine / 100 || b >= fine / 100)
            fail("one percent outside bracket");
        const double left = std::log(double(a) / fine), right = std::log(std::max(0.5, double(b)) / fine);
        const double db = lo + (std::log(0.01) - left) / (right - left) * (hi - lo);
        std::printf("%s,%s,%d,%d,%d,%s,%016llx,%.8f,%d,%.8f,%d,%d,%.8f,", label, rate.name, n, k, cap,
                    names[mode], static_cast<unsigned long long>(bobcat_wire_fingerprint(n, k)), lo, a, hi, b,
                    fine, db);
        if (n == rate.focus && cap == rate.cap && mode == rate.effort)
            std::printf("%.2f,%d,%d\n", rate.fixed_db, fixed, losses(cap, mode, rate.fixed_db, fixed, fixed_seed));
        else
            std::puts(",,");
        std::fflush(stdout);
    }
};
} // namespace

int main(int argc, char **argv) {
    const bool all = argc == 3 && !std::strcmp(argv[2], "--all");
    if ((!all && argc != 2) || (std::strcmp(argv[1], "before") && std::strcmp(argv[1], "after"))) {
        std::fprintf(stderr, "usage: tbcc_offrate before|after [--all]\n");
        return 2;
    }
    std::puts("build,rate,n,k,cap,effort,wire,lo_db,lo_misses,hi_db,hi_misses,endpoint_frames,db,"
              "fixed_db,fixed_frames,fixed_misses");
    for (const auto &r : rates) {
        if (!all && !r.focus)
            continue;
        for (int n : {96, 128, 192, 256, 384, 512, 576, 640}) {
            Panel p(n, (n * r.num + r.den / 2) / r.den);
            if (all) {
                for (int cap : {1, 64})
                    for (int e = 0; e <= 4; ++e)
                        p.measure(argv[1], r, cap, e);
            } else
                p.measure(argv[1], r, r.cap, r.effort);
        }
    }
}
