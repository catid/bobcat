// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
#include <algorithm>
#include <bobcat/bobcat.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
void require(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "staged search check failed at line %d\n", line);
        std::abort();
    }
}
#define CHECK(condition) require((condition), __LINE__)

alignas(64) uint8_t scratch[524288 + 128], plan[16384];

struct Trace {
    uint8_t candidates[64][128];
    unsigned count = 0, accept = 0;
    static bool record(const uint8_t *candidate, uint32_t k, void *opaque) {
        auto &self = *static_cast<Trace *>(opaque);
        CHECK(self.count < 64 && k <= 1024);
        for (unsigned i = 0; i < self.count; ++i)
            CHECK(std::memcmp(self.candidates[i], candidate, (k + 7) / 8));
        std::memcpy(self.candidates[self.count++], candidate, (k + 7) / 8);
        return self.accept == self.count;
    }

    void matches(const Trace &full, int bytes) const {
        CHECK(count <= full.count);
        for (unsigned i = 0; i < count; ++i)
            CHECK(!std::memcmp(candidates[i], full.candidates[i], bytes));
    }
};

void high_rate(int n, int k, unsigned flags) {
    int8_t q[1024];
    uint32_t seed = 93000411;
    for (int i = 0; i < n; ++i) {
        seed = 1664525u * seed + 1013904223u;
        q[i] = int(seed >> 26) - 32;
    }
    auto opts = bobcat_decode_opts_default();
    opts.flags = flags;
    opts.verify_cb = Trace::record;
    CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
    Trace full[4];
    for (unsigned cap : {64u, 32u, 14u, 2u, 1u}) {
        opts.max_verify_calls = cap;
        Trace previous;
        auto run = [&](int e, Trace &t, bool cached = true) {
            opts.effort = bobcat_effort_t(e);
            opts.verify_ctx = &t;
            uint8_t out[128];
            std::memset(out, 0xa5, sizeof out);
            auto size = bobcat_scratch_bytes(n, k, opts.effort, flags);
            CHECK(size && size <= (flags ? 32768u : 524288u));
            bobcat_diag_t d{};
            auto rc = cached ? bobcat_decode_soft_with_plan(plan, q, &opts, scratch, size, out, &d)
                             : bobcat_decode_soft(n, k, q, &opts, scratch, size, out, &d);
            CHECK(d.verify_calls == t.count && t.count <= cap);
            if (t.accept) {
                CHECK(rc == BOBCAT_OK && t.count == t.accept && int(d.effort_used) == e);
                CHECK(!std::memcmp(out, t.candidates[t.count - 1], (k + 7) / 8));
            } else {
                CHECK(rc != BOBCAT_OK);
                for (auto b : out)
                    CHECK(b == 0xa5);
            }
        };
        for (int e = 0; e <= 3; ++e) {
            Trace t;
            run(e, t);
            if (cap == 1) {
                Trace raw;
                run(e, raw, false);
                CHECK(t.count == 1 && raw.count == 1);
                raw.matches(t, (k + 7) / 8);
            } else
                previous.matches(t, (k + 7) / 8);
            if (cap == 64)
                full[e] = t;
            else if (cap > 2) {
                CHECK(t.count == std::min(cap, full[e].count));
                t.matches(full[e], (k + 7) / 8);
            }
            constexpr unsigned ceiling[] = {2, 14, 32, 64};
            CHECK(t.count <= ceiling[e]);
            if (e == 3 && cap == 64) {
                CHECK(t.count > previous.count);
                Trace accept;
                accept.accept = previous.count + 1;
                run(e, accept);
                accept.matches(t, (k + 7) / 8);
            }
            previous = t;
        }
    }
}

