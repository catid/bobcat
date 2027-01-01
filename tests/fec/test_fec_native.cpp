// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
#include "scratch_expectation.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using B = uint8_t;
using S = int8_t;
alignas(64) B buffer[BOBCAT_SCRATCH_MAX_DEFAULT_BYTES + 128], plan[16384];
B *const workspace = buffer + 64;
B msg[4096], word[8192], cached[8192], output[4096], mask[4096], pins[4096];
S q[65536];
unsigned length, dimension;
void expect(bool ok, const char *condition, int line) {
    if (!ok) {
        std::fprintf(stderr, "%u/%u line %d failed %s\n", length, dimension, line, condition);
        std::abort();
    }
}
#define CHECK(x) expect((x), #x, __LINE__)

struct Trace {
    B entries[64][4096];
    unsigned count = 0;
    bool reject = false;
    int stage = -1;
    static bool check(const B *p, uint32_t k, void *context) {
        auto &t = *static_cast<Trace *>(context);
        CHECK(k == dimension && t.count < 64);
        for (unsigned i = 0; i < k / 8; ++i)
            CHECK(output[i] == 0x5a);
        for (unsigned i = 0; i < t.count; ++i)
            CHECK(std::memcmp(p, t.entries[i], k / 8));
        std::memcpy(t.entries[t.count++], p, k / 8);
        return !t.reject && !std::memcmp(p, msg, k / 8);
    }
    void prefix(const Trace &full) const {
        CHECK(count <= full.count);
        for (unsigned i = 0; i < count; ++i)
            CHECK(!std::memcmp(entries[i], full.entries[i], dimension / 8));
    }
};
Trace history, trial;
bobcat_decode_opts_t options(Trace &trace, int effort, unsigned flags) {
    auto opts = bobcat_decode_opts_default();
    opts.effort = bobcat_effort_t(effort);
    opts.flags = flags;
    opts.verify_cb = Trace::check;
    opts.verify_ctx = &trace;
    return opts;
}
bobcat_status_t decode(const bobcat_decode_opts_t &opts, bool planned = false) {
    auto &trace = *static_cast<Trace *>(opts.verify_ctx);
    trace.count = 0;
    const auto size = bobcat_scratch_bytes(length, dimension, opts.effort, opts.flags);
    CHECK(size == fec_test::scratch(length, dimension, opts.effort, opts.flags));
    CHECK(size <= ((opts.flags & BOBCAT_FLAG_LOW_RAM_32K) ? 32768u : 524288u));
    CHECK(size % BOBCAT_WORKSPACE_ALIGN == 0);
    std::memset(buffer, 0xa5, size + 128);
    std::memset(output, 0x5a, sizeof output);
    bobcat_diag_t diag{};
    CHECK(bobcat_decode_soft(length, dimension, q, &opts, workspace, size - 1, output, &diag) ==
          BOBCAT_ERR_WORKSPACE_TOO_SMALL);
    CHECK(!trace.count);
    auto rc = planned ? bobcat_decode_soft_with_plan(plan, q, &opts, workspace, size, output, &diag)
                      : bobcat_decode_soft(length, dimension, q, &opts, workspace, size, output, &diag);
    CHECK(trace.count == diag.verify_calls && trace.count <= opts.max_verify_calls);
    for (int j = 0; j < 64; ++j)
        CHECK(buffer[j] == 0xa5 && workspace[size + j] == 0xa5);
    trace.stage = rc == BOBCAT_OK ? int(diag.effort_used) : -1;
    if (rc == BOBCAT_OK) {
        CHECK((diag.flags_out & BOBCAT_DIAG_FLAG_VERIFIED) && diag.effort_used <= opts.effort);
        CHECK(!std::memcmp(output, msg, dimension / 8));
    }
    if (rc == BOBCAT_ERR_BUDGET_EXHAUSTED)
        CHECK((diag.flags_out & BOBCAT_DIAG_FLAG_BUDGET_HIT) && trace.count == opts.max_verify_calls);
    for (unsigned j = rc == BOBCAT_OK ? dimension / 8 : 0; j < sizeof output; ++j)
        CHECK(output[j] == 0x5a);
    return rc;
}
void encode() {
    const auto bytes = bobcat_plan_bytes(length, dimension);
    CHECK(bytes + 64 <= sizeof plan && (bytes > 64 && bytes % 64 == 0) &&
          bobcat_wire_fingerprint(length, dimension));
    std::memset(plan, 0x33, sizeof plan);
    CHECK(bobcat_fec_plan_init(length, dimension, plan, bytes) == BOBCAT_OK);
    CHECK(bobcat_encode(length, dimension, msg, word) == BOBCAT_OK);
    CHECK(bobcat_encode_with_plan(plan, msg, cached) == BOBCAT_OK);
    CHECK(!std::memcmp(cached, word, length / 8));
    for (unsigned i = bytes; i < bytes + 64; ++i)
        CHECK(plan[i] == 0x33);
}
struct Random {
    uint64_t state;
    uint64_t next() {
        uint64_t v = (state += 0x9e3779b97f4a7c15ULL);
        v = (v ^ (v >> 30)) * 0xbf58476d1ce4e5b9ULL;
        v = (v ^ (v >> 27)) * 0x94d049bb133111ebULL;
        return v ^ (v >> 31);
    }
    double unit() { return (double(next() >> 12) + 0.5) * 0x1p-52; }
};
int bit(unsigned i) {
    return (word[i / 8] >> (i % 8)) & 1;
}
void prefixes() {
    Random gen{93000000u + length + dimension};
    for (unsigned i = 0; i < length; ++i)
        q[i] = i % 97 == 0 ? -128 : S(int(gen.next() % 41) - 20);
    history.reject = trial.reject = true;
    for (unsigned flags : {0u, unsigned(BOBCAT_FLAG_LOW_RAM_32K)}) {
        auto deep = options(history, 3, flags);
        CHECK(decode(deep, true) != BOBCAT_OK && history.count > 0);
        for (int stage = 0; stage < 3; ++stage) {
            auto o = options(trial, stage, flags);
            CHECK(decode(o) != BOBCAT_OK && trial.count > 0);
            trial.prefix(history);
        }
        auto o = options(trial, 3, flags);
        o.max_verify_calls = 1;
        CHECK(decode(o) == BOBCAT_ERR_BUDGET_EXHAUSTED);
        // A one-call search reserves its proposal for the best retry.
        o.verify_ctx = &history;
        CHECK(decode(o, true) == BOBCAT_ERR_BUDGET_EXHAUSTED);
        CHECK(history.count == 1 && trial.count == 1);
        trial.prefix(history);
    }
    history.reject = trial.reject = false;
}
void exercise(unsigned n) {
    length = n;
    dimension = n / 2;
    auto fingerprint = bobcat_wire_fingerprint(length, dimension);
    Random gen{91000000u + length + dimension};
    for (unsigned i = 0; i < dimension / 8; ++i)
        msg[i] = B(gen.next());
    encode();
    for (unsigned i = 0; i < length; ++i) {
        int gain = i % 173 == 7 ? -8 : i % 337 == 31 ? 0 : 64;
        q[i] = S(bit(i) ? -gain : gain);
    }
    for (unsigned flags : {0u, unsigned(BOBCAT_FLAG_LOW_RAM_32K)})
        for (int effort = 0; effort < 4; ++effort) {
            auto o = options(history, effort, flags);
            CHECK(decode(o) == BOBCAT_OK);
            auto planned = options(trial, effort, flags);
            CHECK(decode(planned, true) == BOBCAT_OK);
            CHECK(trial.count == history.count);
            trial.prefix(history);
        }
    for (unsigned i = 0; i < length; ++i)
        q[i] = bit(i) ? -128 : 127;
    auto greedy = options(trial, 3, BOBCAT_FLAG_GREEDY_ONLY);
    CHECK(decode(greedy, true) == BOBCAT_OK && trial.count == 1);
    mask[0] = 1;
    pins[0] = msg[0] ^ 1;
    greedy.known_mask = mask;
    greedy.known_bits = pins;
    CHECK(decode(greedy) != BOBCAT_OK && trial.count == 0);
    auto normal = options(trial, 0, 0);
    normal.known_mask = mask;
    normal.known_bits = pins;
    // A normal search can offer alternatives to a pinned hard decision.
    CHECK(decode(normal, true) != BOBCAT_OK && trial.count > 0);
    for (unsigned i = 0; i < trial.count; ++i)
        CHECK(!((trial.entries[i][0] ^ pins[0]) & mask[0]));
    pins[0] = msg[0];
    CHECK(decode(normal) == BOBCAT_OK && trial.count == 1);
    prefixes();
    CHECK(bobcat_wire_fingerprint(length, dimension) == fingerprint);
}

