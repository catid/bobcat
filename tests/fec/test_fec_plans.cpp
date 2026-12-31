// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            std::fprintf(stderr, "%d failed %s\n", __LINE__, #condition);                                    \
            std::abort();                                                                                    \
        }                                                                                                    \
    } while (0)

namespace {
constexpr size_t alignment = BOBCAT_WORKSPACE_ALIGN;
alignas(alignment) unsigned char plan[16384];
alignas(alignment) thread_local unsigned char scratch[BOBCAT_SCRATCH_MAX_DEFAULT_BYTES];
static_assert(BOBCAT_SCRATCH_MAX_GREEDY_BYTES == 8192);
static_assert(BOBCAT_SCRATCH_MAX_LOW_RAM_32K_BYTES == 32768);
static_assert(BOBCAT_SCRATCH_MAX_DEFAULT_BYTES == 524288);

bool check(const uint8_t *candidate, uint32_t k, void *expected) {
    return !std::memcmp(candidate, expected, bobcat_packed_bytes(k));
}
bool reject(const uint8_t *, uint32_t, void *) { return false; }

void wire_checks() {
    struct Vector {
        int n, k;
        uint64_t fingerprint, digest;
    };
    constexpr Vector vectors[] = {
        {31, 16, 0x9d7031a6c06c4381ULL, 0x111305da86b55b61ULL},
        {224, 104, 0x517f441ed195f381ULL, 0x51509f3e2621b510ULL},
        {224, 142, 0x8c2dbc3998bf515cULL, 0xe247f1459416b44aULL},
        {224, 168, 0xb46088baf40ad301ULL, 0xb1d2d74a2f79ea74ULL},
        {336, 168, 0x2aa3289d6944939dULL, 0xfb47abe32a395301ULL},
        {592, 296, 0x79c3b69edfda45c5ULL, 0x9811240fcae84f68ULL},
        {1024, 552, 0x64a7f174542713b4ULL, 0xb48665a0a9d22381ULL},
        {2052, 1026, 0xc62e578101c9fa55ULL, 0x82ee640b59a04ee9ULL},
        {4096, 2048, 0x562a1294ba8d0a52ULL, 0x88589131049c09c4ULL},
        {8192, 4096, 0x464a493c3caca3deULL, 0xc9962db3398acf45ULL},
        {65536, 32768, 0x9ba190e1f722576aULL, 0x33a25219c1bc8765ULL},
    };
    static uint8_t m[8192], w[8192];
    for (size_t i = 0; i < sizeof m; i++)
        m[i] = uint8_t(37 * i + 5);
    for (auto v : vectors) {
        if (!bobcat_params_valid(v.n, v.k))
            continue;
        CHECK(bobcat_wire_fingerprint(v.n, v.k) == v.fingerprint);
        CHECK(bobcat_encode(v.n, v.k, m, w) == BOBCAT_OK);
        uint64_t h = 14695981039346656037ULL;
        for (size_t i = 0; i < bobcat_packed_bytes(v.n); i++)
            h = (h ^ w[i]) * 1099511628211ULL;
        CHECK(h == v.digest);
    }
}

void exercise(int n, int k, int stream) {
    static thread_local uint8_t msg[8192], word[8192], cached[8192], out[8192], other[8192];
    static thread_local int8_t q[65536];
    const auto bytes = bobcat_packed_bytes(k);
    for (size_t i = 0; i < bytes; i++)
        msg[i] = uint8_t(37 * i + stream * 13 + 5);
    if (k % 8)
        msg[k / 8] &= (1 << (k % 8)) - 1;
    CHECK(bobcat_encode(n, k, msg, word) == BOBCAT_OK);
    CHECK(bobcat_encode_with_plan(plan, msg, cached) == BOBCAT_OK);
    CHECK(!std::memcmp(word, cached, bobcat_packed_bytes(n)));
    for (int i = 0; i < n; i++)
        q[i] = word[i / 8] >> (i % 8) & 1 ? -128 : 127;
    auto opts = bobcat_decode_opts_default();
    opts.verify_cb = check;
    opts.verify_ctx = msg;
    for (unsigned flags : {0u, unsigned(BOBCAT_FLAG_LOW_RAM_32K), unsigned(BOBCAT_FLAG_GREEDY_ONLY)}) {
        opts.flags = flags;
        auto size = bobcat_scratch_bytes(n, k, opts.effort, flags);
        bobcat_diag_t d{}, e{};
        CHECK(bobcat_decode_soft_with_plan(plan, q, &opts, scratch, size, out, &d) == BOBCAT_OK);
        CHECK(bobcat_decode_soft(n, k, q, &opts, scratch, size, other, &e) == BOBCAT_OK);
        CHECK(!std::memcmp(msg, out, bytes) && !std::memcmp(out, other, bytes));
        CHECK(d.verify_calls == e.verify_calls && d.flags_out == e.flags_out &&
              d.effort_used == e.effort_used);
    }
    if (k == n)
        return;
    opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
    opts.verify_cb = reject;
    opts.max_verify_calls = 3;
    for (int j = 0; j < n; j += 17)
        q[j] = int8_t(-int(q[j]) / 4);
    std::memset(out, 0x5a, bytes);
    std::memset(other, 0x5a, bytes);
    bobcat_diag_t d{}, e{};
    auto a = bobcat_decode_soft_with_plan(plan, q, &opts, scratch, 32768, out, &d);
    auto b = bobcat_decode_soft(n, k, q, &opts, scratch, 32768, other, &e);
    CHECK(a != BOBCAT_OK && a == b && d.verify_calls == e.verify_calls && d.effort_used == e.effort_used);
    for (size_t j = 0; j < bytes; j++)
        CHECK(out[j] == 0x5a && other[j] == 0x5a);
}
void recovery(int n, int k, int erased) {
    static uint8_t msg[1024], word[1024], out[1024];
    static int8_t q[8192];
    for (size_t i = 0; i < sizeof msg; i++)
        msg[i] = uint8_t(5 + 37 * i);
    CHECK(bobcat_encode(n, k, msg, word) == BOBCAT_OK);
    for (int i = 0; i < n; i++)
        q[i] = word[i / 8] >> (i % 8) & 1 ? -127 : 127;
    if (erased < 0)
        q[137] = -q[137];
    else if (erased)
        for (int i = 0; i < erased; i++)
            q[(i * 317 + 9) % n] = 0;
    else
        q[k + 7] = int8_t(-q[k + 7] / 4);
    for (unsigned flags : {0u, unsigned(BOBCAT_FLAG_LOW_RAM_32K)}) {
        auto opts = bobcat_decode_opts_default();
        opts.flags = flags;
        opts.verify_cb = check;
        opts.verify_ctx = msg;
        opts.max_verify_calls = 1;
        auto bytes = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
        bobcat_diag_t d{};
        CHECK(bobcat_decode_soft(n, k, q, &opts, scratch, bytes, out, &d) == BOBCAT_OK);
        CHECK(d.verify_calls == 1 && !std::memcmp(msg, out, bobcat_packed_bytes(k)));
        opts.verify_cb = nullptr;
        opts.flags |= BOBCAT_FLAG_ALLOW_UNVERIFIED;
        CHECK(bobcat_decode_soft(n, k, q, &opts, scratch, bytes, out, &d) == BOBCAT_OK);
        CHECK(!std::memcmp(msg, out, bobcat_packed_bytes(k)));
    }
}

void shape(int n, int k, bool enabled) {
    static uint8_t x[8192]{}, y[8192]{};
    static int8_t q[65536]{};
    auto size = bobcat_plan_bytes(n, k);
    auto id = bobcat_wire_fingerprint(n, k);
    CHECK(bobcat_params_valid(n, k) == enabled);
    CHECK(bool(size) == enabled && bool(id) == enabled);
    CHECK(id == bobcat_wire_fingerprint(n, k));
    if (!enabled) {
        CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_ERR_INVALID_ARG);
        CHECK(bobcat_encode(n, k, x, y) == BOBCAT_ERR_INVALID_ARG);
        CHECK(bobcat_decode_soft(n, k, q, nullptr, scratch, sizeof scratch, y, nullptr) ==
              BOBCAT_ERR_INVALID_ARG);
        CHECK(bobcat_decode_hard(n, k, x, nullptr, scratch, sizeof scratch, y, nullptr) ==
              BOBCAT_ERR_INVALID_ARG);
        return;
    }
    CHECK(size <= sizeof plan && size % alignment == 0);
    CHECK(bobcat_fec_plan_init(n, k, nullptr, size) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_fec_plan_init(n, k, plan + 1, size) == BOBCAT_ERR_UNALIGNED_WORKSPACE);
    CHECK(bobcat_fec_plan_init(n, k, plan, size - 1) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);
    CHECK(bobcat_fec_plan_init(n, k, plan, size) == BOBCAT_OK);
    CHECK(bobcat_encode_with_plan(plan, nullptr, x) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_encode_with_plan(plan, x, nullptr) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_encode_with_plan(plan, x, plan) == BOBCAT_ERR_OVERLAP);
    CHECK(bobcat_decode_soft_with_plan(plan, q, nullptr, plan, size, y, nullptr) == BOBCAT_ERR_OVERLAP);
    CHECK(bobcat_decode_soft_with_plan(plan, nullptr, nullptr, scratch, sizeof scratch, y, nullptr) ==
          BOBCAT_ERR_INVALID_ARG);
    static uint8_t copy[sizeof plan];
    std::memcpy(copy, plan, size);
    std::thread reader(exercise, n, k, 1);
    exercise(n, k, 2);
    reader.join();
    CHECK(!std::memcmp(copy, plan, size));
    plan[0] ^= 1;
    CHECK(bobcat_encode_with_plan(plan, x, y) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_decode_soft_with_plan(plan, q, nullptr, scratch, sizeof scratch, y, nullptr) ==
          BOBCAT_ERR_INVALID_ARG);
}
} // namespace