// Replay two noisy channels as well as two systematic bursts on the
// same punctured code. The bursts first recover in the DEEP Gray list.
void punctured(bool distinct, bool burst) {
    constexpr int n = 1024, k = 552;
    uint8_t input[k / 8], wire[n / 8], out[k / 8];
    for (unsigned i = 0; i < sizeof input; ++i)
        input[i] = uint8_t(i * 73 + 5);
    CHECK(bobcat_encode(n, k, input, wire) == BOBCAT_OK);
    int8_t q[n];
    uint32_t seed = burst ? 93165001 : distinct ? 93165033 : 93165624;
    for (int i = 0; i < n; ++i) {
        int v = (burst ? 25 : distinct ? 27 : 29) - 124;
        for (int j = 0; j < 8; ++j) {
            seed = 1664525u * seed + 1013904223u;
            v += int(seed >> 27);
        }
        q[i] = int8_t(std::clamp((wire[i / 8] >> (i % 8) & 1) ? -v : v, -127, 127));
    }
    if (burst) {
        int errors = distinct ? 43 : 1;
        for (int i = 0; i < k; ++i) {
            int sign = input[i / 8] >> (i % 8) & 1 ? -1 : 1;
            int magnitude = i < 6 ? i + 1 : 16;
            if (i < 6 && ((errors >> i) & 1))
                sign = -sign;
            q[i] = int8_t(sign * magnitude);
        }
    }
    auto opts = bobcat_decode_opts_default();
    opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
    opts.verify_cb = Trace::record;
    auto run = [&](Trace &trace, unsigned cap, bobcat_effort_t effort) {
        opts.effort = effort;
        opts.verify_ctx = &trace;
        opts.max_verify_calls = cap;
        bobcat_diag_t d{};
        std::memset(out, 0xa5, sizeof out);
        std::memset(scratch + 32768, 0xbd, 64);
        auto rc = bobcat_decode_soft(n, k, q, &opts, scratch, 32768, out, &d);
        CHECK(trace.count == d.verify_calls && trace.count <= cap);
        for (int i = 0; i < 64; ++i)
            CHECK(scratch[32768 + i] == 0xbd);
        if (trace.accept) {
            CHECK(rc == BOBCAT_OK && d.effort_used == BOBCAT_EFFORT_DEEP);
            CHECK(trace.count == trace.accept);
            CHECK(!std::memcmp(out, trace.candidates[trace.count - 1], sizeof out));
            CHECK(!std::memcmp(out, input, sizeof out));
        } else {
            CHECK(rc != BOBCAT_OK);
            for (auto b : out)
                CHECK(b == 0xa5);
        }
    };
    Trace prefix, all, last, one;
    run(prefix, 64, BOBCAT_EFFORT_BALANCED);
    run(all, 64, BOBCAT_EFFORT_DEEP);
    prefix.matches(all, sizeof out);
    CHECK(prefix.count == 2 && all.count == 64);
    run(one, 1, BOBCAT_EFFORT_DEEP);
    CHECK(one.count == 1);
    if (!burst) {
        CHECK(all.candidates[0][0] == (distinct ? 0x05 : 0x04));
        CHECK(all.candidates[1][0] == (distinct ? 0x07 : 0xa4));
        Trace replay;
        run(replay, 64, BOBCAT_EFFORT_DEEP);
        replay.matches(all, sizeof out);
        CHECK(replay.count == all.count);
        return;
    }
    for (unsigned i = 0; i < all.count; ++i)
        if (!std::memcmp(all.candidates[i], input, sizeof input))
            last.accept = i + 1;
    CHECK(last.accept == (distinct ? 52u : 3u));
    CHECK(all.candidates[last.accept - 2][0] == (distinct ? 0x07 : 0x09));
    Trace short_list;
    run(short_list, last.accept - 1, BOBCAT_EFFORT_DEEP);
    CHECK(short_list.count == last.accept - 1);
    short_list.matches(all, sizeof out);
    run(last, last.accept, BOBCAT_EFFORT_DEEP);
    last.matches(all, sizeof out);
}