// Replay complete nonzero payloads from the floor stress set. The last
// five bytes are frozen per input. Only byte equality accepts a candidate.
struct Fixture {
    unsigned n, seed;
    double db;
    uint64_t tail;
    int stage;
    unsigned calls;
};
void replay(Fixture v, bool emit) {
    dimension = (length = v.n) / 2;
    unsigned last = dimension / 8 - 5;
    Random payload{v.seed ^ 0x6d73672d31366b21ULL}, noise{v.seed};
    for (unsigned i = 0; i < last; i += 8) {
        auto x = payload.next();
        for (unsigned j = 0; j < 8 && i + j < last; ++j)
            msg[i + j] = B(x >> (8 * j));
    }
    for (int i = 0; i < 5; ++i)
        msg[last + i] = B(v.tail >> (8 * i));
    encode();
    const double variance = 0.5 * std::pow(10.0, -v.db / 10.0);
    auto sample = [&](unsigned i, double val) {
        double y = (bit(i) ? -1. : 1.) + std::sqrt(variance) * val;
        q[i] = S(std::clamp(std::round(16 * y / variance), -127., 127.));
    };
    for (unsigned i = 0; i < length; i += 2) {
        double scale = std::sqrt(-2 * std::log(noise.unit()));
        double angle = 0x1.921fb54442d18p+2 * noise.unit();
        sample(i, scale * std::cos(angle));
        sample(i + 1, scale * std::sin(angle));
    }
    if (emit) {
        uint32_t n = length;
        CHECK(std::fwrite(&n, sizeof n, 1, stdout) == 1);
        CHECK(std::fwrite(msg, 1, dimension / 8, stdout) == dimension / 8);
        CHECK(std::fwrite(q, 1, length, stdout) == length);
        return;
    }
    auto opts = options(history, 3, BOBCAT_FLAG_LOW_RAM_32K);
    CHECK(decode(opts, true) == BOBCAT_OK);
    CHECK(history.stage == v.stage && history.count == v.calls);
    for (int e = 0; e < 3; ++e) {
        auto step = options(trial, e, BOBCAT_FLAG_LOW_RAM_32K);
        auto rc = decode(step);
        CHECK((rc == BOBCAT_OK) == (e >= v.stage));
        trial.prefix(history);
        if (e >= v.stage)
            CHECK(trial.count == history.count && trial.stage == v.stage);
    }
    auto raw = opts;
    raw.flags |= BOBCAT_FLAG_ALLOW_UNVERIFIED;
    raw.verify_cb = nullptr;
    raw.verify_ctx = nullptr;
    bobcat_diag_t d{};
    CHECK(bobcat_decode_soft(length, dimension, q, &raw, workspace, 32768, output, &d) == BOBCAT_OK);
    CHECK(!d.verify_calls && d.effort_used == raw.effort && (d.flags_out & BOBCAT_DIAG_FLAG_UNVERIFIED_BEST));
    CHECK(!std::memcmp(output, msg, dimension / 8));
    // The sole verification attempt must use the same final decision
    // as raw decoding, even when the progressive list starts elsewhere.
    opts = options(trial, 3, BOBCAT_FLAG_LOW_RAM_32K);
    opts.max_verify_calls = 1;
    CHECK(decode(opts) == BOBCAT_OK && trial.count == 1);
    for (unsigned cap = 2; cap < history.count; ++cap) {
        opts.max_verify_calls = cap;
        CHECK(decode(opts) == BOBCAT_ERR_BUDGET_EXHAUSTED);
        trial.prefix(history);
    }
}
} // namespace

