// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat.h>
#include <cstdio>
#include <iterator>

#ifndef BOBCAT_MAX_BLOCK
#define BOBCAT_MAX_BLOCK 65536
#endif
#include "../../src/fec/detail/fec_wire_v2.hpp"
#include "../../src/fec/detail/fec_platform.hpp"

namespace {
#include "../../src/fec/detail/fec_ldpc_wire.hpp"

namespace ldpc {
#include "../../src/fec/detail/fec_rate_basis.inl"
} // namespace ldpc

using namespace ldpc;
using namespace ldpc::rates;

#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::fprintf(stderr, "line %d failed %s\n", __LINE__, #x);                                      \
            std::abort();                                                                                    \
        }                                                                                                    \
    } while (0)

// Check triangular solves against the input equations, including the
// constant column on both sides of a word boundary. The cost oracle
// sums all changed coordinates, independently of the dependency masks.
void substitutions(int size, int remaining) {
    static Word original[1536 * 25], matrix[1536 * 25], initial[25], solution[25], row[25], check[25];
    static int delta[1538];
    int stride = words(size + 1);
    auto free_bit = [&](int i) { return (i + 1) * remaining / size != i * remaining / size; };
    auto observation = [](int i) { return (i * 283 + 5) % 509 - 254; };
    std::fill_n(original, size * stride, 0);
    for (int j = 0; j < stride; ++j)
        initial[j] = UINT64_C(0x391ecb5b95cfa25e) * (j + 1);
    for (int i = 0; i < size; ++i) {
        if (free_bit(i))
            continue;
        auto set = [&](int j) { original[i * stride + j / 64] |= Word(1) << (j % 64); };
        set(i);
        for (int step : {1, 5, 17, 63, 129})
            if (i + step < size)
                set(i + step);
        if (i % 3)
            set(size);
    }
    std::copy_n(original, size * stride, matrix);
    Completion basis{size, stride, remaining, matrix, initial, solution, row};
    auto verify = [&](unsigned trial, int choice) {
        int count = 0, cost = 0;
        std::fill_n(check, stride, 0);
        check[size / 64] = Word(1) << (size % 64);
        for (int i = 0; i < size; ++i) {
            int v = basis.value(i, choice);
            if (free_bit(i)) {
                int bit = int(initial[i / 64] >> (i % 64)) & 1;
                if (count < 3)
                    bit ^= (trial >> count) & 1;
                ++count;
                CHECK(v == (bit ^ (count == choice)));
            }
            check[i / 64] |= Word(v) << (i % 64);
            cost += v * observation(i);
        }
        CHECK(count == remaining);
        for (int i = 0; i < size; ++i) {
            Word v = 0;
            for (int j = 0; j < stride; ++j)
                v ^= original[i * stride + j] & check[j];
            CHECK(!__builtin_parityll(v));
        }
        return cost;
    };
    for (unsigned t = 0; t < (1u << std::min(remaining, 3)); ++t) {
        basis.substitute(t, false);
        verify(t, 0);
    }
    CHECK(std::equal(original, original + size * stride, matrix));
    delta[remaining + 1] = 321;
    basis.substitute(0, true);
    basis.score(delta, observation);
    int start = verify(0, 0);
    CHECK(delta[0] == 0 && delta[remaining + 1] == 321);
    for (int i = 1; i <= remaining; ++i)
        CHECK(verify(0, i) - start == delta[i]);
}

static Byte message[max_bits / 8], word[max_bits / 8], actual[max_bits / 8];
static int seen[2 * max_bits], stamp;