void exercise(int n, int pattern) {
    int k = n / 2;
    CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
    int8_t q[2048];
    // Pinned-bit witnesses for a split cost tie and capacity-dependent
    // search dispatch. Either can change the order of the FAST prefix.
    constexpr unsigned rows[] = {1, 514, 16, 262};
    uint32_t r = pattern < 8 ? 93000001u + pattern : 135000000u + rows[pattern - 8];
    for (int i = 0; i < n; ++i) {
        r = r * 1664525u + 1013904223u;
        int m = pattern == 0 ? 0 : pattern == 1 ? 5 : pattern == 2 ? 80 : int((r >> 19) % 48);
        if (pattern == 8)
            m = 5;
        else if (pattern == 9)
            m = int((r >> 18) % 12);
        else if (pattern == 10)
            m = int((r >> 12) % 63);
        else if (pattern == 11)
            m = int((r >> 13) % 41);
        q[i] = (r >> 31) ? -m : m;
    }
    if (pattern == 4)
        std::memset(q + 62, 0, 187);
    uint8_t out[128], mask[128]{}, pins[128]{};
    auto opts = bobcat_decode_opts_default();
    opts.verify_cb = Trace::record;
    if (pattern == 5 || pattern >= 8) {
        mask[k / 8 - 1] = 2;
        pins[k / 8 - 1] = 2;
        opts.known_mask = mask;
        opts.known_bits = pins;
    }
    auto run = [&](Trace &trace, int effort, unsigned max_calls, bool cached) {
        opts.verify_ctx = &trace;
        opts.effort = static_cast<bobcat_effort_t>(effort);
        opts.max_verify_calls = max_calls;
        auto need = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
        CHECK(need && need <= 524288);
        std::memset(scratch, 0x7c, need + 128);
        std::memset(out, 0x9b, sizeof out);
        bobcat_diag_t d{};
        auto result = cached ? bobcat_decode_soft_with_plan(plan, q, &opts, scratch + 64, need, out, &d)
                             : bobcat_decode_soft(n, k, q, &opts, scratch + 64, need, out, &d);
        CHECK(trace.count == d.verify_calls && trace.count <= max_calls);
        for (int i = 0; i < 64; ++i)
            CHECK(scratch[i] == 0x7c && scratch[64 + need + i] == 0x7c);
        if (trace.accept) {
            CHECK(result == BOBCAT_OK && d.verify_calls == trace.accept);
            CHECK(!std::memcmp(out, trace.candidates[trace.accept - 1], k / 8));
            CHECK((d.flags_out & BOBCAT_DIAG_FLAG_VERIFIED) && int(d.effort_used) <= effort);
        } else {
            CHECK(result != BOBCAT_OK);
            if (trace.count == max_calls)
                CHECK(result == BOBCAT_ERR_BUDGET_EXHAUSTED);
            for (auto x : out)
                CHECK(x == 0x9b);
        }
        if (opts.known_mask)
            for (unsigned i = 0; i < trace.count; ++i)
                CHECK(trace.candidates[i][k / 8 - 1] & 2);
    };
    Trace full;
    run(full, 3, 64, false);
    CHECK(full.count || opts.known_mask);
    // A one-call decoder can reserve its only proposal for a later
    // converged retry. Check its own prefix for both API entry points.
    Trace single;
    run(single, 3, 1, true);
    CHECK(single.count || opts.known_mask);
    unsigned previous = 0, previous_single = 0;
    for (int e = 0; e <= 3; ++e) {
        Trace prefix;
        run(prefix, e, 64, true);
        if (e == 1 && pattern >= 8)
            CHECK(prefix.count > 0);
        prefix.matches(full, k / 8);
        CHECK(prefix.count >= previous);
        previous = prefix.count;
        // A rejected high-magnitude estimate still reaches the verifier.
        if (!e && pattern == 2)
            CHECK(prefix.count > 0);
        if (e == 3)
            CHECK(prefix.count == full.count);
        for (unsigned cap : {1u, 2u, 3u, 8u, 20u, 40u, 64u}) {
            Trace limited;
            run(limited, e, cap, false);
            if (cap == 1) {
                Trace planned;
                run(planned, e, 1, true);
                CHECK(planned.count == limited.count);
                planned.matches(limited, k / 8);
                if (e == 3)
                    limited.matches(single, k / 8);
                CHECK(limited.count >= previous_single);
                previous_single = limited.count;
                if (e == 3)
                    CHECK(limited.count == single.count);
                if (limited.count) {
                    Trace first;
                    first.accept = 1;
                    run(first, e, 1, false);
                    first.matches(limited, k / 8);
                }
                continue;
            }
            CHECK(limited.count == std::min(cap, prefix.count));
            limited.matches(prefix, k / 8);
        }
        if (prefix.count) {
            Trace stop;
            stop.accept = prefix.count;
            run(stop, e, std::max(2u, prefix.count), true);
            stop.matches(prefix, k / 8);
        }
    }
}
} // namespace

int main() {
    for (bool burst : {false, true}) {
        punctured(false, burst);
        punctured(true, burst);
    }
    for (unsigned flags : {0u, BOBCAT_FLAG_LOW_RAM_32K}) {
        high_rate(768, 614, flags);
        high_rate(769, 615, flags);
        high_rate(1024, 820, flags);
    }
    for (int n : {1024, 2048})
        for (int pattern = 0; pattern < 12; ++pattern)
            exercise(n, pattern);
}
