// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat.h>
#include "../../src/fec/fec_short_wire.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
void require(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "short code check failed at line %d\n", line);
        std::abort();
    }
}
#define CHECK(condition) require((condition), __LINE__)

alignas(64) uint8_t scratch[32768], plan[16384];

void layouts() {
    namespace wire = bobcat::fec::wire_default;
    uint64_t h = 14695981039346656037ULL;
    auto add = [&](uint8_t x) { h = (h ^ x) * 1099511628211ULL; };
    int count = 0;
    for (int n = 3; n <= 96; ++n)
        for (int k = 2; k < n; ++k) {
            wire::EbchShortCode c{};
            wire::build_short_ebch_nk(n, k, c);
            for (int i = 0; i < n; ++i)
                add(c.sys_perm[i]);
            for (int i = 0; i < k; ++i)
                for (int j = 0; j < c.pw; ++j)
                    for (int s = 0; s < 64; s += 8)
                        add(uint8_t(c.r_words[i][j] >> s));
            ++count;
        }
    CHECK(count == 4465 && h == 0x1f9cd58f901492c9ULL);
}

struct Offers {
    int calls = 0;
    uint8_t words[64][12];
    static bool reject(const uint8_t *m, uint32_t k, void *p) {
        auto &a = *static_cast<Offers *>(p);
        size_t bytes = bobcat_packed_bytes(k);
        CHECK(a.calls < 64 && bytes <= 12);
        if (k % 8)
            CHECK((m[bytes - 1] >> (k % 8)) == 0);
        for (int i = 0; i < a.calls; ++i)
            CHECK(std::memcmp(m, a.words[i], bytes));
        std::memcpy(a.words[a.calls++], m, bytes);
        return false;
    }
};

bool exact(const uint8_t *m, uint32_t k, void *ref) {
    return !std::memcmp(m, ref, bobcat_packed_bytes(k));
}

void locate(int n, int k) {
    uint8_t msg[12], coded[12], out[12];
    const int bytes = (k + 7) / 8;
    for (int j = 0; j < bytes; ++j)
        msg[j] = uint8_t(19 + j * 71);
    msg[bytes - 1] &= (1u << (k % 8)) - 1;
    CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
    CHECK(bobcat_encode_with_plan(plan, msg, coded) == BOBCAT_OK);
    auto opts = bobcat_decode_opts_default();
    opts.verify_cb = exact;
    opts.verify_ctx = msg;
    opts.max_verify_calls = 1;
    opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
    int8_t y[96];
    bobcat_diag_t d{};
    // A negative first position means zero or one discrepancy.
    for (int i = -1; i < n; ++i)
        for (int j = i < 0 ? -1 : i + 1; j < n; ++j) {
            for (int t = 0; t < n; ++t) {
                bool bit = (coded[t >> 3] >> (t & 7)) & 1;
                y[t] = t == i || t == j ? (bit ? 4 : -4) : (bit ? -128 : 127);
            }
            CHECK(bobcat_decode_soft_with_plan(plan, y, &opts, scratch, sizeof scratch, out, &d) == BOBCAT_OK);
            CHECK(d.verify_calls == 1 && !std::memcmp(msg, out, bytes));
        }
    opts.max_verify_calls = 64;
    Offers a{};
    opts.verify_cb = Offers::reject;
    opts.verify_ctx = &a;
    std::memset(out, 0x35, sizeof out);
    CHECK(bobcat_decode_soft(n, k, y, &opts, scratch, sizeof scratch, out, &d) != BOBCAT_OK);
    CHECK(d.verify_calls == unsigned(a.calls) && a.calls >= 2 && !std::memcmp(a.words[0], msg, bytes));
    for (uint8_t b : out)
        CHECK(b == 0x35);
    uint8_t mask[12]{}, pins[12]{};
    mask[bytes - 1] = 1;
    pins[bytes - 1] = msg[bytes - 1] ^ 1;
    opts.known_mask = mask;
    opts.known_bits = pins;
    a.calls = 0;
    CHECK(bobcat_decode_soft_with_plan(plan, y, &opts, scratch, sizeof scratch, out, &d) != BOBCAT_OK);
    CHECK(a.calls > 0);
    for (int j = 0; j < a.calls; ++j)
        CHECK(!((a.words[j][bytes - 1] ^ pins[bytes - 1]) & 1));
}

