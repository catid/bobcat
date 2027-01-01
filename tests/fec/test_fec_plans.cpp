// Bobcat 2.0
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
        {31, 16, 0x14a93e2540f60347ULL, 0x6ca0ab558111cabaULL},
        {64, 51, 0x9d27a06bf07fac1aULL, 0x955817b035d1c949ULL},
        {96, 81, 0x85f2cb3366bda28bULL, 0x2ba0878d1706792fULL},
        {96, 11, 0xe5605f5ebfe6a3a0ULL, 0x367d93b40d4704a9ULL},
        {97, 11, 0x4f7cf6e402e9506eULL, 0xad1c68533d8a3579ULL},
        {97, 12, 0x99e1ec0049016d47ULL, 0xf4f0cb68516f9d39ULL},
        {104, 13, 0xad82a6cd536bbba4ULL, 0xab9f1861837e98ceULL},
        {112, 14, 0x0ffc6ec9fe342579ULL, 0x1107651a7ca3defeULL},
        {112, 15, 0x1197045250708b84ULL, 0xa46538f7c874cec4ULL},
        {113, 14, 0xf900519e928e0c21ULL, 0x3c4257c55f6bfcacULL},
        {128, 16, 0xecf78d84acf0e0bdULL, 0x90b1beab2fe1b3f2ULL},
        {128, 64, 0x6fc14a8a96fa4ab7ULL, 0x6898ceed8532812bULL},
        {128, 96, 0x0a30217cffbc0bcdULL, 0x86ca9d8973b4defbULL},
        {128, 124, 0x49c30e63a4b68f99ULL, 0x8509724bca934439ULL},
        {224, 104, 0xf971c3e9bb165c6fULL, 0x47f98c148a3684eeULL},
        {224, 142, 0x10d5100d2db8acbeULL, 0xd200f5e4940d83dfULL},
        {224, 168, 0x06829a4abcd63f53ULL, 0x65256c0daeb10eedULL},
        {336, 168, 0xf878bed6bd043225ULL, 0xdac5e0b148901ca7ULL},
        {400, 375, 0xa9ff1f204714eb32ULL, 0x3b89c27f1b649eb2ULL},
        {512, 448, 0xd3360a521032a675ULL, 0xb8ed10cfa6d8a8d6ULL},
        {512, 480, 0x5eefd40a238c78ddULL, 0xe949458e2585ab98ULL},
        {543, 509, 0xaf89ada2f70d17d4ULL, 0x8fc198271b019bddULL},
        {552, 527, 0x7554e06cbcd7e3fcULL, 0xdeb998c6686bf50aULL},
        {576, 480, 0xa972d3cde5f8be1aULL, 0x4e70c23fac9fd191ULL},
        {576, 540, 0xcd6745e82ccbba74ULL, 0xae3af91ed8c6bab7ULL},
        {592, 296, 0xb4b01dac9afccd67ULL, 0xa77ea0d49f72049eULL},
        {640, 320, 0x7463ba333d694c49ULL, 0xec2544d0eec1e998ULL},
        {640, 600, 0x38be51bf27f8b5a9ULL, 0xed8f53ed01f6e1b9ULL},
        {641, 213, 0xec97adbb55b4fc17ULL, 0x0c0e4bc94c58e230ULL},
        {641, 214, 0x1bae729de7264c92ULL, 0x24e65c9bb354e98dULL},
        {641, 256, 0x49df2cadb9022ce2ULL, 0x08145daef07ce35aULL},
        {767, 256, 0xebb6a1fe78dfcd98ULL, 0x2eabd5d4f375d242ULL},
        {768, 256, 0x8d63cd8c8fcdf4aaULL, 0x1c57b88e3c500119ULL},
        {768, 703, 0xa5e4ca8ee3e0eadcULL, 0xd21ec6235a94c374ULL},
        {1024, 959, 0xf043fb38f4e03e51ULL, 0x816c747fb814f042ULL},
        {641, 257, 0xe7c9d9912f0d62d4ULL, 0xbf0ecb3207723a11ULL},
        {768, 96, 0x583f6a2e32a19edeULL, 0x5836579fe0ff7a88ULL},
        {1024, 853, 0xa318b1a55c862b50ULL, 0x57e8ae1402dea5b0ULL},
        {1024, 992, 0x734ee28f9c937a3cULL, 0xd48456dc04b25810ULL},
        {2048, 256, 0x6ed656c3154a7eadULL, 0x17f4914014d25535ULL},
        {2048, 512, 0xcb6fd0e0acb72d76ULL, 0x93fc82a9b2330e4fULL},
        {2048, 1707, 0xe9de40b2c3681f50ULL, 0xb67b65d39debd00fULL},
        {2048, 1979, 0x0121ead9b7fedec8ULL, 0x940270703f757432ULL},
        {2048, 2016, 0x3dc847ee603abd68ULL, 0xdd0645205d341820ULL},
        {1024, 512, 0x191cc69d2fae23f7ULL, 0x38eddc6a934024f2ULL},
        {1024, 552, 0x51675960b65069aeULL, 0xad26777cdf37d4efULL},
        {2048, 1024, 0x1735e27836958990ULL, 0xc5a79679f42d56a8ULL},
        {2052, 1026, 0xe0c10d19f9224165ULL, 0x01be0ce9e3d1fb7fULL},
        {4096, 2048, 0x2879f6c8e5347144ULL, 0x8ea8e4e5cb37e1c9ULL},
        {8192, 4096, 0xf3649bd5f878a633ULL, 0x10a0df40fd5f8445ULL},
        {16384, 8192, 0x91a2b82dfbb18476ULL, 0xbf0ed3d29c9f15dfULL},
        {32768, 16384, 0x6d860b0ce4451047ULL, 0xaca27c2cc570698dULL},
        {65536, 32768, 0xe316be7afa9d88bfULL, 0xec0999a71e6a36bfULL},
        {2049, 1921, 0x303199a5e1ed02c3ULL, 0x3c69faae383c4acdULL},
        {2056, 1927, 0x0b2bc8531655e378ULL, 0xdbcf66ae4c2881e3ULL},
        {16384, 4096, 0x6e43fdfa43a22037ULL, 0xdd895e22e64e39fdULL},
        {16384, 12288, 0x56b22c544d00d926ULL, 0xfc6f6bbc76a673f3ULL},
        {2057, 1928, 0x5ca09dc447996590ULL, 0xfdd8335eb61c6762ULL},
        {2528, 2449, 0x1d9e71547c05c4beULL, 0xdb0d2893cac971c8ULL},
        {2560, 2480, 0x3250ca035e7dbc2dULL, 0xb7783313ccf61999ULL},
        {3072, 2976, 0xda0af93ad9114d27ULL, 0x6ba4389bd3848aefULL},
        {4096, 3840, 0x79ec696c65372e24ULL, 0x68233326763884a0ULL},
        {4096, 3968, 0x6e8121e173de9c6cULL, 0x63ec05c5d04b66dcULL},
        {4096, 4032, 0x24ef3c0f7dd28d2dULL, 0xc415b4d743dbcdbeULL},
        {4096, 4080, 0x0769480ba3d73164ULL, 0xa7a507e2582af994ULL},
        {4096, 4095, 0x62c73d58ec73064aULL, 0x65011378fe35ba65ULL},
        {4097, 3970, 0xc515ee71c9b4891dULL, 0xce206b5a6d542025ULL},
        {5152, 5072, 0xa9bdacd60b2ff0e9ULL, 0x48f372bcc6856a92ULL},
        {5153, 5073, 0xaf7e20a9daaa9012ULL, 0xc43024a5f0563608ULL},
        {6112, 6017, 0x07568c9f98e8e1d6ULL, 0x8431b271ea8b27c7ULL},
        {6143, 5951, 0x2831ae680d5a4e82ULL, 0x7331b086c9baa779ULL},
        {6144, 5952, 0x772bdcadef059d05ULL, 0x0bcc576879d6ed75ULL},
        {8192, 7680, 0xef181cd25d88affaULL, 0x604b4a61a7881557ULL},
        {8192, 7936, 0x39b294dabf47cb15ULL, 0xc05c0fa4d210ba79ULL},
        {8192, 8064, 0x66b769b1f26519ccULL, 0x51b3b6fb5dd29675ULL},
        {8320, 8192, 0xa4e4a48a4219e635ULL, 0xf5c1c7610767e50fULL},
        {8321, 8193, 0x95ce597923b914f9ULL, 0x883d2505f8c9d876ULL},
        {16384, 16128, 0xbea217cb7dd1dd15ULL, 0xf2950f7903de5086ULL},
        {32768, 30720, 0xd32e58abebef5418ULL, 0x64216f93d46a3e51ULL},
        {65536, 61440, 0xf7fa40fd38f4a899ULL, 0x938dda858c960f87ULL},
        {65536, 63488, 0xd10777f212cd3621ULL, 0xc802d457ee0d1389ULL},
        {65536, 65393, 0xd36d56daacb0e58aULL, 0x53231c18f4fb2d30ULL},
        {65536, 65408, 0xbaeff5a37be10f85ULL, 0x799efa9c4de22c83ULL},
        {65536, 65520, 0xb35a8e09a87d4afdULL, 0xa091d560aef859dfULL},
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
    if (k % 8)
        msg[k / 8] &= (1 << (k % 8)) - 1;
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

