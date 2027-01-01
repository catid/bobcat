// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat.h>
#include "../../src/fec/detail/fec_platform.hpp"
#include "../../src/fec/detail/fec_wire_v2.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using Byte = uint8_t;
using Word = uint64_t;
int bytes(int n) {
    return (n + 7) / 8;
}
int words(int n) {
    return (n + 63) / 64;
}
int get(const Byte *p, int i) {
    return p[i / 8] >> (i % 8) & 1;
}
void flip(Byte *p, int i) {
    p[i / 8] ^= 1 << (i % 8);
}
#include "../../src/fec/detail/fec_high_rate_wire.hpp"

#define CHECK(ok)                                                                                            \
    do {                                                                                                     \
        if (!(ok)) {                                                                                         \
            std::fprintf(stderr, "line %d failed %s\n", __LINE__, #ok);                                      \
            std::abort();                                                                                    \
        }                                                                                                    \
    } while (0)

alignas(64) Byte plan[64], full[524288], small[32768], greedy[8192];
Byte message[8192], wire[8192], copy[8192], output[8192], mask[8192];
int8_t q[65536];

void roots() {
    for (int m = 2; m <= 16; ++m) {
        int n = 1 << m;
        int polynomial = n | int(high::BCH(n, n - m).g.lo);
        auto twice = [&](int a) { return a & (n / 2) ? (a << 1) ^ polynomial : a << 1; };
        int a = 1;
        for (int i = 1; i < n; ++i) {
            a = twice(a);
            CHECK((a == 1) == (i == n - 1));
        }
        if (m < 12)
            continue;
        for (int p = m + 1; p < 128; ++p) {
            high::BCH code(n, n - p);
            int t = (p - 1) / m;
            CHECK(code.degree == t * m);
            for (int e = 1; e <= 2 * t; ++e) {
                int value = 1;
                for (int j = code.degree - 1; j >= 0; --j) {
                    for (int b = 0; b < e; ++b)
                        value = twice(value);
                    value ^= code.g.test(j);
                }
                CHECK(value == 0);
            }
        }
    }
}

void matrix(int n, int k) {
    if (high::algebraic(n, k)) {
        high::BCH code(n, k);
        high::Bits rem{};
        for (int i = k - 1; i >= 0; --i) {
            rem = code.advance(rem);
            if (get(message, i))
                rem ^= code.g;
        }
        for (int j = 0; j < code.degree; ++j)
            CHECK(get(wire, k + j) == rem.test(j));
        if (code.p > code.degree) {
            int parity = 0;
            for (int j = 0; j <= k + code.degree; ++j)
                parity ^= get(wire, j);
            CHECK(!parity);
        }
        return;
    }
    high::Matrix g(n, k);
    struct Column {
        uint16_t row[high::Matrix::max_layers];
        bool operator<(const Column &b) const { return std::memcmp(row, b.row, sizeof row) < 0; }
    };
    static Column columns[65536];
    int edges = 0;
    Byte check[4096]{};
    Word single[64]{};
    for (int i = 0; i < n; ++i) {
        int count = 0;
        auto &c = columns[i];
        c = {};
        g.column(i, [&](int r) {
            CHECK(r >= 0 && r < g.p && count < high::Matrix::max_layers);
            c.row[count++] = uint16_t(1 + r);
            check[r] ^= get(wire, i);
        });
        CHECK(count == g.degree(i));
        // Cover all parity columns, both edges of lifted blocks,
        // partial final blocks and random interior lanes.
        if (i >= k || i % g.z == 0 || i % g.z == g.z - 1 || i + 1 == k || high::mix(i) % 13 == 0) {
            for (int a = 0; a < count; ++a) {
                int r = c.row[a] - 1;
                single[r / 64] ^= high::bit(r);
            }
            CHECK(g.locate(single, count) == i);
            memset(single, 0, words(g.p) * sizeof(Word));
        }
        for (int a = 1; a < count; ++a)
            for (int b = a; b && c.row[b - 1] > c.row[b]; --b)
                std::swap(c.row[b - 1], c.row[b]);
        for (int a = 1; a < count; ++a)
            CHECK(c.row[a - 1] < c.row[a]);
        edges += count;
    }
    for (int i = 0; i < g.p; ++i)
        CHECK(!check[i]);
    CHECK(g.edges() == edges);
    // Two rows of one layer cannot belong to one column.
    single[0] = 3;
    CHECK(g.locate(single, 2) < 0);
    single[0] = 0;
    if (k % g.z) {
        // The next position in the last block is shortened out.
        int weight = 0;
        g.block(g.blocks - 1, [&](int r, int turn) {
            int x = g.start(r) + (k % g.z + turn) % g.width(r);
            single[x / 64] ^= high::bit(x);
            ++weight;
        });
        CHECK(g.locate(single, weight) < 0);
    }
    std::sort(columns, columns + n);
    for (int i = 1; i < n; ++i)
        CHECK(columns[i - 1] < columns[i]);
}

struct Audit {
    int calls;
    bool reject;
    Byte seen[64][8192];
} audit;

bool verify(const Byte *m, uint32_t k, void *) {
    CHECK(audit.calls < 64);
    CHECK(!(k % 8) || !(m[k / 8] >> (k % 8)));
    for (int i = 0; i < bytes(k); ++i)
        CHECK(!((message[i] ^ m[i]) & mask[i]));
    for (int j = 0; j < audit.calls; ++j)
        CHECK(std::memcmp(m, audit.seen[j], bytes(k)));
    std::memcpy(audit.seen[audit.calls++], m, bytes(k));
    return !audit.reject && !std::memcmp(m, message, bytes(k));
}

__attribute__((noinline)) void compare_parity(int n, int k) {
    high::BCH code(n, k);
    high::Bits reference{};
    code.data(k, [&](int i, high::Bits col) {
        if (get(message, i))
            reference ^= col;
    });
    auto parity = code.parity(k, message);
    CHECK(reference.lo == parity.lo && reference.hi == parity.hi);
}

// Compare accelerated division with the wire columns. Bytes after the
// last payload bit are deliberately nonzero, as on a hard receive word.
void long_bch() {
    for (int i = 0; i < int(sizeof message); ++i)
        message[i] = Byte(high::mix(i + 57));
    for (int n : {12288, 16384, 16385, 32767, 32768, 32769, 65535, 65536})
        for (int p = 65; p < 128; ++p)
            compare_parity(n, n - p);

    // t=5. Six weak errors and two stronger errors, then a mixture of
    // wrong and correct erasures. Include a cyclic parity coordinate.
    memset(mask, 0, sizeof mask);
    for (int n : {32767, 65536}) {
        int k = n - 84;
        int degree = high::BCH(n, k).degree;
        if (k % 8)
            message[k / 8] &= Byte((1u << (k % 8)) - 1u);
        CHECK(bobcat_encode(n, k, message, wire) == BOBCAT_OK);
        for (int strong : {1, 2}) {
            for (int i = 0; i < n; ++i)
                q[i] = get(wire, i) ? -127 : 127;
            for (int j = 0; j < 6; ++j) {
                int i = j ? 701 * j : k + degree - 1;
                q[i] = get(wire, i) ? 2 : -2;
            }
            if (strong == 1)
                for (int i : {10, 19})
                    q[i] = get(wire, i) ? -1 : 1;
            for (int i = 0; i < strong; ++i)
                q[k - 1 - i] = get(wire, k - 1 - i) ? 36 : -36;
            // Neither the extension nor the last check enters the cyclic syndrome.
            for (int i : {k + degree, n - 1})
                q[i] = get(wire, i) ? 5 : -5;
            for (int cap : {1, 2, 4, 8, 63, 64})
                for (bool reject : {false, true}) {
                    auto opts = bobcat_decode_opts_default();
                    opts.max_verify_calls = cap;
                    opts.verify_cb = verify;
                    audit.calls = 0;
                    audit.reject = reject;
                    memset(output, 0x5a, sizeof output);
                    bobcat_diag_t diag{};
                    auto rc = bobcat_decode_soft(n, k, q, &opts, full, sizeof full, output, &diag);
                    CHECK(audit.calls <= cap && diag.verify_calls == unsigned(audit.calls));
                    if (reject) {
                        CHECK(rc != BOBCAT_OK);
                        for (Byte b : output)
                            CHECK(b == 0x5a);
                    } else {
                        CHECK(rc == BOBCAT_OK && audit.calls == (cap == 1 ? 1 : 2));
                        CHECK(!memcmp(output, message, bytes(k)));
                    }
                }
        }
    }
    // A short algebraic correction can be more expensive than leaving
    // the systematic signs alone. Preserve the sole verification call.
    constexpr int n = 65536, k = 65423;
    for (int cap : {1, 2}) {
        memset(message, 0, sizeof message);
        message[0] = cap == 1 ? 1 : 3;
        CHECK(bobcat_encode(n, k, message, copy) == BOBCAT_OK);
        message[0] = cap == 1 ? 2 : 4;
        CHECK(bobcat_encode(n, k, message, wire) == BOBCAT_OK);
        for (int i = 0; i < n; ++i) {
            bool error = i != 0 && i != k && get(copy, i);
            int mag = error ? 1 : 127;
            q[i] = (get(wire, i) ^ error) ? -mag : mag;
        }
        auto opts = bobcat_decode_opts_default();
        opts.max_verify_calls = cap;
        opts.verify_cb = verify;
        audit.calls = 0;
        audit.reject = false;
        bobcat_diag_t diag{};
        CHECK(bobcat_decode_soft(n, k, q, &opts, full, sizeof full, output, &diag) == BOBCAT_OK);
        CHECK(audit.calls == cap && !memcmp(output, message, bytes(k)));
    }
    memset(message, 0, sizeof message);
}

// Exactly two payloads satisfy the pins. Equal costs must not let the
// rejected first word suppress the only other choice.
void tied_words(int k, int p = 16) {
    int n = k + p;
    memset(q, 0, n);
    memset(message, 0, bytes(k));
    message[0] = 1;
    memset(mask, 0xff, bytes(k));
    mask[0] = 0xfe;
    if (k % 8)
        mask[k / 8] &= Byte((1u << (k % 8)) - 1u);
    for (auto flags : {0u, unsigned(BOBCAT_FLAG_LOW_RAM_32K)})
        for (int stage = high::algebraic(n, k) ? 0 : 3; stage <= 3; ++stage)
            for (int cap : {1, 2, 64})
                for (bool reject : {false, true}) {
                    auto opts = bobcat_decode_opts_default();
                    opts.effort = bobcat_effort_t(stage);
                    opts.known_mask = mask;
                    opts.known_bits = message;
                    opts.verify_cb = verify;
                    opts.max_verify_calls = cap;
                    opts.flags = flags;
                    auto work = flags ? small : full;
                    auto need = flags ? sizeof small : sizeof full;
                    audit.reject = reject;
                    audit.calls = 0;
                    memset(output, 0xa7, sizeof output);
                    bobcat_diag_t diag{};
                    auto rc = bobcat_decode_soft(n, k, q, &opts, work, need, output, &diag);
                    CHECK(audit.calls == (cap == 1 ? 1 : 2));
                    CHECK(diag.verify_calls == unsigned(audit.calls));
                    CHECK(audit.seen[0][0] == 0);
                    if (cap > 1)
                        CHECK(audit.seen[1][0] == 1);
                    if (cap > 1 && !reject) {
                        CHECK(rc == BOBCAT_OK);
                        CHECK(!memcmp(output, message, bytes(k)));
                    } else {
                        bool hit = cap == audit.calls;
                        CHECK(rc == (hit ? BOBCAT_ERR_BUDGET_EXHAUSTED : BOBCAT_ERR_REJECTED_UNVERIFIED));
                        CHECK(bool(diag.flags_out & BOBCAT_DIAG_FLAG_BUDGET_HIT) == hit);
                        for (Byte b : output)
                            CHECK(b == 0xa7);
                    }
                }
}

// A contradicted pin and two reliability levels exercise both lane
// counts, including the path without information-set re-encoding.
void conditioned(int n, int p, int soft_count) {
    int k = n - p;
    memset(message, 0, bytes(k));
    memset(mask, 0, bytes(k));
    memset(mask + 250, 0xff, 4);
    memset(q, 127, n);
    memset(q, 31, soft_count);
    auto opts = bobcat_decode_opts_default();
    opts.effort = BOBCAT_EFFORT_DEEP;
    opts.max_verify_calls = 64;
    opts.known_mask = mask;
    opts.known_bits = message;
    opts.verify_cb = verify;
    alignas(64) static Byte workspace[64 + sizeof full + 64];
    static Byte expected[64][1024];
    int count = 0;
    for (int pass : {0, 1}) {
        audit.reject = true;
        audit.calls = 0;
        memset(output, 0xe3, sizeof output);
        // Vary only discarded observations by 2048 in total.
        // A fixed position cannot affect the ordering of free bits.
        for (int i = 2000; i < 2032; ++i)
            q[i] = pass ? -64 : 64;
        Byte fill = pass ? 0x37 : 0xd5;
        memset(workspace, fill, sizeof workspace);
        opts.isa = pass ? BOBCAT_ISA_AUTO : BOBCAT_ISA_SCALAR;
        bobcat_diag_t diag{};
        auto rc = bobcat_decode_soft(n, k, q, &opts, workspace + 64, sizeof full, output, &diag);
        CHECK(rc == BOBCAT_ERR_BUDGET_EXHAUSTED || rc == BOBCAT_ERR_REJECTED_UNVERIFIED);
        CHECK(audit.calls > 0 && diag.verify_calls == unsigned(audit.calls));
        for (int i = 0; i < 64; ++i)
            CHECK(workspace[i] == fill && workspace[64 + sizeof full + i] == fill);
        for (Byte v : output)
            CHECK(v == 0xe3);
        if (pass)
            CHECK(count == audit.calls);
        count = audit.calls;
        for (int j = 0; j < count; ++j) {
            if (pass)
                CHECK(!memcmp(expected[j], audit.seen[j], bytes(k)));
            else
                memcpy(expected[j], audit.seen[j], bytes(k));
        }
    }
}

void exercise(int n, int p, bool reject) {
    int k = n - p;
    CHECK(bobcat_plan_bytes(n, k) == sizeof plan);
    CHECK(bobcat_fec_plan_init(n, k, plan, sizeof plan) == BOBCAT_OK);
    for (int j = 0; j < bytes(k); ++j) {
        message[j] = Byte(j * 37 + 5);
        mask[j] = j % 13 == 0 ? 0x21 : 0;
    }
    if (k % 8)
        message[k / 8] &= (1 << (k % 8)) - 1;
    CHECK(bobcat_encode(n, k, message, wire) == BOBCAT_OK);
    memset(copy, 0, bytes(n));
    memcpy(copy, message, bytes(k));
    high::encode(n, k, copy, copy);
    CHECK(!std::memcmp(copy, wire, bytes(n)));
    CHECK(bobcat_encode_with_plan(plan, message, copy) == BOBCAT_OK);
    CHECK(!std::memcmp(copy, wire, bytes(n)));
    for (int i = 0; i < k; ++i)
        CHECK(get(message, i) == get(wire, i));
    CHECK(!(n % 8) || !(wire[n / 8] >> (n % 8)));
    matrix(n, k);
    auto opts = bobcat_decode_opts_default();
    opts.known_mask = mask;
    opts.known_bits = message;
    opts.verify_cb = verify;
    bobcat_diag_t d{};
    for (int i = 0; i < n; ++i)
        q[i] = get(wire, i) ? -128 : 127;
    for (auto flags : {0u, unsigned(BOBCAT_FLAG_LOW_RAM_32K)}) {
        auto work = flags ? small : full;
        opts.flags = flags;
        opts.max_verify_calls = 1;
        size_t need = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
        CHECK(need == (flags ? sizeof small : sizeof full));
        audit.reject = false;
        q[0] = get(wire, 0) ? 127 : -127;
        auto check_one = [&](int at) {
            q[at] = get(wire, at) ? 1 : -1;
            audit.calls = 0;
            CHECK(bobcat_decode_soft_with_plan(plan, q, &opts, work, need, output, &d) == BOBCAT_OK);
            CHECK(audit.calls == 1 && d.verify_calls == 1 && !std::memcmp(message, output, bytes(k)));
            q[at] = get(wire, at) ? -128 : 127;
        };
        for (int at : {137, k - 1, k, n - 1})
            check_one(at);
        if (!high::algebraic(n, k)) {
            high::Matrix g(n, k);
            for (int t : {0, 9, 14, 15, 16, p - 8, p - 7, p - 2, p - 1}) {
                CHECK(g.time(g.index(t)) == t);
                check_one(k + g.index(t));
            }
        }
        q[0] = get(wire, 0) ? -128 : 127;
        if (!reject)
            continue;
        audit.calls = 0;
        audit.reject = true;
        opts.max_verify_calls = 64;
        for (int i = 0; i < n; ++i)
            q[i] = int8_t((i * 23 + i / 17) % 35 - 17);
        memset(output, 0x5a, sizeof output);
        auto status = bobcat_decode_soft(n, k, q, &opts, work, need, output, &d);
        CHECK(status == BOBCAT_ERR_REJECTED_UNVERIFIED || status == BOBCAT_ERR_BUDGET_EXHAUSTED);
        CHECK(audit.calls > 0 && int(d.verify_calls) == audit.calls);
        for (Byte b : output)
            CHECK(b == 0x5a);
        for (int i = 0; i < n; ++i)
            q[i] = get(wire, i) ? -128 : 127;
    }
    q[0] = 0;
    opts.flags = BOBCAT_FLAG_GREEDY_ONLY;
    audit.calls = 0;
    CHECK(bobcat_decode_soft(n, k, q, &opts, greedy, sizeof greedy, output, &d) != BOBCAT_OK);
    CHECK(!audit.calls && !d.verify_calls);
}
// A unique graph column can explain a single high-confidence error even
// when its cost exceeds the two weakest samples combined. Keep the full
// verifier prefix in both scratch layouts and append the correction only
// when DEEP still has room after decoding.
void impulse(int n, int k, int pos, bool check_trace = false) {
    static int16_t q8[65536];
    for (int i = 0; i < bytes(k); ++i)
        message[i] = Byte(0x5a ^ (i * 13));
    if (k % 8)
        message[k / 8] &= Byte((1u << (k % 8)) - 1u);
    CHECK(bobcat_encode(n, k, message, wire) == BOBCAT_OK);
    memset(mask, 0, bytes(k));
    for (int i = 0; i < n; ++i) {
        int level = i == pos ? -127 : 40;
        q[i] = int8_t(get(wire, i) ? -level : level);
        q8[i] = int16_t(16 * q[i]);
    }
    auto opts = bobcat_decode_opts_default();
    opts.verify_cb = verify;
    for (unsigned flags : {0u, BOBCAT_FLAG_LOW_RAM_32K}) {
        opts.flags = flags;
        auto data = flags ? small : full;
        auto size = flags ? sizeof small : sizeof full;
        bobcat_diag_t diag{};
        auto run = [&](bool wide, bool reject, unsigned cap, bobcat_effort_t effort) {
            audit.calls = 0;
            audit.reject = reject;
            opts.max_verify_calls = cap;
            opts.effort = effort;
            memset(output, 0xa5, sizeof output);
            auto rc = wide ? bobcat_decode_soft_q8(n, k, q8, &opts, data, size, output, &diag)
                           : bobcat_decode_soft(n, k, q, &opts, data, size, output, &diag);
            CHECK(diag.verify_calls == unsigned(audit.calls) && diag.verify_calls <= cap);
            if (reject) {
                CHECK(rc == BOBCAT_ERR_REJECTED_UNVERIFIED || rc == BOBCAT_ERR_BUDGET_EXHAUSTED);
                for (auto b : output)
                    CHECK(b == 0xa5);
            } else {
                CHECK(rc == BOBCAT_OK && !memcmp(output, message, bytes(k)));
            }
        };
        for (bool wide : {false, true}) {
            run(wide, false, 64, BOBCAT_EFFORT_DEEP);
            if (check_trace && !flags && !wide)
                CHECK(diag.effort_used == BOBCAT_EFFORT_DEEP);
        }
        if (check_trace) {
            static Byte reference[64][8192];
            run(false, true, 64, BOBCAT_EFFORT_DEEP);
            int count = audit.calls;
            if (!flags)
                CHECK(count > 0 && !memcmp(audit.seen[count - 1], message, bytes(k)));
            for (int i = 0; i < count; ++i)
                memcpy(reference[i], audit.seen[i], bytes(k));
            for (unsigned cap : {2u, 5u, 64u}) {
                int previous = 0;
                for (int e = 0; e <= 3; ++e) {
                    run(false, true, cap, bobcat_effort_t(e));
                    CHECK(audit.calls >= previous && audit.calls <= count);
                    if (!flags && e == BOBCAT_EFFORT_BALANCED)
                        CHECK(audit.calls < count);
                    for (int i = 0; i < audit.calls; ++i)
                        CHECK(!memcmp(reference[i], audit.seen[i], bytes(k)));
                    previous = audit.calls;
                }
            }
        }
    }
}

// A saturated error can be less likely than two weak observations,
// yet the single column can match the syndrome exactly. Put it outside
// every short reliability window. Also exercise the last data column
// when its primitive register wraps onto the first parity column.
void saturated(int n, int p, bool repeated = false) {
    int k = n - p;
    for (int i = 0; i < bytes(k); ++i)
        message[i] = Byte(high::mix(23u + i));
    if (k % 8)
        message[k / 8] &= Byte((1u << (k % 8)) - 1u);
    CHECK(bobcat_encode(n, k, message, wire) == BOBCAT_OK);
    memset(mask, 0, bytes(k));
    mask[0] = 1;
    for (int i = 0; i < n; ++i) {
        int magnitude = i == 1 ? 32 : i == 2 ? 48 : i < 1300 ? 96 : 127;
        q[i] = int8_t(get(wire, i) ? -magnitude : magnitude);
    }
    q[0] = get(wire, 0) ? 127 : -128;
    q[k - 1] = get(wire, k - 1) ? 127 : -128;
    if (repeated)
        q[k] = get(wire, k) ? -64 : 64;
    auto opts = bobcat_decode_opts_default();
    opts.known_bits = message;
    opts.known_mask = mask;
    opts.verify_cb = verify;
    for (auto flags : {0u, unsigned(BOBCAT_FLAG_LOW_RAM_32K)})
        for (int cap : {1, 2, 64}) {
            if (cap == 1 && repeated)
                continue;
            opts.flags = flags;
            opts.max_verify_calls = cap;
            audit.calls = 0;
            audit.reject = false;
            bobcat_diag_t d{};
            auto rc = bobcat_decode_soft(n, k, q, &opts, flags ? small : full,
                                         flags ? sizeof small : sizeof full, output, &d);
            CHECK(rc == BOBCAT_OK && !std::memcmp(output, message, bytes(k)));
            CHECK(audit.calls == (cap == 1 ? 1 : 2) && int(d.verify_calls) == audit.calls);
        }
    opts.flags = BOBCAT_FLAG_GREEDY_ONLY;
    audit.calls = 0;
    bobcat_diag_t d{};
    CHECK(bobcat_decode_soft(n, k, q, &opts, greedy, sizeof greedy, output, &d) != BOBCAT_OK);
    CHECK(!audit.calls && !d.verify_calls);
}

// In a full register the syndrome for two inexpensive discrepancies
// can also describe a much more expensive single change. Keep the last
// call for the best complete word after a systematic rejection.
void weak_pair() {
    constexpr int n = 65536, k = n - 16;
    memset(q, 127, n);
    q[1] = q[2] = -1;
    memset(message, 0, bytes(k));
    memset(mask, 0, bytes(k));
    auto opts = bobcat_decode_opts_default();
    opts.verify_cb = verify;
    for (auto flags : {0u, unsigned(BOBCAT_FLAG_LOW_RAM_32K)})
        for (int cap : {1, 2, 64}) {
            opts.flags = flags;
            opts.max_verify_calls = cap;
            audit.calls = 0;
            audit.reject = false;
            bobcat_diag_t d{};
            auto rc = bobcat_decode_soft(n, k, q, &opts, flags ? small : full,
                                         flags ? sizeof small : sizeof full, output, &d);
            CHECK(rc == BOBCAT_OK && !std::memcmp(output, message, bytes(k)));
            CHECK(audit.calls <= cap && int(d.verify_calls) == audit.calls);
        }
}

// Process the same unreliable frame twice with different scratch bytes
// and independently selected implementations. Include negative saturation,
// shortened rotations, nonzero pins and the largest streaming banks.
void replay(int n, int p, bool low, bool pins) {
    int k = n - p;
    auto opts = bobcat_decode_opts_default();
    opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
    if (low)
        opts.flags |= BOBCAT_FLAG_LOW_RAM_32K;
    Byte *work = low ? small : full;
    size_t need = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
    CHECK(need == (low ? sizeof small : sizeof full));
    for (int i = 0; i < n; ++i) {
        int v = int(high::mix(i + n * 31u) % 53) - 26;
        q[i] = i % 101 ? int8_t(v) : -128;
    }
    if (pins) {
        for (int j = 0; j < bytes(k); ++j) {
            mask[j] = j % 5 ? 0 : 0x83;
            message[j] = Byte(j * 157 + 17);
        }
        if (k % 8)
            mask[k / 8] &= Byte((1u << (k % 8)) - 1u);
        opts.known_mask = mask;
        opts.known_bits = message;
    }
    for (int pass = 0; pass < 2; ++pass) {
        opts.isa = pass ? BOBCAT_ISA_AUTO : BOBCAT_ISA_SCALAR;
        std::memset(work, pass ? 0x91 : 0x6e, need);
        std::memset(output, 0xd5, sizeof output);
        bobcat_diag_t d{};
        CHECK(bobcat_decode_soft(n, k, q, &opts, work, need, output, &d) == BOBCAT_OK);
        CHECK(!d.verify_calls && (d.flags_out & BOBCAT_DIAG_FLAG_UNVERIFIED_BEST));
        CHECK(!(k % 8) || !(output[k / 8] >> (k % 8)));
        for (int i = bytes(k); i < int(sizeof output); ++i)
            CHECK(output[i] == 0xd5);
        if (pins)
            for (int i = 0; i < bytes(k); ++i)
                CHECK(!((output[i] ^ message[i]) & mask[i]));
        if (pass)
            CHECK(!std::memcmp(output, copy, bytes(k)));
        else
            std::memcpy(copy, output, bytes(k));
    }
}

// Compare every proposed payload, including dense ties and partially
// filled last bytes. Run through exhaustion with opposite scratch fills.
void sequence(int n, int p, bool low, bool pins, bool strong = false) {
    int k = n - p;
    auto opts = bobcat_decode_opts_default();
    opts.effort = BOBCAT_EFFORT_DEEP;
    opts.flags = low ? unsigned(BOBCAT_FLAG_LOW_RAM_32K) : 0u;
    opts.verify_cb = verify;
    opts.max_verify_calls = 64;
    memset(message, 0, bytes(k));
    memset(mask, 0, bytes(k));
    if (pins) {
        for (int i = 1; i < k; i += 13) {
            flip(mask, i);
            if (i % 2)
                flip(message, i);
        }
        opts.known_mask = mask;
        opts.known_bits = message;
    }
    for (int i = 0; i < n; i++) {
        unsigned v = high::mix(7919u * i + uint32_t(n * 31 + p));
        q[i] = i % 47 ? int8_t(int(v % 19) - 9) : int8_t(v % 2 ? -128 : 127);
        if (strong)
            q[i] = int8_t((v & 1 ? 1 : -1) * (60 + int((v >> 8) % 41)));
    }
    alignas(64) static Byte data[64 + sizeof full + 64];
    static Byte saved[64][8192];
    int count = 0;
    size_t size = low ? sizeof small : sizeof full;
    for (int pass : {0, 1}) {
        audit.calls = 0;
        audit.reject = true;
        auto mark = Byte(pass ? 0x73 : 0xb9);
        memset(output, mark, sizeof output);
        memset(data, mark, size + 128);
        opts.isa = pass ? BOBCAT_ISA_AUTO : BOBCAT_ISA_SCALAR;
        bobcat_diag_t d{};
        auto rc = bobcat_decode_soft(n, k, q, &opts, data + 64, size, output, &d);
        CHECK(rc == BOBCAT_ERR_BUDGET_EXHAUSTED || rc == BOBCAT_ERR_REJECTED_UNVERIFIED);
        CHECK(audit.calls > 0 && int(d.verify_calls) == audit.calls);
        if (pass)
            CHECK(count == audit.calls);
        count = audit.calls;
        for (int i = 0; i < count; ++i) {
            if (pass)
                CHECK(!memcmp(saved[i], audit.seen[i], bytes(k)));
            else
                memcpy(saved[i], audit.seen[i], bytes(k));
        }
        for (int i = 0; i < 64; ++i)
            CHECK(data[i] == mark && data[64 + size + i] == mark);
        for (Byte b : output)
            CHECK(b == mark);
    }
}

// Project columns onto their 16 layer parities. A simultaneous
// rotation places the final unit in layer 15. In each layout no sum
// of two projected columns equals a third.
void supports(int n, int p) {
    high::Matrix g(n, n - p);
    static bool present[65536];
    memset(present, 0, sizeof present);
    uint32_t list[320];
    int count = 0;
    auto add = [&](uint32_t m) {
        CHECK(m && m < 65536 && !present[m] && count < 320);
        list[count++] = m;
        present[m] = true;
    };
    for (int c = 0; c < g.blocks; ++c) {
        int copy;
        auto m = g.layers(c, copy);
        if (!copy)
            add(m);
        else
            CHECK(present[m]);
    }
    CHECK(count == (g.extended() ? 256 : g.lag ? 288 : 192));
    for (int t = 0; t < 16; ++t) {
        uint32_t m = g.lag ? 0x83u : 3u;
        add(((m << t) | (m >> (16 - t))) & 65535);
    }
    if (g.lag)
        for (int t = 9; t < 15; ++t)
            add(3u << t);
    add(1u << 15);
    for (int i = 0; i < count; ++i)
        for (int j = 0; j < i; ++j)
            CHECK(!present[list[i] ^ list[j]]);
}

// A wrong payload bit and a parity disagreement can cancel two
// checks. Exercise both staircase recurrences, the partial byte and
// a streaming layout with no room to save another payload.
void residual(int n, int p, int x, int y) {
    int k = n - p;
    high::Matrix g(n, k);
    int hits = 0;
    g.column(x, [&](int a) { g.column(y, [&](int b) { hits += a == b; }); });
    CHECK(g.degree(x) == 3 && hits == (g.lag ? 2 : 1));
    memset(q, 127, n);
    q[x] = -74;
    q[y] = -76;
    memset(mask, 0, bytes(k));
    memset(message, 0, bytes(k));
    auto opts = bobcat_decode_opts_default();
    opts.effort = BOBCAT_EFFORT_DEEP;
    opts.verify_cb = verify;
    for (int cap : {1, 64})
        for (auto flags : {0u, unsigned(BOBCAT_FLAG_LOW_RAM_32K)}) {
            opts.max_verify_calls = cap;
            opts.flags = flags;
            audit.calls = 0;
            audit.reject = false;
            memset(output, 0x5d, sizeof output);
            bobcat_diag_t d{};
            auto rc = bobcat_decode_soft(n, k, q, &opts, flags ? small : full,
                                         flags ? sizeof small : sizeof full, output, &d);
            CHECK(rc == BOBCAT_OK);
            CHECK(audit.calls > 0 && audit.calls <= cap && int(d.verify_calls) == audit.calls);
            CHECK(!memcmp(output, message, bytes(k)));
        }
}

// A competing weight-six codeword is valid but more expensive than
// the zero word. A single attempt must use the better channel metric.
void competitor() {
    constexpr int n = 2049, k = 1921;
    memset(q, 127, n);
    q[621] = 5;
    q[642] = 28;
    q[661] = 50;
    q[691] = 10;
    q[929] = -4;
    q[1849] = -29;
    q[2041] = -26;
    memset(message, 0, bytes(k));
    memset(mask, 0, bytes(k));
    for (int i : {621, 661, 691, 929, 1849})
        flip(message, i);
    CHECK(bobcat_encode(n, k, message, wire) == BOBCAT_OK);
    int cost = 0, zeros = 0;
    for (int i = 0; i < n; ++i) {
        CHECK(get(wire, i) == (i == 621 || i == 661 || i == 691 || i == 929 || i == 1849 || i == 2041));
        if ((q[i] < 0) != get(wire, i))
            cost += std::abs(int(q[i]));
        if (q[i] < 0)
            zeros -= q[i];
    }
    CHECK(cost == 65 && zeros == 59);
    memset(message, 0, bytes(k));
    for (auto flags : {0u, unsigned(BOBCAT_FLAG_LOW_RAM_32K)})
        for (int cap : {1, 2, 64})
            for (auto isa : {BOBCAT_ISA_SCALAR, BOBCAT_ISA_AUTO}) {
                auto opts = bobcat_decode_opts_default();
                opts.flags = flags;
                opts.effort = BOBCAT_EFFORT_DEEP;
                opts.max_verify_calls = cap;
                opts.isa = isa;
                opts.verify_cb = verify;
                audit.reject = cap == 2;
                audit.calls = 0;
                memset(output, 0x86, sizeof output);
                bobcat_diag_t d{};
                auto rc = bobcat_decode_soft(n, k, q, &opts, flags ? small : full,
                                             flags ? sizeof small : sizeof full, output, &d);
                CHECK(audit.calls > 0 && audit.calls <= cap && int(d.verify_calls) == audit.calls);
                if (cap == 2) {
                    CHECK(rc == BOBCAT_ERR_BUDGET_EXHAUSTED && audit.calls == 2);
                    for (Byte v : output)
                        CHECK(v == 0x86);
                } else {
                    CHECK(rc == BOBCAT_OK);
                    CHECK(!memcmp(message, output, bytes(k)));
                }
            }
}

// A triple can leave a single unsatisfied check even after including
// an error on a parity bit. The parity bit can displace that check by
// one in either direction, or cancel two checks farther away.
void displaced(int n, int k, int x, int y, int z, int extra, int at, bool isolate = false) {
    high::Matrix g(n, k);
    CHECK(!g.lag);
    memset(q, 127, n);
    memset(copy, 0, bytes(n - k));
    for (int i : {x, y, z}) {
        CHECK(g.degree(i) == 3);
        g.column(i, [&](int r) { flip(copy, r); });
        q[i] = -68;
    }
    if (extra >= 0) {
        int i = k + g.index(extra);
        g.column(i, [&](int r) { flip(copy, r); });
        q[i] = -76;
    }
    for (int j = 0; j < n - k; ++j)
        CHECK(get(copy, j) == (j == g.index(at)));
    memset(message, 0, bytes(k));
    memset(mask, 0, bytes(k));
    if (isolate) {
        // Pin all direct neighbors of the displaced check. The three
        // unpinned columns can still be found from its adjacent check.
        for (int i = 0; i < k; ++i)
            g.column(i, [&](int r) {
                if (r == g.index(at))
                    flip(mask, i);
            });
        CHECK(!get(mask, x) && !get(mask, y) && !get(mask, z));
    } else {
        mask[0] = 1;
    }
    for (auto flags : {0u, unsigned(BOBCAT_FLAG_LOW_RAM_32K)})
        for (int cap : {1, 64}) {
            auto opts = bobcat_decode_opts_default();
            opts.flags = flags;
            opts.max_verify_calls = cap;
            opts.effort = BOBCAT_EFFORT_DEEP;
            opts.known_mask = mask;
            opts.known_bits = message;
            opts.verify_cb = verify;
            audit.reject = false;
            audit.calls = 0;
            memset(output, 0x8a, sizeof output);
            bobcat_diag_t d{};
            auto rc = bobcat_decode_soft(n, k, q, &opts, flags ? small : full,
                                         flags ? sizeof small : sizeof full, output, &d);
            CHECK(audit.calls > 0 && audit.calls <= cap && int(d.verify_calls) == audit.calls);
            CHECK(rc == BOBCAT_OK && !memcmp(message, output, bytes(k)));
        }
}

// A reliable sign outside the basis window completes a weight-four
// difference. With a pin on that position, the cheaper word is infeasible.
void four_columns() {
    constexpr int n = 3072, k = 2880;
    for (bool pin : {false, true}) {
        memset(q, 76, n);
        q[1] = 2;
        q[707] = -81;
        q[2514] = 40;
        q[2739] = 5;
        memset(message, 0, bytes(k));
        memset(mask, 0, bytes(k));
        for (int i : {493, 707, 2164, 2514})
            flip(message, i);
        CHECK(bobcat_encode(n, k, message, wire) == BOBCAT_OK);
        for (int i = k; i < n; ++i)
            CHECK(!get(wire, i));
        if (pin)
            flip(mask, 707);
        else
            memset(message, 0, bytes(k));
        for (auto flags : {0u, unsigned(BOBCAT_FLAG_LOW_RAM_32K)})
            for (auto isa : {BOBCAT_ISA_SCALAR, BOBCAT_ISA_AUTO})
                for (bool verify_word : {true, false}) {
                    auto opts = bobcat_decode_opts_default();
                    opts.isa = isa;
                    opts.effort = BOBCAT_EFFORT_DEEP;
                    opts.flags = flags | (verify_word ? 0u : unsigned(BOBCAT_FLAG_ALLOW_UNVERIFIED));
                    opts.verify_cb = verify_word ? verify : nullptr;
                    opts.max_verify_calls = 1;
                    if (pin) {
                        opts.known_mask = mask;
                        opts.known_bits = message;
                    }
                    audit.calls = 0;
                    audit.reject = false;
                    memset(output, 0xa4, sizeof output);
                    bobcat_diag_t diag{};
                    auto rc = bobcat_decode_soft(n, k, q, &opts, flags ? small : full,
                                                 flags ? sizeof small : sizeof full, output, &diag);
                    CHECK(rc == BOBCAT_OK && !memcmp(output, message, bytes(k)));
                    CHECK(audit.calls == int(verify_word) && diag.verify_calls == unsigned(audit.calls));
                }
    }
}

void geometry() {
    namespace v2 = bobcat::fec_detail::v2;
    auto pad = [](int n) { return (n + 7) & ~7; };
    int max_full = 0, max_low = 0;
    int compressed = 0, packed = 0, borrowed = 0, fallback = 0, peg = 0, expanded = 0;
    uint64_t count = 0;
    for (int n = 641; n <= 65536; ++n) {
        const int last = n <= 1024 ? (n + 4) / 5 : n <= 2048 ? n / 8 - 1 : (n + 7) / 16;
        for (int p = int(v2::p_alg(n)); p <= last; ++p) {
            const int k = n - p;
            CHECK(v2::classify(n, k) == v2::Engine::High);
            high::Matrix g(n, k);
            const int bridges = g.blocks - g.hubs - g.triples;
            CHECK(g.hubs > 0 && g.triples >= 0 && bridges >= 0 && g.z > 0);
            CHECK(g.L <= high::Matrix::max_layers && g.start(g.L) == p);
            if (g.peg) {
                ++peg;
                CHECK(!g.expanded && !g.lag);
            } else {
                expanded += g.expanded;
                CHECK(g.L == 16 && g.hub_degree == 13);
                CHECK(g.hubs <= g.period(0) * g.z * g.z);
                if (g.triples)
                    CHECK(g.triples <= g.period(g.hubs) * g.z * g.z);
                if (bridges)
                    CHECK(bridges <= g.period(g.hubs + g.triples) * g.z * g.z);
            }

            // Account for the largest multi-candidate arena and the
            // streaming alternative available for every compact layout.
            const int slots = p > 256 || n > 16384 ? 1 : std::min(64, 32768 / bytes(k));
            const int word = pad(bytes(n)), width = g.width(0);
            const int roomy = word + pad(slots * bytes(k)) + pad(4 * g.links()) + pad(2 * n) +
                              pad(g.edges()) + 8 * width;
            const int tight = word + 2 * pad(3 * p) + (g.blocks + g.L > 1024 ? 2 * pad(p) : 0);
            CHECK(roomy <= int(sizeof full) && tight <= int(sizeof small));
            max_full = std::max(max_full, roomy);
            max_low = std::max(max_low, tight);
            ++count;

            if (n > 8192 || p > 512)
                continue;
            // Packed::run checks the actual layer occupancy. A column
            // contributes at most one entry to any given layer.
            int peak = g.blocks;
            if (g.peg || g.blocks + 2 + g.lag > 394) {
                int rows[high::Matrix::max_layers]{};
                for (int c = 0; c < g.blocks; ++c) {
                    int copy;
                    auto bits = g.layers(c, copy);
                    CHECK((bits >> g.L) == 0 && __builtin_popcount(bits) == g.degree(c * g.z));
                    for (; bits; bits &= bits - 1)
                        ++rows[__builtin_ctz(bits)];
                }
                peak = *std::max_element(rows, rows + g.L);
            }
            const int split = g.hubs * g.z;
            const int lite = pad(2 * split) + pad(n - split) + pad((g.edges() + 1) / 2 + 16);
            const int moving = word + lite > int(sizeof small) ? word : 0;
            const int entries = g.data_links() + (g.L * g.blocks - g.data_links()) / (255 / width);
            const int exact = 2 * n + pad(g.edges()) + 8 * width + pad(entries);
            const int available = int(sizeof small) - word + moving;
            const bool precise = n <= 5120 && p <= 256 && exact <= available;
            if (peak + 2 + g.lag > 394 || (!precise && lite > available)) {
                ++fallback;
                continue;
            }
            const int budget = n <= 6144 ? 28 : moving ? 48 : 64;
            CHECK(pad(bytes(k)) + moving + pad(4 * budget) + pad(4 * (budget + 2)) <= 4096);
            compressed += precise;
            packed += !precise;
            borrowed += moving != 0;
        }
    }
    std::printf("%llu High layouts (%d PEG, %d expanded), peak %d layered and %d streaming bytes, "
                "%d compressed, %d packed, %d borrowed, %d fallback\n",
                static_cast<unsigned long long>(count), peg, expanded, max_full, max_low,
                compressed, packed, borrowed, fallback);
    CHECK(count == 127813850 && peg == 6 && expanded && compressed && packed && borrowed);
}
} // namespace

