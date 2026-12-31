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
        {31, 16, 0x8f5308d913500e1aULL, 0x6ca0ab558111cabaULL},
        {64, 51, 0xc2e986f5f8c34c98ULL, 0x955817b035d1c949ULL},
        {96, 81, 0x75786bebd3b5625dULL, 0x2ba0878d1706792fULL},
        {96, 11, 0xa08fac7e6d44d907ULL, 0xafeaeabe2ae6e0afULL},
        {97, 11, 0xa70d4528c80387dcULL, 0x64fdf46d02998a38ULL},
        {97, 12, 0x1fdae19d9d07616dULL, 0x517e67bbab195742ULL},
        {104, 13, 0x9538df0d959b01deULL, 0xcad9c92200502269ULL},
        {112, 14, 0xb3d5cfb5cf6ce180ULL, 0xb73097d85f0aabffULL},
        {112, 15, 0x5b6b4ea83360daa4ULL, 0x5f02a91e55045ad1ULL},
        {113, 14, 0xdf14e9f20c7c167aULL, 0x138f34f8ee425cbeULL},
        {128, 16, 0x1fcb46c6fd7a2a35ULL, 0xc792acf516245dd1ULL},
        {128, 64, 0xfc86cbd04960aa16ULL, 0x7313041396d10f98ULL},
        {128, 96, 0x5f24c5d3990a3c00ULL, 0xea71cafb5a356786ULL},
        {128, 124, 0x3e59ee0e9e6c4a45ULL, 0x4723ce3fcb860e3aULL},
        {224, 104, 0x517f441ed195f381ULL, 0x51509f3e2621b510ULL},
        {224, 142, 0x8c2dbc3998bf515cULL, 0xe247f1459416b44aULL},
        {224, 168, 0xb46088baf40ad301ULL, 0xb1d2d74a2f79ea74ULL},
        {336, 168, 0x2aa3289d6944939dULL, 0xfb47abe32a395301ULL},
        {400, 375, 0x58381e947eb2e865ULL, 0x5581cd9efaa86b82ULL},
        {512, 448, 0x846c0f4f473e37beULL, 0xe51df48e53d9b694ULL},
        {512, 480, 0xdc78c21c3c3eab2eULL, 0xd3a834f3822bb744ULL},
        {543, 509, 0xaaff0496c0d90b9cULL, 0xe1ca49750b15e9a2ULL},
        {552, 527, 0x7478bf5aecb5886dULL, 0x5f1c29e96a4467a2ULL},
        {576, 480, 0xed6c9b6bfe9eef01ULL, 0x46107fe01a6a47e7ULL},
        {576, 540, 0x584d602889c45f76ULL, 0xe8818127e62441e8ULL},
        {592, 296, 0x79c3b69edfda45c5ULL, 0x9811240fcae84f68ULL},
        {640, 320, 0x037bc93e710bfd32ULL, 0x5a125ca611a7d171ULL},
        {640, 600, 0x2602a8625ab1abbeULL, 0x7d5f6d373f0d8fb1ULL},
        {1024, 512, 0x95ba06e6aaad3625ULL, 0x7a01a00a38e283ddULL},
        {1024, 552, 0x64a7f174542713b4ULL, 0xb48665a0a9d22381ULL},
        {2048, 1024, 0x6b2bef3b292ae0e6ULL, 0x7f0b62ef651d0109ULL},
        {2052, 1026, 0xc62e578101c9fa55ULL, 0x82ee640b59a04ee9ULL},
        {4096, 2048, 0x562a1294ba8d0a52ULL, 0x88589131049c09c4ULL},
        {8192, 4096, 0x464a493c3caca3deULL, 0xc9962db3398acf45ULL},
        {16384, 8192, 0xdc3da6c6781a52c7ULL, 0x0f471f7beb45ae5aULL},
        {32768, 16384, 0xfcfd91c0b1904288ULL, 0xee54ba4bc11bd75aULL},
        {65536, 32768, 0xac8a700532203ab0ULL, 0x93a1a4864a4e5688ULL},
        {2049, 1921, 0xc827dc4a480c5315ULL, 0x3c69faae383c4acdULL},
        {2056, 1927, 0x9f41ecaa57f35d89ULL, 0xdbcf66ae4c2881e3ULL},
        {16384, 4096, 0xa9a4006282610b16ULL, 0xdd895e22e64e39fdULL},
        {16384, 12288, 0x6399dd699ee8965fULL, 0xfc6f6bbc76a673f3ULL},
        {2057, 1928, 0x2f7daf5ccaad0a06ULL, 0xfdd8335eb61c6762ULL},
        {2528, 2449, 0x2f06d06bc2e2771eULL, 0xc1f3618ca658b1c1ULL},
        {2560, 2480, 0x536bd5fde6d6c173ULL, 0xb7783313ccf61999ULL},
        {3072, 2976, 0x4ea7a10e4f0c69b1ULL, 0x6ba4389bd3848aefULL},
        {4096, 3840, 0xcd2622037b2b73b2ULL, 0x68233326763884a0ULL},
        {4096, 3968, 0x1301853033440efaULL, 0x63ec05c5d04b66dcULL},
        {4096, 4032, 0xa7b32b8558c36066ULL, 0xc415b4d743dbcdbeULL},
        {4096, 4080, 0x129fed578847e68fULL, 0xa7a507e2582af994ULL},
        {4096, 4095, 0x4b8b6e76b00c22ebULL, 0x65011378fe35ba65ULL},
        {4097, 3970, 0xae2aeb78f7321a6bULL, 0xce206b5a6d542025ULL},
        {5152, 5072, 0x0d9cca9daab1e31fULL, 0x48f372bcc6856a92ULL},
        {5153, 5073, 0xe2eef8f951105e47ULL, 0x1ad000b9574e0f40ULL},
        {6112, 6017, 0x6cda1d7e1da5bf3cULL, 0x8431b271ea8b27c7ULL},
        {6143, 5951, 0x3f54b3050949e6d8ULL, 0x7331b086c9baa779ULL},
        {6144, 5952, 0x9a4f7ec4d96c3253ULL, 0xfba894994b06e3fdULL},
        {8192, 7680, 0xc0c85fc2945930c8ULL, 0x604b4a61a7881557ULL},
        {8192, 7936, 0xd308e8c160b62303ULL, 0xc05c0fa4d210ba79ULL},
        {8192, 8064, 0xcca6379ff088b51aULL, 0x51b3b6fb5dd29675ULL},
        {8320, 8192, 0x7718ceb2383adc7fULL, 0xf5c1c7610767e50fULL},
        {8321, 8193, 0x569f844385877e73ULL, 0x883d2505f8c9d876ULL},
        {16384, 16128, 0x10beac1925c77583ULL, 0xf2950f7903de5086ULL},
        {32768, 30720, 0x74c73a85ff9ad22aULL, 0x64216f93d46a3e51ULL},
        {65536, 61440, 0x3b64c9268481cebbULL, 0x938dda858c960f87ULL},
        {65536, 63488, 0x698e6ca9e6382493ULL, 0xc802d457ee0d1389ULL},
        {65536, 65393, 0xeb7e05fad46466ecULL, 0x53231c18f4fb2d30ULL},
        {65536, 65408, 0x846139d2a8fadc03ULL, 0x799efa9c4de22c83ULL},
        {65536, 65520, 0xab3a6e35eba6b422ULL, 0xa091d560aef859dfULL},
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
        recovery(4096, 3968, -1);
        recovery(4096, 4032, -1);
        recovery(4096, 4080, -1);
        recovery(8192, 7680, -1);
    }
    shape(0, 0, false);
    shape(65537, 10, false);
    shape(23, 24, false);
    for (int n : {4, 10, 16, 24})
        shape(n, n / 2, BOBCAT_ENABLE_REGIME_SHORT);
    shape(32, 22, BOBCAT_ENABLE_REGIME_SHORT);
    for (int n : {66, 67, 96})
        shape(n, 2, BOBCAT_ENABLE_REGIME_SHORT);
    shape(68, 3, BOBCAT_ENABLE_REGIME_SHORT);
    shape(96, 90, BOBCAT_ENABLE_REGIME_SHORT);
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
    shape(16384, 4096, BOBCAT_ENABLE_REGIME_LDPC);
    shape(16384, 12288, BOBCAT_ENABLE_REGIME_LDPC);
    if (BOBCAT_ENABLE_REGIME_TBCC)
        CHECK(bobcat_wire_fingerprint(224, 104) != bobcat_wire_fingerprint(224, 142));
}
