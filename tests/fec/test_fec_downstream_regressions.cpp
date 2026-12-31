// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat.h>

#include <algorithm>
#include <array>
#include <barrier>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr)) {                                                                                       \
            std::fprintf(stderr, "%d: %s\n", __LINE__, #expr);                                               \
            std::abort();                                                                                    \
        }                                                                                                    \
    } while (false)

namespace {
using Bytes = std::vector<uint8_t>;
using Samples = std::vector<int8_t>;
constexpr unsigned low = BOBCAT_FLAG_LOW_RAM_32K, greedy = BOBCAT_FLAG_GREEDY_ONLY;
constexpr auto deep = BOBCAT_EFFORT_DEEP;
constexpr auto early = BOBCAT_EFFORT_ULTRA_FAST;
constexpr uint8_t marker = 0xa7;

struct Arena {
    Bytes storage;
    size_t size;
    explicit Arena(size_t n) : storage(n + 128, marker), size(n) { CHECK(n > 0); }
    uint8_t *data() {
        auto offset = (0 - reinterpret_cast<uintptr_t>(storage.data())) % BOBCAT_WORKSPACE_ALIGN;
        return storage.data() + offset;
    }
    void check() {
        CHECK(std::all_of(data() + size, data() + size + 64, [](uint8_t b) { return b == marker; }));
    }
};

struct Result {
    bobcat_status_t rc{};
    bobcat_diag_t diag{};
    Bytes output;
    std::vector<Bytes> candidates;
    bool operator==(const Result &b) const {
        return rc == b.rc && !std::memcmp(&diag, &b.diag, sizeof(diag)) && output == b.output &&
               candidates == b.candidates;
    }
};
struct Verification {
    const Bytes &expected;
    Result &result;
    bool reject;
    static bool check(const uint8_t *p, uint32_t k, void *ctx) {
        auto &v = *static_cast<Verification *>(ctx);
        auto &seen = v.result.candidates;
        Bytes candidate(p, p + bobcat_packed_bytes(k));
        CHECK(std::find(seen.begin(), seen.end(), candidate) == seen.end());
        seen.push_back(candidate);
        return !v.reject && candidate == v.expected;
    }
};

struct Frame {
    unsigned n, k;
    Bytes msg, word;
    Frame(unsigned n, unsigned k, unsigned seed = 1)
        : n(n), k(k), msg(bobcat_packed_bytes(k)), word(bobcat_packed_bytes(n)) {
        for (unsigned i = 0; i < msg.size(); ++i)
            msg[i] = uint8_t(37 * i + 13 * seed);
        if (k % 8)
            msg.back() &= (1u << (k % 8)) - 1;
        encode();
    }
    void encode() { CHECK(bobcat_encode(n, k, msg.data(), word.data()) == BOBCAT_OK); }
    void compare_encoder(const void *plan) const {
        Bytes other(word.size());
        CHECK(bobcat_encode_with_plan(plan, msg.data(), other.data()) == BOBCAT_OK);
        CHECK(other == word);
    }
    int sign(unsigned i) const { return (word[i / 8] >> (i % 8)) & 1 ? -1 : 1; }
    Samples channel(double sigma = 0, unsigned seed = 17) const {
        auto uniform = [&]() {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            return (seed + 0.5) / 4294967296.;
        };
        Samples q(n);
        for (unsigned i = 0; i < n; ++i) {
            double x = sign(i);
            if (sigma) {
                double radius = std::sqrt(-2 * std::log(uniform()));
                x += sigma * radius * std::cos(6.283185307179586 * uniform());
            }
            q[i] = int8_t(std::clamp(std::lround(32 * x), -127L, 127L));
        }
        return q;
    }
    Result decode(const Samples &q, Arena &work, bobcat_decode_opts_t opts, const void *plan = nullptr,
                  bool reject = false) const {
        Result r;
        r.output.assign(msg.size(), marker);
        Verification ctx{msg, r, reject};
        opts.verify_cb = Verification::check;
        opts.verify_ctx = &ctx;
        r.rc = plan ? bobcat_decode_soft_with_plan(plan, q.data(), &opts, work.data(), work.size,
                                                   r.output.data(), &r.diag)
                    : bobcat_decode_soft(n, k, q.data(), &opts, work.data(), work.size, r.output.data(),
                                         &r.diag);
        work.check();
        CHECK(r.diag.verify_calls == r.candidates.size());
        if (r.rc == BOBCAT_OK) {
            CHECK(r.output == msg && !r.candidates.empty() && r.candidates.back() == msg);
            CHECK(r.diag.effort_used <= opts.effort);
        } else {
            CHECK(r.output == Bytes(msg.size(), marker));
        }
        return r;
    }
};

bobcat_decode_opts_t options(unsigned flags, bobcat_effort_t effort = deep) {
    auto o = bobcat_decode_opts_default();
    o.flags = flags;
    o.effort = effort;
    return o;
}

void airgap(unsigned k, const void *plan) {
    Frame f(224, k);
    f.compare_encoder(plan);
    for (double sigma : {0., .45, .65, .85}) {
        auto q = f.channel(sigma);
        for (int e = 0; e <= 4; ++e) {
            auto opts = options(low | (e == 4 ? greedy : 0), bobcat_effort_t(std::min(3, e)));
            Arena work(bobcat_scratch_bytes(f.n, k, opts.effort, opts.flags));
            auto a = f.decode(q, work, opts);
            if (sigma == .45 && e < 4) {
                // The mild pre-pass only needs the elimination rows and observations.
                CHECK(std::all_of(work.data() + 4096, work.data() + work.size,
                                  [](uint8_t x) { return x == marker; }));
            }
            CHECK(a == f.decode(q, work, opts, plan));
            if (e == 4 && sigma > 0) {
                CHECK(a.rc == BOBCAT_ERR_REJECTED_UNVERIFIED && a.diag.effort_used == early);
                CHECK(a.diag.verify_calls == 0);
            } else if (k == 168 && sigma == .85) {
                // The high-rate fixture exhausts the requested stage.
                constexpr unsigned counts[] = {9, 17, 25, 64};
                CHECK(a.rc == (e == 3 ? BOBCAT_ERR_BUDGET_EXHAUSTED : BOBCAT_ERR_REJECTED_UNVERIFIED));
                CHECK(a.diag.effort_used == e && a.diag.verify_calls == counts[e]);
            } else {
                unsigned expected = sigma == .85 || (k == 142 && sigma == .65) ? 2u : 1u;
                CHECK(a.rc == BOBCAT_OK && a.diag.effort_used == early);
                CHECK(a.diag.verify_calls == expected);
            }
        }
    }
}

void compact(unsigned n) {
    Frame f(n, n / 2);
    Arena work(32768);
    for (int kind : {0, 1, 2}) {
        auto q = f.channel(kind ? .35 : 0.);
        if (kind == 2) {
            // A vertical stripe spanning four of every sixteen samples.
            for (unsigned i = 0; i < n; ++i)
                if (i % 16 >= 6 && i % 16 < 10)
                    q[i] = 0;
        }
        auto r = f.decode(q, work, options(low));
        // The compact pre-pass uses less than 8 KiB for all three shapes.
        CHECK(
            std::all_of(work.data() + 8192, work.data() + work.size, [](uint8_t x) { return x == marker; }));
        CHECK(r.rc == BOBCAT_OK && r.diag.effort_used == early && r.diag.verify_calls == 1);
    }
}

// Camera observations in transmitted order. Preserve the measured magnitudes
// so weak surviving symbols participate in the reliability cutoff.
struct Capture {
    unsigned erased, errors;
    uint8_t msg[69];
    int8_t q[1024];
};
constexpr Capture captures[] = {
    {236,
     5,
     {119, 191, 169, 32,  146, 225, 108, 109, 106, 134, 184, 21,  110, 197, 140, 71, 104, 188,
      41,  139, 208, 222, 240, 254, 242, 179, 208, 126, 142, 63,  253, 85,  72,  85, 56,  73,
      87,  145, 68,  220, 110, 114, 119, 124, 224, 163, 77,  20,  8,   170, 226, 78, 249, 72,
      105, 53,  132, 117, 209, 80,  8,   131, 75,  13,  136, 101, 104, 245, 108},
     {-9, 9,  8,  -9, -9, 8,  -8, 8,  -8, 9,  -8, -8, 8,  0,  0,  -9, 8,  -8, -3, 0,  -8, 0,  0,  0,  -8, 0,
      0,  -8, 8,  -9, 0,  -8, 9,  8,  8,  8,  8,  0,  8,  -9, 8,  -9, -8, 0,  8,  9,  -8, 0,  8,  -8, 0,  0,
      0,  -8, 0,  0,  8,  0,  8,  8,  8,  8,  -9, 0,  9,  0,  0,  0,  8,  -8, 0,  8,  -8, -8, 0,  9,  0,  9,
      9,  0,  -8, 0,  8,  0,  -8, -8, -8, 8,  -8, 0,  9,  -8, -9, -9, 8,  0,  -8, -3, -8, 8,  8,  8,  0,  0,
      0,  -8, 0,  -9, -8, 0,  0,  0,  0,  8,  0,  8,  8,  8,  -9, 0,  3,  -8, 8,  -8, 8,  0,  8,  -9, 8,  9,
      8,  -3, 8,  0,  -8, 8,  0,  0,  -8, 8,  -9, 8,  -8, 0,  9,  8,  -8, 0,  -8, 0,  8,  0,  8,  8,  -8, 0,
      0,  -8, 8,  -8, 0,  -9, -8, -8, -9, 0,  -8, -8, -8, 8,  8,  -8, 8,  0,  -9, 8,  -9, -8, -8, -8, 0,  -8,
      -8, 8,  8,  -8, 8,  0,  0,  -8, 8,  8,  8,  0,  -8, -8, -9, 0,  0,  8,  -8, 8,  -8, -8, 9,  9,  -8, 0,
      -8, 8,  0,  8,  -8, -9, -8, -9, 8,  9,  -8, -6, 8,  -9, 8,  8,  0,  8,  -8, -8, 3,  -8, -8, 8,  0,  0,
      8,  0,  -8, 8,  -8, -8, 0,  8,  -8, 8,  8,  0,  -8, -8, 8,  9,  8,  -8, 0,  9,  -9, 8,  -8, 0,  -3, -8,
      -8, 9,  -8, -8, -8, 8,  -9, 8,  8,  8,  -8, -8, 8,  0,  -8, -8, 8,  0,  8,  -8, -9, 8,  0,  8,  -3, -8,
      0,  -8, 8,  8,  -6, 8,  -8, 8,  8,  0,  -8, -8, -8, 8,  -8, 0,  -8, 3,  -8, 8,  0,  -8, 8,  8,  0,  -8,
      -8, 8,  -9, 0,  8,  8,  -8, 8,  -8, 8,  -8, 9,  8,  -9, 0,  0,  -8, 9,  -8, -8, -8, -8, 8,  -8, 8,  8,
      0,  8,  -7, -8, -8, 0,  -8, 8,  8,  8,  8,  -8, 0,  8,  -8, 9,  -9, 9,  9,  -8, 0,  -9, -8, -9, 8,  0,
      0,  8,  -8, 8,  8,  -8, 8,  0,  8,  8,  -8, -8, 7,  9,  9,  8,  8,  8,  8,  8,  8,  -9, 0,  -8, 0,  8,
      0,  8,  0,  8,  -9, 0,  -9, 8,  -8, 9,  0,  8,  6,  8,  0,  8,  3,  3,  -8, -8, 8,  8,  8,  0,  0,  -3,
      8,  8,  8,  3,  0,  8,  -8, -8, -8, 0,  -8, 0,  0,  -8, 8,  8,  -8, -8, -8, 8,  9,  8,  -8, -9, -9, -8,
      8,  0,  -8, -8, 8,  -8, -8, -8, 8,  0,  8,  -8, -8, 6,  0,  8,  8,  -8, -9, 8,  0,  8,  0,  0,  -8, 0,
      9,  9,  -8, -8, -8, -6, 8,  -8, -9, 8,  -8, 0,  8,  0,  -8, 8,  0,  -8, 8,  8,  0,  8,  -8, -8, 8,  0,
      -8, -8, -8, 0,  -9, -8, -8, 8,  0,  -8, 8,  8,  3,  9,  8,  0,  0,  -8, -8, 8,  0,  8,  8,  8,  0,  8,
      3,  -9, 8,  0,  8,  0,  8,  8,  8,  0,  0,  8,  -9, 8,  8,  3,  9,  8,  0,  10, -8, 0,  8,  -8, -8, -8,
      0,  -8, -8, 8,  0,  -8, -8, 8,  0,  -3, 8,  -9, -8, 9,  7,  0,  9,  -8, 8,  -6, -8, 0,  -8, 0,  9,  -8,
      0,  9,  8,  0,  -8, -8, 0,  0,  8,  0,  8,  9,  8,  9,  9,  0,  -8, -8, 8,  -8, 8,  0,  9,  0,  -8, 9,
      -8, -8, 8,  8,  0,  -9, -3, 8,  8,  -8, 0,  -3, 0,  8,  -8, -8, 8,  0,  -8, 0,  0,  -8, -8, 0,  -8, 0,
      8,  8,  0,  9,  8,  -8, 8,  0,  8,  8,  8,  8,  8,  8,  8,  0,  0,  8,  8,  0,  -8, 0,  -8, 0,  -8, -8,
      0,  9,  0,  0,  0,  -8, -8, 8,  8,  -9, 0,  -8, 8,  0,  0,  -8, -8, 8,  0,  -8, 8,  -9, 8,  8,  -8, 0,
      0,  7,  9,  9,  0,  8,  0,  -9, -8, -8, -8, -8, -8, 0,  9,  0,  -8, -9, 0,  8,  9,  -8, 8,  9,  0,  0,
      8,  8,  8,  0,  8,  8,  -8, -8, -8, 8,  -8, 0,  0,  8,  8,  8,  8,  8,  -3, -8, 0,  -8, -8, -8, 8,  0,
      -9, 0,  8,  -8, -8, -3, 8,  -8, 9,  8,  -9, 0,  8,  8,  -8, 0,  -8, 0,  0,  9,  8,  -8, 0,  -8, -3, -9,
      -8, -8, 9,  0,  9,  8,  -9, -9, 8,  8,  -8, 8,  6,  -8, 0,  0,  9,  8,  -8, 8,  -8, -8, 0,  -8, -8, -8,
      8,  -8, 6,  8,  0,  9,  8,  8,  -8, 0,  -8, 8,  -8, 0,  -9, 8,  8,  8,  0,  -9, -8, 8,  -8, -8, -8, -8,
      0,  -8, -8, 8,  0,  -8, 8,  9,  -8, -8, 0,  8,  8,  8,  8,  8,  0,  -8, -8, -8, -8, 8,  8,  8,  0,  -6,
      -8, 8,  0,  9,  8,  -8, 9,  8,  8,  0,  0,  0,  -8, -8, 8,  0,  -9, 8,  9,  -6, 8,  8,  8,  0,  8,  -9,
      8,  -8, 8,  8,  8,  8,  0,  8,  -9, 0,  8,  -8, 8,  8,  0,  -8, 8,  -8, 0,  -9, 8,  -8, 0,  8,  -8, 0,
      8,  8,  -8, -8, -8, -8, -9, 8,  8,  8,  8,  8,  -8, 0,  -8, 8,  8,  8,  8,  8,  0,  -8, 3,  8,  8,  0,
      -8, 0,  8,  8,  8,  -8, 8,  8,  -8, -8, 8,  -8, -9, 8,  -8, -8, -8, 7,  8,  -8, 0,  -8, -8, 8,  8,  8,
      -9, -8, -8, 3,  -8, -8, 9,  8,  8,  -8, 0,  8,  0,  -8, 0,  8,  -8, 0,  0,  8,  8,  8,  -8, 8,  0,  0,
      8,  0,  -8, 0,  -8, 0,  0,  -8, -7, 8,  0,  0,  0,  -8, 0,  3,  -8, -8, -8, -8, 0,  8,  0,  8,  8,  -8,
      -8, 8,  -8, -9, -8, 0,  -8, -8, 8,  -8, -8, 8,  8,  0,  -9, -9, 8,  0,  8,  0,  0,  0,  9,  8,  -8, 8,
      -8, -8, -9, 8,  -8, -8, 0,  9,  8,  0}},
    {320,
     14,
     {10,  121, 218, 194, 99, 136, 202, 186, 214, 231, 190, 94,  151, 245, 246, 253, 177, 186,
      214, 151, 122, 180, 39, 32,  57,  187, 194, 239, 166, 173, 226, 64,  51,  45,  162, 186,
      152, 170, 207, 57,  25, 228, 83,  146, 27,  116, 241, 99,  96,  58,  126, 253, 103, 150,
      174, 94,  89,  237, 41, 141, 135, 116, 209, 57,  149, 43,  166, 249, 68},
     {-8,  0,   9,  0,  -8, 0,   -8, 9,   -9,  9,  -7, 0,  -7, 2,   -7,  0,  0,  8,  -9,  8,   9,   -8, 0,
      0,   0,   -7, 9,  -8, 0,   9,  -8,  9,   -7, -9, 0,  8,  0,   0,   9,  8,  0,  9,   0,   -7,  -8, -7,
      -8,  -9,  -8, -8, -7, 0,   0,  0,   9,   -9, 0,  -8, -8, 7,   0,   8,  -8, 8,  0,   0,   7,   -7, 8,
      0,   -9,  8,  -9, 9,  0,   -8, 0,   9,   0,  9,  2,  9,  0,   9,   9,  -8, 9,  9,   -9,  8,   0,  9,
      0,   8,   -9, -8, -9, 0,   -8, 0,   -8,  -9, 0,  -7, -9, -7,  0,   1,  -2, -7, -9,  0,   8,   7,  9,
      0,   0,   7,  0,  2,  8,   0,  -10, 0,   8,  -9, 0,  0,  9,   0,   0,  -9, 8,  9,   6,   7,   -8, 9,
      8,   0,   -8, 0,  8,  9,   0,  0,   9,   0,  -7, 0,  -7, -9,  9,   0,  9,  9,  -9,  8,   0,   0,  -9,
      7,   4,   -7, 0,  9,  8,   0,  -7,  7,   -8, -9, -7, 8,  7,   0,   -9, -9, 0,  7,   0,   0,   0,  0,
      8,   -8,  8,  0,  0,  10,  0,  9,   -7,  8,  0,  0,  9,  -8,  9,   -9, -7, -8, 9,   0,   0,   -8, 0,
      -7,  10,  8,  -8, 0,  0,   9,  9,   -7,  -8, 9,  9,  0,  0,   -9,  -8, -8, 0,  -7,  0,   0,   -7, 8,
      -8,  -7,  0,  -8, 8,  0,   0,  0,   8,   -9, 0,  8,  0,  8,   8,   9,  8,  9,  0,   0,   0,   -8, 0,
      -8,  -10, 8,  8,  8,  7,   9,  9,   0,   -3, 0,  -7, -7, -8,  8,   9,  0,  8,  8,   0,   7,   0,  -7,
      -8,  0,   8,  7,  0,  0,   8,  0,   -8,  0,  -9, 0,  0,  0,   -8,  -8, -8, 9,  8,   -7,  -6,  -9, -8,
      -10, 0,   -9, -8, 0,  0,   7,  8,   9,   -7, 0,  0,  8,  0,   8,   0,  -7, 8,  9,   0,   0,   -8, 8,
      9,   0,   -7, 0,  0,  7,   9,  8,   -8,  0,  8,  0,  9,  7,   0,   -8, 0,  7,  9,   -7,  -8,  7,  7,
      8,   -8,  0,  0,  10, -2,  8,  0,   -8,  0,  0,  0,  -8, -8,  -10, -8, 0,  0,  -5,  -7,  2,   0,  7,
      7,   -8,  0,  8,  8,  8,   8,  -8,  9,   0,  0,  0,  8,  -9,  0,   -9, -8, 0,  9,   8,   0,   8,  8,
      0,   9,   0,  -2, 7,  7,   -9, 7,   -8,  -7, 9,  0,  0,  8,   -8,  8,  0,  0,  -9,  -7,  0,   -8, 8,
      -9,  0,   -9, 8,  -9, 0,   -9, -8,  7,   7,  0,  0,  -7, 0,   9,   8,  7,  0,  8,   0,   -7,  -9, -8,
      -9,  8,   0,  0,  -8, 8,   0,  -8,  1,   9,  0,  0,  0,  0,   0,   -7, -8, 8,  0,   -2,  8,   -7, 8,
      0,   8,   8,  10, 0,  -8,  -9, -7,  -9,  8,  9,  0,  9,  0,   -7,  -7, 0,  -8, 0,   0,   -9,  9,  -9,
      -7,  8,   0,  0,  -9, 8,   2,  -9,  0,   -7, 8,  -9, 0,  9,   -8,  8,  -8, 7,  -9,  -9,  8,   -7, 7,
      0,   8,   0,  10, -7, 9,   7,  7,   7,   0,  7,  -9, 0,  -8,  8,   -8, 8,  8,  0,   9,   -10, 7,  8,
      7,   -9,  -8, 0,  0,  -10, 8,  -10, -8,  -8, 0,  -9, 0,  8,   7,   0,  0,  -9, -7,  0,   0,   -8, -7,
      -9,  8,   8,  0,  -9, 0,   -2, -8,  -8,  -9, -9, 0,  10, 8,   7,   8,  10, 0,  8,   10,  0,   8,  -8,
      8,   8,   0,  9,  0,  -10, 0,  0,   -8,  0,  0,  0,  7,  9,   9,   7,  -9, 10, 0,   -9,  10,  -7, 8,
      -8,  0,   8,  9,  0,  -8,  9,  7,   9,   8,  8,  0,  8,  7,   -9,  0,  9,  -9, 0,   0,   0,   10, 8,
      -8,  8,   -9, 8,  -7, -9,  8,  -8,  8,   -3, 8,  0,  0,  0,   8,   0,  7,  0,  9,   -9,  0,   9,  8,
      8,   -7,  0,  0,  8,  8,   8,  9,   0,   -9, 0,  8,  0,  -9,  -8,  -3, 8,  -3, 0,   0,   -8,  -7, -9,
      -9,  8,   2,  0,  7,  0,   -8, 9,   8,   0,  9,  0,  -8, 0,   -9,  8,  -8, 0,  0,   8,   -8,  0,  -9,
      -8,  0,   -7, 0,  -8, -9,  9,  -9,  0,   -8, -2, -9, -2, -8,  -8,  0,  9,  0,  0,   0,   0,   0,  -10,
      8,   0,   0,  8,  -8, 9,   0,  -9,  -10, 0,  0,  -9, 0,  -10, 10,  -8, 8,  0,  7,   0,   -8,  -8, -9,
      9,   -7,  0,  0,  0,  -8,  -7, 0,   0,   0,  7,  8,  8,  0,   8,   7,  0,  0,  -8,  -8,  0,   -9, -8,
      -7,  0,   0,  10, 0,  9,   -9, 0,   8,   9,  0,  -7, 8,  9,   8,   9,  -7, 0,  8,   0,   -8,  0,  9,
      0,   -9,  0,  -7, 7,  -9,  -9, 0,   8,   8,  8,  0,  -9, -9,  8,   10, 0,  7,  0,   2,   0,   -7, 8,
      7,   0,   0,  -2, -8, -7,  9,  9,   0,   0,  0,  8,  -9, -9,  -8,  0,  0,  8,  0,   -1,  9,   0,  -8,
      0,   -9,  0,  0,  0,  10,  8,  -8,  0,   0,  8,  0,  -8, 8,   7,   0,  9,  0,  -10, 9,   -7,  -2, 7,
      -8,  0,   -7, 8,  7,  -9,  0,  8,   -7,  -8, 0,  -7, 7,  7,   0,   9,  -1, 0,  0,   -8,  8,   -8, 0,
      -9,  0,   -9, 0,  8,  7,   9,  -4,  0,   -7, 9,  0,  0,  9,   7,   -8, 8,  0,  7,   -10, 9,   -8, 2,
      -9,  -9,  0,  -7, 8,  -7,  -8, 10,  9,   0,  0,  8,  -9, 0,   8,   8,  0,  9,  9,   -8,  9,   -8, 0,
      9,   2,   0,  0,  -8, 8,   8,  -8,  -9,  -9, 9,  -9, -9, 8,   0,   -8, 0,  0,  -7,  0,   8,   6,  -9,
      0,   8,   -8, -7, 7,  0,   8,  9,   -8,  8,  9,  9,  10, 8,   -8,  0,  0,  3,  -9,  8,   -9,  -7, 8,
      8,   7,   0,  8,  9,  0,   7,  -6,  -7,  -7, 0,  8,  -1, -8,  9,   -9, 7,  0,  8,   9,   -9,  0,  -8,
      0,   -7,  8,  -8, 9,  -9,  -8, 2,   7,   -7, 0,  8,  -9, 9,   0,   -9, -8, -9, -8,  -8,  2,   -9, 0,
      0,   -10, 8,  0,  -9, 8,   7,  8,   8,   0,  8,  0}},
};
void spatial() {
    Frame f(1024, 552);
    for (const auto &v : captures) {
        std::copy_n(v.msg, f.msg.size(), f.msg.begin());
        f.encode();
        Samples q(v.q, v.q + f.n);
        unsigned errors = 0;
        for (unsigned i = 0; i < f.n; ++i)
            errors += q[i] * f.sign(i) < 0;
        CHECK(errors == v.errors && std::count(q.begin(), q.end(), 0) == v.erased);
        for (unsigned flags : {low, 0u}) {
            auto opts = options(flags);
            Arena work(bobcat_scratch_bytes(f.n, f.k, deep, flags));
            Samples exact = q;
            for (unsigned i = 0; i < f.n; ++i)
                exact[i] = int8_t(f.sign(i) * std::abs(int(q[i])));
            for (const auto *obs : {&q, &exact}) {
                auto r = f.decode(*obs, work, opts);
                CHECK(r.rc == BOBCAT_OK && r.diag.verify_calls == 1);
            }
            CHECK(f.decode(q, work, opts, nullptr, true).rc != BOBCAT_OK);
            auto deficient = f.channel();
            std::fill_n(deficient.begin(), 500, 0);
            CHECK(f.decode(deficient, work, opts).rc != BOBCAT_OK);
        }
    }
}
void contracts(const Frame &f, Arena &plan, unsigned flags) {
    auto opts = options(flags);
    size_t size = bobcat_scratch_bytes(f.n, f.k, deep, flags);
    CHECK(size <= (flags & greedy ? BOBCAT_SCRATCH_MAX_GREEDY_BYTES
                   : flags & low  ? BOBCAT_SCRATCH_MAX_LOW_RAM_32K_BYTES
                                  : BOBCAT_SCRATCH_MAX_DEFAULT_BYTES));
    Arena work(size);
    auto q = f.channel();
    for (bool cached : {false, true}) {
        auto *p = cached ? plan.data() : nullptr;
        auto error = [&](const bobcat_decode_opts_t &o, int shift, size_t bytes, bobcat_status_t expected) {
            Bytes out(f.msg.size(), marker);
            auto *scratch = work.data() + shift;
            const uint8_t guard = scratch[bytes];
            auto rc = cached
                          ? bobcat_decode_soft_with_plan(p, q.data(), &o, scratch, bytes, out.data(), nullptr)
                          : bobcat_decode_soft(f.n, f.k, q.data(), &o, scratch, bytes, out.data(), nullptr);
            CHECK(rc == expected && out == Bytes(f.msg.size(), marker));
            CHECK(scratch[bytes] == guard);
            work.check();
        };
        auto bad = opts;
        bad.verify_cb = [](const uint8_t *, uint32_t, void *) { return false; };
        error(bad, 0, size - 1, BOBCAT_ERR_WORKSPACE_TOO_SMALL);
        error(bad, 1, size, BOBCAT_ERR_UNALIGNED_WORKSPACE);
        bad.isa = BOBCAT_ISA_AVX2_GFNI;
        error(bad, 0, size, BOBCAT_ERR_UNSUPPORTED_ISA);
        std::memset(&bad.isa, 0xff, sizeof(bad.isa));
        error(bad, 0, size, BOBCAT_ERR_UNSUPPORTED_ISA);
        bad.isa = BOBCAT_ISA_AUTO;
        std::memset(&bad.effort, 0xff, sizeof(bad.effort));
        error(bad, 0, size, BOBCAT_ERR_INVALID_ARG);
        auto one = opts;
        one.max_verify_calls = 1;
        auto r = f.decode(q, work, one, p, true);
        CHECK(r.rc == BOBCAT_ERR_BUDGET_EXHAUSTED && r.diag.verify_calls == 1);
        CHECK(f.decode(q, work, opts, p).rc == BOBCAT_OK);
        CHECK(f.decode(Samples(f.n, 0), work, opts, p).rc != BOBCAT_OK);
        CHECK(f.decode(q, work, opts, p).rc == BOBCAT_OK);
    }
    Samples clipped = q;
    for (unsigned j = 0; j < f.n; ++j)
        clipped[j] = j % 7 ? int8_t(int(j * 53 % 47) - 23) : -128;
    auto a = f.decode(clipped, work, opts, nullptr, true);
    std::replace(clipped.begin(), clipped.end(), int8_t(-128), int8_t(-127));
    CHECK(a == f.decode(clipped, work, opts, nullptr, true));
    CHECK(a == f.decode(clipped, work, opts, plan.data(), true));
    CHECK(f.decode(q, work, opts, nullptr, true).rc != BOBCAT_OK);
    CHECK(f.decode(q, work, opts, plan.data()).rc == BOBCAT_OK);
    if (f.k > BOBCAT_SIP40_TAG_BITS) {
        // A valid frame from a different frame ID must fail authentication.
        constexpr uint8_t key[16] = {3, 1, 4, 1, 5, 9};
        Frame sealed(f.n, f.k);
        CHECK(bobcat_sip40_seal(f.n, f.k, 9, key, key, f.msg.data(), sealed.msg.data()) == BOBCAT_OK);
        sealed.encode();
        auto input = sealed.channel();
        auto tagged = opts;
        unsigned length = f.n;
        tagged.verify_ctx = &length;
        tagged.verify_cb = [](const uint8_t *m, uint32_t k, void *ctx) {
            constexpr uint8_t key[16] = {3, 1, 4, 1, 5, 9};
            return bobcat_sip40_open(*static_cast<unsigned *>(ctx), k, 10, key, key, m, nullptr) == BOBCAT_OK;
        };
        Bytes out(f.msg.size(), marker);
        bobcat_diag_t diag{};
        auto rc = bobcat_decode_soft(f.n, f.k, input.data(), &tagged, work.data(), size, out.data(), &diag);
        CHECK(rc != BOBCAT_OK && diag.verify_calls >= 1 && out == Bytes(f.msg.size(), marker));
        work.check();
        CHECK(sealed.decode(input, work, opts, plan.data()).rc == BOBCAT_OK);
    }
    plan.check();
}
void punctured_gate(const Frame &f) {
    // At 1081/903 the first stage opens at 71,752. Counting -128 as
    // magnitude 128 instead of 127 would put this frame just over the gate.
    Samples q(f.n);
    uint32_t state = 9043;
    for (unsigned j = 1; j < f.n; ++j) {
        state = state * 1664525u + 1013904223u;
        q[j] = int8_t((state >> 31 ? 1 : -1) * (j <= 344 ? 67 : 66));
    }
    Arena work(BOBCAT_SCRATCH_MAX_DEFAULT_BYTES);
    q[0] = -128;
    auto a = f.decode(q, work, options(0, early), nullptr, true);
    q[0] = -127;
    CHECK(a == f.decode(q, work, options(0, early), nullptr, true));
}

void retry_order(const Frame &f, const void *plan) {
    auto q = f.channel(1.1);
    Arena work(BOBCAT_SCRATCH_MAX_DEFAULT_BYTES);
    auto bal = options(0, BOBCAT_EFFORT_BALANCED);
    auto full = options(0);
    auto a = f.decode(q, work, bal, nullptr, true);
    auto b = f.decode(q, work, full, plan, true);
    CHECK(!a.candidates.empty() && a.candidates.size() <= b.candidates.size());
    CHECK(std::equal(a.candidates.begin(), a.candidates.end(), b.candidates.begin()));
    full.max_verify_calls = a.diag.verify_calls;
    auto limited = f.decode(q, work, full, nullptr, true);
    CHECK(limited.rc == BOBCAT_ERR_BUDGET_EXHAUSTED && limited.candidates == a.candidates);
}

void plan_contracts(const Frame &f, Arena &plan) {
    auto *p = plan.data();
    CHECK(bobcat_fec_plan_init(f.n, f.k, nullptr, plan.size) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_fec_plan_init(f.n, f.k, p + 1, plan.size) == BOBCAT_ERR_UNALIGNED_WORKSPACE);
    CHECK(bobcat_fec_plan_init(f.n, f.k, p, plan.size - 1) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);
    CHECK(bobcat_fec_plan_init(f.n, f.k, p, plan.size) == BOBCAT_OK);
    plan.check();
    f.compare_encoder(p);
    auto q = f.channel();
    Arena work(32768);
    auto opts = options(low);
    opts.verify_cb = [](const uint8_t *, uint32_t, void *) { return true; };
    auto invalid = [&](const void *storage, bobcat_status_t expected) {
        Bytes out(f.word.size(), marker);
        CHECK(bobcat_encode_with_plan(storage, f.msg.data(), out.data()) == expected);
        CHECK(out == Bytes(f.word.size(), marker));
        CHECK(bobcat_decode_soft_with_plan(storage, q.data(), &opts, work.data(), work.size, out.data(),
                                           nullptr) == expected);
        CHECK(out == Bytes(f.word.size(), marker));
        work.check();
        plan.check();
    };
    invalid(nullptr, BOBCAT_ERR_INVALID_ARG);
    invalid(p + 1, BOBCAT_ERR_UNALIGNED_WORKSPACE);
    p[0] ^= 1;
    invalid(p, BOBCAT_ERR_INVALID_ARG);
    p[0] ^= 1;
    Bytes out(f.word.size(), marker);
    CHECK(bobcat_encode_with_plan(p, nullptr, out.data()) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_encode_with_plan(p, f.msg.data(), nullptr) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_decode_soft_with_plan(p, nullptr, &opts, work.data(), work.size, out.data(), nullptr) ==
          BOBCAT_ERR_INVALID_ARG);
    CHECK(out == Bytes(f.word.size(), marker));
    work.check();
}

void share(unsigned n, unsigned k, Arena &plan) {
    Bytes snapshot = plan.storage;
    const void *p = plan.data();
    std::array<std::thread, 6> workers;
    std::barrier start(6);
    unsigned id = 0;
    for (auto &worker : workers) {
        worker = std::thread([=, &start, stream = ++id] {
            Arena work(32768);
            start.arrive_and_wait();
            for (unsigned i = 0; i < 4; ++i) {
                Frame f(n, k, stream * 7 + i);
                f.compare_encoder(p);
                auto q = f.channel();
                q[stream] = -q[stream] / 8;
                CHECK(f.decode(q, work, options(low), p).rc == BOBCAT_OK);
            }
        });
    }
    for (auto &worker : workers)
        worker.join();
    CHECK(plan.storage == snapshot);
}

void glare() {
    std::array<int16_t, 224> raw{};
    Samples q(224, 43);
    for (unsigned n : {0u, 3u, 5u, 225u, 228u}) {
        CHECK(bobcat_glare_filter_quads224_q4(raw.data(), nullptr, n, q.data()) == BOBCAT_ERR_INVALID_ARG);
        CHECK(q == Samples(224, 43));
    }
    CHECK(bobcat_glare_filter_quads224_q4(nullptr, nullptr, 224, q.data()) == BOBCAT_ERR_INVALID_ARG);
    CHECK(q == Samples(224, 43));
    CHECK(bobcat_glare_filter_q4(nullptr, nullptr, 224, q.data()) == BOBCAT_ERR_INVALID_ARG);
    CHECK(q == Samples(224, 43));
}
} // namespace