// All lifted checks of a row are translates. Starting at lane zero,
// require that every non-reversing path of length 1..3 reaches a
// distinct vertex. A repeated vertex would close a walk of length 4 or 6.
void girth(const Base &b, int z, const Layout &p) {
    int head[max_columns]{}, next[max_edges], row[max_edges];
    for (int r = 0; r < b.rows(); ++r) {
        CHECK(b.start[r] + 3 <= b.start[r + 1]);
        CHECK(b.start[r + 1] - b.start[r] <= max_degree);
        for (int j = b.start[r]; j < b.start[r + 1]; ++j) {
            int c = b.edge[j].col;
            CHECK(c < b.cols() && p.rotation[j] < z);
            CHECK(!head[c] || row[head[c] - 1] != r);
            row[j] = r;
            next[j] = head[c];
            head[c] = j + 1;
        }
    }
    for (int c = 0; c < b.cols(); ++c) {
        CHECK(head[c]);
        int d = 0;
        for (int e = head[c] - 1; e >= 0; e = next[e] - 1)
            ++d;
        CHECK(c >= b.K || d * 512 < 12000);
        if (c >= b.K + b.P - b.E && c < b.K + b.P) {
            int e = head[c] - 1;
            CHECK(d == 1 && row[e] == c - b.K + b.H && p.rotation[e] == 0);
        }
    }
    auto visit = [](int v) {
        CHECK(v >= 0 && v < 2 * max_bits && seen[v] != stamp);
        seen[v] = stamp;
    };
    for (int r = 0; r < b.rows(); ++r) {
        ++stamp;
        for (int j = b.start[r]; j < b.start[r + 1]; ++j) {
            int c = b.edge[j].col;
            visit(c * z + p.rotation[j]);
            for (int e = head[c] - 1; e >= 0; e = next[e] - 1) {
                if (e == j)
                    continue;
                int q = row[e], lane = (p.rotation[j] + z - p.rotation[e]) % z;
                visit(max_bits + q * z + lane);
                // Short lifts and the new half-rate and bridge graphs
                // exclude 4-cycles. Retain the girth-8 requirement on
                // all original graph/lift combinations.
                if (z < 64 || &b == &half_16 || &b == &half_kplus2 || &b == &bridge_9_17)
                    continue;
                for (int l = b.start[q]; l < b.start[q + 1]; ++l)
                    if (l != e)
                        visit(b.edge[l].col * z + (lane + p.rotation[l]) % z);
            }
        }
    }
}

// Recover each untransmitted column from one incident row of the
// transmitted word. This calculation uses individual bits and never
// evaluates the encoder's polynomial inverse or its rotation kernel.
void syndrome(const Base &b, int z, const Layout &p) {
    const int root = b.K + b.P;
    std::memset(word + root * z / 8, 0, b.H * z / 8);
    auto check = [&](int row, int lane, int skip) {
        int s = 0;
        for (int j = b.start[row]; j < b.start[row + 1]; ++j) {
            int c = b.edge[j].col;
            if (c != skip)
                s ^= get(word, c * z + (lane + p.rotation[j]) % z);
        }
        return s;
    };
    auto recover = [&](int row, int c) {
        int j = b.start[row];
        while (j < b.start[row + 1] && b.edge[j].col != c)
            ++j;
        CHECK(j < b.start[row + 1]);
        for (int l = 0; l < z; ++l)
            if (check(row, l, c))
                flip(word, c * z + (l + p.rotation[j]) % z);
    };
    for (int i = 1; i < b.H; ++i)
        recover(b.P - b.E + i, root + i);
    int r = 0;
    for (; r < b.rows(); ++r) {
        int j = b.start[r];
        while (j < b.start[r + 1] && b.edge[j].col != root)
            ++j;
        if (j < b.start[r + 1])
            break;
    }
    CHECK(r < b.rows());
    recover(r, root);
    for (r = 0; r < b.rows(); ++r)
        for (int l = 0; l < z; ++l)
            CHECK(!check(r, l, -1));
}

