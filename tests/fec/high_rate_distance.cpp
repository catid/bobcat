// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
// Offline weight-four census for generated 16-layer High graphs.
// The projection and degree argument here is specific to that family.
// The high-rate CTest checks the stored PEG graphs separately. Link no library.
#include <bobcat/bobcat.h>
#include "../../src/fec/detail/fec_platform.hpp"
#if !defined(BOBCAT_MAX_BLOCK) || BOBCAT_MAX_BLOCK > 2048
#include "../../src/fec/detail/fec_high_rate_tables.inl"
#endif
#include "../../src/fec/detail/fec_wire_v2.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {
using Byte = uint8_t;
using Word = uint64_t;
using Id = uint16_t;
int bytes(int n) {
    return (n + 7) / 8;
}
int words(int n) {
    return (n + 63) / 64;
}
int get(const Byte *a, int i) {
    return a[i / 8] >> (i % 8) & 1;
}
void flip(Byte *a, int i) {
    a[i / 8] ^= Byte(1u << (i % 8));
}
#include "../../src/fec/detail/fec_high_rate_wire.hpp"

void require(bool ok) {
    if (!ok)
        std::abort();
}

struct Column {
    std::array<Id, 13> support{};
    int size = 0;
    uint32_t tag = 0;
    uint16_t layers = 0;
    auto begin() const { return support.begin(); }
    auto end() const { return begin() + size; }
    int common(const Column &other) const {
        auto a = begin(), b = other.begin();
        while (a != end() && b != other.end()) {
            if (*a == *b)
                return *a;
            if (*a < *b)
                ++a;
            else
                ++b;
        }
        return -1;
    }
};
struct Pair {
    uint32_t tag;
    Id a, b;
};
struct Counts {
    Word all = 0, data = 0, triple = 0;
    std::array<int, 4> example{-1, -1, -1, -1};
};
struct Graph {
    int n, k;
    std::vector<Column> col;
    std::vector<std::vector<Id>> rows;
    int min_row = 0, max_row = 0;
    Word visits = 0;
    Graph(int n_, int k_) : n(n_), k(k_), col(n), rows(n - k) {
        namespace v2 = bobcat::fec_detail::v2;
        require(v2::classify(n, k) == v2::Engine::High);
        require(v2::mode(v2::Engine::High, n, k) == v2::Mode::Generated);
        high::Matrix g(n, k);
        int units = 0;
        std::vector<Id> types;
        std::vector<bool> present(65536, false);
        for (int i = 0; i < n; ++i) {
            auto &v = col[i];
            g.column(i, [&](int r) {
                require(r >= 0 && r < g.p && v.size < 13);
                v.support[v.size++] = Id(r);
                v.layers ^= uint16_t(1u << (g.time(r) % 16));
                v.tag ^= high::mix(unsigned(r) + 1);
                rows[r].push_back(Id(i));
            });
            std::sort(v.support.begin(), v.support.begin() + v.size);
            int d = v.size;
            require(std::adjacent_find(v.begin(), v.end()) == v.end());
            require(g.degree(i) == d && (d == 1 || d == 2 || d == 3 || d == 4 || d == 13));
            units += d == 1;
            require(v.layers);
            if (!present[v.layers]) {
                present[v.layers] = true;
                types.push_back(v.layers);
            }
        }
        require(units == 1);
        for (auto a : types)
            for (auto b : types)
                require(!present[a ^ b]);
        auto unique = col;
        std::sort(unique.begin(), unique.end(), [](auto &a, auto &b) {
            return a.size != b.size ? a.size < b.size : a.support < b.support;
        });
        for (int i = 1; i < n; ++i)
            require(unique[i].size != unique[i - 1].size || unique[i].support != unique[i - 1].support);
        min_row = n;
        for (auto &row : rows) {
            int d = int(row.size());
            require(d >= 1);
            min_row = std::min(min_row, d);
            max_row = std::max(max_row, d);
            visits += Word(d) * (d - 1) / 2;
        }
    }

    // The linear tags only partition the comparison. Check physical
    // row sets, even for two records with equal tags.
    bool equal(Pair x, Pair y) const {
        Id a[26], b[26];
        auto sum = [&](Id *result, Pair u) {
            auto &v = col[u.a], &w = col[u.b];
            return std::set_symmetric_difference(v.begin(), v.end(), w.begin(), w.end(), result);
        };
        auto am = sum(a, x), bm = sum(b, y);
        return am - a == bm - b && std::equal(a, am, b);
    }
    bool meets(int i, int j) const { return col[i].common(col[j]) >= 0; }