int main() {
    wire_checks();
    uint8_t x[8]{};
    CHECK(bobcat_encode_with_plan(nullptr, x, x) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_encode_with_plan(plan, x, x) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_encode_with_plan(plan + 1, x, x) == BOBCAT_ERR_UNALIGNED_WORKSPACE);
    if (BOBCAT_ENABLE_REGIME_PLOTKIN)
        for (int holes : {236, 320})
            recovery(1024, 552, holes);
    if (BOBCAT_ENABLE_REGIME_LDPC) {
        recovery(4096, 2048, 0);
        recovery(4096, 3840, -1);
        recovery(8192, 7680, -1);
    }
    shape(0, 0, false);
    shape(65537, 10, false);
    shape(23, 24, false);
    for (int n : {1,   8,    31,   32,   33,   96,   97,   224,  336,   512,   592,  640,
                  641, 1024, 2048, 2049, 2052, 3072, 4096, 8192, 16384, 32768, 65536}) {
        bool enabled = n <= 96     ? BOBCAT_ENABLE_REGIME_SHORT
                       : n <= 640  ? BOBCAT_ENABLE_REGIME_TBCC
                       : n <= 2048 ? BOBCAT_ENABLE_REGIME_PLOTKIN
                                   : BOBCAT_ENABLE_REGIME_LDPC;
        shape(n, n == 1 ? 1 : n / 2, enabled);
        if (!enabled || n == 32) {
            shape(n, 1, enabled);
            shape(n, n, enabled);
            if (n > 1)
                shape(n, n - 1, enabled);
        }
    }
    for (int k : {104, 142, 168})
        shape(224, k, BOBCAT_ENABLE_REGIME_TBCC);
    shape(1024, 552, BOBCAT_ENABLE_REGIME_PLOTKIN);
    shape(4096, 1024, BOBCAT_ENABLE_REGIME_LDPC);
    if (BOBCAT_ENABLE_REGIME_TBCC)
        CHECK(bobcat_wire_fingerprint(224, 104) != bobcat_wire_fingerprint(224, 142));
}
