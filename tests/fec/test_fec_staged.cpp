// Bobcat 1.0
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
        CHECK(self.count < 64 && (k == 512 || k == 1024));
        for (unsigned i = 0; i < self.count; ++i)
            CHECK(std::memcmp(self.candidates[i], candidate, k / 8));
        std::memcpy(self.candidates[self.count++], candidate, k / 8);
        return self.accept == self.count;
    }

    void matches(const Trace &full, int bytes) const {
        CHECK(count <= full.count);
        for (unsigned i = 0; i < count; ++i)
            CHECK(!std::memcmp(candidates[i], full.candidates[i], bytes));
    }
};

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
    for (int e = 0; e <= 3; ++e) {
        Trace prefix;
        run(prefix, e, 64, true);
        if (e == 1 && pattern >= 8)
            CHECK(prefix.count > 0);
        prefix.matches(full, k / 8);
        // A rejected high-magnitude single path must still reach width 16.
        if (!e && pattern == 2)
            CHECK(prefix.count > 1);
        if (e == 3)
            CHECK(prefix.count == full.count);
        for (unsigned cap : {1u, 2u, 3u, 8u, 20u, 40u, 64u}) {
            Trace limited;
            run(limited, e, cap, false);
            CHECK(limited.count == std::min(cap, prefix.count));
            limited.matches(prefix, k / 8);
        }
        if (prefix.count) {
            Trace stop;
            stop.accept = prefix.count;
            run(stop, e, prefix.count, true);
            stop.matches(prefix, k / 8);
        }
    }
}
} // namespace

int main() {
    for (int n : {1024, 2048})
        for (int pattern = 0; pattern < 12; ++pattern)
            exercise(n, pattern);
}