int main(int argc, char **argv) {
    bool emit = argc == 2 && !std::strcmp(argv[1], "--emit");
    if (!emit)
        for (auto n : {16384u, 32768u, 65536u})
            exercise(n);
    constexpr Fixture seeds[] = {
        {8192, 96007872, -1.4, 0x23bde256f9ULL, 0, 2},       {8192, 96057577, -1.4, 0xbf2c56f6faULL, 0, 2},
        {8192, 96075089, -1.4, 0x9906b601c5ULL, 0, 2},       {8192, 96209279, -1.4, 0x05171b6af7ULL, 0, 2},
        {8192, 96274995, -1.4, 0xf1b4f0fb4dULL, 0, 2},       {8192, 96469165, -1.4, 0x75f128f180ULL, 0, 2},
        {32768, 98592854, -1.7, 0xafffb85345ULL, 0, 2},      {65536, 101003818, -1.55, 0x2aa811ac67ULL, 1, 3},
        {65536, 101078736, -1.55, 0xb84738515aULL, 1, 3},    {65536, 100065225, -1.05, 0xd9968fcb6dULL, 1, 3},
        {65536, 115602598, -1.75, 0xe8f476d112ULL, 2, 4}, {65536, 121005329, -1.75, 0x0774f5b0f1ULL, 1, 3},
        {65536, 121014576, -1.70, 0x0e38584adfULL, 1, 3}, {65536, 122800000, -2.08, 0x28d2d56c5fULL, 2, 4},
        {65536, 122800023, -2.08, 0xe0f5d3f976ULL, 2, 4}, {65536, 122800100, -2.08, 0xcc16b62bc3ULL, 2, 5},
        {65536, 122800130, -2.08, 0xe62845c8b7ULL, 2, 5},
    };
    for (auto v : seeds) {
        replay(v, emit);
        if (v.n == 8192) {
            v.db = 0;
            replay(v, emit);
        }
    }
}