void locate_higher_tier(int n, int k, int t_bch) {
    uint8_t msg[12]{}, coded[12]{}, out[12]{};
    const int bytes = (k + 7) / 8;
    for (int j = 0; j < bytes; ++j)
        msg[j] = uint8_t(37 + j * 53);
    if (k % 8)
        msg[bytes - 1] &= uint8_t((1u << (k % 8)) - 1u);
    CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
    CHECK(bobcat_encode_with_plan(plan, msg, coded) == BOBCAT_OK);

    auto opts = bobcat_decode_opts_default();
    opts.verify_cb = exact;
    opts.verify_ctx = msg;
    opts.max_verify_calls = 1;
    opts.flags = BOBCAT_FLAG_LOW_RAM_32K;

    int8_t y[96];
    bobcat_diag_t d{};
    for (int start = 0; start + t_bch <= n; start += 5) {
        for (int w = 1; w <= t_bch; ++w) {
            for (int t = 0; t < n; ++t) {
                const bool bit = ((coded[t >> 3] >> (t & 7)) & 1u) != 0u;
                bool flip = false;
                for (int r = 0; r < w; ++r)
                    flip |= (t == ((start + r * 17) % n));
                y[t] = flip ? (bit ? 3 : -3) : (bit ? -128 : 127);
            }
            CHECK(bobcat_decode_soft_with_plan(plan, y, &opts, scratch, sizeof scratch, out, &d) == BOBCAT_OK);
            CHECK(d.verify_calls == 1 && !std::memcmp(msg, out, bytes));
        }
    }

    opts.max_verify_calls = 64;
    Offers a{};
    opts.verify_cb = Offers::reject;
    opts.verify_ctx = &a;
    std::memset(out, 0x35, sizeof out);
    CHECK(bobcat_decode_soft(n, k, y, &opts, scratch, sizeof scratch, out, &d) != BOBCAT_OK);
    CHECK(d.verify_calls == unsigned(a.calls) && a.calls >= 2 && !std::memcmp(a.words[0], msg, bytes));
    for (uint8_t b : out)
        CHECK(b == 0x35);

    uint8_t mask[12]{}, pins[12]{};
    mask[bytes - 1] = 1;
    pins[bytes - 1] = uint8_t(msg[bytes - 1] ^ 1u);
    opts.known_mask = mask;
    opts.known_bits = pins;
    a.calls = 0;
    CHECK(bobcat_decode_soft_with_plan(plan, y, &opts, scratch, sizeof scratch, out, &d) != BOBCAT_OK);
    CHECK(a.calls > 0);
    for (int j = 0; j < a.calls; ++j)
        CHECK(!((a.words[j][bytes - 1] ^ pins[bytes - 1]) & 1u));
}

void all_256_ebch_basis() {
    auto opts = bobcat_decode_opts_default();
    opts.max_verify_calls = 1;
    opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
    int codes = 0;
    for (int n = 33; n <= 96; ++n) {
        for (int t = 1; t <= 4; ++t) {
            const int m = (n <= 64) ? (1 + 6 * t) : (1 + 7 * t);
            const int k = n - m;
            const int bytes = (k + 7) / 8;
            CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
            for (int b : {0, k / 2, k - 1}) {
                uint8_t msg[12]{}, coded[12]{}, out[12]{};
                msg[b >> 3] = uint8_t(1u << (b & 7));
                CHECK(bobcat_encode_with_plan(plan, msg, coded) == BOBCAT_OK);
                int8_t y[96];
                for (int i = 0; i < n; ++i) {
                    const bool bit = ((coded[i >> 3] >> (i & 7)) & 1u) != 0u;
                    y[i] = (i == (b * 7 + t) % n) ? (bit ? 4 : -4) : (bit ? -64 : 64);
                }
                CHECK(bobcat_decode_soft_with_plan(plan, y, &opts, scratch, sizeof scratch, out, nullptr) == BOBCAT_OK);
                CHECK(!std::memcmp(msg, out, bytes));
            }
            ++codes;
        }
    }
    CHECK(codes == 256);
}

void walsh() {
    CHECK(bobcat_fec_plan_init(96, 11, plan, sizeof plan) == BOBCAT_OK);
    static uint8_t words[2048][12];
    for (int u = 0; u < 2048; ++u) {
        const uint8_t msg[] = {uint8_t(u), uint8_t(u >> 8)};
        CHECK(bobcat_encode_with_plan(plan, msg, words[u]) == BOBCAT_OK);
    }
    auto opts = bobcat_decode_opts_default();
    opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
    uint32_t state = 91003171;
    for (int sample = 0; sample < 80; ++sample) {
        int8_t y[96];
        for (auto &q : y) {
            state = state * 1664525 + 1013904223;
            q = sample == 0 ? 0 : sample < 20 ? int(state >> 30) - 2 : int(state >> 24) - 128;
        }
        int best = -20000, winner = -1;
        for (int i = 0; i < 2048; ++i) {
            const int u = i ^ (i >> 1);
            int score = 0;
            for (int j = 0; j < 96; ++j) {
                int q = std::max(int(y[j]), -127);
                score += (words[u][j >> 3] >> (j & 7)) & 1 ? -q : q;
            }
            if (score > best) {
                best = score;
                winner = u;
            }
        }
        uint8_t out[2];
        CHECK(bobcat_decode_soft_with_plan(plan, y, &opts, scratch, sizeof scratch, out, nullptr) == BOBCAT_OK);
        CHECK(out[0] + 256 * out[1] == winner);
    }
}
} // namespace

int main() {
    layouts();
    locate(64, 51);
    locate(96, 81);
    locate_higher_tier(64, 57, 1);
    locate_higher_tier(64, 45, 3);
    locate_higher_tier(64, 39, 4);
    locate_higher_tier(80, 51, 4);
    locate_higher_tier(96, 74, 3);
    locate_higher_tier(96, 67, 4);
    all_256_ebch_basis();
    walsh();
}