void verify_lift(const Match &m, int n, int k) {
    const auto &b = *m.base;
    int z = m.z;
    int offset = (bytes(std::min(b.K * z, 65536)) + 63) & ~63;
    int sum = (b.size() + 3 * b.cols()) * z + 64 * b.cols() + 64 * max_degree;
    CHECK(offset + sum <= int(BOBCAT_SCRATCH_MAX_DEFAULT_BYTES));
    int nibbles = b.size() * (z / m.parts) + (m.parts == 1 ? 0 : z * m.shared_count());
    CHECK(b.size() <= max_edges && b.cols() <= max_columns);
    CHECK(b.rows() * z <= max_checks && b.K * z <= 8 * local_bytes);
    int extra = std::max(0, b.cols() * z / 8 - local_bytes);
    CHECK(extra == m.tail_bytes());
    CHECK(nibbles / 2 + extra <= 32768);
    Layout p{};
    prepare(m, p);
    for (int j = 0; j < b.size(); ++j) {
        CHECK(p.rotation[j] % m.parts < 2);
        if (z >= 64)
            CHECK((p.rotation[j] / m.parts) % 64 == b.edge[j].shift % 64);
        else
            CHECK(p.rotation[j] == short_rotations(b, z)[j]);
    }
    girth(b, z, p);
    // A single impulse per input column covers every translate by
    // linearity. Add a dense word to exercise all packed boundaries.
    for (int c = 0; c <= b.K; ++c) {
        if (c < b.K) {
            std::memset(message, 0, b.K * z / 8);
            flip(message, c * z);
        } else {
            for (int i = 0; i < b.K * z / 8; ++i)
                message[i] = Byte(37 * i + 5);
        }
        int full = (b.K + b.P) * z;
        encode(m, full, b.K * z, message, word, p);
        CHECK(!std::memcmp(message, word, b.K * z / 8));
        syndrome(b, z, p);
    }
    // Check the public rate matcher with an independently shortened input.
    if (k % 8)
        message[k / 8] &= (1 << (k % 8)) - 1;
    auto start = (b.E ? 0 : b.K - (k + z - 1) / z) * z;
    std::memset(actual, 0, b.K * z / 8);
    std::memcpy(actual + start / 8, message, bytes(k));
    encode(m, (b.K + b.P) * z, b.K * z, actual, word, p);
    CHECK(bobcat_encode(n, k, message, actual) == BOBCAT_OK);
    int count = std::min(n - k, b.P * z);
    for (int i = 0; i < n; ++i) {
        int j = i % (k + count);
        if (j < k)
            j += start;
        else {
            int part = (j - k) % m.parts;
            int kept = count / m.parts + (part < count % m.parts);
            int lane = int(uint64_t((j - k) / m.parts) * b.P * z / (kept * m.parts));
            j = b.K * z + lane * m.parts + part;
        }
        CHECK(get(actual, i) == get(word, j));
    }
    for (int i = n; i < 8 * bytes(n); ++i)
        CHECK(!get(actual, i));
}

alignas(64) Byte state[BOBCAT_SCRATCH_MAX_DEFAULT_BYTES + 64], plan_bytes[16384];
int8_t soft[65536];
Byte output[8192];

bool matches(const Byte *candidate, uint32_t k, void *) {
    return !std::memcmp(candidate, message, bytes(k));
}

void correct(int n, int k, int pos, bool low, bool cached, bool verify) {
    for (int i = 0; i < n; ++i)
        soft[i] = get(actual, i) ? -127 : 127;
    soft[pos] = int8_t(-soft[pos]);
    bobcat_decode_opts_t o = bobcat_decode_opts_default();
    o.flags = (low ? BOBCAT_FLAG_LOW_RAM_32K : 0u) | (verify ? 0u : BOBCAT_FLAG_ALLOW_UNVERIFIED);
    o.max_verify_calls = verify ? 64 : 1;
    o.verify_cb = verify ? matches : nullptr;
    auto size = bobcat_scratch_bytes(n, k, o.effort, o.flags);
    CHECK(size == (low ? 32768u : 524288u));
    std::memset(state + size, 0x5a, 64);
    std::memset(output, 0xab, bytes(k));
    bobcat_diag_t d{};
    auto rc = cached ? bobcat_decode_soft_with_plan(plan_bytes, soft, &o, state, size, output, &d)
                     : bobcat_decode_soft(n, k, soft, &o, state, size, output, &d);
    if (rc != BOBCAT_OK || !matches(output, k, nullptr))
        std::fprintf(stderr, "Recovery failed at %d/%d bit %d low %d cached %d verify %d status %d\n", n, k,
                     pos, low, cached, verify, int(rc));
    CHECK(rc == BOBCAT_OK && matches(output, k, nullptr));
    CHECK(verify ? d.verify_calls > 0 : d.verify_calls == 0);
    CHECK(d.flags_out & (verify ? BOBCAT_DIAG_FLAG_VERIFIED : BOBCAT_DIAG_FLAG_UNVERIFIED_BEST));
    for (size_t i = 0; i < 64; ++i)
        CHECK(state[size + i] == 0x5a);
}

void exercise_lift(int n, int k) {
    CHECK(bobcat_plan_bytes(n, k) <= sizeof plan_bytes);
    CHECK(bobcat_fec_plan_init(n, k, plan_bytes, sizeof plan_bytes) == BOBCAT_OK);
    CHECK(bobcat_encode_with_plan(plan_bytes, message, word) == BOBCAT_OK);
    CHECK(!std::memcmp(actual, word, bytes(n)));
    correct(n, k, k / 2, false, false, false);
    correct(n, k, k / 2, true, true, true);
}