// Force the search past the first estimate. A rejected candidate may
// only be submitted once, and the planless replay must reach the same
// final candidate even with a different initial scratch pattern.
void retry_checks(int n, int k) {
    struct History {
        uint8_t data[64][768];
        unsigned count;
    };
    static History history;
    static int8_t q[6144];
    uint8_t out[768];
    CHECK(n <= int(sizeof q) && k <= int(sizeof out) * 8);
    CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
    for (int i = 0; i < n; ++i) {
        unsigned v = (i * 2654435761u) ^ (i * 1140071481u >> 9);
        int a = int(v >> 24) % 31 - 14;
        if (n == 897 || n > 4096) {
            int magnitude = n > 4096 && i % 4 ? 127 : 32;
            a = a < 0 ? -magnitude : magnitude;
        }
        q[i] = int8_t(a);
    }
    auto opts = bobcat_decode_opts_default();
    opts.effort = BOBCAT_EFFORT_DEEP;
    opts.verify_ctx = &history;
    history.count = 0;
    opts.verify_cb = [](const uint8_t *m, uint32_t bits, void *ctx) {
        auto &h = *static_cast<History *>(ctx);
        CHECK(h.count < 64);
        if (bits % 8)
            CHECK(!(m[bits / 8] >> (bits % 8)));
        size_t bytes = bobcat_packed_bytes(bits);
        for (unsigned j = 0; j < h.count; ++j)
            CHECK(std::memcmp(h.data[j], m, bytes));
        std::memcpy(h.data[h.count++], m, bytes);
        return false;
    };
    std::memset(out, 0x5a, sizeof out);
    std::memset(scratch, 0xa5, sizeof scratch);
    bobcat_diag_t d{};
    auto size = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
    CHECK(bobcat_decode_soft_with_plan(plan, q, &opts, scratch, size, out, &d) != BOBCAT_OK);
    CHECK(history.count > 1 && history.count == d.verify_calls);
    for (auto v : out)
        CHECK(v == 0x5a);
    opts.verify_cb = check;
    opts.verify_ctx = history.data[history.count - 1];
    std::memset(scratch, 0x5a, sizeof scratch);
    CHECK(bobcat_decode_soft(n, k, q, &opts, scratch, size, out, &d) == BOBCAT_OK);
    CHECK(d.verify_calls == history.count && check(out, k, opts.verify_ctx));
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
    static uint8_t copy[sizeof plan];
    std::memset(plan, 0x5a, sizeof plan);
    std::memcpy(copy, plan, sizeof plan);
    CHECK(bobcat_fec_plan_init(n, k, nullptr, size) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_fec_plan_init(n, k, plan + 1, size) == BOBCAT_ERR_UNALIGNED_WORKSPACE);
    CHECK(bobcat_fec_plan_init(n, k, plan, size - 1) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);
    CHECK(!std::memcmp(plan, copy, sizeof plan));
    CHECK(bobcat_fec_plan_init(n, k, plan, size) == BOBCAT_OK);
    CHECK(!std::memcmp(plan + size, copy + size, sizeof plan - size));
    std::memcpy(copy, plan, size);
    std::memset(plan, 0xa5, sizeof plan);
    CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
    CHECK(!std::memcmp(plan, copy, size));
    for (size_t i = size; i < sizeof plan; ++i) CHECK(plan[i] == 0xa5);
    CHECK(bobcat_encode_with_plan(plan, nullptr, x) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_encode_with_plan(plan, x, nullptr) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_encode_with_plan(plan, x, plan) == BOBCAT_ERR_OVERLAP);
    CHECK(bobcat_decode_soft_with_plan(plan, q, nullptr, plan, size, y, nullptr) == BOBCAT_ERR_OVERLAP);
    CHECK(bobcat_decode_soft_with_plan(plan, nullptr, nullptr, scratch, sizeof scratch, y, nullptr) ==
          BOBCAT_ERR_INVALID_ARG);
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
    for (int holes : {236, 320})
            recovery(1024, 552, holes);
    {
        retry_checks(2049, 257);
        retry_checks(4096, 768);
        retry_checks(897, 824);
        retry_checks(4095, 3967);
        retry_checks(4643, 4470);
        recovery(4096, 2048, 0);
        recovery(4096, 3840, -1);
        recovery(4096, 3968, -1);
        recovery(4096, 4032, -1);
        recovery(4096, 4080, -1);
        recovery(8192, 7680, -1);
    }
    shape(0, 0, false);
    shape(65537, 10, false);
    shape(23, 24, false);
    {
        for (int k : {12, 14, 16, 17, 32}) {
            int n = k <= 14 ? 448 : 640;
            uint8_t msg[4] = {0xad, 0x25, 0, 0}, word[80]{}, out[4]{};
            if (k == 12)
                msg[1] &= 15;
            int8_t q[640];
            CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
            CHECK(bobcat_encode(n, k, msg, word) == BOBCAT_OK);
            auto opts = bobcat_decode_opts_default();
            opts.verify_cb = check;
            opts.verify_ctx = msg;
            for (int i = 0; i < n; ++i)
                q[i] = word[i / 8] >> (i % 8) & 1 ? -45 : 45;
            q[0] = 0;
            for (unsigned flags : {0u, unsigned(BOBCAT_FLAG_LOW_RAM_32K)}) {
                opts.flags = flags;
                auto size = bobcat_scratch_bytes(n, k, opts.effort, flags);
                CHECK(bobcat_decode_soft(n, k, q, &opts, scratch, size, out, nullptr) == BOBCAT_OK);
                CHECK(bobcat_decode_soft_with_plan(plan, q, &opts, scratch, size, out, nullptr) == BOBCAT_OK);
            }
            uint8_t mask[4] = {0xfe, 0xff, 0xff, 0xff};
            opts.known_mask = mask;
            opts.known_bits = msg;
            std::memset(q, 0, n);
            CHECK(bobcat_decode_soft(n, k, q, &opts, scratch, 32768, out, nullptr) == BOBCAT_OK);
            CHECK(!std::memcmp(out, msg, bobcat_packed_bytes(k)));
        }
    }
    for (int n : {4, 10, 16, 24})
        shape(n, n / 2, true);
    shape(32, 22, true);
    for (int n : {66, 67, 96})
        shape(n, 2, true);
    shape(68, 3, true);
    shape(96, 90, true);
    {
        for (int k : {2, 10, 11, 16, 17, 32, 49, 128, 160, 161, 204, 205, 513, 2561, 6553}) {
            int n = k < 205 ? 2049 : 65536;
            CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
            exercise(n, k, 3);
        }
        struct Sample {
            int n, k;
            uint64_t digest;
        };
        constexpr Sample cases[] = {
            {2049, 118, 0xda58a8a643bb7d3aULL}, {2049, 119, 0xf40997563ca05174ULL},
            {2049, 160, 0xb18da721a66d1990ULL}, {2670, 160, 0x79f708f13de7352aULL},
            {2671, 160, 0x79f748f13de7a1eaULL}, {2767, 160, 0xeb988c4e4a523949ULL},
            {2768, 160, 0xeb990c4e4a5312c9ULL}, {2848, 160, 0xacda564611d94858ULL},
        };
        for (auto v : cases) {
            uint8_t m[20], word[356], out[20];
            int8_t samples[2848];
            for (int i = 0; i < 20; ++i)
                m[i] = uint8_t(37 * i + 5);
            if (v.k % 8)
                m[v.k / 8] &= (1 << (v.k % 8)) - 1;
            CHECK(bobcat_fec_plan_init(v.n, v.k, plan, sizeof plan) == BOBCAT_OK);
            CHECK(bobcat_encode_with_plan(plan, m, word) == BOBCAT_OK);
            uint64_t h = 14695981039346656037ULL;
            for (size_t i = 0; i < bobcat_packed_bytes(v.n); ++i)
                h = (h ^ word[i]) * 1099511628211ULL;
            CHECK(h == v.digest);
            for (int j = 0; j < v.n; ++j)
                samples[j] = !j ? 0 : word[j / 8] >> (j % 8) & 1 ? -24 : 24;
            auto opts = bobcat_decode_opts_default();
            opts.verify_cb = check;
            opts.verify_ctx = m;
            for (unsigned flags : {0u, unsigned(BOBCAT_FLAG_LOW_RAM_32K)}) {
                opts.flags = flags;
                auto size = bobcat_scratch_bytes(v.n, v.k, opts.effort, flags);
                CHECK(bobcat_decode_soft_with_plan(plan, samples, &opts, scratch, size, out, nullptr) ==
                      BOBCAT_OK);
                CHECK(!std::memcmp(m, out, bobcat_packed_bytes(v.k)));
                CHECK(bobcat_decode_soft(v.n, v.k, samples, &opts, scratch, size, out, nullptr) == BOBCAT_OK);
                CHECK(!std::memcmp(m, out, bobcat_packed_bytes(v.k)));
            }
        }
        for (int k : {17, 160}) {
            constexpr int n = 65536;
            uint8_t m[20]{}, word[n / 8], out[20]{}, mask[20];
            int8_t samples[n];
            std::memset(mask, 255, sizeof mask);
            m[(k - 1) / 8] = 1 << ((k - 1) % 8);
            mask[(k - 1) / 8] ^= m[(k - 1) / 8];
            CHECK(bobcat_encode(n, k, m, word) == BOBCAT_OK);
            for (int j = 0; j < n; ++j)
                samples[j] = k == 17 || !j ? 0 : word[j / 8] >> (j % 8) & 1 ? -127 : 127;
            auto opts = bobcat_decode_opts_default();
            opts.verify_cb = check;
            opts.verify_ctx = m;
            if (k == 17) {
                opts.known_mask = mask;
                opts.known_bits = m;
                opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
            }
            auto size = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
            CHECK(bobcat_decode_soft(n, k, samples, &opts, scratch, size, out, nullptr) == BOBCAT_OK);
            CHECK(!std::memcmp(m, out, bobcat_packed_bytes(k)));
            for (int j = 1; j < n; ++j)
                samples[j] = word[j / 8] >> (j % 8) & 1 ? -128 : 127;
            opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
            opts.known_mask = opts.known_bits = nullptr;
            CHECK(bobcat_decode_soft(n, k, samples, &opts, scratch, 32768, out, nullptr) == BOBCAT_OK);
            CHECK(!std::memcmp(m, out, bobcat_packed_bytes(k)));
        }
        constexpr uint8_t signs[] = {0x5c, 0xae, 0xcb, 0xf7, 0xb2, 0xf0, 0x16, 0x1b, 0xc6, 0x3a, 0x2e,
                                     0x2e, 0xce, 0x4e, 0x78, 0x86, 0x95, 0xf3, 0x1f, 0xcd, 0x6c, 0xba,
                                     0xa4, 0x7b, 0x11, 0xd1, 0x87, 0x85, 0x78, 0x88, 0x2d, 0x23, 0x63};
        int8_t q[2049]{};
        for (int i = 0; i < 264; ++i)
            q[i] = signs[i / 8] >> (i % 8) & 1 ? 1 : -1;
        struct Trace {
            uint8_t words[64][3];
            int count;
        } previous{};
        for (int effort = 0; effort <= 3; ++effort) {
            Trace trace{};
            uint8_t out[3] = {5, 5, 5};
            auto opts = bobcat_decode_opts_default();
            opts.effort = static_cast<bobcat_effort_t>(effort);
            opts.max_verify_calls = 64;
            opts.verify_ctx = &trace;
            opts.verify_cb = [](const uint8_t *m, uint32_t, void *ctx) {
                auto &t = *static_cast<Trace *>(ctx);
                CHECK(t.count < 64);
                for (int i = 0; i < t.count; ++i)
                    CHECK(std::memcmp(t.words[i], m, 3));
                std::memcpy(t.words[t.count++], m, 3);
                return false;
            };
            CHECK(bobcat_decode_soft(2049, 17, q, &opts, scratch, sizeof scratch, out, nullptr) != BOBCAT_OK);
            CHECK(out[0] == 5 && out[1] == 5 && out[2] == 5);
            CHECK(trace.count && trace.count >= previous.count);
            CHECK(!std::memcmp(previous.words, trace.words, 3 * previous.count));
            previous = trace;
            Trace compact{};
            opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
            opts.verify_ctx = &compact;
            std::memset(scratch + 32768, 0xda, 64);
            CHECK(bobcat_decode_soft(2049, 17, q, &opts, scratch, 32768, out, nullptr) != BOBCAT_OK);
            CHECK(out[0] == 5 && out[1] == 5 && out[2] == 5);
            // Terminated trellis traceback retains fewer events in 32 KiB.
            // Its ordered proposals must match the full list through its last event.
            constexpr int full_counts[] = {8, 20, 40, 64};
            constexpr int compact_counts[] = {8, 20, 38, 38};
            CHECK(trace.count == full_counts[effort] && compact.count == compact_counts[effort]);
            CHECK(!std::memcmp(compact.words, trace.words, 3 * compact.count));
            for (int j = 0; j < 64; ++j)
                CHECK(scratch[32768 + j] == 0xda);
        }
    }
    for (int n : {1,   8,    31,   32,   33,   96,   97,   224,  336,   512,   592,  640,
                  641, 1024, 2048, 2049, 2052, 3072, 4096, 8192, 16384, 32768, 65536}) {
        const bool enabled = n <= BOBCAT_MAX_BLOCK;
        shape(n, n == 1 ? 1 : n / 2, enabled);
        if (!enabled || n == 32) {
            shape(n, 1, enabled);
            shape(n, n, enabled);
            if (n > 1)
                shape(n, n - 1, enabled);
        }
    }
    for (int k : {104, 142, 168})
        shape(224, k, true);
    shape(1024, 552, true);
    shape(4096, 1024, true);
    shape(16384, 4096, true);
    shape(16384, 12288, true);
    {
        for (int k : {32704, 32744, 32752, 32753, 32766}) {
            CHECK(bobcat_fec_plan_init(32768, k, plan, sizeof plan) == BOBCAT_OK);
            exercise(32768, k, 7);
        }
    }
    CHECK(bobcat_wire_fingerprint(224, 104) != bobcat_wire_fingerprint(224, 142));
}