int main(int argc, char **argv) {
    if (argc == 2 && !std::strcmp(argv[1], "--all"))
        geometry();
    roots();
    long_bch();
    supports(6144, 96);
    supports(65536, 128);
    supports(8192, 256);
    for (int p : {16, 64, 65, 127})
        saturated(8193, p);
    saturated(65536, 16, true);
    saturated(65536, 64);
    impulse(6144, 5952, 1234);
    impulse(16384, 16256, 8128);
    impulse(57344, 57232, 26565);
    impulse(65535, 65343, 10209);
    impulse(65536, 65424, 4089, true);
    weak_pair();
    competitor();
    four_columns();
    for (int shift : {-1, 0, 1})
        displaced(65536, 63488, 15356, 37885, 40401, shift < 0 ? 557 : shift > 0 ? 558 : -1, 558 + shift);
    displaced(65536, 63488, 15356, 37885, 40401, 557, 557, true);
    displaced(65536, 63488, 15356, 37885, 40401, 558, 559, true);
    displaced(32768, 31744, 19344, 24606, 26172, 598, 725);
    displaced(65536, 61440, 19830, 23413, 31660, 2544, 125);
    residual(8192, 512, 7674, 7717);
    residual(16384, 512, 3407, 16113);
    residual(4099, 255, 945, 3943);
    residual(4096, 256, 1024, 4000);
    residual(65535, 3328, 22672, 63234);
    for (int p : {16, 24, 25, 32, 33, 48, 49, 63, 64, 65, 95, 96, 97, 127, 128, 129, 191, 255, 256}) {
        sequence(4097, p, true, false);
        sequence(4097, p, false, true);
    }
    sequence(2120, 120, true, false);
    for (int p : {79, 80, 95, 96, 111, 112, 127}) {
        int n = 64 * p + 32;
        exercise(n, p, true);
        exercise(n + 1, p, false);
        sequence(n, p, true, false);
    }
    saturated(4096, 64);
    for (int n : {8320, 8321})
        exercise(n, 128, true);
    for (int p : {191, 192})
        exercise(6144, p, true);
    // Compare the entire verification stream across both sizes of
    // retained basis, including partial final pivot words.
    for (int p : {127, 128, 129, 255, 256})
        sequence(4096, p, false, false, true);
    sequence(4096, 64, true, true);
    sequence(4096, 64, true, false, true);
    sequence(8193, 127, false, true, true);
    sequence(65536, 16, true, false, true);
    sequence(6144, 96, true, true);
    sequence(65536, 127, true, true);
    // Exercise the eight-plane sign permutation, the clipped tie at
    // logical bit zero and every rejection through the verifier cap.
    for (int n : {4096, 8192, 16384, 32768, 65536}) {
        sequence(n, 1, false, false);
        memset(q, 127, n);
        q[0] = -128;
        auto opts = bobcat_decode_opts_default();
        opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
        opts.max_verify_calls = 1;
        CHECK(bobcat_decode_soft(n, n - 1, q, &opts, greedy, sizeof greedy, output, nullptr) == BOBCAT_OK);
        for (int j = 0; j < n / 8; ++j)
            CHECK(!output[j]);
        // A clipped negative at logical one still ties with logical zero.
        const int stride = int((618034ULL * n) / 1000000ULL) | 1;
        q[0] = 127;
        q[stride] = -128;
        CHECK(bobcat_decode_soft(n, n - 1, q, &opts, greedy, sizeof greedy, output, nullptr) == BOBCAT_OK);
        CHECK(output[0] == 3);
        for (int j = 1; j < n / 8; ++j)
            CHECK(!output[j]);
    }
    for (int p : {2, 3, 4, 65, 80, 96, 97, 127})
        sequence(12289, p, false, false);
    sequence(16383, 65, false, false, true);
    sequence(16384, 80, false, false);
    // Uncached two-word feedback below, at and above the word boundary.
    sequence(16385, 65, false, false);
    sequence(32769, 65, true, false);
    sequence(32769, 81, false, false);
    sequence(32767, 192, false, false);
    sequence(65535, 64, false, false);
    sequence(8192, 128, true, false);
    sequence(8192, 224, true, false);
    for (int i = 0; i < 8; ++i)
        sequence(16384 - i, 256 + i, true, false);
    for (int p : {256, 257, 640, 641})
        sequence(12289, p, false, false);
    for (int n : {16384, 16385, 18432, 18433})
        sequence(n, 512, false, false);
    tied_words(4080);
    tied_words(4081);
    tied_words(3968, 128);
    tied_words(3840, 256);
    conditioned(4096, 128, 500);
    conditioned(4096, 128, 1500);
    conditioned(8192, 512, 500);
    for (int p : {2, 11, 12, 13, 16, 32, 48, 63, 64, 65, 96, 126, 127, 128, 129, 153, 255, 256})
        exercise(4096, p, p == 16 || p == 127 || p == 128 || p == 256);
    for(int p : {64,128,256}) exercise(4097,p,true);
    for (int p : {16, 17, 64, 127, 128, 129, 255, 353, 512, 1024, 2048, 4096})
        exercise(65536, p, p == 127 || p == 128 || p == 353 || p == 4096);
    for (int i = 0; i < 16; ++i)
        exercise(4097 + i, 144 + i, i == 3);
    exercise(2049, 128, true);
    exercise(2057, 129, true);
    exercise(8192, 256, true);
    exercise(8192, 512, true);
    for (int p : {496, 497, 511, 512, 513, 527})
        exercise(8481, p, true);
    for (int n : {2049, 4096, 4097, 8192, 16384, 65536}) {
        int p = n / 16;
        replay(n, p, true, false);
        replay(n, n / 32, true, true);
        replay(n, n / 32, false, false);
    }
    for (int p : {128, 129, 192, 224, 241, 255, 256})
        replay(4098, p, true, false);
    replay(4476, 128, true, false);
    replay(4480, 128, true, true);
    replay(5119, 255, true, false);
    replay(5121, 256, true, true);
    for (int p : {256, 257, 271, 272, 480, 496, 497, 511})
        replay(8191, p, true, false);
    for (int p : {128, 129, 153, 201, 223, 224, 239, 240, 255, 256, 257, 272, 640, 641})
        replay(p > 512 ? 16384 : 8192, p, true, false);
    for (int i = 0; i < 8; ++i)
        replay(32761 + i, 512 + i, true, false);
    replay(16385, 512, true, false);
    replay(65535, 4095, true, true);
    replay(65536, 127, true, false);
    std::puts("High-rate roots, columns, parity, pins, budgets and rejected outputs passed");
}