    // With four cancelling columns every vertex in the intersection
    // graph has a neighbor. Lacking two disjoint edges would force a
    // star. Its center would be the disjoint union of three leaves of
    // total weight 5..12 or at least 16, both impossible here.
    bool first(Pair x, Pair y) const {
        if (y.a < x.a)
            std::swap(x, y);
        if (y.a < x.b && meets(x.a, y.a) && meets(x.b, y.b))
            return false;
        if (y.b < x.b && meets(x.a, y.b) && meets(x.b, y.a))
            return false;
        return true;
    }

    Counts count(bool exhaustive) const {
        std::vector<Pair> pairs;
        pairs.reserve(exhaustive ? Word(n) * (n - 1) / 2 : visits);
        auto add = [&](int a, int b) {
            require(a < b);
            pairs.push_back({col[a].tag ^ col[b].tag, Id(a), Id(b)});
        };
        if (exhaustive) {
            for (int b = 1; b < n; ++b)
                for (int a = 0; a < b; ++a)
                    add(a, b);
        } else {
            for (int r = 0; r < n - k; ++r) {
                auto &row = rows[r];
                for (size_t i = 1; i < row.size(); ++i)
                    for (size_t j = 0; j < i; ++j) {
                        int a = row[j], b = row[i];
                        if (col[a].common(col[b]) == r)
                            add(a, b);
                    }
            }
        }
        std::sort(pairs.begin(), pairs.end(), [](Pair a, Pair b) { return a.tag < b.tag; });
        Counts counts;
        for (size_t i = 0; i < pairs.size(); ++i) {
            auto x = pairs[i];
            for (size_t j = i + 1; j < pairs.size() && pairs[j].tag == x.tag; ++j) {
                auto y = pairs[j];
                if (!equal(x, y))
                    continue;
                require(x.a != y.a && x.a != y.b && x.b != y.a && x.b != y.b);
                if (!exhaustive && !first(x, y))
                    continue;
                std::array<int, 4> bits{x.a, x.b, y.a, y.b};
                std::sort(bits.begin(), bits.end());
                if (!counts.all || bits < counts.example)
                    counts.example = bits;
                ++counts.all;
                if (bits.back() < k) {
                    ++counts.data;
                    if (std::all_of(bits.begin(), bits.end(), [&](int i) { return col[i].size == 3; }))
                        ++counts.triple;
                }
            }
        }
        // With all pairs each quartet is counted in three pairings.
        if (exhaustive) {
            for (auto p : {&counts.all, &counts.data, &counts.triple}) {
                require(*p % 3 == 0);
                *p /= 3;
            }
        }
        return counts;
    }
};
} // namespace

int main() {
    std::puts("n,k,p,min_row,max_row,min_distance_lower_bound,weight4,data_only,"
              "three_checks_only,first_a,first_b,first_c,first_d,all_pairs_checked");
    auto visit = [](int n, int p) {
        int k = n - p;
        namespace v2 = bobcat::fec_detail::v2;
        const auto engine = v2::classify(n, k);
        if (engine != v2::Engine::High || v2::mode(engine, n, k) != v2::Mode::Generated)
            return;
        Graph graph(n, k);
        auto z = graph.count(false);
        if (n <= 4096) {
            auto y = graph.count(true);
            require(y.all == z.all && y.data == z.data && y.triple == z.triple && y.example == z.example);
        }
        if (z.all) {
            std::vector<Byte> x(bytes(n), 0);
            for (int i : z.example)
                if (i < k)
                    flip(x.data(), i);
            high::encode(n, k, x.data(), x.data());
            for (int j = 0; j < n; ++j)
                require(get(x.data(), j) == std::binary_search(z.example.begin(), z.example.end(), j));
        }
        std::printf("%d,%d,%d,%d,%d,%d,%llu,%llu,%llu,%d,%d,%d,%d,%d\n", n, k, p, graph.min_row,
                    graph.max_row, z.all ? 4 : 5, static_cast<unsigned long long>(z.all),
                    static_cast<unsigned long long>(z.data), static_cast<unsigned long long>(z.triple),
                    z.example[0], z.example[1], z.example[2], z.example[3], int(n <= 4096));
        std::fflush(stdout);
    };
    for (int n : {2049, 3072, 4096, 6144, 8192, 12288, 16384, 24576, 32768, 49152, 65536})
        for (int d : {16, 32, 64})
            visit(n, (n + d / 2 - 1) / d);
    visit(2057, 129);
    visit(6112, 95);
    visit(8321, 128);
}