void shared_signs() {
    // Puncturing can leave a bit with one class providing almost all
    // of its evidence. Exercise both signs on each side of the wrap.
    constexpr int n = 30726, k = 5761;
    const auto m = select(n, k);
    CHECK(m.parts == 3);
    CHECK(bobcat_fec_plan_init(n, k, plan_bytes, sizeof plan_bytes) == BOBCAT_OK);
    for (int sign : {0, 1}) {
        std::memset(message, sign ? 0xff : 0, bytes(k));
        message[k / 8] &= 1;
        CHECK(bobcat_encode(n, k, message, actual) == BOBCAT_OK);
        for (int i = 0; i < m.parts; ++i)
            for (bool verify : {false, true})
                correct(n, k, k / 2 + i, true, verify, verify);
    }
}

void saturated() {
    // One of the shared columns has incident edges on a single side.
    // The empty neighbor must leave the corrected posterior intact.
    for (int k : {32767, 32768}) {
        constexpr int n = 65536;
        std::memset(message, 0, bytes(k));
        CHECK(bobcat_encode(n, k, message, actual) == BOBCAT_OK);
        CHECK(bobcat_fec_plan_init(n, k, plan_bytes, sizeof plan_bytes) == BOBCAT_OK);
        for (bool cached : {false, true})
            for (bool verify : {false, true})
                correct(n, k, 4096, true, cached, verify);
    }
}

// Exercise the other two wire forms in this translation unit as well.
void fixed() {
    for (int i = 0; i < 8192; ++i)
        message[i] = Byte(37 * i + 5);
    uint64_t all = 14695981039346656037ULL;
    constexpr uint64_t factor = 1099511628211ULL;
    for (int n = 2052; n <= 8192; ++n) {
        int k = n / 2;
        CHECK(select(n, k).base == &half_16);
        CHECK(bobcat_encode(n, k, message, actual) == BOBCAT_OK);
        uint64_t h = 14695981039346656037ULL;
        for (int i = 0; i < bytes(n); ++i)
            h = (h ^ actual[i]) * factor;
        all = ((all ^ bobcat_wire_fingerprint(n, k)) * factor ^ h) * factor;
    }
    CHECK(all == 0x3ece87c4d64096d6ULL);
    // The folded circular mother has 132 ticks with 8 outputs per
    // tick. After two complete repeats, the partial repeat transmits
    // one leg at a time to distribute its energy across the frame.
    CHECK(bobcat_encode(2500, 128, message, actual) == BOBCAT_OK);
    uint64_t folded = 14695981039346656037ULL;
    for (int i = 0; i < bytes(2500); ++i)
        folded = (folded ^ actual[i]) * factor;
    CHECK(folded == 0x1fcbae23bcf86c91ULL);
    for (int i = 0; i < 1056; ++i)
        CHECK(get(actual, i) == get(actual, 1056 + i));
    for (int i = 0; i < 2500 - 2112; ++i)
        CHECK(get(actual, 2112 + i) == get(actual, 8 * (i % 132) + i / 132));
    CHECK(bobcat_encode(2500, 2490, message, actual) == BOBCAT_OK);
    CHECK(bobcat_fec_plan_init(2500, 2490, plan_bytes, sizeof plan_bytes) == BOBCAT_OK);
    CHECK(bobcat_encode_with_plan(plan_bytes, message, word) == BOBCAT_OK);
    CHECK(!std::memcmp(word, actual, bytes(2500)));
}
} // namespace