int main() {
    glare();
    CHECK(!bobcat_wire_fingerprint(0, 0) && !bobcat_wire_fingerprint(32, 33) &&
          !bobcat_wire_fingerprint(65537, 1));
    CHECK(!bobcat_plan_bytes(0, 0) && !bobcat_plan_bytes(32, 33));
    std::vector<uint64_t> fingerprints;
    struct Shape {
        unsigned n, k;
    };
    constexpr Shape shapes[] = {{31, 16},     {96, 48},     {224, 104},   {224, 142},
                                {224, 168},   {336, 168},   {513, 256},   {592, 296},
                                {640, 320},   {1024, 552},  {1081, 903},  {2052, 1026},
                                {2560, 1280}, {3072, 1536}, {3584, 1792}, {4096, 2048}};
    for (auto [n, k] : shapes) {
        if (!bobcat_params_valid(n, k))
            continue;
        uint64_t h = bobcat_wire_fingerprint(n, k);
        CHECK(h && std::find(fingerprints.begin(), fingerprints.end(), h) == fingerprints.end());
        fingerprints.push_back(h);
        Frame f(n, k);
        Arena plan(bobcat_plan_bytes(n, k));
        plan_contracts(f, plan);
        if (n == 1081)
            punctured_gate(f);
        if (n == 2052 || n == 2560)
            retry_order(f, plan.data());
        if (n == 224)
            airgap(k, plan.data());
        if (n >= 513 && n <= 640)
            compact(n);
        if (n == 1024)
            spatial();
        if (n == 224 || n == 592 || n == 1024 || n == 2052)
            share(n, k, plan);
        for (unsigned flags : {0u, low, greedy})
            contracts(f, plan, flags);
    }
}