int main() {
    constexpr const Base *graphs[]{&eighth, &quarter, &half, &three_quarters, &five_sixths, &seven_eighths,
                                   &long_five_sixths, &long_seven_eighths, &eighth_80,
                                   &long_quarter, &long_three_quarters, &five_eighths, &ten_elevenths, &long_eighth, &sixth,
                                   &quarter_36, &quarter_44, &quarter_52, &seven_eighths_extra,
                                   &half_16, &half_kplus2, &bridge_9_17};
    bool tested[sizeof(graphs) / sizeof(*graphs)][max_lift / 8 + 1]{};
    for (int n : {4096, 8192, 16384, 32768, 65536}) {
        CHECK(select(n, n / 8).base == (n <= 16384 ? &eighth : &long_eighth));
        CHECK(select(n, n / 4).base == (n == 4096 ? &quarter : &long_quarter));
        CHECK(select(n, n / 2).base == (n <= 8192 ? &half_16 : &half));
        CHECK(select(n, 3 * n / 4).base == (n == 4096 ? &three_quarters : &long_three_quarters));
        CHECK(select(n, (5 * n + 3) / 6).base == (n == 4096 ? &five_sixths : &long_five_sixths));
        CHECK(select(n, 7 * n / 8).base == (n == 4096 ? &seven_eighths : &long_seven_eighths));
    }
    auto wide = select(65536, 54613);
    CHECK(wide.z == 512 && wide.parts == 4 && wide.tail_bytes() == 64);
    CHECK(select(65536, 54784).base == &long_five_sixths);
    CHECK(select(65536, 54785).base == &five_sixths);
    CHECK(select(65536, 55296).base == &five_sixths);
    auto extra = select(65536, 55297);
    CHECK(extra.base == &seven_eighths_extra);
    CHECK(extra.z == 1024 && extra.parts == 8 && extra.tail_bytes() == 320);
    CHECK(select(65536, 57216).base == &seven_eighths_extra);
    CHECK(select(65536, 57217).base == &long_seven_eighths);
    CHECK(select(8192, 6913).base == &seven_eighths_extra);
    CHECK(select(8194, 7041).base == &seven_eighths_extra);
    CHECK(select(8448, 7260).base == &seven_eighths);
    CHECK(select(4097, 513).base == &eighth_80);
    CHECK(select(2049, 512).base == &quarter_36);
    CHECK(select(2560, 640).base == &quarter_44);
    CHECK(select(3072, 768).base == &quarter_52);
    CHECK(select(4097, 1025).base == &quarter_36);
    CHECK(select(16384, 2048).base == &eighth);
    CHECK(select(16385, 2048).base == &eighth);
    CHECK(select(16385, 2049).base == &eighth_80);
    CHECK(select(23039, 2560).base == &eighth_80);
    CHECK(select(23040, 2560).base == &long_eighth);
    CHECK(select(20481, 2561).base == &long_eighth);
    CHECK(select(24577, 3073).base == &long_eighth);
    CHECK(select(32769, 4097).base == &long_eighth);
    CHECK(select(65536, 9216).base == &long_eighth);
    CHECK(select(65536, 9217).base == &sixth);
    CHECK(select(49152, 8192).base == &long_eighth);
    CHECK(select(49152, 8193).base == &sixth);
    CHECK(select(44379, 8321).base == &sixth);
    fixed();
    int cases = 0;
    for (int n = 641; n <= 65536; ++n) {
        for (int k : {(n + 9) / 10, n / 8, n / 6, (3 * n - 1) / 16, (3 * n + 15) / 16, n / 4, n / 3, n / 2,
                      n / 2 + 1, 9 * n / 16, 9 * n / 16 + 1, (5 * n) / 8, 11 * n / 16, 11 * n / 16 + 1, (3 * n) / 4,
                      (19 * n) / 24, 19 * n / 24 + 1, (5 * n + 3) / 6, (27 * n) / 32, (27 * n) / 32 + 1, (55 * n) / 64,
                      (55 * n) / 64 + 1, (7 * n) / 8, 9 * n / 10, 9 * n / 10 + 1, (15 * n) / 16 - 1}) {
            auto m = select(n, k);
            CHECK(bool(m.base) == (bobcat::fec_detail::v2::classify(n, k) ==
                                   bobcat::fec_detail::v2::Engine::Rates));
            if (!m.base)
                continue;
            int i = 0;
            for (auto g : graphs) {
                if (m.base == g)
                    break;
                ++i;
            }
            CHECK(i < int(sizeof(graphs) / sizeof(*graphs)));
            CHECK(m.z > 0 && m.z <= max_lift && m.z % 8 == 0);
            CHECK(m.base->cols() * m.z <= max_bits);
            if (!tested[i][m.z / 8]) {
                tested[i][m.z / 8] = true;
                std::printf("Checking K=%d P=%d Z=%d at %d/%d\n", m.base->K, m.base->P, m.z, n, k);
                verify_lift(m, n, k);
                exercise_lift(n, k);
                ++cases;
            }
        }
    }
    for (auto &family : tested)
        CHECK(std::any_of(std::begin(family), std::end(family), [](bool v) { return v; }));
    CHECK(cases == 190);
    for (int size : {31, 63, 64, 65, 127, 128, 129, 258, 1536})
        for (int free : {0, 1, 3, 4, 63, 64, 65, size - 1, size})
            if (free <= size)
                substitutions(size, free);
    shared_signs();
    saturated();
    std::printf("Checked %d distinct lifts\n", cases);
}
